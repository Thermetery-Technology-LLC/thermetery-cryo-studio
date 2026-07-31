#!/usr/bin/env node
/**
 * License gate (v3alpha-m10-m11.md §1.8 / v3alpha-native-foundation.md D-N4).
 *
 * npm half:
 *   Enumerate the PRODUCTION dependency set from package-lock.json's v3
 *   `packages` map (falls back to `npm ls --omit=dev --json` if the lockfile
 *   is missing or isn't a v3 lockfile with a `packages` map). For each
 *   resolved package, read node_modules/<path>/package.json's `license`
 *   field and classify it against the SPDX buckets below. `license` may be
 *   a bare SPDX id ("MIT") or an SPDX expression ("(MIT OR Apache-2.0)",
 *   "MIT AND ISC"): an OR-alternative that has *any* allowed branch is OK;
 *   AND requires every operand to individually clear the bucket check.
 *   Missing/unknown/unparseable license text is DENIED — conservative by
 *   design, matching the design doc's explicit instruction.
 *
 *   Violations found on `dependencies` (production) packages are a hard
 *   failure (exit 1). Violations found only on `devDependencies` packages
 *   are reported but do not fail the run (warn-only).
 *
 *   LICENSE_OVERRIDES (below) can vouch for a package whose package.json
 *   license field is MISSING or unparseable, keyed by exact name@version.
 *   An override never relaxes a DECLARED license, and it only takes effect
 *   after its on-disk evidence verifies (the named license file must exist
 *   and contain the expected license-text phrase); otherwise the
 *   conservative deny stands. Applied overrides print a labeled NOTICE.
 *
 * native half (extension point, D-N4 / N0.2):
 *   If native/third_party/MANIFEST.json exists, validate it:
 *     - every entry has name/spdx/licenseFile/scope
 *     - licenseFile resolves (relative to native/third_party/) and is
 *       non-empty
 *     - spdx falls in the allow/flag/deny buckets (flag/deny both fail
 *       unless flagged AND acknowledged, see below)
 *     - flag-bucket entries (MPL-2.0, CDDL-1.0) require
 *       `"mplAcknowledged": true`; when present, a notice is printed
 *       (informational, does not fail); when absent, it's a failure.
 *   When the manifest is absent, this half is silently skipped (native
 *   third_party tree doesn't exist yet on this branch).
 *
 * Usage:
 *   node scripts/check-licenses.mjs [--dir <root>]
 *
 * `--dir` points the whole gate (npm half + native half) at an alternate
 * project root — used by the fixture self-test in
 * src/engine/validation/checkLicenses.test.ts.
 */
import { spawnSync } from 'node:child_process';
import { existsSync, readdirSync, readFileSync, statSync } from 'node:fs';
import { isAbsolute, join, resolve } from 'node:path';

// ---------------------------------------------------------------------------
// SPDX buckets
// ---------------------------------------------------------------------------

const ALLOW = new Set([
  'MIT',
  'BSD-2-Clause',
  'BSD-3-Clause',
  'Apache-2.0',
  'ISC',
  '0BSD',
  'CC0-1.0',
  'Zlib',
  'Unlicense',
  'BSL-1.0',
  // Bitstream Vera Fonts License — permissive, MIT/X11-style (only restricts
  // reuse of the "Bitstream Vera"/"DejaVu" names on modified fonts; no
  // copyleft/source obligations). Ships with native/third_party/dejavu-fonts
  // per its MANIFEST.json entry; attribution handled via the app's Credits
  // screen (see e3-native-parity.md N5.3).
  'Bitstream-Vera',
]);

const FLAG = new Set(['MPL-2.0', 'CDDL-1.0']);

// GPL-*, LGPL-*, AGPL-* are prefix-matched; the rest are exact ids.
const DENY_EXACT = new Set(['SSPL', 'SSPL-1.0', 'BUSL', 'BUSL-1.1', 'EUPL', 'EUPL-1.1', 'EUPL-1.2']);
const DENY_PREFIXES = ['GPL-', 'LGPL-', 'AGPL-'];

