# baselineの故障並列化

`-jobs N`で、故障を常駐プロセスへ動的配分して並列に計算する（Linux/WSL2）。
故障順の事前整列、BDD計算とCSV出力の分離、直接の`ccadical_add()`は直列と共通。

## 設定とビルド

既存の`.set`に次の行を追加する。

```text
-jobs 4
```

```bash
cmake -S . -B build
cmake --build build --parallel
cd build
./main_release -set ../input/config/saf/c17a.set -jobs 4
```

範囲は1..256、既定は1（直列）。実際のワーカー数は対象故障数を上限とする。
Linux/WSL2で動作する。最適な数はCPUコア数・メモリ・故障ごとの処理量に依存する。
設定ファイルの後に`-jobs 8`を指定すれば一時的に上書きできる。
既存`.set`の出力先ディレクトリはあらかじめ作成しておく。

各故障は独立に計算し、故障間でキューブを共有しない。常時有効な設計は[実装とブランチ構成](architecture.md)を参照。

## レビューする順番

1. `analysis.c`の`AnalyzeFaultDensity()`で、共通準備と実行方式の分岐を見る。
2. `AnalyzeIndependentFaults()`で、既存の故障順をコピーし、直列またはプールを呼ぶ。
3. `worker_pool.c`末尾の`FaultPoolRun()`で、起動→受信・配分→終了・回収→CPU集計を追う。
4. `worker_loop()`で、1故障を受け取り計算して返信する反復を見る。
5. `AnalyzeOneFault()`で、CNF→SAT→XID→禁止節→BDD・CSVの共通処理を見る。

```mermaid
sequenceDiagram
    participant P as 親
    participant A as ワーカー1
    participant B as ワーカー2
    P->>A: 故障Aの番号
    P->>B: 故障Bの番号
    par 故障ごとに計算
        A->>A: CNF・SAT・XID・BDD
    and
        B->>B: CNF・SAT・XID・BDD
    end
    B->>P: CSV・集計値
    P->>B: 次の故障C
    Note over P: Bの出力はAの完了まで保存
    A->>P: CSV・集計値
    Note over P: 元の故障順A→BでCSVへ書く
    P->>A: 次の故障D
```

`FaultAnalysisContext`は各プロセス専用のBDD作業領域。
`WorkerState`と`FaultPool`は親の配分管理情報、`PendingFaultOutput`は親のCSV待機バッファ。
`-test_cube <directory>`指定時は、保存条件を満たす故障のキューブテキストも同じ待機バッファで保持し、
CSVと同じ順で親が故障別のテキストファイルへ保存する。共通情報は親が管理ファイルへ1度だけ書く。
既存の`FaultResult`はBDDで計算した1故障の確率と出力項目を表し、通信形式とは別の型。

fork後、回路の可変フィールド・CNF・XIDのstatic作業領域は子ごとに独立する。
読み取り専用ページはOSが共有し、書き込むページは各プロセス専用にコピーする。
ソルバとキューブは故障ごとに解放、BDDマネージャはワーカーの終了時に解放する。
親が出力・集計を担当し、正常終了でも失敗でも起動した子をすべて回収する。

進捗表示（`-progress`）は[設定の詳細](options.md#進捗表示--progress-onoff)を参照。並列では親が結果を受信した故障数を使う。

## 時間の読み方

`Time`は起動から解析終了までの実経過時間（単調時計）。
`CPU Time`は親と全ワーカーのuser+system CPU時間の合計。
CaDiCaL・BDD・Don't careの内訳も全ワーカー分のCPU秒。
4ワーカーが同時に10秒ずつCPUを使えば、経過約10秒、CPU合計約40秒になる。
終了ログのファイル書き込みと最後の回路解放は計測範囲外。

## 回帰検証

変更前baseline `52bb7ac`を基準にする。ビルドと一時出力は`build/fault_pool_checks/`へ隔離する。

```bash
ctest --test-dir build --output-on-failure
python3 tests/fault_pool_build.py --checker
python3 tests/fault_pool_check.py --reference build/fault_pool_checks/main_reference
```

- 9小回路とs5378_Cの直列・4並列CSVを、等価故障・行順を含めて比較する。
  変更前とは、代表故障の完全FDP（上限付きは両方完了した故障のFDP）を比較する。
- 旧版のNAND/NORの等価故障出力には極性の誤りがあるため、等価故障はCTestの`fault_equivalence`で独立に検証する。
- c17の既知FDP、Debug/Release、空故障、ワーカー数の上限調整、`.set`/CLI設定、I/O失敗、子のSIGKILL、親のSIGTERMも確認する。
- 独立GT検証は`--capture <main_capture> --checker <check_covers>`を追加する。
  `main_capture`は保存処理を挿入した検証用コピーで、出荷バイナリには保存処理を入れない。
  `check_covers`は`verification`ブランチの`verification/normal_scope/baseline_migration/`にある独立検証器を使う。

結果は[fault_parallel_results.json](fault_parallel_results.json)と[output_tfi_scope_results.json](output_tfi_scope_results.json)に保存してある。
s5378_C・limit30での測定は、1ワーカー42.7秒に対し4ワーカー31.3秒（各1回、2コア相当のクォータ）で、
倍率を保証する値ではなく、全故障の完全列挙時間でもない。
