/**
 * M10.1 — the validation-ledger byte-gate.
 *
 * For every committed case, re-solve through the SAME shared path the Node
 * generator uses (`caseRunner` + `canonicalStringify`), then assert the fresh
 * canonical text is byte-identical to the committed expected fixture. This is
 * the in-vitest half of `scripts/generate-goldens.mjs --check`; the two share
 * the canonicalizer module so their outputs cannot diverge.
 *
 * Failure UX mirrors the script (design §1.3): a mismatch whose committed
 * `engine` block differs from the current consts means the engine was bumped
 * without regenerating; a mismatch with a matching engine block means numeric
 * drift without a version bump.
 *
 * A double-solve byte-repeat per case pins that the engine path is itself
 * deterministic (no run-to-run wobble hiding behind the fixture comparison).
 *
 * Uses the real CoolProp WASM backend (`getProps`) in Node — the same backend
 * the generator loads — so the goldens are pinned to that one truth backend.
 */
import { readdirSync, readFileSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { beforeAll, describe, expect, it } from 'vitest';
import { getProps } from '../props';
import type { PropsAPI } from '../props/api';
import {
  buildExpected,
  currentEngineBlock,
  provenanceVersionBumped,
  solveCase,
  type GoldenCase,
} from './caseRunner';
import { canonicalStringify, firstJsonDiff } from './goldens';
import { SOLVEFOR_CHF_RESOLUTION_REL } from '../plate/solveFor';
import {
  checkCycleParity,
  checkPlateParity,
  type CycleParityGates,
  type PlateParityGates,
} from './parity';
import type { PlateSimResult, SystemResult } from '../types';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = path.resolve(HERE, '..', '..', '..');
const CASES_DIR = path.join(REPO_ROOT, 'validation', 'golden', 'cases');
const EXPECTED_DIR = path.join(REPO_ROOT, 'validation', 'golden', 'expected', 'wasm-cpu');

// No cases are deferred: the segmented golden landed with M11.4, so every
// committed case has a checked-in expected fixture.
const DEFERRED_CASE_IDS = new Set<string>();

function loadCase(file: string): GoldenCase {
  return JSON.parse(readFileSync(path.join(CASES_DIR, file), 'utf8')) as GoldenCase;
}

function readExpected(caseId: string): string {
  return readFileSync(path.join(EXPECTED_DIR, `${caseId}.json`), 'utf8');
}

let props: PropsAPI;
beforeAll(async () => {
  props = await getProps();
}, 120_000);

const caseFiles = readdirSync(CASES_DIR)
  .filter((f) => f.endsWith('.json'))
  .sort()
  .filter((f) => !DEFERRED_CASE_IDS.has(loadCase(f).caseId));

describe('validation ledger — golden byte-gate', () => {
  it('the 47 committed cases are all present', () => {
    // An explicit count makes a deleted case fail closed. Keep this number in sync only as part
    // of a reviewed fixture add/remove change; validation/README.md is the coverage inventory.
    // 43 -> 46 with the E12 jet-impingement effective-CHF trio (D-E12-8): two plate-flooded
    // jet cases (an uncapped CHF-bound solve-for and its cap-bound forward variant) and the
    // coupled carry-through case. The 43 pre-E12 fixtures are byte-frozen across that add.
    // 46 -> 47 with the E12γ from-cycle drive (coupled-singlestage-r290-jet-fromcycle-chf): the
    // jet's array-total flow resolved from the SOLVED cold loop at every probe of a CHF-bound
    // coupled bracket. Additive again — all 46 earlier fixtures are byte-frozen across that add.
    expect(caseFiles.length).toBe(47);
  });

  // A coupled solve-for re-solves the whole cycle AND rebuilds a 128-knot EOS SatTable for every
  // candidate (no caching in v0.5, D-V5-3), so each case is ~15-20× a single flooded solve — tens of
  // seconds. The double-solve determinism check runs the whole thing twice. Give the coupled cases a
  // wider budget than the plate/cycle default (Lane A's coupled.test.ts made the same allowance).
  const timeoutFor = (kind: string): number => (kind === 'coupled' ? 300_000 : 120_000);

  for (const file of caseFiles) {
    const gcase = loadCase(file);

    it(
      `${gcase.caseId}: fresh solve is byte-identical to the committed golden`,
      { timeout: timeoutFor(gcase.kind) },
      () => {
        const expectedText = readExpected(gcase.caseId);
        const fx = JSON.parse(expectedText) as {
          nodeMajor: number;
          platform?: string;
          engine?: Record<string, string>;
          warningCodes: string[];
          result: unknown;
        };

        // Byte identity is a PER-ENVIRONMENT promise (policy D3): cross-OS
        // builds of V8 differ by ulps in pow/log chains, so on a platform
        // other than the fixture's we certify with the SAME tolerance parity
        // gates the native port uses against these fixtures (nulls in the
        // canonical JSON behave as NaN under the checkers' isFinite guards),
        // plus warning-set identity.
        const fxPlatform = fx.platform ?? process.platform;
        if (fxPlatform !== process.platform) {
          const fresh = solveCase(gcase, props);
          expect(fresh.warningCodes).toEqual(fx.warningCodes);
          if (gcase.kind === 'cycle') {
            const report = checkCycleParity(
              fx.result as SystemResult,
              fresh.result as SystemResult,
              gcase.toleranceGates.cycle as unknown as CycleParityGates,
            );
            expect(
              report.pass,
              `cross-platform parity vs ${fxPlatform} fixture — ${JSON.stringify(report.gates)}`,
            ).toBe(true);
          } else {
            const report = checkPlateParity(
              fx.result as PlateSimResult,
              fresh.result as PlateSimResult,
              gcase.toleranceGates.plate as unknown as PlateParityGates,
            );
            expect(
              report.pass,
              `cross-platform parity vs ${fxPlatform} fixture — ${JSON.stringify(report.gates)}`,
            ).toBe(true);
          }
          return;
        }

        // Same environment: NODE_MAJOR/platform read back from the fixture so
        // the byte comparison is about numerics, not the environment (a
        // genuine Node bump is caught by the field diff).
        const actual = canonicalStringify(buildExpected(gcase, props, fx.nodeMajor, fxPlatform), 0);

        if (actual !== expectedText) {
          const committedParsed = JSON.parse(expectedText);
          const committedEngine = committedParsed.engine ?? {};
          const cur = currentEngineBlock();
          // "bumped" = the shared engine block changed OR an E7 per-path result.provenance
          // version is stale (D-E7-15 — the E7 engines version in provenance, not the block).
          const bumped =
            committedEngine.cycle !== cur.cycle ||
            committedEngine.e1 !== cur.e1 ||
            provenanceVersionBumped(committedParsed);
          const reason =
            (bumped
              ? "Engine version bumped without regenerating goldens — run 'npm run goldens:gen' and commit the reviewed fixture diff."
              : `Numeric drift at ${gcase.caseId} without an engine-version bump — either revert ` +
                'the change or bump CYCLE_ENGINE_VERSION/E1_ENGINE_VERSION and regenerate ' +
                '(docs/validation.md §Regeneration).') +
            `\nFirst diff — ${firstJsonDiff(expectedText, actual)}`;
          // Attach the guidance + exact drifting leaf, then let toBe render.
          expect(actual, reason).toBe(expectedText);
        }
        expect(actual).toBe(expectedText);
      },
    );

    it(
      `${gcase.caseId}: double-solve is byte-repeatable`,
      { timeout: timeoutFor(gcase.kind) },
      () => {
        const a = solveCase(gcase, props);
        const b = solveCase(gcase, props);
        expect(canonicalStringify(a.result, 0)).toBe(canonicalStringify(b.result, 0));
        expect(a.warningCodes).toEqual(b.warningCodes);
      },
    );
  }
});

// =============================================================================================
// E12 (D-E12-8) — FIRING PINS for the three jet-impingement fixtures.
//
// WHY THIS BLOCK EXISTS. The byte-gate above already freezes every digit of these fixtures, but a
// byte gate cannot tell "the jet credit stopped firing" from "a number moved": strip the seam and
// the fixture simply regenerates to the jet-absent bytes, and the failure reads as anonymous
// drift. That is the #52 review's disease — a gate that passes for the wrong reason. Each pin
// below is therefore a NAMED, REALIZED-VALUE claim about the committed fixture, and each is
// stated against a COUNTERFACTUAL solved here (the same case with the jet block stripped, or with
// the footprint moved off the peak-flux face) so it cannot be satisfied by a no-op credit.
//
// The counterfactuals also carry the two facts the fixtures were designed around and that a
// reader cannot recover from the bytes:
//   * NON-VACUITY — the credit really moves the answer on THIS rig (uplift x2.16 plate,
//     x2.63 coupled), so the fixture is not a jet-shaped decoration on a jet-absent number;
//   * FACE LOCALITY — the same array aimed at the far corner reproduces the jet-absent result
//     BIT-for-BIT, which is what "the ceiling rises only inside the footprint" means for a
//     whole-plate artifact. (floodedPool wets allExceptBase and this rig's die sits against the
//     x = 0 wall, so the peak submerged-face family lives on that wall — the authored 9 mm band
//     covers it; the corner does not.)
// =============================================================================================
describe('validation ledger — E12 jet fixtures actually fire', () => {
  /** Deep-copy a committed case so a counterfactual edit cannot leak into the byte-gate above. */
  const clone = (g: GoldenCase): GoldenCase => JSON.parse(JSON.stringify(g)) as GoldenCase;

  type JetBearing = { flooded?: { jet?: { target?: unknown; nozzleVelocity?: number } } };
  /** The `flooded` block of a case, plate or coupled — the ONE place the jet spec is authored. */
  const floodedOf = (g: GoldenCase): JetBearing['flooded'] => {
    const input = g.input as { flooded?: JetBearing['flooded']; plate?: JetBearing };
    return input.plate ? input.plate.flooded : input.flooded;
  };
  const stripJet = (g: GoldenCase): GoldenCase => {
    const c = clone(g);
    delete floodedOf(c)!.jet;
    return c;
  };
  /**
   * Aim the SAME array at the MIRRORED far wall — the x = 60 mm perimeter band, a submerged
   * region that is not the peak-flux family (the die is pushed against the x = 0 wall).
   *
   * It has to be the same SHAPE, not just a different place: under review A-2 the correlation's
   * A_r = N·A_n/A_s is evaluated on the credited surface, so a 12x12 mm corner would be a
   * different (and, with a 51 mm array span, an unrealizable) array. A 9 x 60 mm band on the
   * opposite wall keeps every correlation input identical and moves ONLY where the credit lands,
   * which is exactly what a face-locality witness has to hold fixed.
   */
  const aimAtFarWall = (g: GoldenCase): GoldenCase => {
    const c = clone(g);
    floodedOf(c)!.jet!.target = { x: 0.051, y: 0, w: 0.009, d: 0.06 };
    return c;
  };

  const sfOf = (r: unknown) => (r as PlateSimResult).solveForResult!;
  const codesOf = (r: unknown) => (r as PlateSimResult).warnings.map((w) => w.code);
  /**
   * The FLOODED_CHF_MARGIN percentage. Review B-1/C-1 made the sentence jet-conditional — with an
   * APPLIED credit it names the jet-informed ceiling and quotes the multiplier, without one it is
   * the byte-frozen "of Zuber CHF" text — so both arms are matched here. Matching only one arm
   * would make every pin below silently vacuous (NaN) on the other.
   */
  const marginPct = (r: unknown): number => {
    const w = (r as PlateSimResult).warnings.find((x) => x.code === 'FLOODED_CHF_MARGIN');
    const m = /peak pool flux is ([\d.]+)% of (?:Zuber CHF|the jet-informed CHF ceiling)/.exec(
      w!.message,
    );
    expect(m, `unparsed margin message: ${w!.message}`).not.toBeNull();
    return Number(m![1]);
  };

  const jetSolveFor = loadCase('plate-flooded-jet-solvefor-chf-r404a.json');
  const jetCapped = loadCase('plate-flooded-jet-capped-r404a.json');
  const jetCoupled = loadCase('coupled-singlestage-r290-jet-chf.json');

  it('plate-flooded-jet-solvefor-chf-r404a: the credit is live in the search and lands in-band', { timeout: 120_000 }, () => {
    const withJet = solveCase(jetSolveFor, props).result;
    const noJet = solveCase(stripJet(jetSolveFor), props).result;
    const s = sfOf(withJet);
    const b = sfOf(noJet);

    // Binding STAYS 'chf' — the jet raised the CHF bound, it did not hand the answer to the
    // junction limit (which would silently change what allowablePower means).
    expect(b.bindingConstraint).toBe('chf');
    expect(s.bindingConstraint).toBe('chf');
    expect(s.converged).toBe(true);
    // Realized landings on this rig. The uplift (x2.089) is the fixture's whole reason to exist.
    // Re-authored under review A-2 — a 1x7 line of 2 mm nozzles at an 8.5 mm pitch, which FITS the
    // 9 x 60 mm band (51 mm span) and whose cells tile it to within 6.8 %. The array it replaced
    // (3x3 at a 5 mm pitch) spans 10 mm into a 9 mm band and is now correctly hard-dropped.
    expect(b.allowablePower).toBe(114.453125);
    expect(s.allowablePower).toBe(239.0625);
    // Probe counts, realized and pinned (the #52 lesson): the exit fires on BOTH runs and the
    // jet did not change how the bracket is walked, only where it lands.
    expect(b.solves).toBe(12);
    expect(s.solves).toBe(12);
    // THE composition-invariant claim, on a committed fixture: the landing's own stashed chfRatio
    // — now the EFFECTIVE-CHF ratio — sits in the exit's band, measured by an exit that has never
    // heard of jets and was not edited by this arc.
    for (const pct of [marginPct(noJet), marginPct(withJet)]) {
      expect(pct / 100).toBeGreaterThan(1 - SOLVEFOR_CHF_RESOLUTION_REL);
      expect(pct / 100).toBeLessThanOrEqual(1);
    }
    // The credit was APPLIED (transfer disclosure fires) and UNCAPPED — this fixture's ceiling is
    // the correlation's own answer, which is what makes the capped fixture below a real variant.
    expect(codesOf(withJet)).toContain('JET_CHF_TRANSFER');
    expect(codesOf(withJet)).not.toContain('JET_CHF_CAPPED');
    expect(codesOf(withJet)).not.toContain('JET_CHF_DROPPED');
    expect(codesOf(noJet)).not.toContain('JET_CHF_TRANSFER');

    // FACE LOCALITY: the same array aimed at the mirrored far wall reproduces the jet-absent
    // solve BIT-for-BIT — the credit exists, applies, warns, and changes nothing off its
    // footprint. "BIT-for-BIT apart from the warning list": the far-wall run legitimately emits
    // JET_CHF_TRANSFER, so the warnings are substituted before the canonical-JSON comparison and
    // the preceding assertion is what makes that substitution honest.
    const farWall = solveCase(aimAtFarWall(jetSolveFor), props).result;
    expect(codesOf(farWall)).toContain('JET_CHF_TRANSFER');
    expect(canonicalStringify(farWall, 0)).toBe(
      canonicalStringify({ ...(noJet as object), warnings: (farWall as PlateSimResult).warnings }, 0),
    );
    expect(sfOf(farWall).allowablePower).toBe(b.allowablePower);
    // PEAK-FACE COVERAGE, stated as a pin rather than left to the fixture's provenance: the band
    // DOES contain the peak-flux face, because the credit moved the landing at all — and the
    // mirrored band does NOT, because it did not. Both directions, one rig.
    expect(s.allowablePower!).toBeGreaterThan(2 * b.allowablePower!);
  });

  it('plate-flooded-jet-capped-r404a: the printed ceiling IS the 3.0 cap, not the correlation', { timeout: 120_000 }, () => {
    const withJet = solveCase(jetCapped, props).result;
    const noJet = solveCase(stripJet(jetCapped), props).result;
    // The cap is load-bearing physics-limiting machinery here, not a safety belt: the correlation
    // asked for 3.73x at 2 m/s and the applied multiplier is EXACTLY 3.00x. The message says so,
    // verbatim, and it is byte-frozen in the fixture.
    expect(codesOf(withJet)).toContain('JET_CHF_CAPPED');
    expect((withJet as PlateSimResult).warnings.find((w) => w.code === 'JET_CHF_CAPPED')!.message).toBe(
      'jet CHF: multiplier clamped to the 3.00x cap (correlation gave 3.57x) - the ceiling claim ' +
        'is the cap, not the correlation value.',
    );
    // B-1/C-1: and the sentence a user actually reads names the ceiling it divided by. Before the
    // remediation this fixture printed "92.22% of Zuber CHF" on a rig sitting at 276.67 % of the
    // plain pool limit — the same misreading that opened this epic, in the dangerous direction.
    expect((withJet as PlateSimResult).warnings.find((w) => w.code === 'FLOODED_CHF_MARGIN')!.message).toBe(
      'peak pool flux is 92.22% of the jet-informed CHF ceiling (up to 3.00x Zuber inside the ' +
        'footprint) — fin-tip dryout risk (threshold check, not a prediction)',
    );
    // ...while the jet-absent counterfactual keeps the BYTE-FROZEN pre-E12 wording.
    expect((noJet as PlateSimResult).warnings.find((w) => w.code === 'FLOODED_CHF_MARGIN')!.message).toBe(
      'peak pool flux is 276.67% of Zuber CHF — fin-tip dryout risk (threshold check, not a prediction)',
    );
    // And the ceiling the peak walk actually divided by is that cap: the jet-absent peak ratio is
    // 3.00x the jet-enabled one on the same field (the walk's own arithmetic, read back out of
    // the two FLOODED_CHF_MARGIN percentages). A forward case, so no exit quantum is involved.
    expect(marginPct(noJet) / marginPct(withJet)).toBeCloseTo(3.0, 3);
    // Presence rule's other branch: this fixture authors no solveFor, so no solve-for readout.
    expect((withJet as PlateSimResult).solveForResult).toBeUndefined();
  });

  it('coupled-singlestage-r290-jet-chf: carryJetSpec keeps the jet through every candidate rebuild', { timeout: 600_000 }, () => {
    const withJet = solveCase(jetCoupled, props).result;
    const noJet = solveCase(stripJet(jetCoupled), props).result;
    const s = sfOf(withJet);
    const b = sfOf(noJet);
    expect(b.bindingConstraint).toBe('chf');
    expect(s.bindingConstraint).toBe('chf');
    expect(s.converged).toBe(true);
    // floodedFromLoop REBUILDS the pool spec from the re-solved cold loop at every candidate, so
    // without carryJetSpec this number would be the jet-absent one — the credit would be silently
    // dropped by the coupled path while the plate-local path kept it. Realized uplift x2.530.
    expect(b.allowablePower).toBe(96.09375);
    expect(s.allowablePower).toBe(243.125);
    expect(b.solves).toBe(14);
    expect(s.solves).toBe(14);
    expect(codesOf(withJet)).toContain('JET_CHF_TRANSFER');
    expect(codesOf(noJet)).not.toContain('JET_CHF_TRANSFER');
    // Same band claim as the plate fixture, through the coupled controller's own exit.
    for (const pct of [marginPct(noJet), marginPct(withJet)]) {
      expect(pct / 100).toBeGreaterThan(1 - SOLVEFOR_CHF_RESOLUTION_REL);
      expect(pct / 100).toBeLessThanOrEqual(1);
    }
  });

  // ===========================================================================================
  // E12γ — the FROM-CYCLE drive fixture. Same discipline as the three above: every claim is a
  // realized value stated against a counterfactual solved right here, so no pin can be satisfied
  // by a credit that silently stopped firing.
  //
  // This fixture carries TWO counterfactuals the earlier three could not:
  //   * the FIXED-VELOCITY TWIN — the identical array and footprint with the drive swapped from
  //     `fromCycle` to a literal `nozzleVelocity` equal to the RESOLVED U_n. It lands bit-for-bit
  //     on the same result, which is the arc's central claim stated as a test: the resolution
  //     changes the DRIVE and nothing else. (It is not a tautology — the from-cycle drive
  //     re-resolves at EVERY probe, against that probe's own operating point, so the two runs walk
  //     the bracket with different per-probe velocities and still land on the same power.)
  //   * a FACE-LOCALITY control that is stronger than the far-wall one: the same array moved
  //     6 mm inboard — still submerged, still credited, still disclosed, multiplier 1.44× — and
  //     the landing collapses back onto the jet-absent bytes, because the binding peak-flux face
  //     is not inside that rect.
  // ===========================================================================================
  const jetFromCycle = loadCase('coupled-singlestage-r290-jet-fromcycle-chf.json');

  /** The same array and footprint, driven by a literal nozzle velocity instead of the cycle. */
  const asFixedVelocity = (g: GoldenCase, u: number): GoldenCase => {
    const c = clone(g);
    const jet = floodedOf(c)!.jet as Record<string, unknown>;
    delete jet.fromCycle;
    delete jet.circulationRatio;
    jet.nozzleVelocity = u;
    return c;
  };
  /** Move the credited rect 6 mm inboard — off the binding peak-flux face, same shape. */
  const aimInboard = (g: GoldenCase): GoldenCase => {
    const c = clone(g);
    floodedOf(c)!.jet!.target = { x: 0.003, y: 0.015, w: 0.006, d: 0.03 };
    return c;
  };

  // E12γ review, lens 3 finding F4: the two byte-identity pins below used to substitute the
  // counterfactual's WHOLE `warnings` array into the reference before comparing, which erases
  // every message difference on both sides — not only the disclosure. The claim being made ("the
  // only difference is the JET_FLOW_FROM_CYCLE disclosure") is therefore stated here the way the
  // arc's own strongest idiom states it (coupled.test.ts (iii)): the non-warning canonical JSON
  // compared with warnings emptied on BOTH sides, plus the warnings compared as
  // code|severity|message MULTISETS with only the disclosure row filtered out.
  const warnTriples = (r: unknown): string[] =>
    (r as PlateSimResult).warnings.map((w) => `${w.code}|${w.severity}|${w.message}`).sort();
  const warnTriplesNoDisclosure = (r: unknown): string[] =>
    warnTriples(r).filter((t) => !t.startsWith('JET_FLOW_FROM_CYCLE|'));
  const disclosureCount = (r: unknown): number =>
    warnTriples(r).length - warnTriplesNoDisclosure(r).length;
  const withoutWarnings = (r: unknown): string =>
    canonicalStringify({ ...(r as object), warnings: [] }, 0);

  it(
    'coupled-singlestage-r290-jet-fromcycle-chf: the drive resolves from the solved loop, and only the drive',
    { timeout: 900_000 },
    () => {
      const withJet = solveCase(jetFromCycle, props).result;
      const noJet = solveCase(stripJet(jetFromCycle), props).result;
      const s = sfOf(withJet);
      const b = sfOf(noJet);

      // Binding stays 'chf' on both arms — the from-cycle credit raised the CHF bound, it did not
      // hand the answer to the junction limit.
      expect(b.bindingConstraint).toBe('chf');
      expect(s.bindingConstraint).toBe('chf');
      expect(s.converged).toBe(true);
      // Realized landings on this rig (jet-absent counterfactual identical to the E12 coupled
      // fixture's, which is the same plate and the same cycle). Uplift x1.5740.
      expect(b.allowablePower).toBe(96.09375);
      expect(s.allowablePower).toBe(151.25);
      expect(b.solves).toBe(14);
      expect(s.solves).toBe(12);

      // THE DISCLOSURE (R2): the resolved numbers reach the user with no result-schema change, as
      // an info-severity warning. Pinned VERBATIM — this string is the entire user-visible surface
      // of the feature, and every number in it is a realized engine value.
      expect(codesOf(withJet)).toContain('JET_FLOW_FROM_CYCLE');
      expect(codesOf(noJet)).not.toContain('JET_FLOW_FROM_CYCLE');
      const disclosure = (withJet as PlateSimResult).warnings.find(
        (w) => w.code === 'JET_FLOW_FROM_CYCLE',
      )!;
      expect(disclosure.severity).toBe('info');
      expect(disclosure.message).toBe(
        'jet flow from cycle: 5.81736e-07 m3/s array total (mdot 0.000601163 kg/s, x_in 0.425001, ' +
          'CR 1.00, rhoF 594.2 kg/m3) - nozzle velocity 0.9259 m/s.',
      );
      // The resolution formula closes ON THE MESSAGE'S OWN PRINTED NUMBERS: Q = mdot(1-x)CR/rhoF.
      const printed = /mdot ([\d.e+-]+) kg\/s, x_in ([\d.]+), CR ([\d.]+), rhoF ([\d.]+) kg\/m3/.exec(
        disclosure.message,
      )!;
      const [mdot, xIn, cr, rhoF] = printed.slice(1, 5).map(Number);
      const qMsg = Number(/jet flow from cycle: ([\d.e+-]+) m3\/s/.exec(disclosure.message)![1]);
      const unMsg = Number(/nozzle velocity ([\d.e+-]+) m\/s/.exec(disclosure.message)![1]);
      // Closure is asserted RELATIVE and at the precision the message actually prints: the four
      // inputs are rounded to six significant figures, so the identity can only close to a few
      // parts in 10^6 no matter how exact the engine's arithmetic is. Realized: 1.71e-6.
      const closed = (mdot * (1 - xIn) * cr) / rhoF;
      expect(Math.abs(closed - qMsg) / qMsg).toBeLessThan(5e-6);
      // ...and U_n = Q/(N*A_n) on the array THE FIXTURE AUTHORS — N and d read off the case file,
      // Q and U_n read off the message. (E12γ review, lens 3 finding F3: this line used to be
      // `5.81736e-7 / (5 * 0.25 * Math.PI * 0.0004 ** 2)` compared against a literal 0.9259 —
      // every operand a literal, so it could not fail for any change to the engine, to the
      // resolution, or to the fixture's own array, while its comment claimed to check exactly
      // those. The fixture's array is also pinned by value here, so reading it off the case cannot
      // make the check pass by both sides moving together.)
      const fixtureJet = floodedOf(jetFromCycle)!.jet as {
        jets: number;
        nozzleDiameter: number;
      };
      expect([fixtureJet.jets, fixtureJet.nozzleDiameter]).toEqual([5, 0.0004]);
      const unHand = qMsg / (fixtureJet.jets * 0.25 * Math.PI * fixtureJet.nozzleDiameter ** 2);
      // Both sides are printed values (Q at six significant figures, U_n at four), so the
      // agreement is at printing precision, not at machine precision.
      expect(Math.abs(unHand - unMsg) / unMsg).toBeLessThan(1e-3);

      // The credit was APPLIED, UNCAPPED and UNFLOORED — this rig's ceiling is the correlation's
      // own answer (1.70x), so the fixture is a live correlation case, not a clamp case.
      expect(codesOf(withJet)).toContain('JET_CHF_TRANSFER');
      expect(codesOf(withJet)).not.toContain('JET_CHF_CAPPED');
      expect(codesOf(withJet)).not.toContain('JET_CHF_FLOORED');
      expect(codesOf(withJet)).not.toContain('JET_CHF_DROPPED');
      expect(codesOf(noJet)).not.toContain('JET_CHF_TRANSFER');

      // R3 COMPOSITION: both arms land inside the CHF-resolution exit's own band, measured on the
      // stashed chfRatio the exit decided from — an exit this arc never touched, under a
      // multiplier that is now operating-point-dependent inside the bracket.
      for (const pct of [marginPct(noJet), marginPct(withJet)]) {
        expect(pct / 100).toBeGreaterThan(1 - SOLVEFOR_CHF_RESOLUTION_REL);
        expect(pct / 100).toBeLessThanOrEqual(1);
      }

      // THE CENTRAL CLAIM: the fixed-velocity twin at the RESOLVED U_n is bit-for-bit the same
      // solve, and the ONLY difference anywhere is the disclosure warning.
      //
      // Note on what this does and does not prove (E12γ review, lens 1 finding F7): the bit
      // identity follows STRUCTURALLY from D-E12-2 — the multiplier is applied only to the peak
      // effective flux and never feeds back into the temperature field — plus M monotone in U_n
      // and U_n monotone in P, which together force every `over` verdict, hence the whole
      // bisection ladder, to coincide. So this is a theorem the pin REGRESSES rather than a
      // coincidence it discovers: break the resolution and the from-cycle landing moves while the
      // hard-coded twin velocity does not, and this goes red. That regression value is the reason
      // it stays.
      const twin = solveCase(asFixedVelocity(jetFromCycle, 0.9258620346021083), props).result;
      expect(codesOf(twin)).toContain('JET_CHF_TRANSFER');
      // Exactly one disclosure on the from-cycle arm and none on the twin — the cardinality that
      // makes the filtered comparison below honest.
      expect(disclosureCount(withJet)).toBe(1);
      expect(disclosureCount(twin)).toBe(0);
      // (i) everything OUTSIDE the warning list is byte-identical…
      expect(withoutWarnings(twin)).toBe(withoutWarnings(withJet));
      // (ii) …and the warning lists agree as code|severity|message multisets once — and ONLY once
      // — the disclosure row is removed. The old form substituted the twin's whole `warnings`
      // array into the reference, which also erased every OTHER message difference: a
      // FLOODED_CHF_MARGIN sentence quoting a different multiplier on the two arms would have
      // passed it while the sentence above claimed the opposite.
      expect(warnTriplesNoDisclosure(twin)).toEqual(warnTriplesNoDisclosure(withJet));

      // FACE LOCALITY: move the SAME array 6 mm inboard and the landing collapses onto the
      // jet-absent bytes, even though the credit is still applied and still discloses a resolved
      // flow. "The ceiling rises only inside the footprint", stated where it bites.
      const inboard = solveCase(aimInboard(jetFromCycle), props).result;
      expect(codesOf(inboard)).toContain('JET_CHF_TRANSFER');
      expect(sfOf(inboard).allowablePower).toBe(b.allowablePower);
      // Same two-part comparison as the twin, same reason (lens 3 finding F4) — and here the
      // stronger form immediately EARNS itself. The old whole-`warnings`-array substitution let
      // this control be described as "the landing collapses onto the jet-absent bytes … the only
      // difference is the disclosure". Compared properly, the two lists differ in THREE rows, and
      // all three are legitimate:
      //   * JET_FLOW_FROM_CYCLE — the disclosure; the credit resolved, it just did not reach the
      //     binding face;
      //   * JET_CHF_TRANSFER    — same reason: the credit fired and says where it stands;
      //   * FLOODED_CHF_MARGIN  — the SAME percentage with a different provenance clause
      //     ("the jet-informed CHF ceiling (up to 1.44x Zuber inside the footprint)" vs "Zuber
      //     CHF"), which is the readout being honest about which ceiling the 99.90 % is measured
      //     against, not a moved number.
      // Everything else — and the whole numeric result — is byte-identical. Stating it this way
      // makes the pin and the claim the same statement.
      expect(disclosureCount(inboard)).toBe(1);
      expect(disclosureCount(noJet)).toBe(0);
      expect(withoutWarnings(inboard)).toBe(withoutWarnings(noJet));
      const shared = (rows: string[]): string[] =>
        rows.filter((t) => !t.startsWith('JET_') && !t.startsWith('FLOODED_CHF_MARGIN|'));
      expect(shared(warnTriples(inboard))).toEqual(shared(warnTriples(noJet)));
      // The two jet rows are the inboard arm's alone (sorted: TRANSFER before FLOW_FROM_CYCLE).
      expect(
        warnTriples(inboard)
          .filter((t) => t.startsWith('JET_'))
          .map((t) => t.split('|')[0]),
      ).toEqual(['JET_CHF_TRANSFER', 'JET_FLOW_FROM_CYCLE']);
      expect(warnTriples(noJet).filter((t) => t.startsWith('JET_'))).toEqual([]);
      // …and the CHF-margin row carries the same realized percentage on both arms, differing only
      // in which ceiling it attributes that percentage to.
      const marginRow = (r: unknown): string =>
        warnTriples(r).find((t) => t.startsWith('FLOODED_CHF_MARGIN|'))!;
      expect(marginRow(inboard)).toContain('99.90%');
      expect(marginRow(noJet)).toContain('99.90%');
      expect(marginRow(inboard)).toContain('jet-informed CHF ceiling');
      expect(marginRow(noJet)).toContain('Zuber CHF');
    },
  );
});

