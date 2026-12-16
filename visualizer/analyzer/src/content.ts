import path from 'node:path';
import { z } from 'zod';
import {
  DescriptionSchema,
  FeatureConfigSchema,
  FlowSchema,
  type Description,
  type Flow,
  type Graph,
  type Issue,
  type Report,
} from './schema.ts';
import { root, walk, yaml } from './io.ts';
export async function loadContent() {
  const features = await yaml(path.join(root, 'content/features.yaml'), FeatureConfigSchema);
  const descriptions = (
    await Promise.all(
      (await walk(path.join(root, 'content/descriptions')))
        .filter((p) => p.endsWith('.yaml'))
        .map((p) => yaml(p, z.array(DescriptionSchema))),
    )
  ).flat();
  const flows = await Promise.all(
    (await walk(path.join(root, 'content/flows')))
      .filter((p) => p.endsWith('.yaml'))
      .map((p) => yaml(p, FlowSchema)),
  );
  for (const [label, items] of [
    ['機能', features.features],
    ['タグ', features.tags],
    ['説明', descriptions],
    ['フロー', flows],
  ] as const) {
    const seen = new Set<string>();
    for (const item of items) {
      if (seen.has(item.id)) throw new Error(`${label}の重複ID: ${item.id}`);
      seen.add(item.id);
    }
  }
  for (const flow of flows) {
    const ids = new Set<string>();
    for (const node of flow.nodes) {
      if (ids.has(node.id)) throw new Error(`概念ノードの重複ID: ${flow.id}/${node.id}`);
      ids.add(node.id);
    }
    for (const edge of flow.edges)
      if (!ids.has(edge.from) || !ids.has(edge.to))
        throw new Error(`概念辺の端点がありません: ${flow.id}/${edge.from} → ${edge.to}`);
  }
  return { features, descriptions, flows };
}
export function matchRule(rule: { path?: string; fn?: string }, file: string, name = '') {
  if (rule.fn) return rule.fn === `${file}::${name}`;
  if (!rule.path) return false;
  return rule.path.endsWith('/**') ? file.startsWith(rule.path.slice(0, -2)) : file === rule.path;
}
export function reachable(graph: Graph, from: string, to: string): boolean {
  const seen = new Set([from]),
    queue = [from];
  const outgoing = new Map<string, string[]>();
  graph.edges
    .filter((e) => e.kind === 'call' && !e.to.startsWith('ext:'))
    .forEach((e) => outgoing.set(e.from, [...(outgoing.get(e.from) || []), e.to]));
  for (let index = 0; index < queue.length; index++) {
    const id = queue[index];
    if (id === to) return true;
    for (const next of outgoing.get(id) || [])
      if (!seen.has(next)) {
        seen.add(next);
        queue.push(next);
      }
  }
  return false;
}
export function validateContent(
  graph: Graph,
  descriptions: Description[],
  inputFlows: Flow[],
  initial: Issue[] = [],
) {
  const issues: Issue[] = [...initial];
  const warn = (code: string, id: string, message: string) =>
    issues.push({ code, id, message, severity: 'warning' });
  const known = new Set(
    [...graph.functions, ...graph.files]
      .map((f) => f.id)
      .concat(graph.features.map((f) => `feature:${f.id}`)),
  );
  const fns = new Map(graph.functions.map((f) => [f.id, f]));
  const content = descriptions.map((original) => {
    const desc: Description = { ...original, staleReasons: [] };
    const migrated = !known.has(desc.id) && desc.aliases?.find((id) => known.has(id));
    if (migrated) desc.id = migrated;
    const fn = fns.get(desc.id);
    if (!known.has(desc.id)) {
      desc.state = 'orphan';
      warn('orphan', desc.id, '解説の対象が削除・改名されています。');
      return desc;
    }
    if (fn) {
      if (desc.verified.bodyHash !== fn.bodyHash) desc.staleReasons!.push('body');
      if (desc.verified.sigHash !== fn.sigHash) desc.staleReasons!.push('signature');
      const calls = new Set(
        graph.edges.filter((e) => e.from === fn.id && e.kind === 'call').map((e) => e.to),
      );
      const matches = (name: string) =>
        [...calls].some(
          (id) => id === name || id.split('::').at(-1) === name || id.split(':').at(-1) === name,
        );
      const violated = (desc.verified.calls || [])
        .filter((n) => !matches(n))
        .map((n) => `呼び出す主張: ${n}`)
        .concat(
          (desc.verified.notCalls || []).filter(matches).map((n) => `呼び出さない主張: ${n}`),
        );
      if (violated.length) {
        desc.state = 'claim-violated';
        desc.staleReasons!.push(...violated);
        warn('claim-violated', desc.id, violated.join(' / '));
      } else if (desc.staleReasons!.length) {
        desc.state = 'stale';
        warn('stale', desc.id, `コード変更: ${desc.staleReasons!.join(', ')}`);
      } else desc.state = 'ok';
    } else desc.state = 'ok';
    return desc;
  });
  const mapped = new Set(content.filter((d) => d.state !== 'orphan').map((d) => d.id));
  for (const fn of graph.functions)
    if (fn.featureId === 'unassigned')
      warn('unassigned', fn.id, '所属未設定。未分類の機能から探索できます。');
  const anchors = new Set(
    graph.functions
      .filter((f) =>
        [
          'main',
          'AnalyzeFaultDensity',
          'AnalyzeOneFault',
          'FaultPoolRun',
          'InlineXID',
          'RunBDD',
          'WriteTPGModel',
        ].includes(f.name),
      )
      .map((f) => f.id),
  );
  const required = new Set([
    ...anchors,
    ...graph.edges
      .filter((e) => anchors.has(e.from) && e.kind === 'call' && fns.has(e.to))
      .map((e) => e.to),
  ]);
  required.forEach((id) => {
    if (!mapped.has(id)) warn('missing-required', id, '主要フローの解説が未作成です。');
  });
  const allFlowIds = new Set(inputFlows.map((f) => f.id));
  const flows = inputFlows.map((flow) => {
    const warnings: string[] = [];
    for (const node of flow.nodes) {
      for (const ref of node.refs) {
        if (!known.has(ref)) {
          warn('flow-ref', `${flow.id}/${node.id}`, `参照先がありません: ${ref}`);
          warnings.push(`参照先を要確認: ${node.label}`);
        }
        if (content.some((d) => d.id === ref && d.state !== 'ok'))
          warnings.push(`解説を要確認: ${node.label}`);
      }
      if (node.drillTo) {
        const d = node.drillTo;
        const target =
          d.type === 'flow'
            ? allFlowIds.has(d.id)
            : known.has(d.type === 'feature' ? `feature:${d.id}` : d.id);
        if (!target) {
          warn('flow-target', `${flow.id}/${node.id}`, `移動先がありません: ${d.id}`);
          warnings.push(`移動先を要確認: ${node.label}`);
        }
      }
    }
    for (const edge of flow.edges) {
      if (edge.skipCheck) continue;
      const a = flow.nodes.find((n) => n.id === edge.from)!.refs.filter((id) => fns.has(id));
      const b = flow.nodes.find((n) => n.id === edge.to)!.refs.filter((id) => fns.has(id));
      if (!a.length || !b.length) continue;
      const ordered = a.some((from) =>
        b.some(
          (to) =>
            reachable(graph, from, to) ||
            graph.edges.some(
              (e1) =>
                e1.to === from &&
                e1.kind === 'call' &&
                graph.edges.some(
                  (e2) =>
                    e2.from === e1.from && e2.to === to && e2.kind === 'call' && e1.line < e2.line,
                ),
            ),
        ),
      );
      if (!ordered) {
        warn(
          'flow-order',
          `${flow.id}/${edge.from}→${edge.to}`,
          '静的到達性・同一親の呼び出し行順では説明できません。実行順の証明ではありません。',
        );
        warnings.push(`${edge.from} → ${edge.to} の順序を要確認`);
      }
    }
    return { ...flow, warnings: [...new Set(warnings)].sort() };
  });
  const described = graph.functions.filter((f) => mapped.has(f.id)).length;
  const report: Report = {
    issues: issues.sort((a, b) => `${a.code}/${a.id}`.localeCompare(`${b.code}/${b.id}`, 'en')),
    publishable: !issues.some((i) => i.severity === 'error'),
    stats: {
      described,
      missing: graph.functions.length - described,
      stale: content.filter((d) => d.state === 'stale').length,
      claims: content.filter((d) => d.state === 'claim-violated').length,
      orphans: content.filter((d) => d.state === 'orphan').length,
      draft: content.filter((d) => d.status === 'draft').length,
      coverage: graph.functions.length
        ? Math.round((described / graph.functions.length) * 1000) / 10
        : 0,
    },
  };
  return { content, flows, report };
}
export function validateGraph(graph: Graph) {
  if (!graph.functions.length || !graph.files.length)
    throw new Error('空の解析結果は公開できません。');
  const fns = new Set(graph.functions.map((f) => f.id)),
    files = new Set(graph.files.map((f) => f.id)),
    ext = new Set(graph.externals.map((e) => e.id));
  if (
    fns.size !== graph.functions.length ||
    files.size !== graph.files.length ||
    ext.size !== graph.externals.length
  )
    throw new Error('解析データに重複IDがあります。');
  for (const fn of graph.functions)
    if (!files.has(fn.file)) throw new Error(`関数の所属ファイルがありません: ${fn.id}`);
  for (const edge of graph.edges)
    if (!fns.has(edge.from) || !(fns.has(edge.to) || ext.has(edge.to)))
      throw new Error(`解析辺の端点がありません: ${edge.from} → ${edge.to}`);
}
