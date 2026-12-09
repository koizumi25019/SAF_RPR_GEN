# 拡張XIDの適用余地の簡易判定（pi_branch_check）

拡張XID（構造ベースXIDにおけるテストキューブの部分列挙）は、
**分岐しない外部入力(PI)だけを葉にもつ木**の根（みなし外部入力）でしか働かない。
しかも木に入るPIが2本以上ないと、根の値を出す部分キューブは1通りになり効果がない。
`tools/pi_branch_check.c` は、この条件を満たすPIがどれだけあるかを回路構造だけから数える。
SATソルバ・BDD・論理シミュレーションは使わず、本体の `read_nl()` でネットリストを読み、
レベル順に1回なぞるだけ（O(信号数)）。本番バイナリ（`main_*`）には含めない独立ツール。

## 判定

```text
single_fanout(s) = s がちょうど1つのゲートだけを駆動し、POではない（分岐しない）
pi_only_tree(s)  = s がPI、または s の全入力 i について single_fanout(i) かつ pi_only_tree(i)
tree_pi_count(s) = pi_only_tree(s) の木に入っているPIの本数
```

調べるPIを `target_pi` とし、`current_signal ← target_pi` から始める。
`single_fanout(current_signal)` かつ次段のゲート `next_gate` が `pi_only_tree` である限り
`current_signal ← next_gate` と出力側へ進み、止まった信号を `tree_root`（論文の「みなし外部入力」）とする。

![PI 1本の分類フローチャート](pi_branch_check_classify.svg)

| 分類 | 条件 | 拡張XIDの効果 |
|---|---|---|
| `immediate` | PI自体が分岐する（ファンアウト2以上、またはPOでもある） | なし |
| `single` | `tree_root` まで進めるが、`tree_pi_count(tree_root)` が1（INV/BUFの列） | なし |
| `internal` | 分岐しないが、1段も進めない（最初の合流相手が内部信号） | なし |
| `merge` | `tree_pi_count(tree_root) ≥ 2`（2本以上のPIが合流する木に入る） | あり |

レベル（段数）で打ち切る必要はない。根の手前で分岐すれば何段目でも使えず、
合流相手が内部信号なら分岐しなくても使えないため、見るべきは段数ではなくこの2点である。

`tree_root` では、出力0/1を出す部分キューブの数 |C0|, |C1| も求める。
木の中では入力どうしの台が重ならないので、ANDの1は子の直積、0は子の和になる（ORは双対）。
AND/OR/INV/BUFだけの木では素項の数に一致する。EXORを含む木では被覆の大きさ（上界）になる。

全体の処理の流れ：

![pi_branch_check の処理の流れ](pi_branch_check_overview.svg)

## なぜ「入力側に広いMFFC」で効き、「すぐ分岐するPI」で効かないのか

**例1（効く場合）**：`R = AND(OR(x1,x2), OR(x3,x4), OR(x5,x6))` で x1〜x6 がどこにも分岐しないとする。
R=1 を出す部分キューブは各ORで「どちらか1本が1」を選ぶので 2×2×2=8個。
x1〜x6 は R にしかつながらないので、どれを選んでも回路の他の部分からは同じに見え、
XIDが「R=1が必須」と判定した時点で8個とも正しいテストキューブになる。
木の入力が増えると |C| は掛け算で増え（AND(OR2×4) なら16）、必須値をもつ根が複数あればその積になる。

**例2（効かない場合）**：`A = OR(a1,a2,a3)` で、a1 が A の外の F=OR(a1,B,C) にも分岐し、
故障の検出に A=1 と F=0（つまり a1=0）が要るとする。
Aだけから前もって求めた {1XX, X1X, XX1} を当てはめると、1XX は F=1 にしてしまい、
X1X・XX1 も a1 が1になりうるので検出が保証されない。使えるのは 01X・0X1 だけだが、
これは A の外側（F=0 が要る）で決まるので、前もって用意できない。
すべてのPIがこのように分岐していれば拡張XIDを使える根がなく、1回あたりのキューブ数は従来と同じ1個になる。
（どちらの例も全入力の総当たりで確認した。）

## 使い方

