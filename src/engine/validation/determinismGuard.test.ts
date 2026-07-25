/**
 * M10.1 — determinism grep-guard (design §1.5, folds in the never-implemented
 * M8.5 guard per drift item D-4).
 *
 * The truth backends must be byte-identical per backend; a stray `Date.now`,
 * `Math.random`, or `navigator.hardwareConcurrency` in the solver paths would
 * poison that. So would a locale-dependent formatter: engine warning MESSAGES
 * are byte-serialized into the golden fixtures, so a `toLocaleString()` with no
 * locale argument renders "1,000,000,000" on an en-US host and "1.000.000.000"
 * on a de-DE one, and the committed fixture only reproduces on the machine that
 * froze it. Use `formatCount` (`src/engine/format.ts`) instead. This test
 * statically scans every non-test source file under
 * `src/engine/{cycle,plate,worker,validation,coupled}`, plus the engine-root
 * modules in `GUARDED_ROOT_FILES` and the mirrored platelab modules in
 * `GUARDED_FILES`, and fails if any of those tokens appear in live code
 * (comments are stripped first, so a token named in a comment — e.g. "no
 * Date.now here" — does not trip the guard).
 *
 * The validation module itself sits on the generator's output path, so it is
 * scanned too.
 */
import { readdirSync, readFileSync, statSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { describe, expect, it } from 'vitest';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const ENGINE_ROOT = path.resolve(HERE, '..'); // src/engine

/** Directories whose live code must be determinism-clean. */
const GUARDED_DIRS = ['cycle', 'plate', 'worker', 'validation', 'coupled'].map((d) =>
  path.join(ENGINE_ROOT, d),
);

/**
 * Mirrored presentation-math modules OUTSIDE src/engine (section-slice review
 * math MINOR-3): these are pure, deterministic, and byte-gated against their
 * native twins (sliceStreamlines.parity.json), so a stray Date.now/Math.random
 * would poison the cross-engine gate exactly like a solver source. Listed
 * file-by-file — NOT the whole src/ui/platelab directory — because the .tsx
 * components there legitimately touch browser APIs.
 */
const GUARDED_FILES = ['slice.ts', 'streamlines.ts'].map((f) =>
  path.resolve(ENGINE_ROOT, '..', 'ui', 'platelab', f),
);

/**
 * Root-level engine modules. `GUARDED_DIRS` lists SUBdirectories only, so
 * `format.ts` — which owns the locale contract the bans below exist to enforce
 * — would otherwise be the one file where a regression to `Intl` formatting is
 * invisible.
 */
const GUARDED_ROOT_FILES = ['format.ts'].map((f) => path.join(ENGINE_ROOT, f));

/**
 * Forbidden runtime non-determinism sources. The `toLocale*` family covers
 * host-locale-dependent formatting (`toLocaleString`, and the Turkish-dotless-i
 * hazard in `toLocaleLowerCase` / `toLocaleUpperCase`); the `Intl.` ban covers
 * building the same dependency by hand.
 *
 * An explicit locale tag is NOT a sufficient fix in engine code, for three
 * reasons: (a) a Node built `--without-intl` degrades `toLocaleString` to
 * `String(n)` whatever tag is passed; (b) ICU/CLDR revisions move the bytes of
 * option-bearing formats between Node majors; (c) the C++ mirror has no `Intl`
 * at all, which is why `native/libs/app/src/units.cpp` hand-rolls
 * `groupInteger`. So the engine formats with pure string arithmetic
 * (`src/engine/format.ts`) and the presentation boundary (`src/ui/units.ts`)
 * owns the `Intl` lane.
 *
 * The `Intl` pattern requires a call paren so type-only positions such as
 * `let f: Intl.NumberFormat` — erased at runtime, zero determinism risk — do
 * not trip it. The ban stays absolute at call sites.
 */
const FORBIDDEN: ReadonlyArray<{ pattern: RegExp; why: string }> = [
  { pattern: /\bMath\.random\b/, why: 'run-to-run randomness' },
  { pattern: /\bDate\.now\b/, why: 'wall-clock time' },
  { pattern: /\bnavigator\.hardwareConcurrency\b/, why: 'host CPU count' },
  {
    pattern: /\.toLocale[A-Za-z]*\s*\(/,
    why: 'host-locale formatting (use formatCount from src/engine/format.ts)',
  },
  {
    pattern: /\bIntl\.[A-Za-z]+\s*\(/,
    why: 'host-locale formatting via Intl — engine code has no Intl lane; use formatCount',
  },
];

function listSourceFiles(dir: string): string[] {
  const out: string[] = [];
  for (const entry of readdirSync(dir)) {
    const full = path.join(dir, entry);
    if (statSync(full).isDirectory()) {
      out.push(...listSourceFiles(full));
      continue;
    }
    if (!entry.endsWith('.ts')) continue;
    if (entry.endsWith('.test.ts')) continue; // tests may use timers/randomness
    out.push(full);
  }
  return out;
}

/**
 * Strip line comments (`// …`) and block comments (`/* … *​/`) so a forbidden
 * token mentioned in prose does not trip the guard. Deliberately simple: it
 * does not model strings/regex-literals, which is safe here because the
 * forbidden tokens never legitimately appear inside a string literal in engine
 * code, and a false negative (missing a real use hidden in a string) is not a
 * determinism risk this guard is meant to catch.
 */
function stripComments(src: string): string {
  return src.replace(/\/\*[\s\S]*?\*\//g, '').replace(/\/\/[^\n]*/g, '');
}

describe('determinism guard', () => {
  const files = [
    ...GUARDED_DIRS.flatMap((d) => listSourceFiles(d)),
    ...GUARDED_ROOT_FILES,
    ...GUARDED_FILES,
  ];

  it('scans a non-trivial set of engine source files', () => {
    // If globbing silently found nothing the per-file loop would be vacuous.
    expect(files.length).toBeGreaterThan(20);
  });

  it('the explicitly guarded files (engine root + platelab pure modules) exist (a rename must update this guard)', () => {
    for (const f of [...GUARDED_ROOT_FILES, ...GUARDED_FILES]) {
      expect(statSync(f).isFile()).toBe(true);
    }
  });

  for (const file of files) {
    const rel = path.relative(ENGINE_ROOT, file);
    it(`${rel} is free of runtime non-determinism`, () => {
      const code = stripComments(readFileSync(file, 'utf8'));
      for (const { pattern, why } of FORBIDDEN) {
        const m = pattern.exec(code);
        expect(
          m,
          `${rel} uses ${m?.[0] ?? pattern.source} outside a comment — it leaks ${why} into ` +
            'engine solver + generator-output paths, which the determinism rulebook forbids.',
        ).toBeNull();
      }
    });
  }
});
