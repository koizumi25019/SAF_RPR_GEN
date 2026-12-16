import type { Dataset, FunctionNode } from '../../../analyzer/src/schema.ts';
import type { Route } from '../lib/route.ts';
export type VisualNode = {
  id: string;
  label: string;
  summary: string;
  kind: 'concept' | 'feature' | 'file' | 'function' | 'ghost' | 'external' | 'indirect';
  badge?: string;
  target?: { type: 'feature' | 'file' | 'function' | 'flow'; id: string };
  fn?: FunctionNode;
  state?: string;
};
export type VisualEdge = {
  from: string;
  to: string;
  kind: 'call' | 'ref' | 'concept' | 'indirect-candidate';
  label?: string;
  count?: number;
};
export type View = {
  nodes: VisualNode[];
  edges: VisualEdge[];
  total: number;
  limited: boolean;
  title: string;
  subtitle: string;
};
const MAX_NODES = 150;
export function buildView(
  data: Dataset,
  route: Route,
  options: { external: boolean; libc: boolean; tag: string },
): View {
  const { graph, flows, content } = data;
  const nodes: VisualNode[] = [],
    edges: VisualEdge[] = [];
  let total = 0,
    overflow = false;
  const attempted = new Set<string>();
  const title =
    route.type === 'home'
      ? route.mode === 'concept'
        ? 'プログラム全体の流れ'
        : '機能のつながり'
      : route.type === 'flow'
        ? flows.find((f) => f.id === route.id)?.title || 'フローが見つかりません'
        : route.type === 'feature'
          ? graph.features.find((f) => f.id === route.id)?.label || '機能が見つかりません'
          : route.type === 'file'
            ? route.id.split('/').at(-1)!
            : graph.functions.find((f) => f.id === route.id)?.name || '関数が見つかりません';
  const push = (node: VisualNode) => {
    if (attempted.has(node.id)) return;
    attempted.add(node.id);
    total++;
    if (nodes.length < MAX_NODES) nodes.push(node);
    else overflow = true;
  };
  const functionNode = (fn: FunctionNode, ghost = false): VisualNode => {
    const description = content.find((d) => d.id === fn.id);
    return {
      id: fn.id,
      label: fn.name,
      summary:
        description?.summary || fn.sourceComment.split('\n').find((l) => !!l.trim()) || fn.file,
      kind: ghost ? 'ghost' : 'function',
      fn,
      state: description?.state,
      badge: `${fn.static ? 'static' : '関数'}${fn.recursive ? ' ↻ 再帰' : ''}${fn.sccId ? ' ↔ 循環' : ''}`,
      target: { type: 'function', id: fn.id },
    };
  };
  if (route.mode === 'concept') {
    const flow = flows.find((f) => f.id === (route.type === 'flow' ? route.id : 'overview'));
    flow?.nodes.forEach((node, index) => {
      const target = node.drillTo;
      const valid =
        target &&
        (target.type === 'flow'
          ? flows.some((f) => f.id === target.id)
          : target.type === 'feature'
            ? graph.features.some((f) => f.id === target.id)
            : target.type === 'file'
              ? graph.files.some((f) => f.id === target.id)
              : graph.functions.some((f) => f.id === target.id));
      push({
        id: node.id,
        label: node.label,
        summary: node.summary,
        kind: 'concept',
        badge: `${String(index + 1).padStart(2, '0')} / 概念`,
        target: valid ? target : undefined,
        state: flow.warnings?.some((w) => w.includes(node.label)) ? 'stale' : 'ok',
      });
    });
    flow?.edges.forEach((e) => edges.push({ ...e, kind: 'concept' }));
  } else if (route.type === 'home' || route.type === 'flow') {
    graph.features.forEach((f) =>
      push({
        id: f.id,
        label: f.label,
        summary: f.summary,
        kind: 'feature',
        badge: `${f.files.length} files`,
        target: { type: 'feature', id: f.id },
      }),
    );
    const pairs = new Map<string, VisualEdge>();
    for (const edge of graph.edges.filter((e) => e.kind === 'call')) {
      const a = graph.functions.find((f) => f.id === edge.from)?.featureId,
        b = graph.functions.find((f) => f.id === edge.to)?.featureId;
      if (a && b && a !== b) {
        const id = `${a}|${b}`,
          prior = pairs.get(id);
        pairs.set(id, { from: a, to: b, kind: 'call', count: (prior?.count || 0) + 1 });
      }
    }
    edges.push(...pairs.values());
  } else if (route.type === 'feature') {
    const files = graph.files.filter((f) => f.featureId === route.id);
    files.forEach((f) =>
      push({
        id: f.id,
        label: f.path.split('/').at(-1)!,
        summary: `${f.functions.length} 関数 · ${f.lines} 行${f.kind === 'h' ? ' · ヘッダ' : ''}`,
        kind: 'file',
        target: { type: 'file', id: f.id },
      }),
    );
    const pairs = new Map<string, VisualEdge>();
    for (const edge of graph.edges.filter((e) => e.kind === 'call')) {
      const from = graph.functions.find((f) => f.id === edge.from)?.file,
        to = graph.functions.find((f) => f.id === edge.to)?.file;
      if (
        from &&
        to &&
        from !== to &&
        files.some((f) => f.id === from) &&
        files.some((f) => f.id === to)
      ) {
        const id = `${from}|${to}`;
        pairs.set(id, { from, to, kind: 'call', count: (pairs.get(id)?.count || 0) + 1 });
      }
    }
    edges.push(...pairs.values());
  } else {
    const fns = new Map(graph.functions.map((f) => [f.id, f]));
    const included = new Set<string>();
    if (route.type === 'file')
      graph.functions
        .filter((f) => f.file === route.id && (!options.tag || f.tags.includes(options.tag)))
        .forEach((f) => included.add(f.id));
    else if (fns.has(route.id)) included.add(route.id);
    // A breadth-first neighborhood of both callers and callees, bounded on every step.
    let frontier = [...included];
    for (let depth = 0; depth < (route.type === 'fn' ? route.depth : 0); depth++) {
      const next: string[] = [];
      for (const id of frontier)
        for (const edge of graph.edges) {
          if (edge.kind === 'indirect-candidate') continue;
          const other = edge.from === id ? edge.to : edge.to === id ? edge.from : '';
          if (fns.has(other) && !included.has(other)) {
            if (included.size < MAX_NODES) {
              included.add(other);
              next.push(other);
            } else overflow = true;
          }
        }
      frontier = next;
    }
    for (const id of route.expanded)
      if (included.has(id)) {
        // Add the next call layer even when the selected function's direct callees
        // are already in the depth-1 neighborhood. Rebuilding from state makes collapse reversible.
        const first = graph.edges
          .filter((e) => e.from === id && e.kind === 'call' && fns.has(e.to))
          .map((e) => e.to);
        const next = first.concat(
          graph.edges
            .filter((e) => first.includes(e.from) && e.kind === 'call' && fns.has(e.to))
            .map((e) => e.to),
        );
        for (const to of next)
          if (!included.has(to)) {
            if (included.size < MAX_NODES) included.add(to);
            else overflow = true;
          }
      }
    // Selected function is always visible, even when a filter is active.
    if (route.selected && fns.has(route.selected)) included.add(route.selected);
    const priority = (id: string) => (id === route.id ? 0 : id === route.selected ? 1 : 2);
    const sorted = [...included].sort(
      (a, b) => priority(a) - priority(b) || (a < b ? -1 : a > b ? 1 : 0),
    );
    sorted.forEach((id) => {
      const fn = fns.get(id)!;
      push(functionNode(fn, route.type === 'file' && fn.file !== route.id));
    });
    if (route.type === 'file') {
      // Ghosts expose file boundaries without eagerly rendering an entire project.
      const ghosts = new Set(
        graph.edges
          .filter(
            (e) => e.kind !== 'indirect-candidate' && (included.has(e.from) || included.has(e.to)),
          )
          .flatMap((e) => [e.from, e.to])
          .filter((id) => !included.has(id) && fns.has(id)),
      );
      [...ghosts].sort().forEach((id) => push(functionNode(fns.get(id)!, true)));
    }
    const visibleFns = nodes.filter((n) => n.fn);
    for (const node of visibleFns) {
      const fn = node.fn!;
      fn.indirectCalls.forEach((call, i) => {
        const id = `indirect:${fn.id}:${i}`;
        push({
          id,
          label: `? ${call.expression}`,
          summary: `間接呼び出し · 候補 ${call.candidates.length}件（未確定）`,
          kind: 'indirect',
        });
        edges.push({ from: fn.id, to: id, kind: 'indirect-candidate' });
        if (route.expanded.includes(fn.id))
          call.candidates.forEach((to) => {
            if (!nodes.some((n) => n.id === to)) push(functionNode(fns.get(to)!, true));
            edges.push({ from: id, to, kind: 'indirect-candidate' });
          });
      });
    }
    if (options.external)
      graph.externals
        .filter(
          (ext) =>
            (options.libc || ext.library !== 'libc') &&
            graph.edges.some((e) => included.has(e.from) && e.to === ext.id),
        )
        .forEach((ext) =>
          push({
            id: ext.id,
            label: ext.name,
            summary: ext.label,
            kind: 'external',
            badge: '外部',
          }),
        );
    const visible = new Set(nodes.map((n) => n.id));
    graph.edges
      .filter((e) => e.kind !== 'indirect-candidate' && visible.has(e.from) && visible.has(e.to))
      .forEach((e) => edges.push(e));
  }
  const visible = new Set(nodes.map((n) => n.id));
  return {
    nodes,
    edges: edges.filter((e) => visible.has(e.from) && visible.has(e.to)),
    total: Math.max(nodes.length, total, overflow ? MAX_NODES + 1 : 0),
    limited: overflow || total > MAX_NODES,
    title,
    subtitle:
      route.mode === 'concept'
        ? '人が記述した処理の見取り図。カードから中へ進めます。'
        : 'Doxygenから抽出した静的関係。実行順を示す図ではありません。',
  };
}
