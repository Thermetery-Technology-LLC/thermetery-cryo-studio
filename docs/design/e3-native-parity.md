# E3 — Native GUI feature parity: status

Records the state of E3 (N5–N8: cycle-in-app + Builder + Results, Plate Lab parity, Workshop
3D). Plan of record: [PLAN-E3-kickoff.md](../PLAN-E3-kickoff.md). Branch: `e3/n5-core`.
Local `ctest` on the vendored w64devkit toolchain remains the gate of record (gh/CI offline on
this box; see e2-native-app-status.md environment notes — they all still hold).

## Marquee gate — Gate C3 (system workflow: build graph → solve → results, natively): OPEN

Target: the two demo designs compile (graph→SystemSpec, error strings byte-matching the web
compiler) and solve in-app on the solver thread, matching the web `wasm-cpu` oracle within
`CYCLE_NATIVE_GATES`; results render in a native Results view (KPI/loop cards, state-point
table, P-h with CoolProp domes); design open→save stays byte-stable including sections the
GUI now edits.

## Status

| Item | State | Evidence |
|---|---|---|
| N5.0 `libs/app` scaffold + [F] contract headers (`graph_types.hpp`, `app_state.hpp`) | DONE (2026-07-06) | builds green under dev-w64devkit; headers mirror graphTypes.ts/appStore.ts field-for-field |
| N5.0 `dev-w64devkit-full` preset (COOLPROP ON app-dev preset, D-E3-5) | DONE | CMakePresets.json |
| N5.0 ports: units [S], demos [S], compile [O], graph_io [O], app_state [O] | **DONE — gate PASSED** (2026-07-06) | `ctest -L app` 7/7 (both presets); `-L cpu` 38/38 (33-test pre-E3 baseline + 5 new, zero regressions); compile.test.ts transliterated 20/20 with verbatim error strings; graph_io no-op byte gate on all 4 fixture designs (compare-then-write preserves int-vs-float tokens); units fmt() mirrors Intl via shortest-round-trip decimal + halfExpand (Node-generated expected table). [F] review: accepted; noted-and-accepted deviations — (1) unknown condenser-medium strings coerce to "air" on patch (unreachable from web-UI-produced files; medium is a hard enum in the contract), (2) round-trip byte gate is save→open→save idempotence per existing design_roundtrip_test policy, NOT raw-fixture-text equality (nlohmann canonicalizes number tokens, e.g. 0.000016→1.6e-05; web re-parses fine) |
| N5.1 (web side) demo-system goldens: `demo1-system`/`demo2-system` cases + expected | DONE (2026-07-06, commit 26df847) | generate-goldens.mjs bootstrap; byte-deterministic clean-state rerun; `--check` 9/9; vitest goldens.test.ts 19/19 (count guard 7→9); tolerances = CYCLE_NATIVE_GATES verbatim; both demos solve ok (FROST_RISK advisories expected at default ambient) |
| N5.1 SolveCycle on the solver thread + dome cache + headless run flags | **DONE — gate PASSED** (2026-07-06) | `ctest -L app` 10/10 incl. new `cryostudio::cycle_demo{1,2}`; `-L cpu` 39/39; `-L coolprop` 10/10; plate `--solve-async` tripwire re-verified ("matches sync=1" — plate slice of `run()` verbatim N3.3, cycle/boot mailboxes added beside with separate pending/done slots); async==sync canonical-JSON byte gate in-exe; demo1 compile-parity (`--check-spec`: compiled spec == case `input`, nlohmann field-for-field); solves land ~1e-12 rel / ~3e-10 K abs off the wasm-cpu oracle. COOLPROP-off scratch build compiles clean, `--run-cycle` exits 1 with the rebuild message. [F] review: accepted; noted deviations — (1) `--check-golden` locally duplicates `cycle_golden_test.cpp`'s gate body incl. the precedent's hardcoded kAbsTK=0.02 (fixtures say TAbsK=0.001 — pre-existing repo-wide divergence across all three native gate consumers, filed as a separate cleanup; margins ~7 orders inside either bound), (2) worker `props()` is one-shot (a throw is recorded, never retried) matching buildE1Table, (3) boot/fluids is an explicit `submitBoot()`/`takeFluids()` job for the N5.2 chrome, (4) `ph_scale` (N5.3 prep, landed early): `svgPath` uses `%.2f` (half-even) where JS `toFixed(2)` rounds decimal ties up — divergence needs an exact dyadic tie, unreachable from real coordinates, and native rendering never consumes SVG strings |
| N5.2 shell chrome (top bar / status bar / per-view docking) | pending | |
| N5.3 Results view + P-h diagram (ImPlot + phScale port) | pending | |
| N6 Builder view (hand-rolled canvas, D-E3-1) | pending | |
| N7 Plate Lab parity | pending | |
| N8 Workshop 3D (re-scoped old "N5", Amendment 1) | pending | |

## Baseline (pre-E3 reference for every gate's "nothing regressed" clause)

- `ctest --preset dev-w64devkit -L cpu`: **33/33 passed** (2026-07-06, includes the coolprop-
  labeled E1 suite — that build dir has COOLPROP cached ON from E1 work).
- `dev-w64devkit-full` (D-E3-5) configured + fully built (242 targets incl. cryostudio.exe,
  cryoparity.exe, CoolProp, implot) — the N5.1+ gate environment.
- Branch `e3/n5-core` pushed, tracking origin.

## Decisions applied so far

- D-E3-3/D-E3-4: `cryo_app` STATIC lib at `native/libs/app` — graph model + compile + demos +
  store rules + units, no CoolProp/GPU/ImGui linkage; contract headers [F]-owned.
- Async split of the web store (binding, documented in `app_state.hpp`): each web async action
  maps to pure begin/finish/fail transitions; the shell wires them to the solver-thread
  mailbox. This keeps every store rule ctest-able without a window.
- The `AppState` owns a `DesignFile` backing document; graph edits patch in place via
  `graph_io` so unknown fields/sections (workshop until N8) round-trip byte-losslessly.
