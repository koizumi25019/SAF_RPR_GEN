export type Route = {
  type: 'home' | 'feature' | 'file' | 'fn' | 'flow';
  id: string;
  mode: 'concept' | 'static';
  depth: number;
  expanded: string[];
  selected: string;
  tab: string;
  line: number;
};
export function parseRoute(hash: string): Route {
  const [pathname, query = ''] = hash.replace(/^#\/?/, '').split('?');
  const [kind = '', ...rest] = pathname.split('/');
  let id = '';
  try {
    id = decodeURIComponent(rest.join('/'));
  } catch {
    /* Invalid shared URL falls back to an empty target. */
  }
  const params = new URLSearchParams(query);
  const depth = Number(params.get('d') || 1);
  return {
    type: ['feature', 'file', 'fn', 'flow'].includes(kind) ? (kind as Route['type']) : 'home',
    id,
    mode:
      params.get('mode') === 'static' || ['feature', 'file', 'fn'].includes(kind)
        ? 'static'
        : 'concept',
    depth: Number.isFinite(depth) ? Math.min(3, Math.max(1, Math.floor(depth))) : 1,
    expanded: (params.get('x') || '').split(',').filter(Boolean).slice(0, 150),
    selected: params.get('s') || (kind === 'fn' ? id : ''),
    tab: params.get('tab') || 'description',
    line: Math.max(0, Number(params.get('line')) || 0),
  };
}
export function routeHref(type: Route['type'] | 'function', id = '') {
  return type === 'home'
    ? '#/'
    : `#/${type === 'function' ? 'fn' : type}/${encodeURIComponent(id)}`;
}
export function updateQuery(values: Record<string, string | number | undefined>) {
  const [path, query] = location.hash.split('?');
  const params = new URLSearchParams(query);
  for (const [key, value] of Object.entries(values)) {
    if (value === undefined || value === '') params.delete(key);
    else params.set(key, String(value));
  }
  location.hash = `${path || '#/'}${params.size ? '?' + params.toString() : ''}`;
}
export const asset = (path: string) => `${import.meta.env.BASE_URL}${path}`;
