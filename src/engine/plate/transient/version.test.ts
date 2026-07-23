/**
 * F-8 (E9α adversarial review): the E9 version twin is cross-gated in the OPPOSITE direction of
 * E1/COUPLED — the native engine generates AND self-checks the plate-e9-* goldens, so a native
 * bump to e9-0.2.0 with regenerated goldens would pass every native suite while this web
 * constant rots (the one-sided-edit failure mode the plateMaterials manifest exists to prevent).
 * This test pins the spelling: every committed native-transient golden dump must stamp exactly
 * E9_ENGINE_VERSION, so the two engines' constants can only move together (D-E9-11).
 */
import { readdirSync, readFileSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { describe, expect, it } from 'vitest';

import { E9_ENGINE_VERSION } from './version';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const NATIVE_TRANSIENT_DIR = path.resolve(
  HERE,
  '../../../../validation/golden/expected/native-transient',
);

describe('E9_ENGINE_VERSION cross-engine spelling (D-E9-11, review F-8)', () => {
  it('matches the engineVersion stamped inside every committed native-transient golden', () => {
    const files = readdirSync(NATIVE_TRANSIENT_DIR).filter((f) => f.endsWith('.json'));
    expect(files.length).toBeGreaterThan(0); // the family exists (its count guard lives native-side)
    for (const f of files) {
      const dump = JSON.parse(readFileSync(path.join(NATIVE_TRANSIENT_DIR, f), 'utf8')) as {
        engineVersion?: string;
      };
      expect(dump.engineVersion, f).toBe(E9_ENGINE_VERSION);
    }
  });
});
