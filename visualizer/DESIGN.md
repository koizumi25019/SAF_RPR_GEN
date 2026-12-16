# コード可視化システム 設計書

SAF_RPR_GEN の `src/` を、処理フロー → 機能 → ファイル → 関数 → ソースコードの順に
ブラウザ上でたどれる静的Webアプリ（GitHub Pages）として公開するための設計書。
**後続の実装担当（Codex）がこの文書だけで実装を始められること**を目的とする。

- 状態: P0〜P6実装済み。P7（関数内部の制御フロー解析）は今回対象外。本体・baseline・公開設定は変更していない。検証はREADME.md / REVIEW.mdを参照。
- 作業ブランチ: `feature/code-visualizer`（`baseline` の 6433caa から分岐）
- 本文中の表記
  - **【実測】** 本設計のために Doxygen 1.9.8 / Graphviz 2.43 を実際に走らせて確認した事実
  - **【推論】** 実測・一次資料の確認をしておらず、設計者の推測に基づく内容。実装時に検証する
  - **【未確認】** 外部ライブラリの仕様など、記憶に基づく記述。実装時に公式資料で確認する

---

## 0. 要約

| 項目 | 決定 |
|---|---|
| 解析 | Doxygen(XML+HTML) → 自作アナライザ（TypeScript, Node）→ 静的JSON |
| 描画 | React + `@xyflow/react`（React Flow）+ Vite + TypeScript |
| レイアウト | クライアント側で `@dagrejs/dagre`（軽量・モバイル向き）。Graphviz は Doxygen のコールグラフ生成と静的SVG出力に使う |
| 日本語説明 | `visualizer/content/` のYAML。ソース（`src/`）は一切変更しない |
| 不整合検知 | 説明ごとに「関数本体ハッシュ」と「主張する呼び出し先」を持たせ、CIで解析結果と照合 |
| 配信 | GitHub Actions → GitHub Pages（`baseline` へのpushで自動更新） |
| 追跡性 | 解析対象コミットSHAを `meta.json` に記録し、画面・GitHubリンクに反映 |
| 本体への影響 | 追加は `visualizer/` と `.github/workflows/visualizer.yml` のみ |

---

## 1. 既存資産の調査結果

### 1.1 リポジトリの構成【実測：ファイル・コード確認】

| 対象 | 内容 | 可視化での扱い |
|---|---|---|
| `src/` | C11、62ファイル（`.c` 36本・`.h` 26本）、計8,644行。CMake の `SOURCES` と `src/**/*.c` は**完全一致**（差分なし） | 解析対象 |
| `CMakeLists.txt` | `main_debug`/`main_release` と CTest。ビルドに外部依存は CaDiCaL・CUDD・GMP | 解析対象ファイルの一覧源として読む（読むだけ。変更しない） |
| `docs/architecture.md` | 処理全体の Mermaid フローチャートと、故障単位パイプライン5段階の説明 | **概念フローの原本**。`content/flows/` の元ネタにする |
| `docs/transition_fault.md` ほか | LOC励起・正常CNF範囲限定・並列化などの仕様 | 各機能ページから GitHub 上のリンクで参照（取り込まない） |
| `CLAUDE.md` | 回帰は `net_name,f_type,fdp` で比較、期待値の自動上書き禁止、**本番バイナリに研究用フックを混ぜない** | 可視化は本体に何も足さない根拠 |
| `.archify/sequence-fault-pool-…/` | archify 3.2.0 が生成した「`-jobs N` の親子プロセス並列」シーケンス図（単体HTML 約850KB）と、その入力 `candidate.json`（参加者4・メッセージ20、`src/fdp/worker_pool.c` の行範囲付き、リビジョン `3a9efde…`） | §1.4 参照。再利用する |
| `.gitignore` | `[Bb]in/` `[Oo]ut/` `[Dd]ebug/` `[Rr]elease/` `*.log` `node_modules/` など | **落とし穴**（§3.3）。`visualizer/` 配下にこれらの名前を使わない |
| `.gitattributes` | `* text=auto`、`/output/** -text` | `visualizer/` は既定の `text=auto` のまま |
| `.gitmodules` | `external/cadical`, `external/cudd`（サブモジュール） | 解析対象外。**CIでサブモジュールを取得しない** |

リポジトリは公開（`gh api` の `private: false`）、既定ブランチは `baseline`。
公開リポジトリなので GitHub Pages を無料で使える【推論：料金体系の公式確認はしていない】。

### 1.2 Doxygen による試験解析の結果【実測】

`INPUT=src`, `EXTRACT_ALL=YES`, `EXTRACT_STATIC=YES`, `GENERATE_XML=YES`,
`HAVE_DOT=YES`, `CALL_GRAPH=YES`, `CALLER_GRAPH=YES` で実行（所要 約9秒）。

| 観測 | 値 | 設計への影響 |
|---|---|---|
| `memberdef kind="function"` 件数 | 431 | 宣言（`.h`）と定義（`.c`）が**別IDで二重に**現れる。**統合が必須** |
| 統合後の関数数 | **320**（うち `static` 208） | 規模は小さい。全データを1つのJSONに載せても数百KB |
| 呼び出し関係（統合後） | **442辺**。`references` 全3,065件のうち関数宛は644件、残りは変数・マクロ・構造体メンバ | `references` から**関数IDに解決できるものだけ**を辺にする |
| 自己再帰 | `ComputeLevelOf`, `que2_qsort` の2関数 | 自己ループ辺として描かず、ノードの `recursive: true` で表す |
| 複数関数にまたがる循環 | **なし**（強連結成分は全て1要素） | ただし将来のため、SCC検出は実装する |
| 呼び出し元を持たない関数 | `main`, `xid_alloc_mem`, `xid_alloc_con` | 後者2つは関数ポインタ等で参照されている【推論】。孤立ノードとして扱わず「参照のみ」を調べる |
| Doxygen の `briefdescription` が非空 | **0件 / 431件** | ソースのコメントは `/* … */` で、Doxygen文書コメント（`/** */`）ではないため抽出されない。**Doxygenの説明文は当てにできない** |
| 定義直前にコメントがある関数 | **164 / 317**（`.c` 定義のみ、直前の空行を除いて `*/` または `//` で終わるもの） | アナライザが自前で直前コメントを抽出し「ソースコメント」として表示する（§4.4）。日本語解説とは別物として扱う |
| 外部ライブラリ呼び出し | `ccadical_*`, `Cudd_*`, `mpf_*` 等は**辺に現れない**（`external/` を入力に含めないため） | 外部呼び出しは別途トークン走査で補う（§4.5） |
| 関数ポインタ | `xid_fimp[]`, `xid_bimp[]`, `xid_fsim` の表、`FaultTask`/`FaultFinish` など | 間接呼び出しは**静的に解決できない**（§4.6） |
| 出力サイズ | HTML 37MB（PNGグラフ込み）、XML 4.4MB | Pages の配信は問題ない規模。SVG化・TREEVIEW無効化で調整（§4.2） |
| 警告 | 48行（主に `cnf.h` の `@param` 不足） | 警告は致命にしない。件数だけ `meta.json` に記録 |

Doxygen の HTML 上のリンク規則【実測】:
XML の `refid = <compound>_1<anchor>` は HTML では `<compound>.html#<anchor>` に対応する
（例: XML `analysis_8c_1a0740847a…` → `analysis_8c.html#a0740847a…`）。
コールグラフ画像は `<compound>_<anchor>_cgraph.{png,svg}` / `_icgraph.*`（呼び出し元）。

### 1.3 Doxygen設定の既定値（`doxygen -g` で確認）【実測】

`HTML_COLORSTYLE = AUTO_LIGHT`、`DOT_IMAGE_FORMAT = png`、`XML_PROGRAMLISTING = YES`、
`DOT_GRAPH_MAX_NODES = 50`、`INTERACTIVE_SVG = NO`。
HTML をダークモード対応にする設定値（`TOGGLE` 等）は 1.9.8 で受理されるか未検証【未確認】。実装時に `doxygen -g` の出力で確認する。

### 1.4 `.archify/` の再利用方針

- 既存の `fault-pool.html` は**そのまま静的資産として配信**し、`fdp/worker_pool.c` のファイル画面と
  「並列実行」の概念フローから「詳細シーケンス図」としてリンクする（`<iframe sandbox>` ではなく新規タブを既定とする）。
  理由: 単体HTML約850KBで、スマホではiframe内の操作が窮屈なため【推論】。
- `candidate.json` の `participants[].sources`（ファイル・行範囲）と `messages` の日本語ラベルは、
  `FaultPoolRun` / `worker_loop` などの**日本語解説の初稿材料**として使える。取り込み時は人が確認し、
  `status: draft` で `content/` に転記する（自動転記はしない）。
- `candidate.json` のリビジョンは `3a9efde…`。行番号は現在の `baseline` とずれている可能性があるため、
  §7 の不整合検知（関数本体ハッシュ）と同じ仕組みで「行範囲がずれていないか」を CI で警告する。
- `.archify/` 自体は変更しない。コピーして配信するのみ（ビルド時に `dist/archify/` へ）。

---

## 2. 全体アーキテクチャ

