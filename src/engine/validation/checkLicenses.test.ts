/// <reference types="node" />
/**
 * Fixture-tree self-test for scripts/check-licenses.mjs (v3alpha-m10-m11.md
 * §1.8 / v3alpha-native-foundation.md D-N4).
 *
 * Builds a tiny fake project root under the OS temp dir for each case —
 * a package-lock.json (v3, `packages` map), matching node_modules/*
 * package.json files, and (where relevant) a native/third_party/MANIFEST.json
 * — then runs the real script as a child process with `--dir <root>` and
 * asserts on its exit code and stdout/stderr.
 *
 * The script is invoked out-of-process (not imported) because it's a plain
 * standalone Node CLI (no TS loading, per the design brief) that calls
 * process.exit via process.exitCode; running it in-process would pollute
 * this test runner's exit code and console output.
 */
import { spawnSync } from 'node:child_process';
import { mkdtempSync, mkdirSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { afterEach, describe, expect, it } from 'vitest';

const __dirname = dirname(fileURLToPath(import.meta.url));
// src/engine/validation -> repo root is three levels up.
const REPO_ROOT = join(__dirname, '..', '..', '..');
const SCRIPT_PATH = join(REPO_ROOT, 'scripts', 'check-licenses.mjs');

/** Directories created by each test, cleaned up in afterEach. */
let tmpDirs: string[] = [];

function makeTmpRoot(): string {
  const dir = mkdtempSync(join(tmpdir(), 'check-licenses-fixture-'));
  tmpDirs.push(dir);
  return dir;
}

function writeJson(path: string, value: unknown): void {
  writeFileSync(path, JSON.stringify(value, null, 2), 'utf8');
}

function writePackage(
  root: string,
  pkgPath: string,
  packageJson: Record<string, unknown>,
): void {
  const dir = join(root, ...pkgPath.split('/'));
  mkdirSync(dir, { recursive: true });
  writeJson(join(dir, 'package.json'), packageJson);
}

interface LockPackageMeta {
  version?: string;
  license?: string;
  dev?: boolean;
}

/** Writes package.json (root manifest) + package-lock.json v3 for the fixture. */
function writeLockfile(root: string, packages: Record<string, LockPackageMeta>): void {
  writeJson(join(root, 'package.json'), {
    name: 'fixture-project',
    version: '0.0.0',
  });
  writeJson(join(root, 'package-lock.json'), {
    name: 'fixture-project',
    version: '0.0.0',
    lockfileVersion: 3,
    packages: {
      '': { name: 'fixture-project', version: '0.0.0' },
      ...packages,
    },
  });
}

/** Runs the real script against `root` via --dir and returns its result. */
function runGate(root: string): { status: number; stdout: string; stderr: string } {
  const result = spawnSync(process.execPath, [SCRIPT_PATH, '--dir', root], {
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

describe('check-licenses.mjs — npm half', () => {
  it('exits 0 on a clean tree (all production deps in the allow bucket)', () => {
    const root = makeTmpRoot();
    writeLockfile(root, {
      'node_modules/good-mit-dep': { version: '1.0.0', license: 'MIT' },
    });
    writePackage(root, 'node_modules/good-mit-dep', {
      name: 'good-mit-dep',
      version: '1.0.0',
      license: 'MIT',
    });

    const { status, stdout } = runGate(root);

    expect(stdout).toContain('GATE PASSED');
    expect(status).toBe(0);
  });

  it('fails closed when dependencies are declared but node_modules is absent', () => {
    // Guard against the empty-scan false pass: every lockfile entry with a
    // missing installed package.json is skipped, so without this guard a bare
    // checkout (no `npm ci`) would sail through with "seen=0 → OK".
    const root = makeTmpRoot();
    writeJson(join(root, 'package.json'), {
      name: 'fixture-project',
      version: '0.0.0',
      dependencies: { 'good-mit-dep': '^1.0.0' },
    });
    writeJson(join(root, 'package-lock.json'), {
      name: 'fixture-project',
      version: '0.0.0',
      lockfileVersion: 3,
      packages: {
        '': { name: 'fixture-project', version: '0.0.0', dependencies: { 'good-mit-dep': '^1.0.0' } },
        'node_modules/good-mit-dep': { version: '1.0.0', license: 'MIT' },
      },
    });
    // Deliberately NO node_modules/good-mit-dep/package.json on disk.

    const { status, stdout, stderr } = runGate(root);

    expect(status).toBe(1);
    expect(stdout + stderr).toContain('node_modules is missing or unreadable');
    expect(stdout + stderr).toContain('GATE FAILED');
  });

  it('exits 1 when a production dependency has a denied (GPL) license', () => {
    const root = makeTmpRoot();
    writeLockfile(root, {
      'node_modules/good-mit-dep': { version: '1.0.0', license: 'MIT' },
      'node_modules/bad-gpl-dep': { version: '2.0.0', license: 'GPL-3.0' },
    });
    writePackage(root, 'node_modules/good-mit-dep', {
      name: 'good-mit-dep',
      version: '1.0.0',
      license: 'MIT',
    });
    writePackage(root, 'node_modules/bad-gpl-dep', {
      name: 'bad-gpl-dep',
      version: '2.0.0',
      license: 'GPL-3.0',
    });

    const { status, stdout, stderr } = runGate(root);

    expect(status).toBe(1);
    expect(stdout + stderr).toContain('GATE FAILED');
    expect(stdout + stderr).toMatch(/bad-gpl-dep/);
  });

  it('prints a notice and requires acknowledgment for an MPL-2.0 production dependency', () => {
    const root = makeTmpRoot();
    writeLockfile(root, {
      'node_modules/mpl-dep': { version: '1.2.0', license: 'MPL-2.0' },
    });
    writePackage(root, 'node_modules/mpl-dep', {
      name: 'mpl-dep',
      version: '1.2.0',
      license: 'MPL-2.0',
    });

    const { status, stdout, stderr } = runGate(root);
    const output = stdout + stderr;

    // npm-side MPL deps have no acknowledgment mechanism (that's native-only),
    // so a flagged production license is treated as a failure — but it must
    // be clearly called out as the flagged license, not lumped in with a
    // generic deny.
    expect(status).toBe(1);
    expect(output).toMatch(/MPL-2\.0/);
    expect(output).toMatch(/flagged|acknowledg/i);
  });

  it('warns but exits 0 when only a devDependency has a denied (GPL) license', () => {
    const root = makeTmpRoot();
    writeLockfile(root, {
      'node_modules/good-mit-dep': { version: '1.0.0', license: 'MIT' },
      'node_modules/dev-gpl-dep': { version: '3.0.0', license: 'GPL-2.0', dev: true },
    });
    writePackage(root, 'node_modules/good-mit-dep', {
      name: 'good-mit-dep',
      version: '1.0.0',
      license: 'MIT',
    });
    writePackage(root, 'node_modules/dev-gpl-dep', {
      name: 'dev-gpl-dep',
      version: '3.0.0',
      license: 'GPL-2.0',
    });

    const { status, stdout, stderr } = runGate(root);
    const output = stdout + stderr;

    expect(status).toBe(0);
    expect(output).toContain('GATE PASSED');
    expect(output).toMatch(/dev-gpl-dep/);
    expect(output).toMatch(/WARN/);
  });

  it('denies a production dependency with a missing license field', () => {
    const root = makeTmpRoot();
    writeLockfile(root, {
      'node_modules/no-license-dep': { version: '1.0.0' },
    });
    writePackage(root, 'node_modules/no-license-dep', {
      name: 'no-license-dep',
      version: '1.0.0',
      // no `license` field at all
    });

    const { status, stdout, stderr } = runGate(root);
    const output = stdout + stderr;

    expect(status).toBe(1);
    expect(output).toContain('GATE FAILED');
    expect(output).toMatch(/no-license-dep/);
  });

  it('allows an OR SPDX expression with at least one allowed branch', () => {
    const root = makeTmpRoot();
    writeLockfile(root, {
      'node_modules/dual-licensed-dep': { version: '1.0.0', license: '(MIT OR GPL-3.0)' },
    });
    writePackage(root, 'node_modules/dual-licensed-dep', {
      name: 'dual-licensed-dep',
      version: '1.0.0',
      license: '(MIT OR GPL-3.0)',
    });

    const { status, stdout } = runGate(root);

    expect(status).toBe(0);
    expect(stdout).toContain('GATE PASSED');
  });

  it('applies the seeded override for a missing-license package when the LICENSE evidence verifies', () => {
    // Mirrors the real webgl-constants@1.1.1 case: package.json has no
    // license field, but the package ships an MIT LICENSE file. The seeded
    // LICENSE_OVERRIDES entry should fire (with a NOTICE) only after the
    // script verifies the MIT preamble in the on-disk LICENSE.
    const root = makeTmpRoot();
    writeLockfile(root, {
      'node_modules/webgl-constants': { version: '1.1.1' },
    });
    writePackage(root, 'node_modules/webgl-constants', {
      name: 'webgl-constants',
      version: '1.1.1',
      // no `license` field — matches the real upstream metadata gap
    });
    writeFileSync(
      join(root, 'node_modules', 'webgl-constants', 'LICENSE'),
      'MIT License\n\nCopyright (c) 2019 Tim van Scherpenzeel\n\n' +
        'Permission is hereby granted, free of charge, to any person obtaining a copy\n',
      'utf8',
    );

    const { status, stdout } = runGate(root);

    expect(status).toBe(0);
    expect(stdout).toContain('GATE PASSED');
    expect(stdout).toMatch(/NOTICE/);
    expect(stdout).toMatch(/override applied: webgl-constants@1\.1\.1/);
    expect(stdout).toMatch(/MIT/);
  });

  it('does NOT fire the override when the package DECLARES a denied license', () => {
    // Same name@version as the seeded override, and the MIT LICENSE file is
    // even present on disk — but the package.json DECLARES GPL-3.0. An
    // override must only fill metadata gaps, never relax a declared
    // license, so the deny stands.
    const root = makeTmpRoot();
    writeLockfile(root, {
      'node_modules/webgl-constants': { version: '1.1.1', license: 'GPL-3.0' },
    });
    writePackage(root, 'node_modules/webgl-constants', {
      name: 'webgl-constants',
      version: '1.1.1',
      license: 'GPL-3.0',
    });
    writeFileSync(
      join(root, 'node_modules', 'webgl-constants', 'LICENSE'),
      'Permission is hereby granted, free of charge, to any person obtaining a copy\n',
      'utf8',
    );

    const { status, stdout, stderr } = runGate(root);
    const output = stdout + stderr;

    expect(status).toBe(1);
    expect(output).toContain('GATE FAILED');
    expect(output).toMatch(/denied license "GPL-3\.0"/);
    expect(output).not.toMatch(/override applied/);
  });

  it('ignores the override when the LICENSE evidence file is absent — deny stands', () => {
    const root = makeTmpRoot();
    writeLockfile(root, {
      'node_modules/webgl-constants': { version: '1.1.1' },
    });
    writePackage(root, 'node_modules/webgl-constants', {
      name: 'webgl-constants',
      version: '1.1.1',
      // no license field AND no LICENSE file written — the override's
      // evidence check must fail, leaving the conservative deny in place.
    });

    const { status, stdout, stderr } = runGate(root);
    const output = stdout + stderr;

    expect(status).toBe(1);
    expect(output).toContain('GATE FAILED');
    expect(output).toMatch(/override for webgl-constants@1\.1\.1 NOT applied/);
    expect(output).not.toMatch(/override applied/);
  });

  it('denies an AND SPDX expression when any operand is not allowed', () => {
    const root = makeTmpRoot();
    writeLockfile(root, {
      'node_modules/and-licensed-dep': { version: '1.0.0', license: 'MIT AND GPL-3.0' },
    });
    writePackage(root, 'node_modules/and-licensed-dep', {
      name: 'and-licensed-dep',
      version: '1.0.0',
      license: 'MIT AND GPL-3.0',
    });

    const { status, stdout, stderr } = runGate(root);
    const output = stdout + stderr;

    expect(status).toBe(1);
    expect(output).toMatch(/and-licensed-dep/);
  });
});

describe('check-licenses.mjs — native half (MANIFEST.json extension point)', () => {
  it('is silently skipped when native/third_party/MANIFEST.json is absent', () => {
    const root = makeTmpRoot();
    writeLockfile(root, {
      'node_modules/good-mit-dep': { version: '1.0.0', license: 'MIT' },
    });
    writePackage(root, 'node_modules/good-mit-dep', {
      name: 'good-mit-dep',
      version: '1.0.0',
      license: 'MIT',
    });

    const { status, stdout } = runGate(root);

    expect(status).toBe(0);
    expect(stdout).toMatch(/absent, skipping/);
  });

  it('defers (notice, no failure) when the licenseFile lives in an uninitialized submodule', () => {
    // A gitlink that was never initialized checks out as an empty directory.
    // The gate must not fail the web job / bare clones over evidence that only
    // exists in submodule-initialized checkouts — but it must say so loudly.
    const root = makeTmpRoot();
    writeLockfile(root, {
      'node_modules/good-mit-dep': { version: '1.0.0', license: 'MIT' },
    });
    writePackage(root, 'node_modules/good-mit-dep', {
      name: 'good-mit-dep',
      version: '1.0.0',
      license: 'MIT',
    });
    const tp = join(root, 'native', 'third_party');
    mkdirSync(join(tp, 'SubmoduleDep'), { recursive: true }); // empty = uninitialized
    // Deferral requires the dir to be DECLARED a submodule — a broken path
    // outside .gitmodules still fails closed (covered by the test below).
    writeFileSync(
      join(root, '.gitmodules'),
      '[submodule "SubmoduleDep"]\n\tpath = native/third_party/SubmoduleDep\n\turl = https://example.invalid/dep.git\n',
      'utf8',
    );
    writeJson(join(tp, 'MANIFEST.json'), [
      {
        name: 'SubmoduleDep-hosted',
        spdx: 'MIT',
        licenseFile: 'SubmoduleDep/externals/thing/LICENSE',
        scope: 'shipped',
      },
    ]);

    const { status, stdout, stderr } = runGate(root);

    expect(stdout + stderr).toContain('uninitialized submodule');
    expect(stdout + stderr).toContain('GATE PASSED');
    expect(status).toBe(0);
  });

  it('fails when a MANIFEST entry references a missing licenseFile', () => {
    const root = makeTmpRoot();
    writeLockfile(root, {
      'node_modules/good-mit-dep': { version: '1.0.0', license: 'MIT' },
    });
    writePackage(root, 'node_modules/good-mit-dep', {
      name: 'good-mit-dep',
      version: '1.0.0',
      license: 'MIT',
    });

    const thirdPartyDir = join(root, 'native', 'third_party');
    mkdirSync(thirdPartyDir, { recursive: true });
    writeJson(join(thirdPartyDir, 'MANIFEST.json'), [
      {
        name: 'fake-native-lib',
        version: '1.0.0',
        spdx: 'MIT',
        licenseFile: 'fake-native-lib/LICENSE', // deliberately never written
        scope: 'native/third_party/fake-native-lib',
      },
    ]);

    const { status, stdout, stderr } = runGate(root);
    const output = stdout + stderr;

    expect(status).toBe(1);
    expect(output).toContain('GATE FAILED');
    expect(output).toMatch(/fake-native-lib/);
    expect(output).toMatch(/licenseFile/);
  });

  it('passes a well-formed MANIFEST and flags an MPL entry needing acknowledgment', () => {
    const root = makeTmpRoot();
    writeLockfile(root, {
      'node_modules/good-mit-dep': { version: '1.0.0', license: 'MIT' },
    });
    writePackage(root, 'node_modules/good-mit-dep', {
      name: 'good-mit-dep',
      version: '1.0.0',
      license: 'MIT',
    });

    const thirdPartyDir = join(root, 'native', 'third_party');
    mkdirSync(join(thirdPartyDir, 'mit-native-lib'), { recursive: true });
    writeFileSync(join(thirdPartyDir, 'mit-native-lib', 'LICENSE'), 'MIT License text.\n', 'utf8');
    mkdirSync(join(thirdPartyDir, 'mpl-native-lib'), { recursive: true });
    writeFileSync(join(thirdPartyDir, 'mpl-native-lib', 'LICENSE'), 'MPL-2.0 License text.\n', 'utf8');

    writeJson(join(thirdPartyDir, 'MANIFEST.json'), [
      {
        name: 'mit-native-lib',
        version: '1.0.0',
        spdx: 'MIT',
        licenseFile: 'mit-native-lib/LICENSE',
        scope: 'native/third_party/mit-native-lib',
      },
      {
        name: 'mpl-native-lib',
        version: '2.0.0',
        spdx: 'MPL-2.0',
        licenseFile: 'mpl-native-lib/LICENSE',
        scope: 'native/third_party/mpl-native-lib',
        mplAcknowledged: true,
      },
    ]);

    const { status, stdout } = runGate(root);

    expect(status).toBe(0);
    expect(stdout).toContain('GATE PASSED');
    expect(stdout).toMatch(/NOTICE/);
    expect(stdout).toMatch(/mpl-native-lib/);
  });

  it('fails an unacknowledged MPL entry in the MANIFEST', () => {
    const root = makeTmpRoot();
    writeLockfile(root, {
      'node_modules/good-mit-dep': { version: '1.0.0', license: 'MIT' },
    });
    writePackage(root, 'node_modules/good-mit-dep', {
      name: 'good-mit-dep',
      version: '1.0.0',
      license: 'MIT',
    });

    const thirdPartyDir = join(root, 'native', 'third_party');
    mkdirSync(join(thirdPartyDir, 'mpl-native-lib'), { recursive: true });
    writeFileSync(join(thirdPartyDir, 'mpl-native-lib', 'LICENSE'), 'MPL-2.0 License text.\n', 'utf8');

    writeJson(join(thirdPartyDir, 'MANIFEST.json'), [
      {
        name: 'mpl-native-lib',
        version: '2.0.0',
        spdx: 'MPL-2.0',
        licenseFile: 'mpl-native-lib/LICENSE',
        scope: 'native/third_party/mpl-native-lib',
        // mplAcknowledged deliberately omitted
      },
    ]);

    const { status, stdout, stderr } = runGate(root);
    const output = stdout + stderr;

    expect(status).toBe(1);
    expect(output).toContain('GATE FAILED');
    expect(output).toMatch(/mplAcknowledged/);
  });
});
