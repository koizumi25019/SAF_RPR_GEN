import { cp, mkdir, readFile, readdir, writeFile } from 'node:fs/promises';
import path from 'node:path';
import { repo, root, walk } from '../analyzer/src/io.ts';
await mkdir(path.join(root, 'dist'), { recursive: true });
await cp(path.join(root, '.cache/doxygen/html'), path.join(root, 'dist/doxygen'), {
  recursive: true,
});
for (const file of (await walk(path.join(repo, '.archify')).catch(() => [])).filter((p) =>
  p.endsWith('.html'),
)) {
  const target = path.join(root, 'dist/archify', path.relative(path.join(repo, '.archify'), file));
  await mkdir(path.dirname(target), { recursive: true });
  await cp(file, target);
}
await writeFile(path.join(root, 'dist/.nojekyll'), '');

// Bundlers may strip license comments. Keep complete installed production
// package notices with the distributed site, including transitive packages.
const lock = JSON.parse(await readFile(path.join(root, 'package-lock.json'), 'utf8')) as {
  packages: Record<string, { version?: string; license?: string; dev?: boolean }>;
};
const notices: string[] = ['SAF / Code Atlas — third-party notices\n'];
for (const [relative, metadata] of Object.entries(lock.packages).sort(([a], [b]) =>
  a.localeCompare(b, 'en'),
)) {
  if (!relative || metadata.dev || !relative.startsWith('node_modules/')) continue;
  const directory = path.join(root, relative);
  const files = (await readdir(directory))
    .filter((name) => /^(license|licence|copying|copyright)([.-]|$)/i.test(name))
    .sort();
  const text = (
    await Promise.all(
      files.map((file) => readFile(path.join(directory, file), 'utf8').catch(() => '')),
    )
  ).join('\n');
  notices.push(
    `\n===== ${relative.replace(/^node_modules\//, '')} ${metadata.version || ''} (${metadata.license || 'see package'}) =====\n${text}`,
  );
}
await writeFile(path.join(root, 'dist/licenses.txt'), notices.join('\n'));
