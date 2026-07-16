/**
 * E7ε.1 — the D-E7-24-rev loop + pressure-semantics WARNING MATRIX and the D-E7-23-rev per-fluid
 * plumbing. Covers every matrix row (open-atm / sub-ambient / pressurized / closed), the two
 * decoration envelope emissions (BATH_LOWPR_COOPER), the closed-loop decoration SHAPE (timeToDry
 * absent, vapor-generation kept), the three refusals (closed+naturalConvection, below-floor,
 * near-floor caveat), plus NON-TAUTOLOGICAL sanity bands: the Novec 649 embedded table vs 3M
 * product data, the dielectric Cooper h vs a published pool-boiling datapoint, and the water-vac
 * Tsat vs a published steam-table point (independent of the engine).
 */
import { describe, expect, it } from 'vitest';
import type { BathSpec, PlateSimInput, PortRegion } from '../../types';
import { generateSamplePlate, runPlateSim } from '../index';
import { cooperPoolH } from '../channels/correlations';
import { makeSatInterp } from '../channels/satTable';
import { getProps } from '../../props';
import type { BathSolveReadouts } from './couple';
import { decorateBathResult } from './outputs';
import { bathSatTableFor } from './bathSatTable';

function nucleateReadouts(over: Partial<BathSolveReadouts> = {}): BathSolveReadouts {
  return {
    family: 'nucleatePool',
    levelFraction: 0.5,
    levelHeightM: 0.004,
    submergedArea: 1e-4,
    poolDuty: 80,
    mPoured: 0.001,
    rhoLiq: 807,
    Tsat: 77.4,
    hfg: 199_000,
    peakWallSuperheat: 5,
    peakQpp: 5e4,
    qCHF: 1e5,
    pressurePa: 101325,
    pr: 0.03,
    loopClosed: false,
    ...over,
  };
}
const codesOf = (r: ReturnType<typeof decorateBathResult>) => r.warnings.map((w) => w.code);
const msgOf = (r: ReturnType<typeof decorateBathResult>, code: string) =>
  r.warnings.find((w) => w.code === code)?.message ?? '';

describe('E7ε.1 pressure-semantics matrix (D-E7-24 rev)', () => {
  it('open + P ∈ [95, 110] kPa ⇒ BATH_OPEN_ATMOSPHERE (unchanged α slot)', () => {
    const c = codesOf(decorateBathResult(nucleateReadouts({ pressurePa: 101325 })));
    expect(c).toContain('BATH_OPEN_ATMOSPHERE');
    expect(c).not.toContain('BATH_SUBAMBIENT_PUMPED');
    expect(c).not.toContain('BATH_PRESSURIZED');
    expect(c).not.toContain('BATH_CONDENSER_ASSUMED');
  });

  it('open + P < 95 kPa ⇒ BATH_SUBAMBIENT_PUMPED (sealed pumped pot)', () => {
    const c = codesOf(decorateBathResult(nucleateReadouts({ pressurePa: 5000 })));
    expect(c).toContain('BATH_SUBAMBIENT_PUMPED');
    expect(c).not.toContain('BATH_OPEN_ATMOSPHERE');
  });

  it('open + P > 110 kPa ⇒ BATH_PRESSURIZED', () => {
    const c = codesOf(decorateBathResult(nucleateReadouts({ pressurePa: 200000 })));
    expect(c).toContain('BATH_PRESSURIZED');
    expect(c).not.toContain('BATH_OPEN_ATMOSPHERE');
  });

  it('closed ⇒ BATH_CONDENSER_ASSUMED at any P; open-atmosphere suppressed', () => {
    const c = codesOf(decorateBathResult(nucleateReadouts({ loopClosed: true, pressurePa: 101325 })));
    expect(c).toContain('BATH_CONDENSER_ASSUMED');
    expect(c).not.toContain('BATH_OPEN_ATMOSPHERE');
    expect(c).not.toContain('BATH_SUBAMBIENT_PUMPED');
  });

  it('pr < COOPER_PR_FLOOR ⇒ BATH_LOWPR_COOPER (envelope extrapolation)', () => {
    const c = codesOf(decorateBathResult(nucleateReadouts({ pressurePa: 5000, pr: 2.3e-4 })));
    expect(c).toContain('BATH_LOWPR_COOPER');
    // Above the floor ⇒ no low-pr warning.
    expect(codesOf(decorateBathResult(nucleateReadouts({ pr: 0.03 })))).not.toContain('BATH_LOWPR_COOPER');
  });

  it('closed loop decoration shape: timeToDry ABSENT, boil-off (vapor-gen) KEPT', () => {
    const { result } = decorateBathResult(nucleateReadouts({ loopClosed: true }));
    expect(result.timeToDryS).toBeUndefined(); // the loop does not deplete (D-E7-22)
    expect(result.boiloffKgS).toBeCloseTo(80 / 199_000, 12); // same number — the UI relabels
    expect(result.boiloffLh).toBeGreaterThan(0);
    // Open loop keeps time-to-dry.
    expect(decorateBathResult(nucleateReadouts({ loopClosed: false })).result.timeToDryS).toBeCloseTo(
      (0.001 * 199_000) / 80,
      8,
    );
  });
});

