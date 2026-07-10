/**
 * E4/P3 M2 — level-from-charge inverse unit tests: free-volume profile
 * arithmetic on hand-built solid masks, partial-layer proration, the local
 * Zivi copy vs hand calculation (and vs the cycle original it duplicates),
 * the pinned characteristic quality, bisection round-trips, and the pinned
 * insufficient/overcharged edges with byte-pinned warning messages.
 */
import { describe, expect, it } from 'vitest';
import { ziviVoidFraction as cycleZivi } from '../../cycle/lineLoss';
import {
  buildFreeVolumeProfile,
  characteristicQuality,
  freeVolumeBelow,
  mixtureDensity,
  solveLevelFromCharge,
  ziviVoidFraction,
  X_CHAR_FACTOR,
  X_CHAR_MAX,
  type FreeVolumeProfile,
} from './level';
import {
  floodedChargeInsufficient,
  floodedLevelNotConverged,
  floodedOvercharged,
  floodedVolumeMismatch,
} from './warnings';

/**
 * Hand-built 2×2×3 mask: layer 0 has 2 solid cells, layer 1 has 1, layer 2
 * has 4 (fully solid). With dx = 1e-3 (cell volume 1e-9 m³) the free volumes
 * are V_0 = 2e-9, V_1 = 3e-9, V_2 = 0; total 5e-9 m³.
 */
function handGrid(): { nx: number; ny: number; dx: number; solid: Uint8Array } {
  const solid = new Uint8Array(12);
  solid[0] = 1; // layer 0: cells 0..3
  solid[1] = 1;
  solid[5] = 1; // layer 1: cells 4..7
  solid[8] = 1; // layer 2: cells 8..11 all solid
  solid[9] = 1;
  solid[10] = 1;
  solid[11] = 1;
  return { nx: 2, ny: 2, dx: 1e-3, solid };
}

function handProfile(): FreeVolumeProfile {
  return buildFreeVolumeProfile(handGrid(), 0, 2);
}

describe('buildFreeVolumeProfile — bbox-minus-solid layer arithmetic', () => {
  it('counts per-layer free volume V_k = (nx·ny − solidCount_k)·dx³ over the solid z-extent', () => {
    const p = handProfile();
    expect(p.kminSolid).toBe(0);
    expect(p.kmaxSolid).toBe(2);
    expect(p.dx).toBe(1e-3);
    expect(p.layerFreeVolume).toHaveLength(3);
    expect(p.layerFreeVolume[0]).toBeCloseTo(2e-9, 18);
    expect(p.layerFreeVolume[1]).toBeCloseTo(3e-9, 18);
    expect(p.layerFreeVolume[2]).toBe(0);
    expect(p.totalFreeVolume).toBeCloseTo(5e-9, 18);
  });

  it('respects a kminSolid offset (layers below the solid extent are excluded)', () => {
    // Same mask but treat only layers 1..2 as the solid extent.
    const p = buildFreeVolumeProfile(handGrid(), 1, 2);
    expect(p.layerFreeVolume).toHaveLength(2);
    expect(p.layerFreeVolume[0]).toBeCloseTo(3e-9, 18);
    expect(p.layerFreeVolume[1]).toBe(0);
    expect(p.totalFreeVolume).toBeCloseTo(3e-9, 18);
  });
});

describe('freeVolumeBelow — partial-layer proration', () => {
  const p = handProfile();

  it('is 0 at L = 0 and the total at L = 1', () => {
    expect(freeVolumeBelow(p, 0)).toBe(0);
    expect(freeVolumeBelow(p, 1)).toBeCloseTo(5e-9, 18);
  });

  it('full layers sum exactly at layer boundaries', () => {
    expect(freeVolumeBelow(p, 1 / 3)).toBeCloseTo(2e-9, 18);
    expect(freeVolumeBelow(p, 2 / 3)).toBeCloseTo(5e-9, 18); // V_2 = 0 above
  });

  it('prorates the partial top layer linearly', () => {
    // L = 0.5 ⇒ 1.5 layers ⇒ V_0 + 0.5·V_1 = 2e-9 + 1.5e-9.
    expect(freeVolumeBelow(p, 0.5)).toBeCloseTo(3.5e-9, 18);
    // L = 1/6 ⇒ 0.5 layers ⇒ 0.5·V_0 = 1e-9.
    expect(freeVolumeBelow(p, 1 / 6)).toBeCloseTo(1e-9, 18);
  });

  it('clamps L outside [0, 1]', () => {
    expect(freeVolumeBelow(p, -0.5)).toBe(0);
    expect(freeVolumeBelow(p, 1.5)).toBeCloseTo(5e-9, 18);
  });
});

