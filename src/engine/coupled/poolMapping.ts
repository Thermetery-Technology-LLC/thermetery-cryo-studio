import type { FloodedPoolSpec, LoopResult } from '../types';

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