```mermaid
flowchart LR
  subgraph Source["入力（読み取り専用）"]
    SRC["src/**/*.c, *.h"]
    CM["CMakeLists.txt<br/>（SOURCES一覧）"]
    ARC[".archify/**/*.html"]
  end
  subgraph Content["人が書く（visualizer/content/）"]
    FEAT["features.yaml<br/>機能の分類"]
    FLOW["flows/*.yaml<br/>概念フロー"]
    DESC["descriptions/*.yaml<br/>日本語解説"]
  end
  subgraph Analyze["analyzer（Node, ビルド時）"]
    DOX["Doxygen<br/>XML + HTML"]
    GV["Graphviz (dot)<br/>コールグラフ"]
    EXT["extract<br/>関数・辺の抽出と正規化"]
    VAL["validate<br/>説明と解析結果の照合"]
  end
  subgraph Out["生成物（Git管理しない）"]
    JSON["graph.json / flows.json /<br/>content.json / search-index.json /<br/>src/*.json / meta.json"]
  end
  subgraph App["web（React + React Flow）"]
    UI["静的SPA（dist/）"]
  end
  SRC --> DOX
  DOX --- GV
  DOX --> EXT
  CM --> EXT
  SRC --> EXT
  FEAT --> EXT
  FLOW --> EXT
  DESC --> VAL
  EXT --> VAL
  EXT --> JSON
  VAL --> JSON
  JSON --> UI
  DOX -->|HTML| UI
  ARC --> UI
  UI --> GHP["GitHub Pages"]
```

### 2.1 設計原則

1. **本体に触れない**: `src/` `tests/` `input/` `output/` `external/` `docs/` `CMakeLists.txt` `CLAUDE.md` を変更しない。
   Doxygen の出力先は `visualizer/.cache/`（Git管理外）。CI で追加ガードを置く（§12.5）。
2. **事実と解説を分離する**: 呼び出し関係・位置・コードは**機械が生成した事実**、日本語説明と概念フローは**人が書いた主張**。
   UI でも見た目を分け、主張が事実と食い違えば検出する（§7）。
3. **静的解析と概念フローを混ぜない**: 別データ・別スタイル・別ビュー（§6.3）。
4. **解析不能を隠さない**: 間接呼び出し・外部呼び出し・未解決参照を「？」「外部」ノードとして明示する。
5. **ビルド時に重い処理、実行時は軽く**: Doxygen/Graphviz/ハッシュ計算はCIで行い、ブラウザは静的JSONを読むだけ。
6. **決定的な生成物**: `meta.json` 以外のJSONはキーと配列をソートして出力し、同じ入力から同じバイト列になるようにする（回帰テストのため）。
7. **自動上書きしない**: 日本語説明のハッシュ更新は人がコマンドで明示的に行う（`CLAUDE.md` の期待値方針と同じ考え方）。

---

## 3. ディレクトリ構成

### 3.1 `visualizer/` 以下

```text
visualizer/
  DESIGN.md                  本書
  README.md                  使い方（P0で作成）
  package.json               ルート（npm workspaces は使わず単一package）
  package-lock.json
  tsconfig.json
  tsconfig.node.json
  vite.config.ts
  eslint.config.js
  .gitignore                 .cache/ dist/ public/data/ など（ルートの .gitignore は変更しない）
  doxygen/
    Doxyfile                 §4.2
    layout.xml               （任意）Doxygen HTMLのナビゲーション整理
  content/                   人が書く・レビュー対象
    features.yaml            機能の定義とディレクトリ/ファイル/関数の割当
    externals.yaml           外部ライブラリ呼び出しの判定規則
    flows/
      overview.yaml          全体の概念フロー（docs/architecture.md 由来）
      pipeline-one-fault.yaml  1故障のパイプライン5段階
      parallel.yaml          並列実行（.archify へのリンク含む）
    descriptions/
      cli.yaml netlist.yaml fault.yaml cnf.yaml xid.yaml bdd.yaml
      fdp.yaml io.yaml coverage.yaml isop.yaml common.yaml
  analyzer/                  ビルド時ツール（TypeScript、tsx で実行）
    src/
      cli.ts                 エントリ: analyze / validate / accept / report
      config.ts              パス・定数
      git.ts                 SHA・ブランチ・dirty判定
      doxygen.ts             Doxygen実行とXML読み込み
      extract/
        functions.ts         memberdef → FunctionNode（宣言/定義の統合）
        calls.ts             references → Edge（call/ref の判別）
        externals.ts         外部呼び出しのトークン走査
        indirect.ts          間接呼び出しの検出
        comments.ts          直前コメントの抽出
        hash.ts              関数本体の正規化とハッシュ
        scc.ts               強連結成分・再帰判定
      content/
        load.ts              YAML読み込み・スキーマ検証
        resolve.ts           features/flows/descriptions を関数IDへ解決
        validate.ts          不整合検知（§7）
      emit/
        graph.ts             graph.json
        sources.ts           ソース分割JSON
        search.ts            検索索引
        meta.ts              meta.json
        report.ts            Markdown/JSONのレポート（CIのサマリ用）
      schema/                JSON Schema（生成物とYAMLの検証用）
    test/
      fixtures/              小さなCプロジェクトと、そのDoxygen XML（スナップショット）
      *.test.ts
  web/                       ブラウザアプリ
    index.html
    src/
      main.tsx
      app/                   App, routes, providers（theme, data）
      data/                  JSON読み込み・型・ストア
      graph/                 React Flow まわり
        GraphCanvas.tsx
        nodes/               ModuleNode, FileNode, FunctionNode, ConceptNode, ExternalNode, GhostNode
        edges/               CallEdge, RefEdge, ConceptEdge, IndirectEdge
        layout.ts            dagre ラッパ
        views.ts             ビューごとのグラフ構築（§6）
        expand.ts            展開・折りたたみ状態
      panels/
        DetailPanel.tsx      説明・呼び出し元/先・メタ情報
        CodePanel.tsx        ソース表示
        BottomSheet.tsx      モバイル用
      nav/
        Breadcrumb.tsx
        SearchBox.tsx
        Legend.tsx
      styles/                tokens.css, base.css, graph.css（CSS変数ベース）
      lib/                   githubLink.ts, doxygenLink.ts, router.ts
    test/                    vitest（コンポーネント・ロジック）
  e2e/                       Playwright
  scripts/
    check-scope.mjs          変更範囲ガード（§12.5）
  .cache/                    （Git管理外）Doxygen出力
  dist/                      （Git管理外）ビルド成果物
```

### 3.2 `visualizer/` の外に置くもの（これだけ）

| パス | 理由 |
|---|---|
| `.github/workflows/visualizer.yml` | GitHub Actions はこの場所以外のワークフローを読まない |

この段階では**作成しない**（設計のみ）。実装フェーズ P6 で追加し、`baseline` へのマージは人が判断する。

### 3.3 `.gitignore` の落とし穴【実測：ファイル確認】

ルート `.gitignore` に `[Bb]in/` `[Oo]ut/` `[Dd]ebug/` `[Rr]elease/` `[Ll]og/` `*.log` `node_modules/` がある。
`visualizer/` 配下に `bin/` `out/` `release/` `log/` といったディレクトリ・ファイル名を**作らない**。
生成物（`dist/`, `.cache/`, `web/public/data/`）は `visualizer/.gitignore` で除外する。ルートの `.gitignore` は編集しない。

---

## 4. 解析パイプライン

### 4.1 コマンド体系（`package.json` の scripts）

| コマンド | 内容 |
|---|---|
| `npm run analyze` | Doxygen 実行 → 抽出 → `web/public/data/*.json` 生成 |
| `npm run validate` | 日本語説明・概念フローと解析結果の照合（終了コードで CI を制御） |
| `npm run content:accept -- <id>...` | 指定関数の説明の `bodyHash` を現在値に更新（人が確認後に実行） |
| `npm run report` | カバレッジ・stale 一覧を Markdown で出力（CI の Job Summary 用） |
| `npm run dev` | `analyze` 済みデータで Vite 開発サーバ |
| `npm run build` | `analyze` → `validate` → `vite build` → Doxygen HTML・`.archify` を `dist/` に配置 |
| `npm test` / `npm run e2e` | vitest / Playwright |

### 4.2 Doxygen 設定（`visualizer/doxygen/Doxyfile`）

実測で動作した設定を基準にする。パスは `visualizer/` からの相対（CIでも同一）。

```text
PROJECT_NAME            = "SAF_RPR_GEN"
INPUT                   = ../src                 # 初期は src/ のみ
RECURSIVE               = YES
FILE_PATTERNS           = *.c *.h
EXCLUDE_PATTERNS        = */external/* */tests/* */input/* */output/*
STRIP_FROM_PATH         = ..                     # ファイルパスを src/... 形式にする
OPTIMIZE_OUTPUT_FOR_C   = YES
EXTRACT_ALL             = YES                    # 文書コメントのない関数も出す（現状ほぼ全て）
EXTRACT_STATIC          = YES                    # static関数が208/320
REFERENCES_RELATION     = YES
REFERENCED_BY_RELATION  = YES
SOURCE_BROWSER          = YES
GENERATE_XML            = YES
XML_PROGRAMLISTING      = NO                     # ソースは自前で配信するため不要（XML縮小）
GENERATE_HTML           = YES
GENERATE_LATEX          = NO
HAVE_DOT                = YES
CALL_GRAPH              = YES
CALLER_GRAPH            = YES
DOT_IMAGE_FORMAT        = svg                    # 拡大してもぼやけない。サイズは実装時に実測
DOT_GRAPH_MAX_NODES     = 100
DOT_CLEANUP             = YES
GENERATE_TREEVIEW       = NO                     # スマホで崩れやすいため（推論）。要確認
HTML_COLORSTYLE         = TOGGLE                 # 【未確認】1.9.8で有効か確認。不可なら AUTO_LIGHT
QUIET                   = YES
WARN_LOGFILE            = .cache/doxygen-warnings.log
OUTPUT_DIRECTORY        = .cache/doxygen
```