```bash
cmake --build build --target pi_branch_check
./build/pi_branch_check -header input/circuit/saf/*_C.v
./build/pi_branch_check -roots input/circuit/saf/s5378_C.v   # 根ごとの PI数・段数・|C0|・|C1|
./build/pi_branch_check -pis input/circuit/saf/c17a.v        # PIごとの分類と根
./build/pi_branch_check -mffc -header input/circuit/saf/*_C.v # 厳密なMFFCで数え直す（下記）
```

出力は回路ごとに1行のCSV：
`circuit,pi,immediate,single,internal,merge,merge_pct,roots,max_cube_set`。
`roots` は `merge` の木の根の数、`max_cube_set` は根の |C0|・|C1| の最大値。
`read_nl()` は1プロセスで1回だけ呼ぶ前提の作りなので、回路ごとに子プロセスで読む。
FFを含むネットリストは受け付けない（スキャン化した `_C` 版を指定する）。

## 結果（input/circuit/saf の51回路）

`merge` が1本以上あるのは8回路だけで、PIに占める割合は最大でも7.5%（s27を除く）。

| 回路 | PI | immediate | single | internal | merge | 根 | 最大の部分キューブ集合 |
|---|--:|--:|--:|--:|--:|--:|--:|
| s27 | 7 | 0 | 1 | 4 | 2 | 1 | 2 |
| s5378 | 214 | 121 | 77 | 0 | 16 | 4 | 8 |
| s13207 | 650 | 334 | 168 | 108 | 40 | 9 | 13 |
| s15850 | 600 | 484 | 86 | 26 | 4 | 2 | 2 |
| s38417 | 1524 | 625 | 737 | 156 | 6 | 3 | 2 |
| b17 | 1452 | 1414 | 0 | 32 | 6 | 3 | 2 |
| b18 | 3357 | 3313 | 0 | 40 | 4 | 2 | 2 |
| b19 | 6666 | 6577 | 0 | 81 | 8 | 4 | 2 |

残る43回路（c17a、b01〜b15、b20〜b22、その他のISCAS89）は `merge` が0。
CTestの `pi_branch_check` は c17a・s27・s5378 の出力行を固定値と照合する。

## 厳密なMFFCでの数え直し（`-mffc`）

上の判定は「木の中で一度も分岐しない」ことを求めるので、MFFCの内部で信号が2本に分かれて再び合流する形
（`tests/pi_branch/reconverge_mffc.v`、説明図のB2'と同じ形）は取りこぼす。
論文の条件は「根を通らずに外部出力へ届く道が1本もない」なので、`-mffc` ではこれをそのまま求める。

```text
MFFC(r)   = r を通らずに外部出力へ届く道がない信号の集合
            （出力側から見た後支配木で r の部分木。外部出力は仮想の出力端につなぐ）
closed(r) = r の入力側の全信号（PI含む）が MFFC(r) に入る
            （すなわち葉がすべて他へ分岐しないPI。内部の分岐・合流は許す）
領域       = closed な根のうち、外側に closed な根をもたない極大のもの
```

`closed(r)` は、r の入力側の全信号の後支配木での最小共通祖先が r 自身になることと同値で、
後支配木の構築と合わせて信号数にほぼ比例する時間で求まる（51回路の全体で約5秒）。
領域にPIが2本以上入るとき、その領域のPIを「使えるPI」と数える（1本だけの領域は部分キューブが増えない）。
`tree_merge` は上の分岐しない木での数、`mffc_merge` は厳密なMFFCでの数で、常に `mffc_merge >= tree_merge`。

出力は回路ごとに1行のCSV：`circuit,pi,tree_merge,mffc_merge,mffc_merge_pct,regions,max_region_pi`。
`regions` はPIを2本以上含む領域の数、`max_region_pi` はその最大のPI数。
`-roots` で領域の根とPI数、`-pis` でPIごとの領域の根を出す。

結果（51回路）：使えるPIは 86本 → 93本（PI全体の0.43%）、該当する回路は 8 → 11 回路。
増えたのは b20・b21（各2本、根は P1,P2 の XNOR）と b22（3本）だけで、
残りの回路は `tree_merge` と同じ。結論（このベンチマークでは効果が小さい）は変わらない。
注意：領域にPIが2本以上入っても、根の関数が実質1変数に縮退していれば部分キューブは増えない。
ここでは素項の数までは求めていないので、「使えるPI」は効果がありうるPIの上限である。
