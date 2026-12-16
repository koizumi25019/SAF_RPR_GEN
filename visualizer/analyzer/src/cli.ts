import path from 'node:path';
import { readFile, writeFile, mkdir } from 'node:fs/promises';
import { execFileSync, spawnSync } from 'node:child_process';
import { parseDocument } from 'yaml';
import { z } from 'zod';
import { analyze } from './analyze.ts';
import { hash } from './lex.ts';
import { dataDir, git, json, readJson, repo, root, walk, yaml } from './io.ts';
import { DescriptionSchema, GraphSchema, type Meta, type Report } from './schema.ts';
import { loadContent, validateContent, validateGraph } from './content.ts';
const command = process.argv[2] || 'analyze';
async function main() {
  if (command === 'analyze') {
    const data = await analyze(process.argv.includes('--reuse-doxygen'));
    console.log(
      `${data.graph.files.length} files · ${data.graph.functions.length} functions · ${data.graph.edges.length} edges`,
    );
    return;
  }
  const graph = GraphSchema.parse(await readJson(path.join(dataDir, 'graph.json')));
  validateGraph(graph);
  if (command === 'validate') {
    const loaded = await loadContent();
    const prior = await readJson<Report>(path.join(dataDir, 'report.json'));
    const result = validateContent(
      graph,
      loaded.descriptions,
      loaded.flows,
      prior.issues.filter((i) => ['cmake', 'archify-stale'].includes(i.code)),
    );
    await json(path.join(dataDir, 'content.json'), result.content);
    await json(path.join(dataDir, 'flows.json'), result.flows);
    await json(path.join(dataDir, 'report.json'), result.report);
    console.log(
      `公開可能: ${result.report.publishable} / 解説 ${result.report.stats.coverage}% / 要確認 ${result.report.stats.stale + result.report.stats.claims} / 孤立 ${result.report.stats.orphans}`,
    );
    for (const issue of result.report.issues)
      console.log(`[${issue.code}] ${issue.id}: ${issue.message}`);
    if (
      !result.report.publishable ||
      (process.argv.includes('--strict') && result.report.issues.length)
    )
      process.exitCode = 1;
    return;
  }
  if (command === 'report') {
    const report = await readJson<Report>(path.join(dataDir, 'report.json'));
    const meta = await readJson<Meta>(path.join(dataDir, 'meta.json'));
    console.log(
      `# コード可視化レポート\n\n解析: ${meta.commit.sha}\n\n${graph.functions.length}関数 / 解説${report.stats.coverage}% / 下書き${report.stats.draft}件 / 未作成${report.stats.missing}件\n\n公開可能: ${report.publishable ? 'はい' : 'いいえ'}。編集上の不整合は公開を止めません。\n\n|検出|対象|内容|\n|---|---|---|`,
    );
    for (const issue of report.issues)
      console.log(
        `|${issue.code}|${issue.id.replaceAll('|', '\\|')}|${issue.message.replaceAll('|', '\\|')}|`,
      );
    console.log('\n## 静的解析の限界\n\n' + meta.limitations.map((s) => '- ' + s).join('\n'));
    const unresolved = graph.functions.flatMap((f) => f.unresolved.map((s) => `${f.name}: ${s}`));
    console.log('\n## 未解決・マクロの可能性\n\n' + unresolved.map((s) => '- ' + s).join('\n'));
    return;
  }
  if (command === 'accept') {
    const ids = process.argv.slice(3).filter((s) => !s.startsWith('--'));
    if (!ids.length) throw new Error('確認した関数IDを指定してください。一括承認はありません。');
    if (git('diff', '--name-only', 'HEAD', '--', 'src'))
      throw new Error(
        '指紋の採用前に解析対象src/をコミットしてください。atCommitを再現可能にするためです。',
      );
    const sourceHashes = await readJson<Record<string, string>>(
      path.join(root, '.cache/source-hashes.json'),
    );
    const files = (await walk(path.join(root, 'content/descriptions'))).filter((p) =>
      p.endsWith('.yaml'),
    );
    const updates: { file: string; text: string }[] = [];
    for (const id of ids) {
      const fn = graph.functions.find((f) => f.id === id);
      if (!fn) throw new Error(`不明な関数: ${id}`);
      let found = false;
      for (const file of files) {
        const entries = await yaml(file, z.array(DescriptionSchema));
        const index = entries.findIndex((d) => d.id === id);
        if (index < 0) continue;
        found = true;
        const old = entries[index].verified;
        const source = await readFile(path.join(repo, fn.file), 'utf8');
        if (hash(source) !== sourceHashes[fn.file])
          throw new Error('ソースが解析後に変わりました。npm run analyzeを再実行してください。');
        let before: string;
        try {
          // Preserve final newlines; the metadata git helper intentionally trims output.
          before = execFileSync('git', ['show', `${old.atCommit}:${fn.file}`], {
            cwd: repo,
            encoding: 'utf8',
          });
        } catch {
          throw new Error(`${id}: 旧コミットを読めません。履歴をfetchしてから再実行してください。`);
        }
        await mkdir(path.join(root, '.cache/accept'), { recursive: true });
        const a = path.join(root, '.cache/accept/before.c'),
          b = path.join(root, '.cache/accept/after.c');
        await writeFile(a, before);
        await writeFile(b, source);
        const diff = spawnSync('diff', ['-u', a, b], { encoding: 'utf8' });
        if (diff.status !== 0 && diff.status !== 1) throw new Error('差分を表示できませんでした。');
        console.log(
          `${id}\n本体 ${old.bodyHash} → ${fn.bodyHash}\n署名 ${old.sigHash} → ${fn.sigHash}\n${diff.stdout || 'ソース差分なし'}\n主張: ${(old.calls || []).join(', ')}`,
        );
        const doc = parseDocument(
          updates.find((u) => u.file === file)?.text || (await readFile(file, 'utf8')),
        );
        doc.setIn([index, 'verified', 'bodyHash'], fn.bodyHash);
        doc.setIn([index, 'verified', 'sigHash'], fn.sigHash);
        doc.setIn([index, 'verified', 'atCommit'], git('rev-parse', 'HEAD'));
        const prior = updates.find((u) => u.file === file);
        if (prior) prior.text = doc.toString();
        else updates.push({ file, text: doc.toString() });
      }
      if (!found) throw new Error(`${id}: 先に解説を作成してください。`);
    }
    if (!process.argv.includes('--yes')) {
      console.log(
        '差分と解説・呼び出し主張を確認後、同じIDに --yes を付けて実行してください。変更は保存していません。',
      );
      return;
    }
    for (const update of updates) await writeFile(update.file, update.text);
    console.log(
      '指定した指紋を更新しました。解説のdraft/reviewed状態と呼び出し主張は変更していません。',
    );
    return;
  }
  throw new Error(`不明なコマンド: ${command}`);
}
main().catch((error: unknown) => {
  console.error(error instanceof Error ? error.message : error);
  process.exitCode = 1;
});
