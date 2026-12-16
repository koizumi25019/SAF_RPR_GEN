import { createHash } from 'node:crypto';
export type Token = { text: string; offset: number; line: number };
// C literals stay intact. Comments and whitespace are omitted, never concatenated.
// Full C preprocessing and symbol/type analysis deliberately remain out of scope.
export function tokenize(source: string, startLine = 1): Token[] {
  const pattern =
    /\/\*[\s\S]*?\*\/|\/\/(?:\\\r?\n|[^\n])*|(?:u8|u|U|L)?"(?:\\[\s\S]|[^"\\])*"|(?:u|U|L)?'(?:\\[\s\S]|[^'\\])*'|[A-Za-z_]\w*|(?:\d[\w.]*)|>>=|<<=|->|\+\+|--|&&|\|\||==|!=|<=|>=|<<|>>|\+=|-=|\*=|\/=|%=|&=|\|=|\^=|\.\.\.|[^\s]/g;
  const tokens: Token[] = [];
  let cursor = 0,
    line = startLine;
  for (const m of source.matchAll(pattern)) {
    line += (source.slice(cursor, m.index).match(/\n/g) || []).length;
    if (!m[0].startsWith('//') && !m[0].startsWith('/*'))
      tokens.push({ text: m[0], offset: m.index, line });
    line += (m[0].match(/\n/g) || []).length;
    cursor = m.index + m[0].length;
  }
  return tokens;
}
export const hash = (s: string) => createHash('sha256').update(s).digest('hex').slice(0, 16);
export const tokenHash = (s: string) =>
  hash(
    tokenize(s)
      .map((t) => t.text)
      .join('\0'),
  );
export function sourceComment(lines: string[], line: number): string {
  let i = line - 2;
  while (i >= 0 && !lines[i].trim()) i--;
  const end = i;
  if (i < 0) return '';
  if (lines[i].trim().endsWith('*/')) {
    while (i >= 0 && !lines[i].includes('/*')) i--;
    if (i < 0) return '';
  } else if (lines[i].trim().startsWith('//')) {
    while (i > 0 && lines[i - 1].trim().startsWith('//')) i--;
  } else return '';
  return lines
    .slice(i, end + 1)
    .join('\n')
    .replace(/^\s*(?:\/\/|\/\*+|\*\/|\*) ?/gm, '')
    .replace(/\*\/$/, '')
    .replace(/^[-*=]{4,}\s*$/gm, '')
    .trim();
}
export function occurrences(tokens: Token[], name: string) {
  return tokens.flatMap((t, i) =>
    t.text === name
      ? [
          {
            line: t.line,
            call: tokens[i + 1]?.text === '(' && !['.', '->'].includes(tokens[i - 1]?.text),
          },
        ]
      : [],
  );
}
export function indirectExpressions(tokens: Token[], signature: string) {
  const expressions: { expression: string; line: number; candidates: string[] }[] = [];
  // Arrays may contain nested subscripts and member access; find balanced ].
  tokens.forEach((t, i) => {
    if (!/^[A-Za-z_]\w*$/.test(t.text)) return;
    if (tokens[i + 1]?.text === '[') {
      let depth = 0,
        j = i + 1;
      for (; j < tokens.length; j++) {
        if (tokens[j].text === '[') depth++;
        if (tokens[j].text === ']' && --depth === 0) break;
      }
      const tail = tokens[j + 1]?.text === ')' ? tokens[j + 2]?.text : tokens[j + 1]?.text;
      if (tail === '(') expressions.push({ expression: t.text, line: t.line, candidates: [] });
    } else if (
      tokens[i - 1]?.text === '*' &&
      tokens[i - 2]?.text === '(' &&
      tokens[i + 1]?.text === ')' &&
      tokens[i + 2]?.text === '('
    ) {
      expressions.push({ expression: t.text, line: t.line, candidates: [] });
    } else if (
      tokens[i + 1]?.text === '(' &&
      new RegExp(`\\b(?:FaultTask|FaultFinish)\\s+${t.text}\\b`).test(signature)
    ) {
      expressions.push({ expression: t.text, line: t.line, candidates: [] });
    }
  });
  return expressions;
}
export function stronglyConnected(
  ids: string[],
  edges: { from: string; to: string; kind: string }[],
) {
  const adjacency = new Map(ids.map((id) => [id, [] as string[]]));
  for (const e of edges)
    if (e.kind === 'call' && adjacency.has(e.to)) adjacency.get(e.from)?.push(e.to);
  let n = 0;
  const indices = new Map<string, number>(),
    low = new Map<string, number>(),
    stack: string[] = [],
    active = new Set<string>(),
    groups: string[][] = [];
  function visit(id: string) {
    indices.set(id, n);
    low.set(id, n++);
    stack.push(id);
    active.add(id);
    for (const to of adjacency.get(id) || []) {
      if (!indices.has(to)) {
        visit(to);
        low.set(id, Math.min(low.get(id)!, low.get(to)!));
      } else if (active.has(to)) low.set(id, Math.min(low.get(id)!, indices.get(to)!));
    }
    if (low.get(id) === indices.get(id)) {
      const group: string[] = [];
      let member: string;
      do {
        member = stack.pop()!;
        active.delete(member);
        group.push(member);
      } while (member !== id);
      if (group.length > 1) groups.push(group.sort());
    }
  }
  ids.forEach((id) => {
    if (!indices.has(id)) visit(id);
  });
  return groups.sort((a, b) => a[0].localeCompare(b[0], 'en'));
}
