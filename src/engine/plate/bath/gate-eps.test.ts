/**
 * Gate ε (engine-portion) freeze-guards (D-E7-24 rev, review contracts#4). The two pre-ε LN2
 * goldens are authored at 101325 Pa, INSIDE the [95, 110] kPa BATH_OPEN_ATMOSPHERE band, so the ε
 * matrix leaves their warning (BATH_OPEN_ATMOSPHERE) unchanged. Pin the authored pressures in that
 * band here so a later change to the band constants — which would silently FLIP those goldens'
 * warning row and demand a regeneration — is caught as a failing assertion, not shipped.
 */
import { readFileSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { describe, expect, it } from 'vitest';
import type { BathSpec } from '../../types';
import { BATH_OPEN_ATM_P_HI, BATH_OPEN_ATM_P_LO } from './fluids';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = path.resolve(HERE, '..', '..', '..', '..');
const CASES_DIR = path.join(REPO_ROOT, 'validation', 'golden', 'cases');
const EXPECTED_DIR = path.join(REPO_ROOT, 'validation', 'golden', 'expected', 'wasm-cpu');

function casePressure(caseId: string): number {
  const doc = JSON.parse(readFileSync(path.join(CASES_DIR, `${caseId}.json`), 'utf8')) as {
    input: { bath: BathSpec };
  };
  return doc.input.bath.pressure ?? 101325;
}

function expectedWarningCodes(caseId: string): string[] {
  const doc = JSON.parse(readFileSync(path.join(EXPECTED_DIR, `${caseId}.json`), 'utf8')) as {
    warningCodes: string[];
  };
  return doc.warningCodes;
}

describe('Gate ε — pre-ε LN2 golden pressure-band freeze (D-E7-24 rev)', () => {
  it('both LN2 goldens are authored inside the open-atmosphere band ⇒ BATH_OPEN_ATMOSPHERE frozen', () => {
    for (const caseId of ['plate-bath-ln2-pot', 'plate-bath-ln2-overdriven']) {
      const P = casePressure(caseId);
      expect(P).toBeGreaterThanOrEqual(BATH_OPEN_ATM_P_LO);
      expect(P).toBeLessThanOrEqual(BATH_OPEN_ATM_P_HI);
    }
  });

  it('the ε goldens sit where their matrix rows expect', () => {
    // water-vac is sub-ambient (below the band ⇒ BATH_SUBAMBIENT_PUMPED).
    expect(casePressure('plate-bath-water-vac')).toBeLessThan(BATH_OPEN_ATM_P_LO);
    // novec-closed is at 1 atm but closed ⇒ the loop discriminant (BATH_CONDENSER_ASSUMED) wins.
    const novecP = casePressure('plate-bath-novec-closed');
    expect(novecP).toBeGreaterThanOrEqual(BATH_OPEN_ATM_P_LO);
    expect(novecP).toBeLessThanOrEqual(BATH_OPEN_ATM_P_HI);
  });

  it('the ε goldens carry their intent-defining warning codes (review contracts NOTE#8)', () => {
    // First-class per-golden assertion (the byte-gate re-runs each case and asserts fresh ==
    // fixture, so pinning the FIXTURE codes here pins the fresh solve too). Post-ε-review sets:
    // FILM_BOILING_RISK dropped off both goldens at commit 1 (per-fluid threshold, physics F2).
    const waterVac = expectedWarningCodes('plate-bath-water-vac');
    expect(waterVac).toContain('BATH_LOWPR_COOPER'); // the Gate-ε spec's named assertion
    expect(waterVac).toContain('BATH_SUBAMBIENT_PUMPED');
    expect(waterVac).not.toContain('BATH_FILM_BOILING_RISK'); // 14.0 K < Water's 30 K ceiling
    const novecClosed = expectedWarningCodes('plate-bath-novec-closed');
    expect(novecClosed).toContain('BATH_CONDENSER_ASSUMED');
    expect(novecClosed).toContain('COOPER_RANGE'); // Novec M ≈ 316 g/mol > 200 (molar-mass branch)
    expect(novecClosed).not.toContain('BATH_FILM_BOILING_RISK'); // 12.26 K < Novec's 25 K ceiling
  });
});
