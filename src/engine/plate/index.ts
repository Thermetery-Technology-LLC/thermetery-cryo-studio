/**
 * Public cold-plate solver surface.
 *
 * Mode dispatch, result construction, and solve-for orchestration live in focused modules; this
 * barrel preserves the historical import surface for callers.
 */
export { assertNever, runPlateSimForward } from './forward';
export {
  SOLVEFOR_CHF_RESOLUTION_REL,
  SOLVEFOR_DEFAULT_HI_W,
  SOLVEFOR_INTERVAL_ABS_W,
  SOLVEFOR_INTERVAL_REL,
  SOLVEFOR_MAX_BISECTIONS,
  SOLVEFOR_POWER_CAP_W,
  measureJunction,
  runPlateSim,
  withDesignatedPower,
} from './solveFor';
export { measureBurnout, poolBurnoutKind } from './burnout';
export type { ForwardPlateDiagnostics } from './burnout';

export { loadFaceRotation, parseSTL, rotateMesh90, scaleMesh, splitComponents, translateMesh } from './stl';
export type { RotAxis } from './stl';
export { generateBathPot, generateSamplePlate, generateSamplePlateDetached, generateThreadripperPlate } from './sample';
export { loadPresets } from './presets';

