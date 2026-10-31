#!/usr/bin/env node
// Historical web-only export tooling: its native disclosure boundary is superseded.
// See docs/legal/license-posture.md before using; its pinned source snapshot is obsolete.
/**
 * export-web-core.mjs — materialize the "Cryo Studio Web Core" open-source cut
 * from a source ref of the private monorepo, as a STANDALONE GIT REPOSITORY.
 *
 * Policy of record: repo CLAUDE.md "Open core / closed native" +
 * docs/PLAN-v2.md Amendments 2026-08-04 and 2026-08-16 + the 2026-08 open-
 * sourcing audit + the 2026-08-16 remediation round. ALL of src/ (minus the
 * enumerated exclusions below) is the designated open-source core; the native
 * app, docs/, validation reports, licensed-data lanes, and the cross-engine
 * native fixtures stay closed. This script is the ONE mechanical authority for
 * that boundary: it copies the manifest below out of a given git ref, deletes
 * and verifies-absent everything excluded, applies the scrub transforms
 * (native-path/symbol narration rewords, the native-only transient-block
 * strips, the bathStringParity web-only strip, the .oxlintrc/package.json
 * edits), stamps the legal artifacts (Apache-2.0 LICENSE, NOTICE, cut README
 * from scripts/export-web-core-assets/), generates THIRD-PARTY-NOTICES.md over
 * the production npm tree (scripts/generate-web-notices.mjs), runs a
 * disclosure sweep, writes a manifest log, `git init`s the output dir and
 * makes its single provenance-only initial commit, and finally runs the
 * standalone verification battery in a FRESH CLONE of that repository.
 *
 * WHAT IS COPIED (from --ref):
 *   src/**  (minus the four excluded files listed below)
 *   public/**, index.html, vite.config.ts, tsconfig{,.app,.node}.json
 *   package.json + package-lock.json   (package.json transformed)
 *   .oxlintrc.json                     (transformed: native ignorePattern dropped)
 *   scripts/{generate-goldens,check-licenses,check-bundle,validate-bench}.mjs
 *   scripts/lib/loadEngine.mjs
 *   validation/golden/cases/*.json (43) + validation/golden/expected/wasm-cpu/*.json (43)
 *   validation/meshes/cpu-evap.stl, validation/bench/example/*.csv
 *
 * WHAT IS EXCLUDED (deleted if archived, then verified absent):
 *   native/, docs/, .claude/, .github/, CLAUDE.md, AGENTS.md, ARCHITECTURE.md,
 *   README.md (root), LICENSE (proprietary), .gitmodules, .gitignore and
 *   .gitattributes (both replaced by cut assets — see WHAT IS ADDED),
 *   validation/README.md (replaced by a cut asset),
 *   validation/golden/native-ownership.json,
 *   validation/golden/expected/native-transient/, validation/designs/,
 *   validation/reports/, scripts/native/, scripts/generate-third-party-notices.mjs
 *   (native-scoped), scripts/calibrate-rp948-*.mjs + scripts/lib/rp948-*
 *   (licensed-data lane), scripts/audit-bath-fluids.mjs,
 *   scripts/capture-novec-sat-table.mjs, scripts/export-design-fixtures.mjs,
 *   scripts/advisor-smoke.sh, the three tests that verify cross-engine
 *   artifacts of the closed native product, and one version-constant module
 *   whose only consumer is one of those tests (shipping uncovered live code is
 *   worse than excluding it; remediation A6):
 *     src/engine/plate/transient/version.test.ts
 *     src/store/nativeWorkshopFixture.test.ts
 *     src/engine/validation/thirdPartyNotices.test.ts
 *     src/engine/plate/transient/version.ts
 *
 * WHAT IS ADDED (from scripts/export-web-core-assets/ + generators; these
 * version with the exporter's own checkout, NOT with --ref; every wholesale-
 * replaced asset is sha256-pinned — see ASSET_SELF_SHA256):
 *   LICENSE (Apache-2.0), NOTICE, README.md, .gitignore, .gitattributes,
 *   validation/README.md, scripts/generate-web-notices.mjs,
 *   THIRD-PARTY-NOTICES.md (generated over the production npm tree).
 *
 * DETERMINISM / IDEMPOTENCE: the exported TREE (the tracked content of the
 * standalone repository) is a pure function of (--ref, the exporter checkout's
 * assets + transform table, and the installed npm tree used for notices). No
 * wall-clock timestamps are written into the tree or the manifest log
 * (provenance uses the source COMMIT date). Exact-match transforms fail loudly
 * when the source drifted from what the transform was authored against, so a
 * stale scrub can never silently half-apply. Re-running into the same --out
 * reproduces the tree byte-for-byte. Git metadata (.git/ — commit id, commit
 * timestamp) is outside the determinism claim.
 *
 * STANDALONE-REPO OUTPUT (remediation B9 — the user's no-staging-branch
 * decision): after the sweep, the output workspace is `git init`ed and
 * receives exactly ONE commit whose message is provenance-only (product name,
 * Apache-2.0, source sha + source commit date, this script's name — no
 * internal branch names, no review/process narration). The verification
 * battery then runs in a fresh clone of that repository, so what is verified
 * is exactly what a downstream clone gets.
 *
 * PUBLICATION PROCEDURE (docs/legal/license-posture.md §2): to publish, the
 * user creates a NEW, EMPTY public GitHub repository (no auto-initialized
 * README/LICENSE), adds it as a remote of the OUTPUT WORKSPACE, and pushes
 * from there. NEVER push from the private monorepo, never add the public
 * repository as a remote of the monorepo, and never stage the cut on any
 * monorepo branch (the former orphan-branch staging flow is retired). The
 * monorepo keeps only this exporter and the legal docs.
 *
 * USAGE:
 *   node scripts/export-web-core.mjs --out <dir> [--ref origin/main]
 *        [--repo <dir>] [--modules-root <dir>] [--manifest <file>]
 *        [--no-verify] [--force-out]
 *
 *   --out           output workspace (created; refuses a non-empty dir unless
 *                   it carries the .web-core-export marker or --force-out).
 *                   Becomes the standalone repository.
 *   --ref           source commit-ish (default origin/main)
 *   --repo          monorepo root (default: this script's parent directory)
 *   --modules-root  root whose node_modules feeds THIRD-PARTY-NOTICES.md
 *                   (default: --repo; the source checkout must have run npm ci)
 *   --manifest      manifest log path (default: <out>.export-manifest.json —
 *                   a SIBLING of the workspace, so the log never ships in it)
 *   --no-verify     skip the closing verification battery (npm ci + gates:web +
 *                   check:licenses + build + check:bundle + bench smoke). The
 *                   standalone repository and the fresh clone are still built.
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
  // Version-only web home of the NATIVE-ONLY transient engine constant: zero web consumers, and
  // its only test is version.test.ts above (already excluded). Shipping uncovered live code is
  // worse than excluding it (remediation A6). The cut README's exclusion note lists it.
  'src/engine/plate/transient/version.ts',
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
  // The workspace-management sentinel must never arrive FROM the source ref (remediation B8).
  // In the workspace it is written by this script AFTER the standalone commit (untracked +
  // gitignored); the fresh-clone contract check below re-verifies this whole list, marker
  // included, over what a downstream clone actually receives.
  MARKER,
];

/**
 * Pinned inventory of every test file that ships in the cut (remediation B8 —
 * the wholesale-roots hazard: `src` is archived as a whole, so a NEW upstream
 * test would otherwise ship without review). Any addition, removal, or rename
 * upstream fails the export until this list is re-reviewed and updated.
 */
