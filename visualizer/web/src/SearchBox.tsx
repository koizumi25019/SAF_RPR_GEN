import { useEffect, useMemo, useRef, useState } from 'react';
import type { SearchEntry } from '../../analyzer/src/schema.ts';
import { routeHref } from './lib/route.ts';
export function searchEntries(entries: SearchEntry[], input: string) {
  const query = input.trim().toLowerCase();
  if (!query) return [];
  return entries
    .filter((e) =>
      query.split(/\s+/).every((q) => `${e.text} ${e.summary}`.toLowerCase().includes(q)),
    )
    .sort(
      (a, b) =>
        Number(!a.label.toLowerCase().startsWith(query)) -
          Number(!b.label.toLowerCase().startsWith(query)) || a.label.localeCompare(b.label, 'ja'),
    )
    .slice(0, 30);
}
export default function SearchBox({
  entries,
  onClose,
}: {
  entries: SearchEntry[];
  onClose: () => void;
}) {
  const [query, setQuery] = useState(''),
    [selected, setSelected] = useState(0);
  const dialog = useRef<HTMLDialogElement>(null);
  const matches = useMemo(() => searchEntries(entries, query), [entries, query]);
  useEffect(() => {
    dialog.current?.showModal();
  }, []);
  function open(entry: SearchEntry) {
    location.hash = routeHref(entry.type, entry.id);
    onClose();
  }
  return (
    <dialog
      ref={dialog}
      className="search-dialog"
      aria-label="コードを検索"
      onCancel={onClose}
      onClick={(e) => {
        if (e.target === e.currentTarget) onClose();
      }}
    >
      <div className="search-title">
        <span className="eyebrow">FIND YOUR WAY</span>
        <button className="icon-button" aria-label="検索を閉じる" onClick={onClose}>
          ×
        </button>
      </div>
      <label htmlFor="code-search">関数・ファイル・日本語で検索</label>
      <input
        id="code-search"
        autoFocus
        placeholder="例: AnalyzeOneFault、禁止節"
        value={query}
        onChange={(e) => {
          setQuery(e.target.value);
          setSelected(0);
        }}
        onKeyDown={(e) => {
          if (e.key === 'ArrowDown') {
            e.preventDefault();
            setSelected((v) => Math.min(matches.length - 1, v + 1));
          }
          if (e.key === 'ArrowUp') {
            e.preventDefault();
            setSelected((v) => Math.max(0, v - 1));
          }
          if (e.key === 'Enter' && matches[selected]) open(matches[selected]);
        }}
      />
      <p className="search-status" aria-live="polite">
        {query ? `${matches.length}件の候補` : '名前や処理の言葉から、必要なコードへ。'}
      </p>
      <ul className="search-results">
        {matches.map((entry, index) => (
          <li key={`${entry.type}/${entry.id}`}>
            <button className={index === selected ? 'current' : ''} onClick={() => open(entry)}>
              <span className="result-kind">
                {entry.type === 'function' ? 'fn' : entry.type === 'file' ? 'file' : '機能'}
              </span>
              <span>
                <strong>{entry.label}</strong>
                <small>{entry.summary || entry.id}</small>
              </span>
              <span>↗</span>
            </button>
          </li>
        ))}
      </ul>
      {query && !matches.length && <p className="muted">一致する項目がありません。</p>}
      <div className="search-footer">↑↓ 選択 Enter 開く Esc 閉じる</div>
    </dialog>
  );
}
