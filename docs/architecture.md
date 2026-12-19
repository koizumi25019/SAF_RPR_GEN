# 実装とブランチ構成

## ソースの配置

`src/main.c` は起動と全体制御、`cli/` は設定、`netlist/` は回路、`fault/` は故障の管理を担う。
`fdp/analysis.c` が処理を進め、`fdp/context.c` が解析用状態の初期化、`fdp/worker_pool.c` が並列実行を担う。
`fdp/cnf/`・`fdp/xid/`・`fdp/core/`・`fdp/bdd/` が各計算段階、`io/` がCSV・ログ出力、`common/` が共通処理を持つ。
`coverage/` は`-calc_f`指定時だけ、書き出し済みのFDP CSVから故障検出率Fを求める後処理で、
FDP計算の内部状態には依存しない（[calc F](calc_f.md)）。
SAFとTDFは共通のパイプラインを使い、ソースをモデル別に二重化しない。
プロジェクト内のincludeは `src/` からのパスで統一する。

## アーキテクチャ

```mermaid
flowchart TD
    main["main()"] --> read["read_nl()<br/>ネットリスト解析"]
    read --> prepare["PrepareCircuitForFaultModel()<br/>SAF: FF拒否 / TDF: 2時刻展開"]
    prepare --> analyze["AnalyzeFaultDensity()"]
    analyze --> faults["故障読込・等価グループ準備"]
    faults --> order["InitTargetOrder()"]
    order --> independent["AnalyzeIndependentFaults()"]
    independent --> jobs{"jobs > 1?"}
    jobs -->|Yes| pool["FaultPoolRun()<br/>親子プロセス"]
    jobs -->|No| serial["直列ループ"]
    pool --> one
    serial --> one
    subgraph one["AnalyzeOneFault(): 1故障"]
        model["WriteTPGModel()<br/>CNF構築"] --> solve["ccadical_solve()"]
        solve --> status{"結果・limit判定"}
        status -->|SAT・limit未到達| xid["InlineXID()<br/>ドントケア埋め"]
        xid --> block["禁止節追加・キューブ保存"]
        block --> solve
        status -->|UNSAT または limit到達| emit["EmitFaultResult()<br/>RunBDD() → FDP<br/>WriteFaultResult() → CSV"]
        status -->|UNKNOWN| error["エラー終了"]
    end
```

エントリポイント `src/main.c` → `read_nl()`（ネットリスト解析）→
`src/fdp/analysis.c` の `AnalyzeFaultDensity()`。ここが本体。
`main.c` はSAFでFFを含む回路を拒否し、TDFでは素のDFFだけを2時刻展開する。
したがって解析部（CNF・必須割当て・XID）はFFが存在しない組合せ回路だけを扱う。

故障読込時に`src/fault/equivalence.c`で全故障の等価グループを準備する。
`InitFaultEquivalence()`が構造上の等価関係と自動生成用のフラグを設定し、
`FinalizeFaultEquivalence()`が`-equiv`の追加ペアを統合して計算対象を代表だけに絞る。
等価関係はUnion-Find、出力対象はグループごとのメンバーリストで管理する。
集合の根は統合の効率で選び、計算代表は従来のレベル順・ハッシュ表走査順で選ぶ。
外部ファイルの名前解決には、名前順に整列したネット索引と二分探索を使う。
全故障を出力する自動生成と、指定故障だけを出力する`-fault`を区別し、
計算対象から外した故障もメンバーとして保持する。等価情報はfork前に確定し、ワーカーは読み取り専用で使う。
`-equiv`はSAF専用。TDFの構造等価は従来と同じBUF/INV・時刻境界の制約を保つ。

`AnalyzeFaultDensity` のメインループ内、故障ごとのパイプライン：

1. **対象選択**（`src/fault/target_fault.c`）：故障読み込み後に `InitTargetOrder` で
   レベルと元の走査順位により一度だけ整列し、`CopyTargetOrder` で全対象故障を配列にする。
   直列・並列ともこの順序を使い、終了時に `FreeTargetOrder` で選択用配列を解放する。
   ソルバとキューブ集合は故障ごとに作成・解放し、各故障の検出集合を独立に列挙する。
2. **TPG モデル**（`src/fdp/cnf/tpg_model.c` + `src/fdp/cnf/`）：テスト生成用 CNF を構築する
   ── 正常回路、故障コーン、検出（PO 差分）節 ── を CaDiCaL に渡す。
   正常回路のBUF/FOUT/INVは変数を持たず、入力側の実ゲート・外部入力のリテラルを共有する
   （INVは負リテラル。`AssigneVarsGC`、`src/fdp/cnf/good_circuit.c`）。等価節を省くだけなので解の集合は変わらない。
   外部入力は常に正のリテラルで、ブロッキング節とPI値の読み出しはこれを前提とする。
   故障回路（`varsfc`）は故障TFO内で従来どおり別変数を使い、TFO外は正常回路のリテラルを流用する。