const EXPECTED_TEST_FILES = [
  'src/data/partsdb/schema.test.ts',
  'src/domain/graph/compile.test.ts',
  'src/domain/graph/condenserThermal.test.ts',
  'src/domain/graph/plateChannelContext.test.ts',
  'src/domain/plate/designPresets.test.ts',
  'src/domain/plate/materialPresets.test.ts',
  'src/domain/plate/proposePorts.test.ts',
  'src/domain/workshop/gauges.test.ts',
  'src/engine/coupled/coupled.test.ts',
  'src/engine/coupled/feasibility.test.ts',
  'src/engine/coupled/pool.test.ts',
  'src/engine/cycle/charge.test.ts',
  'src/engine/cycle/cycle.test.ts',
  'src/engine/cycle/env.test.ts',
  'src/engine/cycle/evapDP.test.ts',
  'src/engine/cycle/lineDecoration.test.ts',
  'src/engine/cycle/lineLoss.test.ts',
  'src/engine/cycle/lineLossIntegration.test.ts',
  'src/engine/cycle/lineSegments.test.ts',
  'src/engine/cycle/lineSegmentsSystem.test.ts',
  'src/engine/cycle/resultAnalysis.test.ts',
  'src/engine/cycle/seed.test.ts',
  'src/engine/cycle/solverUtils.test.ts',
  'src/engine/format.test.ts',
  'src/engine/plate/bath/contracts.test.ts',
  'src/engine/plate/bath/engine.test.ts',
  'src/engine/plate/bath/fluids.test.ts',
  'src/engine/plate/bath/gate-eps.test.ts',
  'src/engine/plate/bath/matrix.test.ts',
  'src/engine/plate/bath/outputs.test.ts',
  'src/engine/plate/channels/correlations.test.ts',
  'src/engine/plate/channels/couple.test.ts',
  'src/engine/plate/channels/flowSplit.test.ts',
  'src/engine/plate/channels/geodesic.test.ts',
  'src/engine/plate/channels/invariants.test.ts',
  'src/engine/plate/channels/label.test.ts',
  'src/engine/plate/channels/march.test.ts',
  'src/engine/plate/channels/satTable.test.ts',
  'src/engine/plate/channels/singlePhase/couple.test.ts',
  'src/engine/plate/channels/singlePhase/hField.test.ts',
  'src/engine/plate/channels/singlePhase/liquidTable.test.ts',
  'src/engine/plate/channels/singlePhase/march.test.ts',
  'src/engine/plate/channels/singlePhase/smoke.e2e.test.ts',
  'src/engine/plate/channels/supercritical/gate.test.ts',
  'src/engine/plate/channels/supercritical/hField.test.ts',
  'src/engine/plate/channels/supercritical/jackson.test.ts',
  'src/engine/plate/channels/supercritical/propTable.test.ts',
  'src/engine/plate/channels/supercritical/smoke.e2e.test.ts',
  'src/engine/plate/channels/wallFlux.test.ts',
  'src/engine/plate/channels/warnings.test.ts',
  'src/engine/plate/contact.test.ts',
  'src/engine/plate/contactMaterials.test.ts',
  'src/engine/plate/fdm.test.ts',
  'src/engine/plate/flooded/flooded.test.ts',
  'src/engine/plate/flooded/level.test.ts',
  'src/engine/plate/flooded/robin.test.ts',
  'src/engine/plate/ihs.test.ts',
  'src/engine/plate/plate.test.ts',
  'src/engine/plate/presetContact.test.ts',
  'src/engine/plate/solveFor.test.ts',
  'src/engine/plate/stl.test.ts',
  'src/engine/plate/tec/contracts.test.ts',
  'src/engine/plate/tec/engine.test.ts',
  'src/engine/plate/voxelize.test.ts',
  'src/engine/props/props.test.ts',
  'src/engine/validation/bench.test.ts',
  'src/engine/validation/checkLicenses.test.ts',
  'src/engine/validation/determinismGuard.test.ts',
  'src/engine/validation/goldens.test.ts',
  'src/engine/validation/goldensCanonical.test.ts',
  'src/engine/validation/parity.test.ts',
  'src/engine/worker/channelsPrep.test.ts',
  'src/engine/worker/floodedPrep.test.ts',
  'src/engine/worker/singlePhasePrep.test.ts',
  'src/store/appStore.engineCoordinator.test.ts',
  'src/store/appStore.loadMapBridge.test.ts',
  'src/store/appStore.test.ts',
  'src/store/cycleSlice.test.ts',
  'src/store/demos.test.ts',
  'src/store/designAdoption.test.ts',
  'src/store/designFile.test.ts',
  'src/store/designValidation.test.ts',
  'src/store/engineCoordinator.test.ts',
  'src/store/graphActions.test.ts',
  'src/store/graphSlice.test.ts',
  'src/store/ihsAppPath.test.ts',
  'src/store/persistenceSlice.test.ts',
  'src/store/plateInput.test.ts',
  'src/store/plateMeshState.test.ts',
  'src/store/plateSlice.test.ts',
  'src/store/uiPrefsStore.test.ts',
  'src/store/workshopStore.test.ts',
  'src/ui/layout/viewRegistry.test.ts',
  'src/ui/platelab/bathStringParity.test.ts',
  'src/ui/platelab/geometry.test.ts',
  'src/ui/platelab/loadMapModel.test.ts',
  'src/ui/platelab/numberFieldModel.test.ts',
  'src/ui/platelab/platePanelModel.test.ts',
  'src/ui/platelab/resultsPanelModel.coupled.test.ts',
  'src/ui/platelab/resultsPanelModel.test.ts',
  'src/ui/platelab/slice.test.ts',
  'src/ui/platelab/sliceStreamlines.parity.test.ts',
  'src/ui/platelab/streamlines.test.ts',
  'src/ui/platelab/viewportHover.test.ts',
  'src/ui/platelab/viewportModel.test.ts',
  'src/ui/platelab/viewportRuntime.test.ts',
  'src/ui/resultPresentation.test.ts',
  'src/ui/results/phScale.test.ts',
  'src/ui/workshop/bindings/bindings.test.ts',
  'src/ui/workshop/hud/hudFormat.test.ts',
  'src/ui/workshop/materials/materialRoles.test.ts',
  'src/ui/workshop/materials/tempScale.test.ts',
  'src/ui/workshop/parts/registry.test.ts',
  'src/ui/workshop/picking/bvh.test.ts',
  'src/ui/workshop/scene/gizmoTransform.test.ts',
  'src/ui/workshop/tubes/collision.test.ts',
  'src/ui/workshop/tubes/deckHeights.test.ts',
  'src/ui/workshop/tubes/defaultRoute.test.ts',
  'src/ui/workshop/tubes/deleteTube.test.ts',
  'src/ui/workshop/tubes/portPose.test.ts',
  'src/ui/workshop/tubes/routeMath.test.ts',
  'src/ui/workshop/tubes/routeSync.test.ts',
  'src/ui/workshop/tubes/tubeInspectorModel.test.ts',
  'src/ui/workshop/tubes/tubeInteraction.test.ts',
  'src/ui/workshop/tubes/writeback.test.ts',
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

/**
 * The cut .gitattributes asset derives its rules from the SOURCE .gitattributes
 * (remediation B8 — the silent-drop failure mode: a new upstream attribute rule
 * would otherwise vanish from the cut without review). Pinned to the LF bytes of
 * blob 62b5391:.gitattributes; an upstream edit fails the export until
 * cut-gitattributes is re-reviewed against the new rules and this pin is moved.
 */
const GITATTRIBUTES_SOURCE_SHA256 = '48415a45bebbff3b3f62b5c2ff819a1f2f8897999e89c7d8e6f8d2644468b35a';

/**
 * Self-pins (LF-normalized sha256) for every wholesale-replaced asset
 * (remediation B8). An asset edit fails the export until the matching pin is
 * updated in the same reviewed change — a second pair of eyes on every byte
 * that ships without a source twin. cut-LICENSE is additionally certified
 * canonical: its §1–§9 body was diff-verified against the canonical Apache-2.0
 * text (§7 hand-reflow fixed, remediation C10); the pinned hash IS that
 * certification, so any drift re-opens the review.
 */
const ASSET_SELF_SHA256 = {
  'cut-LICENSE': 'ac87d063b5d95cb38a8290728f11f3faa3776f44a52aa2ea845cf3b516e3834f',
  'cut-NOTICE': 'c41fa28df7f64a57f11c91adc3f76abe48d084d814399df9376d92544b6bc8c1',
  'cut-README.md': '0d1511f3b418d7e5647a5fa226400e6973380851d9e645d78173210cda584122',
  'cut-gitignore': '19d75f0b1f382325d08f8d0cf372d5fa12d6e5d3dd6c89feeb1c7fcb9702e933',
  'cut-gitattributes': '891ca6940e25499cd16d062d2e734da1584b4db20c0cd32d52931afdfa3666d9',
  'cut-validation-README.md': 'b6005425ef6d2f09863d816ec7ad8ad9d4787b60fbff399534485132a3f4c92b',
};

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
  // (The former src/engine/plate/transient/version.ts reword is gone: that module is now
  // EXCLUDED from the cut entirely — remediation A6, see POST_EXTRACT_DELETIONS.)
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
  // (The former plate-e9-tieback-constant.json `_comment` reword is gone: the whole native-only
  // `transient` block is now STRIPPED from all five plate-e9-* case files — remediation A2/C2,
  // see TRANSIENT_STRIP_FILES.)

  // --- remediation A1/C2/M1: bare native .cpp basenames, gate names, and code symbols ---------
  {
    file: 'src/domain/graph/compile.ts',
    old: '  // forward-only); native compile.cpp mirrors this emit rule for --check-spec parity.\n',
    new: '  // forward-only); the closed-source native compiler mirrors this emit rule for spec parity.\n',
  },
  {
    file: 'src/domain/graph/compile.ts',
    old:
      '    // E4/P4: flooded cycle exit rides the spec iff true (canonical-absent; native\n' +
      '    // compile.cpp mirrors this emit rule for --check-spec parity).\n',
    new:
      '    // E4/P4: flooded cycle exit rides the spec iff true (canonical-absent; the closed-source\n' +
      '    // native compiler mirrors this emit rule for spec parity).\n',
  },
  {
    file: 'src/domain/plate/designPresets.ts',
    old: ' * designPresets.test.ts / native design_presets_test.cpp gates assert:\n',
    new: ' * designPresets.test.ts gate (and its closed-source native counterpart) asserts:\n',
  },
  {
    file: 'src/engine/plate/channels/singlePhase/warnings.ts',
    old:
      ' * (D-E7-10). The three codes are FROZEN at β.0 and registered in the native\n' +
      ' * `warnings_registry.cpp`. The single-phase orchestrator (couple.ts) and the props prep\n',
    new:
      ' * (D-E7-10). The three codes are FROZEN at β.0 and registered in the closed-source\n' +
      " * native app's warnings registry. The single-phase orchestrator (couple.ts) and the props prep\n",
  },
  {
    file: 'src/engine/plate/channels/supercritical/warnings.ts',
    old:
      ' * (D-E7-28/D-E7-29 — EXPERIMENTAL). The six codes are FROZEN at ζ.0 and registered in the native\n' +
      ' * `warnings_registry.cpp`. The supercritical orchestrator (couple.ts) and the props prep\n',
    new:
      ' * (D-E7-28/D-E7-29 — EXPERIMENTAL). The six codes are FROZEN at ζ.0 and registered in the\n' +
      " * closed-source native app's warnings registry. The supercritical orchestrator (couple.ts) and the props prep\n",
  },
  {
    file: 'src/engine/plate/channels/supercritical/propTable.test.ts',
    old:
      '  // fails HERE loudly instead of silently mis-scaling the deterioration threshold. The native twin\n' +
      '  // pins the SAME nominals (supercritical_golden_test.cpp). Tolerance 2 kJ/kg: tight enough to catch\n',
    new:
      '  // fails HERE loudly instead of silently mis-scaling the deterioration threshold. The closed-source\n' +
      '  // native twin pins the SAME nominals. Tolerance 2 kJ/kg: tight enough to catch\n',
  },
  {
    file: 'src/engine/plate/channels/supercritical/propTable.test.ts',
    old:
      '  // NODE-SET PARITY PIN (review physics#3 / parity F2) — the WEB half (the native half is in\n' +
      '  // supercritical_golden_test.cpp). The refinement inserts a node iff the midpoint cp interpolation\n',
    new:
      '  // NODE-SET PARITY PIN (review physics#3 / parity F2) — the WEB half (the closed-source native\n' +
      '  // app runs the counterpart half). The refinement inserts a node iff the midpoint cp interpolation\n',
  },
  {
    file: 'src/engine/plate/fdm.ts',
    old:
      '  // "+ 0.0"), so the steady result stays byte-identical. Expression shape mirrors\n' +
      '  // assemble.cpp character-for-character (exact-FP-parity rule).\n',
    new:
      '  // "+ 0.0"), so the steady result stays byte-identical. Expression shape mirrors the\n' +
      '  // closed-source native assembly character-for-character (exact-FP-parity rule).\n',
  },
  {
    file: 'src/engine/plate/flooded/flooded.test.ts',
    old:
      '// Gate-P2 review fixes: the message-template pins the NATIVE formatterParity ctest\n' +
      '// byte-compares against (flooded_test.cpp). The tie values (1.125 etc.) are the JS-vs-printf\n',
    new:
      "// Gate-P2 review fixes: the message-template pins the closed-source native app's\n" +
      '// formatter-parity gate byte-compares against. The tie values (1.125 etc.) are the JS-vs-printf\n',
  },
  {
    file: 'src/engine/plate/presetContact.test.ts',
    old: ' *    (exact FP identity — the native presets_test.cpp asserts the same expressions).\n',
    new: ' *    (exact FP identity — the closed-source native counterpart gate asserts the same expressions).\n',
  },
  {
    file: 'src/engine/plate/presets.ts',
    old: '// Native twin: presets.cpp composes the SAME layer lists through the same helper.\n',
    new: '// The closed-source native app composes the SAME layer lists through a twin helper.\n',
  },
  {
    file: 'src/engine/plate/tec/engine.test.ts',
    old: '  // Mirror of the native tec_unit_test.cpp testUnsupportedModeSinglePhase fixture.\n',
    new: '  // Mirror of the closed-source native unit-test fixture for the single-phase unsupported-mode case.\n',
  },
  {
    file: 'src/engine/plate/tec/engine.test.ts',
    old:
      '  // well-defined, h = exact trapezoid of cp, smooth sCO2-ish rho/mu/k. Mirror of the native\n' +
      '  // tec_unit_test.cpp testUnsupportedModeSupercritical fixture.\n',
    new:
      '  // well-defined, h = exact trapezoid of cp, smooth sCO2-ish rho/mu/k. Mirror of the closed-source\n' +
      '  // native unit-test fixture for the supercritical unsupported-mode case.\n',
  },
  {
    file: 'src/store/designFile.ts',
    old: '    // as the defensive backstop. Lockstep with design_file.cpp + selectEffectiveBathSpec/design_lower.\n',
    new:
      '    // as the defensive backstop. Lockstep with selectEffectiveBathSpec and the closed-source\n' +
      "    // native app's design-file reader/lowering twins.\n",
  },
  {
    file: 'src/store/designFile.ts',
    old:
      ' * to the single-source default (`defaultPlateChannelsUI`), so a future non-null default seal keeps\n' +
      ' * the emit gate correct and parallel to the native `PlateChannelsUI{}` compare (persist#2 / regress#3).\n',
    new:
      ' * to the single-source default (`defaultPlateChannelsUI`), so a future non-null default seal keeps\n' +
      ' * the emit gate correct and parallel to the closed-source native default-compare (persist#2 / regress#3).\n',
  },
  {
    file: 'src/store/ihsAppPath.test.ts',
    old: ' * base temperature). Native twin: solver_thread.cpp checkIhsAppPath.\n',
    new: ' * base temperature). The closed-source native app runs a counterpart app-path gate.\n',
  },
  {
    file: 'src/store/plateInput.ts',
    old:
      "  // SupercriticalPropTable's low knot. Mirror: app_state.cpp effectiveChannelSpec +\n" +
      '  // design_lower.cpp (the store 3-mirror rule).\n',
    new:
      "  // SupercriticalPropTable's low knot. Mirror: the closed-source native app's channel-spec\n" +
      '  // and design-lowering twins (the store 3-mirror rule).\n',
  },
  {
    file: 'src/store/plateInput.ts',
    old:
      ' * branch inputs are post-assigned so absence is real (`key in input` is false),\n' +
      ' * matching the native std::optional contract.\n',
    new:
      ' * branch inputs are post-assigned so absence is real (`key in input` is false),\n' +
      ' * matching the closed-source native optional-field contract.\n',
  },
  {
    file: 'src/store/plateSlice.test.ts',
    old:
      '  // D-V6-3 / v0.6 review C-1: a From-cycle flooded-pool FORWARD run (solveFor OFF) now ALSO routes to\n' +
      '  // the coupled engine (the coupled-forward mode) — the v0.6 gate drops the solveFor conjunct. The web\n' +
      '  // twin of app_state_test.cpp::beginRunPlateCoupledRouting\'s flipped "routes coupled-forward"\n',
    new:
      '  // D-V6-3 / a v0.6 review finding: a From-cycle flooded-pool FORWARD run (solveFor OFF) now ALSO\n' +
      '  // routes to the coupled engine (the coupled-forward mode) — the v0.6 gate drops the solveFor\n' +
      '  // conjunct. The web twin of the closed-source native app\'s flipped "routes coupled-forward" routing\n',
  },
  {
    file: 'src/ui/layout/viewRegistry.ts',
    old: '// Native ui/view_registry.cpp mirrors this exact order and text.\n',
    new: "// The closed-source native app's view registry mirrors this exact order and text.\n",
  },
  {
    file: 'src/ui/platelab/LoadMapEditor.tsx',
    old: '    // E8/β (D-E8-6): seed the meshed slab UNCONDITIONALLY (mirror of native loadmap_editor.cpp) —\n',
    new: '    // E8/β (D-E8-6): seed the meshed slab UNCONDITIONALLY (mirror of the closed-source native editor) —\n',
  },
  {
    file: 'src/ui/platelab/platePanelModel.ts',
    old:
      ' * first entry (the exact bug this refactor forecloses). The `native controls_panel.cpp` kBathSelections\n' +
      ' * table is the byte-twin.\n',
    new:
      " * first entry (the exact bug this refactor forecloses). The closed-source native app's bath-selection\n" +
      ' * table is the byte-twin.\n',
  },
  {
    file: 'src/ui/platelab/resultsPanelModel.ts',
    old:
      '// D-V6-2: loop-capacity / turndown-floor row tooltips. Byte-mirrored with the native\n' +
      '// results_panel_model.cpp constants; both literals are manifest-pinned (bathStringParity.json).\n',
    new:
      '// D-V6-2: loop-capacity / turndown-floor row tooltips. Byte-mirrored with the closed-source\n' +
      "// native app's constants; both literals are manifest-pinned (bathStringParity.json).\n",
  },
  {
    file: 'src/ui/platelab/resultsPanelModel.ts',
    old:
      '// D-V4-8: human label for the pool-boiling binding constraint. Byte-mirrored with the native\n' +
      '// bindingConstraintLabel (results_panel_model.cpp); the three literals are manifest-pinned.\n',
    new:
      '// D-V4-8: human label for the pool-boiling binding constraint. Byte-mirrored with the closed-source\n' +
      "// native app's counterpart label helper; the three literals are manifest-pinned.\n",
  },
  {
    file: 'src/ui/platelab/streamlines.ts',
    old:
      ' * coincident points) yield NO arrowheads and never produce NaN geometry. Pure; the native twin\n' +
      ' * (streamlineArrowheads in streamlines.cpp) mirrors this expression-for-expression.\n',
    new:
      ' * coincident points) yield NO arrowheads and never produce NaN geometry. Pure; the closed-source\n' +
      ' * native twin mirrors this expression-for-expression.\n',
  },
  {
    file: 'src/engine/plate/contactMaterials.test.ts',
    old:
      ' * (contactMaterials.parity.json — the same file plate::contact_materials gates the native\n' +
      ' * twin against), asserts the D-E5-3 provenance discipline (every entry cites a source, no\n',
    new:
      " * (contactMaterials.parity.json — the same file the closed-source native app's counterpart\n" +
      ' * gate verifies), asserts the D-E5-3 provenance discipline (every entry cites a source, no\n',
  },
  {
    file: 'src/domain/plate/materialPresets.test.ts',
    old: '/** E9/α (D-E9-6) shared provenance manifest — the same file app::plate_material gates natively. */\n',
    new: "/** E9/α (D-E9-6) shared provenance manifest — the same file the closed-source native app's counterpart gate verifies. */\n",
  },
  {
    file: 'src/store/designValidation.ts',
    old: '  // Native `LoadMap::from_json` defaults a missing sources key to an empty vector, but rejects a\n',
    new: '  // The closed-source native loader defaults a missing sources key to an empty vector, but rejects a\n',
  },
  {
    file: 'src/store/graphActions.ts',
    old: '        // Mirror native AppState::advanceNodeCounter: hostile/overflow-sized\n',
    new: '        // Mirror of the closed-source native counter-advance twin: hostile/overflow-sized\n',
  },

  // --- remediation A1/M6: the six types.ts native brace-init arity comments + std::optional ---
  {
    file: 'src/engine/types.ts',
    old: '   * Declared AFTER label on both sides — native brace-init literals stay arity-stable.\n',
    new: '   * Declared AFTER label on both sides — declaration order is pinned by the cross-engine\n   * mirror contract.\n',
  },
  {
    file: 'src/engine/types.ts',
    old: '   * bath). Declared AFTER `contactResistance` — native brace-init literals stay arity-stable.\n',
    new: '   * bath). Declared AFTER `contactResistance` — declaration order is pinned by the cross-engine\n   * mirror contract.\n',
  },
  {
    file: 'src/engine/types.ts',
    old:
      '   * per-source warning (the two representations never mix on one source). Declared AFTER `tec`\n' +
      '   * with (native) `{}` default member initializers — the E5α arity-stability rule for positional\n' +
      '   * brace-init literals. Absent ⇒ byte-identical.\n',
    new:
      '   * per-source warning (the two representations never mix on one source). Declared AFTER `tec` —\n' +
      '   * the E5α declaration-order stability rule for mirrored optional fields. Absent ⇒ byte-identical.\n',
  },
  {
    file: 'src/engine/types.ts',
    old:
      ' * expressible (two optionals would admit both/neither with no deterministic tie-break). The\n' +
      ' * native mirror keeps two optionals for brace-init simplicity and pins the rule: volumeM3\n',
    new:
      ' * expressible (two optionals would admit both/neither with no deterministic tie-break). The\n' +
      ' * closed-source native mirror represents the pair differently and pins the rule: volumeM3\n',
  },
  {
    file: 'src/engine/types.ts',
    old:
      ' * return a bare grid result and set nothing here). Declared field order is for the native\n' +
      ' * mirror + readability only (the golden canonicalizer sorts keys). LN2-only, dry-ice-only, and\n',
    new:
      ' * return a bare grid result and set nothing here). Declared field order is for the cross-engine\n' +
      ' * mirror + readability only (the golden canonicalizer sorts keys). LN2-only, dry-ice-only, and\n',
  },
  {
    file: 'src/engine/types.ts',
    old:
      ' * solid cells. Declared field order is for the native mirror + readability only (the golden\n' +
      ' * canonicalizer sorts keys alphabetically, so struct order does not affect golden bytes). `COP`\n',
    new:
      ' * solid cells. Declared field order is for the cross-engine mirror + readability only (the golden\n' +
      ' * canonicalizer sorts keys alphabetically, so struct order does not affect golden bytes). `COP`\n',
  },
  {
    file: 'src/engine/types.ts',
    old:
      '   * junction/chf coupled paths (the cycle was still re-solved at each candidate). Native mirror:\n' +
      '   * std::optional<SolveForLoopReadout>.\n',
    new:
      '   * junction/chf coupled paths (the cycle was still re-solved at each candidate). The closed-source\n' +
      '   * native engine mirrors this as an optional readout.\n',
  },
  {
    file: 'src/engine/types.ts',
    old: ' * of a forward run. Native mirror: std::optional<CoupledForwardLoop>.\n',
    new: ' * of a forward run. The closed-source native engine mirrors this as an optional readout.\n',
  },

  // --- remediation M3 + A3: scratchpad rig references, private SHAs, internal branch name -----
  {
    file: 'src/engine/coupled/coupled.test.ts',
    old:
      ' * The cascade CHF rig is the 1hp/1hp R404A/R1150 flooded pot from the D-V4-8 report\n' +
      ' * (scratchpad/rig-cascade-pot-ihs.cryostudio.json). Its graph nodes/edges + plate load/IHS are\n',
    new:
      ' * The cascade CHF rig is the 1hp/1hp R404A/R1150 flooded pot from the D-V4-8 report\n' +
      ' * (a recorded bench-rig design file). Its graph nodes/edges + plate load/IHS are\n',
  },
  {
    file: 'src/engine/coupled/coupled.test.ts',
    old: '// --- rig graph (transcribed from scratchpad/rig-cascade-pot-ihs.cryostudio.json) ----------------\n',
    new: '// --- rig graph (transcribed from the recorded bench-rig design file) --------------------------\n',
  },
  {
    file: 'src/engine/coupled/coupled.test.ts',
    old: '// D-V6-1 LOOSE hardening — a determinism regression (found by Lane B on head 9b64a4c). The\n',
    new: '// D-V6-1 LOOSE hardening — a determinism regression (found during the v0.6 review sweep). The\n',
  },
  {
    file: 'src/engine/coupled/coupled.test.ts',
    old:
      '    // reference box (measured 2026-07-22: 210.45 s at e9/alpha HEAD, 209.27 s at main d9735fb —\n' +
      '    // the E9 primitive adds ~0.6%), and full-suite worker contention (~2.5× file parallelism)\n',
    new:
      '    // reference box (measured 2026-07-22: 210.45 s with the E9 primitive vs 209.27 s without —\n' +
      '    // it adds ~0.6%), and full-suite worker contention (~2.5× file parallelism)\n',
  },
  {
    file: 'src/ui/platelab/resultsPanelModel.ts',
    old:
      '  //    fully via TecFold and never emits it; 93ca32f/63a9933 emit TEC_UNSUPPORTED_MODE and no\n' +
      '  //    tecStages) — ui NOTE 5.\n',
    new:
      '  //    fully via TecFold and never emits it; the deferred-composition paths emit TEC_UNSUPPORTED_MODE\n' +
      '  //    and no tecStages) — ui NOTE 5.\n',
  },
  {
    file: 'src/ui/platelab/resultsPanelModel.coupled.test.ts',
    old:
      ' * validate a state the engine never produces). The compact cascade CHF rig is transcribed from\n' +
      " * scratchpad/rig-cascade-pot-ihs.cryostudio.json (the same rig Lane A's coupled.test.ts uses); the\n",
    new:
      ' * validate a state the engine never produces). The compact cascade CHF rig is transcribed from\n' +
      ' * a recorded bench-rig design file (the same rig coupled.test.ts uses); the\n',
  },
  {
    file: 'src/ui/platelab/resultsPanelModel.coupled.test.ts',
    old: '// --- rig graph (transcribed from scratchpad/rig-cascade-pot-ihs.cryostudio.json) ----------------\n',
    new: '// --- rig graph (transcribed from the recorded bench-rig design file) --------------------------\n',
  },
  {
    file: 'src/ui/platelab/bathStringParity.test.ts',
    old:
      " * that side's gate fails until the manifest (and the other engine) are updated too — the\n" +
      ' * scratchpad Python cross-check the δ deviation recorded is now an in-tree gate.\n',
    new:
      " * that side's gate fails until the manifest (and the other engine) are updated too — the\n" +
      ' * offline Python cross-check the δ deviation recorded is now an in-tree gate.\n',
  },

  // --- remediation A5: native ImGui, ctest, check-licenses header, 0.5.1 field-failure --------
  {
    file: 'src/ui/platelab/viewportHover.ts',
    old: ' * digits), with the native ImGui tooltip producing the identical string.\n',
    new: " * digits), with the native app's GUI tooltip producing the identical string.\n",
  },
  {
    file: 'src/ui/platelab/viewportHover.ts',
    old: '  /** Tooltip text, byte-identical to the native ImGui tooltip. */\n',
    new: "  /** Tooltip text, byte-identical to the native app's GUI tooltip. */\n",
  },
  {
    file: 'src/ui/platelab/viewportHover.test.ts',
    old:
      ' * and the byte-exact tooltip string (shared fmtMm/fmtT formatters — the native\n' +
      ' * ImGui tooltip must assemble the identical string).\n',
    new:
      ' * and the byte-exact tooltip string (shared fmtMm/fmtT formatters — the native\n' +
      " * app's GUI tooltip must assemble the identical string).\n",
  },
  {
    file: 'src/engine/validation/caseRunner.ts',
    old: '/** Cross-backend tolerance gates (consumed by the native ctest, not the TS byte-gate). */\n',
    new: '/** Cross-backend tolerance gates (consumed by the closed-source native test harness, not the TS byte-gate). */\n',
  },
  {
    file: 'src/engine/validation/parity.ts',
    old: ' * This module is the tolerance-gate layer the native ctest harness re-implements\n',
    new: ' * This module is the tolerance-gate layer the closed-source native test harness re-implements\n',
  },
  {
    file: 'src/engine/validation/parity.ts',
    old:
      '// hRelTol note: enthalpy tolerance is defined on the gate for the native\n' +
      '// harness (state-point h comparison lives in the ctest layer, which has the\n',
    new:
      '// hRelTol note: enthalpy tolerance is defined on the gate for the native\n' +
      '// harness (state-point h comparison lives in the native harness layer, which has the\n',
  },
  {
    file: 'src/engine/validation/parity.test.ts',
    old:
      ' * and no other gate is disturbed. This is the executable contract the native\n' +
      ' * ctest harness must satisfy against the same fixtures.\n',
    new:
      ' * and no other gate is disturbed. This is the executable contract the closed-source\n' +
      ' * native test harness must satisfy against the same fixtures.\n',
  },
  {
    file: 'validation/golden/cases/coupled-sole-source-defaultvapor.json',
    old:
      "masking the zero-flux singularity (fdm.ts:95) that surfaced the 0.5.1 'zero-power junction temperature is not finite' field failure.",
    new: 'masking a zero-flux singularity (fdm.ts:95) that could surface a non-finite zero-power junction temperature.',
  },
  {
    file: 'scripts/check-licenses.mjs',
    old: ' * License gate (v3alpha-m10-m11.md §1.8 / v3alpha-native-foundation.md D-N4).\n',
    new: ' * License gate (design record D-N4).\n',
  },
  {
    file: 'scripts/check-licenses.mjs',
    old:
      ' * native half (extension point, D-N4 / N0.2):\n' +
      ' *   If native/third_party/MANIFEST.json exists, validate it:\n',
    new:
      ' * manifest half (optional extension point):\n' +
      ' *   If native/third_party/MANIFEST.json exists, validate it:\n',
  },
  {
    file: 'scripts/check-licenses.mjs',
    old:
      ' *   When the manifest is absent, this half is silently skipped (native\n' +
      " *   third_party tree doesn't exist yet on this branch).\n",
    new:
      ' *   When the manifest is absent — as in this distribution — this half is\n' +
      ' *   silently skipped.\n',
  },
  {
    file: 'scripts/check-licenses.mjs',
    old:
      '  // Bitstream Vera Fonts License — permissive, MIT/X11-style (only restricts\n' +
      '  // reuse of the "Bitstream Vera"/"DejaVu" names on modified fonts; no\n' +
      '  // copyleft/source obligations). Ships with native/third_party/dejavu-fonts\n' +
      '  // per its MANIFEST.json entry; attribution ships in the packaged\n' +
      '  // THIRD-PARTY-NOTICES.txt (generate-third-party-notices.mjs), with the\n' +
      "  // app's Credits screen listing name/version/SPDX (e3-native-parity.md N5.3).\n",
    new:
      '  // Bitstream Vera Fonts License — permissive, MIT/X11-style (only restricts\n' +
      '  // reuse of the "Bitstream Vera"/"DejaVu" names on modified fonts; no\n' +
      '  // copyleft/source obligations). Kept for the optional manifest half below.\n',
  },

  // --- remediation A4/M2: internal doc-name and doc-path citations ----------------------------
  {
    file: 'src/ui/workshop/tubes/collision.ts',
    old:
      " * Tube collision avoidance + detection (v2.1 — supersedes PLAN-v2 §3.4's\n" +
      ' * "collisions out of scope" note; see the amendment in docs/PLAN-v2.md).\n',
    new:
      " * Tube collision avoidance + detection (v2.1 — supersedes PLAN-v2 §3.4's\n" +
      ' * "collisions out of scope" note; see the recorded plan amendment).\n',
  },
  {
    file: 'src/ui/workshop/renderer.ts',
    old:
      ' * Workshop renderer preference + R3F gl factory (PLAN-v2 §2.7,\n' +
      ' * docs/research/gpu-strategy.md Lane A).\n',
    new:
      ' * Workshop renderer preference + R3F gl factory (PLAN-v2 §2.7,\n' +
      ' * the internal GPU-strategy note, Lane A).\n',
  },
  {
    file: 'src/ui/workshop/renderer.ts',
    old: ' * adapter maximum at init. Rationale (gpu-strategy.md): default WebGPU limits\n',
    new: ' * adapter maximum at init. Rationale (the internal GPU-strategy note): default WebGPU limits\n',
  },
  {
    file: 'src/ui/workshop/materials/index.ts',
    old:
      ' * Workshop material factory — THE TSL / WebGPU seam (PLAN-v2 §2.7,\n' +
      ' * docs/research/gpu-strategy.md Lane A). See ./README.md for the full rationale.\n',
    new:
      ' * Workshop material factory — THE TSL / WebGPU seam (PLAN-v2 §2.7,\n' +
      ' * the internal GPU-strategy note, Lane A). See ./README.md for the full rationale.\n',
  },
  {
    file: 'src/ui/workshop/materials/README.md',
    old:
      'functions in `index.ts`**, not a sweep across every mesh. See\n' +
      '`docs/PLAN-v2.md` §2.6–2.7 and `docs/research/gpu-strategy.md` **Lane A**.\n',
    new:
      'functions in `index.ts`**, not a sweep across every mesh. See the internal\n' +
      'planning ledger §2.6–2.7 and the internal GPU-strategy note, **Lane A**.\n',
  },
  {
    file: 'src/ui/workshop/materials/README.md',
    old: '## Why a seam at all (gpu-strategy.md Lane A)\n',
    new: '## Why a seam at all (GPU-strategy Lane A)\n',
  },
  {
    file: 'src/ui/platelab/platePanelModel.ts',
    old: ' * divergence (recorded in docs/PLAN-v0.4-batch.md). The ENGINE honors any value identically; only\n',
    new: ' * divergence (recorded in the internal planning ledger). The ENGINE honors any value identically; only\n',
  },
  {
    file: 'src/engine/plate/ihs/version.ts',
    old: '// delete-then-gen missing-file path instead (see the lane report / PLAN-v0.4-batch.md revision).\n',
    new: '// delete-then-gen missing-file path instead (see the recorded lane-report revision).\n',
  },
  {
    file: 'src/engine/validation/goldens.test.ts',
    old:
      "                'the change or bump CYCLE_ENGINE_VERSION/E1_ENGINE_VERSION and regenerate ' +\n" +
      "                '(docs/validation.md §Regeneration).') +\n",
    new:
      "                'the change or bump CYCLE_ENGINE_VERSION/E1_ENGINE_VERSION and regenerate ' +\n" +
      '                \'(validation/README.md, "Regeneration").\') +\n',
  },
  {
    file: 'scripts/generate-goldens.mjs',
    old: ' * N5.1 addition (E3/N5.1, docs/PLAN-E3-kickoff.md "N5.1"): two more cases,\n',
    new: ' * N5.1 addition (E3/N5.1 design record): two more cases,\n',
  },
  {
    file: 'scripts/generate-goldens.mjs',
    old: " * `demo1-system`/`demo2-system`, so the native app's in-app SolveCycle can be\n",
    new: " * `demo1-system`/`demo2-system`, so the native app's in-app cycle solve can be\n",
  },
  {
    file: 'scripts/generate-goldens.mjs',
    old: ' * N5.1 demo-system cases (design: docs/PLAN-E3-kickoff.md "N5.1"). Each entry\n',
    new: ' * N5.1 demo-system cases (per the E3 design record, "N5.1"). Each entry\n',
  },
  {
    file: 'scripts/generate-goldens.mjs',
    old:
      ' * N8/W3 workshop-routed case(s) (design: docs/PLAN-E3-kickoff.md "N8", the\n' +
      ' * workshop_route_cycle native gate). Unlike DEMO_SYSTEM_CASES above — which\n',
    new:
      ' * N8/W3 workshop-routed case(s) (per the E3 design record, "N8"; the closed-source\n' +
      ' * native app gates the same routed case). Unlike DEMO_SYSTEM_CASES above — which\n',
  },
  {
    file: 'scripts/generate-goldens.mjs',
    old: "              'CYCLE_ENGINE_VERSION/E1_ENGINE_VERSION and regenerate (docs/validation.md §Regeneration).',\n",
    new: '              \'CYCLE_ENGINE_VERSION/E1_ENGINE_VERSION and regenerate (validation/README.md, "Regeneration").\',\n',
  },
  {
    file: 'src/engine/plate/channels/wallFlux.test.ts',
    old: ' * The GW-1 canon state (docs/PLAN-E1-native.md anchor vectors) is reused so\n',
    new: ' * The GW-1 canon state (the E1 design-record anchor vectors) is reused so\n',
  },
  {
    file: 'src/engine/plate/channels/couple.ts',
    old:
      ' * flag-gated experiment (off by default, never a gate). See\n' +
      ' * docs/PLAN-E1-native.md Amendments 1–2.\n',
    new:
      ' * flag-gated experiment (off by default, never a gate). See\n' +
      ' * the E1 design record, Amendments 1–2.\n',
  },
  {
    file: 'src/engine/plate/channels/couple.ts',
    old: ' * loop (rulebook, ARCHITECTURE-v2 §8).\n',
    new: ' * loop (the project determinism rulebook).\n',
  },
  {
    file: 'src/engine/plate/channels/flowSplit.ts',
    old: ' *             through the split itself; rulebook ARCHITECTURE-v2 §8), cap 12.\n',
    new: ' *             through the split itself; the project determinism rulebook), cap 12.\n',
  },
  {
    file: 'src/engine/plate/flooded/index.ts',
    old: ' * Date; tolerance exits are data-deterministic (rulebook, ARCHITECTURE-v2 §8).\n',
    new: ' * Date; tolerance exits are data-deterministic (the project determinism rulebook).\n',
  },
  {
    file: 'src/ui/workshop/tubes/deleteTube.ts',
    old: ' * Delete a tube = delete its graph edge (PLAN-v2 §3.3 / ARCHITECTURE-v2 §4.3).\n',
    new: ' * Delete a tube = delete its graph edge (PLAN-v2 §3.3).\n',
  },
  {
    file: 'src/data/partsdb/schema.ts',
    old:
      ' * NO REAL MANUFACTURER DATA is shipped in this repo. See\n' +
      ' * `docs/legal/parts-data-legality.md` and `docs/parts-db/schema.md` for the\n' +
      ' * provenance discipline and legality guardrails. Any records that eventually\n',
    new:
      ' * NO REAL MANUFACTURER DATA is shipped in this repo. The provenance discipline\n' +
      ' * and legality guardrails are recorded internally. Any records that eventually\n',
  },
  {
    file: 'src/data/partsdb/schema.ts',
    old:
      ' * Per-record provenance. MANDATORY on every PartRecord: the legality posture\n' +
      ' * (see docs/legal/parts-data-legality.md §1, §7) depends on documenting where\n' +
      ' * each hand-compiled fact came from. Text marks only — never a logo, never a\n',
    new:
      ' * Per-record provenance. MANDATORY on every PartRecord: the legality posture\n' +
      ' * depends on documenting where each hand-compiled fact came from. Text marks\n' +
      ' * only — never a logo, never a\n',
  },
  {
    file: 'src/domain/graph/compile.ts',
    old: ' * Graph → SystemSpec compiler (see ARCHITECTURE.md "Graph → SystemSpec").\n',
    new: ' * Graph → SystemSpec compiler (see the architecture notes, "Graph → SystemSpec").\n',
  },
  {
    file: 'src/engine/cycle/compressor.ts',
    old: ' * Fixed-displacement compressor model (contract, ARCHITECTURE.md):\n',
    new: ' * Fixed-displacement compressor model (contract, per the architecture notes):\n',
  },
  {
    file: 'src/engine/cycle/hx.ts',
    old:
      ' * the saturation mid-temperature (Tdew + Tbubble)/2 — v1 model per\n' +
      ' * ARCHITECTURE.md). With one stream at infinite capacity rate,\n',
    new:
      ' * the saturation mid-temperature (Tdew + Tbubble)/2 — v1 model per\n' +
      ' * the architecture notes). With one stream at infinite capacity rate,\n',
  },
  {
    file: 'src/engine/cycle/index.ts',
    old: ' * Model summary (see ARCHITECTURE.md "Cycle solver" — binding):\n',
    new: ' * Model summary (see the architecture notes, "Cycle solver" — binding):\n',
  },
  {
    file: 'src/store/graphTypes.ts',
    old: ' * All params in SI (see ARCHITECTURE.md). Node params intentionally mirror\n',
    new: ' * All params in SI (see the architecture notes). Node params intentionally mirror\n',
  },
  {
    file: 'src/engine/plate/ihs/warnings.ts',
    old: ' * engine-version bump like any numeric change (CLAUDE.md).\n',
    new: ' * engine-version bump like any numeric change (repo policy).\n',
  },
  {
    file: 'src/engine/validation/checkLicenses.test.ts',
    old:
      ' * Fixture-tree self-test for scripts/check-licenses.mjs (v3alpha-m10-m11.md\n' +
      ' * §1.8 / v3alpha-native-foundation.md D-N4).\n',
    new: ' * Fixture-tree self-test for scripts/check-licenses.mjs (design record\n * D-N4).\n',
  },
  {
    file: 'src/engine/types.ts',
    old: '       * (compile emit rule — native mirrors for --check-spec parity).\n',
    new: '       * (compile emit rule — the closed-source native compiler mirrors it for spec parity).\n',
  },
  {
    // Final-cut audit (post-#50): a native CLI flag name — same disclosure class as --check-spec.
    file: 'src/engine/coupled/coupled.test.ts',
    old: '    // --plate-coupled / native-direct path) the seed reconstruction was skipped and the ORIGINAL\n',
    new: '    // native-direct path) the seed reconstruction was skipped and the ORIGINAL\n',
  },
];