- `INPUT` は**ハードコードせず**、アナライザが `CMakeLists.txt` の `SOURCES` と `src/**/*.c` を比較し、
  不一致なら警告する（現状は完全一致【実測】）。ヘッダは `src/` 全体を読む。
- Doxygen は `src/` を**読むだけ**で、書き込みは `.cache/` のみ。
- バージョンは CI の `ubuntu-24.04` の apt 版（1.9.8）に合わせる。`meta.json` に実バージョンを記録する。
- 解析は**プリプロセッサを展開しない**（`ENABLE_PREPROCESSING` の既定は有効だが、外部ヘッダは入力外）。
  マクロ経由の呼び出しは辺にならない可能性がある【推論】。実装時に代表的なマクロ呼び出しで確認する。

### 4.3 抽出の規則（`analyzer/src/extract/`）

入力: `.cache/doxygen/xml/*_8c.xml`, `*_8h.xml`（compound `kind="file"`）。

**4.3.1 関数ノードの統合**

1. `memberdef[kind=function]` を全て読む。`location@bodyfile` と `@bodystart`/`@bodyend` を持つものが**定義**。
2. 統合キーは `(name, bodyfile)`。同名の `.h` 宣言は定義に統合し、宣言のIDも `aliases` に保持する（`references/@refid` の解決用）。
3. **ノードID**: `"<bodyfile>::<name>"`（例 `src/fdp/analysis.c::AnalyzeOneFault`）。
   `static` 関数が別ファイルで同名の場合もファイルが違うので衝突しない。
4. 取り出す属性: `name`, `file`, `line`（定義開始）, `bodyStart`, `bodyEnd`, `static`, `signature`（戻り値＋引数）,
   `doxygenRefid`（HTMLリンク用）, `isDeclared`（`.h` に宣言があれば公開API）。

**4.3.2 辺（呼び出し関係）**

1. 各定義の `references/@refid` を、(2)の `aliases` 経由で関数IDに解決する。解決できないもの（変数・マクロ・構造体メンバ）は捨てる。
2. 辺の種別は**ソース本文の走査**で決める（Doxygen の `references` は呼び出しと参照を区別しないため）:
   - コメント・文字列リテラルを除去した関数本体で、識別子の直後（空白可）に `(` があれば **`call`**
   - そうでなければ **`ref`**（関数ポインタ表への代入、引数としての受け渡し等。アドレス参照）
   - 同一ペアで両方あれば `call` を優先
3. 辺には `count`（本体中の出現回数）と、最初の出現行 `line` を持たせる（コード画面で呼び出し箇所へジャンプするため）。
4. 自己呼び出しは辺にせず `recursive: true`。多関数の循環は `scc.ts` で検出し、`sccId` を付与（UIは循環を点線の戻り辺で表示）。
5. 期待値（回帰テスト用）【実測】: 関数320・辺442・自己再帰2。±を許す範囲テストと、既知の辺（§12.2）の存在テストを置く。

### 4.4 ソースコメントの抽出（`comments.ts`）

- 定義の開始行の直前（空行は飛ばす）が `*/` で終わるブロックコメント、または連続する `//` 行なら、
  そのコメント全体を `sourceComment` として保存する【実測：317定義中164】。
- これは**作者が書いたコメント**であり、日本語解説（§7）とは区別して UI に出す。解説が未作成の関数では、
  これを暫定の説明として表示する（「ソースのコメントより」のラベル付き）。
- 文字コードは UTF-8 を前提。不正バイトは U+FFFD に置換して処理を続ける。

### 4.5 外部ライブラリ呼び出し（`externals.ts`, `content/externals.yaml`）

Doxygen の入力に `external/` を含めない（要件）ため、`ccadical_*` などは辺として現れない【実測】。
関数本体のトークン走査で補う。

```yaml
# content/externals.yaml（例）
- id: cadical
  label: CaDiCaL (SAT)
  match: ["^ccadical_"]
  url: https://github.com/arminbiere/cadical
- id: cudd
  label: CUDD (BDD)
  match: ["^Cudd_"]
- id: gmp
  label: GMP (多倍長)
  match: ["^mp[zfq]_", "^gmp_"]
- id: libc
  label: C標準ライブラリ
  match: ["^(printf|fprintf|fopen|fclose|malloc|calloc|realloc|free|memcpy|memset|strcmp|strlen|qsort|fork|waitpid|pipe|read|write|clock_gettime)$"]
```

- 外部ノードは `kind: "external"` として**呼び出し元関数の隣に**表示（既定は折りたたみ、`libc` は既定で非表示）。
- 上の識別子一覧は例示。実装時に `src/` を走査して**実際に使われている外部シンボルを集計し**、漏れを `report` に出す。
- 判定規則は正規表現のため、誤検出（自前関数名との衝突）が起きたら `externals.yaml` の `exclude` で除外する。

### 4.6 再帰・循環・解析できない呼び出し

| 事象 | 検出方法 | 表現 |
|---|---|---|
| 自己再帰 | 関数本体に自分への `call` | ノード右上に ↻ バッジ。辺は描かない |
| 相互再帰・循環 | Tarjan 法で SCC（要素2以上） | SCC を囲む点線の枠（React Flow のグループ）。展開しても無限に増えないよう**既に表示中のノードへは新規ノードを作らず辺のみ追加** |
| 関数ポインタ経由 | 本体に `識別子[…](` や `(*識別子)(`、または `FaultTask` 型の引数呼び出し | 関数に `indirectCalls: n`。「？ 間接呼び出し」疑似ノードを置き、**候補**（同じ表を初期化する `init_*_table` が `ref` している関数群）へ**破線**で結ぶ。確定ではないことをツールチップに明記【推論：候補選定は heuristics】 |
| 参照のみ（表への代入） | `ref` 辺 | 点線。`init_xid_fimp_table` → `xid_forward_imp_*` のようになる |
| 外部 | §4.5 | 外部ノード |
| 未解決 | `references` が関数に解決できず、かつ本体に `識別子(` がある | 「未解決の呼び出し」として `unresolved: ["name", …]` を保存し、詳細パネルに列挙 |
| マクロ | 解析不能 | 解析対象外と注記（§13 のリスク） |

### 4.7 追加解析（関数内の条件分岐・ループ）— フェーズ P7（任意）

要件は「必要に応じて Clang などによる追加解析を検討」。検討結果:

| 案 | 長所 | 短所 |
|---|---|---|
| A. `clang -Xclang -ast-dump=json` | 意味解析が正確（マクロ展開・型） | `external/cadical`・`external/cudd` のヘッダが要る＝**サブモジュール取得が必要**。CIが重くなる。ヘッダ欠落でASTが欠ける |
| B. tree-sitter-c（構文のみ） | **ヘッダ不要**、軽量、Node内で完結、決定的 | 型・マクロ展開は不可。関数ポインタは解決できない |
| C. 追加解析なし | 最小 | 要件の将来拡張ができない |

**推奨: B**（構文木から `if / else / for / while / do / switch / return / goto / break / continue` の入れ子と、
その中の呼び出し位置を取り出し、関数ごとの「制御フロー概形」を `flow-<fileHash>.json` に出す）。【推論：未検証】
P7 の最初のタスクは、`AnalyzeOneFault`（`for(;;)` + `switch`/`if` を含む）で PoC を作り、精度と実行時間を測ること。
Clang（案A）は PoC で B が不足した場合のみ検討する。Clang はこの環境に入っている（`/usr/bin/clang`）が、本番CIでの利用は未検討。

---

## 5. データスキーマ

すべて `web/public/data/` に出力し、`<base>/data/…` で配信。TypeScript 型は `analyzer/src/schema/types.ts` を
`web/` からも import して共有する（型の二重定義をしない）。

### 5.1 `meta.json`

```ts
interface Meta {
  schemaVersion: 1;
  repo: { url: string; owner: string; name: string };  // https://github.com/koizumi25019/SAF_RPR_GEN
  commit: { sha: string; short: string; branch: string; date: string; subject: string; dirty: boolean };
  generatedAt: string;                                  // ISO 8601。唯一の非決定要素
  tools: { doxygen: string; graphviz: string; node: string; analyzer: string };
  ci?: { runId: string; runUrl: string };               // GitHub Actions のとき
  doxygenWarnings: number;
  stats: { files: number; functions: number; edges: number; described: number; stale: number; missing: number };
}
```