// ---------------------------------------------------------------------------
// Explicit overrides for packages whose package.json license metadata is
// MISSING or unparseable but whose actual license is known and verified.
//
// Rules (enforced below, not just documented):
//   - Keyed by exact `name@version` — a version bump invalidates the
//     override until re-verified.
//   - An override applies ONLY when the package.json license field is
//     missing/unparseable (bucket 'unknown'). It must NEVER relax a package
//     that DECLARES a denied or flagged license.
//   - The override is only honored if the on-disk evidence checks out:
//     `licenseFile` (relative to the package dir) must exist and contain
//     `mustContain` (a distinctive phrase from the claimed license's text).
//     If the evidence is absent or doesn't match, the override is IGNORED
//     and the conservative deny stands.
//   - Every applied override prints a clearly-labeled NOTICE so it shows in
//     CI logs.
// ---------------------------------------------------------------------------

const LICENSE_OVERRIDES = {
  'webgl-constants@1.1.1': {
    spdx: 'MIT',
    reason: 'package.json lacks a license field; upstream ships an MIT LICENSE file',
    evidence: 'node_modules/webgl-constants/LICENSE verified MIT text',
    licenseFile: 'LICENSE',
    // MIT preamble — present verbatim in every MIT license text.
    mustContain: 'Permission is hereby granted, free of charge',
  },
};

/**
 * @typedef {'allow' | 'flag' | 'deny' | 'unknown'} Bucket
 */

/** @param {string} id @returns {Bucket} */
function classifyId(id) {
  const trimmed = id.trim();
  if (ALLOW.has(trimmed)) return 'allow';
  if (FLAG.has(trimmed)) return 'flag';
  if (DENY_EXACT.has(trimmed)) return 'deny';
  if (DENY_PREFIXES.some((p) => trimmed.startsWith(p))) return 'deny';
  return 'unknown';
}

/**
 * Parses a (possibly compound) SPDX license expression into a bucket
 * verdict. Supports the two boolean operators SPDX expressions use:
 * OR-alternatives (any allowed branch is OK) and AND-conjunctions (every
 * operand must individually clear the allow bucket). Parenthesized groups
 * are stripped; this is intentionally a simple tokenizer, not a full SPDX
 * parser — anything it can't confidently classify is 'unknown' (deny).
 *
 * @param {string | null | undefined} license
 * @returns {{ bucket: Bucket; detail: string }}
 */
function classifyLicenseExpression(license) {
  if (license == null || typeof license !== 'string' || license.trim() === '') {
    return { bucket: 'unknown', detail: '(missing)' };
  }
  const expr = license.trim();

  // Strip a fully-wrapping pair of parens, e.g. "(MIT OR Apache-2.0)".
  const unwrapped =
    expr.startsWith('(') && expr.endsWith(')') && isBalancedWrap(expr) ? expr.slice(1, -1).trim() : expr;

  if (/\bOR\b/.test(unwrapped)) {
    const parts = splitTopLevel(unwrapped, 'OR');
    if (parts.length < 2) return { bucket: 'unknown', detail: expr };
    const results = parts.map((p) => classifyLicenseExpression(p.trim()));
    if (results.some((r) => r.bucket === 'allow')) return { bucket: 'allow', detail: expr };
    if (results.some((r) => r.bucket === 'flag')) return { bucket: 'flag', detail: expr };
    if (results.some((r) => r.bucket === 'unknown')) return { bucket: 'unknown', detail: expr };
    return { bucket: 'deny', detail: expr };
  }

  if (/\bAND\b/.test(unwrapped)) {
    const parts = splitTopLevel(unwrapped, 'AND');
    if (parts.length < 2) return { bucket: 'unknown', detail: expr };
    const results = parts.map((p) => classifyLicenseExpression(p.trim()));
    if (results.some((r) => r.bucket === 'unknown')) return { bucket: 'unknown', detail: expr };
    if (results.some((r) => r.bucket === 'deny')) return { bucket: 'deny', detail: expr };
    if (results.some((r) => r.bucket === 'flag')) return { bucket: 'flag', detail: expr };
    return { bucket: 'allow', detail: expr };
  }

  // Single id, possibly with a trailing "+" (SPDX "or later") — strip it,
  // the base id's bucket governs.
  const bare = unwrapped.replace(/\+$/, '');
  return { bucket: classifyId(bare), detail: expr };
}

