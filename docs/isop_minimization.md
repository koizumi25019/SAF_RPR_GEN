# ISOP（Minato-Morreale法）によるテストキューブ集合の圧縮評価

この資料は、全列挙したテストキューブ集合を「ほぼ最小の積項数」で表し直すISOP（Irredundant Sum-Of-Products）の
説明、試験実装の実測結果、本リポジトリへ組み込む場合のコード改変案をまとめたものである。

記述の確からしさを次の印で区別する。

- **【論文】** 添付論文（Minato, IEICE Trans. Fundamentals, E76-A(6), 967-973, 1993）に書かれている内容。
- **【実測】** 本リポジトリの既存出力に対して、この資料の付録Aのツールで実際に計算した結果。
- **【推論】** 資料の筆者（Claude）が根拠から導いた見解。確かめていない。
- **【未確認】** 試していない、または確認できていない事項。

## 0. 要点

- ISOPは、BDDで表した論理関数から、**素項だけで冗長のない積和形**を直接作る手法である。最小積項数は保証しないが、BDDが小さければ高速に求まる。
- 同梱のCUDDに `Cudd_zddIsop` があり、実装は不要である。リンク済みの `libcudd.a` で動いた。
- 【実測】`output/saf/limit300/cube/b15` の列挙完了883故障で、積項数が**126,960本 → 27,045本（21.3%）**、リテラル数が19.7%になった。全件で、ISOPが元の関数と一致することをBDDで確認した。
- ただしこの対象は「キューブが300本以下で列挙が完了した、FDPの小さい故障」であり、本題である**生成回数が非常に多い故障ではない**。そこで同じ割合になるかは【未確認】。
- ISOPの積項数は真の最小値の**上界**である。「生成回数が積項数よりずっと多い」ことは改善余地の証拠になるが、「ほぼ同じ」でも改善不可とは言い切れない。
- 実装は `-isop` オプションとして `src/isop/` に追加した（既定OFF、`-cube` が必須）。FDP計算が全故障終わった後に、保存済みキューブのディレクトリを1ファイルずつ読む独立した処理である（§5.0）。

## 1. 背景と目的

現在のパイプラインは、故障ごとにSATでテストキューブを1本ずつ列挙し、XIDでドントケアを埋め、
禁止節を足して繰り返す（`docs/architecture.md`）。キューブ数が多い故障は、時間がかかる主因になっている。

そこで次の問いを立てる。

> 列挙し終えたキューブ集合が表す検出関数 f を、最小に近い個数のキューブで表すと何本になるか。

この本数は、**今の枠組み（キューブ＝入力割当ての積項）の中でテストキューブの生成回数をどこまで減らせるか**の目安になる。

| 比較結果 | 意味（推論を含む） | 次の方針 |
|---|---|---|
| 生成回数 ≫ ISOP積項数（ケース1） | SAT-ATPGとXIDに無駄が多い。改善余地がある | 余分なキューブと積項を突き合わせ、何が足りないかを調べる |
| 生成回数 ≒ ISOP積項数（ケース2） | キューブの作り方の改善では減らしにくい可能性がある | 回路の抽象化など、枠組みの外を考える |

## 2. ISOPとは

### 2.1 用語

入力変数を x1…xn とし、論理関数を f とする。

- **キューブ（積項）**: リテラル（xi または ¬xi）の積。本システムでは、PIごとに `0`/`1`/`X` を並べた文字列で表す。`X` はそのPIが積項に現れない（ドントケア）ことを示す。
- **含意項（implicant）**: キューブ c が、c を満たす入力すべてで f=1 となること（c ⊆ f）。
  本システムのテストキューブは、XIDが「どの入力でも検出できる」ことを確かめた含意項である。
- **素項（prime implicant）**: リテラルを1つでも消すと含意項でなくなる含意項。
- **被覆（cover）**: キューブの集合で、その和が f と一致するもの。
- **冗長でない（irredundant）**: どのキューブを取り除いても、和が f と一致しなくなる被覆。
- **素項冗長形（prime-irredundant cover）**: すべてのキューブが素項で、かつ冗長でない被覆。これがISOPである。
- **最小被覆**: 被覆のうちキューブ数が最小のもの。

