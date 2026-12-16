import path from 'node:path';
import { XMLParser } from 'fast-xml-parser';
import {
  tokenize,
  tokenHash,
  sourceComment,
  occurrences,
  indirectExpressions,
  stronglyConnected,
  hash,
} from './lex.ts';
import type { Edge, FunctionNode, Graph } from './schema.ts';

type XML = string | { [key: string]: XML | XML[] };
const obj = (v: XML | XML[] | undefined): Record<string, XML | XML[]> =>
  v && typeof v === 'object' && !Array.isArray(v) ? v : {};
const array = (v: XML | XML[] | undefined): XML[] =>
  v === undefined ? [] : Array.isArray(v) ? v : [v];
function plain(v: XML | XML[] | undefined): string {
  if (!v) return '';
  if (typeof v === 'string') return v;
  if (Array.isArray(v)) return v.map(plain).join('');
  return Object.entries(v)
    .filter(([k]) => !k.startsWith('@'))
    .map(([, v]) => plain(v))
    .join('');
}
const attr = (v: XML | XML[] | undefined, key: string) => plain(obj(v)['@' + key]);
export const parseXML = (xml: string) =>
  new XMLParser({
    ignoreAttributes: false,
    attributeNamePrefix: '@',
    parseTagValue: false,
    trimValues: false,
    stopNodes: ['*.type'],
  }).parse(xml) as Record<string, XML>;
// Preserve mixed XML text order in C types (e.g. const <ref>Foo</ref> *).
// Ordinary object-mode XML concatenation would incorrectly produce Fooconst *.
export const typeText = (value: XML | XML[] | undefined) =>
  plain(value)
    .replace(/<[^>]*>/g, '')
    .replace(
      /&(?:lt|gt|amp|quot|apos);/g,
      (entity) =>
        ({ '&lt;': '<', '&gt;': '>', '&amp;': '&', '&quot;': '"', '&apos;': "'" })[entity]!,
    )
    .trim();
