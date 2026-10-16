# Cryo Studio — E3 Kickoff: Native GUI Feature Parity (N5–N8)

> **Historical scope note.** Exclusions and deferrals below describe this plan at adoption,
> not the current roadmap. See [Scope status](SCOPE-STATUS.md) for their present disposition.
> **Repealed 2026-08-04.** Cross-engine mirror and parity decisions below — web-first
> physics, 1:1 transliteration into `native/libs/`, byte-verbatim UI twins, twin commits, and
> any requirement that one engine or one machine reproduce another's bytes — were
> permanently REPEALED and survive here only as the record of what was decided at adoption
> time; see `CLAUDE.md` § "Open core / closed native" and `docs/PLAN-v2.md` Amendment
> 2026-08-04.

Status: CLOSED — adopted 2026-07-06. The completion record is in
[docs/design/e3-native-parity.md](design/e3-native-parity.md).

## What E3 is

E2 closed with the native engine complete and parity-gated (Gates C1/C2 PASSED) and a working
ImGui/Vulkan shell — but `cryostudio.exe` exposes only the Plate/CHT lab. The system-design
workflow (2D builder graph, cycle solve, Results dashboard with P-h diagrams, the 3D Workshop
bench) exists only in the web app, even though `cryo_cycle`/`cryo_props` are already in the
binary. E3 brings the native app to full feature parity with the web app — a friendly native
GUI, no browser wrapper. Decision of record (user, 2026-07-06): full parity in one epic,
core-first sequencing.

## Amendment 1 — milestone renumbering

PLAN-E2-kickoff reserved "N5 = native workshop, next round". E3 re-scopes it: **the workshop
becomes N8** (it is the largest new surface and lands last); N5–N7 are the core parity
milestones. References to the old reservation should read N8.

## Amendment 2 — E4 runs between N7 and N8 (2026-07-07)

E4 (Cold-Plate Lab upgrades, [PLAN-E4-kickoff.md](PLAN-E4-kickoff.md)) runs between N7 (DONE)
and N8 — user decision: flooded-evaporator validation value lands first. N8 scope is
unchanged. N8 inherits one new obligation: it starts against the **design-v5 schema**; its
"natively-edited workshop re-opens in web" gate must use v5 fixtures (regenerated at the E4
exit — see the E4 "N8 pre-flight" checklist, which also guarantees `app_state.{hpp,cpp}` are
stable before N8 reifies the workshop section in the same functions).

## Corrections of record (verified 2026-07-06 — executor briefs must not inherit these errors)

1. The graph→SystemSpec compile lives in `src/ui/builder/compile.ts` (518 lines + full test
   file), NOT in appStore.ts or the engine. `appStore.runCycle` calls `compileGraph`.
2. Ambient T/RH editing lives in the Inspector's **EnvironmentCard** (shown when no node is
   selected), not the status bar. The web status bar shows engine status, compile-error count,
   and KPI chips with a stale asterisk.
3. There is **no `maxOuter` field** in the web channels UI (`PlateChannelsUI`); it appears only
   in the native panel design doc as an optional native-side extra — not parity.
4. The web tube-collision system is **not a BVH** — it is segment-vs-inflated-AABB +
   segment-segment distance (`src/ui/workshop/tubes/collision.ts`). `three-mesh-bvh` is a
   three.js click-picking artifact the native app does not need (CPU ray-vs-capsule suffices).
5. The native `PropsAPI` **already declares** `saturationDome(fluid, n=60)` and `fluids()`
   (`native/libs/props/include/cryo/props.hpp`) — no props-contract work for P-h domes.
6. Design-file twins of both demos already exist: `validation/designs/demo1-r290-chiller.json`,
   `demo2-cascade.json`.
7. `CRYO_BUILD_COOLPROP` defaults OFF and (pre-E3) no preset enabled it.

## Decisions of record

- **D-E3-1 Node canvas: hand-rolled** (no imgui-node-editor vendoring; user decision after
  review, 2026-07-06). Pure layout/hit-test/interaction state machine (ctest-able,
  `--dump-graph-layout` goldens) + thin ImDrawList painter. The gate of record on this box is
  ctest (screenshots are DWM-masked); graphs are tiny (7 part kinds, ~4–8 nodes). Precedent:
  the CPU 3D painter.
- **D-E3-2 Workshop 3D: offscreen render-to-texture** composited as `ImGui::Image` (the
  adopted N4.4 architecture), one instanced Lambert mesh pipeline (f32-only shaders, D32
  depth), surfaceless-capable for `--dump-workshop` byte gates. CPU ray picking (part OBBs +
  tube capsules). This pipeline is the landing zone for the deferred GPU-instanced field
  render.
- **D-E3-3 New library `native/libs/app` (`cryo_app`)**: graph model, compile port, demos,
  app/workshop state stores, units, ph-scale, tube-router math. Links `cryo_core` +
  `cryo_props_headers` (types only); never CoolProp/GPU/ImGui — everything ctest-able without
  a window. Contract headers `cryo/app/{graph_types,app_state,workshop_state}.hpp` are
  [F]-owned, same rule as `cryo/types.hpp`.
