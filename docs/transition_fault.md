# LOC方式の遷移故障

SAFと同じSAT→XID→BDDのパイプラインで、LOC方式の遷移故障（TDF）のFDPを求める。

## モデルの指定と実行

CLIと `.set` の両方で `-tdf` / `-saf` を指定できる。省略時はSAF。
引数と `.set` は読み込み順に反映し、後に現れた指定を使う。

回路・故障リスト・設定は `input/{circuit,fault,config}/{saf,tdf}/` に分かれている（[README](../README.md)）。
ディレクトリ名ではモデルを切り替えないため、TDF用 `.set` には `-tdf` を明記する。

```text
-tdf
-net ../input/circuit/tdf/s27.v
-fdp ../output/tdf/full/fdp/s27_tdf.csv
-log ../output/tdf/full/log/s27_tdf.txt
# -fault省略: 全代表STR/STFを生成
# -limit省略または0以下: UNSATまで列挙
```

```bash
mkdir -p output/tdf/full/{fdp,log}
cd build
./main_release -set ../input/config/tdf/s27_tdf_list.set
# CLIで.setの指定を上書きする場合
./main_release -set ../input/config/tdf/s27_tdf_list.set -tdf -jobs 4
```

全代表故障を対象にする実行は、`input/config/tdf/common.set` の `{circuit}` を回路名に置き換えて行う
（`./scripts/run.sh tdf s27`。出力は `output/tdf/{fdp,log}/<回路名>.{csv,txt}`、上限はひな形の `-limit`）。
`{s27,s208,s5378}_tdf_list.set` は同梱故障リストを読む個別設定で、s27/s208は無制限、s5378は `-limit 30`
（出力は `output/tdf/{full,limit30}/`）。

任意の故障リストは、各行を `信号名 STR` または `信号名 STF` とする。
空白・タブを区切りに使える。モデルと異なる故障タイプはエラー。
回路名は展開前の信号名を使い、内部の1時刻目コピー名を指定しない。
外部ファイルは既存パーサに合わせLF改行を使う。

## LOC・励起・観測・FDP

- PIは2時刻で同じ値。1時刻目のFF Qはスキャン設定可能な自由入力。
- 2時刻目のFF Qは、1時刻目のFF Dの正常値を引き継ぐ。
- STRは `L1=0, L2正常=1, L2故障=0`、STFはその逆。
- 故障は2時刻目に注入し、2時刻目のFF D（PPO）の差だけを観測する。POは観測しない。
- 正常回路は対象PPOのTFIに、1時刻目の励起のTFIを加える。
  故障回路・D-chainには観測に必要な範囲だけを使う。
- XIDは検出と励起を両方正当化し、キューブの全X割当てで両条件を維持する。
- 自由入力は元PIと初期FF状態。BDDでキューブ和集合を数え、`2^(PI数+FF数)`で割る。
- 完了時は厳密FDP、limit到達時は被覆下界で `complete=0`。キューブ間の重複は二重に数えない。

PI上のTDFは時刻間で値が変わらないため0。PPOに伝搬しない故障も0。
等価故障はBUF/INVだけで、INVではSTR/STFを反転する。FFを置換したBUFは跨がない。
SAF・TDFとも故障間のキューブ流用は行わず、直列・並列で同じ1故障処理を使う。
素のDFF入り回路に対応し、DFFなし、RDFF、DFFS、RDFFSはエラーにする。

## 検証の再現

```bash
ctest --test-dir build --output-on-failure   # tdf_model を含む
# 独立検証器のソースを取得していない clone では、先に git fetch origin verification
python3 tests/fault_pool_build.py --checker
python3 tests/tdf_check.py --binary build/main_release --debug build/main_debug \
    --capture build/fault_pool_checks/main_capture
python3 tests/tdf_medium_check.py
```

- `tdf_check.py`は元Verilogを独立に読み、全入力について1時刻目・FF引継ぎ・2時刻目故障注入・PPO観測を
  2値シミュレーションし、全CSV行（等価故障を含む）のFDPを照合する。本体のCNF/SAT/BDDや時間展開ネットリストは参照値に使わない。
  s27は128入力、s208は524,288入力。capture版では生成した全キューブの全X展開の健全性と完全被覆も確認する。
- `tdf_medium_check.py`はs5378の既存150故障サンプル（limit30）について、直列/4並列のCSV一致、
  verificationとの完了済みFDP一致、実キューブの独立BDD照合を行う。上限付きなので全故障の完全列挙は保証しない。
- 検証器とcaptureフックは隔離ビルドだけに入り、出荷バイナリには入らない。
- 結果は[transition_fault_results.json](transition_fault_results.json)に保存してある。