// --- fluid-aware caveat labels + per-fluid film-boiling ceiling (review physics#1/#2) ---------

describe('E7ε fluid-honest caveat labels (review physics#1)', () => {
  it('a non-LN2 pool names its own fluid, never "LN2 pot"', () => {
    // Novec bath, open at 1 atm, superheat past its 25 K ceiling ⇒ open-atmosphere + film-boiling +
    // (chfRatio ≥ 0.7) chf-margin all naming "Novec 649 bath".
    const novec = decorateBathResult(
      nucleateReadouts({ fluid: 'Novec649', peakWallSuperheat: 30, peakQpp: 9e4, qCHF: 1e5, pressurePa: 101325 }),
    );
    expect(msgOf(novec, 'BATH_OPEN_ATMOSPHERE')).toContain('Novec 649 bath is open to atmosphere');
    expect(msgOf(novec, 'BATH_FILM_BOILING_RISK')).toMatch(/^Novec 649 bath: peak wall superheat/);
    expect(msgOf(novec, 'BATH_CHF_MARGIN')).toMatch(/^Novec 649 bath: peak pool flux/);
    for (const code of ['BATH_OPEN_ATMOSPHERE', 'BATH_FILM_BOILING_RISK', 'BATH_CHF_MARGIN']) {
      expect(msgOf(novec, code)).not.toContain('LN2 pot');
    }
    // Water bath keeps its own label too.
    const water = decorateBathResult(nucleateReadouts({ fluid: 'Water', pressurePa: 101325 }));
    expect(msgOf(water, 'BATH_OPEN_ATMOSPHERE')).toContain('water bath is open to atmosphere');
  });

  it('Nitrogen keeps "LN2 pot" (pre-ε golden text byte-frozen)', () => {
    const n2 = decorateBathResult(
      nucleateReadouts({ fluid: 'Nitrogen', peakWallSuperheat: 22, peakQpp: 1.3e5, qCHF: 1e4, pressurePa: 101325 }),
    );
    expect(msgOf(n2, 'BATH_OPEN_ATMOSPHERE')).toBe(
      'LN2 pot is open to atmosphere: the vapor space is adiabatic and boil-off leaves the system — time-to-dry is a quasi-static snapshot, not a burn-time countdown.',
    );
    expect(msgOf(n2, 'BATH_FILM_BOILING_RISK')).toMatch(/^LN2 pot: peak wall superheat 22\.0 K/);
    expect(msgOf(n2, 'BATH_CHF_MARGIN')).toMatch(/^LN2 pot: peak pool flux/);
  });
});

describe('E7ε per-fluid film-boiling ceiling (review physics#2 — F2)', () => {
  it('the LN2-calibrated 10 K constant no longer false-fires on water / Novec', () => {
    // The two ε golden superheats: water-vac 14.0 K (< Water 30) and novec-closed 12.26 K (< Novec 25)
    // ⇒ NO film-boiling warning (the physics#2 false-positive the [F]-review removed).
    expect(codesOf(decorateBathResult(nucleateReadouts({ fluid: 'Water', peakWallSuperheat: 14.0, pressurePa: 5000, pr: 2.27e-4 })))).not.toContain(
      'BATH_FILM_BOILING_RISK',
    );
    expect(codesOf(decorateBathResult(nucleateReadouts({ fluid: 'Novec649', peakWallSuperheat: 12.26, loopClosed: true })))).not.toContain(
      'BATH_FILM_BOILING_RISK',
    );
    // But each fluid still fires above ITS own literature ceiling…
    expect(codesOf(decorateBathResult(nucleateReadouts({ fluid: 'Water', peakWallSuperheat: 31 })))).toContain('BATH_FILM_BOILING_RISK');
    expect(codesOf(decorateBathResult(nucleateReadouts({ fluid: 'Novec649', peakWallSuperheat: 26 })))).toContain('BATH_FILM_BOILING_RISK');
    // …and Nitrogen still fires above 10 K (the ln2-overdriven golden's purpose is preserved).
    expect(codesOf(decorateBathResult(nucleateReadouts({ fluid: 'Nitrogen', peakWallSuperheat: 11 })))).toContain('BATH_FILM_BOILING_RISK');
    expect(codesOf(decorateBathResult(nucleateReadouts({ fluid: 'Nitrogen', peakWallSuperheat: 9 })))).not.toContain('BATH_FILM_BOILING_RISK');
    // The message quotes the per-fluid threshold (~30 K for water, not ~10 K).
    expect(msgOf(decorateBathResult(nucleateReadouts({ fluid: 'Water', peakWallSuperheat: 31 })), 'BATH_FILM_BOILING_RISK')).toContain('(~30 K)');
  });
});

