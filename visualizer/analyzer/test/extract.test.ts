import { beforeAll, describe, expect, it } from 'vitest';
import { readFile } from 'node:fs/promises';
import path from 'node:path';
import { extract, doxygenLink, parseXML, typeText } from '../src/extract.ts';
import { walk, root } from '../src/io.ts';
import {
  tokenize,
  tokenHash,
  sourceComment,
  stronglyConnected,
  indirectExpressions,
} from '../src/lex.ts';
import { GraphSchema, type Graph } from '../src/schema.ts';
let graph: Graph;
beforeAll(async () => {
  const fixture = path.join(root, 'analyzer/test/fixtures');
  const files = await walk(path.join(fixture, 'src'));
  graph = extract({
    repo: fixture,
    sha: '0123456789',
    sources: new Map(
      await Promise.all(
        files.map(async (f) => [path.relative(fixture, f), await readFile(f, 'utf8')] as const),
      ),
    ),
    xmls: await Promise.all(
      (await walk(fixture)).filter((f) => f.endsWith('.xml')).map((f) => readFile(f, 'utf8')),
    ),
    featureFor: () => 'sample',
    tagsFor: () => [],
    externals: [{ id: 'cadical', label: 'SAT', match: ['^ccadical_'] }],
  });
});
export const fid = (name: string) => `src/sample.c::${name}`;
describe('Doxygen XML + C字句走査', () => {
  it('宣言と定義を統合し、別ファイルの同名staticを区別する', () => {
    expect(graph.functions.filter((f) => f.name === 'worker')).toHaveLength(1);
    expect(graph.functions.find((f) => f.name === 'worker')!.aliases.length).toBeGreaterThan(1);
    expect(graph.functions.find((f) => f.name === 'worker')!.isDeclared).toBe(true);
    expect(graph.functions.filter((f) => f.name === 'local')).toHaveLength(2);
    expect(
      graph.edges.some((e) => e.from === 'src/other.c::other' && e.to === 'src/other.c::local'),
    ).toBe(true);
  });
  it('直接呼出とアドレス参照を区別し、コメント/文字列を呼び出しにしない', () => {
    expect(graph.edges.find((e) => e.from === fid('worker') && e.to === fid('local'))?.kind).toBe(
      'call',
    );
    expect(
      graph.edges.find((e) => e.from === fid('init_table') && e.to === fid('worker'))?.kind,
    ).toBe('ref');
    expect(graph.edges.some((e) => e.from === fid('worker') && e.to === fid('recursive'))).toBe(
      false,
    );
  });
  it('再帰・多関数循環を有限なデータとして表す', () => {
    expect(graph.functions.find((f) => f.id === fid('recursive'))!.recursive).toBe(true);
    expect(graph.edges.some((e) => e.from === e.to)).toBe(false);
    expect(graph.sccs[0].members).toEqual([fid('pair_a'), fid('pair_b')]);
  });
  it('間接テーブル呼出を候補として表し、外部呼出を別ノードにする', () => {
    const fn = graph.functions.find((f) => f.id === fid('indirect'))!;
    expect(fn.indirectCalls[0].expression).toBe('table');
    expect(fn.indirectCalls[0].candidates).toEqual([fid('local'), fid('worker')]);
    expect(
      graph.edges.filter((e) => e.from === fn.id && e.kind === 'indirect-candidate'),
    ).toHaveLength(2);
    expect(graph.edges.some((e) => e.to === 'ext:cadical:ccadical_solve')).toBe(true);
  });
  it('スキーマ、行位置、Doxygenリンクを満たす', () => {
    expect(() => GraphSchema.parse(graph)).not.toThrow();
    const fn = graph.functions.find((f) => f.id === fid('worker'))!;
    expect(fn.line).toBe(7);
    expect(fn.bodyEnd).toBe(12);
    expect(fn.githubUrl).toContain('/blob/0123456789/src/sample.c#L7-L12');
    expect(doxygenLink('sample_8c_1a123')).toBe('doxygen/sample_8c.html#a123');
  });
});
describe('Cトークンの指紋', () => {
  it('Doxygenの混在XML型でconstやポインタの順を保つ', () => {
    const parsed = parseXML('<doxygen><type>const <ref refid="x">Foo</ref> *</type></doxygen>');
    const type = (parsed.doxygen as { type: string }).type;
    expect(type).toBe('const <ref refid="x">Foo</ref> *');
    expect(typeText(type)).toBe('const Foo *');
  });
  it('コメント・整形で不変、式・文字列・文字定数・境界の変更で変わる', () => {
    expect(tokenHash('{ return a + 1; }')).toBe(tokenHash('{/*note*/ return a+1;\n}'));
    expect(tokenHash('{return a+1;}')).not.toBe(tokenHash('{return a+2;}'));
    expect(tokenHash('{puts("old");}')).not.toBe(tokenHash('{puts("new");}'));
    expect(tokenHash("{return '0';}")).not.toBe(tokenHash("{return '1';}"));
    expect(tokenHash('a b')).not.toBe(tokenHash('ab'));
    expect(tokenHash('a + + b')).not.toBe(tokenHash('a ++ b'));
  });
  it('リテラル内のエスケープ・コメント記号を保つ', () => {
    const literal = String.raw`"a\" /* b */"`;
    expect(tokenize(`puts(${literal}); // f()\n`).map((t) => t.text)).toEqual([
      'puts',
      '(',
      literal,
      ')',
      ';',
    ]);
  });
  it('直前コメントを抽出し、コードを混ぜない', () => {
    expect(sourceComment(['/* first', ' * second */', '', 'int f() {}'], 4)).toBe('first\nsecond');
    expect(sourceComment(['// first', '// second', 'int f() {}'], 3)).toBe('first\nsecond');
    expect(sourceComment(['int x;', 'int f() {}'], 2)).toBe('');
  });
  it('関数ポインタを検出し、通常呼出とは区別する', () => {
    const tokens = tokenize('{ task(x); (*p)(x); (*table[a->b])(x); direct(x); }', 10);
    expect(
      indirectExpressions(tokens, 'void run(FaultTask task)').map((c) => c.expression),
    ).toEqual(['task', 'p', 'table']);
  });
  it('大きな循環でも各ノードを一度だけ扱う', () => {
    expect(
      stronglyConnected(
        ['a', 'b'],
        [
          { from: 'a', to: 'b', kind: 'call' },
          { from: 'b', to: 'a', kind: 'call' },
        ],
      ),
    ).toEqual([['a', 'b']]);
  });
});
