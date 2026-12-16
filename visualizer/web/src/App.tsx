import { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import type { Dataset, FileNode, FunctionNode } from '../../analyzer/src/schema.ts';
import GraphCanvas from './graph/GraphCanvas.tsx';
import { buildView, type VisualNode } from './graph/views.ts';
import DetailPanel from './panels/DetailPanel.tsx';
import SearchBox from './SearchBox.tsx';
import { asset, parseRoute, routeHref, updateQuery } from './lib/route.ts';
function readTheme() {
  try {
    return localStorage.getItem('atlas-theme') || 'system';
  } catch {
    return 'system';
  }
}
function readPanelWidth() {
  const defaultWidth = innerWidth >= 960 && innerWidth <= 1350 ? 310 : 350;
  try {
    return Math.max(
      290,
      Math.min(600, Number(localStorage.getItem('atlas-panel')) || defaultWidth),
    );
  } catch {
    return defaultWidth;
  }
}
export default function App() {
  const [dataset, setDataset] = useState<Dataset | null>(null),
    [error, setError] = useState('');
  const [route, setRoute] = useState(() => parseRoute(location.hash));
  const [mobile, setMobile] = useState(matchMedia('(max-width: 959px)').matches);
  const [theme, setTheme] = useState(readTheme),
    [panelWidth, setPanelWidth] = useState(readPanelWidth);
  const [search, setSearch] = useState(false),
    [menu, setMenu] = useState(false),
    [list, setList] = useState(false);
  const [external, setExternal] = useState(false),
    [libc, setLibc] = useState(false),
    [tag, setTag] = useState('');
  const [sheet, setSheet] = useState('peek'),
    [panel, setPanel] = useState(true),
    [info, setInfo] = useState<VisualNode | null>(null);
  const infoDialog = useRef<HTMLDialogElement>(null);
  const previousPath = useRef(location.hash.split('?')[0]);
  useEffect(() => {
    const controller = new AbortController();
    const names = ['graph', 'flows', 'content', 'meta', 'report', 'search-index'];
    Promise.all(
      names.map(async (name) => {
        const response = await fetch(asset(`data/${name}.json`), { signal: controller.signal });
        if (!response.ok)
          throw new Error(`解析データの読み込みに失敗しました (${name}: ${response.status})`);
        return (await response.json()) as unknown;
      }),
    )
      .then((values) => {
        const data = Object.fromEntries(
          names.map((n, i) => [n === 'search-index' ? 'search' : n, values[i]]),
        ) as Dataset;
        if (!data.graph.functions?.length || data.meta.schemaVersion !== 1)
          throw new Error('対応していない解析データです。');
        setDataset(data);
      })
      .catch((e: unknown) => {
        if (!controller.signal.aborted) setError(String(e));
      });
    return () => controller.abort();
  }, []);
  useEffect(() => {
    const listener = () => {
      const path = location.hash.split('?')[0];
      if (path !== previousPath.current) setSheet('peek');
      previousPath.current = path;
      setRoute(parseRoute(location.hash));
      setInfo(null);
      setMenu(false);
      setPanel(true);
    };
    window.addEventListener('hashchange', listener);
    return () => window.removeEventListener('hashchange', listener);
  }, []);
  useEffect(() => {
    const media = matchMedia('(max-width: 959px)'),
      listener = () => setMobile(media.matches);
    media.addEventListener('change', listener);
    return () => media.removeEventListener('change', listener);
  }, []);
  useEffect(() => {
    const media = matchMedia('(prefers-color-scheme: dark)');
    const apply = () => {
      document.documentElement.dataset.theme =
        theme === 'system' ? (media.matches ? 'dark' : 'light') : theme;
    };
    apply();
    try {
      localStorage.setItem('atlas-theme', theme);
    } catch {
      /* Private browsing still supports the current session. */
    }
    media.addEventListener('change', apply);
    return () => media.removeEventListener('change', apply);
  }, [theme]);
  useEffect(() => {
    if (info) infoDialog.current?.showModal();
  }, [info]);
  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      if ((e.target as HTMLElement)?.matches('input, textarea, select') || search || info) return;
      if (e.key === '/' || (e.key.toLowerCase() === 'k' && (e.metaKey || e.ctrlKey))) {
        e.preventDefault();
        setSearch(true);
      }
      if (e.key === '[') history.back();
      if (e.key === ']') history.forward();
      if (e.key === 'Escape') {
        if (route.type !== 'home') location.hash = '#/';
        else setPanel(false);
      }
    };
    window.addEventListener('keydown', onKey);
    return () => window.removeEventListener('keydown', onKey);
  }, [search, info, route.type]);
  const view = useMemo(
    () => (dataset ? buildView(dataset, route, { external, libc, tag }) : null),
    [dataset, route, external, libc, tag],
  );
  const selectNode = useCallback((node: VisualNode) => {
    if (node.fn) {
      updateQuery({ s: node.id, line: undefined });
      setPanel(true);
      setSheet('half');
    } else if (node.target) location.hash = routeHref(node.target.type, node.target.id);
    else setInfo(node);
  }, []);
  const expand = useCallback((id: string) => {
    const current = parseRoute(location.hash).expanded;
    updateQuery({
      x: (current.includes(id) ? current.filter((v) => v !== id) : [...current, id]).join(','),
    });
  }, []);
  const center = useCallback((id: string) => {
    location.hash = routeHref('function', id);
    setSheet('half');
  }, []);
  if (error)
    return (
      <main className="loading">
        <h1>データを読み込めませんでした</h1>
        <p role="alert">{error}</p>
        <button onClick={() => location.reload()}>再読み込み</button>
      </main>
    );
  if (!dataset || !view)
    return (
      <main className="loading">
        <span className="brand-symbol">◧</span>
        <h1>SAF / Code Atlas</h1>
        <p role="status">コードの地図を読み込んでいます…</p>
      </main>
    );
  const data = dataset;
  const fn: FunctionNode | undefined = data.graph.functions.find((f) => f.id === route.selected);
  const file: FileNode | undefined = data.graph.files.find(
    (f) => f.id === (fn?.file || (route.type === 'file' ? route.id : '')),
  );
  const feature = data.graph.features.find(
    (f) =>
      f.id === (fn?.featureId || file?.featureId || (route.type === 'feature' ? route.id : '')),
  );
  const flow =
    route.mode === 'concept'
      ? data.flows.find((f) => f.id === (route.type === 'flow' ? route.id : 'overview'))
      : undefined;
  const tab = ['description', 'code', 'calls'].includes(route.tab) ? route.tab : 'description';
  const crumbs = [
    { title: '全体', href: '#/' },
    ...(feature ? [{ title: feature.label, href: routeHref('feature', feature.id) }] : []),
    ...(file ? [{ title: file.path.split('/').at(-1)!, href: routeHref('file', file.id) }] : []),
    ...(fn
      ? [{ title: fn.name, href: routeHref('function', fn.id) }]
      : route.type === 'flow'
        ? [{ title: flow?.title || route.id, href: routeHref('flow', route.id) }]
        : []),
  ];
  function saveWidth(width: number) {
    const n = Math.max(290, Math.min(600, width));
    setPanelWidth(n);
    try {
      localStorage.setItem('atlas-panel', String(n));
    } catch {
      /* Optional preference. */
    }
  }
  return (
    <div
      className={`atlas ${panel ? '' : 'panel-closed'}`}
      style={{ '--panel-width': `${panelWidth}px` } as React.CSSProperties}
    >
      <a
        className="skip-link"
        href="#main-content"
        onClick={(e) => {
          e.preventDefault();
          document.getElementById('main-content')?.focus();
        }}
      >
        本文へ移動
      </a>
      <header className="app-header">
        <a href="#/" className="brand">
          <span className="brand-symbol">◧</span>
          <span>
            SAF<span className="brand-divider">/</span>
            <b>Code Atlas</b>
          </span>
        </a>
        <span className="project-name">SAF_RPR_GEN</span>
        <div className="header-actions">
          <span className="header-search">
            <button
              className="search-trigger"
              onClick={() => setSearch(true)}
              aria-label="コードを検索"
            >
              <span aria-hidden="true">⌕</span>
              <span className="search-label">コードを検索</span>
            </button>
            <kbd aria-hidden="true">⌘ K</kbd>
          </span>
          <button
            className="icon-button"
            onClick={() =>
              setTheme((v) => (v === 'system' ? 'light' : v === 'light' ? 'dark' : 'system'))
            }
            aria-label={`配色: ${theme}。切り替え`}
          >
            {theme === 'dark' ? '☾' : theme === 'light' ? '☀' : '◐'}
          </button>
          <button
            className="icon-button mobile-menu"
            aria-expanded={menu}
            aria-label="探索メニュー"
            onClick={() => setMenu((v) => !v)}
          >
            ☰
          </button>
        </div>
      </header>
      <nav className={`sidebar ${menu ? 'menu-open' : ''}`} aria-label="機能の探索">
        <div className="sidebar-section">
          <span className="eyebrow">EXPLORE</span>
          <a className={route.type === 'home' ? 'active' : ''} href="#/">
            <span>◈</span>全体の流れ
          </a>
        </div>
        <div className="sidebar-section">
          <span className="eyebrow">
            MODULES <span>{data.graph.features.length}</span>
          </span>
          {data.graph.features.map((f, i) => (
            <a
              key={f.id}
              href={routeHref('feature', f.id)}
              className={feature?.id === f.id ? 'active' : ''}
            >
              <span className="feature-number">{String(i + 1).padStart(2, '0')}</span>
              <span>{f.label}</span>
              <small>{f.files.length}</small>
            </a>
          ))}
        </div>
        <div className="sidebar-bottom">
          <div className="data-status">
            <span />
            静的解析データ
          </div>
          <a
            href={`${data.meta.repo.url}/commit/${data.meta.commit.sha}`}
            target="_blank"
            rel="noopener noreferrer"
            className="mono"
          >
            {data.meta.commit.short} ↗
          </a>
          <small>{data.meta.commit.branch}</small>
          {data.meta.commit.dirty && <small className="warning-text">未コミットの変更を含む</small>}
        </div>
      </nav>
      {menu && (
        <button
          className="menu-backdrop"
          aria-label="メニューを閉じる"
          onClick={() => setMenu(false)}
        />
      )}
      <main id="main-content" className="workspace" tabIndex={-1}>
        <nav className="breadcrumbs" aria-label="現在位置">
          {crumbs.map((c, i) => (
            <span key={c.href}>
              {i > 0 && <span className="crumb-separator">/</span>}
              <a href={c.href} aria-current={i === crumbs.length - 1 ? 'page' : undefined}>
                {c.title}
              </a>
            </span>
          ))}
        </nav>
        <div className="workspace-title">
          <div>
            <span className="eyebrow">
              {route.mode === 'concept' ? 'THE BIG PICTURE' : 'FOLLOW THE CODE'}
            </span>
            <h1>
              {view.title}
              <span className="title-dot">.</span>
            </h1>
            <p>{view.subtitle}</p>
          </div>
          <button
            className="icon-button panel-toggle"
            aria-label="詳細パネルを表示"
            onClick={() => {
              setPanel((v) => !v);
              setSheet('half');
            }}
          >
            ◫
          </button>
        </div>
        <div className="graph-toolbar">
          <div className="mode-switch" role="group" aria-label="図の種類">
            <button
              aria-pressed={route.mode === 'concept'}
              onClick={() => {
                if (route.type === 'home') updateQuery({ mode: undefined, s: undefined });
                else location.hash = routeHref('flow', 'pipeline-one-fault');
              }}
            >
              概念フロー
            </button>
            <button
              aria-pressed={route.mode === 'static'}
              onClick={() => {
                if (route.type === 'home') updateQuery({ mode: 'static', s: undefined });
                else if (route.type === 'flow') location.hash = routeHref('feature', 'fdp');
              }}
            >
              静的な関係
            </button>
          </div>
          <div className="graph-options">
            {route.type === 'fn' && (
              <label>
                深さ
                <select
                  aria-label="探索の深さ"
                  value={route.depth}
                  onChange={(e) => updateQuery({ d: e.target.value })}
                >
                  {[1, 2, 3].map((d) => (
                    <option key={d}>{d}</option>
                  ))}
                </select>
              </label>
            )}
            {route.mode === 'static' && ['fn', 'file'].includes(route.type) && (
              <>
                <label>
                  <input
                    type="checkbox"
                    checked={external}
                    onChange={(e) => setExternal(e.target.checked)}
                  />
                  外部
                </label>
                {external && (
                  <label>
                    <input
                      type="checkbox"
                      checked={libc}
                      onChange={(e) => setLibc(e.target.checked)}
                    />
                    C/POSIX
                  </label>
                )}
                <select
                  aria-label="モデルタグ"
                  value={tag}
                  onChange={(e) => setTag(e.target.value)}
                >
                  <option value="">全タグ</option>
                  {['SAF', 'TDF', 'SAT'].map((t) => (
                    <option key={t}>{t}</option>
                  ))}
                </select>
              </>
            )}
            <button className="text-button" aria-pressed={list} onClick={() => setList((v) => !v)}>
              {list ? 'グラフ' : '一覧'}
            </button>
          </div>
        </div>
        {flow?.warnings?.length ? (
          <div className="flow-warning" role="status">
            要確認 · {flow.warnings.join(' / ')}
          </div>
        ) : null}
        {view.limited && (
          <div className="flow-warning" role="status">
            表示上限150件です。一覧・検索・中心にする操作で範囲を絞って探索してください。
          </div>
        )}
        <div className={`graph-area ${list ? 'list-mode' : ''}`}>
          {list ? (
            <ol className="node-list">
              {view.nodes.map((n) => (
                <li key={n.id}>
                  <button onClick={() => selectNode(n)}>
                    <span className="eyebrow">{n.badge || n.kind}</span>
                    <strong>{n.label}</strong>
                    <span>{n.summary}</span>
                  </button>
                </li>
              ))}
            </ol>
          ) : view.nodes.length ? (
            <GraphCanvas
              key={`${route.type}/${route.id}/${route.mode}`}
              view={view}
              mobile={mobile}
              overview={route.type === 'home' && route.mode === 'concept'}
              selected={route.selected}
              expanded={route.expanded}
              onSelect={selectNode}
              onExpand={expand}
              onCenter={center}
              onInfo={setInfo}
            />
          ) : (
            <div className="empty-view">
              <p>この範囲には表示する項目がありません。</p>
              {route.type === 'file' && (
                <button
                  onClick={() => {
                    updateQuery({ tab: 'code' });
                    setPanel(true);
                    setSheet('full');
                  }}
                >
                  ヘッダのソースを表示
                </button>
              )}
              <a href="#/">全体へ戻る</a>
            </div>
          )}
        </div>
        <footer className="graph-footer">
          <details className="legend" open={!mobile}>
            <summary>図の凡例</summary>
            {route.mode === 'concept' ? (
              <span>━━▶ 概念上の処理順序</span>
            ) : (
              <>
                <span>―▶ 直接呼出</span>
                <span>┄▶ アドレス参照</span>
                <span>╌▶ 間接候補</span>
                <span>↻ 再帰</span>
              </>
            )}
          </details>
          <span className="view-count">
            {view.nodes.length} nodes ·{' '}
            {route.mode === 'concept' ? '手書きの概念図' : 'Doxygen + 字句走査'}
          </span>
        </footer>
      </main>
      {panel && (
        <>
          <div
            className="resize-handle"
            role="separator"
            tabIndex={0}
            aria-label="詳細パネルの幅"
            aria-orientation="vertical"
            aria-valuemin={290}
            aria-valuemax={600}
            aria-valuenow={panelWidth}
            onPointerDown={(e) => e.currentTarget.setPointerCapture(e.pointerId)}
            onPointerMove={(e) => {
              if (e.currentTarget.hasPointerCapture(e.pointerId))
                saveWidth(window.innerWidth - e.clientX);
            }}
            onKeyDown={(e) => {
              if (e.key === 'ArrowLeft') saveWidth(panelWidth + 20);
              if (e.key === 'ArrowRight') saveWidth(panelWidth - 20);
            }}
          />
          <DetailPanel
            data={data}
            fn={fn}
            file={file}
            tab={tab}
            line={route.line}
            sheet={sheet}
            onSheet={setSheet}
            onClose={() => setPanel(false)}
          />
        </>
      )}
      {search && <SearchBox entries={data.search} onClose={() => setSearch(false)} />}
      {info && (
        <dialog
          ref={infoDialog}
          className="info-dialog"
          aria-label={`${info.label}の説明`}
          onCancel={() => setInfo(null)}
        >
          <button className="icon-button" aria-label="説明を閉じる" onClick={() => setInfo(null)}>
            ×
          </button>
          <span className="eyebrow">{info.kind}</span>
          <h2>{info.label}</h2>
          <p>{info.summary}</p>
          {info.kind === 'concept' &&
            flow?.nodes
              .find((n) => n.id === info.id)
              ?.refs.map((ref) => (
                <p key={ref}>
                  {data.graph.functions.some((f) => f.id === ref) ? (
                    <a href={routeHref('function', ref)}>{ref.split('::').at(-1)} ↗</a>
                  ) : (
                    <span>{ref}（要確認）</span>
                  )}
                </p>
              ))}
          {info.target && <a href={routeHref(info.target.type, info.target.id)}>中へ進む ↗</a>}
        </dialog>
      )}
    </div>
  );
}