/** True if expr's outermost '(' at index 0 matches the outermost ')' at the end. */
function isBalancedWrap(expr) {
  let depth = 0;
  for (let i = 0; i < expr.length; i++) {
    if (expr[i] === '(') depth++;
    else if (expr[i] === ')') {
      depth--;
      if (depth === 0 && i !== expr.length - 1) return false;
    }
  }
  return depth === 0;
}

/** Splits `expr` on top-level (paren-depth 0) occurrences of the `OR`/`AND` operator word. */
function splitTopLevel(expr, operator) {
  const parts = [];
  let start = 0;
  const re = new RegExp(`\\b${operator}\\b`, 'g');
  let depth = 0;
  let i = 0;
  while (i < expr.length) {
    const ch = expr[i];
    if (ch === '(') {
      depth++;
      i++;
      continue;
    }
    if (ch === ')') {
      depth--;
      i++;
      continue;
    }
    if (depth === 0) {
      re.lastIndex = i;
      const m = re.exec(expr);
      if (m && m.index === i) {
        parts.push(expr.slice(start, i));
        i += m[0].length;
        start = i;
        continue;
      }
    }
    i++;
  }
  parts.push(expr.slice(start));
  return parts.map((p) => p.trim()).filter((p) => p.length > 0);
}

// ---------------------------------------------------------------------------
// npm half
// ---------------------------------------------------------------------------

/**
 * @typedef {Object} PackageEntry
 * @property {string} path       node_modules-relative path, e.g. "node_modules/foo/node_modules/bar"
 * @property {string} name       package name (best-effort, derived from path)
 * @property {boolean} dev       true if this package is reachable ONLY via devDependencies
 */

/**
 * Reads package-lock.json (v3, with a top-level `packages` map) and returns
 * every non-root entry with its resolved dev/prod classification.
 *
 * @param {string} root
 * @returns {PackageEntry[] | null} null if no usable v3 lockfile was found
 */
function readLockfilePackages(root) {
  const lockPath = join(root, 'package-lock.json');
  if (!existsSync(lockPath)) return null;
  let lock;
  try {
    lock = JSON.parse(readFileSync(lockPath, 'utf8'));
  } catch {
    return null;
  }
  if (lock.lockfileVersion < 3 || typeof lock.packages !== 'object' || lock.packages === null) {
    return null;
  }
  /** @type {PackageEntry[]} */
  const entries = [];
  for (const [path, meta] of Object.entries(lock.packages)) {
    if (path === '') continue; // the root project entry
    if (!path.includes('node_modules/')) continue;
    const lastSeg = path.slice(path.lastIndexOf('node_modules/') + 'node_modules/'.length);
    entries.push({ path, name: lastSeg, dev: Boolean(meta && meta.dev) });
  }
  return entries;
}

/**
 * Fallback: `npm ls --omit=dev --json` gives us the production tree only
 * (nested). We flatten it into paths matching how they'd sit under
 * node_modules/ so package.json reads work the same way as the lockfile
 * path. Every entry returned here is, by construction, a production
 * dependency (npm ls --omit=dev already excludes dev-only packages).
 *
 * @param {string} root
 * @returns {PackageEntry[]}
 */