describe('ziviVoidFraction (local copy) — hand values + parity with the cycle original', () => {
  it('matches the hand calculation at x = 0.05, ρg/ρf = 10/1200', () => {
    // ratio = (0.95/0.05)·(10/1200)^(2/3) = 19·0.0411037… = 0.780970…
    // α = 1/(1 + ratio) = 0.561495…
    expect(ziviVoidFraction(0.05, 10, 1200)).toBeCloseTo(0.5615, 4);
  });

  it('pins the endpoints and out-of-range clamps', () => {
    expect(ziviVoidFraction(0, 10, 1200)).toBe(0);
    expect(ziviVoidFraction(-0.2, 10, 1200)).toBe(0);
    expect(ziviVoidFraction(1, 10, 1200)).toBe(1);
    expect(ziviVoidFraction(1.5, 10, 1200)).toBe(1);
  });

  it('is bit-identical to engine/cycle/lineLoss ziviVoidFraction (the copy it pins)', () => {
    const xs = [0, 0.01, 0.05, 0.1, 0.3, 0.5, 0.9, 1];
    for (const x of xs) {
      expect(ziviVoidFraction(x, 10, 1200)).toBe(cycleZivi(x, 10, 1200));
      expect(ziviVoidFraction(x, 31.2, 987.4)).toBe(cycleZivi(x, 31.2, 987.4));
    }
  });
});

describe('characteristicQuality — pinned x_char = clamp(0.5·Q/(ṁ·h_fg), 0, 0.3)', () => {
  it('pins the constants', () => {
    expect(X_CHAR_FACTOR).toBe(0.5);
    expect(X_CHAR_MAX).toBe(0.3);
  });

  it('mid-range hand value', () => {
    // 0.5·100/(0.005·2e5) = 0.05.
    expect(characteristicQuality(100, 0.005, 2e5)).toBeCloseTo(0.05, 12);
  });

  it('clamps at 0.3 for large duty and at 0 for zero/negative duty', () => {
    expect(characteristicQuality(1e6, 0.005, 2e5)).toBe(0.3);
    expect(characteristicQuality(0, 0.005, 2e5)).toBe(0);
    expect(characteristicQuality(-50, 0.005, 2e5)).toBe(0);
  });

  it('degrades deterministically on non-finite ratios', () => {
    expect(characteristicQuality(0, 0, 2e5)).toBe(0); // 0/0 → NaN → 0
    expect(characteristicQuality(100, 0, 2e5)).toBe(0.3); // +∞ → clamp
  });
});

describe('mixtureDensity', () => {
  it('linear in α between ρf and ρg', () => {
    expect(mixtureDensity(0, 1200, 10)).toBe(1200);
    expect(mixtureDensity(1, 1200, 10)).toBe(10);
    expect(mixtureDensity(0.5, 1200, 10)).toBeCloseTo(605, 12);
  });
});

