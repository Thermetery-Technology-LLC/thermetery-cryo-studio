/**
 * Pure formatting/derivation helpers for the workshop HUD (PLAN-v2 §2.6, M4).
 * Kept dependency-free of React so they can be unit-tested directly
 * (vitest only picks up `src/**\/*.test.ts` — no jsdom/RTL in this repo).
 */
import type { LineDrops, SystemResult } from '../../../engine/types';
import { fmtDeltaP } from '../../units';

/** Same convention as ResultsView.stageLabels: cascade loops get named stages. */
export function stageLabels(result: SystemResult): string[] {
  if (result.loops.length === 2) return ['Low stage', 'High stage'];
  return result.loops.map((_, i) => (result.loops.length > 1 ? `Loop ${i + 1}` : 'Loop'));
}

/** The four ΔP roles of LineDrops (excludes the M11 `profiles` decoration). */
export type LineDropKey = 'suction' | 'discharge' | 'liquid' | 'twoPhase';

export interface LineDropChip {
  key: LineDropKey;
  label: string;
  value: string;
}

const LINE_DROP_ORDER: { key: LineDropKey; label: string }[] = [
  { key: 'suction', label: 'Suction ΔP' },
  { key: 'discharge', label: 'Discharge ΔP' },
  { key: 'liquid', label: 'Liquid ΔP' },
  { key: 'twoPhase', label: '2-phase ΔP' },
];

/** Only lines with a nonzero (finite) drop get a chip — matches v1 "no lines ⇒ no chip" behavior. */
export function lineDropChips(lineDrops: LineDrops | undefined): LineDropChip[] {
  if (!lineDrops) return [];
  const chips: LineDropChip[] = [];
  for (const { key, label } of LINE_DROP_ORDER) {
    const pa = lineDrops[key];
    if (Number.isFinite(pa) && pa > 0) {
      chips.push({ key, label, value: fmtDeltaP(pa) });
    }
  }
  return chips;
}

/** Total charge (kg) formatted for a KPI chip, or undefined when the loop reports none. */
export function chargeTotalLabel(charge: { total: number } | undefined): string | undefined {
  if (!charge || !Number.isFinite(charge.total)) return undefined;
  const kg = charge.total;
  return kg >= 1 ? `${kg.toFixed(2)} kg` : `${(kg * 1000).toFixed(0)} g`;
}
