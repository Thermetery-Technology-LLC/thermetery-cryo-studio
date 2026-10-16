# Validation ledger

Campaign how-to: ../docs/validation.md

Committed golden fixtures that pin the web engine's numeric output. Legacy
cross-engine tolerance metadata remains while the retired parity machinery is dismantled. This
is the M10.1 ledger (design `docs/design/v3alpha-m10-m11.md` §1); the bench
harness (`validation/bench/`) and the prose how-to (`docs/validation.md`) land
with M10.2/M10.3.

## Layout

```
validation/
  README.md                              # this file
  golden/
    cases/<caseId>.json                  # hand-authored inputs + tolerance-gate metadata
    expected/wasm-cpu/<caseId>.json      # machine-generated canonical results (one truth backend)
    native-ownership.json                # transitional legacy native-test ownership
```

Native-owned deterministic module reference fixtures live under
`native/tests/fixtures/modules/`. They are not web golden outputs and are not
generated or byte-gated by TypeScript.

`expected/**` is marked `-diff linguist-generated=true` in `.gitattributes`: the
files carry large per-voxel arrays and are reviewed through the regeneration
workflow below, not line-by-line.

## System golden coverage (48 cases)

The enforced system suite contains **48** fixture pairs. The 15 foundational cases are listed
below; subsequent E5, E7, E8, v0.4–v0.6, E9, E12, E12γ and E12δ cases are included in the same suite
and protected by the count guard in `src/engine/validation/goldens.test.ts`.

The four E12/E12δ plate-and-coupled cases below are the jet-impingement effective-CHF family (all
ADDITIVE — the 43 pre-E12 pairs are byte-frozen across their addition, and the 46 pre-E12δ pairs
across the fourth):

| caseId | kind | what it proves |
|---|---|---|
| `plate-flooded-jet-solvefor-chf-r404a` | plate | jet-enabled CHF-bound solve-for: the effective ceiling is inherited by the CHF-margin resolution exit with no edit to it (allowable 288.28125 → 510.9375 W, 12 → 13 solves, binding stays `chf`) |
| `plate-flooded-jet-capped-r404a` | plate | the same rig forward at 2 m/s where the 3.0 clamp BINDS — `JET_CHF_CAPPED` records that the printed ceiling is the cap, not the correlation's 3.08× |
| `coupled-singlestage-r290-jet-chf` | coupled | `carryJetSpec` end-to-end: the jet survives `floodedFromLoop`'s per-candidate rebuild at all three sites (allowable 264.375 → 510 W, 14 → 15 solves, binding stays `chf`) |
| `plate-flooded-jet-partialflood-r404a` | plate | the solve-for rig at `floodLevel` 0.8, where every canonical +z face is above the liquid line: the credit is WITHDRAWN before any advisory is built (`JET_CHF_DROPPED`/`targetNoOverlap` only), and the whole result is the jet-absent result (allowable 243.75 W, 12 solves). The other three jet cases are fully flooded, so this is the only fixture in which the seam's `footprint \wedge submerged` composition is observable at all |

Re-measured 2026-08-28 (E12δ): the first three rows above carried the pre-`13c7a1a` wall-band values
(114.453125 → 239.0625 W, 3.57×, 96.09375 → 243.125 W), which that commit's re-authoring onto a
fully submerged centred top-surface array invalidated. Every number here is now read off the
committed `expected/wasm-cpu/` fixtures and their firing pins in
`src/engine/validation/goldens.test.ts`.

The one E12γ case is the from-cycle drive (ADDITIVE again — all 46 earlier pairs are byte-frozen
across its addition; `git diff --diff-filter=M` over `validation/` is empty):

| caseId | kind | what it proves |
|---|---|---|
| `coupled-singlestage-r290-jet-fromcycle-chf` | coupled | the `fromCycle` drive resolved from the SOLVED cold loop at every probe of a CHF-bound coupled bracket — `volumetricFlow = mdot \cdot (1-x_{in}) \cdot CR/\rho_f(P_{pool})` — with the resolution disclosed by `JET_FLOW_FROM_CYCLE` and no result-schema change (allowable 264.375 → 376.25 W, 14 → 15 solves, binding stays `chf`, M = 1.56×) |