- `commit.sha` は CI では `GITHUB_SHA`、ローカルでは `git rev-parse HEAD`。**作業ツリーがdirtyなら `dirty: true`** とし、
  UI ヘッダに「未コミットの変更を含む」警告を出す（CI では dirty を失敗扱い）。
- 画面右下（モバイルではメニュー内）に `abc1234 · 2026-12-16 · baseline` を表示し、コミットへのリンクにする。

### 5.2 `graph.json`（静的解析の事実）

```ts
type NodeId = string;  // 関数: "src/fdp/analysis.c::AnalyzeOneFault" / ファイル: "src/fdp/analysis.c" / 機能: "feature:xid"

interface Graph {
  features: Feature[];
  files: FileNode[];
  functions: FunctionNode[];
  edges: Edge[];                  // 関数→関数
  externals: ExternalNode[];
  sccs: { id: string; members: NodeId[] }[];
}

interface Feature { id: string; label: string; summary: string; color: string;  /* 色だけに頼らない（アイコン併用） */
                    parent?: string; files: string[]; order: number; }

interface FileNode { id: string; path: string; kind: "c" | "h"; lines: number; featureId: string;
                     inBuild: boolean;            // CMake SOURCES に含まれるか
                     functions: NodeId[]; includes: string[]; githubUrl: string; doxygenUrl: string; }

interface FunctionNode {
  id: NodeId; name: string; file: string; featureId: string; tags: string[];       // "SAF","TDF" など（§6.2）
  line: number; bodyStart: number; bodyEnd: number; loc: number;
  static: boolean; signature: string; returns: string; params: { type: string; name: string }[];
  recursive: boolean; sccId?: string; indirectCalls: number; unresolved: string[];
  sourceComment?: string;                    // §4.4
  bodyHash: string;                          // §7.2
  doxygenUrl: string; githubUrl: string;     // SHA固定のパーマリンク（行範囲付き）
}

interface Edge { from: NodeId; to: NodeId | `ext:${string}`; kind: "call" | "ref" | "indirect-candidate"; count: number; line: number; }
```

### 5.3 `flows.json`（概念フロー：人が定義）

```ts
interface Flow {
  id: string; title: string; scope: "overview" | "feature" | "pipeline";
  nodes: ConceptNode[]; edges: ConceptEdge[]; notes?: string;
}
interface ConceptNode {
  id: string; label: string; summary: string;           // 日本語
  refs: NodeId[];                                       // 対応する関数・ファイル・機能（存在検証の対象）
  drillTo?: { type: "feature" | "file" | "function" | "flow"; id: string };
  group?: string;                                       // 並列ブランチ・ループ範囲の枠
  kind?: "step" | "decision" | "loop" | "io";
}
interface ConceptEdge { from: string; to: string; label?: string; condition?: string; order?: number; }
```

### 5.4 `content.json`（日本語解説＋検証結果）

```ts
interface Description {
  id: NodeId | `feature:${string}` | `file:${string}`;
  summary: string;                 // 1行（ノードのツールチップ・検索結果）
  detail?: string;                 // Markdown（見出しなし、短い段落・箇条書き）
  inputs?: string[]; outputs?: string[]; notes?: string[];
  links?: { label: string; href: string }[];    // docs/*.md への GitHub リンクなど
  status: "draft" | "reviewed";
  verified: {                      // YAML に書く（人が accept で更新）
    bodyHash: string;              // レビュー時点の関数本体ハッシュ
    atCommit: string;              // レビュー時点のSHA（参考）
    calls?: string[];              // この説明が「呼ぶ」と述べている関数名（照合対象）
    notCalls?: string[];
  };
  // 以下は analyze が付与（YAML には書かない）
  state: "ok" | "stale" | "claim-violated";
  staleReasons?: string[];
}
```

### 5.5 `src/<pathHash>.json` と `search-index.json`

- ソースは **ファイル単位**で分割し、`{ path, sha, lines: string[] }` とする（初期表示の軽量化。全体で約8,600行＝数百KB規模だが分割しておく）。
  行は**改行を保持した生テキスト**（表示時にハイライト）。
- 検索索引は「関数名・ファイル名・機能名・日本語summary・ソースコメント」を対象。日本語は形態素解析をせず、
  **2-gram + 前方一致**の自前トークナイザで足りる想定【推論】。ライブラリ候補は MiniSearch（カスタムトークナイザ指定が可能なため）【未確認】。

---

## 6. 階層モデルと画面

### 6.1 階層（ドリルダウンの深さ）

| 階層 | ビューID | 内容 | ノードクリック |
|---|---|---|---|
| L0 全体フロー | `#/` | `flows/overview.yaml` の**概念フロー**（`main` → 読込 → 準備 → 解析 → 並列/直列 → 1故障 …） | 概念ノード → 対応する L1/L2 |
| L1 機能 | `#/feature/<id>` | 機能の内部：概念ステップ（あれば）と、所属ファイルの**静的**関係 | ファイル → L2 |
| L2 ファイル | `#/file/<path>` | ファイル内の関数と、他ファイルとの出入り（ゴースト＝他ファイルの関数） | 関数 → L3（選択） |
| L3 関数 | `#/fn/<id>` | 関数を中心に呼び出し元（左）・呼び出し先（右）を深さ指定で展開 | 関数 → 選択して中心移動 |
| L4 コード | 右パネル／ボトムシート | ソース（行範囲ハイライト、呼び出し行ジャンプ） | — |

**クリックの規則（PC・スマホ共通）**
- 「中身を持つノード」（機能・ファイル・概念ノード）をクリック/タップ → **下位階層へ移動**。
- 関数ノードをクリック/タップ → **選択**（右パネル/ボトムシートに説明・コード・呼び出し元先）。ノード上の **＋/−** で呼び出し先/元を展開・折りたたみ。
- 関数ノードの **「⤵ 中心にする」**（またはダブルクリック）で、その関数を L3 の中心にした画面へ移動。
- すべてのノードに ⓘ ボタン（説明だけ表示。移動しない）。

### 6.2 機能の分類（`content/features.yaml`）

要件の SAF, TDF, CNF, SAT, XID, BDD, FDP計算 を基本に、`src/` のディレクトリ構成【実測】へ割り当てる。
**ディレクトリ主体の分類＋モデル軸のタグ**の二層にする（SAF/TDFはディレクトリに分かれておらず「共通パイプライン」【docs/architecture.md】のため）。

| 機能ID | 表示名 | 割当（初期案） | 規模(関数数,実測) |
|---|---|---|---|
| `cli` | 設定・CLI | `src/main.c`, `src/cli/` | 2 + 14 |
| `netlist` | 回路（ネットリスト） | `src/netlist/`（`expand_tdf.c` は `tdf` タグも付与） | 48 |
| `fault` | 故障・等価・対象選択 | `src/fault/` | 31 |
| `cnf` | CNF生成（SAT入力） | `src/fdp/cnf/` | 49 |
| `sat` | SATソルバ連携 | `analysis.c` の列挙ループ部分（ファイル分割されていないため**関数単位**で割当）＋ `cnf` の `ccadical_*` 呼び出し | 概念フロー側で表現 |
| `xid` | ドントケア識別（XID） | `src/fdp/xid/` | 78 |
| `bdd` | BDD・確率計算 | `src/fdp/bdd/` | 2 |
| `fdp` | FDP計算の進行・並列 | `src/fdp/analysis.c`, `context.c`, `cube_set.c`, `worker_pool.c` | 42 |
| `io` | 入出力 | `src/io/`, `src/common/` | 16 + 1 |
| `coverage` | 故障検出率（calc F） | `src/coverage/` | 28 |
| `isop` | ISOP | `src/isop/` | 9 |

- **SAT** と **SAF/TDF** は物理的な分割が無いので、ディレクトリ分類（正本）とは別に**タグ**（`tags: [SAF]`, `[TDF]`, `[SAT]`）と、
  概念フロー（§6.3）で表現する。タグ付与は `features.yaml` の明示リスト（ファイル/関数/正規表現）で行い、
  自動推定はしない（誤分類を避ける。TDFの判定規則は `docs/transition_fault.md` に基づき人が決める）。
- 各関数の `featureId` は**主所属1つ**（パンくずを一意にするため）。複数機能にまたがる関連はタグで示す。
- 割当ルールは**先勝ち**の順序付きリスト。どのルールにも当たらない関数は `featureId: "unassigned"` とし、
  `validate` が警告する（0件を維持する）。

```yaml
# features.yaml（形式の例）
features:
  - id: xid
    label: ドントケア識別（XID）
    summary: SATの解の入力ビットのうち、検出に不要なものを X にして解を広げる。
    match: [{ path: "src/fdp/xid/**" }]
tags:
  - id: TDF
    label: 遷移故障（LOC）
    match: [{ path: "src/netlist/expand_tdf.c" }, { fn: "src/main.c::PrepareCircuitForFaultModel" }]
```

### 6.3 概念フロー と 静的呼び出しグラフ の区別

