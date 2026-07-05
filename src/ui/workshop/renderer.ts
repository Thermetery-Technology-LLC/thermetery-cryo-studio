/**
 * Workshop renderer preference + R3F gl factory (PLAN-v2 §2.7,
 * docs/research/gpu-strategy.md Lane A).
 *
 * v2 ships **WebGL-first**. `workshopRenderer` ('webgl' | 'webgpu', default
 * 'webgl') is read from the `?renderer=` URL param and persisted in
 * localStorage; WorkshopView asks this module for the R3F `gl` prop:
 * a **sync** factory on the webgl path, an **async** factory on the webgpu path
 * (which builds a `three/webgpu` WebGPURenderer with a high-performance adapter
 * and elevated buffer/storage limits, and **falls back to WebGL** if
 * `navigator.gpu` is absent or init throws — logged with console.info, never a
 * throw into React).
 *
 * This is intentionally the *only* renderer-selection logic; the materials
 * factory (materials/index.ts) is the separate shader seam. Both must exist for
 * the eventual TSL migration, but they are independent concerns.
 */
import { WebGLRenderer, type WebGLRendererParameters } from 'three';
import type { GLProps } from '@react-three/fiber';

/**
 * Fiber's `gl` prop union (GLProps) has exactly two factory arms:
 *   (defaultProps: DefaultGLProps) => Renderer
 *   (defaultProps: DefaultGLProps) => Promise<Renderer>
 * `DefaultGLProps` and `Renderer` are NOT re-exported from the package root,
 * and DefaultGLProps' `canvas` uses fiber's private OffscreenCanvas stub — so a
 * hand-mirrored copy can never be structurally identical. Derive every type
 * from the exported GLProps instead: these aliases ARE fiber's types, which is
 * what lets `gl={makeWorkshopGL(...)}` typecheck with no cast at the call site.
 * Note a single factory returning `Renderer | Promise<Renderer>` is NOT
 * assignable to GLProps — the return type must be one arm or the other, hence
 * the WorkshopGL discriminated union below.
 */
type GLFactory = Extract<GLProps, (defaultProps: never) => unknown>;
type DefaultGLProps = Parameters<GLFactory>[0];
type R3FRenderer = Awaited<ReturnType<GLFactory>>;
type SyncGLFactory = Extract<GLFactory, (defaultProps: never) => R3FRenderer>;
type AsyncGLFactory = Extract<GLFactory, (defaultProps: never) => Promise<R3FRenderer>>;

/** The two factory shapes fiber's `gl` prop accepts: sync (webgl) | async (webgpu). */
export type WorkshopGL = SyncGLFactory | AsyncGLFactory;

/**
 * Recover the real DOM canvas type from fiber's `DefaultGLProps['canvas']`
 * (HTMLCanvasElement | private-OffscreenCanvas-stub) via runtime `instanceof`
 * narrowing — no casts. The workshop only mounts on a DOM canvas today; the
 * OffscreenCanvas branch future-proofs worker-driven rendering.
 */
function resolveCanvas(canvas: DefaultGLProps['canvas']): HTMLCanvasElement | OffscreenCanvas {
  if (canvas instanceof HTMLCanvasElement) return canvas;
  if (typeof OffscreenCanvas !== 'undefined' && canvas instanceof OffscreenCanvas) return canvas;
  throw new Error('[workshop] gl factory received an unrecognized canvas object');
}

/** Renderer backends the workshop can select. */
export type WorkshopRenderer = 'webgl' | 'webgpu';

/** Default backend (Lane A: WebGL-first, flip in v2.x after field validation). */
export const DEFAULT_RENDERER: WorkshopRenderer = 'webgl';

const STORAGE_KEY = 'cryo-studio.workshopRenderer';
const URL_PARAM = 'renderer';

/** Every workshop GPU context requests the discrete GPU on hybrid laptops. */
const POWER_PREFERENCE = 'high-performance' as const;

/**
 * Elevated WebGPU adapter limits to request (bytes), each clamped DOWN to the
 * adapter maximum at init. Rationale (gpu-strategy.md): default WebGPU limits
 * are 256 MB buffer / 128 MB storage binding — a ceiling for the field-probe
 * grids and future preview-compute buffers. We ask for ~1 GB where granted.
 */
const REQUESTED_MAX_BUFFER_SIZE = 1 << 30; // 1 GiB
const REQUESTED_MAX_STORAGE_BUFFER_BINDING_SIZE = 1 << 30; // 1 GiB

function isRenderer(v: string | null): v is WorkshopRenderer {
  return v === 'webgl' || v === 'webgpu';
}

/** Safe localStorage read (private-mode / SSR / disabled storage → null). */
function readStored(): WorkshopRenderer | null {
  try {
    const v = typeof localStorage !== 'undefined' ? localStorage.getItem(STORAGE_KEY) : null;
    return isRenderer(v) ? v : null;
  } catch {
    return null;
  }
}

/** Safe localStorage write (swallow quota/security errors). */
function writeStored(pref: WorkshopRenderer): void {
  try {
    if (typeof localStorage !== 'undefined') localStorage.setItem(STORAGE_KEY, pref);
  } catch {
    /* ignore */
  }
}

