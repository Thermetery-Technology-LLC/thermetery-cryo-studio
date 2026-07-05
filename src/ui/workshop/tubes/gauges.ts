/**
 * Soft-copper ACR tube gauge table (contract — see PLAN-v2 §3.1).
 * Strict SI: all dimensions in meters.
 *
 * PROVENANCE: hand-authored typical values for ASTM B280 soft (annealed)
 * refrigeration-service copper tube sold in coils, sized by outside diameter.
 * OD is exact (nominal ACR size = OD); wall thicknesses are the common
 * annealed-coil walls found in manufacturer catalogs (Mueller Streamline /
 * Cerro ACR coil tables, retrieved 2026): 0.030" (1/4), 0.032" (3/8, 1/2),
 * 0.035" (5/8, 3/4), 0.045" (7/8). Confidence: 'estimated' — typical catalog
 * values, not a specific datasheet. minBendRadius = 3.5·OD, a common
 * hand/lever-bender guideline for soft copper (also the fillet regime the
 * router's equivalent-length bend model is calibrated for, Le/D ≈ 12–16).
 */

export interface TubeGauge {
  /** Gauge id — the nominal ACR size string, e.g. '3/8'. Stored in TubeRoute.gaugeId. */
  id: string;
  /** Display label, e.g. '3/8″ ACR'. */
  label: string;
  /** Outside diameter, m. */
  od: number;
  /** Wall thickness, m. */
  wall: number;
  /** Minimum centerline bend radius, m (= 3.5·od). */
  minBendRadius: number;
}

const IN = 0.0254; // m per inch

function gauge(id: string, odIn: number, wallIn: number): TubeGauge {
  const od = odIn * IN;
  return {
    id,
    label: `${id}″ ACR`,
    od,
    wall: wallIn * IN,
    minBendRadius: 3.5 * od,
  };
}

/** Soft-copper ACR gauges, ascending OD. */
export const TUBE_GAUGES: readonly TubeGauge[] = [
  gauge('1/4', 1 / 4, 0.03), // od 6.35 mm, wall 0.762 mm
  gauge('3/8', 3 / 8, 0.032), // od 9.525 mm, wall 0.813 mm
  gauge('1/2', 1 / 2, 0.032), // od 12.70 mm, wall 0.813 mm
  gauge('5/8', 5 / 8, 0.035), // od 15.875 mm, wall 0.889 mm
  gauge('3/4', 3 / 4, 0.035), // od 19.05 mm, wall 0.889 mm
  gauge('7/8', 7 / 8, 0.045), // od 22.225 mm, wall 1.143 mm
];

/** Default gauge for newly seeded routes. */
export const DEFAULT_GAUGE_ID = '3/8';

/** Lookup by gauge id; undefined for unknown ids (loadDesign sanitization relies on this). */
export function gaugeById(id: string): TubeGauge | undefined {
  return TUBE_GAUGES.find((g) => g.id === id);
}

/** Refrigerant-side inner diameter, m (feeds LineSpec.innerDiameter = od − 2·wall). */
export function innerDiameter(g: TubeGauge): number {
  return g.od - 2 * g.wall;
}
