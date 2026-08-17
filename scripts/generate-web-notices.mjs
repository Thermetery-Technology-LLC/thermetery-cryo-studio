#!/usr/bin/env node
/**
 * generate-web-notices.mjs — aggregate third-party notices for this product's
 * PRODUCTION npm dependency closure.
 *
 * Scope: the production dependency closure of package-lock.json — every
 * package npm would install without --omit=dev, i.e. everything the shipped
 * bundle may draw from. Development-only tooling (compilers, linters, test
 * runners) is not distributed and is not listed.
 *
 * Enumerates that closure from package-lock.json's v3 `packages` map (same
 * enumeration as scripts/check-licenses.mjs: every non-root entry under
 * node_modules/ whose `dev` flag is falsy), reads each installed package's
 * package.json for name / version / license / author, and emits one
 * THIRD-PARTY-NOTICES.md containing, per unique name@version:
 *
 *   - name, version, declared SPDX license expression, author/copyright line;
 *   - the VERBATIM text of the package's bundled LICENSE/LICENCE/COPYING file
 *     (and NOTICE file, when present — Apache-2.0 §4(d) requires NOTICE
 *     propagation), fenced as plain text.
 *
 * Shipping SPDX identifiers alone does not satisfy MIT/BSD/Apache-2.0
 * distribution obligations — the notice text itself must accompany the
 * distribution. Packages that ship no license text file are listed with their
 * declared license + author and collected into a "no bundled license text"
 * appendix so the gap is visible for counsel review, not silently dropped.
 *
 * FAIL-CLOSED: a missing/unparseable package-lock.json, a production package
 * whose installed package.json is missing (unless the lockfile marks it
 * `optional`), or a package with NO declared license and no verified override
 * exits 1.
 *
 * LICENSE_OVERRIDES mirrors scripts/check-licenses.mjs: it may vouch for a
 * package whose metadata LACKS a license field, keyed by exact name@version,
 * and only after the named on-disk evidence file verifies. It never relaxes a
 * declared license.
 *
 * Determinism: output is a pure function of package-lock.json + the installed
 * package files; entries are sorted by name@version; no timestamps, no
 * absolute paths. Running twice produces byte-identical output (LF endings).
 *
 * Usage:
 *   node scripts/generate-web-notices.mjs [--dir <root>] [--modules-root <dir>]
 *                                         [--out <file>] [--product <name>]
 *
 *   --dir           project root holding package-lock.json (default: cwd)
 *   --modules-root  root whose node_modules/ holds the installed packages
 *                   (default: --dir; lets the export lane read the source
 *                   checkout's installed tree before the cut has run npm ci)
 *   --out           write the aggregate here (default: stdout)
 *   --product       product name for the header (default: "Cryo Studio Web Core")
 */
import { existsSync, readdirSync, readFileSync, writeFileSync } from 'node:fs';
import { isAbsolute, join, resolve } from 'node:path';

const RULE = '-'.repeat(78);

const LICENSE_OVERRIDES = {
  'webgl-constants@1.1.1': {
    spdx: 'MIT',
    reason: 'package.json lacks a license field; upstream ships an MIT LICENSE file',
    licenseFile: 'LICENSE',
    mustContain: 'Permission is hereby granted, free of charge',
  },
};

function parseArgs(argv) {
  const opts = { dir: process.cwd(), modulesRoot: null, out: null, product: 'Cryo Studio Web Core' };
  for (let i = 0; i < argv.length; i++) {
    const key = argv[i];
    const take = () => {
      const value = argv[i + 1];
      if (!value) throw new Error(`generate-web-notices: ${key} requires an argument`);
      i++;
      return value;
    };
    if (key === '--dir') opts.dir = absolutize(take());
    else if (key === '--modules-root') opts.modulesRoot = absolutize(take());
    else if (key === '--out') opts.out = absolutize(take());
    else if (key === '--product') opts.product = take();
    else throw new Error(`generate-web-notices: unknown argument ${key}`);
  }
  if (!opts.modulesRoot) opts.modulesRoot = opts.dir;
  return opts;
}

function absolutize(p) {
  return isAbsolute(p) ? p : resolve(process.cwd(), p);
}

/** Normalize `license` metadata to a display string, or null when absent. */
function declaredLicense(pkg) {
  if (typeof pkg.license === 'string' && pkg.license.trim() !== '') return pkg.license.trim();
  if (pkg.license && typeof pkg.license === 'object' && typeof pkg.license.type === 'string') {
    return pkg.license.type.trim();
  }
  if (Array.isArray(pkg.licenses) && pkg.licenses.length > 0) {
    const types = pkg.licenses.map((l) => (l && typeof l.type === 'string' ? l.type.trim() : null));
    if (types.every((t) => t)) return types.join(' OR ');
  }
  return null;
}

