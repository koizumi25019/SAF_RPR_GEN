import { describe, expect, it } from 'vitest';
import { validateContent, validateGraph } from '../src/content.ts';
import {
  DescriptionSchema,
  FlowSchema,
  type Graph,
  type Description,
  type Flow,
} from '../src/schema.ts';
const a = 'src/a.c::a',
  b = 'src/a.c::b';
const graph = {
  features: [{ id: 'test', files: ['src/a.c'] }],
  files: [{ id: 'src/a.c' }],
  externals: [],
  sccs: [],
  functions: [
    { id: a, featureId: 'test', bodyHash: 'body1', sigHash: 'sig1' },
    { id: b, featureId: 'test', bodyHash: 'body2', sigHash: 'sig2' },
  ],
  edges: [{ from: a, to: b, kind: 'call', line: 1, count: 1 }],
} as unknown as Graph;
const desc: Description = {
  id: a,
  summary: '関数bを呼びます。',
  status: 'draft',
  verified: { bodyHash: 'body1', sigHash: 'sig1', atCommit: 'abc', calls: ['b'] },
};
const flow: Flow = {
  id: 'test',
  title: '概念',
  scope: 'overview',
  nodes: [
    { id: 'one', label: 'A', summary: 'A', refs: [a] },
    { id: 'two', label: 'B', summary: 'B', refs: [b] },
  ],
  edges: [{ from: 'one', to: 'two' }],
};
describe('編集上の不整合と公開可否を分離', () => {
  it('一致する解説と概念フローを通す', () => {
    const output = validateContent(graph, [desc], [flow]);
    expect(output.content[0].state).toBe('ok');
    expect(output.report.issues).toEqual([]);
  });
  it('本体・署名の変更を別理由として警告するが公開を止めない', () => {
    const changed = structuredClone(desc);
    changed.verified.bodyHash = 'old';
    changed.verified.sigHash = 'old';
    const output = validateContent(graph, [changed], [flow]);
    expect(output.content[0].state).toBe('stale');
    expect(output.content[0].staleReasons).toEqual(['body', 'signature']);
    expect(output.report.publishable).toBe(true);
    expect(output.flows[0].warnings).toContain('解説を要確認: A');
  });
  it('calls/notCallsの誤り・orphanを検出しても公開を継続する', () => {
    const changed = structuredClone(desc);
    changed.verified.calls = ['absent'];
    changed.verified.notCalls = ['b'];
    const output = validateContent(graph, [changed, { ...desc, id: 'deleted' }], [flow]);
    expect(output.content.map((d) => d.state)).toEqual(['claim-violated', 'orphan']);
    expect(output.report.stats.claims).toBe(1);
    expect(output.report.stats.orphans).toBe(1);
    expect(output.report.publishable).toBe(true);
  });
  it('未分類・概念参照切れ・移動先切れ・順序の矛盾を警告する', () => {
    const changed = structuredClone(graph);
    changed.functions[0].featureId = 'unassigned';
    const f = structuredClone(flow);
    f.nodes[0].refs.push('deleted');
    f.nodes[0].drillTo = { type: 'file', id: 'deleted' };
    f.edges = [{ from: 'two', to: 'one' }];
    const output = validateContent(changed, [desc], [f]);
    expect(output.report.issues.map((i) => i.code)).toEqual(
      expect.arrayContaining(['unassigned', 'flow-ref', 'flow-target', 'flow-order']),
    );
    expect(output.report.publishable).toBe(true);
  });
  it('理由付きskipCheckを許し、空理由と不正スキーマを拒否する', () => {
    expect(() =>
      FlowSchema.parse({ ...flow, edges: [{ from: 'two', to: 'one', skipCheck: '' }] }),
    ).toThrow();
    expect(() => DescriptionSchema.parse({ ...desc, status: 'approved' })).toThrow();
    expect(
      validateContent(
        graph,
        [],
        [{ ...flow, edges: [{ from: 'two', to: 'one', skipCheck: '列挙ループの戻り' }] }],
      ).report.issues,
    ).toEqual([]);
  });
  it('壊れた機械生成データ・空データは拒否する', () => {
    expect(() =>
      validateGraph({
        ...graph,
        edges: [{ from: a, to: 'missing', kind: 'call', line: 1, count: 1 }],
      }),
    ).toThrow();
    expect(() => validateGraph({ ...graph, functions: [] })).toThrow();
  });
});
