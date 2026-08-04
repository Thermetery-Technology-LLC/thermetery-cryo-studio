#!/usr/bin/env node
/**
 * generate-third-party-notices.mjs — aggregate third-party license TEXTS for the
 * packaged native release (docs/legal/license-posture.md §5, action 5).
 *
 * Reads native/third_party/MANIFEST.json and emits one THIRD-PARTY-NOTICES.txt
 * containing, per entry: name / version / commit / SPDX id, followed by the
 * VERBATIM text of the entry's licenseFile. Shipping SPDX identifiers alone does
 * not satisfy MIT/BSD/Apache-2.0 binary-distribution obligations — the notice
 * text itself must accompany the package. MPL-family entries additionally emit
 * the MPL-2.0 §3.2(b) source-availability paragraph, built from the entry's
 * `sourceUrl` field.
 *
 * FAIL-CLOSED: an unreadable manifest, a missing or empty license file, or an
 * MPL-family entry without `sourceUrl` exits 1. Unlike check-licenses.mjs there
 * is NO uninitialized-submodule deferral: this runs in the release lane
 * (scripts/native/release.ps1 step 4), where the CoolProp submodule tree is
 * always filled — a notices file with holes must never ship.
 *
 * Scope note: this covers the NATIVE package only. The web app is not
 * distributed outside Thermetery today; if the web bundle ever ships
 * externally, add an equivalent aggregation over the production npm tree.
 *
 * Usage:
 *   node scripts/generate-third-party-notices.mjs [--dir <root>] [--out <file>]
 *
 * `--dir` points at an alternate project root (mirrors check-licenses.mjs; used
 * by the fixture self-test in src/engine/validation/thirdPartyNotices.test.ts).
 * Without `--out` the aggregate is written to stdout.
 */
import { existsSync, readFileSync, writeFileSync } from 'node:fs';
import { isAbsolute, join, resolve } from 'node:path';

const RULE = '-'.repeat(78);

function parseArgs(argv) {
  let dir = process.cwd();
  let out = null;
  for (let i = 0; i < argv.length; i++) {
    if (argv[i] === '--dir') {
      const value = argv[i + 1];
      if (!value) throw new Error('generate-third-party-notices: --dir requires a path argument');
      dir = isAbsolute(value) ? value : resolve(process.cwd(), value);
      i++;
    } else if (argv[i] === '--out') {
      const value = argv[i + 1];
      if (!value) throw new Error('generate-third-party-notices: --out requires a path argument');
      out = isAbsolute(value) ? value : resolve(process.cwd(), value);
      i++;
    }
  }
  return { dir, out };
}

/** MPL/CDDL-style weak-copyleft ids that carry a source-availability obligation on binaries. */
function needsSourcePointer(spdx) {
  return /\b(MPL|CDDL)-/.test(spdx);
}

function main() {
  const { dir, out } = parseArgs(process.argv.slice(2));
  const thirdPartyDir = join(dir, 'native', 'third_party');
  const manifestPath = join(thirdPartyDir, 'MANIFEST.json');

  if (!existsSync(manifestPath)) {
    console.error(`generate-third-party-notices: FAIL — manifest not found: ${manifestPath}`);
    process.exitCode = 1;
    return;
  }

  let manifest;
  try {
    manifest = JSON.parse(readFileSync(manifestPath, 'utf8'));
  } catch (err) {
    console.error(`generate-third-party-notices: FAIL — could not parse MANIFEST.json (${String(err)})`);
    process.exitCode = 1;
    return;
  }
  if (!Array.isArray(manifest) || manifest.length === 0) {
    console.error('generate-third-party-notices: FAIL — MANIFEST.json is not a non-empty array');
    process.exitCode = 1;
    return;
  }

  const errors = [];
  const sections = [];

  manifest.forEach((entry, i) => {
    const label = `MANIFEST[${i}]${entry && entry.name ? ` (${entry.name})` : ''}`;
    if (!entry || typeof entry !== 'object') {
      errors.push(`${label}: entry is not an object`);
      return;
    }
    for (const field of ['name', 'spdx', 'licenseFile']) {
      if (typeof entry[field] !== 'string' || entry[field].trim() === '') {
        errors.push(`${label}: missing required field "${field}"`);
        return;
      }
    }

    const licensePath = join(thirdPartyDir, entry.licenseFile);
    if (!existsSync(licensePath)) {
      errors.push(
        `${label}: licenseFile "${entry.licenseFile}" does not exist — ` +
          'if it lives in the CoolProp submodule, run `git submodule update --init --recursive` first',
      );
      return;
    }
    let text;
    try {
      text = readFileSync(licensePath, 'utf8');
    } catch (err) {
      errors.push(`${label}: could not read licenseFile "${entry.licenseFile}" (${String(err)})`);
      return;
    }
    if (text.trim() === '') {
      errors.push(`${label}: licenseFile "${entry.licenseFile}" is empty`);
      return;
    }

    const lines = [RULE, `${entry.name}${entry.version ? ` (${entry.version})` : ''}`, `SPDX: ${entry.spdx}`];
    if (entry.commit) lines.push(`Upstream pin: ${entry.commit}`);

    if (needsSourcePointer(entry.spdx)) {
      if (typeof entry.sourceUrl !== 'string' || entry.sourceUrl.trim() === '') {
        errors.push(
          `${label}: "${entry.spdx}" requires a source-availability pointer (MPL-2.0 §3.2(b)) — ` +
            'add a "sourceUrl" field to the MANIFEST entry',
        );
        return;
      }
      lines.push(
        '',
        `Source availability (MPL-2.0 §3.2(b)): the Source Code Form of this component,`,
        `at the pinned version above, is available from the upstream project at`,
        `${entry.sourceUrl} and from Thermetery Technology LLC on request, at no more`,
        `than the cost of distribution.`,
      );
    }

    sections.push(`${lines.join('\n')}\n\n${text.replace(/\s+$/, '')}\n`);
  });

  if (errors.length > 0) {
    console.error('generate-third-party-notices: FAIL — notices file would ship with holes:');
    for (const e of errors) console.error(`  - ${e}`);
    process.exitCode = 1;
    return;
  }

  const header = [
    'Cryo Studio — Third-Party Notices',
    '=================================',
    '',
    'Cryo Studio is proprietary software of Thermetery Technology LLC (see the',
    'accompanying LICENSE.txt). It includes the third-party components listed',
    'below, which remain governed by their own licenses. The full license text of',
    'each component is reproduced verbatim after its entry, as those licenses',
    'require.',
    '',
  ].join('\n');

  const output = `${header}\n${sections.join('\n')}`;
  if (out) {
    writeFileSync(out, output, 'utf8');
    console.log(
      `generate-third-party-notices: OK — ${manifest.length} components -> ${out}`,
    );
  } else {
    process.stdout.write(output);
  }
}

main();