| | 概念フロー | 静的呼び出しグラフ |
|---|---|---|
| 作り方 | 人が `flows/*.yaml` に記述 | Doxygen から自動 |
| 意味 | 「何をどの順に行うか」（SAT→XID→禁止節→BDD…） | 「どの関数がどの関数を呼ぶか」 |
| ノード形 | **角丸の大きなカード**＋「概念」バッジ、ステップ番号 | 等幅フォントの**角四角**、関数名 |
| 辺 | 太い実線＋矢頭、順序番号、分岐条件ラベル | 細い実線(call)／点線(ref)／破線(間接) |
| 配置 | 画面上部の**固定ヘッダ帯**に「概念」「静的」切替タブ（同時に混ぜない） | 同上 |
| 相互リンク | 概念ノードの `refs` から関数ビューへ、関数ビューから「この関数が登場する概念フロー」へ | |

- ビューは**混在させない**（タブで切替）。色だけに頼らず**形・線種・バッジ**で区別する（色覚多様性・ダークモード両立）。
- `Legend.tsx` が常時（モバイルは折りたたみ）凡例を出す。

### 6.4 概念フローの原本（`flows/overview.yaml`）

`docs/architecture.md` の Mermaid（`main()` → `read_nl` → `PrepareCircuitForFaultModel` → `AnalyzeFaultDensity` → 故障読込・等価 → `InitTargetOrder`
→ `AnalyzeIndependentFaults` → 並列/直列 → `AnalyzeOneFault`（CNF構築→solve→XID→禁止節→BDD→CSV））をそのまま YAML 化する。
`AnalyzeOneFault` は `pipeline-one-fault.yaml` に分け、`drillTo` で L0 から入る。
**注意**: この Mermaid は `docs/` の記述であり、コードと一致している保証はない。§7.4 の「概念順序と静的到達性の照合」で検査する。

---

## 7. 日本語解説とコードの不整合検知

### 7.1 方針

解説は**ソースに埋め込まない**（`src/` を変更しない要件、および本体にコメント変更の差分を出さないため）。
`content/descriptions/*.yaml` に ID をキーに置き、**解説を書いた時点のコード状態を指紋として保存**する。
コードが変わると指紋がずれて「要確認」になる。

### 7.2 関数本体ハッシュ（`hash.ts`）

1. `bodyStart`〜`bodyEnd` の本文を取り出す。
2. **コメント・空白のみ除去し、文字列・文字定数を保持**。Cのトークン列を区切り文字で結合する。リテラルやトークン境界の変更を見逃さず、整形・コメント変更で指紋を変えない。
3. SHA-256 の先頭16桁を `bodyHash` とする。
4. 関数の**シグネチャ**（戻り値・引数）は別ハッシュ `sigHash` とし、変更理由を区別する（`staleReasons: ["body", "signature"]`）。

### 7.3 状態遷移

| 状態 | 条件 | UI | CI |
|---|---|---|---|
| `ok` | ハッシュ一致、`calls` 主張が解析結果と整合 | 通常表示 | 通過 |
| `stale` | ハッシュ不一致 | 黄の「⚠ コード変更あり・要確認」＋差分の理由。解説は**残す** | **警告**（Job Summary と PR注釈）。公開は止めない |
| `claim-violated` | `verified.calls` にある関数を現在呼んでいない／`notCalls` にある関数を呼んでいる | 赤の「✖ 解説と呼び出し関係が不一致」 | **警告・公開継続** |
| `orphan` | 解説のIDに対応する関数が存在しない（削除・改名） | （画面には出ない）レポートに列挙 | **警告・公開継続** |
| `missing` | 解説のない関数 | 「解説未作成」＋ソースコメントを暫定表示 | 警告。**カバレッジ率を記録**。主要フロー100%は編集品質の目標とし、公開停止条件にしない |
| `draft` | `status: draft` | 「下書き」バッジ | 警告 |

- 公開停止は解析・生成データの破損、スキーマ違反、ビルド・動作検証失敗に限る。`claim-violated` / `orphan` / 未割当 / フロー参照切れ / 主要解説の不足はレポート・UIに表示して公開を継続する。`validate:strict` は編集用の厳格検査であり、デプロイの依存条件にしない。
  `stale` で公開が止まると、`src/` の小修正のたびに公開が止まり運用できないため【推論：運用上の判断】。
- 更新は `npm run content:accept -- <id>`。**差分（旧→新の本体）をターミナルに表示して確認を求め**、`--yes` なしでは更新しない。自動全更新コマンドは作らない。

### 7.4 概念フローの照合（`validate.ts`）

- `refs` の各IDが存在すること。
- 概念エッジ `A → B` について、A の主要関数から B の主要関数へ静的呼び出しで**到達可能**、または**同一親関数の呼び出し順**
  （同じ親の本体内での `call` 出現行 `line` が A < B）であること。満たさなければ警告（`flow-order`）。
  ※ 並列分岐・ループ戻りなど満たさない正当なケースがあるため、`edge.skipCheck: "理由文字列"` を許す（空理由は拒否）。
- 概念ノードの `refs` に含まれる関数のうち、解説が `stale` のものがあれば、そのフローを「要確認」とマークする。

### 7.5 `.archify` 図の鮮度

`candidate.json` の `sources[].path/line/end_line` が、現在の関数本体範囲と一致するかを検査（ずれたら警告）。

---

## 8. UI 設計

### 8.1 方向性

- シンプル・スタイリッシュ。**余白を広く、線は細く、色は意味のあるときだけ**。装飾よりも読みやすさ。
- 機能ごとのアクセントは**低彩度の識別色**（ライト/ダーク各用に調整）。色だけで区別せず、**アイコン**（機能ごとに固定の単純な図形）を併用する。
- フォント: UIは `system-ui, "Hiragino Sans", "Noto Sans JP", sans-serif`、コードは `ui-monospace, "SF Mono", Menlo, Consolas, monospace`。
  **Webフォントは使わない**（読み込み・プライバシー・モバイル通信量のため）。
- 角丸 10px、影は最小（ダークモードでは境界線で段差を表す）。アニメーションは 150–200ms、`prefers-reduced-motion` で無効化。
- スタイルは CSS 変数（`tokens.css`）。CSSフレームワークは使わない（依存削減）。

### 8.2 PC（幅 ≥ 960px）

```text
┌──────────────────────────────────────────────────────────────────────────┐
│ ◧ SAF_RPR_GEN   ホーム › XID › xid_fsim.c › xid_fsim()    🔍 関数を検索 ⌘K   ☾ │ ← ヘッダ（パンくず・検索・テーマ）
├───────────────────────────────────────────┬──────────────────────────────┤
│ [概念] [静的]   深さ: 1 2 3   凡例 ⓘ       │ [説明] [コード] [呼び出し]     │
│                                           │ xid_fsim()                    │
│        ┌────────┐      ┌────────┐         │ 故障シミュレーションで…        │
│        │ caller │ ───▶ │ ■ 選択 │ ──▶ …   │ 入力 / 出力 / 注意              │
│        └────────┘      └────────┘         │ ─────────────────────────────  │
│                                           │ src/fdp/xid/xid_fsim.c L52–139│
│   [＋] [−] [⤢]        ┌ミニマップ┐        │ 1 static void …               │
│                       └────────┘         │ GitHubで開く ↗ Doxygenで開く ↗ │
├───────────────────────────────────────────┴──────────────────────────────┤
│ abc1234 · 2026-12-16 · baseline                                            │
└──────────────────────────────────────────────────────────────────────────┘
```

- グラフとパネルは**ドラッグ可能な分割**（既定 60:40、幅は `localStorage` に保存）。パネルは折りたたみ可。
- 検索は `/` または `⌘K / Ctrl+K`。結果に「関数名・ファイル・機能・日本語の要約」を出し、Enter で `#/fn/<id>` へ。
- キーボード: 矢印でノード移動、Enter で開く/選択、`Esc` で上位へ戻る、`[`/`]` で履歴。

### 8.3 スマートフォン（幅 < 960px）

```text
┌──────────────────────────┐
│ ホーム › XID › xid_fsim… │ ← パンくずは横スクロール、先頭を省略（… › 親 › 現在）
│ ☰  🔍               ☾   │
├──────────────────────────┤
│                          │
│     グラフ（全画面）       │  ← ピンチ拡大・ドラッグ移動（React Flow 標準）
│                          │
│                    [＋]  │  ← ズームボタン 44px 以上
│                    [−]   │
├──────────────────────────┤
│ ═══  xid_fsim()          │  ← ボトムシート（peek 96px）
│ 故障シミュレーションで…    │     ↑スワイプで half → full
└──────────────────────────┘
```

- ボトムシートは 3 段（peek / half 50% / full）。タブは **説明 / コード / 呼び出し**。コードは横スクロール可、行番号固定、フォント 12–13px、行折り返し切替。
- ミニマップは非表示。凡例・メタ情報（SHA）は ☰ メニュー内。
- タップ領域は 44×44px 以上、`100dvh` を使いアドレスバーの伸縮で崩さない、セーフエリア対応（`env(safe-area-inset-bottom)`）。
- 検索は全画面オーバーレイ。結果をタップで該当関数へ。
- 初期表示はグラフ中心（`fitView` で全体、ノード数が多い場合は選択ノード周辺）。

### 8.4 ダークモード

