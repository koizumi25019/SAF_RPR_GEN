import { readFile, stat } from 'node:fs/promises';
import path from 'node:path';
import { gzipSync } from 'node:zlib';
import { GraphSchema, type Source, type Meta } from '../analyzer/src/schema.ts';
import { json, readJson, repo, root, walk } from '../analyzer/src/io.ts';
const dist = path.join(root, 'dist');
const base = process.env.VISUALIZER_BASE || '/SAF_RPR_GEN/';
const files = await walk(dist),
  available = new Set(files);
const sizes = await Promise.all(files.map(async (file) => (await stat(file)).size));
const total = sizes.reduce((a, b) => a + b, 0);
if (total > 100 * 1024 * 1024) throw new Error('成果物が100 MiBの予算を超えました。');
const html = await readFile(path.join(dist, 'index.html'), 'utf8');
const entry = [...html.matchAll(/<script[^>]+src="([^"]+)"/g)].map((m) =>
  path.join(dist, 'assets', path.basename(m[1])),
);
const initialGzip = (
  await Promise.all(entry.map(async (f) => gzipSync(await readFile(f)).length))
).reduce((a, b) => a + b, 0);
if (initialGzip > 250 * 1024) throw new Error('初期JSがgzip 250 KiBの予算を超えました。');
const ids = new Map<string, Set<string>>();
const pages = new Map<string, string>();
for (const file of files.filter((p) => /\.(html|svg)$/.test(p))) {
  const text = await readFile(file, 'utf8');
  pages.set(file, text);
  ids.set(file, new Set([...text.matchAll(/(?:id|name)="([^"]+)"/g)].map((m) => m[1])));
}
const broken: string[] = [];
for (const [file, text] of pages) {
  for (const match of text.matchAll(/(?:href|src|xlink:href)="([^"]+)"/g)) {
    const url = match[1].replaceAll('&amp;', '&');
    if (!url || /^(?:[a-z]+:|\/\/)/i.test(url)) continue;
    const [pathname, anchor] = url.split('#');
    let decoded: string;
    try {
      decoded = decodeURIComponent(pathname.split('?')[0]);
    } catch {
      broken.push(`${file}: ${url}`);
      continue;
    }
    const target = decoded
      ? decoded.startsWith('/')
        ? path.join(dist, decoded.startsWith(base) ? decoded.slice(base.length) : decoded)
        : path.resolve(path.dirname(file), decoded)
      : file;
    if (!available.has(target)) {
      broken.push(`${path.relative(dist, file)} → ${url}`);
      continue;
    }
    if (anchor && ids.has(target) && !ids.get(target)!.has(decodeURIComponent(anchor)))
      broken.push(`${path.relative(dist, file)} → ${url} (anchor)`);
  }
}
const graph = GraphSchema.parse(await readJson(path.join(dist, 'data/graph.json')));
const meta = await readJson<Meta>(path.join(dist, 'data/meta.json'));
for (const file of graph.files) {
  const source = await readJson<Source>(path.join(dist, 'data', file.sourceUrl));
  if (
    source.path !== file.path ||
    source.sha !== meta.commit.sha ||
    source.lines.join('\n') !== (await readFile(path.join(repo, file.path), 'utf8'))
  )
    throw new Error(`配信ソースが入力と一致しません: ${file.path}`);
}
for (const fn of graph.functions) {
  const [file, anchor] = fn.doxygenUrl.split('#');
  if (
    !available.has(path.join(dist, file)) ||
    (anchor && !ids.get(path.join(dist, file))?.has(anchor))
  )
    broken.push(fn.doxygenUrl);
  if (fn.callGraphUrl && !available.has(path.join(dist, fn.callGraphUrl)))
    broken.push(fn.callGraphUrl);
}
if (broken.length)
  throw new Error(`内部リンク切れ ${broken.length}件:\n${broken.slice(0, 30).join('\n')}`);
const metrics = {
  files: files.length,
  totalBytes: total,
  initialJsGzipBytes: initialGzip,
  checkedPages: pages.size,
  checkedFunctions: graph.functions.length,
};
await json(path.join(root, '.cache/artifact-metrics.json'), metrics);
console.log(
  `成果物 ${Math.round((total / 1024 / 1024) * 10) / 10} MiB / 初期JS gzip ${Math.round(initialGzip / 1024)} KiB / HTML・SVG ${pages.size}件と関数リンク${graph.functions.length}件: OK`,
);
