/** Pure HeatSourceRect canonicalization shared by UI transitions and store writes. */
import type { HeatSourceRect } from '../../engine/types';

/** Clone one source while enforcing the canonical-absent optional-field rule. */
export function canonicalHeatSource(source: HeatSourceRect): HeatSourceRect {
  const canonical = { ...source };
  if (canonical.label === undefined) delete canonical.label;
  if (canonical.contactResistance === undefined) delete canonical.contactResistance;
  if (canonical.tec === undefined) delete canonical.tec; // E7γ: canonical-absent optional (presence rule)
  // E8β (D-E8-3): split TIMs are canonical-absent-at-undefined too (the UI clears via undefined).
  if (canonical.tim1R === undefined) delete canonical.tim1R;
  if (canonical.tim2R === undefined) delete canonical.tim2R;
  return canonical;
}

export function canonicalHeatSources(sources: readonly HeatSourceRect[]): HeatSourceRect[] {
  return sources.map(canonicalHeatSource);
}
