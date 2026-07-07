# E3 — Native GUI feature parity: status

Records the state of E3 (N5–N8: cycle-in-app + Builder + Results, Plate Lab parity, Workshop
3D). Plan of record: [PLAN-E3-kickoff.md](../PLAN-E3-kickoff.md). Branch: `e3/n5-core`.
Local `ctest` on the vendored w64devkit toolchain remains the gate of record (gh/CI offline on
this box; see e2-native-app-status.md environment notes — they all still hold).

## Marquee gate — Gate C3 (system workflow: build graph → solve → results, natively): **PASSED** (2026-07-06, N5 complete; Builder-view interactivity lands in N6)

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
| N5.2 shell chrome (top bar / status bar / per-view docking) | **DONE — gate PASSED** (2026-07-06) | `ctest -L app` 10/10, `-L cpu` 39/39, `-L coolprop` 10/10; `--frames 60` clean (both fresh-ini and seeded-ini dock paths); plate `--solve-async` "matches sync=1"; `--load-demo r290-chiller-1kw --run-cycle` async==sync byte gate green. Visual review (PrintWindow, see procedure note below): top bar (brand/tabs/Demos/Save/Load/Run with active-tab accent + right-aligned cluster), status bar (green dot + "engine ready"), per-view DockBuilder layout seeds the classic plate arrangement (params left 0.24 / viewport centre / Plate Results+Warnings right 0.30 / Log bottom 0.22), `kDockLayoutVersion` marker folded into the dockspace ID. Store wiring: `submitBoot`/`takeFluids` → EngineStatus precedence Error>Booting>Busy>Ready; `beginRunCycle`→`submitCycle`; poll routes every non-null CycleDone through `finishRunCycle` (web resolve — incl. ok=false solveSystem results) and reserves `failRunCycle` for a null body (web reject analogue; traced against engine.worker.ts). Legacy File-menu plate flow and TopBar AppState document flow coexist (unified in N7, plan of record). [F] review: accepted; noted deviations — (1) non-ASCII glyphs (❄ ▾ ▶ — …) render as `?` (default ImGui font is Latin-1-only; pre-existing for the plate status em-dash; filed as a follow-up: bundle a glyph-complete font or ASCII-safe display strings), (2) default Save filename date-stamp uses localtime vs the web's UTC `toISOString` (cosmetic, dialog default only), (3) `SetDefaultExtension` now save-dialog-only (open dialogs previously also set it; affects only typed extension-less names), (4) status-worker tooltip sits on the label item, not the dot (no group-hover primitive), (5) Run tooltip uses `ImGuiHoveredFlags_AllowWhenDisabled` to match the web's title-on-disabled-button behavior |
| N5.3 Results view + P-h diagram (ImDrawList painter per D-E3-6) + Gate C3 | **DONE — gate PASSED** (2026-07-06) | `ctest -L app` 10/10, `-L cpu` 39/39, `-L coolprop` 10/10; `--frames 60` clean; plate `--solve-async` byte-identical; both demos `--run-cycle` async==sync (demo1 netCapacity=1000 W COP=2.68921, demo2 400 W COP=1.49056, domes=2); `--demo-run <id>` windowed self-proof added (stages the demo, fires the REAL chrome onRun after boot, opens Results — the visual-review path). PrintWindow review of the solved cascade: KPI strip incl. cascade-only 4th card, both loop cards (bounded 460px stat grids), P-h dome fill+outline, cycle overlay with per-point `id · T` labels (pt-2 hot), orange `High stage Pe–Pc (R290)` band whose edges sit exactly at the high-stage card's 1.4/10.27 bar, 1-2-5 bar ticks, kJ/kg ticks, verbatim axis strings; status bar "engine ready". Below-fold widgets (state-point tables, energy balance, warnings) verified by the adversarial parity review + green execution (wheel-scroll can't be synthesized without focus; noted). Workflow: 2 port lanes ([S] results_view, [O] ph_diagram) + [O] adversarial review → 1 major + 4 minor findings, ALL fixed at the [F] gate: results.css dead-fallback palette → index.css :root values (matches chrome TUs), Ẇ precomposed U+1E86 byte-verbatim, JS-style residual exponent (strip %.2e leading zero), section titles without separators, badge glyph --bg #0b0f14, green ✓ on "No warnings", loop cards stacked (SameLine pushed card 2 off-screen). Also landed: **embedded DejaVu Sans 2.37 UI font** (third_party/dejavu-fonts, Bitstream Vera license, MANIFEST entry, configure-time hex embed) with explicit glyph ranges — ❄ ▾ ▶ … — – ’ · ρ Σ Ẇ ✓ ° ³ all render as real glyphs (closes the N5.2 glyph-fallback deviation). Author-noted accepted deviations: no card bg fill/padding (border-only ImGui approximation), horizontal y-axis label (no ImDrawList text rotation), solid grid lines (no dash), no pt-label stroke halo, GCC greedy hex-escape gotcha documented in-source ("\xCC\x87" + hex-digit-leading word needs literal splitting) |
| N6 Builder view (hand-rolled canvas, D-E3-1) | pending | |
| N7 Plate Lab parity | pending | |
| N8 Workshop 3D (re-scoped old "N5", Amendment 1) | pending | |