### 2.2 素項冗長形は最小形とは限らない

論文の例（§4.1）：同じ関数を表す、素項冗長形が複数存在する。

```
x ȳ + x z + x̄ y + x̄ z̄ ,   x ȳ + x̄ y + y z + ȳ z̄ ,   x ȳ + x̄ z̄ + y z
```

3つ目は3項、他は4項である。つまり素項冗長形でも積項数は変わり、**最小は保証されない**。
論文は「経験的には最小形とのサイズの差は大きくない」と述べている【論文】。

### 2.3 再帰式（Morreale 1970 → Minato 1993）

論文は、Morrealeの再帰演算子をBDD操作に載せ替えたものである【論文】。

変数 v で関数を f0 = f|v=0、f1 = f|v=1 に分け、積項を3つに分類する。

```
isop = ¬v · isop0  +  v · isop1  +  isop*
```

- `isop0`: ¬v を含む積項（v=0 側でしか覆えない部分）
- `isop1`: v を含む積項（v=1 側でしか覆えない部分）
- `isop*`: v を含まない積項（両側で共通に覆う部分）

ドントケアを許す形では、関数を下限 L と上限 U の区間 [L, U]（L ≤ 選ぶ関数 ≤ U）で与える。
標準的な書き方は次のとおりである（論文のFig. 4を[L,U]に書き直したもの。この書き換えは筆者による）。

```
ISOP(L, U):
  L == 0       → 空集合（積項なし）を返す
  U == 1       → 「全PIがドントケア」の積項1本（常に真）を返す
  v ← BDD上の最上位の変数
  L0, L1, U0, U1 ← L, U を v=0 / v=1 で分けたもの
  isop0 ← ISOP(L0 ∧ ¬U1,  U0)      … v=0 側でしか覆えない部分
  isop1 ← ISOP(L1 ∧ ¬U0,  U1)      … v=1 側でしか覆えない部分
  g0, g1 ← isop0, isop1 が表す関数
  L* ← (L0 ∧ ¬g0) ∨ (L1 ∧ ¬g1)     … まだ覆えていない部分
  U* ← U0 ∧ U1                       … 両側で許される範囲
  isop* ← ISOP(L*, U*)
  return ¬v·isop0 + v·isop1 + isop*
```

本システムでは検出関数 f にドントケアはないので **L = U = f** で呼ぶ。

### 2.4 手計算の例

論文のFig. 3の関数 `f = x3·x2 + x3·¬x2·¬x1 + ¬x3·¬x1`（互いに素なキューブ3本）に適用する。
f の真になる入力（x3 x2 x1）は {000, 010, 100, 110, 111} の5つである。最上位変数を x3 とする。

1. f0 = f|x3=0 = ¬x1、f1 = f|x3=1 = ¬x1 + x2
2. isop0 の対象は f0 ∧ ¬f1 = 0 なので、isop0 = ∅（g0 = 0）
3. isop1 の対象は f1 ∧ ¬f0 = x1·x2、上限は f1 = ¬x1 + x2。これを覆う素項は x2 なので isop1 = {x2}（g1 = x2）
4. 残り L* = (f0 ∧ ¬g0) ∨ (f1 ∧ ¬g1) = ¬x1 ∨ (¬x1 ∧ ¬x2) = ¬x1、上限 U* = f0 ∧ f1 = ¬x1。よって isop* = {¬x1}
5. 結果は `x3·x2 + ¬x1`（**2項**）。元の3項より少なく、5つの入力を過不足なく覆う。

### 2.5 BDDと相性がよい理由

【論文】§4.3より。

- f0, f1 は BDD の子ノードとして**定数時間**で得られる。
- 冗長なノードは縮約済みなので、無駄な展開が自然に省かれる。
- 部分関数がトートロジー（常に1）と分かれば、再帰を打ち切れる。
- 実行時間は「BDDの大きさ × 出力した積項の数」にほぼ比例した、と報告されている（厳密な計算量は示されていない）。
- 従来のキューブ集合を直接操作する方法（Morreale、Espresso、MINI）は、トートロジー判定や反転に時間がかかる。

