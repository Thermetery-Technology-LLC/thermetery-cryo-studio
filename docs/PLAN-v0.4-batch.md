# Cryo Studio — v0.4 batch: peak-junction honesty + viz/UX polish

Status: CLOSED — adopted 2026-07-18 and delivered across the 0.4.x release batch
(two bugs, three features; screenshots on record). Not a physics epic — a correctness +
polish batch — but D-V4-1 changes a goldened result shape, so it runs the full lane
discipline: this plan → executor lanes → 2-lens adversarial review → gates → merge to
`main` (direct push authorized 2026-07-18) → release 0.4.0 (publish authorized).

## Decisions of record

- **D-V4-1 Peak junction temperature (BUG: solve-for-power constrained the average).**
  The E5 junction decoration is average-anchored (`TbaseAvg` over the source's anchor
  cells + stack terms), and E5γ's `measureJunction` feeds exactly that to solve-for-power
  — while the UI promises "Max junction temperature". Observed: die constrained to 85 °C
  "achieved" with the true peak at 118.7 °C. Fix, both engines:
  - `ContactSourceResult` gains **`junctionTempPeak`**: identical stack arithmetic with the
    anchor replaced by the PEAK finite T over the same anchor cells (`TbasePeak`). TEC-anchored
    rects (scalar cold-side anchor, no spatial field): `junctionTempPeak === junctionTemp`.
    NaN rules mirror `TbaseAvg` (all-excluded ⇒ NaN). `junctionTemp` (average) is UNCHANGED —
    it stays the memo-anchored quantity; the two ship side by side.
  - `measureJunction` switches its objective to `junctionTempPeak`. The E0 closed-form affine
    path REMAINS EXACT: in E0 every cell's T(P) is affine with the SAME P=0 intercept (the
    coolant/fluid temperature), so the argmax cell is P-invariant and the max is affine —
    verify with the existing 2-probe + verification structure; other modes stay bisection.
    The ±2-solve cross-engine gate stands.
  - Goldens: every fixture carrying `contactSources` byte-changes (new key) ⇒ bump the
    owning engine-version constants (executor enumerates via `currentProvenanceVersions()`;
    expect the contact/E8 entries) and REGENERATE affected fixtures in the same commit
    (delete-then-gen, never --force). The memo-anchored ΔTj assertions read `junctionTemp`
    — values unchanged; extend `plate::system` assertions to pin `junctionTempPeak`.
  - UI both engines: Results/Junction-estimate rows show the PEAK as the headline "junction"
    (it is what the limit means) with the average alongside (labels manifest-pinned);
    solve-for-power copy unchanged — it becomes honest.
- **D-V4-2 Grid-cell cap override (FEATURE: 2.5M cap).** Rationale of record: the cap
  protects the WASM32 browser worker (whole-tab 2–4 GB address space; PCG working set
  ~60–70 B/cell ⇒ ~170 MB at 2.5M cells before voxelization/UI copies) and bounds
  interactive latency — it is NOT a solver limit and predates the native app. Fix:
  `PlateSimInput.maxTotalCells?` (absent ⇒ `MAX_TOTAL_CELLS` = 2.5M, byte-identical
  everywhere, message text byte-identical at the default); `voxelize` takes the cap as a
  parameter. UI both engines: an advanced "Grid cell cap" field beside voxel size with a
  live memory estimate and a browser-memory caution in the copy (strings manifest-pinned).
  Persistence: additive optional plate-section key (web serializer/sanitizer + native
  design_file reader + app_state writer), absent ⇒ default.
- **D-V4-3 Streamline arrowheads (BUG: no direction cues).** No arrow code exists in either
  engine's slice overlay. Add deterministic arrowheads at fixed arc-length spacing along
  each streamline, geometry derived PURELY from the parity-pinned polyline data (no new
  engine/parity data; same spacing/size constants both engines, mirrored as named
  constants). Arrowheads must survive dense fan-out regions (spacing by arc length, not
  vertex count) and short lines (`\geq 1` arrowhead per line at the midpoint when shorter than
  one spacing interval).