function readNpmLsProdPackages(root) {
  const result = spawnSync('npm', ['ls', '--omit=dev', '--json', '--all'], {
    cwd: root,
    encoding: 'utf8',
    shell: process.platform === 'win32',
  });
  const stdout = result.stdout || '{}';
  let tree;
  try {
    tree = JSON.parse(stdout);
  } catch {
    throw new Error('check-licenses: could not parse `npm ls --omit=dev --json` output');
  }
  /** @type {PackageEntry[]} */
  const entries = [];
  const seen = new Set();
  /** @param {any} node @param {string} prefix */
  function walk(node, prefix) {
    if (!node || typeof node !== 'object' || !node.dependencies) return;
    for (const [name, dep] of Object.entries(node.dependencies)) {
      const path = `${prefix}node_modules/${name}`;
      if (!seen.has(path)) {
        seen.add(path);
        entries.push({ path, name, dev: false });
      }
      walk(dep, `${path}/`);
    }
  }
  walk(tree, '');
  return entries;
}

/**
 * Top-level directory names under native/third_party/ that .gitmodules
 * declares as submodules — the only paths whose missing license evidence may
 * be deferred (uninitialized gitlink) instead of failing the gate.
 * @param {string} root
 * @returns {Set<string>}
 */
function declaredSubmoduleDirs(root) {
  const set = new Set();
  try {
    const text = readFileSync(join(root, '.gitmodules'), 'utf8');
    for (const m of text.matchAll(/^\s*path\s*=\s*(.+?)\s*$/gm)) {
      const p = m[1].replace(/\\/g, '/');
      if (p.startsWith('native/third_party/')) {
        set.add(p.slice('native/third_party/'.length).split('/')[0]);
      }
    }
  } catch {
    // no .gitmodules ⇒ no submodules ⇒ nothing deferrable
  }
  return set;
}

/**
 * Count of production dependencies DECLARED by the project's package.json
 * (fail-closed guard input: declared > 0 while 0 installed packages were
 * readable means the scan ran against a tree without node_modules).
 * @param {string} root
 * @returns {number}
 */
function declaredProdDepCount(root) {
  try {
    const pkg = JSON.parse(readFileSync(join(root, 'package.json'), 'utf8'));
    return pkg && typeof pkg === 'object' && pkg.dependencies ? Object.keys(pkg.dependencies).length : 0;
  } catch {
    return 0;
  }
}

/**
 * @param {string} root
 * @param {PackageEntry} entry
 * @returns {{ license: string | null | undefined; version: string | null; missingPackageJson: boolean }}
 */
function readPackageLicense(root, entry) {
  const pkgJsonPath = join(root, ...entry.path.split('/'), 'package.json');
  if (!existsSync(pkgJsonPath)) {
    return { license: undefined, version: null, missingPackageJson: true };
  }
  try {
    const pkg = JSON.parse(readFileSync(pkgJsonPath, 'utf8'));
    const version = typeof pkg.version === 'string' ? pkg.version : null;
    if (typeof pkg.license === 'string') {
      return { license: pkg.license, version, missingPackageJson: false };
    }
    // Legacy `licenses: [{ type }]` array — combine as an OR expression
    // (any one of the historically-listed licenses being acceptable is the
    // conventional reading of the old multi-license array field).
    if (Array.isArray(pkg.licenses) && pkg.licenses.length > 0) {
      const types = pkg.licenses.map((l) => (l && typeof l.type === 'string' ? l.type : null));
      if (types.every((t) => t)) {
        return { license: types.join(' OR '), version, missingPackageJson: false };
      }
    }
    return { license: null, version, missingPackageJson: false };
  } catch {
    return { license: null, version: null, missingPackageJson: false };
  }
}

/**
 * Attempts to apply a LICENSE_OVERRIDES entry to a package whose declared
 * license landed in the 'unknown' bucket (missing or unparseable). Never
 * called for declared allow/flag/deny licenses — the caller gates on
 * bucket === 'unknown', so an override can only fill a metadata gap, never
 * relax a declared license.
 *
 * @param {string} root
 * @param {PackageEntry} entry
 * @param {string | null} version installed version (from the package's own package.json)
 * @returns {{ applied: boolean; key: string; override: typeof LICENSE_OVERRIDES[string]; why?: string } | null}
 *   null when no override exists for this name@version.
 */