CUDDでは、積項の集合を**ZDD**で持つ。BDD変数 i に対し、ZDD変数を2つ使う
（`2i` と `2i+1`。一方が正リテラル、他方が負リテラル）【CUDDの関数説明より】。
ZDDで持つため、積項が多くても記憶量が小さくて済む。

### 2.6 論文の実験結果

【論文】§5・表1〜表4より。

- ESPRESSOより**10倍以上速い**（大規模例）。表1の例：mult6はISOPが26.7秒、ESPRESSOが1126.2秒。
- c432・c880（最大60入力）は、ESPRESSOではフラット化（キューブ化）自体ができなかったが、ISOPは生成できた（c880は114,299キューブ・1,986,014リテラル、約1096秒）。
- 積項数・リテラル数は、ESPRESSOより**0〜20%大きい**範囲に収まり、リテラル数が2倍を超えた例はなかった。
- 変数順序でBDDのサイズは大きく変わるが、出力される積項数・リテラル数はほとんど変わらなかった（表2）。ただし、実行時間とメモリは変数順序の影響を受ける。
- 論文のベンチマークで確認できる最大の入力数は60である。**「数百変数でも動く」という記述は論文にはない**。

### 2.7 Quine–McCluskey・Espressoとの比較

| | Quine–McCluskey（厳密） | Espresso | ISOP（Minato-Morreale） |
|---|---|---|---|
| 目的 | 最小被覆 | 少ない積項（ヒューリスティック） | 素項冗長な被覆 |
| 最小性 | 保証あり | 保証なし | 保証なし |
| 入力形式 | 最小項・全素項 | キューブ列（PLA） | BDD |
| 規模の限界 | 変数が多いと全素項の列挙と被覆問題が破綻する | キューブ数が多いと遅い（【論文】c432・c880は未完） | BDDが小さければ大規模でも可 |
| 解の品質 | 最良 | ISOPより0〜20%小さい傾向【論文】 | Espressoより少し大きい傾向【論文】 |

- Quine–McCluskeyの規模の目安（古典的な表形式で十数〜二十変数程度）は一般知識であり、この資料のために試してはいない【未確認】。
- 厳密解の可否を決めるのは入力数ではなく、**その故障の検出関数が実際に依存するPI数（サポート）**であると考えられる【推論】。実測のサポート数の分布は §4.3 に示す。
- Espressoは今回試していない【未確認】。ISOPの出力（小さい）をEspressoへ渡して後処理する構成は筋がよいと考えるが、効果は未検証である【推論】。

## 3. 本システムとの対応

### 3.1 現行の流れ

```
SAT(CaDiCaL) → XID(ドントケア識別) → キューブ文字列('0'/'1'/'X') → 禁止節を追加 → 繰り返し
                                                  ↓ UNSATまたは-limit到達
                                    CubeSet → RunBDD(): キューブをOR結合 → 検出確率 FDP
```

`RunBDD()`（`src/fdp/bdd/probability.c`）は、**キューブ文字列だけ**からBDDを作る。回路そのもののBDDは作らない。

### 3.2 ISOPの入力となる関数

ISOPに渡すのは、**列挙済みキューブの和集合 f**（その故障を検出するPI割当ての集合）である。
`RunBDD()` が作る `finalBdd` と同じものである。

- 変数は全PI（`n_pi`）だが、f が実際に依存するのは故障周辺のPIだけで、BDDのノード数は小さい場合が多い。
- 列挙が完了していない故障（`complete=0`）では、f は真の検出関数の一部（下界）になる。そのISOPは真の最小の目安にならないので、**完了した故障だけ**を扱う。

### 3.3 比較の見方

- キューブ1本は含意項なので、ISOPの素項もそのまま「テストキューブ」として成立する（定義から）。
- 現在のキューブ集合は、禁止節による列挙のため素項とは限らず、重なりや分割が残る。
- ISOPの積項数 ≥ 真の最小被覆数。したがって積項数は「最小に近い値の上界」である【推論】。
- SATの1回の呼び出しで素項が1本得られるわけではないため、ISOPの本数がそのまま達成可能な生成回数とは限らない【推論】。あくまで比較の物差しである。

