import { defineConfig, devices, type Project } from '@playwright/test';
const chromium = {
  browserName: 'chromium' as const,
  launchOptions: {
    executablePath: process.env.PLAYWRIGHT_CHROMIUM_EXECUTABLE,
    args: ['--no-sandbox'],
  },
};
const neoViewport = { width: 1204, height: 650 };
const projects: Project[] = [
  { name: 'desktop', use: { ...chromium, viewport: { width: 1440, height: 1000 } } },
  { name: 'pixel', use: { ...devices['Pixel 5'], ...chromium } },
  { name: 'iphone17e', use: { ...devices['iPhone 17e'], ...chromium } },
  {
    name: 'macbook-neo',
    use: { ...devices['Desktop Chrome'], ...chromium, viewport: neoViewport, deviceScaleFactor: 2 },
  },
];
if (process.env.VISUALIZER_WEBKIT)
  projects.push(
    { name: 'iphone17e-webkit', use: { ...devices['iPhone 17e'], browserName: 'webkit' } },
    {
      name: 'macbook-neo-webkit',
      use: { ...devices['Desktop Safari'], browserName: 'webkit', viewport: neoViewport },
    },
  );
export default defineConfig({
  testDir: './e2e',
  timeout: 35_000,
  expect: { timeout: 10_000 },
  fullyParallel: true,
  workers: process.env.CI ? 2 : 3,
  retries: process.env.CI ? 1 : 0,
  reporter: [['list'], ['html', { open: 'never' }]],
  use: {
    baseURL: 'http://127.0.0.1:4173/SAF_RPR_GEN/',
    trace: 'retain-on-failure',
    screenshot: 'only-on-failure',
  },
  projects,
  webServer: {
    command: 'npm run preview',
    url: 'http://127.0.0.1:4173/SAF_RPR_GEN/',
    reuseExistingServer: !process.env.CI,
    timeout: 30_000,
  },
});
