/**
 * Workshop renderer preference + R3F gl factory (PLAN-v2 §2.7,
 * docs/research/gpu-strategy.md Lane A).
 *
 * v2 ships **WebGL-first**. `workshopRenderer` ('webgl' | 'webgpu', default
 * 'webgl') is read from the `?renderer=` URL param and persisted in
 * localStorage; WorkshopView asks this module for the R3F `gl` prop. On the
 * webgpu path we build a `three/webgpu` WebGPURenderer via R3F v9's async gl
 * factory (a `(defaultProps) => Promise<Renderer>` — see the R3F GLProps type),
 * requesting a high-performance adapter with elevated buffer/storage limits, and
 * **fall back to WebGL** if `navigator.gpu` is absent or init throws (logged
 * with console.info, never a throw into React).
 *
 * This is intentionally the *only* renderer-selection logic; the materials
 * factory (materials/index.ts) is the separate shader seam. Both must exist for
 * the eventual TSL migration, but they are independent concerns.
 */
import { WebGLRenderer, type WebGLRendererParameters } from 'three';
import type { GLProps } from '@react-three/fiber';

/**
 * The props R3F v9 passes to a `gl` factory: the default WebGL renderer params
 * with the mounted canvas attached. R3F exports this shape internally as
 * `DefaultGLProps` but does not re-export it from the package root, so we mirror
 * a structurally-compatible subset here — we only read `canvas` and `antialias`.
 * The public `makeWorkshopGL` return is annotated as R3F's exported `GLProps`,
 * so the exact param nominal identity here is internal only.
 */
type DefaultGLProps = Omit<WebGLRendererParameters, 'canvas'> & {
  canvas: HTMLCanvasElement;
};

/**
 * The minimal renderer shape R3F requires (its `Renderer` interface). Both
 * WebGLRenderer and three/webgpu's WebGPURenderer satisfy it structurally; we
 * name it so the async factory's return type matches R3F's `GLProps` exactly.
 */
interface R3FRenderer {
  render: (...args: never[]) => unknown;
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
  const params: WebGLRendererParameters = {
    ...defaultProps,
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
      canvas: defaultProps.canvas as HTMLCanvasElement,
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
 * The R3F `gl` prop factory for the workshop `<Canvas>`. Always an async factory
 * (a single `(defaultProps) => Promise<Renderer>` — the shape R3F's GLProps
 * union accepts) so the webgl and webgpu branches share one type: webgl resolves
 * immediately to a WebGLRenderer, webgpu resolves to a WebGPURenderer or its
 * WebGL fallback. Assigning `gl={makeWorkshopGL(pref)}` on <Canvas> typechecks
 * against GLProps.
 */
export function makeWorkshopGL(pref: WorkshopRenderer): GLProps {
  const factory: (defaultProps: DefaultGLProps) => Promise<R3FRenderer> =
    pref === 'webgpu'
      ? (defaultProps) => createWebGPURenderer(defaultProps)
      : (defaultProps) => Promise.resolve(createWebGLRenderer(defaultProps));
  // R3F's GLProps async-factory arm uses its own internal DefaultGLProps (an
  // OffscreenCanvas variant we don't touch — web always hands an
  // HTMLCanvasElement). Cast at this one boundary; the factory body only reads
  // `canvas`/`antialias`, both present on either canvas type.
  return factory as unknown as GLProps;
}
