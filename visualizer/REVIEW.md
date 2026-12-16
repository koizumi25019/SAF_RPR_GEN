# 実装レビュー・検証記録

2026-12-16、`feature/code-visualizer`、設計コミット `1ae798b` を起点にレビュー・実装した記録。
初版の妥当性評価と一次資料は [DESIGN.md §16](DESIGN.md#16-実装前レビュー2026-12-16)、操作・運用は [README.md](README.md) を参照。

## 設計レビューの結論

Doxygen XML/HTML → ビルド時のTypeScript解析 → 静的JSON → React Flowの構成を採用した。
概念フローを解析事実から分離し、定義ファイルと関数名のIDで階層をつなぎ、ソースをファイル単位で配信する方針はこの規模に適する。
外部Cライブラリをビルドせずに解析でき、研究プログラムへのフックも不要。

初版の以下の点は修正した。

| 指摘 | 修正と確認 |
|---|---|
| ハッシュから文字列を除くと、ソルバ設定・出力仕様の変更を見逃す | Cトークン列に文字列・文字定数・演算子を保持。コメント/空白の不変性と式/リテラル変更の検出をテスト |
| claim/orphan/主要解説の不足で公開を止めると、日常的なコード更新が滞る | 通常検証は警告と鮮度表示を生成して継続。任意のstrict検査を分離。不整合を注入したUIでもコード表示を検証 |
| baseline全体に専用PR用の範囲ガードを適用すると、本来の研究変更を拒否する | 専用開発ブランチのPRだけを対象にする。生成前後の作業ツリー比較は常時実行 |
| Doxyfileの相対出力先が実行cwdと不一致 | 全てvisualizer/.cacheへ。公式1.9.8設定でTOGGLEを確認 |
| 関数名だけの統合では同名staticを誤統合し得る | bodyfileと関数名で統合、宣言IDをaliasesへ。隔離XMLで検証 |
| Doxygen referencesは直接呼出とアドレス参照を区別しない | 字句上の使用形でcall/refを分類。間接候補を別辺/疑似ノードにして未確定と表示 |
| XMLのmixed contentを通常オブジェクトとして結合すると型の順序が崩れる | type要素を生の順序で読み、`const <ref>Foo</ref> *` → `const Foo *`を回帰テスト |
| React Flow 13では旧版の描画前提が異なる | 公開型/公式配布ソースを確認し、寸法変更をuseNodesStateに反映。初期計測後に仮想化・fitView、paddingは%指定。画面内に全体が収まるE2Eを追加 |
| 展開の隣接ノードを二重計数すると、150件未満でも制限扱いになる | ID単位の計数に変更。80件で制限しない/150件で制限するテスト |
| モバイルで展開ボタンから親の選択イベントまで発火する | 主操作・展開・中心移動を独立したボタンに分け、不要な親clickを除去 |
| スワイプ後にclickまで発火するとシートの中間段階を飛ばす | ドラッグを検出してclickと区別。通常タップ・peek/half/fullは維持 |
| 文字のコントラスト、表示テキストとアクセシブル名の不一致 | 配色とラベル構造を修正。PC・両スマホプロファイル、ライト/ダークでaxe検証 |

## フェーズの結果

| フェーズ | 結果 |
|---|---|
| P0 | Vite/React/TypeScript、単一npm package、lockfile、Lint、テスト、README |
| P1 | Doxygen抽出・正規化・call/ref・外部/間接・コメント・指紋・SCC・決定的JSON・SHA/ツール情報 |
| P2 | 10機能と明示タグ、概念図3件、56関数の日本語初稿、検証・accept・report。全てdraft。主要7関数と直接の内部呼出先を網羅 |
| P3 | 全体→機能→ファイル→関数、Hash URL、パンくず、説明/コード/呼出、SHA表示、別々の概念/静的ビュー |
| P4 | 日本語検索、展開/折りたたみ、深さ、外部切替、呼出行ジャンプ、GitHub/Doxygen/SVG/archify、再帰/SCC枠、150ノード上限 |
| P5 | スマホのボトムシート/メニュー/一覧/タッチ操作、テーマ保持、PC分割幅、reduced-motion、アクセシビリティ。実機確認は未実施 |
| P6 | 専用workflow、Pages用baseとHashルーティング、HTML/archify同梱、範囲/入力保全ガード、Summary・スクリーンショットartifact。公開はbaseline pushだけ |
| P7 | 今回対象外。関数内制御フロー解析の依存・タブは追加していない |

React標準状態とHashイベントの小さなルータを使い、追加の状態/ルーティングライブラリは導入しなかった。320関数規模の検索は正規化済み索引の部分一致と前方優先で日本語にも対応する。Zodで入力/生成物を検証し、型の二重定義を避けた。Markdown・ソース・ハイライトは遅延ロード。

## 解析の実測

| 項目 | 結果 |
|---|---|
| 対象 | srcの62ファイル（C 36 / H 26）。CMake SOURCESとの不一致なし |
| 関数 | 320。宣言と定義を統合し、ヘッダ内inlineも含む |
| 内部の関係 | 442辺 = 直接呼出393 + アドレス参照49 |
| 外部/間接を含む全辺 | 1,006辺（外部呼出524 + 間接候補40を別種で追加） |
| 外部シンボル | 120 |
| 間接呼び出し | 7箇所。テーブル候補40辺。FaultTask/FaultFinishの候補なしも明示 |
| 自己再帰 | ComputeLevelOf / que2_qsort の2関数 |
| 多関数SCC | 0。相互再帰は隔離C/XMLで検証 |
| 解説 | 56/320（17.5%）、全てdraft。stale/claim/orphan/未分類/主要解説の不足は0 |
| Doxygen警告 | 48行。元のパラメータ文書等に由来し、警告として記録 |
| 既存図 | archifyの古い行参照を検出。原本を変更せず参考資料として同梱 |

既知の経路も解析結果で確認した。mainからOPT/read_nl/AnalyzeFaultDensity/RunCoverage/RunIsopへの直接呼出がある。AnalyzeOneFaultからWriteTPGModel/InlineXIDを直接呼び、RunBDDはEmitFaultResultを経由する。AnalyzeSerialFaultからAnalyzeOneFaultを直接呼ぶ一方、ワーカーのtask実行は間接呼出である。

## 実行した検証

- `npm ci`：lockfileから再インストール成功。
- `npm run check`：TypeScript、ESLint、vitest **21件成功**。宣言統合、別ファイル同名static、call/ref、リテラル、型のXML順序、再帰/SCC、間接候補、外部、コメント、指紋、編集警告/公開可否、スキーマ、URL/検索/上限を検証。
- `npm run build`：Doxygen 1.9.8 / Graphviz / Node 24で成功。研究用サブモジュールの取得・本体ビルドは不要。
- 決定性：同じ入力で、meta.json以外の **67 JSONがバイト一致**。Doxygenを含む再生成と、XML再利用の再生成で確認。
- `npm run verify:artifacts`：HTML/SVG **1,058件**の内部参照、320関数のDoxygenリンク/アンカー、配信ソース62ファイルと入力の一致を確認。配信成果物は約 **15.9 MiB**、初期JS gzip約 **177 KiB**（Vite表記約183 kB）。
- Playwrightの初回 **18件成功**：desktop 1440×1000 / Pixel 5 / iPhone 13相当。その後、利用端末に合わせiPhone 17eとMacBook Neo向けプロファイルを追加。探索→実コード、呼出行、SHA/Doxygen、検索、展開/折りたたみ/再帰、配色保持、古い解説、画面幅、スクリーンショット、実行時例外を検証。
- axe：各プロファイルのライト/ダークでcritical/serious **0件**。
- `content:accept`：ID指定・`--yes`なしで差分と指紋だけ表示し、YAMLを変更しないことを確認。
- `npm audit --omit=dev --audit-level=high`：既知の脆弱性0件。
- `npm run scope -- 1ae798b` / `git diff --check`：許可範囲と空白検査を通過。本体・実験結果・期待値・既存ビルド設定は変更なし。

スクリーンショットは `.cache/screenshots/{desktop,pixel,iphone17e,macbook-neo}-{overview,source}.png` に保存。CIでもreview artifactに保存する。デスクトップ全体図ではノードが画面内に収まることも検証した。

## 公開・残る制限

baselineへのマージ、Pages設定変更、公開はしていない。ワークフローは開発ブランチ/PR/手動では公開せず、baseline pushのみdeployする。初回設定とマージは利用者が内容を確認して行う。

解説の更新漏れとサイトの破損は区別する。stale/claim/orphan/未分類/参照切れ/主要解説の不足は公開継続。スキーマ破損・空の解析・ビルド/動作/成果物の不備は停止する。strictは公開に依存させない。ソース改名時は、E2Eも古い概念参照だけに依存せず現在の機械的階層を探索する。

残る制限は、完全なマクロ/型/動的解析をしないこと、関数ポインタ候補を確定しないこと、日本語解説が人のレビュー待ちであること、実機Safari/Androidや実回線での性能を測定していないこと。iPhoneもChromiumのエミュレーションで、WebKit実機の保証はしない。

Viteは非圧縮500 kB超のchunkと依存の`use no memo`指示に関する通知を出す。初期gzip予算内でビルド・動作検証は成功しており、通知を抑制していない。本体のCTest・実験・期待値の再生成は行っていない。


## 利用端末の追加条件

ユーザーのiPhone 17e / MacBook Neoでの閲覧を想定し、Playwright公式のiPhone 17e定義（390×651のviewport、390×844のscreen、DPR 3）と、MacBook Neo向けの1204×650 / DPR 2を追加した。後者はブラウザ内容領域の想定であり、Apple公式仕様をこの環境から取得できたという意味ではない。実際の表示設定・ツールバーにより変わる。

狭い高さで概念図を3列の読み順へ切り替え、コンパクトなPCヘッダにする。iPhoneの初期位置も実際のキャンバス高に合わせる。MacBook Neo向けの幅でも詳細パネルをリサイズ可能とし、キーボード変更・リロード後の保持を検証対象にした。

iPhone 17e / MacBook Neo相当のWebKitプロジェクトをCIに追加。ローカルの `playwright install webkit` は配布CDNへの接続がCloudの送信先制限で403拒否となった。権限やTLS設定は変えていない。ローカルのChromiumエミュレーションとCIのWebKit、実機Safariは別の検証として扱う。

GitHub Actionsは公式の最新安定リリースAPIとtagのaction.ymlを確認し、checkout v7.0.1 / setup-node v7.2.0 / upload-artifact v7.0.2 / upload-pages-artifact v5.0.0 / deploy-pages v5.0.1に固定した。


追加端末のローカル結果：Chromiumの4プロファイルで24件成功。最後のシート表示・接続位置・リサイズ調整後、iPhone 17e / MacBook Neoの12件も再実行し全件成功。説明の古さ・本体指紋の修正はなく、最終のstale/claim/orphanは0。シートが開いてから選択関数へスクロールすること、選択行が実際に画面内にあることをアサートした。レスポンシブ配置でHandleが移動したときは公式useUpdateNodeInternalsで接続位置を再計測する。
