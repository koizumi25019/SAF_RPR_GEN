# 外部パッケージ

アプリとアナライザの依存はnpmの公式配布metadata/LICENSEで確認し、package-lock.jsonに固定しています。ライセンス本文は各配布パッケージのLICENSEを参照してください。

| パッケージ | ライセンス | 公式ソース |
|---|---|---|
| React / React DOM | MIT | https://github.com/facebook/react |
| @xyflow/react | MIT | https://github.com/xyflow/xyflow |
| @dagrejs/dagre | MIT | https://github.com/dagrejs/dagre |
| fast-xml-parser | MIT | https://github.com/NaturalIntelligence/fast-xml-parser |
| yaml | ISC | https://github.com/eemeli/yaml |
| Zod | MIT | https://github.com/colinhacks/zod |
| highlight.js | BSD-3-Clause | https://github.com/highlightjs/highlight.js |
| react-markdown | MIT | https://github.com/remarkjs/react-markdown |

Doxygen（GPL）・Graphviz（EPL）はビルド用ツールとして呼び出します。生成されたDoxygen HTMLに含まれるJS/CSSと表示される各ライセンス表示は、そのまま配信成果物に保持します。React Flowの帰属表示も保持しています。Webフォント・画像CDN・有料APIは使いません。
