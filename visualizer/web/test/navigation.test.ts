import { describe, it, expect } from 'vitest';
import { parseRoute, routeHref } from '../src/lib/route.ts';
import { searchEntries } from '../src/SearchBox.tsx';
import { buildView } from '../src/graph/views.ts';
import type { Dataset, FunctionNode } from '../../analyzer/src/schema.ts';
const fn = (id: string): FunctionNode => ({
  id,
  name: id,
  file: 'src/a.c',
  featureId: 'a',
  tags: [],
  line: 1,
  bodyStart: 1,
  bodyEnd: 2,
  static: false,
  signature: `void ${id}()`,
  returns: 'void',
  params: [],
  aliases: [],
  isDeclared: false,
  recursive: false,
  indirectCalls: [],
  unresolved: [],
  sourceComment: '',
  bodyHash: 'x',
  sigHash: 's',
  doxygenUrl: 'doxygen/a.html',
  githubUrl: 'https://github.com/test',
});
const data = {
  graph: {
    functions: Array.from({ length: 160 }, (_, i) => fn(`f${i}`)),
    files: [],
    features: [],
    externals: [],
    sccs: [],
    edges: Array.from({ length: 159 }, (_, i) => ({
      from: 'f0',
      to: `f${i + 1}`,
      kind: 'call',
      count: 1,
      line: 1,
    })),
  },
  flows: [],
  content: [],
} as unknown as Dataset;
describe('階層・検索・上限', () => {
  it('Hash URLを復元し、深さと展開数を制限する', () => {
    const url = routeHref('function', 'src/a.c::a');
    expect(parseRoute(url).id).toBe('src/a.c::a');
    expect(parseRoute(url + '?d=99').depth).toBe(3);
    expect(parseRoute(url + '?d=bad').depth).toBe(1);
    expect(() => parseRoute('#/fn/%ZZ')).not.toThrow();
  });
  it('日本語・関数・ファイルの部分一致と前方優先', () => {
    const entries = [
      {
        id: 'a',
        type: 'function' as const,
        label: 'a',
        summary: '禁止節を追加',
        text: 'src/a.c a 禁止節を追加',
      },
    ];
    expect(searchEntries(entries, '禁止節')[0].id).toBe('a');
    expect(searchEntries(entries, 'src/a.c')[0].id).toBe('a');
    expect(searchEntries(entries, '存在しない')).toEqual([]);
  });
  it('上限未満の近傍を二重計数して制限扱いにしない', () => {
    const small = structuredClone(data);
    small.graph.functions = small.graph.functions.slice(0, 80);
    small.graph.edges = small.graph.edges.slice(0, 79);
    const view = buildView(small, parseRoute('#/fn/f0?d=3'), {
      external: false,
      libc: false,
      tag: '',
    });
    expect(view.nodes).toHaveLength(80);
    expect(view.limited).toBe(false);
  });
  it('大量の近傍・循環でも150ノード以内に抑える', () => {
    const view = buildView(data, parseRoute('#/fn/f0?d=3&x=f0'), {
      external: false,
      libc: false,
      tag: '',
    });
    expect(view.nodes.length).toBeLessThanOrEqual(150);
    expect(view.limited).toBe(true);
    expect(new Set(view.nodes.map((n) => n.id)).size).toBe(view.nodes.length);
  });
});
