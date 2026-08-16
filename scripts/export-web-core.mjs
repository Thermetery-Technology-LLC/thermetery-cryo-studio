#!/usr/bin/env node
/**
 * export-web-core.mjs — materialize the "Cryo Studio Web Core" open-source
 * staging cut from a source ref of the private monorepo.
 *
 * Policy of record: repo CLAUDE.md "Open core / closed native" +
 * docs/PLAN-v2.md Amendments 2026-08-04 and 2026-08-16 + the 2026-08 open-
 * sourcing audit. ALL of src/ is the designated open-source core; the native
 * app, docs/, validation reports, licensed-data lanes, and the cross-engine
 * native fixtures stay closed. This script is the ONE mechanical authority for
 * that boundary: it copies the manifest below out of a given git ref, deletes
 * and verifies-absent everything excluded, applies the scrub transforms
 * (native-path narration rewords, the bathStringParity web-only strip, the
 * .oxlintrc/.gitattributes/package.json edits), stamps the legal artifacts
 * (Apache-2.0 LICENSE, NOTICE, cut README from scripts/export-web-core-assets/),
 * generates THIRD-PARTY-NOTICES.md over the production npm tree
 * (scripts/generate-web-notices.mjs), runs a disclosure sweep, writes a
 * manifest log, and finally runs the standalone verification battery in the
 * output workspace.
 *
 * WHAT IS COPIED (from --ref):
 *   src/**  (minus the three excluded native-fixture tests, listed below)
 *   public/**, index.html, vite.config.ts, tsconfig{,.app,.node}.json
 *   package.json + package-lock.json   (package.json transformed)
 *   .oxlintrc.json                     (transformed: native ignorePattern dropped)
 *   .gitattributes                     (replaced: validation eol/binary rules only)
 *   scripts/{generate-goldens,check-licenses,check-bundle,validate-bench}.mjs
 *   scripts/lib/loadEngine.mjs
 *   validation/golden/cases/*.json (43) + validation/golden/expected/wasm-cpu/*.json (43)
 *   validation/meshes/cpu-evap.stl, validation/bench/example/*.csv
 *   validation/README.md               (replaced: web-only rewrite, source-hash pinned)
 *
 * WHAT IS EXCLUDED (deleted if archived, then verified absent):
 *   native/, docs/, .claude/, .github/, CLAUDE.md, AGENTS.md, ARCHITECTURE.md,
 *   README.md (root), LICENSE (proprietary), .gitmodules, .gitignore (replaced
 *   by a scrubbed asset), validation/golden/native-ownership.json,
 *   validation/golden/expected/native-transient/, validation/designs/,
 *   validation/reports/, scripts/native/, scripts/generate-third-party-notices.mjs
 *   (native-scoped), scripts/calibrate-rp948-*.mjs + scripts/lib/rp948-*
 *   (licensed-data lane), scripts/audit-bath-fluids.mjs,
 *   scripts/capture-novec-sat-table.mjs, scripts/export-design-fixtures.mjs,
 *   scripts/advisor-smoke.sh, and the three tests that verify cross-engine
 *   artifacts of the closed native product:
 *     src/engine/plate/transient/version.test.ts
 *     src/store/nativeWorkshopFixture.test.ts
 *     src/engine/validation/thirdPartyNotices.test.ts
 *
 * WHAT IS ADDED (from scripts/export-web-core-assets/ + generators; these
 * version with the exporter's own checkout, NOT with --ref):
 *   LICENSE (Apache-2.0), NOTICE, README.md, .gitignore, .gitattributes,
 *   validation/README.md, scripts/generate-web-notices.mjs,
 *   THIRD-PARTY-NOTICES.md (generated over the production npm tree).
 *
 * DETERMINISM / IDEMPOTENCE: the output tree is a pure function of (--ref, the
 * exporter checkout's assets + transform table, and the installed npm tree used
 * for notices). No wall-clock timestamps are written into the workspace or the
 * manifest log (provenance uses the source COMMIT date). Exact-match transforms
 * fail loudly when the source drifted from what the transform was authored
 * against, so a stale scrub can never silently half-apply. Re-running into the
 * same --out reproduces the tree byte-for-byte.
 *
 * USAGE:
 *   node scripts/export-web-core.mjs --out <dir> [--ref origin/main]
 *        [--repo <dir>] [--modules-root <dir>] [--manifest <file>]
 *        [--no-verify] [--force-out]
 *
 *   --out           output workspace (created; refuses a non-empty dir unless
 *                   it carries the .web-core-export marker or --force-out)
 *   --ref           source commit-ish (default origin/main)
 *   --repo          monorepo root (default: this script's parent directory)
 *   --modules-root  root whose node_modules feeds THIRD-PARTY-NOTICES.md
 *                   (default: --repo; the source checkout must have run npm ci)
 *   --manifest      manifest log path (default: <out>.export-manifest.json —
 *                   a SIBLING of the workspace, so the log never ships in it)
 *   --no-verify     skip the closing verification battery (npm ci + gates:web +
 *                   check:licenses + build + check:bundle + bench smoke)
 *
 * REQUIRES: git, tar (bsdtar ships with Windows 10+), Node >= 20, and network
 * access to the npm registry for the verification npm ci. No new npm deps.
 */