- 既定は `prefers-color-scheme` に従い、ヘッダのトグルで **システム / ライト / ダーク** を切替、`localStorage` に保存。
- 初回描画のちらつきを防ぐため、`index.html` の `<head>` にインラインスクリプトで `data-theme` を先に設定。
- 採用したReact Flow 13の公開型には`colorMode`が無いため、公式CSS変数をテーマから設定する。制御されたノード寸法変更をuseNodesStateへ反映し、初期計測が終わってから仮想化する。fitViewの数値paddingはpxなので、割合は%文字列で指定する。
- コードのシンタックスハイライトもテーマ連動（ハイライトのトークン色を CSS 変数で定義）。
- Doxygen HTML のダーク対応は §4.2 の `HTML_COLORSTYLE`。非対応なら「Doxygen側は既定の配色」と注記。

### 8.5 グラフ操作

| 機能 | 実装方針 |
|---|---|
| 拡大・縮小・移動 | React Flow 標準（ホイール・ピンチ・ドラッグ）＋ `Controls`、`fitView` ボタン |
| ノード展開・折りたたみ | 関数ノードの ＋/−。**展開状態は `Set<NodeId>` で保持**し、表示ノード・辺を状態から再計算 → dagre で再配置。再配置時は選択ノードの画面位置を保つよう `setCenter`/オフセット補正 |
| 循環・再帰 | §4.6。既に表示中のノードは再生成しない |
| 大きなグラフ | `onlyRenderVisibleElements`。1ビューの上限（目安 150 ノード）を超える展開は確認を挟む。上限値は実装時に実機で調整 |
| 呼び出し元・先 | L3 は左=呼び出し元、右=呼び出し先の LR 配置。パネル「呼び出し」タブにも一覧（クリックで移動、回数・呼び出し行へのコードジャンプ付き） |
| URL 共有 | 状態は `HashRouter`（`#/fn/<id>?d=2&x=<展開ID,…>&code=1`）。**GitHub Pages は SPA のフォールバックが無い**ため BrowserRouter は使わない |

### 8.6 リンク

- **GitHub**: `https://github.com/koizumi25019/SAF_RPR_GEN/blob/<commit.sha>/<path>#L<start>-L<end>`（**SHA固定のパーマリンク**。ブランチ名ではなく解析対象のコミットに固定し、ズレを防ぐ）。
  加えて「最新(baseline)で開く」を副リンクで用意（行番号はずれる可能性があると注記）。
- **Doxygen**: `./doxygen/<compound>.html#<anchor>`（§1.2 の規則）。コールグラフ画像（`_cgraph.svg`）へのリンクも詳細パネルに置く。
- 外部リンクは `rel="noopener noreferrer"`、新規タブ。

### 8.7 アクセシビリティ

キーボード操作可、フォーカスリングを表示、コントラスト比は本文 4.5:1 以上を目標（ライト/ダーク両方）、
ノードに `aria-label`（「関数 xid_fsim、呼び出し先3、解説あり」）、色以外の手がかり（形・線種・アイコン）。

---

## 9. 技術選定

| 領域 | 採用 | 理由・備考 |
|---|---|---|
| 解析 | Doxygen（XML/HTML）、Graphviz | 要件。CI は `apt-get install doxygen graphviz`（ubuntu-24.04 で 1.9.8 / 2.42 系を確認【実測：dry-run】） |
| 言語 | TypeScript（Node 24 LTS 系）、アナライザも TS | 型をUIと共有。リポジトリには Python もあるが（`tests/*.py`）、型共有を優先。XMLは `fast-xml-parser`【未確認】等 |
| UI | React、`@xyflow/react`、Vite | 要件 |
| レイアウト | `@dagrejs/dagre`【未確認：パッケージ名と保守状況は実装時に確認】 | 軽量でクライアント再配置に向く。代替: `elkjs`（高品質だが大きい）、Graphviz をビルド時に使う静的配置（展開・折りたたみに不向き） |
| ハイライト | `highlight.js`（core + C のみ）を**遅延読み込み**、または軽量な自前トークナイザ【推論】 | 初期JSを増やさない。Shiki は高品質だが重い |
| 状態 | React 標準＋ `zustand`（任意）【未確認】 | グラフの展開状態・選択・テーマ |
| YAML | `yaml` パッケージ＋ JSON Schema（`ajv`）【未確認】 | 説明のスキーマ検証 |
| テスト | vitest、Playwright（Chromium。モバイルエミュレーション含む） | §12 |
| 整形・静的検査 | ESLint、`tsc --noEmit` | CI で実行 |

- 依存は**ライセンスを確認**し（MIT/BSD/Apache-2.0 等）、有料API・外部SaaS・CDN には依存しない（要件）。フォント・アイコンもパッケージに同梱する。
- バージョンは実装時点の最新安定版を採用し、`package-lock.json` で固定。React と `@xyflow/react` の対応バージョンは**実装時に公式で確認**する【未確認】。
- パフォーマンス目標（【推論：目標値であり実測ではない】）: 初期JS gzip 250KB 未満（ハイライト除く）、モバイル回線で初回操作可能まで3秒程度。P5 で計測して見直す。

---

## 10. CI/CD（GitHub Actions → GitHub Pages）

### 10.1 ワークフロー（`.github/workflows/visualizer.yml`、P6 で作成）

```yaml
name: visualizer
on:
  push:
    branches: [baseline]
    paths: ["src/**", "CMakeLists.txt", "visualizer/**", ".archify/**", ".github/workflows/visualizer.yml"]
  pull_request:
    paths: ["src/**", "visualizer/**", ".github/workflows/visualizer.yml"]
  workflow_dispatch:

permissions:
  contents: read

concurrency:
  group: pages-${{ github.ref }}
  cancel-in-progress: true        # baseline では最新だけ公開すれば十分

jobs:
  build:
    runs-on: ubuntu-24.04          # Doxygen/Graphviz のバージョンを固定（apt）
    steps:
      - uses: actions/checkout@v4  # submodules は取得しない（external/ は対象外）
        with: { fetch-depth: 0 }
      - run: sudo apt-get update && sudo apt-get install -y doxygen graphviz
      - uses: actions/setup-node@v4
        with: { node-version-file: visualizer/.nvmrc, cache: npm, cache-dependency-path: visualizer/package-lock.json }
      - run: npm ci
        working-directory: visualizer
      - run: npm run check          # tsc, eslint, vitest
        working-directory: visualizer
      - run: node scripts/check-scope.mjs       # §12.5 変更範囲ガード
        working-directory: visualizer
      - run: npm run build          # analyze → validate → vite build → dist/
        working-directory: visualizer
      - run: npm run report >> "$GITHUB_STEP_SUMMARY"
        working-directory: visualizer
      - run: npx playwright install --with-deps chromium && npm run e2e
        working-directory: visualizer
      - uses: actions/upload-pages-artifact@v3     # 【未確認】最新メジャーは実装時に確認
        if: github.ref == 'refs/heads/baseline'
        with: { path: visualizer/dist }

  deploy:
    if: github.ref == 'refs/heads/baseline'
    needs: build
    runs-on: ubuntu-24.04
    permissions: { pages: write, id-token: write }
    environment: { name: github-pages, url: "${{ steps.d.outputs.page_url }}" }
    steps:
      - id: d
        uses: actions/deploy-pages@v4
```

- **PR では公開せず**ビルド・検証のみ（`deploy` は `baseline` のみ）。
- `GITHUB_SHA` を `analyze` が `meta.json` に記録（§5.1）。`checkout` の `fetch-depth: 0` は `commit.date/subject` の取得と、PR 時の変更範囲ガードのため。
- Vite の `base` は `/SAF_RPR_GEN/`（`https://koizumi25019.github.io/SAF_RPR_GEN/`）。リポジトリ名を `vite.config.ts` でハードコードせず、環境変数 `VISUALIZER_BASE` で上書き可能にする。
- `package.json` の `engines`/`.nvmrc` で Node を固定。

### 10.2 手動設定（人が行う。設計段階では行わない）

1. リポジトリ設定の Pages の **Source を「GitHub Actions」** にする【手動】。
2. `feature/code-visualizer` を `baseline` にマージ（人が判断。**この段階ではマージ・公開しない**）。
3. 初回の `deploy` 時に `github-pages` 環境の保護ルール（ブランチ制限）が `baseline` を許すことを確認。

### 10.3 運用コスト

有料API・外部サーバ・Tailscale は不要。Actions と Pages の無料枠内（公開リポジトリ）を想定【推論：無料枠の上限は未確認】。
Playwright の `install --with-deps` は時間を要するため、実測して重ければ e2e を PR/手動のみに分ける。

---

## 11. 実装計画（Codex 向け）

各フェーズは**独立してレビュー・マージ可能な単位**。完了条件を満たしてから次へ。`src/` ほか既存ファイルは触らない。

### P0. 足場（半日）
- `visualizer/` の Vite + React + TS スキャフォールド、ESLint、vitest、`.gitignore`、`README.md`。
- `web/public/data/` にダミー JSON（小さな手書き）を置き、React Flow で2ノードを表示。
- **完了条件**: `npm ci && npm run check && npm run build` が通る。`git status` が `visualizer/` 以外に変更を出さない。

