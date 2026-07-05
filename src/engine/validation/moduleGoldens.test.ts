/**
 * M10.4 — per-module E1 port-parity golden byte-gate.
 *
 * For every committed `validation/golden/modules/<module>/<case>.json`
 * fixture, re-run the SAME module builder (`moduleGoldens.ts`) and assert the
 * fresh canonicalized text is byte-identical to the committed file. This is
 * the in-vitest half of `scripts/export-e1-goldens.mjs --check`; the two
 * share `moduleGoldens.ts` + the M10.1 canonicalizer so their outputs cannot
 * diverge (same failure-UX pattern as `goldens.test.ts`).
 *
 * Uses the real CoolProp WASM backend (`getProps`) for the couple/R134a case
 * only — every other module builder is pure/synchronous.
 */
import { readdirSync, readFileSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { beforeAll, describe, expect, it } from 'vitest';
import { getProps } from '../props';
import type { PropsAPI } from '../props/api';
import { canonicalStringify, firstJsonDiff } from './goldens';
import {
  MODULE_NAMES,
  MODULE_SCHEMA,
  SYNC_MODULE_BUILDERS,
  buildCoupleCaseR134a,
  buildCoupleCasesSynthetic,
  engineBlock,
  type ModuleCase,
  type ModuleName,
} from './moduleGoldens';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = path.resolve(HERE, '..', '..', '..');
const MODULES_DIR = path.join(REPO_ROOT, 'validation', 'golden', 'modules');

function fixtureText(moduleName: ModuleName, c: ModuleCase): string {
  const file = {
    schema: MODULE_SCHEMA,
    module: moduleName,
    caseId: c.caseId,
    engine: engineBlock(),
    platform: process.platform,
    inputs: c.inputs,
    expected: c.expected,
    ...(c.marginWaiver ? { marginWaiver: c.marginWaiver } : {}),
  };
  return canonicalStringify(file, 0);
}

/**
 * Byte gates are a per-platform promise (policy D3): skip them when the
 * committed fixture was generated on a different OS. Cross-platform
 * regression coverage comes from the system-level tolerance certification in
 * goldens.test.ts; the native ctest consumer reads tolerance metadata (D-N7).
 */
function committedPlatform(committed: string): string | undefined {
  return (JSON.parse(committed) as { platform?: string }).platform;
}

function readCommitted(moduleName: ModuleName, caseId: string): string {
  return readFileSync(path.join(MODULES_DIR, moduleName, `${caseId}.json`), 'utf8');
}

function listCommittedCaseIds(moduleName: ModuleName): string[] {
  const dir = path.join(MODULES_DIR, moduleName);
  return readdirSync(dir)
    .filter((f) => f.endsWith('.json'))
    .map((f) => f.slice(0, -'.json'.length))
    .sort();
}

let props: PropsAPI;
beforeAll(async () => {
  props = await getProps();
}, 120_000);

describe('module goldens — byte-gate', () => {
  it('every module directory under validation/golden/modules is a known module name', () => {
    const dirs = readdirSync(MODULES_DIR, { withFileTypes: true })
      .filter((d) => d.isDirectory())
      .map((d) => d.name)
      .sort();
    expect(dirs).toEqual([...MODULE_NAMES].sort());
  });

  for (const moduleName of Object.keys(SYNC_MODULE_BUILDERS) as Array<keyof typeof SYNC_MODULE_BUILDERS>) {
    describe(moduleName, () => {
      const cases = SYNC_MODULE_BUILDERS[moduleName]();

      it('committed fixture set matches the builder\'s case IDs exactly', () => {
        expect(listCommittedCaseIds(moduleName)).toEqual(cases.map((c) => c.caseId).sort());
      });

      for (const c of cases) {
        it(`${c.caseId}: fresh build is byte-identical to the committed fixture`, (ctx) => {
          const committed = readCommitted(moduleName, c.caseId);
          if (committedPlatform(committed) !== process.platform) return ctx.skip();
          const actual = fixtureText(moduleName, c);
          if (actual !== committed) {
            const committedEngine = (JSON.parse(committed).engine ?? {}) as { e1?: string };
            const bumped = committedEngine.e1 !== engineBlock().e1;
            const reason =
              (bumped
                ? "Engine version bumped without regenerating module goldens — run 'npm run goldens:modules:gen' and commit the reviewed fixture diff."
                : `Numeric drift at ${moduleName}/${c.caseId} without an engine-version bump — either revert ` +
                  'the change or bump E1_ENGINE_VERSION and regenerate.') +
              `\nFirst diff — ${firstJsonDiff(committed, actual)}`;
            expect(actual, reason).toBe(committed);
          }
          expect(actual).toBe(committed);
        });
      }

      it('double-build is byte-repeatable (determinism guard)', () => {
        const a = SYNC_MODULE_BUILDERS[moduleName]();
        const b = SYNC_MODULE_BUILDERS[moduleName]();
        expect(a.map((c) => fixtureText(moduleName, c))).toEqual(b.map((c) => fixtureText(moduleName, c)));
      });
    });
  }

  describe('couple', () => {
    it(
      'committed fixture set matches the builder\'s case IDs exactly',
      { timeout: 120_000 },
      async () => {
        const cases = [...buildCoupleCasesSynthetic(), await buildCoupleCaseR134a(props)];
        expect(listCommittedCaseIds('couple')).toEqual(cases.map((c) => c.caseId).sort());
      },
    );

    it(
      'couple-sample-plate-synthetic: fresh build is byte-identical to the committed fixture',
      { timeout: 120_000 },
      (ctx) => {
        const [c] = buildCoupleCasesSynthetic();
        const committed = readCommitted('couple', c.caseId);
        if (committedPlatform(committed) !== process.platform) return ctx.skip();
        const actual = fixtureText('couple', c);
        if (actual !== committed) {
          expect(actual, `First diff — ${firstJsonDiff(committed, actual)}`).toBe(committed);
        }
        expect(actual).toBe(committed);
      },
    );

    it(
      'couple-sample-plate-r134a: fresh build is byte-identical to the committed fixture',
      { timeout: 120_000 },
      async (ctx) => {
        const c = await buildCoupleCaseR134a(props);
        const committed = readCommitted('couple', c.caseId);
        if (committedPlatform(committed) !== process.platform) return ctx.skip();
        const actual = fixtureText('couple', c);
        if (actual !== committed) {
          expect(actual, `First diff — ${firstJsonDiff(committed, actual)}`).toBe(committed);
        }
        expect(actual).toBe(committed);
      },
    );

    it(
      'double-build is byte-repeatable (determinism guard, synthetic table)',
      { timeout: 120_000 },
      () => {
        const [a] = buildCoupleCasesSynthetic();
        const [b] = buildCoupleCasesSynthetic();
        expect(fixtureText('couple', a)).toBe(fixtureText('couple', b));
      },
    );
  });
});
