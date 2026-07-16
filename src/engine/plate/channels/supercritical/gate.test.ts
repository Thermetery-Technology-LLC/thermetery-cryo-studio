/**
 * Gate ζ (rev. 2026-07-16 — review physics#2): the closure-SENSITIVE independent check.
 *
 * The ENGINE's local Jackson Nu — evaluated through `evaluateSupercriticalHField` on the REAL
 * `buildSupercriticalPropTable` CO2 table (i.e. the exact path the golden's h field takes:
 * FC-interpolated table lookups for ρ_b/μ_b/k_b/cp_b/h_b and the wall's ρ_w/h_w) — is compared at
 * TWO stations (one straddling Tpc, one fully below it) against a HAND evaluation whose every
 * property comes DIRECTLY from CoolProp `PropsSI` (NOT the engine's table), plus the three-branch
 * n-rule transcribed independently here. This validates the closure arithmetic AND the table
 * lookups together. (The exit mixed enthalpy is fixed by global energy conservation regardless of
 * the Nu closure, so an exit-state reference would validate only bookkeeping — the sCO2 analogue
 * of β's independent-NTU requirement.)
 *
 * Agreement gate: 1% relative on Nu (the table's FC interpolation error at refined-band stations
 * is ≪ 1%; the closure arithmetic itself is exact). A failure beyond the correlation's stated
 * ±20-30% band vs published data is the milestone STOP condition — this test is far tighter
 * because both sides share the correlation; only the property sourcing differs.
 *
 * Also pinned here: Tpc(8 MPa) against CoolProp directly (an independent argmax at a resolution
 * different from the build's scan).
 */
import { beforeAll, describe, expect, it } from 'vitest';
import { getProps } from '../../../props';
import type { PropsAPI } from '../../../props/api';
import { buildSupercriticalPropTable, makeSupercriticalInterp } from './propTable';
import { evaluateSupercriticalHField, type SupercriticalFieldPack } from './hField';
import type { SupercriticalMarchResult } from './march';
import type { ChannelBins } from '../geodesic';

const F = 'R744';
const P = 8e6;

let props: PropsAPI;
beforeAll(async () => {
  props = await getProps();
}, 120_000);

/** Independent three-branch n (transcribed from Jackson 2002 — deliberately NOT imported). */
function handN(Tb: number, Tw: number, Tpc: number): number {
  if (Tw <= Tpc || Tb >= 1.2 * Tpc) return 0.4;
  if (Tb <= Tpc && Tpc <= Tw) return 0.4 + 0.2 * (Tw / Tpc - 1);
  return 0.4 + 0.2 * (Tw / Tpc - 1) * (1 - 5 * (Tb / Tpc - 1));
}

/** Hand Jackson Nu with EVERY property directly from CoolProp (no table). */
function handNu(Tb: number, Tw: number, G: number, Dh: number, Tpc: number) {
  const pr = (o: string, T: number) => props.props(o, 'T', T, 'P', P, F);
  const rho_b = pr('D', Tb);
  const mu_b = pr('V', Tb);
  const k_b = pr('L', Tb);
  const cp_b = pr('C', Tb);
  const h_b = pr('H', Tb);
  const rho_w = pr('D', Tw);
  const h_w = pr('H', Tw);
  const Re_b = (G * Dh) / mu_b;
  const cpbar = (h_w - h_b) / (Tw - Tb);
  const Prbar = (cpbar * mu_b) / k_b;
  const n = handN(Tb, Tw, Tpc);
  const Nu =
    0.0183 * Math.pow(Re_b, 0.82) * Math.pow(Prbar, 0.5) * Math.pow(rho_w / rho_b, 0.3) * Math.pow(cpbar / cp_b, n);
  return { Nu, k_b, Re_b };
}

