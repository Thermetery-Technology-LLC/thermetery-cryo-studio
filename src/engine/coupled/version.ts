/**
 * Coupled solve-for-power engine version (D-V5-4). Stamped onto
 * ResultProvenance.coupledEngineVersion (present-IFF the coupled module produced the result) and
 * used by the validation ledger (caseRunner.currentProvenanceVersions/provenanceVersionBumped) to
 * regen-gate a coupled output change WITHOUT the version living in the frozen `engine` block.
 * Bump on any coupled-path serialized-result change (feasibility oracle, PIN_TOL, loop readout,
 * provenance contract) and regenerate the coupled goldens in the same commit.
 */
export const COUPLED_ENGINE_VERSION = 'coupled-0.6.1';
