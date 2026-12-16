import { defineConfig } from 'vitest/config';
export default defineConfig({
  test: { include: ['analyzer/test/**/*.test.ts', 'web/test/**/*.test.ts'] },
});
