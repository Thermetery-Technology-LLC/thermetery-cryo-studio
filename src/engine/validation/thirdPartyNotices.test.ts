/// <reference types="node" />
/**
 * Fixture-tree self-test for scripts/generate-third-party-notices.mjs
 * (docs/legal/license-posture.md §5, action 5).
 *
 * Builds a tiny fake project root under the OS temp dir for each case — a
 * native/third_party/MANIFEST.json plus license-text files — then runs the
 * real script as a child process with `--dir <root>` and asserts on its exit
 * code and output. Out-of-process for the same reason as checkLicenses.test.ts:
 * the script is a plain standalone Node CLI driving process.exitCode.
 */
import { spawnSync } from 'node:child_process';
import { mkdtempSync, mkdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { afterEach, describe, expect, it } from 'vitest';

const __dirname = dirname(fileURLToPath(import.meta.url));
// src/engine/validation -> repo root is three levels up.
const REPO_ROOT = join(__dirname, '..', '..', '..');
const SCRIPT_PATH = join(REPO_ROOT, 'scripts', 'generate-third-party-notices.mjs');

const MIT_TEXT =
  'MIT License\n\nCopyright (c) 2020 Example Upstream\n\n' +
  'Permission is hereby granted, free of charge, to any person obtaining a copy...\n';
const ZLIB_TEXT =
  'Copyright (c) 2020 Other Upstream\n\n' +
  'This software is provided as-is, without any express or implied warranty...\n';
const MPL_TEXT = 'Mozilla Public License Version 2.0\n\n1. Definitions\n...\n';

let tmpDirs: string[] = [];

function makeTmpRoot(): string {
  const dir = mkdtempSync(join(tmpdir(), 'third-party-notices-fixture-'));
  tmpDirs.push(dir);
  return dir;
}

interface ManifestEntry {
  name?: string;
  version?: string;
  commit?: string;
  spdx?: string;
  licenseFile?: string;
  scope?: string;
  sourceUrl?: string;
}

/** Writes native/third_party/MANIFEST.json plus the given license-text files. */
function writeFixture(root: string, manifest: ManifestEntry[], licenseFiles: Record<string, string>): void {
  const thirdParty = join(root, 'native', 'third_party');
  mkdirSync(thirdParty, { recursive: true });
  writeFileSync(join(thirdParty, 'MANIFEST.json'), JSON.stringify(manifest, null, 2), 'utf8');
  for (const [rel, text] of Object.entries(licenseFiles)) {
    const path = join(thirdParty, ...rel.split('/'));
    mkdirSync(dirname(path), { recursive: true });
    writeFileSync(path, text, 'utf8');
  }
}

function runScript(root: string, extraArgs: string[] = []): { status: number; stdout: string; stderr: string } {
  const result = spawnSync(process.execPath, [SCRIPT_PATH, '--dir', root, ...extraArgs], {
    encoding: 'utf8',
  });
  return {
    status: result.status ?? -1,
    stdout: result.stdout ?? '',
    stderr: result.stderr ?? '',
  };
}

afterEach(() => {
  for (const dir of tmpDirs) {
    rmSync(dir, { recursive: true, force: true });
  }
  tmpDirs = [];
});

describe('generate-third-party-notices.mjs', () => {
  it('aggregates every entry header and VERBATIM license text to stdout, exit 0', () => {
    const root = makeTmpRoot();
    writeFixture(
      root,
      [
        { name: 'libfoo', version: '1.2.3', commit: 'v1.2.3', spdx: 'MIT', licenseFile: 'libfoo/LICENSE', scope: 'shipped' },
        { name: 'libbar', version: '4.5', spdx: 'Zlib', licenseFile: 'libbar/LICENSE', scope: 'shipped' },
      ],
      { 'libfoo/LICENSE': MIT_TEXT, 'libbar/LICENSE': ZLIB_TEXT },
    );

    const { status, stdout } = runScript(root);

    expect(status).toBe(0);
    expect(stdout).toContain('Cryo Studio — Third-Party Notices');
    expect(stdout).toContain('libfoo (1.2.3)');
    expect(stdout).toContain('SPDX: MIT');
    expect(stdout).toContain('Upstream pin: v1.2.3');
    expect(stdout).toContain('Permission is hereby granted, free of charge');
    expect(stdout).toContain('libbar (4.5)');
    expect(stdout).toContain('This software is provided as-is');
  });

  it('writes the aggregate to --out and reports the component count', () => {
    const root = makeTmpRoot();
    writeFixture(
      root,
      [{ name: 'libfoo', version: '1.2.3', spdx: 'MIT', licenseFile: 'libfoo/LICENSE', scope: 'shipped' }],
      { 'libfoo/LICENSE': MIT_TEXT },
    );
    const outPath = join(root, 'THIRD-PARTY-NOTICES.txt');

    const { status, stdout } = runScript(root, ['--out', outPath]);

    expect(status).toBe(0);
    expect(stdout).toContain('OK — 1 components');
    const written = readFileSync(outPath, 'utf8');
    expect(written).toContain('libfoo (1.2.3)');
    expect(written).toContain('Permission is hereby granted, free of charge');
  });

  it('fails closed when a licenseFile is missing (no holes may ship)', () => {
    const root = makeTmpRoot();
    writeFixture(
      root,
      [{ name: 'libfoo', version: '1.2.3', spdx: 'MIT', licenseFile: 'libfoo/LICENSE', scope: 'shipped' }],
      {}, // license file never written
    );

    const { status, stderr } = runScript(root);

    expect(status).toBe(1);
    expect(stderr).toContain('libfoo');
    expect(stderr).toContain('does not exist');
  });

  it('fails closed when a licenseFile is empty', () => {
    const root = makeTmpRoot();
    writeFixture(
      root,
      [{ name: 'libfoo', version: '1.2.3', spdx: 'MIT', licenseFile: 'libfoo/LICENSE', scope: 'shipped' }],
      { 'libfoo/LICENSE': '   \n' },
    );

    const { status, stderr } = runScript(root);

    expect(status).toBe(1);
    expect(stderr).toContain('is empty');
  });

  it('fails closed on an MPL-family entry without sourceUrl (§3.2(b) pointer required)', () => {
    const root = makeTmpRoot();
    writeFixture(
      root,
      [{ name: 'libeigen', version: '3.4', spdx: 'MPL-2.0', licenseFile: 'libeigen/COPYING.MPL2', scope: 'shipped' }],
      { 'libeigen/COPYING.MPL2': MPL_TEXT },
    );

    const { status, stderr } = runScript(root);

    expect(status).toBe(1);
    expect(stderr).toContain('sourceUrl');
  });

  it('emits the MPL-2.0 §3.2(b) source-availability paragraph when sourceUrl is present', () => {
    const root = makeTmpRoot();
    writeFixture(
      root,
      [
        {
          name: 'libeigen',
          version: '3.4',
          spdx: 'MPL-2.0',
          licenseFile: 'libeigen/COPYING.MPL2',
          scope: 'shipped',
          sourceUrl: 'https://gitlab.com/libeigen/eigen',
        },
      ],
      { 'libeigen/COPYING.MPL2': MPL_TEXT },
    );

    const { status, stdout } = runScript(root);

    expect(status).toBe(0);
    expect(stdout).toContain('Source availability (MPL-2.0 §3.2(b))');
    expect(stdout).toContain('https://gitlab.com/libeigen/eigen');
    expect(stdout).toContain('Mozilla Public License Version 2.0');
  });

  it('fails closed when the manifest itself is absent', () => {
    const root = makeTmpRoot();
    mkdirSync(join(root, 'native', 'third_party'), { recursive: true });

    const { status, stderr } = runScript(root);

    expect(status).toBe(1);
    expect(stderr).toContain('manifest not found');
  });
});
