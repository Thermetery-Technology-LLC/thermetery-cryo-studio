/**
 * M10.1 — determinism grep-guard (design §1.5, folds in the never-implemented
 * M8.5 guard per drift item D-4).
 *
 * The truth backends must be byte-identical per backend; a stray `Date.now`,
 * `Math.random`, or `navigator.hardwareConcurrency` in the solver paths would
 * poison that. This test statically scans every non-test source file under
 * `src/engine/{cycle,plate,worker}` and fails if any of those tokens appear in
 * live code (comments are stripped first, so a token named in a comment — e.g.
 * "no Date.now here" — does not trip the guard).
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

/** Forbidden runtime non-determinism sources. */
const FORBIDDEN = [/\bMath\.random\b/, /\bDate\.now\b/, /\bnavigator\.hardwareConcurrency\b/];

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
  const files = [...GUARDED_DIRS.flatMap((d) => listSourceFiles(d)), ...GUARDED_FILES];

  it('scans a non-trivial set of engine source files', () => {
    // If globbing silently found nothing the per-file loop would be vacuous.
    expect(files.length).toBeGreaterThan(20);
  });

  it('the explicitly guarded platelab pure modules exist (a rename must update this guard)', () => {
    for (const f of GUARDED_FILES) expect(statSync(f).isFile()).toBe(true);
  });

  for (const file of files) {
    const rel = path.relative(ENGINE_ROOT, file);
    it(`${rel} is free of runtime non-determinism`, () => {
      const code = stripComments(readFileSync(file, 'utf8'));
      for (const pattern of FORBIDDEN) {
        const m = pattern.exec(code);
        expect(
          m,
          `${rel} uses ${m?.[0] ?? pattern.source} outside a comment — the determinism ` +
            'rulebook forbids Date.now/Math.random/navigator.hardwareConcurrency in engine ' +
            'solver + generator-output paths.',
        ).toBeNull();
      }
    });
  }
});
