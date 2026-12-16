import { lazy, Suspense, useRef } from 'react';
import type { Dataset, FunctionNode, FileNode, Edge } from '../../../analyzer/src/schema.ts';
import { asset, routeHref, updateQuery } from '../lib/route.ts';
const CodePanel = lazy(() => import('./CodePanel.tsx'));
const Markdown = lazy(() => import('react-markdown'));
export function ExternalLink({ href, children }: { href: string; children: React.ReactNode }) {
  return (
    <a href={href} target="_blank" rel="noopener noreferrer">
      {children} ↗
    </a>
  );
}
type Props = {
  data: Dataset;
  fn?: FunctionNode;
  file?: FileNode;
  tab: string;
  line: number;
  sheet: string;
  onSheet: (sheet: string) => void;
  onClose: () => void;
};
export default function DetailPanel({ data, fn, file, tab, line, sheet, onSheet, onClose }: Props) {
  const description = data.content.find((d) => d.id === fn?.id);
  const gesture = useRef(0);
  const dragged = useRef(false);
  const feature = data.graph.features.find((f) => f.id === (fn?.featureId || file?.featureId));
  function callRow(edge: Edge, incoming: boolean, index: number) {
    const target = data.graph.functions.find((f) => f.id === (incoming ? edge.from : edge.to));
    const ext = data.graph.externals.find((e) => e.id === edge.to);
    const owner = incoming ? edge.from : edge.from;
    return (
      <li key={`${edge.from}/${edge.to}/${index}`}>
        <div>
          {target ? (
            <a href={routeHref('function', target.id)}>{target.name}</a>
          ) : (
            <span className="mono">{ext?.name || edge.to}</span>
          )}
          <span className="relation-kind">
            {edge.kind === 'ref'
              ? 'アドレス参照'
              : edge.kind === 'indirect-candidate'
                ? '間接候補・未確定'
                : ext
                  ? '外部呼び出し'
                  : '直接呼び出し'}
          </span>
        </div>
        <button
          className="text-button"
          onClick={() => {
            if (incoming)
              location.hash = `${routeHref('function', owner)}?tab=code&line=${edge.line}`;
            else updateQuery({ tab: 'code', line: edge.line });
          }}
        >
          L{edge.line} · {edge.count}箇所 → コード
        </button>
      </li>
    );
  }
  const outgoing = fn ? data.graph.edges.filter((e) => e.from === fn.id) : [],
    incoming = fn ? data.graph.edges.filter((e) => e.to === fn.id) : [];
  return (
    <aside className={`detail-panel sheet-${sheet}`} aria-label="詳細パネル">
      <button
        className="sheet-handle"
        onPointerDown={(e) => {
          gesture.current = e.clientY;
          dragged.current = false;
          e.currentTarget.setPointerCapture(e.pointerId);
        }}
        onPointerUp={(e) => {
          const delta = e.clientY - gesture.current;
          if (Math.abs(delta) > 24) {
            dragged.current = true;
            onSheet(
              delta < 0 ? (sheet === 'peek' ? 'half' : 'full') : sheet === 'full' ? 'half' : 'peek',
            );
          }
        }}
        onClick={() => {
          if (dragged.current) {
            dragged.current = false;
            return;
          }
          onSheet(sheet === 'full' ? 'peek' : 'full');
        }}
        aria-label="詳細パネルの高さを切り替え"
      >
        <span />
      </button>
      <div className="detail-heading">
        <div>
          <span className="eyebrow">
            {fn ? 'FUNCTION' : file ? 'SOURCE FILE' : 'PROJECT GUIDE'}
          </span>
          <h2>{fn?.name || file?.path.split('/').at(-1) || 'コードを、たどる。'}</h2>
        </div>
        <button className="icon-button" onClick={onClose} aria-label="詳細パネルを閉じる">
          ×
        </button>
      </div>
      <div className="detail-tabs" role="tablist" aria-label="詳細の種類">
        {[
          ['description', '説明'],
          ['code', 'コード'],
          ['calls', '呼び出し'],
        ].map(([id, label]) => (
          <button
            key={id}
            role="tab"
            id={`tab-${id}`}
            aria-selected={tab === id}
            aria-controls="detail-content"
            onClick={() => {
              updateQuery({ tab: id });
              onSheet('full');
            }}
          >
            {label}
          </button>
        ))}
      </div>
      <div
        className="detail-body"
        role="tabpanel"
        id="detail-content"
        aria-labelledby={`tab-${['description', 'code', 'calls'].includes(tab) ? tab : 'description'}`}
      >
        {tab === 'code' ? (
          <Suspense fallback={<p>コード表示を準備中…</p>}>
            <CodePanel file={file} fn={fn} line={line} />
          </Suspense>
        ) : tab === 'calls' ? (
          fn ? (
            <>
              <p className="muted">静的解析で得た関係です。条件分岐・実行回数を表しません。</p>
              <h3>
                呼び出し先・参照先 <span>{outgoing.length}</span>
              </h3>
              <ul className="call-list">{outgoing.map((e, i) => callRow(e, false, i))}</ul>
              {!outgoing.length && <p className="muted">検出された関係はありません。</p>}
              <h3>
                呼び出し元・参照元 <span>{incoming.length}</span>
              </h3>
              <ul className="call-list">{incoming.map((e, i) => callRow(e, true, i))}</ul>
              {!!fn.indirectCalls.length && (
                <>
                  <h3>間接呼び出し</h3>
                  {fn.indirectCalls.map((c, i) => (
                    <p key={i}>
                      <code>{c.expression}</code> · L{c.line} · 候補 {c.candidates.length}{' '}
                      件。実行先は確定しません。
                    </p>
                  ))}
                </>
              )}
              {!!fn.unresolved.length && (
                <>
                  <h3>未解決・マクロの可能性</h3>
                  <p className="mono">{fn.unresolved.join(', ')}</p>
                </>
              )}
            </>
          ) : (
            <p className="muted">関数を選択してください。</p>
          )
        ) : fn ? (
          <>
            <div className="badges">
              <span className="badge">{fn.static ? 'static' : '公開関数'}</span>
              {fn.tags.map((t) => (
                <span className="badge" key={t}>
                  {t}
                </span>
              ))}
              {fn.recursive && <span className="badge">↻ 自己再帰</span>}
              {fn.sccId && <span className="badge">↔ 相互再帰・循環</span>}
            </div>
            {description ? (
              <>
                <div className={`explanation-state ${description.state !== 'ok' ? 'warning' : ''}`}>
                  <span>
                    {description.status === 'draft'
                      ? '下書き · レビュー待ち'
                      : 'レビュー済みの解説'}
                  </span>
                  {description.state !== 'ok' && (
                    <strong>
                      要確認 ·{' '}
                      {description.state === 'claim-violated'
                        ? '呼び出し主張が不一致'
                        : 'コード変更あり'}
                    </strong>
                  )}
                </div>
                <p className="lead-description">{description.summary}</p>
                {description.staleReasons?.length ? (
                  <p className="warning-text">{description.staleReasons.join(' / ')}</p>
                ) : null}
                {description.detail && (
                  <Suspense fallback={<p>{description.detail}</p>}>
                    <Markdown
                      components={{
                        a: ({ href, children }) => (
                          <ExternalLink
                            href={
                              href?.startsWith('docs/')
                                ? `${data.meta.repo.url}/blob/${data.meta.commit.sha}/${href}`
                                : href || '#'
                            }
                          >
                            {children}
                          </ExternalLink>
                        ),
                      }}
                    >
                      {description.detail}
                    </Markdown>
                  </Suspense>
                )}
                {description.inputs?.length ? (
                  <>
                    <h3>入力</h3>
                    <ul>
                      {description.inputs.map((t) => (
                        <li key={t}>{t}</li>
                      ))}
                    </ul>
                  </>
                ) : null}
                {description.outputs?.length ? (
                  <>
                    <h3>出力</h3>
                    <ul>
                      {description.outputs.map((t) => (
                        <li key={t}>{t}</li>
                      ))}
                    </ul>
                  </>
                ) : null}
                {description.notes?.map((n) => (
                  <p className="muted" key={n}>
                    {n}
                  </p>
                ))}
                {description.links?.map((l) => (
                  <p key={l.href}>
                    <ExternalLink
                      href={
                        l.href.startsWith('docs/')
                          ? `${data.meta.repo.url}/blob/${data.meta.commit.sha}/${l.href}`
                          : l.href
                      }
                    >
                      {l.label}
                    </ExternalLink>
                  </p>
                ))}
              </>
            ) : (
              <p className="muted empty-description">
                解説未作成。コードとソースのコメントを参照してください。
              </p>
            )}
            {fn.sourceComment && (
              <details className="source-comment" open={!description}>
                <summary>ソースのコメントより</summary>
                <pre>{fn.sourceComment}</pre>
              </details>
            )}
            <div className="function-location">
              <span>{fn.file}</span>
              <span>
                L{fn.line}–L{fn.bodyEnd}
              </span>
            </div>
            <pre className="signature">{fn.signature}</pre>
            <button
              className="primary-button"
              onClick={() => {
                updateQuery({ tab: 'code', line: fn.line });
                onSheet('full');
              }}
            >
              ソースコードを表示 <span>↗</span>
            </button>
            <div className="resource-links">
              <ExternalLink href={fn.githubUrl}>GitHub · SHA固定</ExternalLink>
              <ExternalLink href={asset(fn.doxygenUrl)}>Doxygen</ExternalLink>
              {fn.callGraphUrl && (
                <ExternalLink href={asset(fn.callGraphUrl)}>呼び出しグラフ SVG</ExternalLink>
              )}
              {fn.callerGraphUrl && (
                <ExternalLink href={asset(fn.callerGraphUrl)}>呼び出し元 SVG</ExternalLink>
              )}
              <ExternalLink
                href={
                  fn.githubUrl
                    .replace(`/blob/${data.meta.commit.sha}/`, '/blob/baseline/')
                    .split('#')[0]
                }
              >
                最新のbaseline（行位置は変動）
              </ExternalLink>
            </div>
            <h3>この関数が登場する概念図</h3>
            <ul className="simple-list">
              {data.flows
                .filter((f) => f.nodes.some((n) => n.refs.includes(fn.id)))
                .map((f) => (
                  <li key={f.id}>
                    <a href={routeHref('flow', f.id)}>{f.title} →</a>
                  </li>
                ))}
            </ul>
          </>
        ) : file ? (
          <>
            <p className="lead-description">{feature?.label}</p>
            <p>{feature?.summary}</p>
            <div className="stats-row">
              <span>
                {file.functions.length}
                <small>関数</small>
              </span>
              <span>
                {file.lines}
                <small>行</small>
              </span>
            </div>
            <button
              className="primary-button"
              onClick={() => {
                updateQuery({ tab: 'code' });
                onSheet('full');
              }}
            >
              ファイルのソースを表示 ↗
            </button>
            <h3>関数一覧</h3>
            <ul className="simple-list">
              {file.functions.map((id) => (
                <li key={id}>
                  <a href={routeHref('function', id)}>{id.split('::')[1]} →</a>
                </li>
              ))}
            </ul>
            <div className="resource-links">
              <ExternalLink href={file.githubUrl}>GitHub</ExternalLink>
              {file.doxygenUrl && (
                <ExternalLink href={asset(file.doxygenUrl)}>Doxygen</ExternalLink>
              )}
            </div>
          </>
        ) : (
          <>
            <p className="lead-description">研究プログラムの全体像から、1行のソースコードまで。</p>
            <p>
              概念フローで処理の目的をつかみ、機能・ファイル・関数へ進めます。静的タブでは実際の呼び出し関係を確認できます。
            </p>
            <div className="stats-row">
              <span>
                {data.meta.stats.functions}
                <small>関数</small>
              </span>
              <span>
                {data.meta.stats.files}
                <small>ファイル</small>
              </span>
            </div>
            <h3>はじめの一歩</h3>
            <ol className="getting-started">
              <li>カードを選んで処理の中へ</li>
              <li>関数を選んで日本語の説明を確認</li>
              <li>コードタブで実ソースを読む</li>
            </ol>
            <a className="primary-button" href={routeHref('feature', 'fdp')}>
              FDP計算から探索する <span>↗</span>
            </a>
            <h3>データの鮮度</h3>
            <p className="muted">
              解説 {data.report.stats.coverage}% · 下書き {data.report.stats.draft}件 · 要確認{' '}
              {data.report.stats.stale + data.report.stats.claims}件 · 孤立{' '}
              {data.report.stats.orphans}件
            </p>
            <details>
              <summary>検証レポート・解析の制限</summary>
              {data.report.issues.map((issue, i) => (
                <p className="warning-text" key={i}>
                  {issue.code}: {issue.id} — {issue.message}
                </p>
              ))}
              {data.meta.limitations.map((l) => (
                <p className="muted" key={l}>
                  {l}
                </p>
              ))}
            </details>
          </>
        )}
        {data.meta.archify.length > 0 &&
          ((!fn && !file) || file?.id === 'src/fdp/worker_pool.c') && (
            <div className="archify">
              <h3>既存の詳細シーケンス図</h3>
              {data.meta.archify.map((a) => (
                <p key={a.url}>
                  <ExternalLink href={asset(a.url)}>親子プロセスの並列実行</ExternalLink>
                  {a.stale && <small className="warning-text">参考資料 · 行参照を要確認</small>}
                </p>
              ))}
            </div>
          )}
      </div>
    </aside>
  );
}
