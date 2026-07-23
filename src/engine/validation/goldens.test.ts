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
  it('the 33 committed cases are all present', () => {
    // Guards against a case file silently disappearing (which would make the
    // per-case loop vacuously pass). 15 pre-E7 + 3 E7α bath + 1 E7β single-phase
    // waterblock + 3 E7γ TEC cases + 2 E7ε bath cases (plate-bath-water-vac,
    // plate-bath-novec-closed; FC-72 descoped, D-E7-23 rev) + 2 E7ζ supercritical
    // sCO2 (the deterioration-hot flagship + the in-band clamp-free mild witness,
    // review physics#1) + 2 E5γ solve-for-power (plate-e0-solvefor-a100 affine,
    // plate-e1-solvefor-synthetic bisection — D-E5-6) + 2 E8α meshed-IHS goldens
    // (plate-e8-threadripper-ihs, plate-e8-a100-lidded-ihs — Gate α, D-E8-*) + 2
    // E8γ goldens (plate-e8-aeb-ihs = allExceptBase + slab pins D-E8γ-1;
    // plate-e8-flooded-ihs-r1150 = flooded + slab + EOS-only R1150 pins D-E8γ-1/2/4) + 1
    // D-V4-8 flooded solve-for CHF-binding golden (plate-flooded-solvefor-chf-r1150 —
    // allowable power is Zuber-CHF-bound, bindingConstraint 'chf', junction below the limit) + 3
    // v0.5 coupled solve-for-power goldens (D-V5-6: coupled-cascade-r404a-r1150-chf → loop-limited
    // allowable 269 W ('loop'); coupled-singlestage-loopgenerous-junction → plate-limited
    // ('junction'); coupled-loop-infeasible-at-zero → 0 W, 'loop', SOLVEFOR_LIMIT_UNREACHABLE) + 1
    // v0.5.1 sole-source turndown golden (D-V5.1: coupled-sole-source-cascade → a single die source,
    // Σothers = 0 ⇒ the zero probe is TURNDOWN not capacity, so the allowable is a POSITIVE loop bound
    // rather than the pre-fix false 0 W + FLOODED_TABLE_MISSING) + 1 v0.6 shipping-DEFAULT golden
    // (D-V6-6: coupled-sole-source-defaultvapor → the user's rig shape on floodVaporH=0, the axis the
    // pre-v0.6 suite missed; under the two-stage solve-for a positive loop-bound allowable with NO NaN)
    // + 3 E9α transient-family cases (plate-e9-tieback-constant / plate-e9-step-junction /
    // plate-e9-pulse-keyframes — ordinary kind:'plate' STEADY-SEED cases here: the web solves the
    // t=0 seed rig and byte-pins it like any plate case, while the extra native-only `transient`
    // block is marched + byte-gated by the native cryostudio::transient_golden gate; the 38
    // pre-E9 fixtures stay byte-frozen, D-E9-13 row 4)
    // + 1 E9β dynamic-pool case (plate-e9-dynpool-pulse — a floodedPool STEADY SEED the web
    // byte-pins like plate-flooded-r134a, whose native-only transient block marches the β
    // dynamic pool with a refined schedule: the N-8 pool-mode + refined-schedule tier gaps
    // close in one delegated case; the 41 prior fixtures stay byte-frozen, D-E9β-10f).
    expect(caseFiles.length).toBe(43);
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