function tryLicenseOverride(root, entry, version) {
  if (!version) return null;
  const key = `${entry.name}@${version}`;
  const override = LICENSE_OVERRIDES[key];
  if (!override) return null;

  const evidencePath = join(root, ...entry.path.split('/'), override.licenseFile);
  let evidenceText;
  try {
    evidenceText = readFileSync(evidencePath, 'utf8');
  } catch {
    return {
      applied: false,
      key,
      override,
      why: `evidence file "${override.licenseFile}" is absent or unreadable — override IGNORED, deny stands`,
    };
  }
  if (!evidenceText.includes(override.mustContain)) {
    return {
      applied: false,
      key,
      override,
      why: `evidence file "${override.licenseFile}" does not contain the expected license text — override IGNORED, deny stands`,
    };
  }
  // The overriding SPDX id must itself clear the allow bucket; an override
  // can never introduce a flagged/denied/unknown license through the back
  // door.
  const { bucket } = classifyLicenseExpression(override.spdx);
  if (bucket !== 'allow') {
    return {
      applied: false,
      key,
      override,
      why: `override spdx "${override.spdx}" is not in the allow bucket — override IGNORED, deny stands`,
    };
  }
  return { applied: true, key, override };
}

/**
 * @param {string} root
 * @returns {{ ok: boolean; prodViolations: string[]; devViolations: string[]; notices: string[]; prodCount: number; allowedProd: {name: string, license: string}[] }}
 */
function runNpmHalf(root) {
  let entries = readLockfilePackages(root);
  let source = 'package-lock.json';
  if (entries === null) {
    console.warn(
      'check-licenses: no usable v3 package-lock.json found; falling back to `npm ls --omit=dev --json`.',
    );
    entries = readNpmLsProdPackages(root);
    source = 'npm ls --omit=dev';
  }

  const prodViolations = [];
  const devViolations = [];
  const allowedProd = [];
  const notices = [];
  let prodCount = 0;

  for (const entry of entries) {
    const { license, version, missingPackageJson } = readPackageLicense(root, entry);
    if (missingPackageJson) {
      // A lockfile entry with no installed package.json (e.g. optional dep
      // that didn't install on this platform). Nothing to check.
      continue;
    }
    const { bucket, detail } = classifyLicenseExpression(license);
    if (!entry.dev) prodCount++;

    if (bucket === 'allow') {
      if (!entry.dev) allowedProd.push({ name: entry.name, license: String(license) });
      continue;
    }

    // Overrides fill metadata gaps ONLY: they are consulted exclusively for
    // the 'unknown' bucket (missing/unparseable license). A declared
    // denied/flagged license is never overridden.
    let overrideNote = '';
    if (bucket === 'unknown') {
      const result = tryLicenseOverride(root, entry, version);
      if (result && result.applied) {
        notices.push(
          `license override applied: ${result.key} -> ${result.override.spdx} ` +
            `(reason: ${result.override.reason}; evidence: ${result.override.evidence})`,
        );
        if (!entry.dev) {
          allowedProd.push({ name: entry.name, license: `${result.override.spdx} (override)` });
        }
        continue;
      }
      if (result && !result.applied) {
        overrideNote = ` [override for ${result.key} NOT applied: ${result.why}]`;
      }
    }

    const label =
      bucket === 'unknown'
        ? `${entry.path}: missing/unparseable license (${JSON.stringify(license)})${overrideNote}`
        : bucket === 'flag'
          ? `${entry.path}: flagged license "${detail}" (requires native-style acknowledgment; npm deps cannot be acknowledged — treat as a denial and replace/vendor the license text before shipping)`
          : `${entry.path}: denied license "${detail}"`;

    if (entry.dev) {
      devViolations.push(label);
    } else {
      prodViolations.push(label);
    }
  }

  console.log(`check-licenses: npm half — source=${source}, production packages seen=${prodCount}`);

  // Fail closed: if the project DECLARES production dependencies but not a
  // single installed package was readable (node_modules absent or unreadable —
  // e.g. the gate ran before `npm ci`, or against a bare checkout), an empty
  // scan must not read as a clean pass.
  if (prodCount === 0 && declaredProdDepCount(root) > 0) {
    prodViolations.push(
      'no installed production packages were readable although package.json declares ' +
        'dependencies — node_modules is missing or unreadable; run `npm ci` before the gate',
    );
  }

  return {
    ok: prodViolations.length === 0,
    prodViolations,
    devViolations,
    notices,
    prodCount,
    allowedProd,
  };
}