/** Normalize `author` metadata (string or {name,email,url}) to a display line, or null. */
function authorLine(pkg) {
  const a = pkg.author;
  if (typeof a === 'string' && a.trim() !== '') return a.trim();
  if (a && typeof a === 'object') {
    const parts = [];
    if (typeof a.name === 'string' && a.name.trim() !== '') parts.push(a.name.trim());
    if (typeof a.email === 'string' && a.email.trim() !== '') parts.push(`<${a.email.trim()}>`);
    if (typeof a.url === 'string' && a.url.trim() !== '') parts.push(`(${a.url.trim()})`);
    if (parts.length > 0) return parts.join(' ');
  }
  return null;
}

/**
 * First plausible "Copyright ..." NOTICE line found in a license text, or null.
 *
 * Case-sensitive and plausibility-filtered (remediation C12): the old /i match
 * grabbed the Apache-2.0 body's own prose ("copyright notice that is included
 * in or attached to the work") as a dependency's attribution. A line counts
 * only when it starts with capital-C "Copyright" AND carries a real notice
 * signal — "(c)", the © sign, or a 4-digit year — and is not the Apache
 * appendix template ("[yyyy] [name of copyright owner]").
 */
function copyrightLineFrom(text) {
  const re = /^[ \t]*(Copyright[^\n\r]*)$/gm;
  let m;
  while ((m = re.exec(text)) !== null) {
    const line = m[1].trim();
    if (/\[yyyy\]/i.test(line)) continue; // Apache-2.0 appendix template, not a notice
    if (/\((c)\)|©|\b\d{4}\b/i.test(line)) return line;
  }
  return null;
}

/** License/notice text files bundled in a package dir, sorted for determinism. */
function licenseFilesIn(dir) {
  let entries;
  try {
    entries = readdirSync(dir, { withFileTypes: true });
  } catch {
    return [];
  }
  return entries
    .filter((e) => e.isFile() && /^(licen[cs]e|copying|notice)(\.|-|$)/i.test(e.name))
    .map((e) => e.name)
    .sort((a, b) => a.localeCompare(b, 'en'));
}

