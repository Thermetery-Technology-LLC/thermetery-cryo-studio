/** Pure HeatSourceRect canonicalization shared by UI transitions and store writes. */
import type { HeatSourceRect } from '../../engine/types';

/** Clone one source while enforcing the canonical-absent optional-field rule. */
export function canonicalHeatSource(source: HeatSourceRect): HeatSourceRect {
  const canonical = { ...source };
  if (canonical.label === undefined) delete canonical.label;
  if (canonical.contactResistance === undefined) delete canonical.contactResistance;
  return canonical;
}

export function canonicalHeatSources(sources: readonly HeatSourceRect[]): HeatSourceRect[] {
  return sources.map(canonicalHeatSource);
}