/** `?renderer=` from the current URL, if valid. */
function readUrlParam(): WorkshopRenderer | null {
  try {
    if (typeof location === 'undefined' || !location.search) return null;
    const v = new URLSearchParams(location.search).get(URL_PARAM);
    return isRenderer(v) ? v : null;
  } catch {
    return null;
  }
}

/**
 * Resolve the effective renderer preference. Precedence: `?renderer=` URL param
 * (also persisted so it sticks across navigations) > localStorage > default.
 * Reading the param persists it — the URL is a one-shot override that becomes
 * the stored preference, matching how a user would expect `?renderer=webgpu` to
 * behave.
 */
export function getRendererPreference(): WorkshopRenderer {
  const fromUrl = readUrlParam();
  if (fromUrl) {
    writeStored(fromUrl);
    return fromUrl;
  }
  return readStored() ?? DEFAULT_RENDERER;
}

/** Persist a preference explicitly (e.g. from a future settings toggle). */
export function setRendererPreference(pref: WorkshopRenderer): void {
  writeStored(pref);
}

/** Build the plain WebGL renderer (the default and the WebGPU fallback target). */
function createWebGLRenderer(defaultProps: DefaultGLProps): WebGLRenderer {
  // R3F hands us the mounted canvas + its default params; keep them and layer
  // our fixed knobs on top.
  const { canvas, ...rest } = defaultProps;
  const params: WebGLRendererParameters = {
    ...rest,
    canvas: resolveCanvas(canvas),
    antialias: defaultProps.antialias ?? true,
    powerPreference: POWER_PREFERENCE,
  };
  return new WebGLRenderer(params);
}

/**
 * Build a WebGPU renderer with elevated adapter limits, or fall back to WebGL.
 * Returns a Promise (R3F v9 async gl factory). Never throws — any failure logs
 * console.info and yields a WebGLRenderer so the workshop always mounts.
 */
async function createWebGPURenderer(defaultProps: DefaultGLProps): Promise<R3FRenderer> {
  if (typeof navigator === 'undefined' || !('gpu' in navigator) || !navigator.gpu) {
    console.info(
      '[workshop] WebGPU requested but navigator.gpu is unavailable; falling back to WebGL.',
    );
    return createWebGLRenderer(defaultProps);
  }

  try {
    // Ask for the discrete GPU and read its limits so we request the *max*
    // available for the big buffers/storage bindings rather than the 256/128 MB
    // defaults — clamped down so we never exceed what the adapter grants.
    const adapter = await navigator.gpu.requestAdapter({ powerPreference: POWER_PREFERENCE });
    const requiredLimits: Record<string, number> = {};
    if (adapter) {
      const lim = adapter.limits;
      requiredLimits.maxBufferSize = Math.min(REQUESTED_MAX_BUFFER_SIZE, lim.maxBufferSize);
      requiredLimits.maxStorageBufferBindingSize = Math.min(
        REQUESTED_MAX_STORAGE_BUFFER_BINDING_SIZE,
        lim.maxStorageBufferBindingSize,
      );
    }

    // Import lazily so the WebGPU bundle is only pulled when the flag is on.
    // `three/webgpu` ships JS with no bundled .d.ts entry; the WebGPURenderer
    // type comes from @types/three, so we tie them together at the import site.
    const webgpu = (await import('three/webgpu')) as unknown as {
      WebGPURenderer: new (params?: {
        canvas?: HTMLCanvasElement | OffscreenCanvas;
        antialias?: boolean;
        powerPreference?: 'low-power' | 'high-performance';
        requiredLimits?: Record<string, number>;
      }) => R3FRenderer & { init: () => Promise<unknown> };
    };

    const renderer = new webgpu.WebGPURenderer({
      canvas: resolveCanvas(defaultProps.canvas),
      antialias: defaultProps.antialias ?? true,
      powerPreference: POWER_PREFERENCE,
      requiredLimits,
    });
    // Async device/adapter acquisition — must resolve before R3F renders.
    await renderer.init();
    console.info(
      '[workshop] WebGPU renderer initialized (powerPreference=high-performance, requiredLimits=' +
        JSON.stringify(requiredLimits) +
        ').',
    );
    return renderer;
  } catch (err) {
    console.info('[workshop] WebGPU init failed; falling back to WebGL.', err);
    return createWebGLRenderer(defaultProps);
  }
}

/**
 * The R3F `gl` prop factory for the workshop `<Canvas>`. Returns one of the two
 * factory shapes GLProps accepts, discriminated by preference: a **sync**
 * factory for webgl (no async mount hop for the default path), an **async**
 * factory for webgpu (device/adapter init is inherently async, with WebGL
 * fallback inside). Both are typed against fiber's own GLProps arms, so
 * `gl={makeWorkshopGL(pref)}` on <Canvas> needs no cast.
 */
export function makeWorkshopGL(pref: WorkshopRenderer): WorkshopGL {
  if (pref === 'webgpu') {
    const webgpuFactory: AsyncGLFactory = (defaultProps) => createWebGPURenderer(defaultProps);
    return webgpuFactory;
  }
  const webglFactory: SyncGLFactory = (defaultProps) => createWebGLRenderer(defaultProps);
  return webglFactory;
}
