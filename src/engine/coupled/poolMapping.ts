import type { FloodedPoolSpec, LoopResult, PlateSimInput } from '../types';

/**
 * Map a solved cold loop to the flooded-pool input used by coupled execution.
 *
 * This is deliberately dependency-light: no solver, properties, or saturation-table imports. That
 * keeps the optional-field contract directly testable without constructing a CoolProp-backed engine.
 */
export function floodedFromLoop(loop: LoopResult, commandedChargeKg: number | undefined): FloodedPoolSpec {
  const flooded: FloodedPoolSpec = { refrigerant: loop.refrigerant, pressure: loop.Pe };
  if (commandedChargeKg !== undefined && commandedChargeKg > 0 && loop.charge) {
    const externalInventoryKg = loop.charge.items
      .filter((item) => item.segment !== 'evaporator')
      .reduce((sum, item) => sum + item.mass, 0);
    flooded.chargeInverse = {
      commandedKg: commandedChargeKg,
      externalInventoryKg,
      mdotTotal: loop.massFlow,
    };
  }
  return flooded;
}

/**
 * E12 (D-E12-3): re-attach the user's jet block to a cycle-derived pool spec.
 *
 * The jet block is USER configuration, not cycle-derived. `floodedFromLoop` REBUILDS the pool
 * source from the solved cold loop (refrigerant + Pe + charge inverse), so a coupled run would
 * otherwise silently DROP a jet the user asked for — while the plate-local controller kept it.
 * Applied at every point a cycle-derived spec becomes a candidate's spec, so the two controllers
 * see the same feature set and the composition invariant holds on both.
 *
 * Returns the spec to use: `flooded` untouched when there is nothing to carry, so a jet-less
 * coupled run is byte-identical to the pre-E12 path. Native twin: cryo::coupled::carryJetSpec
 * (coupled.cpp), which mutates in place because its candidate spec is an lvalue; here the
 * candidate is built by spread, so returning a new object is the same operation.
 */
export function carryJetSpec(flooded: FloodedPoolSpec, input: PlateSimInput): FloodedPoolSpec;
export function carryJetSpec(
  flooded: FloodedPoolSpec | undefined,
  input: PlateSimInput,
): FloodedPoolSpec | undefined;
export function carryJetSpec(
  flooded: FloodedPoolSpec | undefined,
  input: PlateSimInput,
): FloodedPoolSpec | undefined {
  if (flooded === undefined || input.flooded?.jet === undefined) return flooded;
  return { ...flooded, jet: input.flooded.jet };
}