### Foundational cases (15)

| caseId | kind | what it proves |
|---|---|---|
| `cycle-single-r134a-txv-noline` | cycle | single-stage TXV, no lines — the v1 fast path (no lineDrops/charge/P1) |
| `cycle-single-r290-captube-lines` | cycle | cap-tube + 4 lumped lines + component volumes → lineDrops / P1 / P2 / charge |
| `cycle-cascade-r404a-r23-lines` | cycle | two-stage cascade with lines on both loops; cascade HX coupling |
| `cycle-single-r134a-seg8-suction` | cycle | segmented suction line (M11.4): 8 per-leg segments over the lumped scalars |
| `cycle-single-r290-flooded` | cycle | cycle-to-flooded-pool contract and flooded evaporator result decoration |
| `demo1-system` | cycle | E3/N5.1 — the "R290 chiller" demo graph exactly as `compileGraph` + default ambient produce it (the native in-app solve gate) |
| `demo1-workshop-routed` | cycle | demo 1 after deterministic native/web workshop routing writes line segments into the cycle spec |
| `demo2-system` | cycle | E3/N5.1 — the "Cascade −45 °C" demo graph, same bootstrap (cascade in-app solve gate) |
| `plate-e0-sample-200w` | plate | E0 conduction on the sample plate (no channels, no provenance keys) |
| `plate-e0-a100-contact` | plate | mixed contact-resistance/no-contact A100 sources and optional contact result presence |
| `plate-e1-sample-synthetic` | plate | E1 per-channel march with the 16-pt constant synthetic SatTable embedded verbatim |
| `plate-e1-detached-solid` | plate | E1 with a detached solid island (no wetted face) — exercises ISOLATED_SOLID / POWER_DROPPED reconciliation on the coupled-channels branch |
| `plate-e1-sample-r134a` | plate | E1 march with a real-fluid SatTable rebuilt from CoolProp via the `satTableBuild` range policy |
| `plate-flooded-r134a` | plate | flooded-pool solve with a CoolProp-built R134a saturation table |
| `plate-flooded-charge` | plate | flooded level-from-charge inverse and optional flooded result decoration |

The demo-system cases are bootstrapped (once, when missing) by
`scripts/generate-goldens.mjs` from `src/store/demos.ts` + `compileGraph()` with
the store's default ambient attached — byte-for-byte the spec the native app's
`beginRunCycle()` must produce from an untouched demo.

## Transitional native ownership

`golden/native-ownership.json` assigns every system case to one primary native ctest and records
whether the aggregate `cryoparity` CLI executes it directly or delegates it to that specialized gate.
The shared native loader compares the manifest keys to `golden/cases/` and verifies that every case has
an expected result. Missing, extra, or malformed ownership is a hard failure; adding a fixture can no
longer silently become an unknown skip. Native gate loops consume this same ledger where practical.

This manifest is still enforced by the current code and must remain green, but the 2026-08-04
open-core / closed-native decision retired it as policy. New native work does not inherit a
permanent obligation to adopt every web fixture; removal or repurposing belongs in the dedicated
dismantlement epic.

## Fixture schema

**Case** (`golden/cases/<caseId>.json`, `cryobench-golden-case-v1`) — hand
authored, 2-space indent:

- `kind`: `"plate"` | `"cycle"`.
- `engine`: `{ cycle, e1 }` version consts at authoring time.
- `toleranceGates`: cross-backend gates the native ctest reads (the TS side gates
  by BYTE equality — these are for the tolerance-gate half).
