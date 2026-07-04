/**
 * STUB — replaced by the cycle agent.
 * Contract: solveSystem() runs the steady-state cycle solve (single or cascade).
 * Pure function of (spec, props); must never throw for solvable specs — return
 * SystemResult with ok=false and error/warnings on failure.
 */
import type { SystemResult, SystemSpec } from '../types';
import type { PropsAPI } from '../props/api';

export function solveSystem(spec: SystemSpec, props: PropsAPI): SystemResult {
  void spec;
  void props;
  throw new Error('cycle module not implemented yet');
}
