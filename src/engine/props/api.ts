/**
 * Fluid property API contract. Implemented in src/engine/props/ on top of coolprop-wasm.
 * SI units only (Pa, K, J/kg, ...). This file is a contract — do not edit.
 */

export class PropsError extends Error {
  /** The failing call, e.g. PropsSI('H','P',101325,'Q',1,'R290'). */
  readonly call?: string;

  constructor(message: string, call?: string) {
    super(message);
    this.name = 'PropsError';
    this.call = call;
  }
}

export type FluidCategory = 'natural' | 'HC' | 'HFC' | 'HFO' | 'blend' | 'ULT';

export interface FluidInfo {
  /** CoolProp name, e.g. 'R290', 'R507A', 'R744'. */
  name: string;
  /** Human label, e.g. 'R-290 (propane)'. */
  label: string;
  category: FluidCategory;
  /** Rough guidance for UI, K. */
  typicalEvapMin?: number;
}

export interface SaturationDome {
  fluid: string;
  Tcrit: number; // K
  Pcrit: number; // Pa
  /** Monotonic pressure samples from low P to ~0.995·Pcrit. */
  P: number[]; // Pa
  /** Bubble-point temperature at each P, K. */
  Tbubble: number[];
  /** Dew-point temperature at each P, K. */
  Tdew: number[];
  /** Saturated liquid enthalpy (Q=0) at each P, J/kg. */
  hLiq: number[];
  /** Saturated vapor enthalpy (Q=1) at each P, J/kg. */
  hVap: number[];
}

export interface PropsAPI {
  /**
   * Raw PropsSI pass-through. Throws PropsError (with CoolProp's message) on invalid
   * input — must NEVER return NaN/Infinity silently.
   */
  props(output: string, n1: string, v1: number, n2: string, v2: number, fluid: string): number;

  /** Dew-point temperature at pressure (Q=1), K. */
  TdewAtP(fluid: string, P: number): number;
  /** Bubble-point temperature at pressure (Q=0), K. */
  TbubbleAtP(fluid: string, P: number): number;
  /** Dew pressure at temperature (Q=1), Pa. */
  PdewAtT(fluid: string, T: number): number;
  /** Bubble pressure at temperature (Q=0), Pa. */
  PbubbleAtT(fluid: string, T: number): number;

  Tcrit(fluid: string): number;
  Pcrit(fluid: string): number;
  /** Safe lower bounds for cycle iteration (≳ triple point / EOS limit). */
  Tmin(fluid: string): number;
  Pmin(fluid: string): number;

  /** Sampled two-phase dome for P-h diagrams. n defaults to ~60 points. Result should be cached. */
  saturationDome(fluid: string, n?: number): SaturationDome;

  /** Curated list of refrigerants known to work with this backend (validated in tests). */
  fluids(): FluidInfo[];
}

/**
 * Module entry (implemented in src/engine/props/index.ts):
 *   export async function getProps(): Promise<PropsAPI>  // singleton; loads WASM once
 * Must work both in the browser (Vite worker bundle) and under vitest (node).
 */
