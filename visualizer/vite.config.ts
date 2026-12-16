import { defineConfig } from 'vite';
import react from '@vitejs/plugin-react';
export default defineConfig({
  root: 'web',
  base: process.env.VISUALIZER_BASE || '/SAF_RPR_GEN/',
  plugins: [react()],
  build: { outDir: '../dist', emptyOutDir: true },
});