// ---------------------------------------------------------------------------
// Native-only transient-block strips (remediation A2/C2)
// ---------------------------------------------------------------------------

/**
 * The five plate-e9-* golden case files carry a NATIVE-ONLY top-level
 * `transient` block (profile spec + `_comment`) that documents the closed
 * engine's transient schema and algorithm; the web engine never reads it (no
 * consumer in caseRunner/generate-goldens). The whole block is excised
 * TEXTUALLY: the case file's bytes up to the block are untouched, so the
 * web-consumed `input` keys stay BYTE-IDENTICAL (hard constraint), and a
 * JSON parse-equivalence check proves `transient` is the only removed key.
 */
const TRANSIENT_STRIP_FILES = [
  'validation/golden/cases/plate-e9-tieback-constant.json',
  'validation/golden/cases/plate-e9-step-junction.json',
  'validation/golden/cases/plate-e9-pulse-keyframes.json',
  'validation/golden/cases/plate-e9-dynpool-pulse.json',
  'validation/golden/cases/plate-e9-gamma-film.json',
];

// ---------------------------------------------------------------------------
// Counted regex transforms (remediation A4 — internal review-register refs)
// ---------------------------------------------------------------------------

/**
 * Spelled-out internal review-register citations ("review physics#4",
 * "review-contracts#2", …) are generalized to "review finding"; the
 * surrounding plain-language rationale is kept. Bare opaque tokens
 * ("physics#2", "parity F2", doctrine codes D-XX-N) are policy-KEPT (user
 * decision: opaque, no semantic leak). The pinned total is the drift guard:
 * an upstream edit that adds or removes a spelled-out register citation
 * fails the export until this count is re-reviewed. validation/** is
 * excluded — golden fixture bytes are only ever touched by the dedicated
 * targeted transforms above.
 */
