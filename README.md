# FDP Gen

論理回路の縮退故障（SAF）とLOC方式の遷移遅延故障（TDF）について、故障ごとの検出確率（FDP）を算出する。
SATでテストキューブを生成し、XIDでドントケアを識別し、BDDでキューブの和集合の確率を計算する。

## ディレクトリ構成

```text
input/
  circuit/{saf,tdf}/     回路ネットリスト (.v)
  fault/{saf,tdf}/       故障リスト (.txt)
  config/{saf,tdf}/      実行設定 (.set)
output/
  saf/<条件>/{fdp,log,cube}/  SAFの実行結果（cubeは任意）
  tdf/<条件>/{fdp,log,cube}/  TDFの実行結果（cubeは任意）
  archive/              過去の実験結果（SB-XID比較、正常CNF限定前の実験）
scripts/                セットアップとバッチ実行
src/
  cli/                  引数・設定ファイルの読み込み
  netlist/              回路の解析・LoC展開・走査
  fault/                故障リスト・対象選択・検出状態
  fdp/                  FDP計算の進行・並列処理・キューブ集合
    cnf/                CNF生成・範囲限定・必須割当て
    xid/                ドントケア識別
    bdd/                BDDによる確率計算
  io/                   CSV・ログ・ファイル操作
  common/               メモリ確保などの共通処理
  coverage/             calc F（-calc_f指定時のみ、FDP CSVから故障検出率を計算）
  isop/                 ISOP（-isop指定時のみ、保存したキューブ集合のISOPを求める）
external/               CaDiCaL・CUDDのソースとライブラリ
tests/
  expected/             比較用の正解データ（実行では上書きしない）
docs/                   仕様・実装・検証手順
build/                  ビルド生成物と隔離検証の作業領域
```

`<条件>` は `.set` に指定した列挙上限に合わせ、`full`（無制限）、`limit30`などとする。
出力先は `.set` の `-fdp`・`-log` で明示する。`-limit`だけを変えても出力先は自動変更されない。
個別の `.set` が無い回路は、`input/config/{saf,tdf}/common.set` の `{circuit}` を指定した名前に置き換えて実行する
（`./scripts/run.sh saf s5378_C`）。`-equiv`・`-fault` は指すファイルが無ければ外す。
実際に使った設定は `-log` の横に `<回路名>.set` として残る。
この場合の出力先は上限で分けず `output/{saf,tdf}/{fdp,log,cube}/` で、同じ回路を再実行すると上書きする。

`output/` はGit管理対象（テストキューブの `cube/` を除く）。`build/` はGit管理外。
同じ設定を再実行すると同じ出力先を上書きする。結果を別に残すときは、実行前に `.set` の `-fdp`・`-log` を変える。

## ビルド

Linux/WSL2でC/C++コンパイラ、CMake、make、GMP開発ライブラリを用意する。バッチ実行・検証にはPython 3も使う。
以下はリポジトリ直下から実行する。

```bash
./scripts/setup.sh
cmake -S . -B build
cmake --build build --parallel
```

`build/main_release` と `build/main_debug` を生成する。

## 実行

共通スクリプトは出力ディレクトリを準備し、`build/` から実行する。

```bash
./scripts/run.sh saf c17a
./scripts/run.sh tdf s27
./scripts/run.sh tdf s27_tdf_list s208_tdf_list
```

設定名は `input/config/<モデル>/` 内のファイル名（`.set`は省略可能）か、回路名（`common.set`を使う）を指定する。
TDFは `s27` のように `_tdf` を省略して指定できる。
複数設定では失敗しても残りを続行し、1件でも失敗すれば非ゼロで終了する。

まとめて実行するときは、設定名を並べて指定する。

```bash
./scripts/run.sh saf s5378_C s9234_C s13207_C s15850_C s35932_C s38417_C s38584_C  # SAF: ISCASの7回路
./scripts/run.sh tdf s9234 s35932 s38417 b14 b17                                    # TDF
```

通知を使う場合は `DISCORD_WEBHOOK_URL` を環境変数で設定する。`NO_DISCORD=1`で無効にできる。
通知失敗は計算結果の成否に影響しない。

直接実行する場合は、先に出力ディレクトリを作成する。

```bash
mkdir -p output/saf/full/{fdp,log}
(cd build && ./main_release -set ../input/config/saf/c17a.set)
```

**`.set`内の相対パスは、設定ファイルの位置ではなく実行時の作業ディレクトリを基準にする。**
同梱の設定は `build/` からの実行を前提としている。

## 設定項目

`.set` の1行が1項目で、CLI引数でも同じ名前で指定できる（読み込み順で後の指定が有効）。詳細は [設定の詳細](docs/options.md)。

