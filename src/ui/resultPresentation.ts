/**
 * Pure presentation selectors shared by Results and the Workshop HUD.
 *
 * This module chooses labels, warning provenance and semantic color roles. It
 * deliberately returns no React classes so each renderer remains responsible
 * for mapping roles onto its own visual system.
 */
import type { LoopResult, SimWarning, SystemResult } from '../engine/types';

export type ResultTone = 'default' | 'muted' | 'ok' | 'warning' | 'critical';

export interface TaggedWarning extends SimWarning {
  source: string;
}

export function stageLabels(result: SystemResult): string[] {
  if (result.loops.length === 2) return ['Low stage', 'High stage'];
  return result.loops.map((_, i) => (result.loops.length > 1 ? `Loop ${i + 1}` : 'Loop'));
}

const sameWarning = (a: SimWarning, b: SimWarning): boolean =>
  a.code === b.code && a.severity === b.severity && a.message === b.message;

/**
 * Return each logical warning exactly once with its most useful source label.
 *
 * buildSystemResult() copies every loop warning into result.warnings with a
 * `Loop '<id>': ` prefix. Remove those generated copies as an exact multiset,
 * leaving true system warnings in their original order, then append the loop
 * originals with stage/refrigerant provenance.
 */
export function collectDisplayWarnings(result: SystemResult): TaggedWarning[] {
  const pendingAggregates: SimWarning[] = [];
  for (const loop of result.loops) {
    for (const warning of loop.warnings) {
      pendingAggregates.push({
        ...warning,
        message: `Loop '${loop.loopId}': ${warning.message}`,
      });
    }
  }

  const tagged: TaggedWarning[] = [];
  for (const warning of result.warnings) {
    const aggregateIndex = pendingAggregates.findIndex((candidate) =>
      sameWarning(candidate, warning),
    );
    if (aggregateIndex >= 0) {
      pendingAggregates.splice(aggregateIndex, 1);
    } else {
      tagged.push({ ...warning, source: 'System' });
    }
  }

  const labels = stageLabels(result);
  result.loops.forEach((loop, i) => {
    for (const warning of loop.warnings) {
      tagged.push({
        ...warning,
        source: `${labels[i] ?? loop.loopId} (${loop.refrigerant})`,
      });
    }
  });
  return tagged;
}

/** Use the engine-owned warning classification instead of repeating temperature limits. */
export function dischargeTone(loop: LoopResult): ResultTone {
  let tone: ResultTone = 'default';
  for (const warning of loop.warnings) {
    if (warning.code !== 'HIGH_DISCHARGE_TEMP') continue;
    if (warning.severity === 'critical') return 'critical';
    if (warning.severity === 'warning') tone = 'warning';
  }
  return tone;
}

/** Sum shaft power, but never present a plausible partial total for corrupt data. */
export function totalCompressorPower(result: SystemResult): number {
  let total = 0;
  for (const loop of result.loops) {
    if (!Number.isFinite(loop.Wcomp)) return Number.NaN;
    total += loop.Wcomp;
    if (!Number.isFinite(total)) return Number.NaN;
  }
  return total;
}

/** Results-only diagnostic policy; the cycle engine does not own these display bands. */
export function closureTone(closurePct: number): ResultTone {
  if (!Number.isFinite(closurePct)) return 'muted';
  const pctAbs = Math.abs(closurePct);
  if (pctAbs <= 0.5) return 'ok';
  if (pctAbs <= 2) return 'warning';
  return 'critical';
}
