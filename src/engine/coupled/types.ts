import type { FloodedPoolSpec, PlateSimInput, SatTable, SystemResult, SystemSpec } from '../types';

/** Arguments for the coupled run. solveFor present selects the two-stage solve; absent selects
 * the coupled-forward route. */
export interface CoupledPlateArgs {
  /** A floodedPool PlateSimInput. input.flooded is a seed and is overridden per candidate from
   * the re-solved cycle's cold loop. */
  input: PlateSimInput;
  /** The compiled cycle spec. loops[0].evaporator is overridden per candidate. */
  cycleSpec: SystemSpec;
  /** Commanded system charge, kg. Absent leaves chargeInverse absent. */
  commandedChargeKg?: number;
}

export interface RunCache {
  cycleAt(Qtotal: number): SystemResult;
  table(flooded: FloodedPoolSpec): SatTable | null;
}