## 4. 試験実装と実測

### 4.1 試験の内容

付録Aのツール `isop_probe.c`（約110行）を作り、既存の保存キューブに適用した。

1. 保存キューブ（0/1/X）を1本ずつBDD化してORで束ね、f を作る。
2. BDD変数をsifting（並べ替え）で縮め、ZDDの変数順をBDDのレベル順に合わせる。
3. `Cudd_zddIsop(f, f, &z)` で ISOP を計算する。
4. 検証：(a) 返ったBDDが f と一致すること。(b) ZDDから取り出した積項を文字列化し、そこから作り直したBDDが f と一致すること。

- 対象: `output/saf/limit300/cube/b15/`（ITC99 b15、SAF、`-limit 300`、`-cube_fdp_max 0.0003`、485入力）。
  列挙完了（`complete`）の891故障のうち883故障で計算できた。
- 検証(a)(b)は883件すべてで一致した（不一致0件）。
- 計算は8並列で実行し、siftingを含む。時間は並列の干渉を含むため目安である。

### 4.2 結果

【実測】

| | 元のキューブ | ISOP |
|---|---|---|
| 積項数の合計 | 126,960 | 27,045（21.3%） |
| リテラル数の合計 | 2,925,521 | 575,574（19.7%） |

- 883故障のうち、積項が減ったのは873故障、同数は10故障。半分以下になったのは755故障、1割以下は294故障。
- 元のキューブが100本以上の587故障に限ると、115,713本 → 22,992本（19.9%）。
- 計算時間（8並列・sifting込み）: 中央値0.25秒、95%点9.0秒、99%点21秒、最大82秒。
- 120秒以内に終わらなかったのは8故障（BDDが大きい故障と見られる【推論】）。

実例（`U7284_sa1`）：元の300本が**4本**になった（検証済み）。4本はいずれも19リテラルで、
互いの違いは次の2か所だけである。

- `INSTQUEUE_REG_15__1__SCAN_IN`・`INSTQUEUE_REG_15__0__SCAN_IN` が、2本は両方0、残り2本は両方1。
- `INSTQUEUEWR_ADDR_REG_3__SCAN_IN` が1か、`INSTQUEUEWR_ADDR_REG_2__SCAN_IN` が1か（どちらか一方が1）。

2×2で4本になる。19リテラルのうち、16個は4本で共通である（違うのは上の3リテラルだけ）。

一方、元のキューブの先頭3本は26・21・27リテラルで、ISOPの素項が使わないPI（PI位置12・28・251・255・276・277・421・424）まで
値を固定している。XIDで落としきれていないPIがあり、同じ素項が細かいキューブに割れて並んでいる、と読める【推論】。

### 4.3 サポート（関数が依存するPI数）

【実測】サポート数ごとの、元のキューブ数とISOP積項数。

| サポート数 | 故障数 | 元のキューブ | ISOP |
|---|---|---|---|
| 11〜20 | 67 | 12,369 | 231 |
| 21〜30 | 282 | 47,611 | 3,045 |
| 31〜50 | 224 | 13,454 | 4,528 |
| 51〜100 | 54 | 8,656 | 3,431 |
| 101以上（最大201） | 256 | 44,870 | 15,810 |

- サポートが小さい故障ほど圧縮率が高い（サポート30以下は349故障で、59,980本 → 3,276本）。
- サポートが30以下の故障なら、厳密な最小化（Quine–McCluskey系）も試せる可能性がある【推論・未検証】。

### 4.4 この結果が言えること・言えないこと

- 言えること: 今のSAT+XIDが出すキューブには、**この対象の故障では**大きな圧縮余地がある（ケース1に相当）。
- 言えないこと:
  - 生成回数が非常に多い難しい故障でも同じ割合になるか。
  - ISOPが真の最小にどれだけ近いか（Quine–McCluskeyやEspressoとの比較をしていない）。
  - 8故障は未完了であり、BDDが大きい故障の傾向は取れていない。