| 項目 | 内容 |
|---|---|
| `-net <file>` | 回路ネットリスト |
| `-fault <file>` | 故障リスト。省略時は選択モデルの全代表故障を自動生成し、等価故障の行も出力する。指定時はリストの故障だけを出力する |
| `-equiv <file>` | SAFの追加等価故障ペア。構造解析の等価関係と統合する（TDFでは指定不可）。[詳細](docs/options.md#外部の等価故障情報-equivsafのみ) |
| `-saf` / `-tdf` | 故障モデル。省略時SAF。ディレクトリ名では判定しないので、TDF設定には `-tdf` を明記する |
| `-fdp <file>` | FDP CSVの出力先 |
| `-log <file>` | ログの出力先 |
| `-limit <N>` | 故障ごとのキューブ列挙上限。省略・0以下は無制限 |
| `-abort_time <秒>` | 故障ごとの壁時計時間の上限（1秒以上）。超えたら打ち切り`complete=0`。省略・0は無制限。[詳細](docs/options.md#時間制限--abort_time-秒) |
| `-seed_model <file>` | SAFのシード列挙モード。LFSR・PS・スキャン配置の設定ファイルを指定する（[詳細](docs/asg_seed_model.md)） |
| `-seed_cube <file>` | シード列挙で見つけたシードの明細CSV（任意。`-seed_model`が必須） |
| `-solver_timeout <秒>` | シード列挙の故障ごとのソルバCPU時間の上限（小数可）。求解の途中でも止める。省略・0は無制限（`-seed_model`が必須） |
| `-jobs <N>` | 並列数。1〜256、既定1（[故障単位の並列化](docs/fault_parallel.md)） |
| `-progress on\|off` | 完了故障数の表示。既定on |
| `-test_cube <directory>` | 故障別テストキューブの出力ディレクトリ。省略時は保存しない。[詳細](docs/options.md#故障別テストキューブの保存-test_cube) |
| `-cube_fdp_max <P>` | キューブ保存対象のFDP上限（0〜1、上限値を含む） |
| `-cube_include_incomplete on\|off` | `complete=0`も保存対象に含めるか。既定off |
| `-isop` | FDP計算の後に、保存済みキューブのISOPの積項数を求め、`-fdp`の`<名前>_isop.csv`へ書く。`-test_cube`が必須（[ISOP](docs/isop_minimization.md)） |
| `-calc_f <Np[,Np...]>` | FDP CSVからランダムパターンNp個での故障検出率F・検出効率Eを計算する（[calc F](docs/calc_f.md)） |
| `-calc_f_nr on\|off` | calc Fで非復元抽出のFも求める。既定off |
| `-calc_f_out <file>` | calc Fの結果CSV。既定は`-fdp`の`<名前>_F.csv` |

## 入出力の形式

- 故障リストは1行1故障で、SAFは `信号名 sa0|sa1`、TDFは `信号名 STR|STF`。空行・空白だけの行は読み飛ばす。
  リストを指定した場合は、リストにある故障だけを1行ずつ出力し、等価故障への展開は行わない。
- SAFはDFFを含む順序回路を受け付けず、`-tdf` の付け忘れとしてエラー終了する。
- 各代表故障を独立に計算し、等価グループ内ではそのFDPを共有する。異なるグループ間でキューブを流用しない。
- 無制限で完了したFDPは厳密値、上限や時間で打ち切った結果は下界となる。
- FDP CSVは次の7列。

  `net_name,f_type,cube_cnt,complete,fdp,rep_net_name,rep_f_type`

  末尾2列が計算に用いた代表故障を示す。代表行は自身の名前・故障種別を記録し、
  等価故障の行では`cube_cnt`と`complete`を空欄にする。等価故障の完了状態は代表行の`complete`で確認する。

## テストと詳細資料

```bash
ctest --test-dir build --output-on-failure
```

- [テストと検証](docs/testing.md)：テスト一覧、既知FDPとの比較、詳細検証
- [期待値の生成・比較条件](tests/expected/saf/README.md)
- [実装とブランチ構成](docs/architecture.md)
- [設定の詳細](docs/options.md)：`-equiv`・`-test_cube`・`-abort_time`・`-progress`
- [LOC遷移故障](docs/transition_fault.md)：励起条件、観測点、対応回路、確率の定義
- [正常CNFの範囲限定](docs/normal_cnf_scope.md)
- [故障単位の並列化](docs/fault_parallel.md)
- [calc F](docs/calc_f.md)：故障検出率F・検出効率E
- [ISOP](docs/isop_minimization.md)：テストキューブ集合の圧縮評価