3. **キューブ生成ループ**：CaDiCaL を solve する（オプションは `factor=0`・`luckylate=0`。ログの`CaDiCaL Options`に記録）。SAT なら `InlineXID`（`src/fdp/xid/`）が
   外部入力のドントケアを埋め、キューブ文字列（PI ごとに `'0'/'1'/'X'`）を生成。それを禁止節として追加し
   `CubeSet` に push する。ループは UNSAT（完全）または `-limit` 到達（打ち切り）で終了。
   UNKNOWN（CaDiCaL の戻り値 0）ではモデル参照・禁止節追加・対象故障の結果出力をせず、
   エラー表示と資源解放後に終了コード 1 で異常終了する。これは `verification` から派生した
   `feature/paper-core` の `src/fdp/paper_core.c` と同じ異常終了方針で、完了済み故障の CSV 行は保持する。
   `-dc_method core`（SAFのみ）のときは `InlineXID` の代わりに `fdp/core/core_dc.c` が、
   最初のSATの後に作る「検出しない」オラクルのUNSAT coreでキューブを作る（[設定の詳細](options.md)）。
   SAT モデルの故障シミュレーションで検出する観測点が見つからない場合（SAT と XID の不整合）も、
   全 X のキューブを作らず `InlineXID` が NULL を返し、同じ方針で異常終了する。
4. **FDP 算出・出力**：`RunBDD(gbm, n_pi, &cubes, density)`（`src/fdp/bdd/probability.c`）が
   キューブ和集合の BDD を構築し、CUDD の多倍長整数を `mpz_import` で GMP に直接取り込む。
   2^n_pi で割った確率を 8192 ビット精度の `mpf_t` に返す。一時ファイル・10進整数文字列は使わない。
   CSV は `WriteFaultResult(fp, &result)`（`src/io/fault_csv.c`）に分離し、`FaultResult` に
   対象・キューブ数・完了状態・確率をまとめる。確率の文字列化は故障ごとに1回だけ行い、等価故障にも流用する。
   CSVの列と等価故障の行の扱いは[README](../README.md)を参照する。
   回路構造を再探索せず、等価メンバー一覧から全行を一度ずつ出力する。
5. **後処理**：ソルバ・キューブ集合を解放する。各故障は1回だけ処理し、故障間で検出状態を共有しない。

補助モジュール：`src/netlist/netlist.c`（回路グラフ：`nl[]`, `pi[]`, `n_net`, `n_pi`、ゲート種別 `AND/OR/INV/...`）、
`src/fault/fault_list.c`（故障リスト読込＋故障自動生成）、`src/common/memory.c`（メモリ確保）、`src/io/file.c`（ファイル操作）、`src/netlist/traversal.c`（スタック・キュー）、
`src/fdp/cube_set.c`（可変長キューブ配列）。

### ドントケア埋め（XID）

`src/fdp/xid/` は外部の「XID」ドントケア識別プロセスをインライン再実装したもの（`XID.c` の `InlineXID`）。
順方向/逆方向含意と故障シミュレーションで、あるテストにおいてどの PI がドントケアかを判定し、各キューブを広げる。
これは `cube_cnt` には影響するが `fdp` には影響しない。

## ブランチ構成（baseline / verification）

- **`baseline`（このブランチ）** — 本番パイプラインのみ。`analysis.c` は SAT→XID→BDD の
  本体処理だけを持ち、検証・研究用のコードは含まない。
- **`verification`** — baseline に検証・研究系を加えたブランチ。GT_BDD 厳密検証器、
  キューブ傾向観察、研究フック（MAXDC/MAXHAM/DIVPO 等）、外部XID比較、X率計測、
  `verification/` 配下の実験記録・調査メモはこちらにある。
  **検証・厳密照合をしたいときは `verification` を使う。**

## 常時有効な設計と廃止した機能

- 各故障を独立に計算し、故障間でキューブを流用しない（`-dom_reuse`・支配関係解析は削除済み）。
- EAとDチェーン（故障伝搬制約）は常時ON。正常CNFは対象出力のTFIに常に限定する
  （[正常CNFの範囲限定](normal_cnf_scope.md)）。
- 旧環境変数 `MDC_NODOM`・`MDC_NOEA`・`MDC_NOPROP`・`FDP_NORMAL_SCOPE` は参照しない。

## 関連資料

- 故障単位の並列実行（`-jobs`）：[fault_parallel.md](fault_parallel.md)
- 故障別キューブの保存（`-cube`）：[options.md](options.md)。実装は `io/cube_text.c`
- 検証手順：[testing.md](testing.md)