## 5. コード改変案

### 5.0 実装（`-isop`）

案A・案Bの検討後、`-calc_f` と同じ作りで `baseline` から分岐したブランチに実装した。

| 項目 | 内容 |
|---|---|
| 指定 | `-isop`（値なし、既定OFF）。`-cube <directory>` が必須で、なければ `COMMAND ERROR: -isop requires -cube` で終了する |
| 実行時点 | 全故障のFDP計算・ログ出力が終わった後、`main.c` から `RunIsop()` を1回呼ぶ。計測時間には含めない |
| 入力 | `-cube` のディレクトリの `*_sa0_cube.txt`、`*_sa1_cube.txt`、`*_STR_cube.txt`、`*_STF_cube.txt` のみ（名前順に1ファイルずつ）。PI数は実行中の回路の値を使う |
| 完了・未完了 | 保存されたものをそのまま扱う。何を保存するかは既存の `-cube_include_incomplete on\|off` で決まる。CSVの `complete` 列で区別する |
| 出力 | `-fdp` の隣の `<名前>_isop.csv`。列は `net_name,f_type,cube_cnt,complete,isop_cnt,cube_lit,isop_lit` |
| 独立性 | `analysis.c`・共有BDDマネージャには触れない。故障ごとに専用の `DdManager` を作る。追加は `src/isop/` のみで、既存ファイルの変更は `main.c`（呼び出し1か所）と `options.[ch]`（`-isop` の解釈と `-cube` の確認）だけ |
| 確認 | `tests/isop_check.py`（CTest名 `isop`）。保存キューブを真理値表に展開し、独立に `最小被覆の積項数 ≤ isop_cnt ≤ 保存キューブ数` を確認する（SAF・未完了を含む場合・TDF）。 |

【実測】b15の保存キューブ（891故障）に適用すると、**128,480本 → 27,724本**、リテラル数 2,957,256 → 588,869になった。
全故障で返ったBDDが元の関数と一致した（不一致時は失敗として終了する）。逐次で約41秒だった。
c17aのFDP CSVは `-isop` の有無で変わらず、`tests/expected/saf/c17a_result.csv` と一致した。

以降の§5.1〜5.3は、実装前の検討記録である。

### 5.1 方針

`CLAUDE.md` の方針により、**本番バイナリに研究用の計測・検証フックを混ぜない**。
したがって、まず本体に触らない独立ツールとして作る（案A）。本体内で処理したい場合は
`verification` ブランチ側で行う（案B）。

### 5.2 案A：独立ツール（推奨）

`src/` は変更しない。保存済みの `-cube` 出力を読む。

**追加するファイル**

| ファイル | 内容 |
|---|---|
| `tools/isop/isop_tool.c` | 付録Aを元にした本体。下記の拡張を含める |
| `tests/isop_tool_check.py` | c17aでツールを動かして結果を照合する回帰テスト |
| `docs/isop_minimization.md` | この資料 |

**変更するファイル**

| ファイル | 変更 |
|---|---|
| `CMakeLists.txt` | `option(FDP_BUILD_ISOP_TOOL OFF)` を追加し、ONのときだけ `isop_tool`（`cudd gmp m` をリンク）を作る。`main_release`・`main_debug` の `SOURCES` には入れない |
| `docs/testing.md` | ISOPツールの検証手順を1段落追記 |
| `README.md` | 詳細資料へのリンクを1行追加 |

**付録Aからの拡張点**

1. 入力数 `n_pi` は引数ではなく、`-cube` ディレクトリの管理ファイル `.fdp-cube-output` の `# inputs` から読む（TDFは展開後のPI数になるため、取り違えを避ける）。
2. 故障名は、ファイル名ではなく1行目（信号名＋タブ＋故障種別）から取る（ファイル名は`%HH`で符号化されている）。
3. 結果をCSVで出す。`output/{saf,tdf}/<条件>/isop/` に保存する（`CLAUDE.md` の出力先規約に合わせる）。
   列の案：`net_name,f_type,cube_cnt,isop_cnt,lit_in,lit_isop,support,bdd_nodes,zdd_nodes,sec,status`
   （`status` は `ok` / `incomplete_input` / `timeout` など）。
