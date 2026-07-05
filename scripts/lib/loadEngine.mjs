/**
 * Load an extensionless-import TypeScript engine module from a plain `.mjs`
 * script, via Vite programmatically.
 *
 * The engine sources under `src/engine/**` use bundler-style extensionless
 * relative imports (`from './lineLoss'`), which plain `node` cannot resolve.
 * Rather than add a build step, we spin up a throwaway Vite dev server and let
 * its SSR pipeline transform + resolve the module graph exactly as the app
 * does.
 *
 * Contract (shared with the goldens script — the integrator unifies the two):
 *
 *   export async function loadModule(id: string): Promise<Record<string, unknown>>
 *
 * `id` is a module specifier resolved from the repo root, e.g.
 * `'/src/engine/validation/bench.ts'`.
 *
 * Loading strategy (staged fallbacks, per design §1.3 risk R-2):
 *   1. Vite ≥6 Environment API — `createServerModuleRunner(server.environments.ssr)`
 *      then `runner.import(id)`. This is the modern, rolldown-vite path.
 *   2. Fallback — `server.ssrLoadModule(id)` if the module-runner API is absent
 *      or shaped differently under a future Vite.
 */

import { createServer, createServerModuleRunner } from 'vite';

/** Cached dev server + runner so repeated loads share one Vite instance. */
let serverPromise = null;

async function getServer() {
  if (serverPromise) return serverPromise;
  serverPromise = (async () => {
    const server = await createServer({
      // Headless: no HMR, no WebSocket server (ws:false frees us from binding
      // port 24678, which otherwise collides when two loaders run at once), no
      // file watching, no browser.
      server: { middlewareMode: true, hmr: false, ws: false, watch: null },
      appType: 'custom',
      logLevel: 'error',
      clearScreen: false,
    });

    // Strategy 1: Environment-API module runner (Vite ≥6 / rolldown-vite).
    let runner = null;
    try {
      const ssr = server.environments?.ssr;
      if (ssr && typeof createServerModuleRunner === 'function') {
        runner = createServerModuleRunner(ssr);
      }
    } catch {
      runner = null;
    }

    return { server, runner };
  })();
  return serverPromise;
}

/**
 * Load and evaluate an engine module, returning its exports.
 * @param {string} id repo-root-relative specifier, e.g. `/src/engine/validation/bench.ts`.
 * @returns {Promise<Record<string, unknown>>}
 */
export async function loadModule(id) {
  const { server, runner } = await getServer();
  if (runner && typeof runner.import === 'function') {
    return runner.import(id);
  }
  // Strategy 2: legacy SSR loader.
  return server.ssrLoadModule(id);
}

/** Tear down the shared dev server (call once at process exit). */
export async function closeEngine() {
  if (!serverPromise) return;
  const { server } = await serverPromise;
  await server.close();
  serverPromise = null;
}
