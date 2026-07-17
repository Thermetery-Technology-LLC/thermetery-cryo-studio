/**
 * E8/α — single home for the meshed-IHS (D-E8-1..4) SimWarning codes and message factories (same
 * pattern as ../bath/warnings.ts and ../tec/warnings.ts: the engine calls these instead of building
 * SimWarning literals inline).
 *
 * Parity contract (corrected — review engine MINOR-2): the cross-engine gates compare the code
 * MULTISET only; messages are NEVER parity-gated. The native emission sites (simulate.cpp) use
 * their own shorter diagnostics carrying the same label context — NOT byte copies of these
 * strings. These web messages ARE byte-frozen wherever a golden fixture serializes them (none in
 * α — the E8 goldens are warning-free), so rewording one on a goldened path needs an
 * engine-version bump like any numeric change (CLAUDE.md).
 *
 * Cardinalities (D-E8-2/3), the cross-engine multiset the gate reads:
 *   IHS_WETTED_MODE_UNSUPPORTED  critical  once per solve      (mode refusal)
 *   IHS_PARTIAL_OVERLAP          critical  once per offending source (solve refuses)
 *   IHS_TIM_SPLIT_IGNORED        warning   once per offending source
 *   IHS_THIN_GRID                warning   once per solve
 *
 * Every code is registered with its severities in native/libs/core/src/warnings_registry.cpp.
 */
import type { SimWarning } from '../../types';

/** Every warning code the meshed-IHS path can emit — kept in exact sync with the native registry. */
export const IHS_WARNING_CODES = {
  IHS_WETTED_MODE_UNSUPPORTED: 'IHS_WETTED_MODE_UNSUPPORTED',
  IHS_PARTIAL_OVERLAP: 'IHS_PARTIAL_OVERLAP',
  IHS_TIM_SPLIT_IGNORED: 'IHS_TIM_SPLIT_IGNORED',
  IHS_THIN_GRID: 'IHS_THIN_GRID',
} as const;

/**
 * D-E8-2: an `ihsBlock` was set with a wetted mode that wets the plate's exterior base
 * (allExceptBase / floodedPool). The downward grid extension would wet the slab flanks and the
 * exposed plate underside — neither physical nor memo-validated — so the solve refuses. Only
 * internalChannels and the interior-cavity bath modes are supported in v1. Once per solve.
 */
export function ihsWettedModeUnsupported(mode: string): SimWarning {
  return {
    code: IHS_WARNING_CODES.IHS_WETTED_MODE_UNSUPPORTED,
    severity: 'critical',
    message:
      `IHS block is only supported with the internalChannels or bath wetted modes (they do not wet ` +
      `the plate's exterior base) — mode "${mode}" would wet the slab flanks; the solve is refused.`,
  };
}

/**
 * D-E8-2: a heat source straddles the IHS slab footprint edge (neither fully inside nor fully
 * outside). On-slab loads land on the slab underside and off-slab loads on the plate base; a
 * partial overlap has no well-defined landing, so the solve refuses. Once per offending source.
 */
export function ihsPartialOverlap(label: string | undefined): SimWarning {
  return {
    code: IHS_WARNING_CODES.IHS_PARTIAL_OVERLAP,
    severity: 'critical',
    message:
      `Heat source "${label ?? 'unnamed'}" partially overlaps the IHS slab footprint — every source ` +
      `must lie fully inside or fully outside it; the solve is refused.`,
  };
}

/**
 * D-E8-2 voxel-resolution refinement (review engine MINOR-1): the source is fully inside the slab
 * in continuous geometry, but at THIS voxel size its eps-inclusive load landing includes a column
 * the eps-exclusive slab fill leaves empty (an edge-flush source whose shared edge sits on a
 * column center) — part of the flux would land on the lifted plate base, not the slab underside.
 * Same code and cardinality as the continuous check (once per offending source; solve refuses).
 */
export function ihsPartialOverlapVoxel(label: string | undefined): SimWarning {
  return {
    code: IHS_WARNING_CODES.IHS_PARTIAL_OVERLAP,
    severity: 'critical',
    message:
      `Heat source "${label ?? 'unnamed'}" is edge-flush with the IHS slab footprint at this voxel ` +
      `size — a boundary voxel column would load the plate base instead of the slab underside; ` +
      `nudge the source or the slab by half a voxel. The solve is refused.`,
  };
}

/**
 * D-E8-3: the split TIMs (tim1R/tim2R) and the lumped contactResistance never mix on one source.
 * Fires when tim splits are set without an active slab or on an off-slab source, or when
 * contactResistance is set on an on-slab source — the offending value(s) are ignored. Once per
 * offending source (the multiset is the cross-engine gate).
 */
export function ihsTimSplitIgnored(label: string | undefined): SimWarning {
  return {
    code: IHS_WARNING_CODES.IHS_TIM_SPLIT_IGNORED,
    severity: 'warning',
    message:
      `Heat source "${label ?? 'unnamed'}": the meshed split TIMs (tim1R/tim2R) apply only to a ` +
      `source fully inside an active IHS slab, and the lumped contactResistance only off-slab — the ` +
      `value that does not match this source's placement was ignored.`,
  };
}

/**
 * D-E8-2: the slab resolves to fewer than 2 voxel layers at this voxel size (ceil(t/dx) < 2), so
 * the through-thickness conduction is under-resolved. Non-refusing — the solve runs. Once per solve.
 */
export function ihsThinGrid(layers: number): SimWarning {
  return {
    code: IHS_WARNING_CODES.IHS_THIN_GRID,
    severity: 'warning',
    message:
      `IHS slab is only ${layers} voxel layer(s) thick at this voxel size — the through-thickness ` +
      `conduction is under-resolved; use a finer voxel size or a thicker slab for a reliable spread.`,
  };
}