import { spawnSync } from 'node:child_process';
import {
  existsSync,
  mkdirSync,
  readdirSync,
  readFileSync,
  rmSync,
  unlinkSync,
  writeFileSync,
} from 'node:fs';
import { createHash } from 'node:crypto';
import { dirname, isAbsolute, join, relative, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const SCRIPT_DIR = dirname(fileURLToPath(import.meta.url));
const ASSETS_DIR = join(SCRIPT_DIR, 'export-web-core-assets');
const MARKER = '.web-core-export';

// ---------------------------------------------------------------------------
// Manifest: archive roots, exclusions, verified-absent list
// ---------------------------------------------------------------------------

/** Paths (git pathspecs) archived from the source ref. */
const ARCHIVE_ROOTS = [
  'src',
  'public',
  'index.html',
  'vite.config.ts',
  'tsconfig.json',
  'tsconfig.app.json',
  'tsconfig.node.json',
  'package.json',
  'package-lock.json',
  '.oxlintrc.json',
  'scripts/generate-goldens.mjs',
  'scripts/check-licenses.mjs',
  'scripts/check-bundle.mjs',
  'scripts/validate-bench.mjs',
  'scripts/lib/loadEngine.mjs',
  'validation/README.md',
  'validation/golden/cases',
  'validation/golden/expected/wasm-cpu',
  'validation/meshes/cpu-evap.stl',
  'validation/bench/example',
];

/** Files that arrive via an archive root but must NOT ship (deleted post-extract). */
const POST_EXTRACT_DELETIONS = [
  // Verifies native-generated transient golden dumps (validation/golden/expected/native-transient/).
  'src/engine/plate/transient/version.test.ts',
  // Verifies the native-app-edited design fixture (validation/designs/native-workshop-edited.design.json).
  'src/store/nativeWorkshopFixture.test.ts',
  // Self-tests scripts/generate-third-party-notices.mjs (native release lane, not in this cut).
  'src/engine/validation/thirdPartyNotices.test.ts',
];

/** Paths that must NOT exist in the finished workspace (the exclusion contract). */
const MUST_BE_ABSENT = [
  ...POST_EXTRACT_DELETIONS,
  'native',
  'docs',
  '.claude',
  '.github',
  '.gitmodules',
  'CLAUDE.md',
  'AGENTS.md',
  'ARCHITECTURE.md',
  'validation/golden/native-ownership.json',
  'validation/golden/expected/native-transient',
  'validation/designs',
  'validation/reports',
  'scripts/native',
  'scripts/generate-third-party-notices.mjs',
  'scripts/calibrate-rp948-slhx.mjs',
  'scripts/lib/rp948-slhx-calibration.mjs',
  'scripts/lib/rp948-slhx-calibration.test.mjs',
  'scripts/audit-bath-fluids.mjs',
  'scripts/capture-novec-sat-table.mjs',
  'scripts/export-design-fixtures.mjs',
  'scripts/advisor-smoke.sh',
];

// ---------------------------------------------------------------------------
// Assets: new files stamped into the cut (contents live in export-web-core-assets/)
// ---------------------------------------------------------------------------

const ASSET_COPIES = [
  { asset: 'cut-LICENSE', dest: 'LICENSE' },
  { asset: 'cut-NOTICE', dest: 'NOTICE' },
  { asset: 'cut-README.md', dest: 'README.md', template: true },
  { asset: 'cut-gitignore', dest: '.gitignore' },
  { asset: 'cut-gitattributes', dest: '.gitattributes' },
  { asset: 'cut-validation-README.md', dest: 'validation/README.md' },
];

/**
 * The replaced validation/README.md is pinned to the source bytes it was
 * authored against (blob 62b5391:validation/README.md): if upstream edits
 * validation/README.md, this hash stops matching and the export fails until
 * the asset rewrite is re-reviewed against the new source.
 */
const VALIDATION_README_SOURCE_SHA256 = '21dc2e8f250ce45da1a431f37a217f7f5393395200bd9d4a16a94bf169b0c9fb';

// ---------------------------------------------------------------------------
// Scrub transforms
// ---------------------------------------------------------------------------

/**
 * Exact-match string replacements applied to archived files (LF bytes). Every
 * `old` must occur EXACTLY ONCE in its file or the export fails — that is the
 * drift guard: an upstream edit to a scrubbed narration forces a reviewed
 * update of this table instead of silently shipping the new text.
 *
 * Scrub policy (audit spec): preserve honesty about the closed-source native
 * product's existence while removing its file paths and code symbols.
 */
const STRING_TRANSFORMS = [
  {
    file: 'src/engine/format.ts',
    old: ' * (`native/tests/fixtures/modules/**`, `expected/**`), so a host-locale-dependent\n',
    new: ' * (`expected/**` and the native app\'s module fixtures), so a host-locale-dependent\n',
  },
  {
    file: 'src/engine/format.ts',
    old:
      ' * The grouping is US (comma every three digits), which is what the presentation\n' +
      ' * boundary already pins on both sides of the mirror: `src/ui/units.ts` builds\n' +
      " * its `Intl.NumberFormat('en-US', …)` and its native twin `groupInteger` in\n" +
      " * `native/libs/app/src/units.cpp` inserts ','. `groupInteger` below is a 1:1\n" +
      ' * transliteration of that C++ helper (same expressions), so an engine-side\n' +
      ' * native twin, should one ever be needed, is a copy rather than a re-derivation.\n' +
      ' * Today the native engine does not need one: `native/libs/plate/src/voxelize.cpp`\n' +
      ' * emits code-only warning messages, and warning parity compares codes, never\n' +
      ' * message text (CLAUDE.md, "Warning parity").\n',
    new:
      ' * The grouping is US (comma every three digits), which is what the presentation\n' +
      ' * boundary already pins on both sides of the mirror: `src/ui/units.ts` builds\n' +
      " * its `Intl.NumberFormat('en-US', …)` and the closed-source native app's\n" +
      " * formatter inserts ','. `groupInteger` below is a 1:1 transliteration of that\n" +
      ' * C++ helper (same expressions), so an engine-side native twin, should one ever\n' +
      ' * be needed, is a copy rather than a re-derivation. Today the closed-source\n' +
      ' * native engine does not need one: its voxelizer emits code-only warning\n' +
      ' * messages, and warning parity compares codes, never message text.\n',
  },
  {
    file: 'src/engine/format.ts',
    old: ' * Mirror of `groupInteger` in `native/libs/app/src/units.cpp`.\n',
    new: " * Mirror of the closed-source native app's `groupInteger` helper.\n",
  },
  {
    file: 'src/engine/format.test.ts',
    old:
      " * machine whose locale groups with '.' or ' ' — which is exactly the class of\n" +
      ' * bug that made `native/tests/fixtures/modules/voxelize/voxelize-oversized-grid.json`\n' +
      ' * reproducible only on the machine that froze it.\n',
    new:
      " * machine whose locale groups with '.' or ' ' — which is exactly the class of\n" +
      ' * bug that once made a committed native-app module fixture reproducible only\n' +
      ' * on the machine that froze it.\n',
  },
  {
    file: 'src/engine/validation/determinismGuard.test.ts',
    old:
      ' * at all, which is why `native/libs/app/src/units.cpp` hand-rolls\n' +
      ' * `groupInteger`. So the engine formats with pure string arithmetic\n',
    new:
      ' * at all, which is why the closed-source native app hand-rolls its integer\n' +
      ' * grouping helper. So the engine formats with pure string arithmetic\n',
  },
  {
    file: 'src/engine/plate/bath/warnings.ts',
    old: ' * The message strings are PINNED: the native transliteration lane (bath.cpp / warnings.cpp)\n',
    new: ' * The message strings are PINNED: the closed-source native transliteration lane\n',
  },
  {
    file: 'src/engine/plate/bath/warnings.ts',
    old: ' * native/libs/core/src/warnings_registry.cpp. Message factories land alongside the emission\n',
    new: " * the closed-source native app's warnings registry. Message factories land alongside the emission\n",
  },
  {
    file: 'src/engine/plate/bath/warnings.ts',
    old: '// All messages byte-pinned for the native mirror (bath.cpp / warnings.cpp). Do not reword.\n',
    new: '// All messages byte-pinned for the closed-source native mirror. Do not reword.\n',
  },
  {
    file: 'src/engine/plate/ihs/warnings.ts',
    old: ' * MULTISET only; messages are NEVER parity-gated. The native emission sites (simulate.cpp) use\n',
    new: ' * MULTISET only; messages are NEVER parity-gated. The closed-source native emission sites use\n',
  },
  {
    file: 'src/engine/plate/ihs/warnings.ts',
    old: ' * Every code is registered with its severities in native/libs/core/src/warnings_registry.cpp.\n',
    new: " * Every code is registered with its severities in the closed-source native app's warnings registry.\n",
  },
  {
    file: 'src/engine/plate/tec/warnings.ts',
    old: ' * The message strings are PINNED: the native transliteration lane (tec.cpp / warnings.cpp)\n',
    new: ' * The message strings are PINNED: the closed-source native transliteration lane\n',
  },
  {
    file: 'src/engine/plate/tec/warnings.ts',
    old: ' * native/libs/core/src/warnings_registry.cpp.\n',
    new: " * the closed-source native app's warnings registry.\n",
  },
  {
    file: 'src/engine/plate/tec/model.ts',
    old: ' * is the analytic core, transliterated 1:1 into native/libs/plate/src/tec.cpp.\n',
    new: ' * is the analytic core, mirrored 1:1 by the closed-source native implementation.\n',
  },
  {
    file: 'src/engine/plate/tec/fold.ts',
    old: ' * (bootstrap). Transliterated 1:1 into native/libs/plate/src/tec.cpp.\n',
    new: ' * (bootstrap). Mirrored 1:1 by the closed-source native implementation.\n',
  },
  {
    file: 'src/engine/plate/tec/couple.ts',
    old: ' * Transliterated 1:1 into native/libs/plate/src/tec.cpp.\n',
    new: ' * Mirrored 1:1 by the closed-source native implementation.\n',
  },
  {
    file: 'src/engine/plate/contactMaterials.ts',
    old:
      ' * MIRROR + GATE: native twin `native/libs/plate/src/contact_materials.cpp` (1:1, same literal\n' +
      ' * decimals). Both engines machine-verify their compiled table against the shared manifest\n' +
      ' * `contactMaterials.parity.json` — web `contactMaterials.test.ts`, native\n' +
      ' * `plate::contact_materials` — so a one-sided edit cannot ship green (the bathStringParity\n' +
      ' * dynamic-manifest pattern applied to data).\n',
    new:
      ' * MIRROR + GATE: the closed-source native app compiles a 1:1 twin of this table (same literal\n' +
      ' * decimals). Both engines machine-verify their compiled table against the shared manifest\n' +
      " * `contactMaterials.parity.json` — web `contactMaterials.test.ts`, plus the native app's\n" +
      ' * counterpart gate — so a one-sided edit cannot ship green (the bathStringParity\n' +
      ' * dynamic-manifest pattern applied to data).\n',
  },
  {
    file: 'src/engine/plate/contactMaterials.ts',
    old:
      '// Lives HERE beside the table rather than in loadMapModel.ts/cryo::app::loadmap because it is\n' +
      '// pure table+arithmetic presentation (no interaction transitions) and both UIs must compose\n' +
      "// the SAME per-layer values the engine's composeContactResistance would (total ≡ Σ rows in\n" +
      '// order). Native twin: contact_materials.{hpp,cpp} contactStackBreakdown.\n',
    new:
      "// Lives HERE beside the table rather than in loadMapModel.ts (or the native app's load-map\n" +
      '// model) because it is pure table+arithmetic presentation (no interaction transitions) and\n' +
      "// both UIs must compose the SAME per-layer values the engine's composeContactResistance\n" +
      '// would (total ≡ Σ rows in order). The closed-source native app mirrors this breakdown helper.\n',
  },
  {
    file: 'src/engine/plate/contactMaterials.ts',
    old: ' * material id (the UI renders nothing). Native twin: contactStackMeshed in contact_materials.cpp.\n',
    new: ' * material id (the UI renders nothing). The closed-source native app mirrors this helper.\n',
  },
  {
    file: 'src/ui/platelab/loadMapModel.ts',
    old:
      ' * Pure load-map editor model. This is the TypeScript source counterpart of\n' +
      ' * native/libs/app/loadmap: selection, pointer gestures, CRUD and preset policy\n' +
      ' * live here; LoadMapEditor.tsx only binds DOM events and renders the result.\n',
    new:
      ' * Pure load-map editor model. This is the TypeScript source counterpart of the\n' +
      " * closed-source native app's load-map editor: selection, pointer gestures, CRUD\n" +
      ' * and preset policy live here; LoadMapEditor.tsx only binds DOM events and\n' +
      ' * renders the result.\n',
  },
  {
    file: 'src/store/designFile.test.ts',
    old:
      '    // Sources: docs/PLAN-E9-transient.md:33 ("the native-only `HeatSourceRect.powerProfile?`\n' +
      '    // needs NO web change") and native/libs/app/src/app_state.cpp:280, where native reads\n' +
      '    // sj["powerProfile"] straight off the raw source. Do NOT widen HeatSourceRect.\n',
    new:
      '    // Sources: the transient design records ("the native-only `HeatSourceRect.powerProfile?`\n' +
      "    // needs NO web change\") and the closed-source native app's design-file reader, which reads\n" +
      '    // sj["powerProfile"] straight off the raw source. Do NOT widen HeatSourceRect.\n',
  },
  {
    file: 'src/engine/plate/transient/version.ts',
    old:
      '/**\n' +
      " * E9/α transient engine version (D-E9-11). Stamped onto the native `plate-e9-*` golden family's\n" +
      ' * TransientResult provenance and carried in `cryo::plate::E9_ENGINE_VERSION` (the native twin in\n' +
      ' * `native/libs/plate/include/cryo/plate/transient.hpp`). Bump + regenerate semantics are identical\n' +
      ' * to `E1_ENGINE_VERSION` / `COUPLED_ENGINE_VERSION`.\n' +
      ' *\n' +
      ' * The α transient orchestration is NATIVE-ONLY (D-E9-2): the web engine runs only the mirrored\n' +
      ' * mass-term primitive (the `fdm` module-parity golden), never the transient march. This module is\n' +
      ' * therefore the version-only WEB HOME of the constant (the `bath`/`tec`/`ihs` `version.ts` house\n' +
      ' * pattern) — it has no web solver consumer and is deliberately NOT wired into\n' +
      ' * `caseRunner.currentProvenanceVersions()` (no web-generated golden stamps it; the native golden\n' +
      ' * family owns its provenance gate). It exists so the two engines share one spelled constant and a\n' +
      ' * future web transient port has its home already carved. The shared spelling IS gated:\n' +
      ' * `version.test.ts` pins this constant against the `engineVersion` stamped inside every committed\n' +
      ' * `validation/golden/expected/native-transient/*.json` dump (review F-8), so a native bump without\n' +
      ' * regeneration byte-fails natively and a regeneration without moving this constant fails here.\n' +
      ' */\n',
    new:
      '/**\n' +
      ' * E9/α transient engine version (D-E9-11). The transient orchestration itself is NATIVE-ONLY\n' +
      ' * (D-E9-2): it ships in the closed-source native app, and the web engine runs only the mirrored\n' +
      ' * backward-Euler mass-term primitive (the `fdm` module-parity golden), never the transient march.\n' +
      ' * This module is therefore the version-only WEB HOME of the constant (the `bath`/`tec`/`ihs`\n' +
      ' * `version.ts` house pattern) — it has no web solver consumer and is deliberately NOT wired into\n' +
      ' * `caseRunner.currentProvenanceVersions()` (no web-generated golden stamps it). It exists so the\n' +
      ' * two engines share one spelled constant and a future web transient port has its home already\n' +
      ' * carved. The native product stamps the same spelling onto its transient golden dumps and gates\n' +
      ' * the pairing on its side; that cross-engine fixture family lives outside this cut. Bump +\n' +
      ' * regenerate semantics are identical to `E1_ENGINE_VERSION` / `COUPLED_ENGINE_VERSION`.\n' +
      ' */\n',
  },
  {
    file: 'src/engine/coupled/version.ts',
    old: ' * regenerate the coupled goldens in the same commit. Native twin: cryo::coupled::COUPLED_ENGINE_VERSION.\n',
    new: ' * regenerate the coupled goldens in the same commit. The closed-source native engine mirrors this constant.\n',
  },
  {
    file: 'src/ui/platelab/bathStringParity.test.ts',
    old:
      ' * present, byte-identical, in the web Plate-Lab UI sources. The native half\n' +
      ' * (cryostudio::bath_string_parity) asserts the SAME manifest against the .cpp twins. A one-sided\n',
    new:
      ' * present, byte-identical, in the web Plate-Lab UI sources. The closed-source native app runs a\n' +
      ' * counterpart gate over its own UI sources against its copy of the same string list. A one-sided\n',
  },
  {
    file: 'src/ui/platelab/bathStringParity.test.ts',
    old: 'interface Manifest {\n  webSources: string[];\n  nativeSources: string[];\n  strings: string[];\n}\n',
    new: 'interface Manifest {\n  webSources: string[];\n  strings: string[];\n}\n',
  },
  {
    file: 'src/ui/platelab/sliceStreamlines.parity.test.ts',
    old:
      ' * exact equality — no tolerance anywhere. The native half\n' +
      ' * (cryostudio::slice_streamlines_parity) verifies the SAME fixture against the\n' +
      ' * C++ twins (extractPlateSlice, native computeStreamlines), so a one-sided\n' +
      ' * arithmetic edit to either engine fails that side\'s gate.\n',
    new:
      ' * exact equality — no tolerance anywhere. The closed-source native app runs a\n' +
      ' * counterpart gate that verifies the SAME fixture against its C++ twins, so a\n' +
      ' * one-sided arithmetic edit to either engine fails that side\'s gate.\n',
  },
  {
    file: 'src/ui/platelab/sliceStreamlines.parity.json',
    old: 'cryostudio::slice_streamlines_parity (native, fixture path via CRYO_SLICE_PARITY_FIXTURE) rebuild',
    new: "the closed-source native app's counterpart gate rebuild",
  },
  {
    file: 'src/engine/plate/contactMaterials.parity.json',
    old: 'plate::contact_materials (native) compares contact_materials.cpp field-for-field via the CRYO_CONTACT_MANIFEST env path',
    new: "the closed-source native app's counterpart data gate compares its compiled table field-for-field against this same manifest",
  },
  {
    file: 'src/domain/plate/plateMaterials.parity.json',
    old: 'app::plate_material (native) compares plate_material.cpp field-for-field via the CRYO_PLATE_MATERIALS_MANIFEST env path',
    new: "the closed-source native app's counterpart data gate compares its compiled table field-for-field against this same manifest",
  },
  {
    file: 'validation/golden/cases/plate-e9-tieback-constant.json',
    old:
      'the native cryostudio::transient_golden gate additionally marches this spec+profiles and byte-gates ' +
      'validation/golden/expected/native-transient/<caseId>.json.',
    new:
      'the closed-source native app additionally marches this spec+profiles and byte-gates ' +
      'its own transient golden dumps (outside this cut).',
  },
];

/** Web-only replacement for bathStringParity.json's `_comment` (nativeSources is deleted). */
const BATH_STRING_PARITY_COMMENT =
  'E7δ Plate-Lab UI string-parity contract (ui F2 / regress#8; GENERALIZED at δ-final beyond the α bath ' +
  'strings to cover the E7β single-phase, E7γ TEC, and E7ε loop/fluid mirrored strings — the file name is ' +
  'kept to avoid churning the gate imports). The SINGLE source of truth for the mirrored Plate-Lab strings: ' +
  'bathStringParity.test.ts verifies that every listed string appears byte-identically in the web UI sources ' +
  'below, and the closed-source native app runs a counterpart gate over its own UI sources against its copy ' +
  "of this list, so a one-sided edit to any listed string fails that side's gate until the manifest and the " +
  'other engine move together. Each entry is matched after a normalization that collapses ASCII whitespace ' +
  'runs and removes adjacent-literal concatenation joins (\' + \' / " + " / " "), so JSX line-wraps and C++ ' +
  'literal splits are format-agnostic. Special chars are raw UTF-8 (U+2248 approx, U+2212 minus, U+00B0 ' +
  'degree, U+2014 em-dash, U+0394 capital delta) and pass through untouched. Composed-with-VARIABLE readouts ' +
  '(assembled from fmtMm/fmtT + separator fragments at render time) are out of scope for this substring gate ' +
  '— only strings that are LITERALS on both sides are listed; exhaustiveness is not machine-enforced ' +
  '(recorded residual limitation). Dropdown labels rendered dynamically from registries are gated by adding ' +
  'the registry sources to the source list: designPresets.ts (design presets) and contactMaterials.ts (the ' +
  'stack-calculator TIM names, whose k values + provenance identity ride the DEDICATED data gate ' +
  'contactMaterials.test.ts vs contactMaterials.parity.json, which this string gate does not replace).';

// ---------------------------------------------------------------------------
// Disclosure sweep
// ---------------------------------------------------------------------------

/**
 * Hard-fail terms: any hit outside the allowlist below fails the export.
 * The bare word "native" is deliberately NOT hard-fail — honest references to
 * the closed-source native product's existence are policy-permitted; what may
 * not ship are its file PATHS and code symbols, which the path-shaped terms
 * below catch. Bare-word "native" counts are reported per file in the manifest.
 */
const SWEEP_HARD_TERMS = [
  { name: 'native-path', re: /native[\\/](?!$)[\w.]/g },
  { name: 'cryo-symbol', re: /\bcryo(?:studio)?::/g },
  { name: 'thermetery.com', re: /thermetery\.com/gi },
  { name: 'titan-rtx', re: /titan\s*rtx/gi },
  { name: 'rp948', re: /rp[-_]?948/gi },
  { name: 'ashrae', re: /ashrae/gi },
  { name: 'windows-user-path', re: /[A-Za-z]:\\+Users\b/g },
  { name: 'administrator', re: /administrator/gi },
  { name: 'private-key', re: /-----BEGIN [A-Z ]*PRIVATE KEY-----/g },
  { name: 'aws-key', re: /\bAKIA[0-9A-Z]{16}\b/g },
  { name: 'github-token', re: /\b(?:ghp_[A-Za-z0-9]{36}|github_pat_[A-Za-z0-9_]{22,})\b/g },
  { name: 'slack-token', re: /\bxox[baprs]-[A-Za-z0-9-]{10,}\b/g },
  { name: 'google-key', re: /\bAIza[0-9A-Za-z_-]{35}\b/g },
  { name: 'anthropic-openai-key', re: /\bsk-(?:ant|proj|live)-[A-Za-z0-9_-]{10,}\b/g },
];

/** Justified hits: {file, term, justification}. Anything else fails. */
const SWEEP_ALLOWLIST = [
  {
    file: 'scripts/check-licenses.mjs',
    term: 'native-path',
    justification:
      "functional repo-layout constant: the script's optional native/third_party MANIFEST half " +
      'silently no-ops when the directory is absent (it is absent in this cut); discloses only ' +
      'that a third-party manifest exists, no closed implementation detail',
  },
  {
    file: 'src/engine/validation/checkLicenses.test.ts',
    term: 'native-path',
    justification:
      'fixture paths for the check-licenses self-test: the test builds throwaway temp trees ' +
      'containing a fake native/third_party/MANIFEST.json to prove the script handles both ' +
      'presence and absence; same disclosure class as the script it tests',
  },
  {
    file: 'src/engine/cycle/captube.ts',
    term: 'ashrae',
    justification:
      'public-literature citation (Wolf & Pate / ACRC TR-53 / ASHRAE Handbook rating-chart ' +
      'correlation FAMILY) documenting the model lineage; no licensed data values are present',
  },
  {
    file: 'README.md',
    term: 'thermetery.com',
    justification: 'the designated contact address in the cut README (the one permitted hit)',
  },
];

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

function fail(msg) {
  console.error(`export-web-core: FAIL — ${msg}`);
  process.exit(1);
}

function run(cmd, args, opts = {}) {
  const result = spawnSync(cmd, args, {
    encoding: opts.binary ? 'buffer' : 'utf8',
    maxBuffer: 1024 * 1024 * 512,
    shell: false,
    ...opts.spawn,
  });
  if (result.error) fail(`${cmd} ${args.join(' ')}: ${String(result.error)}`);
  if (result.status !== 0 && !opts.allowFail) {
    const stderr = opts.binary ? '' : String(result.stderr ?? '');
    fail(`${cmd} ${args.join(' ')} exited ${result.status}\n${stderr}`);
  }
  return result;
}

/** npm and friends need shell resolution on Windows (npm.cmd). */
function runTool(cmd, args, cwd) {
  const result = spawnSync(cmd, args, {
    cwd,
    stdio: 'inherit',
    shell: process.platform === 'win32',
  });
  return result.status ?? -1;
}

function sha256(buf) {
  return createHash('sha256').update(buf).digest('hex');
}

function readText(path) {
  return readFileSync(path, 'utf8');
}

function writeTextLf(path, text) {
  mkdirSync(dirname(path), { recursive: true });
  writeFileSync(path, text.replace(/\r\n/g, '\n'), 'utf8');
}

function listFiles(root, skip = new Set(['node_modules', 'dist', '.git'])) {
  const out = [];
  const walk = (dir) => {
    for (const entry of readdirSync(dir, { withFileTypes: true }).sort((a, b) => a.name.localeCompare(b.name, 'en'))) {
      if (skip.has(entry.name)) continue;
      const full = join(dir, entry.name);
      if (entry.isDirectory()) walk(full);
      else if (entry.isFile()) out.push(full);
    }
  };
  walk(root);
  return out;
}

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------

function parseArgs(argv) {
  const opts = {
    ref: 'origin/main',
    repo: resolve(SCRIPT_DIR, '..'),
    out: null,
    modulesRoot: null,
    manifest: null,
    verify: true,
    forceOut: false,
  };
  for (let i = 0; i < argv.length; i++) {
    const key = argv[i];
    const take = () => {
      const value = argv[i + 1];
      if (!value) fail(`${key} requires an argument`);
      i++;
      return value;
    };
    if (key === '--ref') opts.ref = take();
    else if (key === '--repo') opts.repo = abs(take());
    else if (key === '--out') opts.out = abs(take());
    else if (key === '--modules-root') opts.modulesRoot = abs(take());
    else if (key === '--manifest') opts.manifest = abs(take());
    else if (key === '--no-verify') opts.verify = false;
    else if (key === '--force-out') opts.forceOut = true;
    else fail(`unknown argument ${key}`);
  }
  if (!opts.out) fail('--out <dir> is required');
  if (!opts.modulesRoot) opts.modulesRoot = opts.repo;
  if (!opts.manifest) opts.manifest = `${opts.out}.export-manifest.json`;
  return opts;
}

function abs(p) {
  return isAbsolute(p) ? p : resolve(process.cwd(), p);
}

function main() {
  const opts = parseArgs(process.argv.slice(2));
  const { repo, out } = opts;

  // -- resolve the source ref ------------------------------------------------
  const sha = run('git', ['-C', repo, 'rev-parse', `${opts.ref}^{commit}`]).stdout.trim();
  const commitDate = run('git', ['-C', repo, 'show', '-s', '--format=%cI', sha]).stdout.trim();
  console.log(`export-web-core: source ${opts.ref} = ${sha} (committed ${commitDate})`);

  // -- prepare the output workspace -----------------------------------------
  if (existsSync(out)) {
    const contents = readdirSync(out);
    if (contents.length > 0) {
      if (!opts.forceOut && !existsSync(join(out, MARKER))) {
        fail(`--out ${out} is non-empty and carries no ${MARKER} marker; refusing (use --force-out)`);
      }
      // Reset the managed tree but keep node_modules so a re-verify is fast.
      for (const name of contents) {
        if (name === 'node_modules') continue;
        rmSync(join(out, name), { recursive: true, force: true });
      }
    }
  }
  mkdirSync(out, { recursive: true });
  writeTextLf(join(out, MARKER), `web-core export workspace (scripts/export-web-core.mjs)\nsource: ${sha}\n`);

  // -- materialize the archive roots from the ref ----------------------------
  // core.autocrlf is forced OFF for the archive so the extracted bytes are the
  // stored LF blobs on every machine (a Windows autocrlf=true checkout would
  // otherwise CRLF-convert the archive and break both the exact-match
  // transforms and the byte determinism of the workspace).
  const tarPath = join(out, '.export.tar');
  run('git', ['-C', repo, '-c', 'core.autocrlf=false', 'archive', '--format=tar', '-o', tarPath, sha, '--', ...ARCHIVE_ROOTS]);
  run('tar', ['-xf', tarPath, '-C', out]);
  unlinkSync(tarPath);

  // -- post-extract deletions -------------------------------------------------
  const deleted = [];
  for (const rel of POST_EXTRACT_DELETIONS) {
    const p = join(out, rel);
    if (!existsSync(p)) fail(`expected to delete ${rel} but it was not archived — manifest drift`);
    unlinkSync(p);
    deleted.push(rel);
  }

  // -- exclusion contract -----------------------------------------------------
  const verifiedAbsent = [];
  for (const rel of MUST_BE_ABSENT) {
    if (existsSync(join(out, rel))) fail(`exclusion violated: ${rel} exists in the output workspace`);
    verifiedAbsent.push(rel);
  }

  // -- golden fixture count pin ----------------------------------------------
  const caseCount = readdirSync(join(out, 'validation/golden/cases')).filter((f) => f.endsWith('.json')).length;
  const expectedCount = readdirSync(join(out, 'validation/golden/expected/wasm-cpu')).filter((f) =>
    f.endsWith('.json'),
  ).length;
  if (caseCount !== 43 || expectedCount !== 43) {
    fail(`golden fixture count drift: ${caseCount} cases / ${expectedCount} expected (43/43 pinned)`);
  }

  // -- transforms -------------------------------------------------------------
  const transformed = [];

  // package.json: Apache-2.0 id, drop the licensed-data-lane scripts, add notices:web.
  {
    const rel = 'package.json';
    const path = join(out, rel);
    const before = readText(path);
    const pkg = JSON.parse(before);
    if (!pkg.scripts || !pkg.scripts['gates:web']) fail('package.json drift: scripts.gates:web missing');
    if (!pkg.scripts['rp948:calibrate'] || !pkg.scripts['rp948:test']) {
      fail('package.json drift: expected rp948 scripts to remove are absent');
    }
    delete pkg.scripts['rp948:calibrate'];
    delete pkg.scripts['rp948:test'];
    pkg.scripts['notices:web'] = 'node scripts/generate-web-notices.mjs --out THIRD-PARTY-NOTICES.md';
    const ordered = {};
    for (const [k, v] of Object.entries(pkg)) {
      ordered[k] = v;
      if (k === 'private') ordered.license = 'Apache-2.0'; // keep "private": true — an app, not an npm package
    }
    const after = `${JSON.stringify(ordered, null, 2)}\n`;
    writeTextLf(path, after);
    transformed.push({ file: rel, kind: 'json-edit', before: sha256(Buffer.from(before)), after: sha256(Buffer.from(after)) });
  }

  // .oxlintrc.json: drop the native/third_party ignorePattern.
  {
    const rel = '.oxlintrc.json';
    const path = join(out, rel);
    const before = readText(path);
    const cfg = JSON.parse(before);
    if (!Array.isArray(cfg.ignorePatterns) || !cfg.ignorePatterns.includes('native/third_party/**')) {
      fail('.oxlintrc.json drift: expected the native/third_party ignorePattern');
    }
    cfg.ignorePatterns = cfg.ignorePatterns.filter((p) => p !== 'native/third_party/**');
    const after = `${JSON.stringify(cfg, null, 2)}\n`;
    writeTextLf(path, after);
    transformed.push({ file: rel, kind: 'json-edit', before: sha256(Buffer.from(before)), after: sha256(Buffer.from(after)) });
  }

  // bathStringParity.json: web-only strip — delete nativeSources, replace _comment.
  {
    const rel = 'src/ui/platelab/bathStringParity.json';
    const path = join(out, rel);
    const before = readText(path);
    const manifest = JSON.parse(before);
    if (!Array.isArray(manifest.nativeSources)) fail(`${rel} drift: nativeSources missing`);
    if (!Array.isArray(manifest.webSources) || !Array.isArray(manifest.strings) || manifest.strings.length < 20) {
      fail(`${rel} drift: webSources/strings shape unexpected`);
    }
    const stripped = { _comment: BATH_STRING_PARITY_COMMENT, webSources: manifest.webSources, strings: manifest.strings };
    const after = `${JSON.stringify(stripped, null, 2)}\n`;
    writeTextLf(path, after);
    transformed.push({ file: rel, kind: 'web-only-strip', before: sha256(Buffer.from(before)), after: sha256(Buffer.from(after)) });
  }

  // Exact-match narration rewords.
  for (const t of STRING_TRANSFORMS) {
    const path = join(out, t.file);
    if (!existsSync(path)) fail(`transform target missing: ${t.file}`);
    const before = readText(path);
    const first = before.indexOf(t.old);
    if (first === -1) fail(`transform drift: pattern not found in ${t.file}:\n---\n${t.old}\n---`);
    if (before.indexOf(t.old, first + 1) !== -1) fail(`transform ambiguity: pattern occurs twice in ${t.file}`);
    const after = before.slice(0, first) + t.new + before.slice(first + t.old.length);
    writeTextLf(path, after);
    transformed.push({ file: t.file, kind: 'reword', before: sha256(Buffer.from(before)), after: sha256(Buffer.from(after)) });
  }

  // -- assets -----------------------------------------------------------------
  // Drift pin: the wholesale validation/README.md rewrite was authored against
  // a specific upstream revision — fail if the source moved since.
  {
    const sourceReadme = readFileSync(join(out, 'validation/README.md'));
    if (sha256(sourceReadme) !== VALIDATION_README_SOURCE_SHA256) {
      fail(
        'validation/README.md drifted from the revision the cut rewrite was authored against — ' +
          're-review scripts/export-web-core-assets/cut-validation-README.md and update the pin',
      );
    }
  }
  const assets = [];
  for (const { asset, dest, template } of ASSET_COPIES) {
    const srcPath = join(ASSETS_DIR, asset);
    if (!existsSync(srcPath)) fail(`asset missing: ${srcPath}`);
    let text = readText(srcPath);
    if (template) {
      text = text
        .replaceAll('{{SOURCE_SHA}}', sha)
        .replaceAll('{{SOURCE_SHORT_SHA}}', sha.slice(0, 7))
        .replaceAll('{{SOURCE_COMMIT_DATE}}', commitDate);
      if (/\{\{[A-Z_]+\}\}/.test(text)) fail(`unresolved template placeholder in asset ${asset}`);
    }
    writeTextLf(join(out, dest), text);
    assets.push({ file: dest, from: `scripts/export-web-core-assets/${asset}` });
  }

  // The web notices generator ships in the cut; its source of truth is the
  // exporter checkout's own scripts/ dir (it does not exist at older refs).
  {
    const generatorSrc = join(SCRIPT_DIR, 'generate-web-notices.mjs');
    if (!existsSync(generatorSrc)) fail('scripts/generate-web-notices.mjs missing beside the exporter');
    writeTextLf(join(out, 'scripts/generate-web-notices.mjs'), readText(generatorSrc));
    assets.push({ file: 'scripts/generate-web-notices.mjs', from: 'scripts/generate-web-notices.mjs' });
  }

  // -- THIRD-PARTY-NOTICES.md over the production npm tree --------------------
  const modulesRoot = existsSync(join(out, 'node_modules')) ? out : opts.modulesRoot;
  if (!existsSync(join(modulesRoot, 'node_modules'))) {
    fail(`no node_modules under ${modulesRoot} — run npm ci there (or pass --modules-root)`);
  }
  {
    const status = runTool(
      process.execPath,
      [join(out, 'scripts/generate-web-notices.mjs'), '--dir', out, '--modules-root', modulesRoot, '--out', join(out, 'THIRD-PARTY-NOTICES.md')],
      out,
    );
    if (status !== 0) fail('generate-web-notices.mjs failed');
    assets.push({ file: 'THIRD-PARTY-NOTICES.md', from: `generated (modules root: ${relative(repo, modulesRoot) || '.'})` });
  }

  // -- disclosure sweep -------------------------------------------------------
  const sweep = { hardHits: [], justified: [], nativeWordCounts: {} };
  const files = listFiles(out).filter((f) => relative(out, f) !== MARKER);
  for (const file of files) {
    const rel = relative(out, file).replace(/\\/g, '/');
    if (rel === 'validation/meshes/cpu-evap.stl') continue; // binary fixture
    const text = readFileSync(file, 'utf8');
    for (const { name, re } of SWEEP_HARD_TERMS) {
      re.lastIndex = 0;
      const matches = text.match(re);
      if (!matches) continue;
      const allow = SWEEP_ALLOWLIST.find((a) => a.file === rel && a.term === name);
      if (allow) {
        sweep.justified.push({ file: rel, term: name, count: matches.length, justification: allow.justification });
      } else {
        sweep.hardHits.push({ file: rel, term: name, count: matches.length, sample: matches[0] });
      }
    }
    const nativeWords = text.match(/\bnative\b/gi);
    if (nativeWords) sweep.nativeWordCounts[rel] = nativeWords.length;
  }
  if (sweep.hardHits.length > 0) {
    console.error('export-web-core: FAIL — unjustified disclosure-sweep hits:');
    for (const h of sweep.hardHits) console.error(`  - ${h.file}: ${h.term} ×${h.count} (e.g. ${JSON.stringify(h.sample)})`);
    process.exit(1);
  }
  console.log(
    `export-web-core: sweep clean — ${sweep.justified.length} justified hits, ` +
      `bare-word "native" appears in ${Object.keys(sweep.nativeWordCounts).length} files (permitted; reported in the manifest)`,
  );

  // -- manifest log -----------------------------------------------------------
  const copied = files
    .map((f) => ({ file: relative(out, f).replace(/\\/g, '/'), sha256: sha256(readFileSync(f)) }))
    .filter((e) => e.file !== MARKER);
  const manifest = {
    tool: 'scripts/export-web-core.mjs',
    source: { ref: opts.ref, sha, commitDate },
    counts: { files: copied.length, goldenCases: caseCount, goldenExpected: expectedCount },
    deleted,
    verifiedAbsent,
    transformed,
    assets,
    sweep,
    files: copied,
    verification: opts.verify ? 'pending' : 'skipped (--no-verify)',
  };
  writeTextLf(opts.manifest, `${JSON.stringify(manifest, null, 2)}\n`);
  console.log(`export-web-core: manifest -> ${opts.manifest}`);

  // -- standalone verification ------------------------------------------------
  if (opts.verify) {
    const steps = [
      ['npm', ['ci']],
      ['npm', ['run', 'check:licenses']],
      ['npm', ['run', 'gates:web']],
      ['npm', ['run', 'build']],
      ['npm', ['run', 'check:bundle']],
      [
        process.execPath,
        [
          'scripts/validate-bench.mjs',
          'compare',
          '--kind',
          'dpflow',
          '--measured',
          'validation/bench/example/dpflow-example.csv',
          '--predicted',
          'validation/bench/example/dpflow-predicted-example.csv',
        ],
      ],
    ];
    const results = [];
    for (const [cmd, args] of steps) {
      console.log(`\nexport-web-core: verify — ${cmd} ${args.join(' ')}`);
      const status = runTool(cmd, args, out);
      results.push({ step: `${cmd} ${args.join(' ')}`, status });
      if (status !== 0) {
        manifest.verification = { result: 'FAILED', steps: results };
        writeTextLf(opts.manifest, `${JSON.stringify(manifest, null, 2)}\n`);
        fail(`verification step failed: ${cmd} ${args.join(' ')} (exit ${status})`);
      }
    }
    manifest.verification = { result: 'PASSED', steps: results };
    writeTextLf(opts.manifest, `${JSON.stringify(manifest, null, 2)}\n`);
    console.log('\nexport-web-core: verification PASSED');
  }

  console.log(`export-web-core: DONE — workspace at ${out}`);
}

main();
