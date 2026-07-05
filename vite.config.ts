/// <reference types="vitest/config" />
import { defineConfig } from 'vite';
import react from '@vitejs/plugin-react';

// https://vite.dev/config/
export default defineConfig({
  plugins: [react()],
  optimizeDeps: {
    // Emscripten module resolves coolprop.wasm relative to import.meta.url;
    // esbuild pre-bundling would break that.
    exclude: ['coolprop-wasm'],
  },
  worker: {
    format: 'es',
  },
  build: {
    rollupOptions: {
      output: {
        // One shared `three` chunk (PlateLab + Workshop must use the same
        // instance) and one chunk for the R3F ecosystem on top of it.
        // PLAN-v2 §2.7 specifies the Rollup object form
        // `{ three: ['three'], r3f: [...] }`; Vite 8 bundles with Rolldown,
        // which only supports the function form — this is its exact equivalent.
        manualChunks: (id: string) => {
          const m = /[\\/]node_modules[\\/](@[^\\/]+[\\/])?[^\\/]+/.exec(id);
          if (!m) return null;
          const pkg = m[0].replace(/^[\\/]node_modules[\\/]/, '').replace(/\\/g, '/');
          if (pkg === 'three') return 'three';
          if (pkg === '@react-three/fiber' || pkg === '@react-three/drei' || pkg === 'three-mesh-bvh') {
            return 'r3f';
          }
          return null;
        },
      },
    },
  },
  test: {
    environment: 'node',
    include: ['src/**/*.test.ts'],
    testTimeout: 30000,
  },
});
