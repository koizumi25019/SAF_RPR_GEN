# SAF / Code Atlas

SAF_RPR_GEN の `src/` を、全体の概念フロー → 機能 → ファイル → 関数 → 実ソースの順に探索する静的Webアプリです。
Doxygen XMLとソースの字句走査からJSONを作り、React Flowで描画します。研究プログラムのコンパイル・実行や、有料API・CDN・サブモジュールの取得は必要ありません。

設計レビューは [DESIGN.md](DESIGN.md#16-実装前レビュー2026-12-16)、実装後の検証と制限は [REVIEW.md](REVIEW.md) を参照してください。P0〜P6が今回の範囲です。P7の関数内部の制御フロー解析は含みません。

## 起動

Node.js 24 LTS、Doxygen 1.9.8、Graphvizを使用します。CIはUbuntu 24.04のapt版を使い、実際のバージョンを画面のデータに記録します。

```sh
# Ubuntuでシステム依存を導入する場合
sudo apt-get update
sudo apt-get install -y doxygen graphviz

cd visualizer
npm ci
npm run build
npm run preview
# http://localhost:4173/SAF_RPR_GEN/
```

開発は `npm run analyze` の後に `npm run dev`。アナライザの出力先は `web/public/data/`、Doxygenは `.cache/doxygen/`、配信成果物は `dist/` です。これらはGit管理しません。
`DOXYGEN=/path/to/doxygen` で実行ファイルを変更できます。Doxygenを起動するcwdは常に `visualizer/` です。
`VISUALIZER_BASE=/other-path/` でViteの配信パスを変更できます。既定はGitHub Pages用の `/SAF_RPR_GEN/` です。

## 操作

- **概念フロー**は人が記述した処理の説明です。**静的な関係**はDoxygenと字句走査から抽出した関係です。同じ図に混在させません。
- 機能・ファイル・概念カードから中へ進みます。関数カードは詳細を選択し、「中心にする」でその関数の呼び出し元・先へ移動します。
- 「＋ 展開」で次の呼び出し層と間接候補を追加。「−」で元へ戻します。深さは1〜3、表示は最大150ノードです。循環・再帰でも同じIDを重複生成しません。
- 実線は直接呼び出し、点線は関数のアドレス参照、破線は間接呼び出しの**候補**です。外部ライブラリは既定で非表示、C/POSIXは追加の切替があります。
- コードタブはファイル全体を遅延読み込みし、選択関数の範囲を強調します。呼び出し一覧の行番号から呼び出し箇所へジャンプできます。折返し・横スクロール・固定行番号に対応します。
- `GitHub · SHA固定` とDoxygenは解析コミットに対応します。「最新のbaseline」は行位置が変わる可能性があります。存在するDoxygenの呼出/呼出元SVGにもリンクします。
- `/`・`⌘K`・`Ctrl+K` で関数名・ファイル名・日本語の処理内容を検索。検索内は↑↓・Enter・Escに対応します。`[` / `]` は履歴、Escは全体へ戻ります。
- スマホはピンチ・移動、詳細の3段階ボトムシート、メニュー、一覧による探索に対応します。ハンドルを上下にスワイプするか、タップして高さを切り替えます。
- 図が細かいときは「一覧」を使えます。各項目はキーボードでも操作可能です。PCでは詳細パネルの境界をドラッグ、または境界にフォーカスして左右キーで幅を変更できます。
- テーマはシステム/ライト/ダーク。テーマとPCのパネル幅をブラウザに保存します。検索語やソースは外部へ送信しません。

共有URLはHash方式です。例:

```text
#/feature/fdp
#/file/src%2Ffdp%2Fanalysis.c
#/fn/src%2Ffdp%2Fanalysis.c%3A%3AAnalyzeOneFault?d=2&tab=code&line=82
```

## 日本語解説の更新と公開可否

`content/features.yaml` が機能分類・明示タグ、`content/flows/*.yaml` が概念図、`content/descriptions/*.yaml` が解説です。型と検証規則は `analyzer/src/schema.ts` に集約しています。詳細本文はMarkdownに対応し、raw HTMLを実行しません。

初稿は56関数、全て `draft` です。主要7関数（main / AnalyzeFaultDensity / AnalyzeOneFault / FaultPoolRun / InlineXID / RunBDD / WriteTPGModel）とその直接の内部呼出先を網羅しています。残りの関数でも実ソースと取得できた直前コメントを表示します。「下書き」「ソースのコメントより」「要確認」は混同しません。

| 検出 | 通常ビルド・公開 | 表示 |
|---|---|---|
| 本体/署名の指紋ずれ | 継続 | 解説を残し、変更理由と要確認を表示 |
| calls/notCallsの不一致 | 継続 | 呼び出し主張の不一致を表示 |
| 解説対象の削除・改名 | 継続 | 孤立解説をレポートへ記録 |
| 未作成・未分類・古い概念参照/移動先 | 継続 | 統計・警告。新コードは未分類から探索可能 |
| 概念順序と静的到達性の不一致 | 継続 | 要確認。実行順を証明する検査ではない |
| 既存archifyの古い行参照 | 継続 | 参考資料として警告付きリンク |
| 壊れたYAML/スキーマ、重複ID、概念辺の不正端点 | 停止 | 編集形式を修正する必要あり |
| 空/破損した解析データ、ビルド・動作・成果物検証失敗 | 停止 | 有効な成果物がないため更新しない |

解説の更新漏れを理由にPages全体を止めません。`npm run validate:strict` は編集用の任意検査で、警告があれば非ゼロ終了します。デプロイはこのコマンドに依存しません。現状は既存archifyの警告があるため、strictは非ゼロになります。

関数本体と署名は別々にSHA-256の先頭16桁を保持します。コメント・トークン間の空白のみ無視し、文字列・文字定数・演算子・トークン境界は保持します。整形で指紋を変えず、ソルバオプションや出力文字列の変更を見逃さないためです。

```sh
npm run analyze
npm run validate
npm run report

# 旧コミットとのソース差分・旧新の指紋・主張を表示するだけ。保存しない
npm run content:accept -- 'src/fdp/analysis.c::AnalyzeOneFault'

# 人がソースと説明・主張を照合した後、指定IDの指紋だけ採用する
npm run content:accept -- 'src/fdp/analysis.c::AnalyzeOneFault' --yes
```

acceptは全関数の一括更新をしません。statusやcalls/notCallsも書き換えません。解析後にソースが変わっていたら拒否し、atCommitを再現できるようsrcのコミット済み状態を要求します。`reviewed`への変更は別途人が行います。削除・改名では解説ID/refs/drillToを修正してください。解説の`aliases`には移行先IDを明示できます。

概念エッジの `skipCheck` は理由文字列です。並列通信・ループ戻り等、静的到達性では説明できない辺に理由を付けてください。

## 検証

```sh
npm run check             # tsc + ESLint + vitest（隔離C/XMLフィクスチャ）
npm run build            # Doxygen → 解析 → 通常検証 → Vite → HTML/archify同梱
npm run verify:artifacts  # HTML/SVG・関数リンク、実ソース、サイズの検証
npx playwright install --with-deps chromium
npm run e2e              # PC / Pixel 5 / iPhone 17e / MacBook Neo相当のChromium
npm run scope -- 1ae798b  # 実装差分がvisualizer/と専用workflowだけか
```

既存Chromiumを使う場合は `PLAYWRIGHT_CHROMIUM_EXECUTABLE=/usr/bin/chromium npm run e2e`。
スクリーンショットは `.cache/screenshots/`、失敗時のtraceは `test-results/` へ保存します。
iPhone 17eはPlaywright公式定義（画面390×844、操作バーを考慮したviewport 390×651）を使います。MacBook Neo向けは1204×650 CSS px、DPR 2の想定です。表示設定やブラウザの操作バーで実際の領域は変わります。
`VISUALIZER_WEBKIT=1 npm run e2e` ではiPhone 17e/MacBook Neo相当のWebKitも追加します（先に `npx playwright install --with-deps webkit`）。CIはChromiumとWebKitの両方を実行します。実機Safariの確認を代替するものではありません。

サイズ予算は初期JS gzip 250 KiB、配信成果物100 MiB。ソース・Markdown・Cハイライトは遅延読み込みします。初期操作3秒という設計値は目標であり、実端末・実回線での保証はしていません。

C/C++プログラム本体を変更していないため、本体のビルド・CTest・実験や期待値の再生成は行いません。CIは生成前後の作業ツリーを比較し、ソースへの書き込みを検出します。

## GitHub PagesとCI

追加ワークフローは `.github/workflows/visualizer.yml` だけです。

- 開発ブランチへのpush・対象PR・手動実行はビルドと検証のみ。
- **baselineへのpushイベントだけ**がPages artifactをアップロードし、deployを実行します。PRや手動実行からの公開はありません。
- baselineの日常的な研究コード更新を、可視化専用の変更範囲ガードで拒否しません。専用開発ブランチのPRにだけガードを掛けます。生成処理が入力を変更しない検査は常時実行します。
- Job Summaryに不整合・解説率・未解決シンボル・サイズを記録し、スクリーンショットとtraceを14日間保存します。コミット数/関数数を固定した実データの断定テストで、将来の正常なソース追加を拒否しません。

初回公開には、利用者がリポジトリの **Settings → Pages → Source: GitHub Actions** を設定し、内容を確認してbaselineへマージする必要があります。`github-pages`環境のブランチ保護がbaselineを許可することも確認してください。本実装作業では設定変更・マージ・公開を行いません。

## 解析の限界

Doxygenの宣言/定義をbodyfileで統合し、同名staticはファイルごとに分離します。辺の「箇所数」は字句上の出現数であり、実行回数ではありません。CMake SOURCESとの相違も警告します。srcの全C/Hファイルを解析し、ビルドへの所属は別に記録します。

完全なプリプロセッサ展開・型解析・動的解析は行いません。`ENABLE_PREPROCESSING=YES / MACRO_EXPANSION=NO / SEARCH_INCLUDES=NO`です。特に`ALLOC_MEM`等のマクロ経由の関係は未解決として残り得ます。間接呼出の候補は、同一翻訳単位の同じテーブルへの関数代入から取得する保守的な推定です。FaultTask/FaultFinishの実行先を勝手に確定しません。

既存 `.archify` の原本は変更せず、HTMLだけを同梱します。古い行範囲の修正・関数内制御フロー・実機検証は今回行っていません。ローカルWebKitの取得はCloudの通信制限で拒否されたため、WebKit検証はCI側に設定しています。

外部パッケージは [THIRD_PARTY.md](THIRD_PARTY.md) を参照。配信成果物の `licenses.txt` に本番依存と推移的依存のライセンス本文を同梱します。