4. 時間制限（BDDの肥大対策）を入れ、超えたら `timeout` として続行する。
5. 任意で、ISOPの積項を `0/1/X` のテキストやPLA形式で保存する（Espressoなどへ渡すため）。

**回帰テスト（案）**

- c17aで本体を `-cube` つきで実行し、ISOPツールを通す。
- ISOPのminterm数 ÷ 2^n が、FDP CSVの `fdp` に一致することを確かめる。
- `isop_cnt ≤ cube_cnt` を確かめる。
- 期待値は実行結果で上書きしない（`CLAUDE.md`）。結果は新しい出力先に保存する。

**生成回数の多い故障への適用**

- `-limit` を省略（無制限）して全列挙し、`-cube` で保存する。`-cube_fdp_max` で低FDPの故障に絞れる。
- ツールはキューブを1本ずつ読んでBDDに足すので、メモリはキューブ数ではなくBDDの大きさで決まる。ただしテキストのサイズ（1本485文字×本数）が大きくなる点は注意が必要。

### 5.3 案B：本体内で計算する（`verification` ブランチ向け）

保存を介さず、列挙直後に計算する案。変更点は次のとおり。

| 箇所 | 変更 |
|---|---|
| `src/fdp/bdd/isop.c`・`isop.h`（新規） | `RunISOP(DdManager*, int nvars, const CubeSet*, IsopStats*)` を実装する。f を作る処理は `RunBDD()` の `parseCube` と同等 |
| `src/fdp/analysis.c:53` `EmitFaultResult()` | `RunBDD()` の後で `RunISOP()` を呼び、`IsopStats` を出力へ渡す |
| `src/fdp/analysis.c:79-81` | 共有の `bdd_manager` は `Cudd_AutodynEnable(..., CUDD_REORDER_SIFT)` で自動並べ替えが有効。ISOPの直前に、ZDD変数順をBDDのレベル順へ合わせ直す必要がある（付録Aの `Cudd_zddShuffleHeap` の処理）。または、ISOP専用に新しいマネージャを使う（付録Aの方式。こちらが単純） |
| `src/fdp/worker_pool.c` | 並列時、ワーカーの `IsopStats` を親へ送る経路が必要（CSVの行と同様に、故障順を保って親が書く） |
| `CMakeLists.txt` | `isop.c` を `verification` 用のターゲットだけに登録する |

注意：

- 共有マネージャは `Cudd_Init(0, 0, ...)` で変数が遅延生成される。`Cudd_zddVarsFromBddVars(m, 2)` はBDD変数が揃ってから呼ぶ必要がある。
- 並列出力の経路を足すため、案Aより変更が大きい。まず案Aで知見を得てから検討するのがよい。
- 既存のFDP CSV（`net_name,f_type,fdp`）は変えない。ISOPは別ファイルに出す。

### 5.4 突き合わせ解析（案・未実装）

ケース1の「余分なキューブ」を特定する解析。実装していないため、方針のみ示す。

1. 生成キューブ c と ISOP積項 p について、`c ⊆ p`（p が持つ全リテラルを c も持つ）かを調べる。リテラル比較だけで判定できる。
2. 各 p に包含される c の本数を数える。本数が多い p は「同じ素項が細かく割れている」ことを示す。
3. c が持ち、p が持たないリテラルを、PIごとに集計する。集計が多いPIは「XIDが落としきれていない入力」の候補になる。
4. どの p にも単独では含まれない c は、複数の素項にまたがって覆われている。件数を数える。

この集計が、「どのようなテストキューブの求め方に改めるか」を考える材料になる【推論】。

## 6. 注意点と未確認事項

