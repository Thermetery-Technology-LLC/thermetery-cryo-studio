#!/usr/bin/env node
/**
 * Build the notice bundle that accompanies the native executable.
 *
 * The source manifest remains the inventory of shipped components. This
 * generator adds what an SPDX-only inventory cannot provide: the complete
 * license text for every shipped component and, for MPL-family components,
 * a source-availability pointer for the covered source.
 *
 * Usage:
 *   node scripts/generate-third-party-notices.mjs [--dir <root>] [--out <file>]
 */
import { existsSync, readFileSync, writeFileSync } from 'node:fs';
import { isAbsolute, join, resolve } from 'node:path';

const RULE = '-'.repeat(78);

function parseArgs(argv) {
  let dir = process.cwd();
  let out = null;
  for (let i = 0; i < argv.length; i++) {
    if (argv[i] === '--dir') {
      const value = argv[++i];
      if (!value) throw new Error('--dir requires a path');
      dir = isAbsolute(value) ? value : resolve(process.cwd(), value);
    } else if (argv[i] === '--out') {
      const value = argv[++i];
      if (!value) throw new Error('--out requires a path');
      out = isAbsolute(value) ? value : resolve(process.cwd(), value);
    } else {
      throw new Error(`unknown argument: ${argv[i]}`);
    }
  }
  return { dir, out };
}

function isMplFamily(spdx) {
  return /\b(?:MPL|CDDL)-/.test(spdx);
}

function main() {
  const { dir, out } = parseArgs(process.argv.slice(2));
  const thirdPartyDir = join(dir, 'native', 'third_party');
  const manifestPath = join(thirdPartyDir, 'MANIFEST.json');

  if (!existsSync(manifestPath)) {
    throw new Error(`manifest not found: ${manifestPath}`);
  }

  const manifest = JSON.parse(readFileSync(manifestPath, 'utf8'));
  if (!Array.isArray(manifest) || manifest.length === 0) {
    throw new Error('MANIFEST.json must be a non-empty array');
  }

  const shipped = manifest.filter((entry) => entry?.scope === 'shipped');
  if (shipped.length === 0) {
    throw new Error('MANIFEST.json contains no scope="shipped" entries');
  }

  const sections = [];
  for (const [index, entry] of shipped.entries()) {
    const label = `shipped entry ${index}${entry?.name ? ` (${entry.name})` : ''}`;
    for (const field of ['name', 'spdx', 'licenseFile']) {
      if (typeof entry?.[field] !== 'string' || entry[field].trim() === '') {
        throw new Error(`${label}: missing ${field}`);
      }
    }

    const licensePath = join(thirdPartyDir, entry.licenseFile);
    if (!existsSync(licensePath)) {
      throw new Error(`${label}: license file does not exist: ${entry.licenseFile}`);
    }
    const licenseText = readFileSync(licensePath, 'utf8').trim();
    if (!licenseText) {
      throw new Error(`${label}: license file is empty: ${entry.licenseFile}`);
    }

    const heading = [
      RULE,
      `${entry.name}${entry.version ? ` (${entry.version})` : ''}`,
      `SPDX: ${entry.spdx}`,
    ];
    if (entry.commit) heading.push(`Upstream pin: ${entry.commit}`);

    if (isMplFamily(entry.spdx)) {
      if (typeof entry.sourceUrl !== 'string' || entry.sourceUrl.trim() === '') {
        throw new Error(`${label}: MPL-family entry requires sourceUrl`);
      }
      heading.push(
        '',
        'Covered source availability:',
        `  ${entry.sourceUrl}`,
        'The corresponding Source Code Form is available by reasonable means in a',
        'timely manner, at no more than the cost of distribution.',
      );
    } else if (typeof entry.sourceUrl === 'string' && entry.sourceUrl.trim() !== '') {
      heading.push(`Source: ${entry.sourceUrl}`);
    }

    sections.push(`${heading.join('\n')}\n\n${licenseText}\n`);
  }

  const header = [
    'Cryo Studio — Third-Party Notices',
    '==================================',
    '',
    'Cryo Studio is proprietary software of Thermetery Technology LLC.',
    'The components listed below are separate third-party works and remain',
    'governed by their respective licenses. Those license texts are reproduced',
    'verbatim below.',
    '',
  ].join('\n');

  const output = `${header}\n${sections.join('\n')}`;
  if (out) {
    writeFileSync(out, output, 'utf8');
    process.stdout.write(`wrote ${shipped.length} notices to ${out}\n`);
  } else {
    process.stdout.write(output);
  }
}

try {
  main();
} catch (error) {
  process.stderr.write(`generate-third-party-notices: ${error instanceof Error ? error.message : String(error)}\n`);
  process.exitCode = 1;
}