- **D-E3-4 Compile port lives in `cryo_app`**, not `cryo_core` — mirrors the web layering
  (compile is store/UI-layer, outside the engine; core does not reify the builder graph).
- **D-E3-5 CoolProp preset**: option default stays OFF (fresh-clone scaffold guarantee);
  **`dev-w64devkit-full`** (COOLPROP ON) is the documented app-dev preset. The app still
  compiles COOLPROP-off: Run disabled with a rebuild hint, refrigerant combo → free text.
- **D-E3-6 Delegation tiers** (extends the PLAN-v2 discipline): [S] Sonnet executors —
  mechanical ports with tests to transliterate, panel layout, CMake plumbing; [O] Opus
  executors — hard 1:1 transliterations (compile.ts, tube router), document-preserving
  graph_io, interaction state machines, Vulkan pipeline; [F] — contract headers, everything
  determinism/byte-stability-critical, gate audits, kickoff/amendment docs. **Stuck-report
  rule**: an executor that is stuck or *unsure* (semantics ambiguity, anything touching solver
  numerics or serialization byte-stability) stops and reports to [F] rather than guessing.
  Every [O]/[S] deliverable feeding a gate gets an [F] review before the gate is declared.

## Milestones (full per-item breakdown lives in the approved E3 plan; gates here are binding)

### N5 — System core: cycle in-app, shell chrome, Results view → **Gate C3**
- N5.0 `libs/app` scaffold + [F] contract headers; ports: units [S], demos [S], compile [O],
  graph_io [O], app_state [O]. Gate: `ctest -L app` green; demo-design open→reify→re-save
  byte-stable; error strings verbatim vs compile.test.ts transliteration.
- N5.1 `SolveCycle` job on the solver thread (plate mailbox untouched — the existing
  `--solve-async` byte gate is the tripwire) + dome cache; headless `--load-demo`,
  `--run-cycle`, `--dump-results-json`; web-side `generate-goldens.mjs` gains
  `demo1-system`/`demo2-system`. Gate: in-app solve matches the web oracle within
  `CYCLE_NATIVE_GATES`; async==sync byte.
- N5.2 chrome: top bar (tabs/Demos/Save/Load/Run), status bar, per-view DockBuilder layouts.
- N5.3 Results view (KPI cards, loop cards, state-point table, energy balance, warnings) +
  P-h diagram (ImPlot log-P/h, domes via solver thread, `phScale.ts` port).
- **Gate C3**: demos compile+solve in-app vs web oracle; round-trips byte-stable incl.
  untouched workshop sections; ALL pre-existing ctests green (determinism untouched);
  `--frames 60` clean; DWM-CopyFromScreen review.

### N6 — Builder view: hand-rolled canvas (layout/interaction split), palette, minimap,
compile-diagnostics strip, Inspector (NumberField commit-on-blur/Escape-revert, unit
conversion at the boundary, EnvironmentCard). Gate: interaction state-machine ctests,
`--dump-graph-layout` goldens for both demos, natively-edited design loads clean in the web.

### N7 — Plate Lab parity: presets port, load-map editor, mesh/controls/channels panels,
`PlateLabState` becomes authoritative (lowers to `PlateSimInput` on Run). Gate: plate solver
byte-untouched (`plate::system` / `plate::e2e_design` / `plate::e1_coolprop`); E2E re-run of
`plate-e1-sample-r134a.design.json` through the new UI path.

### N8 — Workshop 3D (re-scoped old "N5"): offscreen mesh pipeline + `--dump-workshop`,
workshop_state mirror + procedural part meshes + CPU picking, full tube-router port
(~1,100 lines + tests), gizmos + TubeInspector + HUD. Gate: router ctests (M11 invariant:
writeback legs sum ≡ developed length; cross-check vs `cycle-single-r134a-seg8-suction`),
`--dump-workshop` byte-golden at 2 cameras, auto-route→segments→`--run-cycle` lineDrops vs
web fixture, natively-edited workshop re-opens in web.

Relative effort: N5 ≈ 10, N6 ≈ 8, N7 ≈ 7, N8 ≈ 17 agent-days (≈ 42 total); [S]/[O] fan-out in
parallel cuts wall-clock, [F] reviews are the serialization points.

## Risks (mitigations of record)

| Risk | Mitigation |
|---|---|
| Native graph *editing* vs byte-stable save | patch-in-place via graph_io (never rebuild node objects); ctest: unedited open→save byte-equal; native-added nodes use the web key order |
| Solver-thread generalization destabilizes the proven plate path | `SolvePlate` code path untouched; `--solve-async` byte gate is the tripwire |
| Workshop pipeline unverifiable live (masked screenshots, no validation layers) | offscreen-first; every render mode has a `--dump-*` byte artifact; f32-only vendor-plain shaders |
| Router port float-order divergence | 1:1 transliteration (same file names, no re-bracketing) + transliterated web tests + M11 golden cross-check |
| N8 scope creep | pre-marked droppables: viewport port-region picking, extra view presets, HUD collapse animation, tube-paint polish |