// --- refusals (couple.ts, exercised end-to-end) -----------------------------------------------

function bathInput(bath: BathSpec, power = 40): PlateSimInput {
  return {
    mesh: generateSamplePlate(),
    voxelSize: 2e-3,
    material: { name: 'Cu', k: 400 },
    hCoolant: 0,
    Tcoolant: NaN,
    wettedMode: 'bath',
    bath,
    load: { sources: [{ x: 0.01, y: 0.01, w: 0.02, d: 0.02, power }] },
  };
}
const seal: PortRegion = { shape: 'box', min: [0.002, -1, -1], max: [0.003, 1, 1] };

describe('E7ε.1 refusals + near-floor caveat (D-E7-22 / D-E7-24 rev)', () => {
  it('closed + naturalConvection ⇒ BATH_LOOP_INVALID, refused (no bath result)', () => {
    const bath: BathSpec = { family: 'naturalConvection', fluid: 'IPA', loop: 'closed', poured: { volumeM3: 3e-7 }, seal };
    const r = runPlateSim(bathInput(bath), undefined, null);
    expect(r.warnings.map((w) => w.code)).toContain('BATH_LOOP_INVALID');
    expect(r.bath).toBeUndefined();
  });

  it('nucleatePool P below the fluid floor ⇒ BATH_BELOW_FLUID_FLOOR, refused', () => {
    // Nitrogen floor 12520 Pa; 10 kPa is below the triple point.
    const bath: BathSpec = { family: 'nucleatePool', fluid: 'Nitrogen', pressure: 10000, poured: { volumeM3: 3e-7 }, seal };
    const r = runPlateSim(bathInput(bath), undefined, novecOrNitrogenTable());
    expect(r.warnings.map((w) => w.code)).toContain('BATH_BELOW_FLUID_FLOOR');
    expect(r.bath).toBeUndefined();
  });

  it('nucleatePool P just above the floor ⇒ BATH_NEAR_FLUID_FLOOR (info), still solves', () => {
    // Nitrogen near band [12520, 18780) Pa.
    const bath: BathSpec = { family: 'nucleatePool', fluid: 'Nitrogen', pressure: 15000, poured: { volumeM3: 3e-7 }, seal };
    const r = runPlateSim(bathInput(bath), undefined, novecOrNitrogenTable());
    expect(r.warnings.map((w) => w.code)).toContain('BATH_NEAR_FLUID_FLOOR');
    expect(r.bath).toBeDefined();
  });
});

// A minimal Nitrogen SatTable spanning a low band so the near-floor case still interpolates.
function novecOrNitrogenTable() {
  const n = 8;
  const P = new Float64Array(n);
  for (let i = 0; i < n; i++) P[i] = Math.exp(Math.log(1e4) + ((Math.log(2e5) - Math.log(1e4)) * i) / (n - 1));
  const c = (v: number) => Float64Array.from({ length: n }, () => v);
  return {
    fluid: 'Nitrogen', Pcrit: 3.4e6, Tcrit: 126.2, molarMass: 0.028, P,
    Tbubble: c(77.4), Tdew: c(77.4), hF: c(-122_000), hG: c(77_000),
    rhoF: c(807), rhoG: c(4.6), muF: c(1.6e-4), muG: c(5.5e-6),
    kF: c(0.145), kG: c(0.0073), cpF: c(2040), cpG: c(1120), sigma: c(0.0089),
  };
}

// --- non-tautological sanity bands (D-E7-23 rev, review physics#4) ----------------------------

