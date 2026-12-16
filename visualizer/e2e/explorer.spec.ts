import { expect, test, type Page } from '@playwright/test';
import AxeBuilder from '@axe-core/playwright';
import { readFile, mkdir } from 'node:fs/promises';
import path from 'node:path';
import type { Graph, Meta, Description } from '../analyzer/src/schema.ts';
const graph = JSON.parse(await readFile('dist/data/graph.json', 'utf8')) as Graph;
const meta = JSON.parse(await readFile('dist/data/meta.json', 'utf8')) as Meta;
const analysis = graph.functions.find((f) => f.name === 'AnalyzeOneFault') || graph.functions[0];
const analysisFile = graph.files.find((f) => f.id === analysis.file)!;
const searchIndex = JSON.parse(await readFile('dist/data/search-index.json', 'utf8')) as {
  text: string;
  summary: string;
}[];
async function openDetails(page: Page, tab = '説明') {
  await expect(page.locator('.detail-heading')).toBeVisible();
  if (
    (await page.getByRole('button', { name: '詳細パネルの高さを切り替え' }).isVisible()) &&
    !(await page.getByRole('tab', { name: tab, exact: true }).isVisible())
  )
    await page.getByRole('button', { name: '詳細パネルの高さを切り替え' }).click();
  await page.getByRole('tab', { name: tab, exact: true }).click();
}
async function selectList(page: Page) {
  await page.getByRole('button', { name: '一覧', exact: true }).click();
}
test('全体→機能→ファイル→関数→実ソース、呼出行とSHAリンク', async ({ page }) => {
  await page.goto('./');
  await expect(page.getByRole('heading', { level: 1 })).toContainText('プログラム全体');
  // A list alternative offers every graph target at any zoom level, including mobile.
  await selectList(page);
  if (
    analysis.name === 'AnalyzeOneFault' &&
    graph.files.some((f) => f.id === 'src/fdp/analysis.c')
  ) {
    await page.getByRole('button', { name: /1故障の処理/ }).click();
    await expect(page.getByRole('heading', { level: 1 })).toContainText('1故障');
    await page.getByRole('button', { name: /SATで解を探す/ }).click();
    await expect(page.getByRole('heading', { level: 1 })).toContainText('analysis.c');
  } else {
    // Editorial refs may be stale after a source rename. Exercise current machine
    // hierarchy instead so an old explanation cannot stop the whole site update.
    await page.getByRole('button', { name: '静的な関係', exact: true }).click();
    const feature = graph.features.find((f) => f.id === analysis.featureId)!;
    await page
      .locator('.node-list')
      .getByRole('button', {
        name: new RegExp(feature.label.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')),
      })
      .click();
    await page
      .locator('.node-list')
      .getByRole('button', {
        name: new RegExp(analysisFile.path.split('/').at(-1)!.replaceAll('.', '\\.')),
      })
      .click();
  }
  await page
    .locator('.node-list')
    .getByRole('button', { name: new RegExp(`^.*${analysis.name}`) })
    .first()
    .click();
  await openDetails(page, 'コード');
  await expect(page.locator('.source-line.active-line').first()).toHaveAttribute(
    'data-line',
    String(analysis.line),
  );
  await expect(page.locator('.source-line.active-line').last()).toHaveAttribute(
    'data-line',
    String(analysis.bodyEnd),
  );
  await expect(page.locator('.source-scroll')).toContainText(analysis.name);
  await expect(page.locator('.source-line.active-line').first()).toBeInViewport();
  await openDetails(page, '説明');
  await expect(page.getByRole('link', { name: /GitHub · SHA固定/ })).toHaveAttribute(
    'href',
    analysis.githubUrl,
  );
  const dox = await page.getByRole('link', { name: 'Doxygen ↗', exact: true }).getAttribute('href');
  const response = await page.request.get(dox!);
  expect(response.ok()).toBe(true);
  expect(await response.text()).toContain(analysis.name);
  await openDetails(page, '呼び出し');
  const outgoing = graph.edges.find(
    (e) =>
      e.from === analysis.id && e.kind === 'call' && graph.functions.some((f) => f.id === e.to),
  );
  if (outgoing) {
    const target = graph.functions.find((f) => f.id === outgoing.to)!;
    await expect(
      page.locator('.call-list').getByRole('link', { name: target.name, exact: true }).first(),
    ).toBeVisible();
    await page
      .locator('.call-list')
      .getByRole('button', { name: `L${outgoing.line} · ${outgoing.count}箇所 → コード` })
      .first()
      .click();
    await expect(page.locator('.jump-line')).toHaveAttribute('data-line', String(outgoing.line));
  }
});
test('検索・再帰の展開/折りたたみ・URL共有・配色保持', async ({ page }) => {
  await page.goto('./');
  await page.getByRole('button', { name: 'コードを検索', exact: true }).click();
  await page.getByLabel('関数・ファイル・日本語で検索').fill(analysis.name);
  await page.getByLabel('関数・ファイル・日本語で検索').press('Enter');
  await expect(page.getByRole('heading', { level: 1 })).toContainText(analysis.name);
  const initialCount = Number(
    (await page.locator('.view-count').textContent())?.match(/^\d+/)?.[0],
  );
  await page.getByRole('button', { name: `${analysis.name}の展開`, exact: true }).click();
  if (analysis.name === 'AnalyzeOneFault')
    await expect
      .poll(async () =>
        Number((await page.locator('.view-count').textContent())?.match(/^\d+/)?.[0]),
      )
      .toBeGreaterThan(initialCount);
  await expect(page).toHaveURL(/x=/);
  await page.getByRole('button', { name: `${analysis.name}の折りたたみ`, exact: true }).click();
  await expect(page).not.toHaveURL(/x=/);
  const themeButton = page.getByRole('button', { name: /^配色:/ });
  await themeButton.click();
  await themeButton.click();
  await expect(page.locator('html')).toHaveAttribute('data-theme', 'dark');
  await page.reload();
  await expect(page.locator('html')).toHaveAttribute('data-theme', 'dark');
  const recursive = graph.functions.find((f) => f.recursive);
  if (recursive) {
    await page.goto(`./#/fn/${encodeURIComponent(recursive.id)}?d=3`);
    await page.getByRole('button', { name: `${recursive.name}の展開`, exact: true }).click();
    expect(await page.locator('.react-flow__node').count()).toBeLessThanOrEqual(150);
  }
});
test('日本語/ファイル検索・パンくず・ヘッダソース・外部呼出', async ({ page }) => {
  await page.goto('./');
  await page.keyboard.press('/');
  await page.getByLabel('関数・ファイル・日本語で検索').fill('禁止節');
  if (searchIndex.some((entry) => (entry.text + entry.summary).includes('禁止節')))
    await expect(page.locator('.search-results li').first()).toBeVisible();
  await page.getByLabel('関数・ファイル・日本語で検索').fill(analysisFile.path);
  await expect(page.locator('.search-results')).toContainText(analysisFile.path);
  await page.getByRole('button', { name: '検索を閉じる' }).click();
  const header = graph.files.find((f) => f.kind === 'h' && !f.functions.length) || graph.files[0];
  await page.goto(`./#/file/${encodeURIComponent(header.id)}?tab=code`);
  await openDetails(page, 'コード');
  await expect(page.locator('.source-scroll code').first()).toBeVisible();
  await page.goto(`./#/fn/${encodeURIComponent(analysis.id)}`);
  await page.getByLabel('外部', { exact: true }).check();
  const ext = graph.externals.find(
    (e) =>
      e.library === 'cadical' &&
      graph.edges.some((edge) => edge.from === analysis.id && edge.to === e.id),
  );
  if (ext) {
    await selectList(page);
    await expect(page.locator('.node-list')).toContainText(ext.name);
  }
  await page
    .getByRole('navigation', { name: '現在位置' })
    .getByRole('link', { name: '全体', exact: true })
    .click();
  await expect(page.getByRole('heading', { level: 1 })).toContainText('全体');
});
test('古い解説・孤立参照があっても探索とソース表示を継続', async ({ page }) => {
  await page.route('**/data/content.json', async (route) => {
    const original = await route.fetch();
    const content = (await original.json()) as Description[];
    let current = content.find((d) => d.id === analysis.id);
    if (!current) {
      current = {
        id: analysis.id,
        summary: 'テスト用の古い解説',
        status: 'draft',
        verified: {
          bodyHash: analysis.bodyHash,
          sigHash: analysis.sigHash,
          atCommit: meta.commit.sha,
        },
      };
      content.push(current);
    }
    current.state = 'claim-violated';
    current.staleReasons = ['呼び出す主張: removed'];
    await route.fulfill({ json: content });
  });
  await page.goto(`./#/fn/${encodeURIComponent(analysis.id)}`);
  await openDetails(page);
  await expect(page.locator('.explanation-state')).toContainText('要確認');
  await page.getByRole('button', { name: /ソースコードを表示/ }).click();
  await expect(page.locator('.source-scroll')).toContainText(analysis.name);
  await expect(page.locator('.source-line.active-line').first()).toBeInViewport();
});
test('PC/スマホ・ライト/ダークのアクセシビリティと画面幅', async ({ page, isMobile }) => {
  await page.goto('./');
  await expect(page.getByRole('heading', { level: 1 })).toBeVisible();
  for (const theme of ['light', 'dark']) {
    await page.evaluate((t) => {
      document.documentElement.dataset.theme = t;
    }, theme);
    const results = await new AxeBuilder({ page }).analyze();
    expect(
      results.violations.filter((v) => ['critical', 'serious'].includes(v.impact || '')),
    ).toEqual([]);
  }
  expect(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth)).toBe(true);
  if (!isMobile) {
    const separator = page.getByRole('separator', { name: '詳細パネルの幅' });
    const before = Number(await separator.getAttribute('aria-valuenow'));
    await separator.focus();
    await separator.press('ArrowLeft');
    await expect(separator).toHaveAttribute('aria-valuenow', String(before + 20));
    await page.reload();
    await expect(page.getByRole('separator', { name: '詳細パネルの幅' })).toHaveAttribute(
      'aria-valuenow',
      String(before + 20),
    );
  }
  if (isMobile) {
    await expect(page.locator('.react-flow__minimap')).toHaveCount(0);
    await expect(page.getByRole('button', { name: '拡大', exact: true })).toHaveCSS(
      'width',
      '44px',
    );
    await page.getByRole('button', { name: '詳細パネルの高さを切り替え' }).click();
    await expect(page.locator('.detail-panel')).toHaveClass(/sheet-full/);
  }
});
test('スクリーンショットと実行時エラー', async ({ page }, info) => {
  const errors: string[] = [];
  page.on('pageerror', (e) => errors.push(e.message));
  await page.goto('./');
  await expect(page.getByRole('heading', { level: 1 })).toBeVisible();
  await page.waitForFunction(() => document.querySelectorAll('.react-flow__node').length >= 1);
  if (!info.project.name.startsWith('iphone') && info.project.name !== 'pixel')
    await expect
      .poll(() =>
        page.evaluate(() => {
          const canvas = document.querySelector('.graph-area')!.getBoundingClientRect();
          return [...document.querySelectorAll('.react-flow__node')].every((n) => {
            const r = n.getBoundingClientRect();
            return (
              r.left >= canvas.left &&
              r.right <= canvas.right &&
              r.top >= canvas.top &&
              r.bottom <= canvas.bottom
            );
          });
        }),
      )
      .toBe(true);
  await page.waitForTimeout(400);
  await mkdir('.cache/screenshots', { recursive: true });
  await page.screenshot({
    scale: 'css',
    path: path.join('.cache/screenshots', `${info.project.name}-overview.png`),
  });
  await page.goto(`./#/fn/${encodeURIComponent(analysis.id)}?tab=code`);
  await openDetails(page, 'コード');
  await expect(page.locator('.source-scroll')).toContainText(analysis.name);
  await expect(page.locator('.source-line.active-line').first()).toBeInViewport();
  await page.screenshot({
    scale: 'css',
    path: path.join('.cache/screenshots', `${info.project.name}-source.png`),
  });
  expect(errors).toEqual([]);
  expect(meta.commit.sha).toMatch(/^[a-f\d]{40}$/);
});
