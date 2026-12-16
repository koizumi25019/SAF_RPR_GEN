import process from 'node:process';
import console from 'node:console';
import { execFileSync } from 'node:child_process';
const repo = execFileSync('git', ['rev-parse', '--show-toplevel'], { encoding: 'utf8' }).trim();
const git = (...args) => execFileSync('git', args, { cwd: repo, encoding: 'utf8' }).trim();
const allowed = (file) =>
  file.startsWith('visualizer/') || file === '.github/workflows/visualizer.yml';
const base = process.argv[2] || process.env.SCOPE_BASE || '1ae798b';
const changed = git('diff', '--name-only', `${base}...HEAD`).split('\n').filter(Boolean);
const working = git('diff', '--name-only', 'HEAD').split('\n').filter(Boolean);
const untracked = git('ls-files', '--others', '--exclude-standard').split('\n').filter(Boolean);
const blocked = [...new Set([...changed, ...working, ...untracked])].filter(
  (file) => !allowed(file),
);
if (blocked.length) {
  console.error('許可範囲外の変更:\n' + blocked.join('\n'));
  process.exitCode = 1;
} else console.log(`変更範囲OK (${base}以降): visualizer/ と専用workflowのみ。`);
