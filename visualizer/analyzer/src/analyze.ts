import { execFileSync } from 'node:child_process';
import { mkdir, readFile, rm } from 'node:fs/promises';
import path from 'node:path';
import { z } from 'zod';
import { extract } from './extract.ts';
import { hash } from './lex.ts';
import { loadContent, matchRule, validateContent, validateGraph } from './content.ts';
import { dataDir, git, json, readJson, repo, root, walk, yaml } from './io.ts';
import {
  ExternalConfigSchema,
  GraphSchema,
  type Dataset,
  type Issue,
  type Meta,
  type SearchEntry,
} from './schema.ts';
export const limitations = [
  'Doxygenと字句走査による静的解析です。実行順・全分岐の網羅やマクロ展開後の完全な呼び出しを保証しません。',
  '実線は直接呼び出し、点線はアドレス参照、破線は関数ポインタの候補です。候補は実際の呼び出しを確定しません。',
  '概念フローと日本語解説は人が編集する説明です。下書き・要確認の表示とソースコードを併せて確認してください。',
];
export async function analyze(skipDoxygen = false): Promise<Dataset> {
  await mkdir(path.join(root, '.cache'), { recursive: true });
  const command = process.env.DOXYGEN || 'doxygen';
  const env = {
    ...process.env,
    XDG_CACHE_HOME: process.env.XDG_CACHE_HOME || path.join(root, '.cache/xdg'),
  };
  if (!skipDoxygen) {
    // Remove earlier XML/HTML so deleted functions cannot survive in stale output.
    await rm(path.join(root, '.cache/doxygen'), { recursive: true, force: true });
    execFileSync(command, ['doxygen/Doxyfile'], {
      cwd: root,
      env,
      stdio: 'pipe',
      maxBuffer: 10 * 1024 * 1024,
      timeout: 300_000,
    });
  }
  const loaded = await loadContent();
  const externals = await yaml(path.join(root, 'content/externals.yaml'), ExternalConfigSchema);
  const sources = new Map(
    await Promise.all(
      (await walk(path.join(repo, 'src')))
        .filter((p) => /\.[ch]$/.test(p))
        .map(async (file) => [path.relative(repo, file), await readFile(file, 'utf8')] as const),
    ),
  );
  const sha = git('rev-parse', 'HEAD');
  if (process.env.GITHUB_SHA && process.env.GITHUB_SHA !== sha)
    throw new Error('チェックアウトとGITHUB_SHAが一致しません。');
  const graph = extract({
    xmls: await Promise.all(
      (await walk(path.join(root, '.cache/doxygen/xml')))
        .filter((p) => /_8[ch]\.xml$/.test(p))
        .map((p) => readFile(p, 'utf8')),
    ),
    sources,
    repo,
    sha,
    featureFor: (file, name) =>
      loaded.features.features.find((f) => f.match.some((r) => matchRule(r, file, name)))?.id ||
      'unassigned',
    tagsFor: (file, name) =>
      loaded.features.tags
        .filter((t) => t.match.some((r) => matchRule(r, file, name)))
        .map((t) => t.id)
        .sort(),
    externals,
  });
  const cmake = await readFile(path.join(repo, 'CMakeLists.txt'), 'utf8');
  const sourceBlock = cmake.match(/set\(SOURCES\s([\s\S]*?)\)/i)?.[1];
  if (!sourceBlock) throw new Error('CMakeのSOURCES一覧を読み取れません。');
  const buildFiles = new Set(sourceBlock.match(/src\/[^\s)]+\.c/g));
  const issues: Issue[] = [];
  const warn = (code: string, id: string, message: string) =>
    issues.push({ code, id, message, severity: 'warning' });
  for (const file of graph.files) {
    file.inBuild = buildFiles.has(file.id);
    if (file.kind === 'c' && !file.inBuild)
      warn('cmake', file.id, 'CMake SOURCESに含まれていません。');
  }
  for (const file of buildFiles)
    if (!sources.has(file)) warn('cmake', file, 'CMake SOURCESのファイルがありません。');
  graph.features = loaded.features.features.map((f, order) => ({
    id: f.id,
    label: f.label,
    summary: f.summary,
    color: f.color,
    order,
    files: graph.files.filter((file) => file.featureId === f.id).map((f) => f.id),
  }));
  if (graph.files.some((f) => f.featureId === 'unassigned'))
    graph.features.push({
      id: 'unassigned',
      label: '未分類',
      summary: '分類の更新を待つ新しいコードです。',
      color: '#777777',
      order: 99,
      files: graph.files.filter((f) => f.featureId === 'unassigned').map((f) => f.id),
    });
  const generatedHtml = new Set(await walk(path.join(root, '.cache/doxygen/html')));
  for (const fn of graph.functions) {
    const stem = fn.doxygenUrl.replace('.html#', '_');
    for (const [suffix, key] of [
      ['_cgraph.svg', 'callGraphUrl'],
      ['_icgraph.svg', 'callerGraphUrl'],
    ] as const) {
      const url = stem + suffix;
      if (generatedHtml.has(path.join(root, '.cache', url.replace(/^doxygen\//, 'doxygen/html/'))))
        fn[key] = url;
    }
  }
  GraphSchema.parse(graph);
  validateGraph(graph);
  const archify: Meta['archify'] = [];
  const candidateSchema = z.object({
    meta: z.object({ repository: z.object({ revision: z.string() }), output: z.string() }),
    participants: z.array(
      z.object({
        sources: z.array(
          z.object({
            path: z.string(),
            line: z.number(),
            end_line: z.number().optional(),
            label: z.string(),
          }),
        ),
      }),
    ),
  });
  const archFiles = await walk(path.join(repo, '.archify')).catch(() => []);
  for (const file of archFiles.filter((p) => p.endsWith('/candidate.json'))) {
    const candidate = candidateSchema.parse(await readJson(file));
    const stale = candidate.participants.some((p) =>
      p.sources.some((s) => {
        const fn = graph.functions.find((f) => f.file === s.path && f.name === s.label);
        return fn
          ? fn.line !== s.line || (s.end_line !== undefined && fn.bodyEnd !== s.end_line)
          : !sources.has(s.path) || candidate.meta.repository.revision !== sha;
      }),
    );
    const relative = candidate.meta.output.replace(/^\.archify\//, '');
    if (relative.includes('..') || path.isAbsolute(relative))
      throw new Error('archify出力パスが不正です。');
    archify.push({
      url: `archify/${relative}`,
      revision: candidate.meta.repository.revision,
      stale,
    });
    if (stale)
      warn(
        'archify-stale',
        path.relative(repo, file),
        '既存シーケンス図の行参照は現在のコードと一致しません。参考資料として配信します。',
      );
  }
  const validated = validateContent(graph, loaded.descriptions, loaded.flows, issues);
  const dirty = !!git('status', '--porcelain', '--untracked-files=normal');
  const meta: Meta = {
    schemaVersion: 1,
    repo: {
      url: 'https://github.com/koizumi25019/SAF_RPR_GEN',
      owner: 'koizumi25019',
      name: 'SAF_RPR_GEN',
    },
    commit: {
      sha,
      short: sha.slice(0, 7),
      branch: process.env.GITHUB_HEAD_REF || git('branch', '--show-current'),
      date: git('show', '-s', '--format=%cI', 'HEAD'),
      subject: git('show', '-s', '--format=%s', 'HEAD'),
      dirty,
    },
    generatedAt: new Date().toISOString(),
    tools: {
      doxygen: execFileSync(command, ['--version'], { env, encoding: 'utf8' }).trim(),
      graphviz: execFileSync('dot', ['-V'], {
        encoding: 'utf8',
        stdio: ['ignore', 'pipe', 'pipe'],
      }).trim(),
      node: process.version,
      analyzer: '1',
    },
    doxygenWarnings: (
      await readFile(path.join(root, '.cache/doxygen-warnings.log'), 'utf8').catch(() => '')
    )
      .split('\n')
      .filter(Boolean).length,
    stats: {
      ...validated.report.stats,
      files: graph.files.length,
      functions: graph.functions.length,
      edges: graph.edges.length,
    },
    limitations,
    archify,
  };
  // dot -V writes to stderr; capture its version explicitly.
  const { spawnSync } = await import('node:child_process');
  const dot = spawnSync('dot', ['-V'], { encoding: 'utf8' });
  meta.tools.graphviz = (dot.stderr || dot.stdout).trim();
  await rm(dataDir, { recursive: true, force: true });
  await mkdir(dataDir, { recursive: true });
  const search: SearchEntry[] = [
    ...graph.functions.map((f) => ({
      id: f.id,
      type: 'function' as const,
      label: f.name,
      summary: validated.content.find((d) => d.id === f.id)?.summary || '',
      text: `${f.name} ${f.file} ${f.tags.join(' ')} ${f.sourceComment} ${validated.content.find((d) => d.id === f.id)?.summary || ''}`.toLowerCase(),
    })),
    ...graph.files.map((f) => ({
      id: f.id,
      type: 'file' as const,
      label: f.path,
      summary: graph.features.find((t) => t.id === f.featureId)?.summary || '',
      text: f.path.toLowerCase(),
    })),
    ...graph.features.map((f) => ({
      id: f.id,
      type: 'feature' as const,
      label: f.label,
      summary: f.summary,
      text: `${f.id} ${f.label} ${f.summary}`.toLowerCase(),
    })),
  ];
  for (const file of graph.files)
    await json(path.join(dataDir, file.sourceUrl), {
      path: file.id,
      sha,
      lines: sources.get(file.id)!.split('\n'),
    });
  const dataset = { graph, ...validated, meta, search };
  for (const [name, value] of Object.entries({
    'graph.json': graph,
    'flows.json': validated.flows,
    'content.json': validated.content,
    'meta.json': meta,
    'report.json': validated.report,
    'search-index.json': search,
  }))
    await json(path.join(dataDir, name), value);
  await json(
    path.join(root, '.cache/source-hashes.json'),
    Object.fromEntries([...sources].map(([file, text]) => [file, hash(text)])),
  );
  return dataset;
}