/** One-bin one-face pack at a prescribed bulk/wall station over the engine's interp. */
function stationPack(
  interp: ReturnType<typeof makeSupercriticalInterp>,
  G: number,
  Dh: number,
  Tb: number,
  Tw: number,
): SupercriticalFieldPack {
  const hb = interp.hAtT(Tb);
  const march = {
    P: Float64Array.from([P]),
    h: Float64Array.from([hb]),
    T: Float64Array.from([Tb]),
    G: Float64Array.from([G]),
    dTdiag: Float64Array.from([0]),
    exit: { P, h: hb, T: Tb },
    dP: 0,
    charge: 0,
    Tmin: Tb,
    Tmax: Tb,
    dPacc: 0,
    pressureFloored: false,
  } as SupercriticalMarchResult;
  const bins = {
    nBins: 1,
    ds: 0.01,
    L: 0.01,
    volume: 1e-8,
    avgDh: Dh,
    A: Float64Array.from([1e-6]),
    Dh: Float64Array.from([Dh]),
    binOfFace: Int16Array.from([0]),
    binOfCell: Int16Array.from([0]),
    branched: false,
  } as unknown as ChannelBins;
  return { bins, march, faceSolidCell: Int32Array.from([0]), binOfFace: Int16Array.from([0]), wallT: Float64Array.from([Tw]) };
}

describe('Gate ζ — closure-SENSITIVE Jackson check (engine table vs CoolProp-direct hand evaluation)', () => {
  it('local Nu at 2 stations (one straddling Tpc) agrees within 1%; Tpc pinned vs CoolProp', () => {
    // The golden's band (the worker RANGE policy for the plate-sc-sco2 condition).
    const { table } = buildSupercriticalPropTable(props, F, 305, 410.37317331150786, P);
    expect(table).not.toBeNull();
    if (!table) return;
    const interp = makeSupercriticalInterp(table);

    // Tpc against CoolProp DIRECTLY — an independent argmax at a different resolution (1500 pts).
    let scanT = 305;
    let scanCp = -1;
    for (let i = 0; i <= 1500; i++) {
      const T = 305 + ((410.37317331150786 - 305) * i) / 1500;
      const cp = props.props('C', 'T', T, 'P', P, F);
      if (cp > scanCp) {
        scanCp = cp;
        scanT = T;
      }
    }
    expect(Math.abs(table.Tpc - scanT)).toBeLessThanOrEqual((410.37317331150786 - 305) / 1500 + 1e-9);
    expect(table.Tpc).toBeGreaterThan(307.5);
    expect(table.Tpc).toBeLessThan(308.2);

    // Station A: STRADDLING Tpc (T_b = 306 < Tpc ≈ 307.83 < T_w = 315) — the branch-2 n, the c̄p
    // integral across the spike, and the strong ρ_w/ρ_b ratio all active.
    // Station B: fully BELOW Tpc (T_b = 305.5, T_w = 307) — the n = 0.4 branch, mild ratios.
    // G/Dh at the golden scale (G ≈ 145 kg/m²s per channel, Dh ≈ 4.37 mm ⇒ turbulent Re).
    const stations: Array<[number, number]> = [
      [306, 315],
      [305.5, 307],
    ];
    const G = 145;
    const Dh = 0.00437;

    for (const [Tb, Tw] of stations) {
      const pack = stationPack(interp, G, Dh, Tb, Tw);
      const hf = evaluateSupercriticalHField([pack], { interp, Tpc: table.Tpc });
      expect(hf.lowRe).toBe(false); // both stations must exercise the TURBULENT Jackson path
      const hEngine = hf.channels[0].h[0];
      // Engine-side Nu: invert h = Nu·k_b/Dh with the ENGINE's k_b (the table's) so the comparison
      // isolates Nu. Table k_b at Tb:
      const kEngine = interp.atT(Tb).k;
      const NuEngine = (hEngine * Dh) / kEngine;

      const hand = handNu(Tb, Tw, G, Dh, table.Tpc);
      const rel = Math.abs(NuEngine - hand.Nu) / hand.Nu;
      // eslint-disable-next-line no-console
      console.log(
        `[gate-zeta] station Tb=${Tb} Tw=${Tw}: Nu_engine=${NuEngine.toFixed(3)} Nu_hand=${hand.Nu.toFixed(3)} ` +
          `rel=${(rel * 100).toFixed(3)}% (Re_b=${hand.Re_b.toFixed(0)})`,
      );
      expect(rel).toBeLessThan(0.01);
    }
  });
});