- `input`:
  - **cycle** — a `SystemSpec` verbatim. `mediumFlowCapacity: "Infinity"` is the
    key-scoped sentinel for a fixed-temperature reservoir (JSON has no Infinity
    literal; the case runner revives it, matching the appStore design-JSON
    convention).
  - **plate** — mesh replaced by `{ "generator": "samplePlate" }` (triangle soup
    is never embedded); `channels` verbatim; the synthetic case embeds
    `satTable` (all columns as number arrays); the real-fluid case carries
    `satTableBuild: { fluid, pLo, pHi }` — the worker `RANGE_LO_FACTOR`/
    `RANGE_HI_FACTOR` policy written out so the native side reproduces the build
    inputs. Absent `channels` ⇒ the E0 conduction path (no table).

**Expected** (`golden/expected/wasm-cpu/<caseId>.json`,
`cryobench-golden-expected-v1`) — machine generated, no indent (size):

- `backend`: `"wasm-cpu"` (the one truth backend this phase).
- `engine`: `{ cycle, e1 }` at generation time.
- `nodeMajor`: the Node major that generated it (V8 Math-fn provenance; risk
  R-1 — a Node major bump means re-running `goldens:check` and, on drift,
  regenerating with a reviewed metadata-only diff).
- `platform`: the OS (`process.platform`) that generated it. **Byte identity
  is a per-environment promise** (policy D3): cross-OS builds of V8 differ by
  ULPs in `pow`/`log` chains, so on a platform other than the fixture's, BOTH
  gates — `goldens.test.ts` and `scripts/generate-goldens.mjs --check` — certify
  with the tolerance parity gates
  (`NATIVE_GATES`/`CYCLE_NATIVE_GATES` from `parity.ts` — the same machinery
  the native port uses against these fixtures) plus warning-set identity.
- `warningCodes`: sorted unique codes (order-normalized convenience copy).
- `result`: the canonicalized engine result.

## Canonicalization

One implementation, `src/engine/validation/goldens.ts`, shared by the Node
generator and the vitest byte-gate so their output is byte-identical:

- typed arrays → plain number arrays (`Array.from`; no base64 — shortest
  round-trip JSON is exact for f32/f64 in both V8 and nlohmann/strtod);
- object keys sorted lexicographically, recursively;
- numbers via `JSON.stringify` default (shortest round-trip);
- `undefined`-valued keys dropped; NaN inside a typed array → `null` (the plate
  `T` array is NaN at void voxels by contract; `null` is the mutual default of
  V8 and nlohmann);
- LF endings, trailing newline, 2-space indent for cases / no indent for
  expected.

## Regeneration

```
npm run goldens:check     # re-solve every case, byte-compare (CI: goldens.test.ts covers this)
npm run goldens:gen       # rewrite expected/ — refuses unless a version bumped or a file is missing
```

`goldens:gen` (`generate-goldens.mjs --write`) **refuses** to overwrite when the
fixture's `engine` block still matches the current `CYCLE_ENGINE_VERSION` /
`E1_ENGINE_VERSION` consts — a numeric change without a version bump is almost
always an accident. To regenerate on purpose:

1. If you intentionally changed engine numerics, bump `CYCLE_ENGINE_VERSION`
   (`src/engine/cycle/constants.ts`) and/or `E1_ENGINE_VERSION`
   (`src/engine/plate/channels/couple.ts`) **in the same commit**.
2. Run `npm run goldens:gen` and review the fixture diff (the gate metadata and
   engine block should change as intended; unexpected numeric churn means a bug).
3. To overwrite without a version bump (fixture bootstrap or a pure formatting
   migration only — **never** for a numeric change): `node
   scripts/generate-goldens.mjs --write --force`.

The engine sources are loaded from the `.mjs` generator via Vite's module runner
(`scripts/lib/loadEngine.mjs`), so the generator and the tests run the exact
same TypeScript. Running `--write` twice is byte-stable.

## Determinism policy

Truth-backend results are byte-identical per backend. `determinismGuard.test.ts`
statically forbids `Date.now` / `Math.random` / `navigator.hardwareConcurrency`
in live code under `src/engine/{cycle,plate,worker,validation}` — the ledger's
byte-goldens only hold if the solvers and the generator's output path carry no
runtime non-determinism.
