import { afterEach, expect, it, vi } from 'vitest';
const props = vi.hoisted(() => ({ getProps: vi.fn() }));
vi.mock('../props', () => props);

afterEach(() => { vi.unstubAllGlobals(); vi.resetModules(); props.getProps.mockReset(); });

it.each(['runPlate', 'runCoupledPlate'])('E16 %s refuses before properties or uniform preparation', async (kind) => {
  const worker = { onmessage: null as unknown as (ev: { data: unknown }) => Promise<void>,
    postMessage: vi.fn() };
  vi.stubGlobal('self', worker);
  await import('./engine.worker');
  await worker.onmessage({ data: { id: 7, kind, input: {
    discretization: { version: 1, mode: 'adaptive' },
  } } });
  expect(props.getProps).not.toHaveBeenCalled();
  expect(worker.postMessage).toHaveBeenCalledWith(expect.objectContaining({
    id: 7, kind: 'error', message: expect.stringContaining('native-only'),
  }), []);
});
