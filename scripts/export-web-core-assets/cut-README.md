<!-- Historical web-only export asset; superseded by the repository-wide OSS decision. -->

# Cryo Studio Web Core

A refrigeration-system builder and simulator for the browser: assemble
vapor-compression systems from parameterized parts, run a steady-state
thermodynamic solve backed by CoolProp (WASM), and analyze cold plates /
evaporators against spatially resolved heat loads with a voxel/FDM conduction
solver. Vite + React 19 + TypeScript; the engine and store are strict SI, with
unit conversion isolated to the presentation layer.

## Provenance

This tree is a mechanical cut of the web core (`src/` plus its build
configuration, gate scripts, and golden validation fixtures) from the
Thermetery private monorepo at commit `{{SOURCE_SHA}}`
(source commit date {{SOURCE_COMMIT_DATE}}), produced by that repository's
`scripts/export-web-core.mjs`. The exporter is deterministic: re-running it
against the same source commit reproduces this tree byte-for-byte. A few code
comments cite internal design records and review ledgers by shorthand; those
records live in the private monorepo and are not part of this cut.

## Relationship to the closed-source native app

Cryo Studio also ships as a closed-source native desktop application that is
developed in the same monorepo and shares this product's design-file format,
warning-code vocabulary, and parts of its physics lineage. The web core here
builds, tests, and runs standalone from this tree, and a few comments and data
manifests honestly note where a counterpart implementation exists in the
closed native product. Three test files from the source tree are not included
because they verify cross-engine artifacts of the closed native product and
cannot run outside the private monorepo, and one version-constant module is
excluded with its test:

- `src/engine/plate/transient/version.test.ts` (pins a version constant
  against native-generated transient golden dumps),
- `src/store/nativeWorkshopFixture.test.ts` (verifies a native-app-edited
  design-file fixture),
- `src/engine/validation/thirdPartyNotices.test.ts` (self-tests the native
  release lane's notices generator, which is not part of this cut),
- `src/engine/plate/transient/version.ts` (the version-only web home of the
  native-only transient engine constant; it has no consumer in this tree and
  its only test is the excluded `version.test.ts`, so shipping it would add
  uncovered dead code).

Everything else in the test suite — including the 43-case golden byte-gate —
runs standalone here.

## License

Copyright 2026 Thermetery Technology LLC.

Licensed under the Apache License, Version 2.0 — see [LICENSE](LICENSE).
Redistributions must preserve the attribution notices in [NOTICE](NOTICE).
Third-party npm packages bundled by the production build are attributed in
[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md) (regenerate with
`npm run notices:web` after dependency changes).

Contact: Thermetery Technology LLC — jiacheng@thermetery.com

## Quickstart

```
npm ci                # install pinned dependencies (Node 24 recommended; see below)
npm run dev           # Vite dev server on port 5173
npm run gates:web     # the correctness battery: typecheck -> lint -> tests -> goldens (~15 min)
```

Individual gates:

```
npm run typecheck     # tsc -b
npm run lint          # oxlint
npm test              # vitest run (pretest runs tsc -b first)
npm run goldens:check # byte-compare all 43 golden fixtures
npm run build         # tsc -b && vite build
npm run check:bundle  # bundle-size budget over dist/ (run after build)
npm run check:licenses# npm production-tree license gate
npm run bench:validate# measured-vs-predicted CSV harness (see validation/README.md)
```

The golden fixtures are byte-gated on win32 + Node 24 (the platform that froze
them; `nodeMajor`/`platform` are recorded in each fixture) and
tolerance-gated elsewhere — see `validation/README.md`.
