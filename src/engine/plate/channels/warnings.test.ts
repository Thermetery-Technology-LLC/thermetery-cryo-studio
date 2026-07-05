/**
 * M7.4 — E1 channel-warning factories. Verifies code/severity per factory
 * (including both severity branches of dryoutRisk and flowMaldistribution),
 * that messages carry the formatted key numbers, and that E1_WARNING_CODES
 * has zero drift against the codes the factories actually emit.
 */
import { describe, expect, it } from 'vitest';
import {
  E1_WARNING_CODES,
  correlationRange,
  dryoutRisk,
  flowMaldistribution,
  kandlikarFflFallback,
  ledineggRisk,
  marchPressureFloor,
  outerNotConverged,
  propsTableClamp,
  resolutionLow,
  splitNotConverged,
  topologyBranched,
} from './warnings';

describe('E1_WARNING_CODES', () => {
  it('lists exactly the codes emitted by the factories below (no drift)', () => {
    const emitted = new Set<string>([
      dryoutRisk(0, 0.01, true, 0.5).code,
      dryoutRisk(0, 0.01, false, 0.5).code,
      ledineggRisk(0).code,
      flowMaldistribution(1.6).code,
      flowMaldistribution(2.5).code,
      splitNotConverged(0.01).code,
      outerNotConverged(1e-3, 12).code,
      marchPressureFloor(0).code,
      propsTableClamp('R290').code,
      correlationRange(3000, 1e-3).code,
      resolutionLow(2).code,
      topologyBranched(0).code,
      kandlikarFflFallback('R290').code,
    ]);
    const declared = new Set(Object.values(E1_WARNING_CODES));
    expect(emitted).toEqual(declared);
    // Exactly 11 distinct codes declared, one per factory (dryoutRisk shares one code
    // across both severities, flowMaldistribution shares one code across both severities).
    expect(declared.size).toBe(11);
  });
});

describe('dryoutRisk', () => {
  it('is "warning" when only the exit bin crossed (exitOnly=true)', () => {
    const w = dryoutRisk(3, 0.1234, true, 0.75);
    expect(w.code).toBe('DRYOUT_RISK');
    expect(w.severity).toBe('warning');
    expect(w.message).toContain('Channel 3');
    expect(w.message).toContain('0.1234');
    expect(w.message).toContain('0.75');
    expect(w.message).toContain('x_di = 0.95');
    expect(w.message.toLowerCase()).toContain('flagged, not predicted');
  });

  it('is "critical" when an interior bin crossed (exitOnly=false)', () => {
    const w = dryoutRisk(7, 0.0555, false, 0.2);
    expect(w.code).toBe('DRYOUT_RISK');
    expect(w.severity).toBe('critical');
    expect(w.message).toContain('Channel 7');
    expect(w.message).toContain('0.0555');
    expect(w.message).toContain('0.20');
    expect(w.message).toContain('x_di = 0.95');
    expect(w.message.toLowerCase()).toContain('flagged, not predicted');
  });

  it('handles a null onset position without throwing or producing NaN text', () => {
    const w = dryoutRisk(1, null, true, 0.3);
    expect(w.message).not.toContain('NaN');
    expect(w.message.toLowerCase()).toContain('unknown position');
  });
});

describe('ledineggRisk', () => {
  it('returns LEDINEGG_RISK / warning and mentions non-monotonic + multiple solutions', () => {
    const w = ledineggRisk(4);
    expect(w.code).toBe('LEDINEGG_RISK');
    expect(w.severity).toBe('warning');
    expect(w.message).toContain('Channel 4');
    expect(w.message.toLowerCase()).toContain('non-monotonic');
    expect(w.message.toLowerCase()).toContain('multiple flow distributions');
  });
});

describe('flowMaldistribution', () => {
  it('is "info" for ratio just above 1.5', () => {
    const w = flowMaldistribution(1.6);
    expect(w.code).toBe('FLOW_MALDISTRIBUTION');
    expect(w.severity).toBe('info');
    expect(w.message).toContain('1.60');
  });

  it('is "warning" for ratio above 2.0', () => {
    const w = flowMaldistribution(2.3);
    expect(w.code).toBe('FLOW_MALDISTRIBUTION');
    expect(w.severity).toBe('warning');
    expect(w.message).toContain('2.30');
  });

  it('boundary: exactly 2.0 is still "info" (severity requires > 2.0)', () => {
    const w = flowMaldistribution(2.0);
    expect(w.severity).toBe('info');
  });
});

describe('splitNotConverged', () => {
  it('returns CHANNEL_SPLIT_NOT_CONVERGED / warning with formatted spread', () => {
    const w = splitNotConverged(0.0345);
    expect(w.code).toBe('CHANNEL_SPLIT_NOT_CONVERGED');
    expect(w.severity).toBe('warning');
    expect(w.message).toContain('3.45%');
  });
});

describe('outerNotConverged', () => {
  it('returns CHANNEL_OUTER_NOT_CONVERGED / warning, mentions best-iterate fallback', () => {
    const w = outerNotConverged(0.0021, 12);
    expect(w.code).toBe('CHANNEL_OUTER_NOT_CONVERGED');
    expect(w.severity).toBe('warning');
    expect(w.message).toContain('12');
    expect(w.message.toLowerCase()).toContain('best-iterate fallback');
  });
});

describe('marchPressureFloor', () => {
  it('returns CHANNEL_MARCH_PRESSURE_FLOOR / critical', () => {
    const w = marchPressureFloor(2);
    expect(w.code).toBe('CHANNEL_MARCH_PRESSURE_FLOOR');
    expect(w.severity).toBe('critical');
    expect(w.message).toContain('Channel 2');
  });
});

describe('propsTableClamp', () => {
  it('returns PROPS_TABLE_CLAMP / info naming the fluid', () => {
    const w = propsTableClamp('R744');
    expect(w.code).toBe('PROPS_TABLE_CLAMP');
    expect(w.severity).toBe('info');
    expect(w.message).toContain('R744');
  });
});

describe('correlationRange', () => {
  it('returns CORRELATION_RANGE / info with formatted G (kg/m2s) and Dh (mm)', () => {
    const w = correlationRange(4200, 0.0015);
    expect(w.code).toBe('CORRELATION_RANGE');
    expect(w.severity).toBe('info');
    expect(w.message).toContain('4200.0');
    expect(w.message).toContain('1.50 mm');
    expect(w.message).toContain('Gungor');
  });
});

describe('resolutionLow', () => {
  it('returns CHANNEL_RESOLUTION_LOW / warning with the voxel count', () => {
    const w = resolutionLow(1);
    expect(w.code).toBe('CHANNEL_RESOLUTION_LOW');
    expect(w.severity).toBe('warning');
    expect(w.message).toContain('1 voxel(s)');
  });
});

describe('topologyBranched', () => {
  it('returns CHANNEL_TOPOLOGY_BRANCHED / info naming the channel and equal split', () => {
    const w = topologyBranched(5);
    expect(w.code).toBe('CHANNEL_TOPOLOGY_BRANCHED');
    expect(w.severity).toBe('info');
    expect(w.message).toContain('Channel 5');
    expect(w.message.toLowerCase()).toContain('equal flow split');
  });
});

describe('kandlikarFflFallback', () => {
  it('returns KANDLIKAR_FFL_FALLBACK / info naming the fluid', () => {
    const w = kandlikarFflFallback('R507A');
    expect(w.code).toBe('KANDLIKAR_FFL_FALLBACK');
    expect(w.severity).toBe('info');
    expect(w.message).toContain('R507A');
  });
});