### P1. アナライザ（最重要）
- `doxygen.ts`（実行・バージョン取得）→ `extract/*`（§4.3–4.6）→ `emit/*`（§5）。`git.ts`, `meta.ts`。
- フィクスチャ用の小さな C プロジェクトとその XML スナップショットで単体テスト。
- **完了条件**: `npm run analyze` が実リポジトリで成功し、`graph.json` が §4.3.2 の期待値（関数約320・辺約442・再帰2・SCC循環0）の範囲に収まる。2回実行して `meta.json` 以外のバイト列が一致。`meta.json.commit.sha` が `HEAD` と一致。

### P2. コンテンツと検証
- `features.yaml`（全関数を割当、未割当0）、`externals.yaml`、`flows/overview.yaml`・`pipeline-one-fault.yaml`・`parallel.yaml`。
- `descriptions/` の初稿: **主要フロー上の関数（`main`、`AnalyzeFaultDensity`、`AnalyzeOneFault`、`FaultPoolRun`、`InlineXID`、`RunBDD`、`WriteTPGModel` と、その直接の呼び出し先）**。`status: draft` で作り、人がレビューして `reviewed` にする。
  ソースは `docs/architecture.md`・`docs/*.md`・ソースコメント・`.archify/candidate.json` から。**推測で書いた箇所は `notes` に「推測」と明記**（嘘の説明を事実のように載せない）。
- `validate.ts`（§7）、`content:accept`、`report`。
- **完了条件**: `npm run validate` が現状で成功（stale 0・claim-violated 0・orphan 0）。意図的にコードや説明を壊した検証テスト（§12.2）が期待どおり検出する。

### P3. UI コア
- ルーティング（HashRouter）、データ読み込み、L0→L1→L2→L3 のビュー生成（`views.ts`）、ノード/エッジ種別、パンくず、右パネル（説明・コード・呼び出し）。
- 概念/静的の切替、凡例、SHA 表示。
- **完了条件**: L0 から `AnalyzeOneFault` のコードまでクリックだけで到達できる（e2e）。

### P4. 機能の仕上げ
- 検索（`/` ⌘K）、展開/折りたたみ、呼び出し元/先タブ、GitHub・Doxygen リンク、`.archify` リンク、再帰・循環・間接・外部の表現。
- **完了条件**: §12.3 の e2e が PC で全て通る。

### P5. モバイル・ダーク・仕上げ
- ボトムシート、スマホ向けヘッダ、ダークモード、`prefers-reduced-motion`、アクセシビリティ、パフォーマンス計測。
- **完了条件**: §12.3 のモバイル e2e が通る。axe の重大違反0。実機（iOS Safari・Android Chrome）での目視確認結果を PR に記載。

### P6. CI/CD
- `.github/workflows/visualizer.yml`、`check-scope.mjs`、Doxygen HTML・`.archify` の `dist/` 配置、Job Summary。
- **完了条件**: PR でビルド・検証が通る（公開はしない）。人が Pages 設定とマージを行った後、`baseline` の push で公開される。

### P7（任意）. 関数内フロー
- §4.7 の tree-sitter PoC → 採否を人が判断 → UI に「関数内フロー」タブを追加。

### 11.1 実装時の注意（Codex へ）

- 既存ファイルの変更が必要になったら**実装を止めて人に確認**する。
- 設計と実測が食い違ったら（関数数・辺数、Doxygen の挙動など）**設計書を更新**してから進める（食い違いの記録を `DESIGN.md` 末尾の「変更履歴」へ）。
- 日本語説明を書くときは、確認できない内容を断定しない。
- `src/` の解析で見つけた不具合や疑問は、可視化側で握りつぶさず、人に報告する。

---

## 12. テスト計画

### 12.1 方針
本体の回帰テスト（`ctest`、c17a の FDP 照合）は**対象外**（`src/` を変更しないため。`CLAUDE.md` の「挙動が変わりうる変更」に該当しない）。
ただし CI のガード（§12.5）で「本当に変更していないこと」を機械的に確認する。

### 12.2 アナライザ（vitest）
| テスト | 内容 |
|---|---|
| 統合 | 宣言+定義の二重ID → 1ノード、`aliases` で `refid` 解決 |
| 辺の種別 | `f(x)` は call、`table[i] = f;` は ref、コメント内・文字列内の `f(` は無視 |
| 再帰・SCC | 自己再帰 → `recursive`、2関数の相互再帰 → SCC |
| 間接呼び出し | `tbl[i](…)`・`(*p)(…)` を検出、候補が破線辺になる |
| 外部 | `ccadical_*` 等が外部ノード・辺になる。`exclude` が効く |
| コメント抽出 | `/* */`・`//` 連続・空行を挟む場合 |
| ハッシュ | コメント・空白変更で不変、式の変更で変化、シグネチャ変更は別理由 |
| **実リポジトリの既知事実（回帰）** | `main` → `read_nl`/`AnalyzeFaultDensity`/`OPT`/`RunCoverage`/`RunIsop` を呼ぶ；`AnalyzeOneFault` → `WriteTPGModel`/`InlineXID`/`RunBDD`（※`RunBDD` は `EmitFaultResult` 経由。直接/間接を実装時に確認して期待値化）；`ComputeLevelOf`, `que2_qsort` が再帰；関数数・辺数が範囲内 |
| 決定性 | 2回生成で `meta.json` 以外が一致 |
| スキーマ | 生成JSONが JSON Schema に適合 |

### 12.3 コンテンツ検証（vitest）
壊れたYAMLを与えて以下を検出することを確認: 不明ID（orphan）、ハッシュ不一致（stale）、`calls` 不一致（claim-violated）、未割当関数、
概念フロー `refs` の欠落、概念順序と静的到達性の矛盾（`flow-order`）、重複ID。

### 12.4 E2E（Playwright, Chromium）
デスクトップ（1280×800）とモバイル（Pixel 5 / iPhone 相当）の両プロファイルで実行する。

| シナリオ | 検証 |
|---|---|
| 初期表示 | L0 の概念フローが描画され、ヘッダに短縮SHAが出る |
| ドリルダウン | L0 の「1故障の処理」→ L1 → ファイル → 関数 → コード表示まで、クリック/タップのみで到達 |
| パンくず | 各階層で正しい経路が出て、途中をクリックすると戻れる。モバイルで横あふれしない |
| 呼び出し関係 | `AnalyzeOneFault` の呼び出し先に `InlineXID`・`WriteTPGModel` が出る。呼び出し元に `AnalyzeSerialFault` が出る（実測で確認済みの辺） |
| 検索 | 関数名、日本語の語（例「禁止節」）、ファイル名でヒット。Enter で遷移 |
| 展開/折りたたみ | ＋で呼び出し先が増え、−で戻る。再帰関数で無限に増えない |
| ズーム/移動 | ズームボタンで拡大縮小、`fitView` |
| ソース表示 | 選択関数の行範囲がハイライトされ、行番号が正しい（`analysis.c` の `AnalyzeOneFault` は 82–151行【実測】） |
| GitHubリンク | `href` が `…/blob/<meta.sha>/src/fdp/analysis.c#L82-L151` と一致 |
| Doxygenリンク | リンク先が 200 で、ページ内に関数名がある |
| ダークモード | トグルで `data-theme` が変わり、リロード後も保持。`prefers-color-scheme: dark` 初期値 |
| モバイル | タップでボトムシートが peek で出る → スワイプで展開 → コードタブ。ミニマップが非表示。ボタンが 44px 以上。水平スクロールバーが出ない |
| 不整合表示 | フィクスチャで stale の説明が「要確認」バッジで出る |
| a11y | axe-core の重大違反 0（ライト/ダーク） |

視覚スナップショットは**参考情報**（失敗させない）。実機の目視確認は PR に記録する。

### 12.5 変更範囲ガード（`scripts/check-scope.mjs`）
可視化専用PRおよび実装作業で `git diff --name-only <base>...HEAD` を取り、**許可パス以外が含まれたら失敗**:
許可 = `visualizer/**` と `.github/workflows/visualizer.yml`。ビルド後は `git status --porcelain` が空であること
（Doxygen が `src/` に何も書いていないことの確認）。

### 12.6 リンク・成果物チェック
`dist/` の内部リンク切れ検査（Doxygen HTML 含む）、`dist/` 総サイズ・初期JSサイズの上限（予算は P5 で決定）。

---

## 13. リスクと未確定事項

| # | 内容 | 区分 | 対応 |
|---|---|---|---|
| 1 | マクロ経由の呼び出しやプリプロセッサ分岐は Doxygen に出ない可能性 | 【推論】 | P1 で代表例を確認。辺が欠けるなら `unresolved`/注記で明示 |
| 2 | 関数ポインタの候補選定は heuristics で誤る可能性 | 【推論】 | 常に「候補」と明記。確定扱いしない |
| 3 | `HTML_COLORSTYLE=TOGGLE`、`GENERATE_TREEVIEW=NO` のスマホでの見え方 | 【未確認】 | P6 で実機確認。ダメなら既定に戻し注記 |
| 4 | dagre の保守状況・日本語長ラベルでの配置品質 | 【未確認】 | P3 で評価。不適なら `elkjs` に差替え（`layout.ts` 1ファイルに閉じ込める） |
| 5 | 説明文の初稿を誰が書くか（Claude/Codex の推測が混ざるリスク） | 運用 | `status: draft` と人のレビューを必須にし、`reviewed` のみ「解説」として通常表示 |
| 6 | 数十〜数百ノードの展開時のモバイル性能 | 【推論】 | 上限・`onlyRenderVisibleElements`、P5 で実機計測 |
| 7 | Doxygen HTML（SVG・37MB級）の Pages への配信サイズ・時間 | 実測値は PNG 版 | P1/P6 で SVG 版のサイズを実測し、重ければ PNG・呼び出し元グラフの省略に切替 |
| 8 | `docs/architecture.md` の Mermaid と実コードの乖離 | 【推論】 | §7.4 の照合で検出。乖離は人に報告（docs の修正は本タスクの範囲外） |
| 9 | `src/` の構成が変わった場合（ファイル分割・改名）の説明の追従 | 運用 | orphan/stale で検出される。移行用に `aliases:`（旧ID）を許す |
| 10 | 外部ライブラリの API・バージョン（React Flow v12、Vite、dagre 等）の記述は記憶ベース | 【未確認】 | 実装時に各公式ドキュメントで確認（§14 参照先） |