- **D-V4-4 Smooth-shading toggle for the slice view.** Presentation-only bilinear smoothing
  toggle ("Smooth shading", default OFF = current nearest-voxel look): web slice canvas
  upscales through bilinear sampling; native switches the slice texture sampler
  nearest→linear. Toggle label manifest-pinned; no goldens touched.
- **D-V4-5 Hover temperature readout everywhere.** The per-axis slice viewer's hover
  readout extends to every temperature-colored surface: the 3D surface-voxel view in BOTH
  engines (web three.js raycast → cell → tooltip; native ray-grid DDA pick → ImGui
  tooltip), sharing the slice tooltip's byte-pinned formatter. The CAD-surface preview
  carries no temperature field — excluded. Slice view already compliant.
- **D-V4-6 Ship.** Sequential lanes (A: D-V4-1/2 engine+persistence+goldens; B: D-V4-3/4/5
  viz) to avoid manifest/panel collisions → one 2-lens adversarial review over the combined
  diff → full gate battery both engines → merge to `main` + direct push → local release
  lane `-Version 0.4.0` → publish (v0.3.0 release stays as history unless the user asks
  for its removal).

- **D-V4-7 Solid-cell cap override (adopted 2026-07-18, post-0.4.0 — ships as 0.4.1).**
  User decision after reading the D-V4-2 disclosure string: the 600k `MAX_SOLID_CELLS`
  solver cap gets the SAME treatment as the grid cap — it is a web-era latency guard
  (solid cells = CG unknowns; the E1/E4 outer loops and solve-for bisection multiply
  per-solve cost), not a correctness limit, and it is the next wall for the triggering
  use case (the user's pot at 0.34 mm ⇒ ~25× the 1 mm solid count ⇒ ~2–3M solid cells).
  - Engine (identical both sides): `PlateSimInput.maxSolidCells?` — absent ⇒
    `MAX_SOLID_CELLS` = 600,000 byte-identical INCLUDING the `TOO_MANY_SOLID_CELLS`
    message text and its suggested-voxel-size formula (both parameterize on the effective
    cap); a cap above `MAX_STRUCTURAL_CELLS` refuses with the existing
    `GRID_CAP_UNSUPPORTED` (same guard as `maxTotalCells` — no new warning code).
  - UI clamp split (extends the recorded D-V4-2 deviation): web field clamps at
    **2,000,000** (`WEB_MAX_SOLID_CELLS_CLAMP` — preserves the shipped 600k/2.5M
    solid:total proportion; single-threaded-worker latency caution); native clamps at the
    structural ceiling. The D-V4-2 remediation disclosure string ("Raising the cap does
    not lift the separate 600,000 solid-cell solve limit.") is now FALSE — remove it from
    both engines and the manifest; the two cap fields' own helper copy carries the story.
  - Persistence: plate-section key `maxSolidCells`, exactly the `maxTotalCells` seams
    (web serializer/sanitizer; native reader WITH the same over-INT64 saturation, writer,
    adoption; round-trip + bounds tests mirroring the D-V4-2 pins incl. 1e19).
  - No golden exercises the solid cap ⇒ zero fixture changes expected (verify).
  - Review right-sizing (per the recorded cost-control feedback): ONE combined-lens
    adversarial review (physics/determinism + parity/contracts in a single Opus max
    pass) — the diff is narrow and pattern-follows a just-reviewed change.

- **D-V4-8 Solve-for-power feasibility constraint for pool-boiling modes (BUG, MAJOR —
  adopted 2026-07-18, ships as 0.4.2).** Observed: the 1hp/1hp R404A/R1150 cascade rig
  reports 7,983 W "allowable" at `Tj \leq 85\ \text{°C}` — ~19× past Zuber CHF for R1150 at the pool
  state (`q_{CHF} \approx 47\ \text{W/cm}^2`; the forward solve at 2,163 W already warned 5,552% of CHF).
  Root cause: the Cooper nucleate closure has `h \propto q''^{0.67}` with no dryout physics, CHF is
  only a WARNING in the forward solve, and solve-for-power's bisection climbs straight
  out of the closure's validity envelope. Fix, both engines:
  - Solve-for in `floodedPool` gains a FEASIBILITY constraint: a candidate power whose
    solve reports `chfRatio \geq 1` is infeasible even when `Tj \leq \text{limit}`; the bath nucleatePool
    family gets the symmetric constraint from its per-fluid film-boiling superheat ceiling
    (the BATH_FILM_BOILING_RISK threshold). Both predicates are monotone in power, so the
    combined `\text{feasible}(P) = (Tj \leq L) \land (\text{below burnout})` bisects with the existing machinery
    (pool modes are never affine — always bisection).
  - `solveForResult` gains `bindingConstraint: 'junction' | 'chf' | 'filmBoiling'`,
    present-IFF a pool-boiling mode ran the solve-for (the presence rule ⇒ the two
    existing E0/E1 solve-for goldens stay byte-identical; no version bump). When CHF binds,
    `achievedJunctionTemp` honestly sits BELOW the limit and the UI says why.
  - When the CHF bound cannot be evaluated (all-invalid σ ⇒ qCHF unavailable — the γ-review
    recorded residual), solve-for emits a warning that the burnout bound was NOT enforced
    rather than silently reverting to Tj-only.
  - UI both engines: results show the binding constraint; when pool source = From cycle, an
    advisory line states the allowable is PLATE-LOCAL at the fixed pool state and the
    attached cycle's capacity must be verified via Apply-to-loop + a cycle re-solve
    (the cascade cannot absorb kilowatts at −69.8 °C; strings byte-mirrored, manifest per
    convention). One additive golden: a flooded solve-for case where CHF binds.
- **D-V4-9 Native smooth-shading toggle is a no-op (BUG — same batch).** Observed: both
  toggle states render smooth; at 1 mm voxels the OFF state should be visibly blocky
  (~17 px/texel). The samplers themselves are correct (field_texture.cpp: base NEAREST
  :36, smooth LINEAR :48) and the 2D section uploads at voxel resolution
  (plate_visualization.cpp:153), so the defect is between upload and draw. Ranked
  hypotheses for the lane: (a) descriptor registration mix-up (texId_/smoothTexId_ both
  effectively linear — check the actual vkCreateSampler targets and AddTexture args);
  (b) the 2D section Image draw not consuming the selected drawTextureId;
  (c) the checkbox state not reaching the draw-time selection (adapter copy / render-key
  interaction — the user's "not refreshed" theory). Diagnose to root cause FIRST, fix
  minimally, and add the strongest cheap regression guard available (a gpu-labeled ctest
  pinning the two samplers' filter enums and descriptor wiring if testable, else a
  model-level test that the selection propagates). Verify the WEB toggle actually works
  too (CSS pixelated↔auto) and state the evidence.

## Gates

Battery unchanged (web tsc/vitest/lint/goldens/modules/manifest; native ninja + ctest -E
gpu locally, full gpu battery in the release lane). D-V4-1's regen must leave every
fixture WITHOUT contactSources byte-untouched, and the review verifies the peak/average
pair against the 118.7 °C screenshot scenario shape (`\text{peak} \geq \text{average}` on every source).
D-V4-7: additionally, a headless native proof on the triggering rig at a finer voxel
(0.5 mm, caps raised) — the old 600k refusal must be reproduced-then-lifted.
D-V4-8: the gate re-runs the triggering rig's solve-for headlessly — the allowable power
must come out CHF-bounded (a small fraction of 7,983 W) with bindingConstraint 'chf'.

## Revision notes

- **2026-07-18 — D-V4-2 amendment (user decision): the cap override's REACH is
  native-gated; the ENGINE stays identical.** `PlateSimInput.maxTotalCells` behaves
  identically in both engines (absent ⇒ 2.5M byte-identical, including the GRID_TOO_LARGE
  refusal text; any explicit value honored the same). Both engines refuse a cap above the
  STRUCTURAL ceiling identically — `MAX_STRUCTURAL_CELLS` = `2^{31} - 1` (the linear cell index
  `i + nx \cdot (j + ny \cdot k)` must fit a signed 32-bit int: the web `fdm.ts` Int32Array workspaces
  and the native int index paths) — with `GRID_CAP_UNSUPPORTED` (registered both engines),
  pinned by a test in each engine (`voxelize.test.ts` / `voxelize_test.cpp`). The UI FIELD
  CLAMPS DIVERGE — **recorded, accepted: the repo's first same-field-different-clamp
  deviation** — web clamps user input at **8,000,000** cells (`WEB_MAX_TOTAL_CELLS_CLAMP`,
  single-threaded WASM32 worker: ~64 B/cell working set, multi-minute solves + tab-memory
  risk near the ceiling), native clamps only at the structural ceiling (helper shows the
  live ~64 B/cell memory estimate + a GPU-backend note so the user self-governs). A design
  file carrying `maxTotalCells` above the web clamp still LOADS and RUNS on web (the store
  sanitizer preserves the value; no engine divergence), and the web panel shows a caution
  line when the active cap exceeds the web ceiling. **String-parity:** the two shared
  literals ("Grid cell cap", "Solver working set is about 64 B per cell.") are
  manifest-pinned both engines; the divergent clamp values, the composed live memory
  estimate, and the one-sided caution/GPU sentences ride the composed-with-variable /
  one-sided exemption and are NOT in the shared pinned set.
- **2026-07-18 — D-V4-1 affine-exactness finding + fix (recorded, accepted).** The plan's
  argument that the E0 closed-form affine path stays exact under the peak objective holds
  EXACTLY only when the designated source is the SOLE heat entering the plate at P = 0 (no
  other powered source, no ambient gradient): then the P = 0 field is uniformly the coolant
  temperature, the argmax cell is P-invariant, and `junctionTempPeak(P)` is affine. With
  MULTIPLE powered sources (or an ambient gradient) the intercept field is non-uniform,
  `TbasePeak(P) = max_c[a_c + s_c·P]` is convex piecewise-linear, the argmax can switch, and
  the two-probe secant is inexact — conservative on interpolation but **UNSAFE on
  extrapolation** (a converged solve reports the die at the limit while the true peak
  overshoots). Empirically: the flagship multi-source `plate-e0-solvefor-a100` came out 0.50 K
  conservative, and a multi-source **meshed** die (the `ihsAppPath` app-path test) overshot
  its 360 K limit by **7.3 K** — a real correctness regression, since an over-limit
  "converged" solve is exactly the D-V4-1 bug in miniature. The NOTE the brief asked for
  ("what the verification tolerance would catch if the argument were wrong") is: the argument
  is wrong for multi-source/ambient, and it is caught here. **Fix:** the STATIC `affine`
  classification (`index.ts` / `simulate.cpp`) now additionally requires no other powered
  source AND no ambient gradient; every other pure-E0 solve-for takes the EXACT bisection
  (which converges the peak to the limit regardless of convexity). Static, input-determined,
  identical both engines — no runtime tolerance boundary that could classify differently
  across engines and break the ±2-solve gate; "Bisection modes unchanged" holds (bisection
  itself is untouched; only which inputs route to it widened). `plate-e0-solvefor-a100`
  regenerated as `method: "bisection"` and is now EXACT (peak 274.998 vs the 275 K limit,
  −0.0015 K, at 216 W vs the affine 211 W). The single-source affine path (the solveFor unit
  tests) is unchanged (`method: "affine"`, 3 solves).
- **2026-07-18 — v0.4 gate adversarial review disposition (2-lens, range e174c21..66b4cbd).**
  Lens 1 (physics + solve-for correctness + determinism): FAIL-WITH-FINDINGS —
  BLOCKER 0 | MAJOR 1 | MINOR 0 | NOTE 1. Lens 2 (cross-engine parity + contracts +
  integration): PASS — BLOCKER 0 | MAJOR 0 | MINOR 1 | NOTE 2, with an independent FIX-NOW
  concurrence on the same residual. Findings and dispositions:
  - **Lens-1 MAJOR-1 (+ lens-2 residual concurrence) — FIXED NOW.** The Lane-A "recorded
    residual" (an R″-absent, non-meshed, non-TEC designated solve-for source constrained the
    MEAN base temperature under the "Max junction temperature" label — the D-V4-1 bug class
    surviving in the bare-base corner, fully UI-reachable) is closed: the measureJunction
    fallback tail is PEAK-anchored in both engines (max-over-finite, −Infinity seed,
    n === 0 ⇒ NaN — the finalizeResult TbasePeak seam), `src/engine/plate/index.ts` /
    `native/libs/plate/src/simulate.cpp`. Zero golden impact — both lenses independently
    PROVED both solve-for goldens designate contactResistance-bearing dies (GPU die R″=20 /
    die R″=25), so neither exercises the fallback and no forward-only golden calls
    measureJunction; verified post-fix: goldens:check 32/32 with `git status validation/`
    EMPTY. Affine compatibility per lens 1: a bare SINGLE source keeps the uniform-P=0
    shared-intercept proof (peak affine-exact, `method:"affine"` unchanged); multi-source
    bare inputs already bisect via otherPoweredSource — no classifier change. Tests: the
    R″-absent solveFor test flipped from mean to peak assertions (web + native twin) and a
    bare-die peak-vs-mean witness added per engine (achieved peak == limit bit-equal to the
    f32-field walk; mean strictly below).
  - **Lens-2 MINOR-1 — FIXED.** `native/libs/core/src/design_file.cpp` maxTotalCells read:
    the raw `static_cast<int64_t>` of a double above INT64_MAX was UB (x86-64: INT64_MIN ⇒ a
    negative cap that skipped the structural gate and refused GRID_TOO_LARGE, diverging from
    the web's GRID_CAP_UNSUPPORTED). Now SATURATES: any value above the structural ceiling
    lands at ceiling + 1, refusing with GRID_CAP_UNSUPPORTED identically to web. The ceiling
    constant is duplicated in cryo_core (layering forbids including cryo_plate); the
    app_state_test 1e19 case pins the saturated value > cryo::plate::MAX_STRUCTURAL_CELLS as
    the functional tie.
  - **Lens-2 NOTE-1 — FIXED.** Native reader sanitizer bounds now pinned, mirroring the web
    designFile.test.ts: 1234567.9 → 1234567 (floor); 0 / −5 / 0.5 / "x" → absent (and clear a
    stale override); 1e19 → saturated (the MINOR-1 case). `app_state_test.cpp` D-V4-2 block;
    `app_app_state_test` links cryo_plate for the constant pin (the app_loadmap_test
    precedent).
  - **Lens-1 NOTE-1 — FIXED.** The Grid-cell-cap helper copy now discloses that the separate
    MAX_SOLID_CELLS = 600,000 solid-cell solve limit still applies (raising the cap enlarges
    only the total/bounding-box budget; TOO_MANY_SOLID_CELLS still gates the solve). Shared
    fact ⇒ SHARED manifest-pinned literal ("Raising the cap does not lift the separate
    600,000 solid-cell solve limit.") byte-verbatim in ControlsPanel.tsx /
    controls_panel.cpp + bathStringParity.json.
  - **Lens-2 NOTE-2 — ACCEPTED BY-DESIGN (recorded; magnitude corrected 2026-07-24).** The
    native 3D-hover DDA pick and the depth-sorted splat draw can disagree, while the web
    raycasts the same InstancedMesh it renders. This is the architectural web/native split
    the plan chose and no fix is required — but the original "one voxel ... cosmetic,
    sub-pixel" quantification was WRONG and is corrected here. At silhouette edges the
    disagreement is indeed about a voxel. **Under a z-cutoff it is not.** `pickVoxelRay`
    (`native/apps/cryostudio/render3d.cpp:302-309`) gates only on `k < layers` and `solid != 0`
    — no surface test, per the contract comment at `render3d.hpp:75-84` — whereas
    `renderSurface3D` implements the cutoff by TRUNCATING the UNCUT solid's surface-voxel list
    (`render3d.cpp:345-349`, `sv.indices.resize(cumByLayer[layers])`, over the full-solid
    surface predicate at `native/libs/plate/src/viz.cpp:38-41`). The newly exposed cut face is
    therefore never drawn, so the native pick can land on an INTERIOR cell for which the
    renderer paints zero pixels, and the z-index gap is bounded by **nz−2, not 1**: on a
    60×60×8 mm plate at 1 mm voxels with `layers = 7`, native reads the cell at `z \approx 6.5\ \text{mm}`
    where the web reads `z \approx 0.5\ \text{mm}` (the bottom-face voxel, the topmost cell still rendered in
    that column). It covers every interior column of the cut face, not just a silhouette
    fringe — a whole-face readout divergence, not a sub-pixel one. Disposition unchanged:
    accepted by-design.
- **2026-07-18 — D-V4-7 combined-lens adversarial review disposition (range 27d79af..bba4940).**
  Verdict: PASS — BLOCKER 0 | MAJOR 0 | MINOR 1 | NOTE 4. Findings and dispositions:
  - **MINOR-1 — FIXED in remediation.** `gridCellCapNote`'s solid-cap advisory branch was
    hardcoded to the default 600k in BOTH engines (identically — no cross-engine divergence),
    decoupling the voxel-size hint from the D-V4-7 override in both directions (over-warn on a
    raised cap along the feature's flagship path; silent under-warn on a lowered one). Fixed:
    a third `solidCap` parameter in both engines (`platePanelModel.ts` /
    `plate_panel_model.{hpp,cpp}` — the native default-resolving overload idiom preserved), the
    two call sites thread the ACTIVE solid cap, and the pinned tests gained raised-cap
    (no over-warn), lowered-cap (fires below 600k), and total-breach-wins assertions each side.
    Strings unchanged ⇒ no manifest edit.
  - **NOTE-1 — FIXED.** The genuinely-shared hint "Solid cells are the linear solver's
    unknowns." is now manifest-pinned (the D-V4-2 both-shared-literals standard); the web JSX
    carries it as a JS string literal so the apostrophe byte matches the native twin.
  - **NOTE-2 — FIXED.** The native reader-bounds bad-value lists (D-V4-7 AND the pre-existing
    D-V4-2 block, which had the same asymmetry) gained the JSON-`null` case the web twin always
    had; `isFinite`'s `is_number()` guard rejects it to absent by construction.
  - **NOTE-3 — CLOSED (gate proof executed by the orchestrator).** The headless native
    reproduce-then-lift proof on the triggering rig at 0.5 mm: with grid-only caps raised the
    old TOO_MANY_SOLID_CELLS refusal was reproduced; with `maxSolidCells` 2,000,000 the solve
    completed — ok=1, grid 132×132×162 = 2.82M total / 1,541,060 solid, 179 iters, die
    junction −52.48 °C peak / −54.52 °C average.
  - **NOTE-4 — ACCEPTED BY-DESIGN (recorded).** `WEB_MAX_SOLID_CELLS_CLAMP` (2,000,000) sits
    BELOW the plan's stated triggering size (~2–3M solid at 0.34 mm): intentional. The web
    FIELD cannot enter the flagship value directly, but a design file carrying it (authored on
    native or by hand) still LOADS and RUNS on web — the sanitizer preserves the value and the
    panel shows the over-ceiling caution (pinned by designFile.test.ts, 5,000,000 preserved).
    Sub-0.5 mm work on the triggering rig is native territory per the recorded clamp-split
    decision (single-threaded WASM32 worker latency); no engine divergence.
- **2026-07-18 — 0.4.2 combined-lens adversarial review disposition (range 54b4b3e..bf1239f).**
  Verdict: FAIL-WITH-FINDINGS — BLOCKER 0 | MAJOR 1 | MINOR 1 | NOTE 3. The D-V4-8
  physics/determinism core and the D-V4-9 fix were cleared as sound and parity-clean; findings
  and dispositions:
  - **MAJOR-1 — FIXED IN REMEDIATION.** The D-V4-8 From-cycle plate-local advisory was DEAD CODE
    in both engines: it gated on `provenance.channelCycleContext`, which is populated ONLY for an
    E1 channels-from-cycle run, while `bindingConstraint` exists ONLY for pool modes — mutually
    exclusive, so the advisory could never render, including on the flagship flooded-from-cycle
    cascade rig. Fixed with a REAL pool-source signal:
    `PlateResultPresentationProvenance.poolFromCycle`, set by the run path itself (web
    plateSlice.ts runPlate / native app_state.cpp beginRunPlate) as
    `wettedMode === floodedPool ∧ channels.source === fromCycle ∧ input.flooded present` (the
    flooded spec's fromCycle branch resolves only off a solved loop, so flooded-present ⇔ the
    loop resolved); the advisory now gates on `bindingConstraint present ∧ poolFromCycle`.
    Recorded, accepted (deviation from the review's literal "floodedPool or bath" condition):
    BATH is deliberately EXCLUDED — a bath's pool state (bathPressure/bathTemp UI keys) never
    comes from the cycle, and channels.source DEFAULTS to fromCycle, so including bath would
    false-fire the plate-local advisory on virtually every bath run; the exclusion is pinned by
    a dedicated bath test each side. **The false-green-test lesson, called out explicitly: the
    original unit tests HAND-INJECTED channelCycleContext together with bindingConstraint — a
    combination the store/app-state can never emit — so they passed over a dead gate. Provenance
    in presentation tests must be built the way the REAL run path builds it.** The replacement
    tests do exactly that: plateSlice.test.ts drives runPlate for a flooded-from-cycle store
    state and asserts the advisory string RENDERS through the store-built provenance (plus
    manual-source and bath negatives); native mirrors with beginRunPlate→finishRunPlate
    provenance pins (app_state_test.cpp) and an end-to-end
    beginRunPlate→finishRunPlate→presentPlateResults advisory assertion
    (results_panel_model_test.cpp), which also pins that a channels-only context does NOT
    trigger the pool advisory.
  - **MINOR-1 + NOTE-1 — FIXED TOGETHER IN REMEDIATION.** The D-V4-9 regression test guarded a
    fresh selector (`viewportImageSampler`) that the original no-op never involved, leaving the
    fix's actual mechanism (sampler descriptor + AddCallback/ResetRenderState wiring) uncovered;
    AND the hand-rolled set-1 NEAREST descriptor (~50 lines of layout/pool/set/lifetime in
    field_texture.cpp) duplicated a backend built-in. ADOPTED the built-in: the viewport now
    emits `ImGui::GetPlatformIO().DrawCallback_SetSamplerNearest` (registered by the vendored
    backend at init, binding the backend's own SamplerNearestDS) around the point-sampled image
    via the extracted `drawImageWithSampler` (viewport_image_draw.{hpp,cpp}); the custom
    descriptor machinery, the custom bindNearestSamplerCallback, AND FieldTexture's now-dead
    per-texture sampler are deleted (AddTexture ignores samplers — 2-arg form). Mechanism guard:
    `cryostudio::viewport_image_draw` probes a REAL context-free ImDrawList and pins the
    AddCallback(SetSamplerNearest, null-data) → image → AddCallback(ResetRenderState) pair,
    its ordering, and the Linear / callback-unavailable no-callback paths. The pure
    viewportImageSampler selector + its test are KEPT (useful, not sufficient). The review's
    optional gpu-labeled pin of platform_io.DrawCallback_SetSamplerNearest after backend init is
    SKIPPED — not cheap: no headless harness initializes the ImGui Vulkan backend (every app
    ctest early-returns before the window exists); recorded here instead.
  - **NOTE-2 — ACCEPTED (recorded).** classify()'s strict `Tj > Tlimit` tie-break vs the
    bracketing's strict `Tj < Tlimit`: at the measure-zero FP point Tj == Tlimit ∧ !over the
    binding labels as the pool kind rather than 'junction'. Harmless (achievedJunctionTemp is
    honest either way), essentially unreachable, and the strict/non-strict asymmetry predates
    D-V4-8.
  - **NOTE-3 — ACCEPTED (recorded).** On the unreachable-limit path with σ unavailable, finish()
    can push both SOLVEFOR_BURNOUT_UNBOUNDED and SOLVEFOR_LIMIT_UNREACHABLE (allowable 0 W).
    Slightly noisy, not wrong; code multiset stays parity-matched; no golden hits it.
