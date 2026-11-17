/**
 * E7γ.0 — TEC contract wiring (this commit is CONTRACTS ONLY; the solver lands in E7γ.1).
 *
 * Pins the wiring the later engine work builds on:
 *  - the optional per-rect `tec` field is absence-preserving (no `tec` ⇒ results byte-identical,
 *    tecStages absent — the E5 contactResistance fast-path discipline),
 *  - the goldens:gen provenance-version classifier (D-E7-15) detects a stale TEC version on the
 *    dedicated `tecEngineVersion` key (used when TEC composes over an E1/bath base) AND on
 *    `engineVersion` (used when TEC creates the provenance block over an E0/flooded base),
 *  - the full frozen warning-code set (D-E7-14) is present.
 *
 * NOTE: at γ.0 a rect carrying `tec` is still solved as a plain load (the TEC solve is wired in
 * γ.1); these tests therefore only exercise the contract surface, not the physics.
 */
import { describe, expect, it } from 'vitest';
import { runPlateSim } from '../index';
import { makeBoxMesh } from '../sample';
import type { PlateSimInput } from '../../types';
import { provenanceVersionBumped } from '../../validation/caseRunner';
import { E1_ENGINE_VERSION } from '../channels/couple';
import { E7_TEC_ENGINE_VERSION } from './version';
import { TEC_WARNING_CODES } from './warnings';

function e0Input(overrides: Partial<PlateSimInput> = {}): PlateSimInput {
  return {
    mesh: makeBoxMesh([0, 0, 0], [0.02, 0.02, 0.006]),
    voxelSize: 2e-3,
    material: { name: 'Cu', k: 400 },
    hCoolant: 5000,
    Tcoolant: 300,
    wettedMode: 'allExceptBase',
    load: { sources: [{ x: 0.005, y: 0.005, w: 0.01, d: 0.01, power: 50 }] },
    ...overrides,
  };
}

describe('E7γ.0 TEC contract wiring', () => {
  it('absent tec ⇒ tecStages absent and no TEC provenance (byte-identical fast path)', () => {
    const r = runPlateSim(e0Input());
    expect(r.ok).toBe(true);
    expect(r.tecStages).toBeUndefined();
    // E0 stamps no provenance; a non-TEC run must not have created one.
    expect(r.provenance).toBeUndefined();
  });

  it('provenanceVersionBumped detects a stale TEC version on tecEngineVersion (D-E7-15)', () => {
    // Live version on the dedicated key (TEC over an E1/bath base) ⇒ not bumped …
    expect(
      provenanceVersionBumped({
        result: { provenance: { engineVersion: E1_ENGINE_VERSION, tecEngineVersion: E7_TEC_ENGINE_VERSION } },
      }),
    ).toBe(false);
    // … a stale tecEngineVersion IS bumped (so goldens:gen regenerates without --force) …
    expect(
      provenanceVersionBumped({
        result: { provenance: { engineVersion: E1_ENGINE_VERSION, tecEngineVersion: 'e7-tec-0.0.9' } },
      }),
    ).toBe(true);
    // … and the E0-base form where TEC created the block on engineVersion is detected too.
    expect(
      provenanceVersionBumped({ result: { provenance: { engineVersion: E7_TEC_ENGINE_VERSION } } }),
    ).toBe(false);
    expect(
      provenanceVersionBumped({ result: { provenance: { engineVersion: 'e7-tec-0.0.9' } } }),
    ).toBe(true);
  });

  it('the TEC warning-code set (D-E7-14, rev. post-γ-review) is present', () => {
    // The γ.0 set was 6; the γ-review added TEC_UNSUPPORTED_MODE (BLOCKER 1) as the 7th
    // (D-E7-14 rev., the BATH_OVERFILLED set-extension-with-recorded-acceptance precedent).
    expect(Object.keys(TEC_WARNING_CODES).sort()).toEqual(
      [
        'TEC_DATASHEET_INCONSISTENT',
        'TEC_DELTA_T_EXCEEDED',
        'TEC_NOT_CONVERGED',
        'TEC_NO_COOLING',
        'TEC_OVERCURRENT',
        'TEC_THERMAL_RUNAWAY',
        'TEC_UNSUPPORTED_MODE',
      ].sort(),
    );
  });
});