- **変数順序**: 試験ツールが止まったのは、固定の変数順でBDDを作った段階だった（ISOP計算やZDDではない）。BDD構築中に自動sifting（本番の `RunBDD()` と同じ設定）を有効にすると、891故障すべてが1故障あたり最大約0.6秒で完了した（試験ツールの段階別計測）。§4.1・4.2の「8故障未完了」は、この設定の差による。なお、ZDDの変数順をBDDと揃えない場合の挙動は試していない【未確認】。
- **偏った対象**: §4.4のとおり、対象はFDPの小さい（0.0003以下）・キューブ300本以下で完了した故障である。
- **TDF**: PIは時刻展開後の順序になる。`# pi` の順を使う。TDFでの試験はしていない【未確認】。
- **CUDDの実装元**: `cuddZddIsop.c` の作者はIn-Ho Moonで、ソースにMinato論文の引用は見当たらない。論文のアルゴリズムと同じ区間 [L,U] 形の再帰である点は確認したが、論文の実装そのものではない。
- **Espresso・厳密最小化との比較は未実施**: ISOPが真の最小にどれだけ近いかは、小さい故障で比較する必要がある。

## 付録A：試験ツールのソース

次の手順でビルドして使う（リポジトリ直下から。`libcudd.a` は同梱のものを使う）。

```bash
gcc -O2 -Wall -fcommon \
  -I external/cudd -I external/cudd/cudd -I external/cudd/util -I external/cudd/mtr -I external/cudd/epd \
  -o isop_probe isop_probe.c -Lexternal/cudd/cudd/.libs -lcudd -lm

# 入力数は .fdp-cube-output の「# inputs」の値
./isop_probe 485 output/saf/limit300/cube/b15/U7284_sa1_cube.txt
./isop_probe -v 485 <cubefile>      # ISOPの積項(0/1/X)も表示
```

