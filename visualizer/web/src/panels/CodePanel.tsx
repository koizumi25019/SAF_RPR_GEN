import { useEffect, useRef, useState } from 'react';
import type { FileNode, FunctionNode, Source } from '../../../analyzer/src/schema.ts';
import { asset } from '../lib/route.ts';
export default function CodePanel({
  file,
  fn,
  line,
}: {
  file?: FileNode;
  fn?: FunctionNode;
  line: number;
}) {
  const [state, setState] = useState<{ path: string; lines?: string[]; error?: string }>({
    path: '',
  });
  const [wrap, setWrap] = useState(false);
  const [highlight, setHighlight] = useState<string[] | null>(null);
  const container = useRef<HTMLDivElement>(null);
  useEffect(() => {
    if (!file) return;
    const controller = new AbortController();
    fetch(asset(`data/${file.sourceUrl}`), { signal: controller.signal })
      .then(async (response) => {
        if (!response.ok) throw new Error(`ソースを読み込めません (${response.status})`);
        return (await response.json()) as Source;
      })
      .then((source) => {
        if (!controller.signal.aborted) setState({ path: source.path, lines: source.lines });
      })
      .catch((error: unknown) => {
        if (!controller.signal.aborted) setState({ path: file.path, error: String(error) });
      });
    return () => controller.abort();
  }, [file]);
  const lines = state.path === file?.path ? state.lines : undefined;
  useEffect(() => {
    let disposed = false;
    if (!lines) return;
    Promise.all([import('highlight.js/lib/core'), import('highlight.js/lib/languages/c')])
      .then(([{ default: hljs }, { default: c }]) => {
        hljs.registerLanguage('c', c);
        // Balance syntax spans at each line so multiline comments remain highlighted.
        const open: string[] = [];
        const highlighted = hljs
          .highlight(lines.join('\n'), { language: 'c' })
          .value.split('\n')
          .map((fragment) => {
            const prefix = open.join('');
            for (const tag of fragment.matchAll(/<span\b[^>]*>|<\/span>/g)) {
              if (tag[0] === '</span>') open.pop();
              else open.push(tag[0]);
            }
            return prefix + fragment + '</span>'.repeat(open.length);
          });
        if (!disposed) setHighlight(highlighted);
      })
      .catch(() => {
        if (!disposed) setHighlight(null);
      });
    return () => {
      disposed = true;
      setHighlight(null);
    };
  }, [lines]);
  useEffect(() => {
    if (!lines) return;
    const target = Math.min(lines.length, line || fn?.line || 1);
    const element = container.current;
    if (!element) return;
    let positioned = false;
    const position = () => {
      // A mobile sheet can initially be hidden. Wait for a real scroll area,
      // and never reset the reader's position on later address-bar resizes.
      if (positioned || element.clientHeight < 50) return;
      const row = element.querySelector<HTMLElement>(`[data-line="${target}"]`);
      if (row) {
        element.scrollTop = Math.max(0, row.offsetTop - 50);
        positioned = true;
      }
    };
    const observer = new ResizeObserver(position);
    observer.observe(element);
    const frame = requestAnimationFrame(position);
    return () => {
      cancelAnimationFrame(frame);
      observer.disconnect();
    };
  }, [lines, fn, line]);
  if (!file) return <p className="muted">関数またはファイルを選ぶとソースコードを表示します。</p>;
  return (
    <section className="source-section" aria-label="ソースコード">
      <div className="source-toolbar">
        <span title={file.path}>{file.path}</span>
        <button aria-pressed={wrap} onClick={() => setWrap((v) => !v)}>
          折返し
        </button>
      </div>
      {state.path === file.path && state.error ? (
        <p role="alert">{state.error}</p>
      ) : !lines ? (
        <p role="status">ソースを読み込み中…</p>
      ) : (
        <>
          <p className="source-caption">
            {fn ? `L${fn.line}–L${fn.bodyEnd} を強調` : `${file.lines}行 · ファイル全体`} ·
            解析時の実ソース
          </p>
          <div
            ref={container}
            className={`source-scroll ${wrap ? 'wrap' : ''}`}
            tabIndex={0}
            aria-label="ソースコードのスクロール領域"
          >
            <pre>
              {lines.map((text, index) => {
                const number = index + 1,
                  active = fn && number >= fn.line && number <= fn.bodyEnd;
                return (
                  <div
                    key={index}
                    data-line={number}
                    className={`source-line ${active ? 'active-line' : ''} ${number === line ? 'jump-line' : ''}`}
                  >
                    <span className="line-number" aria-hidden="true">
                      {number}
                    </span>
                    <code>
                      {highlight?.[index] !== undefined ? (
                        <span dangerouslySetInnerHTML={{ __html: highlight[index] || ' ' }} />
                      ) : (
                        text || ' '
                      )}
                    </code>
                  </div>
                );
              })}
            </pre>
          </div>
        </>
      )}
    </section>
  );
}
