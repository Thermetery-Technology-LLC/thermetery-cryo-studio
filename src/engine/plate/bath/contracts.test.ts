/**
 * E7α.0 — bath contract wiring (this commit is CONTRACTS ONLY; the solver lands in E7α.1).
 *
 * Pins the dispatch-level behavior the later engine work builds on:
 *  - the runtime-only `bath` key is absence-preserving (no `bath` ⇒ every other mode unchanged),
 *  - the four WettedMode values are recognized and route bath away from the uniform-h path,
 *  - the D-E7-18 refusals fire (BATH_SOURCE_MISSING, BATH_NO_INTERIOR_VOID) rather than a silent
 *    immersion fallback,
 *  - BoundaryFaces.dir (D-E7-19) is populated parallel to wetted,
 *  - the goldens:gen provenance-version classifier (D-E7-15) detects a stale bath version.
 */
import { describe, expect, it } from 'vitest';
import { runPlateSim } from '../index';
import { generateSamplePlate, makeBoxMesh } from '../sample';
import { classifyVoids, collectBoundaryFaces, voxelize } from '../voxelize';
import type { BathSpec, PlateSimInput, PortRegion } from '../../types';
import { provenanceVersionBumped } from '../../validation/caseRunner';
import { E7_BATH_ENGINE_VERSION } from './version';

const SEAL: PortRegion = { shape: 'box', min: [0.002, -1, -1], max: [0.003, 1, 1] };

function bathInput(overrides: Partial<PlateSimInput> = {}): PlateSimInput {
  const bath: BathSpec = {
    family: 'nucleatePool',
    fluid: 'Nitrogen',
    pressure: 101325,
    poured: { volumeM3: 1e-6 },
    seal: SEAL,
  };
  return {
    mesh: generateSamplePlate(),
    voxelSize: 2e-3,
    material: { name: 'Cu', k: 400 },
    hCoolant: 0, // deliberately invalid — bath must not read/validate it
    Tcoolant: NaN,
    wettedMode: 'bath',
    bath,
    load: { sources: [{ x: 0.01, y: 0.01, w: 0.01, d: 0.01, power: 100 }] },
    ...overrides,
  };
}

describe('E7α.0 bath contract wiring', () => {
  it('a bath source-less run refuses with BATH_SOURCE_MISSING (no wrong-BC solve)', () => {
    const input = bathInput();
    delete (input as { bath?: BathSpec }).bath;
    const r = runPlateSim(input);
    expect(r.ok).toBe(false);
    expect(r.warnings.map((w) => w.code)).toContain('BATH_SOURCE_MISSING');
    // Never routed through the coolant-BC validation (h=0/T=NaN would be BAD_COOLANT_BC).
    expect(r.warnings.map((w) => w.code)).not.toContain('BAD_COOLANT_BC');
  });

  it('no enclosed interior cavity ⇒ BATH_NO_INTERIOR_VOID, not a silent fallback', () => {
    const r = runPlateSim(
      bathInput({ mesh: makeBoxMesh([0, 0, 0], [0.02, 0.02, 0.006]) }),
    );
    expect(r.ok).toBe(false);
    const codes = r.warnings.map((w) => w.code);
    expect(codes).toContain('BATH_NO_INTERIOR_VOID');
    expect(codes).not.toContain('PLATE_NOT_WETTED');
  });

  it('a valid interior cavity routes to the bath branch and needs a table (no wrong-mode fallback)', () => {
    // No SatTable is passed here, so the nucleatePool bath refuses with BATH_TABLE_MISSING — the
    // point is that it is recognized as bath (not a uniform-h/allExceptBase fallback) and asks for
    // its own table rather than silently solving the wrong problem.
    const r = runPlateSim(bathInput());
    expect(r.ok).toBe(false);
    const codes = r.warnings.map((w) => w.code);
    expect(codes).toContain('BATH_TABLE_MISSING');
    expect(codes).not.toContain('BAD_COOLANT_BC');
    expect(codes).not.toContain('PLATE_NOT_WETTED');
    expect(codes).not.toContain('BATH_NO_INTERIOR_VOID');
    // The bath key does not leak onto the (non-solving) result.
    expect(r.bath).toBeUndefined();
  });

  it('absent bath ⇒ other modes unchanged (allExceptBase still solves)', () => {
    const r = runPlateSim({
      mesh: makeBoxMesh([0, 0, 0], [0.02, 0.02, 0.006]),
      voxelSize: 2e-3,
      material: { name: 'Cu', k: 400 },
      hCoolant: 5000,
      Tcoolant: 300,
      wettedMode: 'allExceptBase',
      load: { sources: [{ x: 0.005, y: 0.005, w: 0.01, d: 0.01, power: 50 }] },
    });
    expect(r.ok).toBe(true);
    expect(r.bath).toBeUndefined();
  });

  it('BoundaryFaces.dir is populated parallel to wetted with values 0..5 (D-E7-19)', () => {
    const vox = voxelize(generateSamplePlate(), 2e-3);
    expect(vox.ok).toBe(true);
    if (!vox.ok) return;
    const cls = classifyVoids(vox.grid);
    const faces = collectBoundaryFaces(vox.grid, cls, 'allExceptBase');
    expect(faces.dir.length).toBe(faces.wetted.length);
    expect(faces.dir.every((d) => d >= 0 && d <= 5)).toBe(true);
    // Not all one orientation on a real plate (exercises the vertical/horizontal split).
    expect(new Set(faces.dir).size).toBeGreaterThan(1);
  });

  it('provenanceVersionBumped detects a stale bath engine version (D-E7-15)', () => {
    // A committed fixture on the live version is NOT bumped …
    expect(
      provenanceVersionBumped({ result: { provenance: { engineVersion: E7_BATH_ENGINE_VERSION } } }),
    ).toBe(false);
    // … but an older stamped version is (so goldens:gen regenerates without --force).
    expect(
      provenanceVersionBumped({ result: { provenance: { engineVersion: 'e7-bath-0.0.9' } } }),
    ).toBe(true);
    // No provenance ⇒ never tripped (the 15 pre-E7 goldens).
    expect(provenanceVersionBumped({ result: {} })).toBe(false);
  });
});