describe('solveLevelFromCharge — bisection inversion', () => {
  const p = handProfile();
  const rhoMix = 500;
  const rhoG = 10;

  it('round-trips: mass at a known level in, the same level out', () => {
    const lStar = 0.37;
    const vBelow = freeVolumeBelow(p, lStar);
    const target = vBelow * rhoMix + (p.totalFreeVolume - vBelow) * rhoG;
    const external = 1e-3;
    const res = solveLevelFromCharge({
      profile: p,
      rhoMix,
      rhoG,
      commandedKg: target + external,
      externalInventoryKg: external,
    });
    expect(res.edge).toBeNull();
    expect(res.levelFraction).toBeCloseTo(lStar, 5);
    // Re-computing the mass at the solved level recovers the target charge
    // (bisection resolution: 1e-6 in L ⇒ ~2e-12 kg here).
    expect(res.liquidMassKg + res.vaporMassKg).toBeCloseTo(target, 11);
    expect(res.liquidMassKg).toBeCloseTo(vBelow * rhoMix, 11);
    expect(res.vaporMassKg).toBeCloseTo((p.totalFreeVolume - vBelow) * rhoG, 11);
  });

  it('lands inside the prorated partial layer (non-boundary target)', () => {
    // Target between the layer-0 fill and the layer-1 fill ⇒ level in (1/3, 2/3).
    const vBelow = 2e-9 + 1.2e-9; // V_0 + 0.4·V_1 ⇒ L = (1 + 0.4)/3
    const target = vBelow * rhoMix + (p.totalFreeVolume - vBelow) * rhoG;
    const res = solveLevelFromCharge({
      profile: p,
      rhoMix,
      rhoG,
      commandedKg: target,
      externalInventoryKg: 0,
    });
    expect(res.edge).toBeNull();
    expect(res.levelFraction).toBeCloseTo(1.4 / 3, 5);
  });

  it('insufficient: target below the vapor fill pins level 0 (external exceeds commanded)', () => {
    const res = solveLevelFromCharge({
      profile: p,
      rhoMix,
      rhoG,
      commandedKg: 1e-3,
      externalInventoryKg: 2e-3,
    });
    expect(res.edge).toBe('insufficient');
    expect(res.levelFraction).toBe(0);
    expect(res.liquidMassKg).toBe(0);
    // Geometric vapor fill (documented: exceeds the available charge).
    expect(res.vaporMassKg).toBeCloseTo(p.totalFreeVolume * rhoG, 15);
  });

  it('insufficient: fires even for a positive target at or below V_total·ρg', () => {
    const res = solveLevelFromCharge({
      profile: p,
      rhoMix,
      rhoG,
      commandedKg: 0.5 * p.totalFreeVolume * rhoG, // half the vapor fill
      externalInventoryKg: 0,
    });
    expect(res.edge).toBe('insufficient');
    expect(res.levelFraction).toBe(0);
  });

  it('overcharged: target above the full-column mass pins level 1', () => {
    const res = solveLevelFromCharge({
      profile: p,
      rhoMix,
      rhoG,
      commandedKg: 2 * p.totalFreeVolume * rhoMix,
      externalInventoryKg: 0,
    });
    expect(res.edge).toBe('overcharged');
    expect(res.levelFraction).toBe(1);
    expect(res.liquidMassKg).toBeCloseTo(p.totalFreeVolume * rhoMix, 12);
    expect(res.vaporMassKg).toBe(0);
  });

  it('monotone: a larger target charge gives a higher level', () => {
    const targets = [1e-7, 5e-7, 1.5e-6];
    const levels = targets.map(
      (t) =>
        solveLevelFromCharge({
          profile: p,
          rhoMix,
          rhoG,
          commandedKg: t,
          externalInventoryKg: 0,
        }).levelFraction,
    );
    expect(levels[0]).toBeGreaterThan(0);
    expect(levels[1]).toBeGreaterThan(levels[0]);
    expect(levels[2]).toBeGreaterThan(levels[1]);
    expect(levels[2]).toBeLessThan(1);
  });
});

describe('E4/P3 M2 warning factories — byte-pinned messages (native byte-copies)', () => {
  it('FLOODED_CHARGE_INSUFFICIENT (critical)', () => {
    const w = floodedChargeInsufficient();
    expect(w.code).toBe('FLOODED_CHARGE_INSUFFICIENT');
    expect(w.severity).toBe('critical');
    expect(w.message).toBe(
      'commanded charge leaves no liquid in the evaporator (external inventory exceeds the commanded total) — flood level 0',
    );
  });

  it('FLOODED_OVERCHARGED (warning)', () => {
    const w = floodedOvercharged();
    expect(w.code).toBe('FLOODED_OVERCHARGED');
    expect(w.severity).toBe('warning');
    expect(w.message).toBe(
      'commanded charge exceeds the evaporator free volume — flood level 1 (liquid backing up the suction line is not modeled)',
    );
  });

  it('FLOODED_VOLUME_MISMATCH (info; factory-only pin, runtime never emits it yet)', () => {
    const w = floodedVolumeMismatch();
    expect(w.code).toBe('FLOODED_VOLUME_MISMATCH');
    expect(w.severity).toBe('info');
    expect(w.message).toBe(
      'evaporator z-profile volume differs from the cycle volumes.evaporator by more than 25% — level accuracy degraded',
    );
  });

  it('FLOODED_LEVEL_NOT_CONVERGED (warning) incl. exponential formatting', () => {
    const w = floodedLevelNotConverged(6, 0.0123);
    expect(w.code).toBe('FLOODED_LEVEL_NOT_CONVERGED');
    expect(w.severity).toBe('warning');
    expect(w.message).toBe(
      'flooded pool: level-from-charge loop did not converge after 6 iterations (Δlevel 1.23e-2) — reporting the best-iterate level.',
    );
  });
});