export function normalizePath(file: string, repo: string) {
  const p = file.replaceAll('\\', '/');
  const relative = path.isAbsolute(p)
    ? path.relative(repo, p)
    : p.replace(/^(?:\.\.\/)+/, '').replace(/^\.\//, '');
  if (!relative.startsWith('src/') || relative.split('/').includes('..'))
    throw new Error(`解析対象外のパス: ${file}`);
  return relative;
}
export function doxygenLink(ref: string) {
  const marker = ref.lastIndexOf('_1');
  return marker < 0
    ? `doxygen/${ref}.html`
    : `doxygen/${ref.slice(0, marker)}.html#${ref.slice(marker + 2)}`;
}
export type ExtractInput = {
  xmls: string[];
  sources: Map<string, string>;
  repo: string;
  sha: string;
  featureFor: (file: string, name?: string) => string;
  tagsFor: (file: string, name: string) => string[];
  externals: { id: string; label: string; match: string[]; exclude?: string[] }[];
};
export function extract(input: ExtractInput): Graph {
  const compounds = input.xmls
    .map((xml) => obj(obj(parseXML(xml).doxygen).compounddef))
    .filter((c) => c['@kind'] === 'file');
  const members = compounds
    .flatMap((c) => array(c.sectiondef).flatMap((s) => array(obj(s).memberdef)))
    .filter((m) => attr(m, 'kind') === 'function');
  const groups = new Map<string, XML[]>();
  for (const member of members) {
    const loc = obj(obj(member).location);
    if (!loc['@bodyfile'] || Number(plain(loc['@bodystart'])) <= 0) continue;
    const file = normalizePath(plain(loc['@bodyfile']), input.repo);
    const id = `${file}::${plain(obj(member).name)}`;
    groups.set(id, [...(groups.get(id) || []), member]);
  }
  const aliases = new Map<string, string>();
  for (const [id, ms] of groups) for (const m of ms) aliases.set(attr(m, 'id'), id);
  const functions: FunctionNode[] = [],
    edges: Edge[] = [],
    externals = new Map<string, Graph['externals'][number]>();
  const tableAssignments = new Map<string, Set<string>>();
  const github = `https://github.com/koizumi25019/SAF_RPR_GEN/blob/${input.sha}/`;
  const keywords = new Set([
    'if',
    'for',
    'while',
    'switch',
    'sizeof',
    '_Alignof',
    'return',
    'defined',
    '_Static_assert',
  ]);
  for (const [id, ms] of [...groups].sort(([a], [b]) => (a < b ? -1 : a > b ? 1 : 0))) {
    const file = id.split('::')[0],
      name = id.split('::')[1];
    const member =
      ms.find((m) => normalizePath(attr(obj(m).location, 'file'), input.repo) === file) || ms[0];
    const m = obj(member),
      loc = obj(m.location);
    const lines = input.sources.get(file)?.split('\n');
    if (!lines) throw new Error(`ソースがありません: ${file}`);
    const line = Number(plain(loc['@line'])),
      bodyStart = Number(plain(loc['@bodystart'])),
      bodyEnd = Number(plain(loc['@bodyend']));
    if (bodyEnd < bodyStart || bodyEnd > lines.length) throw new Error(`関数範囲が不正です: ${id}`);
    const raw = lines.slice(bodyStart - 1, bodyEnd).join('\n');
    const allTokens = tokenize(raw, bodyStart),
      braceIndex = allTokens.findIndex((t) => t.text === '{');
    if (braceIndex < 0) throw new Error(`関数本体がありません: ${id}`);
    const tokens = allTokens.slice(braceIndex);
    const signature = `${typeText(m.type)} ${name}${plain(m.argsstring)}`;
    const fn: FunctionNode = {
      id,
      name,
      file,
      featureId: input.featureFor(file, name),
      tags: input.tagsFor(file, name),
      line,
      bodyStart,
      bodyEnd,
      static: attr(member, 'static') === 'yes',
      signature,
      returns: typeText(m.type),
      params: array(m.param).map((p) => ({
        type: typeText(obj(p).type),
        name: plain(obj(p).declname).trim(),
      })),
      aliases: [...new Set(ms.map((m) => attr(m, 'id')))].sort(),
      isDeclared: ms.some((m) => attr(obj(m).location, 'file').endsWith('.h')),
      recursive: false,
      indirectCalls: indirectExpressions(tokens, signature),
      unresolved: [],
      sourceComment: sourceComment(lines, line),
      bodyHash: tokenHash(raw.slice(allTokens[braceIndex].offset)),
      sigHash: tokenHash(signature),
      doxygenUrl: doxygenLink(attr(member, 'id')),
      githubUrl: `${github}${file}#L${line}-L${bodyEnd}`,
    };
    functions.push(fn);
    const resolvedNames = new Set<string>();
    const refs = [
      ...new Set(
        ms
          .flatMap((m) => array(obj(m).references).map((r) => aliases.get(attr(r, 'refid'))))
          .filter((v): v is string => !!v),
      ),
    ];
    for (const to of refs.sort()) {
      const targetName = to.split('::')[1];
      const hits = occurrences(tokens, targetName);
      if (!hits.length) continue; // Doxygen may report a reference from an inactive preprocessor branch.
      resolvedNames.add(targetName);
      const calls = hits.filter((h) => h.call),
        kind = calls.length ? 'call' : 'ref';
      if (to === id && kind === 'call') {
        fn.recursive = true;
        continue;
      }
      const selected = calls.length ? calls : hits;
      edges.push({ from: id, to, kind, count: selected.length, line: selected[0].line });
    }
    // Candidate table assignments are scoped by translation unit and table name.
    tokens.forEach((t, i) => {
      if (tokens[i + 1]?.text !== '[' || !/^[A-Za-z_]\w*$/.test(t.text)) return;
      let j = i + 2,
        depth = 1;
      while (j < tokens.length && depth) {
        if (tokens[j].text === '[') depth++;
        if (tokens[j].text === ']') depth--;
        j++;
      }
      if (tokens[j]?.text !== '=') return;
      const assigned = tokens[j + 1]?.text === '&' ? tokens[j + 2]?.text : tokens[j + 1]?.text;
      const targets = refs.filter((id) => id.endsWith(`::${assigned}`));
      if (targets.length) {
        const key = `${file}::${t.text}`;
        tableAssignments.set(key, new Set([...(tableAssignments.get(key) || []), ...targets]));
      }
    });
    const indirectNames = new Set(fn.indirectCalls.map((c) => c.expression));
    const callNames = new Set(
      tokens.flatMap((t, i) =>
        /^[A-Za-z_]\w*$/.test(t.text) &&
        tokens[i + 1]?.text === '(' &&
        !['.', '->'].includes(tokens[i - 1]?.text)
          ? [t.text]
          : [],
      ),
    );
    for (const call of [...callNames].sort()) {
      if (keywords.has(call) || resolvedNames.has(call) || call === name || indirectNames.has(call))
        continue;
      const lib = input.externals.find(
        (rule) =>
          rule.match.some((s) => new RegExp(s).test(call)) &&
          !(rule.exclude || []).some((s) => new RegExp(s).test(call)),
      );
      if (!lib) {
        fn.unresolved.push(call);
        continue;
      }
      const ext = `ext:${lib.id}:${call}`,
        hits = occurrences(tokens, call).filter((h) => h.call);
      externals.set(ext, { id: ext, name: call, library: lib.id, label: lib.label });
      edges.push({ from: id, to: ext, kind: 'call', count: hits.length, line: hits[0].line });
    }
  }
  for (const fn of functions)
    for (const indirect of fn.indirectCalls) {
      indirect.candidates = [
        ...(tableAssignments.get(`${fn.file}::${indirect.expression}`) || []),
      ].sort();
      for (const to of indirect.candidates)
        if (!edges.some((e) => e.from === fn.id && e.to === to && e.kind === 'indirect-candidate'))
          edges.push({
            from: fn.id,
            to,
            kind: 'indirect-candidate',
            count: 1,
            line: indirect.line,
          });
    }
  const sccs = stronglyConnected(
    functions.map((f) => f.id),
    edges,
  ).map((members) => ({ id: `scc:${hash(members.join('|'))}`, members }));
  for (const scc of sccs)
    for (const id of scc.members) functions.find((f) => f.id === id)!.sccId = scc.id;
  const files = [...input.sources]
    .sort(([a], [b]) => (a < b ? -1 : 1))
    .map(([file, source]) => {
      const compound = compounds.find(
        (c) => normalizePath(attr(c.location, 'file'), input.repo) === file,
      );
      return {
        id: file,
        path: file,
        kind: file.endsWith('.c') ? ('c' as const) : ('h' as const),
        lines: source.split('\n').length - (source.endsWith('\n') ? 1 : 0),
        featureId: input.featureFor(file),
        inBuild: false,
        functions: functions.filter((fn) => fn.file === file).map((fn) => fn.id),
        includes: [...source.matchAll(/^\s*#include\s*[<"]([^>"]+)[>"]/gm)].map((m) => m[1]).sort(),
        sourceUrl: `src/${hash(file)}.json`,
        doxygenUrl: compound ? doxygenLink(plain(compound['@id'])) : '',
        githubUrl: `${github}${file}`,
      };
    });
  return {
    features: [],
    files,
    functions,
    edges: edges.sort((a, b) =>
      `${a.from}|${a.to}|${a.kind}`.localeCompare(`${b.from}|${b.to}|${b.kind}`, 'en'),
    ),
    externals: [...externals.values()].sort((a, b) => a.id.localeCompare(b.id, 'en')),
    sccs,
  };
}
