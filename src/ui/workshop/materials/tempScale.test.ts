import { describe, it, expect } from 'vitest';
import {
  colormap,
  normalizeTemp,
  tempToRGB,
  rgbToHex,
  NEUTRAL_GRAY,
  type RGB,
} from './tempScale';
import { tempColor } from '../../platelab/geometry';

describe('colormap', () => {
  it('anchors the four color stops', () => {
    expect(colormap(0)).toEqual([0, 0, 1]); // blue
    expect(colormap(1 / 3)).toEqual([0, 1, 1]); // cyan
    expect(colormap(2 / 3)).toEqual([1, 1, 0]); // yellow
    expect(colormap(1)).toEqual([1, 0, 0]); // red
  });

  it('clamps out-of-range input to the endpoints', () => {
    expect(colormap(-5)).toEqual([0, 0, 1]);
    expect(colormap(5)).toEqual([1, 0, 0]);
  });

  it('returns neutral gray for non-finite input', () => {
    expect(colormap(NaN)).toEqual(NEUTRAL_GRAY);
    expect(colormap(Infinity)).toEqual(NEUTRAL_GRAY);
  });

  it('is byte-identical to the plate-lab colormap across the ramp', () => {
    // The seam requirement: workshop paint and cold-plate voxel paint share one
    // ramp. Sample densely including the two segment boundaries.
    for (let i = 0; i <= 100; i++) {
      const t = i / 100;
      expect(colormap(t)).toEqual(tempColor(t));
    }
    // and outside [0,1] / non-finite
    expect(colormap(-0.2)).toEqual(tempColor(-0.2));
    expect(colormap(1.3)).toEqual(tempColor(1.3));
    expect(colormap(NaN)).toEqual(tempColor(NaN));
  });
});

describe('normalizeTemp', () => {
  it('linearly maps a valid range to [0,1]', () => {
    expect(normalizeTemp(250, 250, 350)).toBe(0);
    expect(normalizeTemp(300, 250, 350)).toBe(0.5);
    expect(normalizeTemp(350, 250, 350)).toBe(1);
  });

  it('clamps values outside the range', () => {
    expect(normalizeTemp(200, 250, 350)).toBe(0);
    expect(normalizeTemp(400, 250, 350)).toBe(1);
  });

  it('maps everything to the midpoint for a degenerate/inverted range', () => {
    expect(normalizeTemp(300, 300, 300)).toBe(0.5);
    expect(normalizeTemp(300, 350, 250)).toBe(0.5);
    expect(normalizeTemp(300, Number.NaN, 350)).toBe(0.5);
  });

  it('keeps a non-finite temperature non-finite', () => {
    expect(Number.isNaN(normalizeTemp(NaN, 250, 350))).toBe(true);
  });
});

describe('tempToRGB', () => {
  it('composes normalize + colormap', () => {
    expect(tempToRGB(250, 250, 350)).toEqual([0, 0, 1]);
    expect(tempToRGB(350, 250, 350)).toEqual([1, 0, 0]);
  });

  it('falls back to gray for a non-finite temperature', () => {
    expect(tempToRGB(NaN, 250, 350)).toEqual(NEUTRAL_GRAY);
  });
});

describe('rgbToHex', () => {
  it('packs pure channels', () => {
    expect(rgbToHex([1, 0, 0])).toBe(0xff0000);
    expect(rgbToHex([0, 1, 0])).toBe(0x00ff00);
    expect(rgbToHex([0, 0, 1])).toBe(0x0000ff);
    expect(rgbToHex([1, 1, 1])).toBe(0xffffff);
    expect(rgbToHex([0, 0, 0])).toBe(0x000000);
  });

  it('clamps and rounds, tolerating non-finite channels', () => {
    expect(rgbToHex([2, -1, 0.5])).toBe(0xff0080);
    const withNaN: RGB = [NaN, 1, 0];
    expect(rgbToHex(withNaN)).toBe(0x00ff00);
  });
});
