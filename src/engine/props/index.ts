/**
 * STUB — replaced by the props agent.
 * Contract: getProps() returns a singleton PropsAPI backed by coolprop-wasm,
 * working in both browser (Vite) and node (vitest).
 */
import type { PropsAPI } from './api';

export async function getProps(): Promise<PropsAPI> {
  throw new Error('props module not implemented yet');
}
