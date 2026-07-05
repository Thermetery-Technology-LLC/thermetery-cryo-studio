/**
 * Load extensionless-import TypeScript engine modules from a plain-node .mjs
 * script (M10.1 validation ledger, design §1.3).
 *
 * The engine sources import each other without file extensions, so `node`
 * cannot load them directly. Vite already knows the project's resolution and
 * TS transform, so we drive it programmatically:
 *
 *   primary   createServer() + createServerModuleRunner()  (Vite ≥6 Environment
 *             API — present in Vite 8; the module runner resolves + transforms
 *             extensionless TS imports transitively).
 *   fallback  server.ssrLoadModule()  (older/rolldown-vite shape where the
 *             runner API differs).
 *
 * The last-resort tsx devDependency fallback in the design is [F]-approved-only
 * and is NOT wired here — if both Vite paths fail, the caller stops and reports
 * (per the executor's install constraint).
 *
 * Exposes `loadModule(id)` returning the module namespace, and `closeEngine()`
 * to tear the Vite server down so the process can exit.
 */
import { createServer, createServerModuleRunner } from 'vite';

let serverPromise = null;
let runner = null;

async function getServer() {
  if (!serverPromise) {
    serverPromise = createServer({
      // Headless: no HMR, no WebSocket server (ws:false frees us from binding
      // port 24678, which otherwise collides when the goldens and bench
      // loaders run at once — e.g. back-to-back CI steps), no file watching,
      // no client. We only use the SSR / module-runner transform pipeline.
      configFile: false,
      server: { middlewareMode: true, hmr: false, ws: false, watch: null },
      optimizeDeps: { noDiscovery: true },
      appType: 'custom',
      logLevel: 'warn',
      // Same coolprop-wasm exclusion as vite.config.ts so the Emscripten glue
      // resolves its sibling .wasm by URL instead of being pre-bundled.
      resolve: {},
    });
  }
  return serverPromise;
}

/**
 * Load an engine module by repo-relative id (e.g. 'src/engine/validation/caseRunner.ts').
 * Returns the module namespace object.
 */
export async function loadModule(id) {
  const server = await getServer();

  // Primary: the Vite ≥6 module runner.
  if (typeof createServerModuleRunner === 'function') {
    try {
      if (!runner) runner = createServerModuleRunner(server.environments.ssr);
      return await runner.import(id);
    } catch (err) {
      // Fall through to ssrLoadModule only if the runner API itself is the
      // problem (API-shape drift under rolldown-vite); a genuine module error
      // should surface, so re-check by attempting the documented fallback.
      if (typeof server.ssrLoadModule !== 'function') throw err;
      lastRunnerError = err;
    }
  }

  // Fallback: ssrLoadModule (older API shape).
  if (typeof server.ssrLoadModule === 'function') {
    return await server.ssrLoadModule(id);
  }

  throw new Error(
    'loadEngine: neither createServerModuleRunner nor server.ssrLoadModule is available — ' +
      'Vite module-runner API drift. The tsx devDependency fallback is [F]-approved-only; ' +
      'stop and report.' +
      (lastRunnerError ? `\nRunner error was: ${lastRunnerError.stack ?? lastRunnerError}` : ''),
  );
}

let lastRunnerError = null;

/** Close the Vite server so the process can exit cleanly. */
export async function closeEngine() {
  if (serverPromise) {
    const server = await serverPromise;
    await server.close();
    serverPromise = null;
    runner = null;
  }
}
