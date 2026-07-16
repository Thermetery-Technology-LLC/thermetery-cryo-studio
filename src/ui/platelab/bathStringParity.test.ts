/**
 * E7δ bath UI string-parity gate — WEB half (ui F2 / regress#8).
 *
 * Reads the shared manifest (bathStringParity.json) and asserts every mirrored bath string is
 * present, byte-identical, in the web Plate-Lab UI sources. The native half
 * (cryostudio::bath_string_parity) asserts the SAME manifest against the .cpp twins. A one-sided
 * edit to any mirrored string makes that engine's source stop containing the manifest entry, so
 * that side's gate fails until the manifest (and the other engine) are updated too — the
 * scratchpad Python cross-check the δ deviation recorded is now an in-tree gate.
 *
 * Normalization (shared with the native gate): collapse ASCII whitespace runs to a single space
 * and remove adjacent-literal concatenation joins, so JSX line-wraps and JS `+` splits are
 * format-agnostic. Special chars (U+2248, U+2212, U+00B0, U+2014) are raw UTF-8 on both sides.
 */
import { readFileSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { describe, expect, it } from 'vitest';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = path.resolve(HERE, '..', '..', '..');

interface Manifest {
  webSources: string[];
  nativeSources: string[];
  strings: string[];
}

const manifest = JSON.parse(
  readFileSync(path.join(HERE, 'bathStringParity.json'), 'utf8'),
) as Manifest;

/** Collapse whitespace runs and strip adjacent-literal concatenation joins (JS `+`, C++ juxtaposition). */
function normalize(text: string): string {
  return text
    .replace(/[ \t\r\n]+/g, ' ')
    .split("' + '")
    .join('')
    .split('" + "')
    .join('')
    .split('" "')
    .join('');
}

const webHaystack = normalize(
  manifest.webSources.map((rel) => readFileSync(path.join(REPO_ROOT, rel), 'utf8')).join('\n'),
);

describe('E7δ bath UI string parity — web sources contain every manifest string', () => {
  it('the manifest lists the mirrored bath strings (non-empty, unique)', () => {
    expect(manifest.strings.length).toBeGreaterThanOrEqual(20);
    expect(new Set(manifest.strings).size).toBe(manifest.strings.length);
  });

  it.each(manifest.strings)('web UI sources contain %j byte-identically', (needle) => {
    const norm = needle.replace(/[ \t\r\n]+/g, ' ');
    expect(
      webHaystack.includes(norm),
      `manifest bath string not found in the web Plate-Lab UI sources (one-sided edit?): ${needle}`,
    ).toBe(true);
  });
});
