# テストと検証

コマンドはリポジトリ直下から実行する。

## 回帰テスト

```bash
ctest --test-dir build --output-on-failure
```

C単体テスト3件と、Python3があれば追加される11件（`tdf_model`を含む）を実行する。
どれも独立した計算（全入力の全数シミュレーション、分数計算など）で本体の出力を照合する。

| テスト | 確認すること |
|---|---|
| `target_order` | 対象故障の選択順（独立な全走査との照合、同レベルの順序、空集合、再初期化） |
| `fdp_output` | BDD→GMPの数え上げ・確率変換、CSV出力、パス区切りを含む信号名の符号化、書き込み失敗時の部分ファイル除去 |
| `coverage_model` | calc Fの数値計算（復元・非復元抽出、微小FDPでの精度）を手計算値と照合 |
| `fault_equivalence` | AND/NAND/OR/NOR・BUF/INVと多段回路の12種で、全SAFの検出集合とCSVの代表・等価故障のFDPを照合。直列・4並列・Debug/Release一致 |
| `external_equivalence` | `-equiv`の追加ペア（推移・異なる縮退値・重複・逆順・自己ペア）、代表列、下界共有、不正入力の拒否 |
| `options_paths` | CLIと`.set`の値検証、`-abort_time`の不正値の拒否とRelease版での打ち切り、故障リスト省略時の自動生成、パス・回路名の解釈 |
| `input_errors` | 空行・CRLFを含む故障リスト、SAFへの順序回路指定、壊れたネットリストがハングせずエラー終了すること |
| `cube_output` | `-cube`の保存対象（完了・正のFDP・上限ちょうど・FDP上限・未完了の扱い）、保存キューブとFDPの照合、再実行・失敗時の扱い、直列・並列一致 |
| `fault_progress` | 進捗が1から総数まで順に出ること、`-progress off`、直列・4並列・15並列、表示有無でCSV・キューブが変わらないこと |
| `batch_runner` | `run.sh`の入力パス・出力先、隔離した作業ツリーでの実行、失敗後の続行と終了コード。既存の実験結果は上書きしない |
| `calc_f` | `-calc_f`の結果をFDP CSVから分数で独立に計算した値と照合。SAF/TDF、並列、未指定時に出力が変わらないこと |
| `isop` | `-isop`の積項数が「最小被覆 ≤ ISOP ≤ 保存キューブ数」を満たすこと。`-cube`なしの指定がエラーになること |
| `core_dc` | `-dc_method core`をランダムな多出力SAF回路（EXOR・ファンアウト枝故障を含む）で全入力シミュレーションと照合。FDPが一致し、各キューブが健全（全完全化が検出）かつ極小（ケアビットを1つ外すと検出しない完全化が出る）。XID・並列・`-limit`付きとも比較。TDF併用の拒否 |
| `tdf_model` | TDFを元Verilogの独立全入力シミュレーションと照合。設定切替、直列・並列一致（[LOC遷移故障](transition_fault.md)） |

## 既知FDPとの照合（挙動が変わりうる変更のとき）

パイプライン全体の正しさは `tests/expected/` のゴールデンファイルと CSV 出力を比較して検証する
（`tests/expected/saf/README.md` 参照）。**挙動が変わりうる変更をしたら、c17a を実行して `fdp` 列が
`tests/expected/saf/c17a_result.csv` と一致することを確認する**：

```bash
./scripts/run.sh saf c17a
diff <(cut -d, -f1,2,5 tests/expected/saf/c17a_result.csv | sort) \
     <(cut -d, -f1,2,5 output/saf/full/fdp/c17a.csv | sort)
```

比較するのは `net_name,f_type,fdp`（1,2,5列）のみ。`cube_cnt`を見ない理由と期待値の生成条件は
[tests/expected/saf/README.md](../tests/expected/saf/README.md)を参照する。`tests/expected/` は実行で上書きされない。