## Baseline (pre-E3 reference for every gate's "nothing regressed" clause)

- `ctest --preset dev-w64devkit -L cpu`: **33/33 passed** (2026-07-06, includes the coolprop-
  labeled E1 suite — that build dir has COOLPROP cached ON from E1 work).
- `dev-w64devkit-full` (D-E3-5) configured + fully built (242 targets incl. cryostudio.exe,
  cryoparity.exe, CoolProp, implot) — the N5.1+ gate environment.
- Branch `e3/n5-core` pushed, tracking origin.

## Visual-review procedure (amended 2026-07-06, supersedes the E2 CopyFromScreen note)

Capture the running window via `PrintWindow(hwnd, hdc, PW_RENDERFULLCONTENT)` into a bitmap
sized at the window's **physical** pixel size (GetWindowRect × the monitor scale — this box runs
150 %, and a DPI-unaware capturing process sees virtualized coordinates). Launch with
`-WindowStyle Minimized` + `ShowWindow(SW_SHOWNOACTIVATE)` so the review never steals focus or
clicks on the live desktop. Two failure modes of the old `Graphics.CopyFromScreen` procedure,
both hit during the N5.2 review: (1) it captures the *composited desktop*, so any window stacked
above silently replaces app pixels (dark-on-dark themes make this invisible); (2) a
logical-size bitmap crops a physical-scale render to its top-left corner. Draw-level geometry
disputes are settled headlessly, not by pixels: temporary `GetItemRectMin/Max` instrumentation
under `--frames` (used to prove the N5.2 action-cluster rect stable across 400 frames).

## Decisions applied so far

- D-E3-3/D-E3-4: `cryo_app` STATIC lib at `native/libs/app` — graph model + compile + demos +
  store rules + units, no CoolProp/GPU/ImGui linkage; contract headers [F]-owned.
- Async split of the web store (binding, documented in `app_state.hpp`): each web async action
  maps to pure begin/finish/fail transitions; the shell wires them to the solver-thread
  mailbox. This keeps every store rule ctest-able without a window.
- The `AppState` owns a `DesignFile` backing document; graph edits patch in place via
  `graph_io` so unknown fields/sections (workshop until N8) round-trip byte-losslessly.
- D-E3-6 (2026-07-06, amends the plan's "ImPlot" line for N5.3): the P-h diagram is a
  hand-rolled ImDrawList painter over the already-ported-and-tested `cryo::app` ph_scale —
  the exact math PhDiagram.tsx composes. ImPlot's axis/fill model cannot represent the
  parametric dome outline without dropping to its raw draw list anyway (the fill is not a
  function of h), so it would add a context + lifecycle wiring while the geometry still got
  hand-rolled; `{ph_scale + painter}` stays a 1:1 mirror of the web's `{phScale.ts + SVG}`.
  implot remains built at the root for potential N8 HUD use.
