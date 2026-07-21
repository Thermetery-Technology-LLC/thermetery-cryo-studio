/**
 * Coupled solve-for-power engine version (D-V5-4). Stamped onto
 * ResultProvenance.coupledEngineVersion (present-IFF the coupled module produced the result) and
 * used by the validation ledger (caseRunner.currentProvenanceVersions/provenanceVersionBumped) to
 * regen-gate a coupled numeric change WITHOUT the version living in the frozen `engine` block.
 * Bump on any coupled-path numeric change (feasibility oracle, PIN_TOL, loop readout) and
 * regenerate the coupled goldens in the same commit. Native twin: cryo::coupled::COUPLED_ENGINE_VERSION.
 */
export const COUPLED_ENGINE_VERSION = 'coupled-0.5.0';
