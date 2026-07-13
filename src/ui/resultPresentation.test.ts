import { describe, expect, it } from 'vitest';
import type { LoopResult, SimWarning, SystemResult } from '../engine/types';
import {
  closureTone,
  collectDisplayWarnings,
  dischargeTone,
  stageLabels,
  totalCompressorPower,
} from './resultPresentation';

function makeLoop(id: string, warnings: SimWarning[] = [], Wcomp = 300): LoopResult {
  return {
    loopId: id,
    refrigerant: 'R290',
    Pe: 5e5,
    Pc: 12e5,
    Te: 250,
    Tc: 310,
    massFlow: 0.02,
    Qevap: 1000,
    Qcond: 1300,
    Wcomp,
    COP: 3.3,
    pressureRatio: 2.4,
    dischargeT: 500,
    suctionSuperheat: 5,
    subcooling: 2,
    statePoints: [],
    warnings,
  };
}

function makeResult(loops: LoopResult[], warnings: SimWarning[] = []): SystemResult {
  return {
    ok: true,
    loops,
    netCapacity: 1000,
    systemCOP: 3.3,
    iterations: 10,
    residual: 1e-8,
    warnings,
  };
}

describe('stageLabels', () => {
  it('covers single, cascade and defensive multi-loop labels', () => {
    expect(stageLabels(makeResult([makeLoop('a')]))).toEqual(['Loop']);
    expect(stageLabels(makeResult([makeLoop('a'), makeLoop('b')]))).toEqual([
      'Low stage',
      'High stage',
    ]);
    expect(stageLabels(makeResult([makeLoop('a'), makeLoop('b'), makeLoop('c')]))).toEqual([
      'Loop 1',
      'Loop 2',
      'Loop 3',
    ]);
  });
});

describe('collectDisplayWarnings', () => {
  const loopWarning: SimWarning = {
    code: 'CAPTUBE_APPROX',
    severity: 'info',
    message: 'Capillary approximation',
  };

  it('removes report-generated loop aggregates but preserves real system warnings', () => {
    const systemWarning: SimWarning = {
      code: 'LOOSE_CONVERGENCE',
      severity: 'warning',
      message: 'Approximate result',
    };
    const ambientWarning: SimWarning = {
      code: 'FROST_RISK',
      severity: 'warning',
      message: "Loop 'L': exposed surface is below dew point",
    };
    const result = makeResult([makeLoop('L', [loopWarning])], [
      systemWarning,
      { ...loopWarning, message: "Loop 'L': Capillary approximation" },
      ambientWarning,
    ]);

    expect(collectDisplayWarnings(result)).toEqual([
      { ...systemWarning, source: 'System' },
      { ...ambientWarning, source: 'System' },
      { ...loopWarning, source: 'Loop (R290)' },
    ]);
  });

  it('deaggregates as an exact multiset and preserves duplicate loop warnings', () => {
    const result = makeResult([makeLoop('L', [loopWarning, loopWarning])], [
      { ...loopWarning, message: "Loop 'L': Capillary approximation" },
      { ...loopWarning, message: "Loop 'L': Capillary approximation" },
    ]);
    const displayed = collectDisplayWarnings(result);
    expect(displayed).toHaveLength(2);
    expect(displayed.every((w) => w.source === 'Loop (R290)')).toBe(true);
  });

  it('does not remove a same-code system warning whose message differs', () => {
    const systemVariant = { ...loopWarning, message: 'System-level capillary advisory' };
    const result = makeResult([makeLoop('L', [loopWarning])], [
      systemVariant,
      { ...loopWarning, message: "Loop 'L': Capillary approximation" },
    ]);
    expect(collectDisplayWarnings(result)[0]).toEqual({ ...systemVariant, source: 'System' });
  });
});

describe('semantic tones and totals', () => {
  it('derives discharge tone from warning severity, not temperature', () => {
    expect(dischargeTone(makeLoop('L'))).toBe('default');
    expect(
      dischargeTone(
        makeLoop('L', [
          { code: 'HIGH_DISCHARGE_TEMP', severity: 'warning', message: 'hot' },
        ]),
      ),
    ).toBe('warning');
    expect(
      dischargeTone(
        makeLoop('L', [
          { code: 'HIGH_DISCHARGE_TEMP', severity: 'critical', message: 'very hot' },
        ]),
      ),
    ).toBe('critical');
  });

  it('chooses the highest discharge severity when malformed input has duplicates', () => {
    expect(
      dischargeTone(
        makeLoop('L', [
          { code: 'HIGH_DISCHARGE_TEMP', severity: 'warning', message: 'hot' },
          { code: 'HIGH_DISCHARGE_TEMP', severity: 'critical', message: 'very hot' },
        ]),
      ),
    ).toBe('critical');
  });

  it('sums finite compressor power and fails closed on non-finite input or overflow', () => {
    expect(totalCompressorPower(makeResult([makeLoop('a', [], 300), makeLoop('b', [], 400)]))).toBe(
      700,
    );
    expect(
      Number.isNaN(totalCompressorPower(makeResult([makeLoop('a'), makeLoop('b', [], NaN)]))),
    ).toBe(true);
    expect(
      Number.isNaN(
        totalCompressorPower(
          makeResult([
            makeLoop('a', [], Number.MAX_VALUE),
            makeLoop('b', [], Number.MAX_VALUE),
          ]),
        ),
      ),
    ).toBe(true);
  });

  it('pins closure tone boundaries', () => {
    expect(closureTone(Number.NaN)).toBe('muted');
    expect(closureTone(-0.5)).toBe('ok');
    expect(closureTone(0.500_001)).toBe('warning');
    expect(closureTone(-2)).toBe('warning');
    expect(closureTone(2.000_001)).toBe('critical');
  });
});