function main() {
  const { dir, modulesRoot, out, product } = parseArgs(process.argv.slice(2));

  const lockPath = join(dir, 'package-lock.json');
  if (!existsSync(lockPath)) {
    console.error(`generate-web-notices: FAIL — package-lock.json not found: ${lockPath}`);
    process.exitCode = 1;
    return;
  }
  let lock;
  try {
    lock = JSON.parse(readFileSync(lockPath, 'utf8'));
  } catch (err) {
    console.error(`generate-web-notices: FAIL — could not parse package-lock.json (${String(err)})`);
    process.exitCode = 1;
    return;
  }
  if (!(lock.lockfileVersion >= 3) || typeof lock.packages !== 'object' || lock.packages === null) {
    console.error('generate-web-notices: FAIL — a v3 package-lock.json with a `packages` map is required');
    process.exitCode = 1;
    return;
  }

  const errors = [];
  /** name@version -> section data (deduped across nested install paths). */
  const byKey = new Map();

  for (const [lockKey, meta] of Object.entries(lock.packages)) {
    if (lockKey === '' || !lockKey.includes('node_modules/')) continue;
    if (meta && meta.dev) continue; // production tree only

    const pkgDir = join(modulesRoot, ...lockKey.split('/'));
    const pkgJsonPath = join(pkgDir, 'package.json');
    if (!existsSync(pkgJsonPath)) {
      if (meta && meta.optional) continue; // platform-conditional package not installed here
      errors.push(`${lockKey}: installed package.json missing (run npm ci in the modules root first)`);
      continue;
    }
    let pkg;
    try {
      pkg = JSON.parse(readFileSync(pkgJsonPath, 'utf8'));
    } catch (err) {
      errors.push(`${lockKey}: could not parse package.json (${String(err)})`);
      continue;
    }

    const name = typeof pkg.name === 'string' && pkg.name !== '' ? pkg.name : lockKey.slice(lockKey.lastIndexOf('node_modules/') + 'node_modules/'.length);
    const version = typeof pkg.version === 'string' ? pkg.version : 'unknown';
    const key = `${name}@${version}`;
    if (byKey.has(key)) continue;

    let license = declaredLicense(pkg);
    let licenseNote = null;
    if (license === null) {
      const override = LICENSE_OVERRIDES[key];
      let verified = false;
      if (override) {
        try {
          verified = readFileSync(join(pkgDir, override.licenseFile), 'utf8').includes(override.mustContain);
        } catch {
          verified = false;
        }
      }
      if (override && verified) {
        license = override.spdx;
        licenseNote = `metadata gap override: ${override.reason} (verified against the bundled ${override.licenseFile})`;
      } else {
        errors.push(`${key}: no declared license and no verified override — refusing to ship an unlicensed entry`);
        continue;
      }
    }

    const texts = [];
    for (const fileName of licenseFilesIn(pkgDir)) {
      let text;
      try {
        text = readFileSync(join(pkgDir, fileName), 'utf8');
      } catch {
        continue;
      }
      if (text.trim() !== '') texts.push({ fileName, text: text.replace(/\r\n/g, '\n').replace(/\s+$/, '') });
    }

    byKey.set(key, {
      key,
      name,
      version,
      license,
      licenseNote,
      author: authorLine(pkg),
      copyright: texts.length > 0 ? copyrightLineFrom(texts[0].text) : null,
      texts,
    });
  }

  if (errors.length > 0) {
    console.error('generate-web-notices: FAIL — notices file would ship with holes:');
    for (const e of errors) console.error(`  - ${e}`);
    process.exitCode = 1;
    return;
  }

  const entries = [...byKey.values()].sort((a, b) => a.key.localeCompare(b.key, 'en'));
  const licenseCounts = new Map();
  for (const e of entries) licenseCounts.set(e.license, (licenseCounts.get(e.license) ?? 0) + 1);
  const withoutText = entries.filter((e) => e.texts.length === 0);

  const lines = [];
  lines.push(`# ${product} — Third-Party Notices`);
  lines.push('');
  lines.push(
    `${product} includes the third-party npm packages listed below (the`,
    'production dependency closure of `package-lock.json` — every package npm',
    'would install without `--omit=dev`), which remain governed by their own',
    'licenses. The bundled license text of each package is reproduced verbatim',
    'after its entry, as those licenses require. Development-only dependencies',
    '(compilers, linters, test runners) are not distributed with the product and',
    'are not listed.',
    '',
  );
  lines.push(`Packages: ${entries.length} unique name@version. By declared license:`);
  lines.push('');
  for (const [license, count] of [...licenseCounts.entries()].sort((a, b) => a[0].localeCompare(b[0], 'en'))) {
    lines.push(`- ${license}: ${count}`);
  }
  if (withoutText.length > 0) {
    lines.push('');
    lines.push(
      `${withoutText.length} package(s) declare a license but ship no license text file;`,
      'they are marked "(no bundled license text)" below and indexed in the appendix.',
    );
  }
  lines.push('');

  for (const e of entries) {
    lines.push(RULE);
    lines.push('');
    lines.push(`## ${e.name} (${e.version})`);
    lines.push('');
    lines.push(`- License: ${e.license}${e.licenseNote ? ` — ${e.licenseNote}` : ''}`);
    if (e.author) lines.push(`- Author: ${e.author}`);
    if (e.copyright && e.copyright !== e.author) lines.push(`- ${e.copyright}`);
    if (e.texts.length === 0) {
      lines.push('- (no bundled license text — declared license and author shown above)');
      lines.push('');
      continue;
    }
    for (const t of e.texts) {
      lines.push('');
      lines.push(`### ${e.name} — ${t.fileName}`);
      lines.push('');
      lines.push('```text');
      lines.push(t.text);
      lines.push('```');
    }
    lines.push('');
  }

  if (withoutText.length > 0) {
    lines.push(RULE);
    lines.push('');
    lines.push('## Appendix — packages without bundled license text');
    lines.push('');
    lines.push(
      'These packages declare a license in their metadata but do not ship a',
      'license text file in the installed package. Their declared license and',
      'author lines above are the shipped attribution; flagged for counsel review.',
      '',
    );
    for (const e of withoutText) lines.push(`- ${e.key} — ${e.license}`);
    lines.push('');
  }

  const output = lines.join('\n');
  if (out) {
    writeFileSync(out, output, 'utf8');
    console.log(`generate-web-notices: OK — ${entries.length} packages -> ${out}`);
  } else {
    process.stdout.write(output);
  }
}

main();
