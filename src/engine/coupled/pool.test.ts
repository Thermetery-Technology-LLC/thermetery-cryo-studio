import { readFileSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { describe, expect, it } from 'vitest';
import type {
  FloodedJetSpec,
  FloodedPoolSpec,
  LoopResult,
  PlateSimInput,
  SatTable,
  StatePoint,
} from '../types';
import {
  JET_FLOW_FROM_CYCLE,
  type CarriedJetSpec,
  carryJetSpec,
  floodedFromLoop,
} from './poolMapping';

/** Repo root, for the E7δ-idiom source-reading pin at the bottom of this file. */
const REPO_ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..', '..');

const loop = {
  refrigerant: 'R134a',
  Pe: 250_000,
  massFlow: 0.02,
  charge: {
    items: [
      { segment: 'evaporator', mass: 0.01 },
      { segment: 'suction', mass: 0.02 },
      { segment: 'condenser', mass: 0.03 },
    ],
  },
} as LoopResult;

describe('coupled pool mapping', () => {
  it('keeps chargeInverse absent unless a positive commanded charge and loop charge are supplied', () => {
    const flooded = floodedFromLoop(loop, undefined);

    expect(flooded).toEqual({ refrigerant: 'R134a', pressure: 250_000 });
    expect('chargeInverse' in flooded).toBe(false);
  });

  it('maps only the external inventory when chargeInverse is requested', () => {
    expect(floodedFromLoop(loop, 0.5)).toEqual({
      refrigerant: 'R134a',
      pressure: 250_000,
      chargeInverse: {
        commandedKg: 0.5,
        externalInventoryKg: 0.05,
        mdotTotal: 0.02,
      },
    });
  });
});

// ---------------------------------------------------------------------------------------------
// E12γ (R1/R2) — the FROM-CYCLE drive resolution, at the unit level.
//
// This is the arithmetic and the refusal TABLE, exercised without CoolProp and without a plate
// solve: the coupled suite proves the resolution happens at all three sites on a real rig and
// reproduces the native realized values, and this proves the rule it applies. Every number below
// is closed-form by hand — the synthetic table's knots sit exactly on the queried pressures, so
// ρf(P) is a table value, not an interpolation the reader has to trust.
//
// Native twin: cryo::coupled::resolveJetFromCycle (coupled.cpp), pinned there through
// coupled_test.cpp (n3) — the native suite has no CoolProp-free unit seam for it.
// ---------------------------------------------------------------------------------------------

/** Four knots, factor-2 log-spaced, with rhoF a DIFFERENT value at each: a resolution that reads
 *  ρf at the wrong pressure lands on a different number rather than the same one. */
function jetTable(): SatTable {
  const P = new Float64Array([1e5, 2e5, 4e5, 8e5]);
  const c = (...v: number[]) => new Float64Array(v);
  const flat = (v: number) => new Float64Array([v, v, v, v]);
  return {
    fluid: 'TESTFLUID',
    Pcrit: 4e6,
    Tcrit: 374,
    molarMass: 0.102,
    P,
    Tbubble: flat(250),
    Tdew: flat(250),
    hF: flat(200_000),
    hG: flat(400_000),
    rhoF: c(600, 500, 400, 300),
    rhoG: flat(10),
    muF: flat(2e-4),
    muG: flat(1e-5),
    kF: flat(0.09),
    kG: flat(0.012),
    cpF: flat(1400),
    cpG: flat(900),
    sigma: flat(0.01),
  };
}

const inletPoint = (quality: number | null): StatePoint => ({
  id: '4',
  label: 'Evaporator inlet',
  P: 2e5,
  T: 250,
  h: 250_000,
  s: 1000,
  rho: 400,
  quality,
});
const suctionPoint = (): StatePoint => ({
  id: '1',
  label: 'Suction',
  P: 2e5,
  T: 260,
  h: 400_000,
  s: 1800,
  rho: 10,
  quality: null, // superheated — the native twin's N2 mutant rides exactly this
});

/** A solved cold loop with mdot 0.02 kg/s arriving 25 % flashed. */
function coldLoop(quality: number | null = 0.25, massFlow = 0.02): LoopResult {
  return { refrigerant: 'TESTFLUID', Pe: 2e5, massFlow, statePoints: [suctionPoint(), inletPoint(quality)] } as LoopResult;
}

const fromCycleJet = (over?: Partial<FloodedJetSpec>): FloodedJetSpec => ({
  jets: 1,
  nozzleDiameter: 1e-3,
  pitch: 20e-3,
  standoff: 2e-3,
  target: { x: 0, y: 0, w: 0.02, d: 0.02 },
  fromCycle: true,
  ...over,
});

const inputWith = (jet: FloodedJetSpec | undefined): PlateSimInput =>
  ({ flooded: jet ? { refrigerant: 'TESTFLUID', pressure: 2e5, jet } : { refrigerant: 'TESTFLUID', pressure: 2e5 } }) as PlateSimInput;

/** The cycle-derived candidate pool the carry site is handed (pressure 2e5 ⇒ rhoF 500). */
const candidatePool = (pressure = 2e5): FloodedPoolSpec => ({ refrigerant: 'TESTFLUID', pressure });

describe('E12γ from-cycle jet resolution (coupled/poolMapping)', () => {
  // Q = mdot·(1 − x_in)·CR/ρf = 0.02 · 0.75 · 1 / 500 = 3e-5 m³/s exactly.
  const Q_CR1 = (0.02 * 0.75 * 1) / 500;

  it('resolves Q = mdot·(1 − x_in)·CR/rhoF and REWRITES the drive to an ordinary flow', () => {
    const jet = fromCycleJet();
    const { flooded, disclosure } = carryJetSpec(candidatePool(), inputWith(jet), coldLoop(), jetTable());
    // The rewrite: an ORDINARY flow-driven spec. `fromCycle` gone (it was satisfied) and
    // `circulationRatio` gone (it was CONSUMED into the flow — leaving it would put the runtime
    // spec in the state every design-file reader calls malformed).
    expect(flooded.jet!.volumetricFlow).toBe(Q_CR1);
    expect(flooded.jet!.fromCycle).toBeUndefined();
    expect(flooded.jet!.circulationRatio).toBeUndefined();
    expect(flooded.jet!.nozzleVelocity).toBeUndefined();
    expect(disclosure).toBeDefined();
  });

  it('takes rhoF at the POOL pressure, not at a fixed one', () => {
    // Same loop, same mdot, same x_in — only the candidate pool moves, from a knot where rhoF is
    // 500 to one where it is 400. Q must move by exactly 500/400.
    const a = carryJetSpec(candidatePool(2e5), inputWith(fromCycleJet()), coldLoop(), jetTable());
    const b = carryJetSpec(candidatePool(4e5), inputWith(fromCycleJet()), coldLoop(), jetTable());
    expect(a.flooded.jet!.volumetricFlow).toBe((0.02 * 0.75) / 500);
    expect(b.flooded.jet!.volumetricFlow).toBe((0.02 * 0.75) / 400);
    expect(a.disclosure!.message).toContain('rhoF 500 kg/m3');
    expect(b.disclosure!.message).toContain('rhoF 400 kg/m3');
  });

  it('LIQUID-ONLY CREDIT: the resolved flow is exactly (1 − x_in) of the flash-ignoring flow', () => {
    const flashed = carryJetSpec(candidatePool(), inputWith(fromCycleJet()), coldLoop(0.25), jetTable());
    const dry = carryJetSpec(candidatePool(), inputWith(fromCycleJet()), coldLoop(0), jetTable());
    expect(dry.flooded.jet!.volumetricFlow).toBe(0.02 / 500); // x_in = 0 ⇒ the full mass flow
    // The realized shortfall, not a direction: the ratio IS (1 − x_in). Compared at 1e-15 rather
    // than bit-equal because the two products associate the same three factors differently
    // (mdot·(1−x)/ρf vs mdot/ρf), which is a last-ulp difference and nothing else.
    const liquidFraction = flashed.flooded.jet!.volumetricFlow! / dry.flooded.jet!.volumetricFlow!;
    expect(Math.abs(liquidFraction - 0.75)).toBeLessThanOrEqual(1e-15);
    // …and the direction: a two-phase inlet buys a SMALLER credit, which is the conservative side
    // for a ceiling.
    expect(flashed.flooded.jet!.volumetricFlow!).toBeLessThan(dry.flooded.jet!.volumetricFlow!);
  });

  // --- the circulationRatio table ------------------------------------------------------------
  it('circulationRatio: absent ⇒ the 1.0 floor; present ⇒ an EXACT linear scale', () => {
    for (const cr of [1, 2.5, 3.5, 10]) {
      const r = carryJetSpec(candidatePool(), inputWith(fromCycleJet({ circulationRatio: cr })), coldLoop(), jetTable());
      expect([cr, r.flooded.jet!.volumetricFlow]).toStrictEqual([cr, Q_CR1 * cr]);
      expect(r.disclosure!.message).toContain(`CR ${cr.toFixed(2)}`);
    }
    // Absent is not "no CR": it is the CONSERVATIVE FLOOR, disclosed as 1.00 rather than omitted.
    const bare = carryJetSpec(candidatePool(), inputWith(fromCycleJet()), coldLoop(), jetTable());
    expect(bare.flooded.jet!.volumetricFlow).toBe(Q_CR1);
    expect(bare.disclosure!.message).toContain('CR 1.00');
  });

  // --- the refusal table ---------------------------------------------------------------------
  // Every row here LEAVES THE DRIVE AS AUTHORED and discloses nothing. That is not silence: the
  // plate engine's 'fromCycleUnresolved' backstop then withdraws the credit and names the reason
  // (pinned at the seam in plate/flooded/jetSeam.test.ts). A refusal that instead invented a flow
  // would produce the LARGEST credit on the least-understood case.
  const refusals: ReadonlyArray<readonly [string, () => CarriedJetSpec<FloodedPoolSpec>]> = [
    [
      'no solved cold loop (the seed-pool candidate)',
      () => carryJetSpec(candidatePool(), inputWith(fromCycleJet()), undefined, jetTable()),
    ],
    ['no saturation table', () => carryJetSpec(candidatePool(), inputWith(fromCycleJet()), coldLoop(), null)],
    [
      'the evaporator-inlet quality is null (subcooled / superheated / a property failure)',
      () => carryJetSpec(candidatePool(), inputWith(fromCycleJet()), coldLoop(null), jetTable()),
    ],
    [
      'there is no state point "4" at all',
      () =>
        carryJetSpec(
          candidatePool(),
          inputWith(fromCycleJet()),
          { refrigerant: 'TESTFLUID', Pe: 2e5, massFlow: 0.02, statePoints: [suctionPoint()] } as LoopResult,
          jetTable(),
        ),
    ],
    [
      'a non-positive mass flow',
      () => carryJetSpec(candidatePool(), inputWith(fromCycleJet()), coldLoop(0.25, 0), jetTable()),
    ],
    [
      'a non-finite mass flow',
      () => carryJetSpec(candidatePool(), inputWith(fromCycleJet()), coldLoop(0.25, Number.NaN), jetTable()),
    ],
    [
      'a fully-flashed inlet (x_in = 1 ⇒ no liquid to jet)',
      () => carryJetSpec(candidatePool(), inputWith(fromCycleJet()), coldLoop(1), jetTable()),
    ],
    ...([
      ['circulationRatio just below the closed lower endpoint', 0.999],
      ['circulationRatio just above the closed upper endpoint', 10.0001],
      ['circulationRatio NaN', Number.NaN],
      ['circulationRatio positive infinity', Number.POSITIVE_INFINITY],
      ['circulationRatio negative infinity', Number.NEGATIVE_INFINITY],
    ] as const).map(
      ([why, circulationRatio]) =>
        [
          why,
          () =>
            carryJetSpec(
              candidatePool(),
              inputWith(fromCycleJet({ circulationRatio })),
              coldLoop(),
              jetTable(),
            ),
        ] as const,
    ),
  ];
  for (const [why, run] of refusals) {
    it(`REFUSES rather than guessing: ${why}`, () => {
      const { flooded, disclosure } = run();
      expect(disclosure).toBeUndefined(); // nothing was resolved, so nothing is reported
      expect(flooded.jet!.fromCycle).toBe(true); // the drive is LEFT AS AUTHORED for the backstop
      expect(flooded.jet!.volumetricFlow).toBeUndefined(); // and no flow was invented
    });
  }

  it('the labeled escape hatch SUPPRESSES resolution entirely', () => {
    // An override bypasses the correlation, so the drive is never read — a flow resolved here
    // would determine nothing, and disclosing a number that determined nothing is a report the
    // product cannot stand behind. This also makes fromCycle + override behave IDENTICALLY
    // coupled and plate-local.
    const { flooded, disclosure } = carryJetSpec(
      candidatePool(),
      inputWith(fromCycleJet({ chfMultiplier: 2.0 })),
      coldLoop(),
      jetTable(),
    );
    expect(disclosure).toBeUndefined();
    expect(flooded.jet!.fromCycle).toBe(true);
    expect(flooded.jet!.volumetricFlow).toBeUndefined();
    expect(flooded.jet!.chfMultiplier).toBe(2.0);
  });

  it('an AUTHORED drive is carried untouched and discloses nothing', () => {
    const authored = { ...fromCycleJet(), fromCycle: undefined, volumetricFlow: 7e-5 };
    const { flooded, disclosure } = carryJetSpec(candidatePool(), inputWith(authored), coldLoop(), jetTable());
    expect(disclosure).toBeUndefined();
    expect(flooded.jet!.volumetricFlow).toBe(7e-5); // not re-derived from the cycle
    // A jet-less pool is byte-identical to the pre-E12 path: the SAME object comes back.
    const bare = candidatePool();
    expect(carryJetSpec(bare, inputWith(undefined), coldLoop(), jetTable())).toStrictEqual({
      flooded: bare,
      disclosure: undefined,
    });
  });

  it('NEVER mutates the caller’s input spec — every probe re-resolves from its own operating point', () => {
    // The web candidate is built by spread, so the jet block would be SHARED with the user's input
    // if it were not cloned. Rewriting it in place would clear `fromCycle` on the input itself, and
    // the second probe of a solve-for would then find an authored flow and silently reuse the FIRST
    // probe's operating point for the rest of the search. Native gets this free from value
    // semantics; here it is a pin.
    const jet = fromCycleJet();
    const input = inputWith(jet);
    const first = carryJetSpec(candidatePool(), input, coldLoop(0.25, 0.02), jetTable());
    expect(jet.fromCycle).toBe(true); // the ORIGINAL is untouched…
    expect(jet.volumetricFlow).toBeUndefined();
    // …so a second carry at a DIFFERENT operating point resolves that point's own flow.
    const second = carryJetSpec(candidatePool(), input, coldLoop(0.25, 0.04), jetTable());
    expect(first.flooded.jet!.volumetricFlow).toBe(Q_CR1);
    expect(second.flooded.jet!.volumetricFlow).toBe(2 * Q_CR1);
  });

  it('the R2 disclosure is one INFO warning carrying every realized number, byte for byte', () => {
    const { disclosure } = carryJetSpec(
      candidatePool(),
      inputWith(fromCycleJet({ circulationRatio: 2.5 })),
      coldLoop(),
      jetTable(),
    );
    expect(disclosure!.code).toBe(JET_FLOW_FROM_CYCLE);
    expect(disclosure!.code).toBe('JET_FLOW_FROM_CYCLE'); // the registry row's literal spelling
    // INFO because nothing went wrong: this is a disclosure of a DERIVED quantity actually used,
    // the COOPER_RANGE / JET_CHF_TRANSFER precedent. A 'warning' here would cry wolf on every
    // correctly-configured from-cycle run.
    expect(disclosure!.severity).toBe('info');
    // Q = 0.02·0.75·2.5/500 = 7.5e-5; U_n = Q/(1·π·(1 mm)²/4) = 95.4929658551372 m/s.
    // The message is byte-identical to the native snprintf twin (coupled.cpp), conversion for
    // conversion: %.6g / %.6f / %.2f / %.6g / %.4g.
    expect(disclosure!.message).toBe(
      'jet flow from cycle: 7.5e-05 m3/s array total (mdot 0.02 kg/s, x_in 0.250000, CR 2.50, ' +
        'rhoF 500 kg/m3) - nozzle velocity 95.49 m/s.',
    );
    // x_in prints SIX decimals precisely so a reader can close Q = mdot·(1−x)·CR/ρf by hand off
    // the printed message; at the two or three a human needs, that arithmetic stops closing.
    expect(disclosure!.message).toContain('x_in 0.250000');
  });

  // ── R2 CROSS-ENGINE FORMAT PARITY (E12γ review, lens 3 finding F2) ────────────────────────────
  //
  // The pin above freezes the disclosure's bytes on the WEB side, and coupled_test.cpp freezes
  // them on the native side — but nothing compared the two. The native coupled gate blanks warning
  // MESSAGES by construction (`actW.emplace_back(w.code, std::string())`,
  // coupled_golden_test.cpp), and coupled.cpp says so itself: "the text is report-only and never a
  // parity gate". So a one-sided `%.6g` -> `%.5g` edit, or a reworded skeleton, shipped silently
  // while both single-engine pins stayed green — even though both commit messages and the artifact
  // claim the two messages are "byte-identical, conversion for conversion".
  //
  // This closes it with the E7δ source-reading idiom the arc already uses in
  // src/ui/platelab/platePanelModel.test.ts: read BOTH emitters' sources, decompose each into
  // (literal skeleton, conversion sequence), and compare. The formatter itself is separately
  // pinned against the C reference by format.test.ts's 83-row differential table; this pins the
  // two CALL SITES, which is the half that was missing.
  it('E12gamma (R2): both engines emit the disclosure with the SAME conversion sequence', () => {
    /** Join a run of adjacent C/JS string literals (juxtaposition or `+`) starting at `from`. */
    const joinAdjacent = (source: string, from: number, quote: '"' | '`'): string => {
      const re = new RegExp(`${quote}((?:[^${quote}\\\\]|\\\\.)*)${quote}`, 'g');
      re.lastIndex = from;
      let joined = '';
      let end = from;
      for (let m = re.exec(source); m !== null; m = re.exec(source)) {
        // Stop at the first literal that is not adjacent — only whitespace and a JS `+` may sit
        // between two pieces of ONE message.
        if (joined !== '' && !/^[\s+]*$/.test(source.slice(end, m.index))) break;
        joined += m[1];
        end = m.index + m[0].length;
      }
      return joined;
    };

    const nativeSrc = readFileSync(
      path.join(REPO_ROOT, 'native/libs/coupled/src/coupled.cpp'),
      'utf8',
    );
    const nativeAt = nativeSrc.indexOf('"jet flow from cycle: ');
    expect(nativeAt, 'the native disclosure format string moved').toBeGreaterThan(-1);
    const nativeFormat = joinAdjacent(nativeSrc, nativeAt, '"');

    const webSrc = readFileSync(path.join(REPO_ROOT, 'src/engine/coupled/poolMapping.ts'), 'utf8');
    const webAt = webSrc.indexOf('`jet flow from cycle: ');
    expect(webAt, 'the web disclosure template moved').toBeGreaterThan(-1);
    const webTemplate = joinAdjacent(webSrc, webAt, '`');

    // Native: `%.<p><g|f>` conversions, and the prose between them.
    const nativeConv = nativeFormat.match(/%\.\d+[gf]/g) ?? [];
    const nativeProse = nativeFormat.split(/%\.\d+[gf]/);

    // Web: `${…}` substitutions, each mapped back to the C conversion it must stand for.
    const webExpr = (webTemplate.match(/\$\{[^}]*\}/g) ?? []).map((s) => s.slice(2, -1).trim());
    const webProse = webTemplate.split(/\$\{[^}]*\}/);
    const webConv = webExpr.map((expr) => {
      const g = /^formatG\(\s*[A-Za-z_$][\w$]*\s*,\s*(\d+)\s*\)$/.exec(expr);
      if (g) return `%.${g[1]}g`; // formatG IS %g — that is why it exists (format.ts)
      const f = /^[A-Za-z_$][\w$]*\.toFixed\(\s*(\d+)\s*\)$/.exec(expr);
      if (f) return `%.${f[1]}f`; // Number#toFixed IS %f at the precisions we use
      return `UNRECOGNIZED(${expr})`;
    });

    // Every substitution must be one of the two recognized conversion idioms — otherwise the
    // comparison below could pass by both sides being equally unreadable.
    expect(webConv.filter((c) => c.startsWith('UNRECOGNIZED'))).toEqual([]);
    expect(webConv.length).toBe(6);

    // (i) the same conversions, in the same order: Q, mdot, x_in, CR, rhoF, U_n.
    expect(webConv).toEqual(nativeConv);
    expect(nativeConv).toEqual(['%.6g', '%.6g', '%.6f', '%.2f', '%.6g', '%.4g']);

    // (ii) …and the same prose around them, so a one-sided reword of the skeleton (the defect that
    // put the spec's draft "-> Un" wording into two UI pins) fails here too.
    expect(webProse).toEqual(nativeProse);
    expect(nativeProse[0]).toBe('jet flow from cycle: ');
    expect(nativeProse[nativeProse.length - 1]).toBe(' m/s.');
  });
});