// ---------------------------------------------------------------------------
// native half (extension point — D-N4 / N0.2)
// ---------------------------------------------------------------------------

/**
 * @typedef {Object} ManifestEntry
 * @property {string} name
 * @property {string} [version]
 * @property {string} [commit]
 * @property {string} spdx
 * @property {string} licenseFile
 * @property {string} scope
 * @property {boolean} [mplAcknowledged]
 * @property {string} [sourceUrl]
 * @property {string} [notes]
 */

/**
 * @param {string} root
 * @returns {{ ok: boolean; violations: string[]; notices: string[]; present: boolean }}
 */
function runNativeHalf(root) {
  const thirdPartyDir = join(root, 'native', 'third_party');
  const manifestPath = join(thirdPartyDir, 'MANIFEST.json');
  if (!existsSync(manifestPath)) {
    return { ok: true, violations: [], notices: [], present: false };
  }

  const violations = [];
  const notices = [];

  /** @type {ManifestEntry[]} */
  let manifest;
  try {
    manifest = JSON.parse(readFileSync(manifestPath, 'utf8'));
  } catch (err) {
    return {
      ok: false,
      violations: [`native/third_party/MANIFEST.json: could not parse JSON (${String(err)})`],
      notices: [],
      present: true,
    };
  }

  if (!Array.isArray(manifest)) {
    return {
      ok: false,
      violations: ['native/third_party/MANIFEST.json: expected a top-level array of entries'],
      notices: [],
      present: true,
    };
  }

  manifest.forEach((entry, i) => {
    const label = `MANIFEST[${i}]${entry && entry.name ? ` (${entry.name})` : ''}`;

    if (!entry || typeof entry !== 'object') {
      violations.push(`${label}: entry is not an object`);
      return;
    }
    for (const field of ['name', 'spdx', 'licenseFile', 'scope']) {
      if (typeof entry[field] !== 'string' || entry[field].trim() === '') {
        violations.push(`${label}: missing required field "${field}"`);
      }
    }
    if (typeof entry.licenseFile === 'string' && entry.licenseFile.trim() !== '') {
      const licenseFilePath = join(thirdPartyDir, entry.licenseFile);
      // Submodule-hosted evidence (e.g. CoolProp/externals/**) only exists in
      // checkouts that initialized the submodule; the web CI job and bare
      // clones don't. DEFER the existence check with a notice — never a
      // failure — but ONLY for paths whose top directory is declared as a
      // submodule in .gitmodules AND is absent/empty (an uninitialized
      // gitlink). A broken path outside a declared submodule still fails.
      // The spdx bucket check below always runs; any checkout that builds
      // the native tree (submodules recursive) re-verifies the file.
      const topSeg = entry.licenseFile.split('/')[0];
      let topDirEntries = null;
      try {
        topDirEntries = readdirSync(join(thirdPartyDir, topSeg));
      } catch {
        topDirEntries = null;
      }
      const uninitializedSubmodule =
        entry.licenseFile.includes('/') &&
        declaredSubmoduleDirs(root).has(topSeg) &&
        (topDirEntries === null || topDirEntries.length === 0);
      if (uninitializedSubmodule && !existsSync(licenseFilePath)) {
        notices.push(
          `${label}: licenseFile "${entry.licenseFile}" lives in an uninitialized submodule — ` +
            'existence check deferred to submodule-initialized checkouts (native CI jobs / dev builds)',
        );
      } else if (!existsSync(licenseFilePath)) {
        violations.push(`${label}: licenseFile "${entry.licenseFile}" does not exist`);
      } else {
        let stat;
        try {
          stat = statSync(licenseFilePath);
        } catch (err) {
          violations.push(`${label}: could not stat licenseFile "${entry.licenseFile}" (${String(err)})`);
          stat = null;
        }
        if (stat && stat.size === 0) {
          violations.push(`${label}: licenseFile "${entry.licenseFile}" is empty`);
        }
      }
    }

    if (typeof entry.spdx === 'string' && entry.spdx.trim() !== '') {
      const { bucket, detail } = classifyLicenseExpression(entry.spdx);
      if (bucket === 'unknown') {
        violations.push(`${label}: unparseable/unknown spdx expression "${entry.spdx}"`);
      } else if (bucket === 'deny') {
        violations.push(`${label}: denied license "${detail}"`);
      } else if (bucket === 'flag') {
        if (entry.mplAcknowledged !== true) {
          violations.push(
            `${label}: flagged license "${detail}" requires "mplAcknowledged": true in the MANIFEST entry`,
          );
        } else if (typeof entry.sourceUrl !== 'string' || entry.sourceUrl.trim() === '') {
          violations.push(
            `${label}: flagged license "${detail}" requires a non-empty "sourceUrl" for executable distribution`,
          );
        } else {
          notices.push(
            `${label}: flagged license "${detail}" — acknowledged; covered source: ${entry.sourceUrl}`,
          );
        }
      }
    }
  });

  return { ok: violations.length === 0, violations, notices, present: true };
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------

function parseArgs(argv) {
  let dir = process.cwd();
  for (let i = 0; i < argv.length; i++) {
    if (argv[i] === '--dir') {
      const value = argv[i + 1];
      if (!value) {
        throw new Error('check-licenses: --dir requires a path argument');
      }
      dir = isAbsolute(value) ? value : resolve(process.cwd(), value);
      i++;
    }
  }
  return { dir };
}

function main() {
  const { dir } = parseArgs(process.argv.slice(2));
  if (!existsSync(dir)) {
    console.error(`check-licenses: --dir target does not exist: ${dir}`);
    process.exitCode = 1;
    return;
  }

  console.log(`check-licenses: checking ${dir}`);
  console.log('');

  const npmResult = runNpmHalf(dir);

  if (npmResult.allowedProd.length > 0) {
    console.log('check-licenses: production dependencies (allowed licenses):');
    const uniq = new Map();
    for (const { name, license } of npmResult.allowedProd) {
      if (!uniq.has(name)) uniq.set(name, license);
    }
    for (const [name, license] of [...uniq.entries()].sort((a, b) => a[0].localeCompare(b[0]))) {
      console.log(`  - ${name}: ${license}`);
    }
    console.log('');
  }

  for (const notice of npmResult.notices) {
    console.log(`check-licenses: NOTICE — ${notice}`);
  }

  if (npmResult.prodViolations.length > 0) {
    console.error('check-licenses: FAIL — production dependency license violations:');
    for (const v of npmResult.prodViolations) console.error(`  - ${v}`);
    console.error('');
  } else {
    console.log('check-licenses: OK — no production dependency license violations.');
  }

  if (npmResult.devViolations.length > 0) {
    console.warn('check-licenses: WARN — devDependency-only license violations (non-fatal):');
    for (const v of npmResult.devViolations) console.warn(`  - ${v}`);
    console.warn('');
  }

  const nativeResult = runNativeHalf(dir);
  if (!nativeResult.present) {
    console.log('check-licenses: native half — native/third_party/MANIFEST.json absent, skipping.');
  } else {
    for (const notice of nativeResult.notices) {
      console.log(`check-licenses: NOTICE — ${notice}`);
    }
    if (nativeResult.violations.length > 0) {
      console.error('check-licenses: FAIL — native/third_party MANIFEST violations:');
      for (const v of nativeResult.violations) console.error(`  - ${v}`);
    } else {
      console.log('check-licenses: OK — native/third_party MANIFEST valid.');
    }
  }

  console.log('');
  if (!npmResult.ok || !nativeResult.ok) {
    console.error('check-licenses: GATE FAILED.');
    process.exitCode = 1;
    return;
  }
  console.log('check-licenses: GATE PASSED.');
}

main();