```c
/* isop_probe.c : 保存済みテストキューブ(-cube出力)のISOP(素項冗長でない積和形)を求めて比較する。
 *
 * 使い方: isop_probe [-v] [-nosift] <n_pi> <cubefile>...
 *   -v       ISOPの積項を 0/1/X 文字列で標準出力へ出す
 *   -nosift  BDD変数の並べ替え(sifting)を行わない
 * 出力列: file cubes isop lit_in lit_isop supp bddNode zddNode sec
 *   cubes/lit_in  : 入力キューブの本数/リテラル数, isop/lit_isop : ISOPの積項数/リテラル数
 *   supp          : 関数が実際に依存するPIの数, bddNode/zddNode : BDD/ZDDのノード数
 * 完了(complete)のファイルだけを扱う。未完了は関数が不完全なので対象外。 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "cudd.h"

static double now(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

/* '0'/'1'/'X' 文字列(長さn)を積項のBDDにする */
static DdNode* cube_bdd(DdManager* m, const char* s, int n, long* lits) {
    DdNode* c = Cudd_ReadOne(m); Cudd_Ref(c);
    for (int i = 0; i < n; i++) {
        if (s[i] == 'X' || s[i] == '-') continue;
        DdNode* v = Cudd_bddIthVar(m, i);
        DdNode* l = (s[i] == '1') ? v : Cudd_Not(v);
        DdNode* t = Cudd_bddAnd(m, c, l); Cudd_Ref(t);
        Cudd_RecursiveDeref(m, c); c = t; (*lits)++;
    }
    return c;
}

int main(int argc, char** argv) {
    int verbose = 0, sift = 1, a = 1;
    for (; a < argc && argv[a][0] == '-'; a++) {
        if (!strcmp(argv[a], "-v")) verbose = 1;
        else if (!strcmp(argv[a], "-nosift")) sift = 0;
    }
    if (argc - a < 2) { fprintf(stderr, "usage: %s [-v] [-nosift] n_pi files...\n", argv[0]); return 1; }
    int n = atoi(argv[a++]);

    for (; a < argc; a++) {
        FILE* fp = fopen(argv[a], "r");
        if (!fp) { perror(argv[a]); continue; }
        /* ファイルごとに新しいマネージャを作る(ZDDの変数順をBDDと確実に揃えるため) */
        DdManager* m = Cudd_Init(n, 2 * n, CUDD_UNIQUE_SLOTS, CUDD_CACHE_SLOTS, 0);
        Cudd_zddVarsFromBddVars(m, 2);          /* 変数i: ZDD変数2i=正リテラル, 2i+1=負リテラル */

        char* line = NULL; size_t cap = 0; int ln = 0, complete = 0, cubes = 0;
        long lit_in = 0;
        DdNode* f = Cudd_ReadLogicZero(m); Cudd_Ref(f);
        while (getline(&line, &cap, fp) > 0) {
            ln++;
            line[strcspn(line, "\r\n")] = 0;
            if (ln == 2) { complete = !strcmp(line, "complete"); continue; }
            if (ln < 3 || (int)strlen(line) != n) continue;
            DdNode* c = cube_bdd(m, line, n, &lit_in);
            DdNode* t = Cudd_bddOr(m, f, c); Cudd_Ref(t);
            Cudd_RecursiveDeref(m, f); Cudd_RecursiveDeref(m, c); f = t; cubes++;
        }
        fclose(fp); free(line);
        const char* base = strrchr(argv[a], '/'); base = base ? base + 1 : argv[a];
        if (!complete) { Cudd_RecursiveDeref(m, f); Cudd_Quit(m); continue; }

        double t0 = now();
        if (sift) {
            Cudd_ReduceHeap(m, CUDD_REORDER_SIFT, 0);
            /* ZDDの変数順をBDDのレベル順に合わせる(ISOPの前提) */
            int* zp = malloc(sizeof(int) * 2 * n);
            for (int i = 0; i < n; i++) {
                int lv = Cudd_ReadPerm(m, i);
                zp[2 * lv] = 2 * i; zp[2 * lv + 1] = 2 * i + 1;
            }
            Cudd_zddShuffleHeap(m, zp); free(zp);
        }
        DdNode* z = NULL;
        DdNode* g = Cudd_zddIsop(m, f, f, &z);  /* L=U=f : ドントケアなしのISOP */
        if (!g) { fprintf(stderr, "isop failed: %s\n", base); return 1; }
        Cudd_Ref(g); Cudd_Ref(z);
        double dt = now() - t0;
        if (g != f) { printf("MISMATCH(bdd) %s\n", base); return 2; }

        /* 積項を取り出し、文字列から作り直したBDDが f と一致することも確かめる */
        int isop_cubes = 0; long lit_isop = 0;
        DdNode* back = Cudd_ReadLogicZero(m); Cudd_Ref(back);
        char* str = malloc(n + 1);
        DdGen* gen; int* path;
        Cudd_zddForeachPath(m, z, gen, path) {
            for (int i = 0; i < n; i++)
                str[i] = path[2 * i] == 1 ? '1' : path[2 * i + 1] == 1 ? '0' : 'X';
            str[n] = 0;
            if (verbose) printf("%s\n", str);
            DdNode* c = cube_bdd(m, str, n, &lit_isop);
            DdNode* t = Cudd_bddOr(m, back, c); Cudd_Ref(t);
            Cudd_RecursiveDeref(m, back); Cudd_RecursiveDeref(m, c); back = t;
            isop_cubes++;
        }
        free(str);
        if (back != f) { printf("MISMATCH(cubes) %s\n", base); return 3; }

        printf("%-44.44s %7d %7d %8ld %8ld %5d %8d %8d %7.3f\n",
               base, cubes, isop_cubes, lit_in, lit_isop,
               Cudd_SupportSize(m, f), Cudd_DagSize(f), Cudd_zddDagSize(z), dt);
        Cudd_RecursiveDeref(m, back); Cudd_RecursiveDeref(m, f);
        Cudd_RecursiveDeref(m, g); Cudd_RecursiveDerefZdd(m, z);
        Cudd_Quit(m);
    }
    return 0;
}
```

## 付録B：参考文献

- Minato, S., "Fast Generation of Prime-Irredundant Covers from Binary Decision Diagrams," IEICE Trans. Fundamentals, E76-A(6), pp. 967-973, 1993.
- Morreale, E., "Recursive Operators for Prime Implicant and Irredundant Normal Form Determination," IEEE Trans. Comput., C-19(6), pp. 504-509, 1970.
- Brayton, R. K., et al., "Logic Minimization Algorithms for VLSI Synthesis," Kluwer, 1984（Espresso）。論文の参考文献(7)による。

