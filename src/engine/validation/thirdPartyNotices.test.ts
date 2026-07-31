/// <reference types="node" />
import { spawnSync } from 'node:child_process';
import { mkdtempSync, mkdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { afterEach, describe, expect, it } from 'vitest';

const here = dirname(fileURLToPath(import.meta.url));
const script = join(here, '..', '..', '..', 'scripts', 'generate-third-party-notices.mjs');
const roots: string[] = [];

function fixture(entries: unknown[], files: Record<string, string>): string {
  const root = mkdtempSync(join(tmpdir(), 'cryo-notices-'));
  roots.push(root);
  const thirdParty = join(root, 'native', 'third_party');
  mkdirSync(thirdParty, { recursive: true });
  writeFileSync(join(thirdParty, 'MANIFEST.json'), JSON.stringify(entries), 'utf8');
  for (const [relative, content] of Object.entries(files)) {
    const path = join(thirdParty, relative);
    mkdirSync(dirname(path), { recursive: true });
    writeFileSync(path, content, 'utf8');
  }
  return root;
}

function run(root: string, ...args: string[]) {
  return spawnSync(process.execPath, [script, '--dir', root, ...args], { encoding: 'utf8' });
}

afterEach(() => {
  for (const root of roots.splice(0)) rmSync(root, { recursive: true, force: true });
});

describe('generate-third-party-notices', () => {
  it('reproduces shipped license texts and skips non-shipped tools', () => {
    const root = fixture(
      [
        { name: 'lib-a', version: '1', spdx: 'MIT', licenseFile: 'a/LICENSE', scope: 'shipped' },
        { name: 'tool-b', version: '2', spdx: 'MIT', licenseFile: 'b/LICENSE', scope: 'build' },
      ],
      { 'a/LICENSE': 'MIT license text', 'b/LICENSE': 'build-only text' },
    );

    const result = run(root);
    expect(result.status).toBe(0);
    expect(result.stdout).toContain('lib-a (1)');
    expect(result.stdout).toContain('MIT license text');
    expect(result.stdout).not.toContain('tool-b');
    expect(result.stdout).not.toContain('build-only text');
  });

  it('writes the requested notice file', () => {
    const root = fixture(
      [{ name: 'lib-a', spdx: 'MIT', licenseFile: 'a/LICENSE', scope: 'shipped' }],
      { 'a/LICENSE': 'MIT license text' },
    );
    const out = join(root, 'THIRD-PARTY-NOTICES.txt');

    const result = run(root, '--out', out);
    expect(result.status).toBe(0);
    expect(readFileSync(out, 'utf8')).toContain('MIT license text');
  });

  it('fails closed on missing or empty license text', () => {
    const missing = fixture(
      [{ name: 'lib-a', spdx: 'MIT', licenseFile: 'a/LICENSE', scope: 'shipped' }],
      {},
    );
    expect(run(missing).status).toBe(1);

    const empty = fixture(
      [{ name: 'lib-a', spdx: 'MIT', licenseFile: 'a/LICENSE', scope: 'shipped' }],
      { 'a/LICENSE': '   \n' },
    );
    expect(run(empty).status).toBe(1);
  });

  it('requires and emits an MPL-family source pointer', () => {
    const missing = fixture(
      [{ name: 'lib-mpl', spdx: 'MPL-2.0', licenseFile: 'mpl/LICENSE', scope: 'shipped' }],
      { 'mpl/LICENSE': 'Mozilla Public License Version 2.0' },
    );
    expect(run(missing).status).toBe(1);

    const complete = fixture(
      [
        {
          name: 'lib-mpl',
          spdx: 'MPL-2.0',
          licenseFile: 'mpl/LICENSE',
          sourceUrl: 'https://example.invalid/source',
          scope: 'shipped',
        },
      ],
      { 'mpl/LICENSE': 'Mozilla Public License Version 2.0' },
    );
    const result = run(complete);
    expect(result.status).toBe(0);
    expect(result.stdout).toContain('Covered source availability');
    expect(result.stdout).toContain('https://example.invalid/source');
  });
});
