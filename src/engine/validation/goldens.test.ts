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
    // 46 -> 47 with the E12δ partially-flooded jet case (#57): every jet fixture above authors
    // floodLevel 1, which makes the seam's `footprint ∧ submerged` composition VACUOUS in the
    // whole golden population — an all-ones submerged mask composes with anything. The 47th
    // case is the same rig at floodLevel 0.8, where the +z faces are dry and the credit must be
    // withdrawn. Additive through the sanctioned missing-file path: goldens:gen wrote exactly
    // this one file and REFUSED all 46 others, and goldens:check is byte-clean across the add.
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
//   * NON-VACUITY — the top-face credit really moves the answer on THIS rig (uplift x1.77 plate,
//     x1.93 coupled), so the fixture is not a jet-shaped decoration on a jet-absent number;
//   * EMPTY-OVERLAP SAFETY — moving the same valid array wholly off-plate hard-drops it and
//     reproduces the jet-absent solve apart from the named dropped warning.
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
  /** Move the same 30x30 mm array just beyond the plate without changing any correlation input. */
  const aimOutsidePlate = (g: GoldenCase): GoldenCase => {
    const c = clone(g);
    floodedOf(c)!.jet!.target = { x: 0.061, y: 0.015, w: 0.03, d: 0.03 };
    return c;
  };
  /**
   * E12δ (A4) — THE LOCALITY CONTROL, restored at the golden-ledger level. 13c7a1a replaced the
   * old far-wall mirrored control with the off-plate hard drop above, which proves a DIFFERENT
   * property (emptiness safety, not credit-position sensitivity): after it, nothing in the golden
   * layer distinguished "the credit landed where the peak is" from "the credit landed anywhere".
   *
   * This re-aims the array at a 10x10 mm corner patch far from the centred die, ON the plate and
   * ON its top surface, so the credit is genuinely APPLIED with a real multiplier — and the
   * reported ceiling must not move, because chfRatio is a MAX over faces and the governing face is
   * not in the footprint. A_r is evaluated on the credited surface (A-2), so the array is restated
   * for the new rect: N = 1 at a 10 mm pitch tiles 100 mm² exactly, span 0 ≤ 10 mm.
   */
  const aimAtFarCorner = (g: GoldenCase): GoldenCase => {
    const c = clone(g);
    const jet = floodedOf(c)!.jet as Record<string, unknown>;
    jet.target = { x: 0, y: 0, w: 0.01, d: 0.01 };
    jet.jets = 1;
    jet.pitch = 0.01;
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
    // Realized landings on the fully submerged, centred 3x3 top-surface array.
    expect(b.allowablePower).toBe(288.28125);
    expect(s.allowablePower).toBe(510.9375);
    // Probe counts, realized and pinned (the #52 lesson): the exit fires on both runs.
    expect(b.solves).toBe(12);
    expect(s.solves).toBe(13);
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

    // The same valid array moved wholly off-plate is withdrawn before diagnostics are published.
    const outside = solveCase(aimOutsidePlate(jetSolveFor), props).result;
    expect(codesOf(outside)).toContain('JET_CHF_DROPPED');
    expect(codesOf(outside)).not.toContain('JET_CHF_TRANSFER');
    expect(canonicalStringify(outside, 0)).toBe(
      canonicalStringify({ ...(noJet as object), warnings: (outside as PlateSimResult).warnings }, 0),
    );
    expect(sfOf(outside).allowablePower).toBe(b.allowablePower);
    expect(s.allowablePower!).toBeGreaterThan(1.5 * b.allowablePower!);

    // A4 — LOCALITY, at the ledger level. The same fixture with the array re-aimed at a far corner
    // of the SAME top surface: the credit is applied (transfer disclosure fires, no drop) and the
    // multiplier is real, yet the landing is the jet-absent landing exactly, because the governing
    // face is outside the footprint. This is the pin the off-plate control above cannot make — it
    // is the one that fails if the seam ever stops reading the mask (mutation MW6: mFace = jetM).
    const corner = solveCase(aimAtFarCorner(jetSolveFor), props).result;
    expect(codesOf(corner)).toContain('JET_CHF_TRANSFER');
    expect(codesOf(corner)).not.toContain('JET_CHF_DROPPED');
    // The credit really is worth something where it landed — a small-number accident would make
    // the equality below vacuous. Read out of the message's own jet-informed arm.
    const cornerM = Number(
      /up to ([\d.]+)x Zuber inside the footprint/.exec(
        (corner as PlateSimResult).warnings.find((w) => w.code === 'FLOODED_CHF_MARGIN')!.message,
      )![1],
    );
    expect(cornerM).toBeGreaterThan(1.5);
    expect(sfOf(corner).allowablePower).toBe(b.allowablePower);
    expect(sfOf(corner).solves).toBe(b.solves);
  });

  // E12δ (#57) — the 47th case: the same rig at floodLevel 0.8. Its whole reason for existing is
  // that the other three jet fixtures author floodLevel 1, where the submerged mask is all-ones
  // and the seam's `footprint ∧ submerged` composition cannot be observed at all.
  const jetPartial = loadCase('plate-flooded-jet-partialflood-r404a.json');

  it('plate-flooded-jet-partialflood-r404a: dry +z faces withdraw the credit, and say so', { timeout: 120_000 }, () => {
    const withJet = solveCase(jetPartial, props).result;
    const noJet = solveCase(stripJet(jetPartial), props).result;
    // Realized landing, jet-absent and jet-authored: the SAME number. On this 8 mm plate at
    // floodLevel 0.8 the liquid line sits below every +z cell centre, so the eligible set is empty
    // however the target is aimed, and the credit is withdrawn before any advisory is built.
    expect(sfOf(noJet).allowablePower).toBe(243.75);
    expect(sfOf(withJet).allowablePower).toBe(243.75);
    expect(sfOf(withJet).solves).toBe(12);
    expect(sfOf(withJet).bindingConstraint).toBe('chf');
    // The whole result — every voxel, every scalar — is the jet-absent result plus the drop row.
    expect(canonicalStringify(withJet, 0)).toBe(
      canonicalStringify({ ...(noJet as object), warnings: (withJet as PlateSimResult).warnings }, 0),
    );
    expect((withJet as PlateSimResult).warnings.find((w) => w.code === 'JET_CHF_DROPPED')!.message).toBe(
      'jet CHF: no jet credit applied (targetNoOverlap) - the effective ceiling stays at the ' +
        'Zuber value everywhere.',
    );
    for (const code of ['JET_CHF_TRANSFER', 'JET_CHF_CAPPED', 'JET_CHF_OVERRIDE', 'JET_CHF_FLOORED']) {
      expect(codesOf(withJet)).not.toContain(code);
    }
    // ...and the margin sentence is the BYTE-FROZEN Zuber arm, identical to the jet-absent run.
    const marginOf = (r: unknown) =>
      (r as PlateSimResult).warnings.find((w) => w.code === 'FLOODED_CHF_MARGIN')!.message;
    expect(marginOf(withJet)).toBe(marginOf(noJet));
    expect(marginOf(withJet)).toContain('% of Zuber CHF');
  });

  it('plate-flooded-jet-capped-r404a: the printed ceiling IS the 3.0 cap, not the correlation', { timeout: 120_000 }, () => {
    const withJet = solveCase(jetCapped, props).result;
    const noJet = solveCase(stripJet(jetCapped), props).result;
    // The cap is load-bearing physics-limiting machinery here, not a safety belt: the correlation
    // asked for 3.08x at 2 m/s and the applied multiplier is EXACTLY 3.00x. The message says so,
    // verbatim, and it is byte-frozen in the fixture.
    expect(codesOf(withJet)).toContain('JET_CHF_CAPPED');
    expect((withJet as PlateSimResult).warnings.find((w) => w.code === 'JET_CHF_CAPPED')!.message).toBe(
      'jet CHF: multiplier clamped to the 3.00x cap (correlation gave 3.08x) - the ceiling claim ' +
        'is the cap, not the correlation value.',
    );
    // B-1/C-1: and the sentence a user actually reads names the ceiling it divided by. Before the
    // remediation this fixture would have described a cap-limited run sitting at 281.94 % of the
    // plain pool limit as a percentage "of Zuber CHF" — the same misreading that opened this epic,
    // in the dangerous direction.
    expect((withJet as PlateSimResult).warnings.find((w) => w.code === 'FLOODED_CHF_MARGIN')!.message).toBe(
      'peak pool flux is 93.98% of the jet-informed CHF ceiling (up to 3.00x Zuber inside the ' +
        'footprint) — fin-tip dryout risk (threshold check, not a prediction)',
    );
    // ...while the jet-absent counterfactual keeps the BYTE-FROZEN pre-E12 wording.
    expect((noJet as PlateSimResult).warnings.find((w) => w.code === 'FLOODED_CHF_MARGIN')!.message).toBe(
      'peak pool flux is 281.94% of Zuber CHF — fin-tip dryout risk (threshold check, not a prediction)',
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
    // dropped by the coupled path while the plate-local path kept it. Realized uplift x1.929.
    expect(b.allowablePower).toBe(264.375);
    expect(s.allowablePower).toBe(510);
    expect(b.solves).toBe(14);
    expect(s.solves).toBe(15);
    expect(codesOf(withJet)).toContain('JET_CHF_TRANSFER');
    expect(codesOf(noJet)).not.toContain('JET_CHF_TRANSFER');
    // Same band claim as the plate fixture, through the coupled controller's own exit.
    for (const pct of [marginPct(noJet), marginPct(withJet)]) {
      expect(pct / 100).toBeGreaterThan(1 - SOLVEFOR_CHF_RESOLUTION_REL);
      expect(pct / 100).toBeLessThanOrEqual(1);
    }
  });
});
