import { describe, expect, it } from 'vitest';
import { DEFAULT_GAUGE_ID, TUBE_GAUGES, gaugeById, innerDiameter } from './gauges';

describe('tube gauge catalog contract', () => {
  it('preserves the native-mirrored ids, dimensions, labels, and order', () => {
    expect(TUBE_GAUGES).toEqual([
      { id: '1/4', label: '1/4″ ACR', od: (1 / 4) * 0.0254, wall: 0.03 * 0.0254, minBendRadius: 3.5 * ((1 / 4) * 0.0254) },
      { id: '3/8', label: '3/8″ ACR', od: (3 / 8) * 0.0254, wall: 0.032 * 0.0254, minBendRadius: 3.5 * ((3 / 8) * 0.0254) },
      { id: '1/2', label: '1/2″ ACR', od: (1 / 2) * 0.0254, wall: 0.032 * 0.0254, minBendRadius: 3.5 * ((1 / 2) * 0.0254) },
      { id: '5/8', label: '5/8″ ACR', od: (5 / 8) * 0.0254, wall: 0.035 * 0.0254, minBendRadius: 3.5 * ((5 / 8) * 0.0254) },
      { id: '3/4', label: '3/4″ ACR', od: (3 / 4) * 0.0254, wall: 0.035 * 0.0254, minBendRadius: 3.5 * ((3 / 4) * 0.0254) },
      { id: '7/8', label: '7/8″ ACR', od: (7 / 8) * 0.0254, wall: 0.045 * 0.0254, minBendRadius: 3.5 * ((7 / 8) * 0.0254) },
    ]);
  });

  it('keeps lookup, default, and inner-diameter policy together', () => {
    expect(DEFAULT_GAUGE_ID).toBe('3/8');
    const selected = gaugeById(DEFAULT_GAUGE_ID);
    expect(selected).toBe(TUBE_GAUGES[1]);
    expect(innerDiameter(selected!)).toBe(selected!.od - 2 * selected!.wall);
    expect(gaugeById('unknown')).toBeUndefined();
  });
});