---

## 14. 参照した資料

**実測（本設計のために実行）**
- ファイル・コード: `CMakeLists.txt`, `CLAUDE.md`, `.gitignore`, `.gitattributes`, `.gitmodules`, `docs/architecture.md`, `docs/testing.md`, `.archify/sequence-fault-pool-20261109-115440/candidate.json`, `src/**`
- 試験実行: `doxygen` 1.9.8 / `dot` 2.43.0（Ubuntu 24.04 apt）。設定は §4.2 に近いもの（`XML_PROGRAMLISTING=YES`, PNG）。結果は §1.2

**公式資料（実装時に確認すること。本設計では取得・検証していない）**
- Doxygen 設定リファレンス: https://www.doxygen.nl/manual/config.html
- Doxygen XML 出力: https://www.doxygen.nl/manual/xmlcmds.html（XMLスキーマは出力ディレクトリの `compound.xsd`【実測：生成されることを確認】）
- Graphviz: https://graphviz.org/documentation/
- React Flow（`@xyflow/react`）: https://reactflow.dev/
- Vite の静的配信: https://vite.dev/guide/static-deploy.html
- GitHub Pages のカスタムワークフロー: https://docs.github.com/pages/getting-started-with-github-pages/using-custom-workflows-with-github-pages
- tree-sitter-c: https://github.com/tree-sitter/tree-sitter-c

---

## 15. 変更履歴

| 日付 | 内容 |
|---|---|
| 2026-12-16 | 初版（設計のみ。実装・マージ・公開なし） |


## 16. 実装前レビュー（2026-12-16）

設計コミット1ae798b全体、src/とCMake・CLAUDE.md・docs/architecture.md・既存archifyを確認。
Doxygen→静的JSON→React Flowの構成、概念と解析事実の分離、SHA固定リンク、ソース別配信を採用する。
以下は初版に優先する訂正。実装詳細・実測・制限はREADMEとREVIEW.mdに記録する。

1. 指紋から文字列を落とすと、出力形式やソルバオプションの変更を検知できない。文字列・文字定数を保持し、コメントと空白のみ無視する。sigHashも実際に保存する。
2. 編集上の不整合は全て警告。古い解説は下書き/要確認と明示し、孤立解説はレポートへ、欠落した参照は移動不可にする。未分類のコードには未分類機能を生成する。厳格編集検査は通常の公開処理から分離する。
3. baselineのpushで研究コードが変わるのは正常。許可パスのガードをbaseline全体へ適用しない。可視化専用PRに適用し、別途ビルド前後のtracked/untracked差分を調べる。
4. Doxyfileの出力パスはDoxyfile自身ではなく実行cwdから解決されるため、.cacheをvisualizer直下に修正。ENABLE_PREPROCESSING=YES、MACRO_EXPANSION=NO、SEARCH_INCLUDES=NOを明記。完全なC意味解析ではない。
5. 名前だけで宣言を統合しない。Doxygenのbodyfile・bodystartが指す定義で統合し、同名staticを別IDに保つ。間接呼び出し候補は同じ翻訳単位の同じテーブルへの代入のみから取得し、確定辺へ昇格させない。
6. 概念辺の順序照合は到達性/字句上の行順の健全性検査に限り、実行順の証明にはしない。ループ・IPCにはskipCheckの理由を必須にする。
7. 生成物とYAMLは共有Zodスキーマで検証する（AJVとの二重定義を避ける）。検索は320関数規模の正規化済み索引の部分一致・前方優先で十分なため、日本語2-gram索引とzustandは導入しない。
8. Nodeは環境と現行Vite/Vitestの対応から24 LTS、React 19とReact Flow 13を採用。依存はlockfileに固定する。
9. Doxygen SVG版は21 MiB、警告48行。320関数・内部442辺・自己再帰2（ComputeLevelOf / que2_qsort）が設計実測と一致。外部・間接候補の追加辺は内部442辺と分けて計数する。

### 一次資料の確認

公式文書のソースを直接取得して確認した（一般サイトへの通信は環境の制限あり）。

- [Doxygen 1.9.8設定定義](https://github.com/doxygen/doxygen/blob/Release_1_9_8/src/config.xml): HTML_COLORSTYLE=TOGGLE対応、XML_PROGRAMLISTING、プリプロセッサの各設定。生成compound.xsdとXMLも実物を確認。
- [React Flow公式package](https://github.com/xyflow/xyflow/blob/main/packages/react/package.json)と[props](https://github.com/xyflow/xyflow/blob/main/packages/react/src/types/component-props.ts): @xyflow/react、React>=18、fitView、アクセシビリティ設定。採用版の公開型も実装時に検査。
- [Dagre公式](https://github.com/dagrejs/dagre): @dagrejs/dagreが保守対象、MIT。
- [Vite静的配信](https://github.com/vitejs/vite/blob/main/docs/guide/static-deploy.md): リポジトリ配下のbaseとPages Actions配信。
- [upload-pages-artifact](https://github.com/actions/upload-pages-artifact)、[deploy-pages](https://github.com/actions/deploy-pages): READMEの初版例はv3/v4だが、公式releases APIとリリースのaction.ymlを追加確認し、採用はupload-pages-artifact v5.0.0 / deploy-pages v5.0.1。Pages artifactとOIDC権限、build依存を確認。baselineかつpushイベントのときだけ公開する。
- [GitHub Pages制限](https://github.com/github/docs/blob/main/content/pages/getting-started-with-github-pages/github-pages-limits.md): サイト1GB・デプロイ10分、Actionsカスタムワークフローは毎時10build制限の対象外。
- [fast-xml-parser公式](https://github.com/NaturalIntelligence/fast-xml-parser)、[yaml公式](https://github.com/eemeli/yaml): 属性保持・XMLパースとYAML Document編集API。実際の公開APIで検証。
- パッケージの公式配布metadata/LICENSE: React / React Flow / Dagre / fast-xml-parser / ZodはMIT、yamlはISC、highlight.jsはBSD-3-Clause。有料API/CDN/外部サーバは使用しない。

| 日付 | 変更 |
|---|---|
| 2026-12-16 | 上記レビューでハッシュ・公開可否・範囲ガード・Doxygenパス・現行依存・解析の制限を修正。P7は今回対象外。 |


### 実装後の追記（2026-12-16）

- 共有スキーマをZod、React 19.3 / React Flow 13.1 / Vite 8.4 / Dagre 3.1に固定。公式公開ソース/型を確認し、useNodesState・fitViewの%padding・CSSテーマを採用。
- Doxygenのtype要素のmixed contentは順序保持が必要。const付き構造体型が崩れないパースとテストを追加。
- 初期UIは概念図2列の読み順、静的図はDagre、スマホは縦方向。最大150件で範囲を絞る運用とし、上限突破の確認ダイアログは不要にした。キーボード/小画面では同じ対象の一覧を利用できる。
- 描画/解析は小さな責務単位に集約し、§3の提案ファイルを全て個別に作ることはしない。コマンド・機能・共有型・生成物は維持。
- デプロイ条件はworkflow内でpushイベントかつbaselineを明示。手動実行も非公開。srcだけでなくdocs/CMake/archifyの変更もビルド対象。
- 警告の通常公開継続・strictの分離・専用PRのみ範囲ガードという§16の訂正が、§10の初版ワークフロー例に優先する。実際のworkflowを正本とする。
- 約15.8 MiBの配信成果物、初期JS gzip約177 KiB。21単体テスト・18 E2E、PC/スマホ幅ライト/ダークのaxe critical/serious 0。実機/実回線の確認は未実施。詳細はREVIEW.md。

- 公式GitHub Releasesと各tagのaction.ymlを確認し、checkout v7.0.1 / setup-node v7.2.0 / upload-artifact v7.0.2へ更新（Node 24ランタイム）。Pagesのv5はhidden filesの入力を明示し、.nojekyllを保持。
- 利用端末の補足に合わせ、Playwright公式iPhone 17e定義（viewport 390×651）とMacBook Neo向け想定1204×650 / DPR 2を追加。高さいっぱいのPC画面では2列、低いノートPC画面では3列へ概念図を切り替える。CIに両端末相当のWebKitも追加。実機確認と、通信制限によりローカルWebKit取得ができない点はREVIEW.mdに記載。