describe('E7ε.1 dielectric sanity bands (Novec 649, review physics#4)', () => {
  it('embedded table vs 3M Novec 649 product data at 1 atm', () => {
    const table = bathSatTableFor('Novec649');
    expect(table).not.toBeNull();
    const s = makeSatInterp(table!).at(101325);
    // 3M Novec 649 datasheet: boiling point 49 °C (322.15 K), latent heat of vaporization 88 kJ/kg,
    // liquid density ~1600 kg/m³ at 25 °C (lower at the 49 °C boiling point). Bands, not equalities.
    // Independently corroborated by Forrest et al. 2009 (ECI Boiling Heat Transfer) Table 1 — same
    // bp 49 °C / hfg 88 kJ/kg / ρ 1610 kg/m³ @25 °C — and their measured ρ(21 °C) = 1607±2 kg/m³.
    expect(s.Tdew).toBeGreaterThan(320);
    expect(s.Tdew).toBeLessThan(324);
    expect(s.hfg).toBeGreaterThan(80_000);
    expect(s.hfg).toBeLessThan(95_000);
    expect(s.rhoF).toBeGreaterThan(1400);
    expect(s.rhoF).toBeLessThan(1650);
  });

  it('dielectric Cooper h is sanity-banded against a SPECIFIC published Novec-649 datapoint', () => {
    // Cooper prefactor for Novec 649 (pr = 101325/1.869e6 ≈ 0.0542, M ≈ 316 g/mol).
    const pr = 101325 / 1869027.11;
    const M = 316.0438;
    // CITED SOURCE (D-E7-23 rev / ε-review contracts#3): Forrest E., Hu L.-W., Buongiorno J.,
    // McKrell T., "Pool Boiling Performance of Novec 649 Engineered Fluid", ECI Int. Conf. on
    // Boiling Heat Transfer, Florianópolis, Brazil, May 2009 (journal version: Heat Transfer
    // Engineering 34(15):1262-1277, 2013). Saturated Novec 649 at 1 atm on a 0.01-in nickel wire:
    // measured average CHF = 200 kW/m² (3 tests, σ 0.52%; Kutateladze-Zuber predicts ~208), and
    // effective HTC (their Fig. 7) ≈ 12 kW/m²K at 100 kW/m² rising to ≈ 15-17 kW/m²K near CHF.
    // A thin wire reads HIGH vs the plain submerged faces this engine models (electronics-cooling
    // plain-surface literature sits at ~1-4 kW/m²K over 10-100 kW/m²), so the wire h_eff is a hard
    // CEILING for a plain-surface estimate at the same flux, and the plain-surface band low is the
    // floor. The M-extrapolated Cooper h must sit between them, at both fluxes:
    //   at 100 kW/m²: floor 1 kW/m²K (plain-surface band low), ceiling 6 kW/m²K (= half the cited
    //   wire h_eff at that flux — a plain estimate above half the wire value is out of family).
    const hAt100k = cooperPoolH(pr, M, 100_000); // ≈ 4.28 kW/m²K
    expect(hAt100k).toBeGreaterThan(1000);
    expect(hAt100k).toBeLessThan(6000); // tightened 8000 → 6000 (ε-review contracts#3)
    //   at the cited CHF flux 200 kW/m²: within 5× below the measured wire h_eff low read (15
    //   kW/m²K) — same physics, same order — and never ABOVE it (plain < wire).
    const hAtChfFlux = cooperPoolH(pr, M, 200_000); // ≈ 6.8 kW/m²K
    expect(hAtChfFlux).toBeGreaterThan(3000);
    expect(hAtChfFlux).toBeLessThan(15_000);
    const hAt10k = cooperPoolH(pr, M, 10_000);
    expect(hAt10k).toBeGreaterThan(300);
    expect(hAt10k).toBeLessThan(3000);
  });
});

// --- independent Tsat check (water sub-ambient) -----------------------------------------------

describe('E7ε.1 water-vac Tsat vs a published steam-table point', () => {
  it('CoolProp Tsat(5 kPa, Water) matches the published saturation temperature (~306 K)', async () => {
    const props = await getProps();
    const Tsat = props.props('T', 'P', 5000, 'Q', 0, 'Water');
    // Published steam tables: at 5 kPa, Tsat ≈ 32.9 °C = 306.0 K (independent of the engine).
    expect(Tsat).toBeGreaterThan(305.5);
    expect(Tsat).toBeLessThan(306.5);
  });

  it('CoolProp hfg(5 kPa, Water) matches the published latent heat (~2423 kJ/kg)', async () => {
    const props = await getProps();
    const hfg = props.props('H', 'P', 5000, 'Q', 1, 'Water') - props.props('H', 'P', 5000, 'Q', 0, 'Water');
    // Published steam tables: at 5 kPa (33 °C), hfg ≈ 2423 kJ/kg (independent of the engine, and
    // NOT the tautological ṁ_vap·hfg ≡ Q balance the golden already encodes — a source-datum check).
    expect(hfg).toBeGreaterThan(2.40e6);
    expect(hfg).toBeLessThan(2.44e6);
  });
});