const COUNTED_REGEX_TRANSFORMS = [
  {
    name: 'review-register-refs',
    re: /\breview[ -](?:physics|contracts|parity|math|regress|persist|ui|perf)#\d*/g,
    replacement: 'review finding',
    expectedTotal: 71,
    exclude: (rel) => rel.startsWith('validation/'),
  },
  {
    // The bench-campaign CSV template's header comments cite the internal
    // docs/validation.md; the cut's counterpart how-to lives in the replaced
    // validation/README.md. Comments only — nothing parses this template.
    name: 'bench-template-doc-refs',
    re: /docs\/validation\.md/g,
    replacement: 'validation/README.md',
    expectedTotal: 5,
    exclude: (rel) => rel !== 'validation/bench/example/rig-metadata-template.csv',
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
  // remediation C2/M1: bare native C++ file citations and scope-resolved symbols.
  { name: 'cpp-file', re: /\b[\w./-]+\.(?:cpp|hpp|cxx|cc)\b/g },
  { name: 'cpp-scope', re: /\b(?:plate|app|std|AppState|LoadMap|ImGui)::/g },
  {
    name: 'native-symbol',
    re: /\b(?:kBathSelections|checkIhsAppPath|beginRunPlateCoupledRouting|SolveForLoopReadout|transient_golden|bath_string_parity|slice_streamlines_parity|workshop_route_cycle|testUnsupportedMode\w*|brace-init|check-spec|plate-coupled)\b/g,
  },
  { name: 'imgui', re: /imgui/gi },
  { name: 'ctest', re: /\bctest\b/gi },
  // remediation M2: internal doc paths and doc names (bare "PLAN-v2 §x.y" register shorthand is
  // policy-KEPT as opaque, like doctrine codes; full file names and docs/ paths are not).
  { name: 'internal-doc-path', re: /\bdocs\/[A-Za-z0-9_./-]+/g },
  {
    name: 'internal-doc-name',
    re: /\b(?:PLAN-[\w.]*\.md|ARCHITECTURE\.md|ARCHITECTURE-v2\b|CLAUDE\.md|AGENTS\.md|gpu-strategy|parts-data-legality|license-posture|e3-native-parity|v3alpha-[\w-]+|SCOPE-STATUS|rig-cascade-pot-ihs|scratchpad)\b/g,
  },
  // remediation A3: private monorepo commit SHAs and branch names (ba21c74 is the CoolProp
  // UPSTREAM submodule commit cited in fluids.ts — public, deliberately not listed).
  { name: 'private-sha', re: /\b(?:9b64a4c|d9735fb|93ca32f|63a9933)\b|\be9\/alpha\b/g },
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
      // Reset the managed tree (including any previous run's .git and marker) but
      // keep node_modules so a re-verify is fast. maxRetries: .git object files are
      // read-only on Windows.
      for (const name of contents) {
        if (name === 'node_modules') continue;
        rmSync(join(out, name), { recursive: true, force: true, maxRetries: 3 });
      }
    }
  }
  mkdirSync(out, { recursive: true });
  // NOTE: the .web-core-export marker is written at the END of a successful run
  // (after the standalone commit), so it is provably never tracked and the
  // MUST_BE_ABSENT check below can include it (remediation B8).

  // -- materialize the archive roots from the ref ----------------------------
  // core.autocrlf is forced OFF for the archive so the extracted bytes are the
  // stored LF blobs on every machine (a Windows autocrlf=true checkout would
  // otherwise CRLF-convert the archive and break both the exact-match
  // transforms and the byte determinism of the workspace).
  const tarPath = join(out, '.export.tar');
  run('git', ['-C', repo, '-c', 'core.autocrlf=false', 'archive', '--format=tar', '-o', tarPath, sha, '--', ...ARCHIVE_ROOTS]);
  // Relative -f + cwd, so a GNU tar on PATH never mistakes the drive-letter
  // colon in an absolute Windows path for a remote-host spec.
  run('tar', ['-xf', '.export.tar'], { spawn: { cwd: out } });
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

  // -- test-file inventory pin (remediation B8) -------------------------------
  // `src` is archived wholesale, so a net-new upstream test file would ship
  // without review. The full sorted list is pinned; any difference fails.
  {
    const found = listFiles(out)
      .map((f) => relative(out, f).replace(/\\/g, '/'))
      .filter((rel) => /\.test\.(?:ts|tsx|mjs|js)$/.test(rel))
      .sort((a, b) => a.localeCompare(b, 'en'));
    const expected = [...EXPECTED_TEST_FILES].sort((a, b) => a.localeCompare(b, 'en'));
    const unexpected = found.filter((f) => !expected.includes(f));
    const missing = expected.filter((f) => !found.includes(f));
    if (unexpected.length > 0 || missing.length > 0) {
      fail(
        `test-file inventory drift (pinned ${expected.length}, found ${found.length}):\n` +
          unexpected.map((f) => `  + unexpected: ${f}\n`).join('') +
          missing.map((f) => `  - missing: ${f}\n`).join('') +
          'review the change, then update EXPECTED_TEST_FILES',
      );
    }
  }

  // -- transforms -------------------------------------------------------------
  const transformed = [];

  // package.json: cut name + description (remediation C16), Apache-2.0 id, drop
  // the licensed-data-lane scripts, add notices:web. The `repository` field is
  // deliberately ABSENT — the user fills it at publication time. "private": true
  // stays (an app, not an npm package).
  {
    const rel = 'package.json';
    const path = join(out, rel);
    const before = readText(path);
    const pkg = JSON.parse(before);
    if (pkg.name !== 'cryo-studio') fail(`package.json drift: expected name "cryo-studio", got ${JSON.stringify(pkg.name)}`);
    if ('description' in pkg) fail('package.json drift: a description field appeared upstream — reconcile with the cut description');
    if ('repository' in pkg) fail('package.json drift: a repository field appeared upstream — the cut must leave it absent');
    if (!pkg.scripts || !pkg.scripts['gates:web']) fail('package.json drift: scripts.gates:web missing');
    if (!pkg.scripts['rp948:calibrate'] || !pkg.scripts['rp948:test']) {
      fail('package.json drift: expected rp948 scripts to remove are absent');
    }
    pkg.name = 'cryo-studio-web-core';
    delete pkg.scripts['rp948:calibrate'];
    delete pkg.scripts['rp948:test'];
    pkg.scripts['notices:web'] = 'node scripts/generate-web-notices.mjs --out THIRD-PARTY-NOTICES.md';
    const ordered = {};
    for (const [k, v] of Object.entries(pkg)) {
      ordered[k] = v;
      if (k === 'name') {
        ordered.description =
          'Browser-based refrigeration-system builder and thermal simulator (the open-source web core of Cryo Studio).';
      }
      if (k === 'private') ordered.license = 'Apache-2.0';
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

  // Native-only transient-block strips (remediation A2/C2). Textual excision of
  // the trailing top-level `transient` block: every byte BEFORE the block —
  // including the entire web-consumed `input` object — is untouched (the hard
  // byte-identity constraint), and a JSON parse-equivalence check proves the
  // only removed key is `transient`.
  for (const rel of TRANSIENT_STRIP_FILES) {
    const path = join(out, rel);
    if (!existsSync(path)) fail(`transient-strip target missing: ${rel}`);
    const before = readText(path);
    const blockStart = before.indexOf(',\n  "transient": {');
    if (blockStart === -1) fail(`transient-strip drift: no top-level transient block found in ${rel}`);
    const inputStart = before.indexOf('"input"');
    if (inputStart === -1 || inputStart > blockStart) fail(`transient-strip drift: unexpected key layout in ${rel}`);
    const after = `${before.slice(0, blockStart)}\n}\n`;
    let parsedBefore;
    let parsedAfter;
    try {
      parsedBefore = JSON.parse(before);
      parsedAfter = JSON.parse(after);
    } catch (err) {
      fail(`transient-strip produced invalid JSON for ${rel}: ${String(err)}`);
    }
    if (!('transient' in parsedBefore)) fail(`transient-strip drift: parsed ${rel} has no transient key`);
    delete parsedBefore.transient;
    if (JSON.stringify(parsedBefore) !== JSON.stringify(parsedAfter)) {
      fail(`transient-strip equivalence check failed for ${rel} — more than the transient block changed`);
    }
    writeTextLf(path, after);
    transformed.push({ file: rel, kind: 'native-only-strip', before: sha256(Buffer.from(before)), after: sha256(Buffer.from(after)) });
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

  // Counted regex transforms (remediation A4 — spelled-out review-register refs).
  for (const t of COUNTED_REGEX_TRANSFORMS) {
    let total = 0;
    const touched = [];
    for (const file of listFiles(out)) {
      const rel = relative(out, file).replace(/\\/g, '/');
      if (rel === MARKER || rel.endsWith('.stl')) continue;
      if (t.exclude && t.exclude(rel)) continue;
      const before = readFileSync(file, 'utf8');
      t.re.lastIndex = 0;
      const matches = before.match(t.re);
      if (!matches) continue;
      total += matches.length;
      const after = before.replace(t.re, t.replacement);
      writeTextLf(file, after);
      touched.push({ file: rel, count: matches.length, before: sha256(Buffer.from(before)), after: sha256(Buffer.from(after)) });
    }
    if (total !== t.expectedTotal) {
      fail(
        `counted transform "${t.name}" drift: ${total} matches, ${t.expectedTotal} pinned — ` +
          'review the upstream additions/removals, then update expectedTotal',
      );
    }
    for (const entry of touched) transformed.push({ ...entry, kind: `regex:${t.name}` });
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
  // Drift pin (remediation B8): the cut .gitattributes asset re-derives the
  // source .gitattributes rules — if upstream rules move, the replacement would
  // silently drop them. Pin the SOURCE blob; fail until the asset is re-reviewed.
  {
    const sourceGitattributes = run('git', ['-C', repo, 'show', `${sha}:.gitattributes`]).stdout.replace(/\r\n/g, '\n');
    if (sha256(Buffer.from(sourceGitattributes, 'utf8')) !== GITATTRIBUTES_SOURCE_SHA256) {
      fail(
        '.gitattributes at the source ref drifted from the revision cut-gitattributes was authored ' +
          'against — re-review scripts/export-web-core-assets/cut-gitattributes and update the pin',
      );
    }
  }
  const assets = [];
  for (const { asset, dest, template } of ASSET_COPIES) {
    const srcPath = join(ASSETS_DIR, asset);
    if (!existsSync(srcPath)) fail(`asset missing: ${srcPath}`);
    let text = readText(srcPath).replace(/\r\n/g, '\n');
    // Self-pin (remediation B8): every wholesale-replaced asset is hash-locked;
    // editing one without moving its pin in the same reviewed change fails here.
    const selfPin = ASSET_SELF_SHA256[asset];
    if (!selfPin) fail(`asset ${asset} has no ASSET_SELF_SHA256 pin`);
    if (sha256(Buffer.from(text, 'utf8')) !== selfPin) {
      fail(`asset ${asset} does not match its ASSET_SELF_SHA256 pin — review the edit, then update the pin`);
    }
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

  // -- standalone repository (remediation B9) ---------------------------------
  // The output workspace becomes a standalone git repo with exactly ONE
  // provenance-only commit. Publication happens FROM HERE (see the header):
  // the user pushes this repo to a new, empty public remote — never from the
  // monorepo. The commit message carries no internal branch names and no
  // process narration.
  {
    rmSync(join(out, '.git'), { recursive: true, force: true, maxRetries: 3 });
    run('git', ['-C', out, 'init', '-q', '-b', 'main']);
    run('git', ['-C', out, 'add', '-A']);
    const tracked = run('git', ['-C', out, 'ls-files'])
      .stdout.split('\n')
      .filter(Boolean)
      .map((p) => p.replace(/\\/g, '/'));
    if (tracked.length !== copied.length) {
      fail(
        `standalone repo tracks ${tracked.length} files but the manifest lists ${copied.length} — ` +
          'a .gitignore rule is hiding exported content (or tracking something extra)',
      );
    }
    for (const banned of [MARKER, '.export.tar']) {
      if (tracked.includes(banned)) fail(`standalone repo must not track ${banned}`);
    }
    const commitMessage =
      `Cryo Studio Web Core — Apache-2.0 cut of ${sha} (${commitDate})\n\n` +
      'Produced by export-web-core.mjs. Provenance, license, and third-party\n' +
      'attribution: README.md, LICENSE, NOTICE, THIRD-PARTY-NOTICES.md.\n';
    run('git', [
      '-C',
      out,
      '-c',
      'user.name=Thermetery Technology LLC',
      '-c',
      'user.email=jiacheng@thermetery.com',
      'commit',
      '-q',
      '-m',
      commitMessage,
    ]);
    manifest.standaloneRepo = { branch: 'main', trackedFiles: tracked.length, commitMessage };
    console.log(`export-web-core: standalone repo committed (${tracked.length} files on main)`);
  }

  // Workspace-management sentinel — written only now, after the commit, so it is
  // provably untracked (also gitignored, and MUST_BE_ABSENT re-checks the clone).
  writeTextLf(join(out, MARKER), `web-core export workspace (scripts/export-web-core.mjs)\nsource: ${sha}\n`);

  // -- fresh clone + exclusion re-check ---------------------------------------
  // The battery runs in a FRESH CLONE, so what is verified is exactly what a
  // downstream clone of the standalone repo receives.
  const cloneDir = `${out}.verify-clone`;
  rmSync(cloneDir, { recursive: true, force: true, maxRetries: 3 });
  run('git', ['clone', '-q', out, cloneDir]);
  for (const rel of MUST_BE_ABSENT) {
    if (existsSync(join(cloneDir, rel))) fail(`clone contract violated: ${rel} exists in the fresh clone`);
  }
  {
    const cloneFiles = listFiles(cloneDir)
      .map((f) => relative(cloneDir, f).replace(/\\/g, '/'))
      .sort((a, b) => a.localeCompare(b, 'en'));
    const wantFiles = copied.map((e) => e.file).sort((a, b) => a.localeCompare(b, 'en'));
    if (JSON.stringify(cloneFiles) !== JSON.stringify(wantFiles)) {
      fail(`clone contract violated: clone file set (${cloneFiles.length}) differs from the manifest (${wantFiles.length})`);
    }
  }
  console.log(`export-web-core: fresh clone verified at ${cloneDir}`);

  // -- standalone verification battery (in the fresh clone) -------------------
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
      console.log(`\nexport-web-core: verify (fresh clone) — ${cmd} ${args.join(' ')}`);
      const status = runTool(cmd, args, cloneDir);
      results.push({ step: `${cmd} ${args.join(' ')}`, status });
      if (status !== 0) {
        manifest.verification = { result: 'FAILED', where: 'fresh clone', steps: results };
        writeTextLf(opts.manifest, `${JSON.stringify(manifest, null, 2)}\n`);
        fail(`verification step failed: ${cmd} ${args.join(' ')} (exit ${status})`);
      }
    }
    manifest.verification = { result: 'PASSED', where: 'fresh clone', steps: results };
    writeTextLf(opts.manifest, `${JSON.stringify(manifest, null, 2)}\n`);
    console.log('\nexport-web-core: verification PASSED (fresh clone)');
  } else {
    manifest.verification = 'skipped (--no-verify); standalone repo + fresh clone still built';
    writeTextLf(opts.manifest, `${JSON.stringify(manifest, null, 2)}\n`);
  }

  console.log(`export-web-core: DONE — standalone repository at ${out}`);
}

main();
