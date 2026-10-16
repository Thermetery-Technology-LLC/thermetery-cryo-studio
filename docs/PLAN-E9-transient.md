# Cryo Studio — E9 Kickoff: Transient thermal (α plate transient → γ loop dynamics)

> **Historical scope note.** Exclusions and deferrals below describe this plan at adoption,
> not the current roadmap. See [Scope status](SCOPE-STATUS.md) for their present disposition.
> **Repealed 2026-08-04.** Cross-engine mirror and parity decisions below — web-first
> physics, 1:1 transliteration into `native/libs/`, byte-verbatim UI twins, twin commits, and
> any requirement that one engine or one machine reproduce another's bytes — were
> permanently REPEALED and survive here only as the record of what was decided at adoption
> time; see `CLAUDE.md` § "Open core / closed native" and `docs/PLAN-v2.md` Amendment
> 2026-08-04.

Status: CLOSED — adopted 2026-07-22 and shipped across the 0.7.x line. This document
transcribes the user-approved E9 design (Opus design agent, 2026-07-22, verified file:line
anchors) into decisions of record `D-E9-1..13`. The five open decisions the design left for
kickoff are RESOLVED here (D-E9-7..11), each with the inspection evidence that decided it.
E9 ships AFTER v0.5/v0.6; the β stage reuses the v0.6 stage-1 loop-capacity machinery
(`docs/PLAN-v0.6-two-stage.md`, deferred item "E9 uses stage-1 `x` for its β stage").

## Context (why, condensed)

The XOC question the steady engine cannot answer is a duration question: "does 2 kW for 30 s
hold temp?" Stage α answers exactly that — a single forward backward-Euler march of the
existing plate FDM with a lumped thermal mass — and defers everything with loop dynamics in it.
Full-loop-dynamics ambition is staged α/β/γ (D-E9-1) so each stage lands with its own gates.

Verified foundation (design anchors, re-verified in this worktree at kickoff):

- Steady assembly: `diag[m] = G·deg + ΣhA`, `b[m] = ΣhAT` at `src/engine/plate/fdm.ts:201-202`
  and the native twin `native/libs/conduction/src/assemble.cpp:165-166`.
- `GpuBackend::solve()` (`native/libs/conduction/src/vk/cg_gpu.cpp:143-145`) calls the SHARED
  `assemble()` before dispatching the device PCG — a mass term added inside `assemble()` makes
  CPU AND GPU transient-capable with ZERO kernel/shader change. This decides the module
  boundary (D-E9-2). The CPU path is the same shape (`solve.cpp:24-28`: assemble →
  solveAssembled).
- `initialT` warm start (`conduction.hpp:69-71`, `fdm.ts:57-64`) is the natural `T^n` feed for a
  per-step warm start; the mass term additionally improves conditioning (diag grows).
- `PlateMaterial` is `{name, k}` only (web `types.ts:509-512`, native `types.hpp:519-522`);
  presets `src/domain/plate/materialPresets.ts:6-9` (Copper k=390, Aluminum 6061 k=167). No
  solid ρ/cp exists anywhere in the repo before E9.
- Web design file: per-source `load` fields round-trip RAW (`sanitizeLoadMap` spreads
  `{...source}`, `src/store/designValidation.ts:66,75`; the serializer writes `load` raw,
  `designFile.ts:538`) → the native-only `HeatSourceRect.powerProfile?` needs NO web change.
  But the plate SECTION is allow-listed on both ends (`serializeDesignFile`
  `designFile.ts:528-550`; `sanitizePersistedPlate` `designValidation.ts:82-156`): a
  plate-level `transient` block would be dropped, and material `density`/`cp` are rebuilt away
  as `{name, k}` (`designValidation.ts:87-100`) → two minimal web changes (D-E9-6/D-E9-7).

## Decisions of record (adopted 2026-07-22)

- **D-E9-1 Staged scope.** α = plate transient (frozen pool, full profile vocabulary,
  chart/scrub/keyframes) — delivers the XOC answer. β = dynamic pool inventory/boil-off +
  quasi-static cycle re-solves along the trajectory (reuses the v0.5 coupled module + v0.6
  stage-1 capacity). γ = reduced-order refrigerant-side dynamics (compressor pulldown, HX metal
  masses, moving-boundary/lumped two-phase inventory) + film-boiling regime switch, behind an
  EXPERIMENTAL flag (E7ζ precedent). Full stage gates in §Stages below.

- **D-E9-2 Module boundary: mirrored primitive + native-only capability module.**
  (A) MIRRORED PRIMITIVE (twin, web-first, Lane A): `ConductionProblem` gains transient fields
  (D-E9-3) and `PlateMaterial` gains optional `density`/`cp` (D-E9-6). The web engine CAN run
  one BE step — that is exactly what the module-parity golden gates (D-E9-13). No web
  orchestration, UI, or persistence of transient config beyond preserve-but-ignore (D-E9-7).
  (B) NATIVE-ONLY capability module (Vulkan-backend precedent — NEW files only, no
  mirrored-file edits): `native/libs/plate/src/transient.cpp` +
  `include/cryo/plate/transient.hpp`; shared per-solve prep factored into an INTERNAL
  `simulate_prep.hpp` (D-E9-8). Orchestration/UI/CLI are native-only new files with their own
  view-model/state slice (NOT `plate_panel_model`/`results_panel_model` mirrors).
  Rationale: the GPU zero-shader-change fact (Context) plus the two-engine cost of mirroring an
  orchestrator the web has no UI for. The native-only drift risk is carried by the primitive
  parity golden + analytic pins + steady tie-back (Risks #5).

- **D-E9-3 The mass-term primitive (the α twin, spec of record).**
  `ConductionProblem` gains `rhoCp` (volumetric heat capacity ρ·cp, J/(m³·K)), `dt` (step
  seconds), `prevT` (full-grid `T^n`, length nx·ny·nz, indexed like `initialT`). Web: optional
  (`rhoCp?`/`dt?`/`prevT?`); native: value fields with absent-equivalent defaults
  (`0.0`/`0.0`/empty vector) appended AFTER `initialT` (arity stability).
  - ACTIVE iff `rhoCp > 0 && dt > 0 && prevT` non-empty. When active, assembly adds the lumped
    -mass backward-Euler term with the mass coefficient computed ONCE as a local:
    `mC = (rhoCp * dx * dx * dx) / dt`, then per active cell `diag[m] += mC;
    b[m] += mC * prevT[idx]` (`idx` = full-grid index, `m` = active index). The EXPRESSIONS are
    written character-identically in both engines (same operation order, same factoring —
    exact-FP-parity rule).
  - ABSENT ⇒ NOT ONE BYTE of change: the guard SKIPS the term entirely (never adds `0.0`), and
    the existing steady expressions are not refactored at all. SPD structure and Jacobi-PCG are
    untouched (diag strictly grows ⇒ still SPD; the preconditioner reads the same diag).
  - `prevT` precondition: finite on every active cell (a previous solve's `T` qualifies — NaN
    lives only on voids/excluded cells, which are never active under unchanged geometry). No
    per-cell finite guard is added (it would be new arithmetic on the steady path's twin shape);
    a violated precondition surfaces loudly through the goldens' non-finite scalar rejection.
  - Recorded, accepted (α limitations): (1) a transient problem still REQUIRES ≥ 1 Robin face —
    the mass term would regularize a pure-Neumann system, but the steady early-out guards
    (`fdm.ts:95`, `assemble.cpp:51`) are deliberately untouched for byte-identity; (2) no-Robin
    solid components are still EXCLUDED from the solve even though they could physically evolve
    under mass + load — same reason. Both are physically irrelevant for α rigs (every cooled
    plate has wetted faces) and are candidates only for a post-α revisit with its own version
    bump.
  - 2026-08-15: `prevT`/`initialT`/`solid` became shared immutable buffers (native ownership
    only — the ACTIVE guard, the expressions and every byte are unchanged; absent is now null
    OR pointer-to-empty). See `docs/PLAN-v2.md` Amendment 2026-08-15.

- **D-E9-4 Integrator: backward Euler for α.** L-stable — no ringing on XOC step profiles.
  TR-BDF2 is the staged accuracy upgrade behind the SAME assembler seam (the mass-coefficient
  term generalizes; nothing in the primitive presumes first order). Crank-Nicolson REJECTED
  (rings on stiff steps).

- **D-E9-5 Time schedule: a pure function of TransientSpec.** PWL profile breakpoints are
  forced nodes; each segment subdivides into `ceil(segLen/dtMax)` EQUAL substeps (+ optional
  geometric refinement after breakpoints). Step times are `t = segStart + i·segDt` — clock-free,
  byte-reproducible, no accumulation drift. Caps: `maxSteps` plus a `maxStepCellProduct`
  structural ceiling (override precedent D-V4-2/D-V4-7). CHF mid-transient is a per-step
  DIAGNOSTIC (`chfRatio(t)` + `timeToCHF` readout); regime switch is γ; clamp-h exists only as
  an off-by-default conservative toggle. TEC-transient is deferred past α (nests in a per-step
  Picard later; TecFold precedent). Profile vocabulary: presets (constant / step / PL1-PL2-τ /
  pulse train) + CSV import that COMPILES DOWN to per-source PWL (parse → deterministic
  canonical resample onto the schedule → persist the RESAMPLED PWL; the raw CSV is never
  persisted; locale-guarded float parse).

- **D-E9-6 PlateMaterial gains optional `density` (kg/m³) and `cp` (J/(kg·K)), both engines.**
  `ρcp = density · cp` at the seam that builds the ConductionProblem (Lane B); a material
  without both is not transient-capable (the orchestrator refuses with its own warning code —
  Lane B — never silently defaults). Copper/Aluminum presets gain 300 K reference values backed
  by a provenance manifest `src/domain/plate/plateMaterials.parity.json` in the
  `contactMaterials.parity.json` pattern (sourceUrl/datasheetTitle/retrievedAt/license/
  confidence per entry, machine-gated in BOTH engines — web deep-equal test, native manifest
  ctest via env path). HONESTY CAVEAT (design risk #1, recorded in the manifest itself): the cp
  values are 300 K constants; cp(Cu) at 80 K is roughly HALF the 300 K value, so constant-cp
  misestimates the very time constants deep-cryo XOC cares about. cp(T) property tables are the
  scoped follow-up; until then results at deep-cryo pool temperatures OVERSTATE thermal mass, so
  the modeled rise is SLOWER than reality: heat-up transients are OPTIMISTIC (real Tj rises
  faster; timeToLimit reads LATE — an upper bound, NOT conservative) and cool-down readings are
  the conservative side. time-above-limit is PHASE-DEPENDENT (delta-review NEW-2): for a
  monotone heat-up truncated by the horizon, timeAbove = duration − timeToLimit, so the late
  modeled crossing UNDER-reads it (optimistic); it is conservative only when the above-limit
  episode ends by cool-down inside the run. Web parse: the
  `sanitizePersistedPlate` material branch adopts finite `density`/`cp` (absent/null ⇒ absent —
  the native `readOpt` spelling; present-malformed rejects the material patch, mirroring the
  native `from_json` throw). Native: `PlateMaterial` adapters gain `writeOpt`/`readOpt` for
  both keys; the hand-rolled writer `plateSectionToOjson` (`app_state.cpp`) emits them
  present-IFF-set right after `k` (same key order as the web serializer's insertion order).
  Store DEFAULTS stay `{name:"Copper", k:390}` in BOTH engines (no density/cp) — only an
  explicit preset PICK (`plateMaterialForKind`) carries the new fields, so new-design documents
  are byte-identical to pre-E9 until the user touches the material control.

  *Qualification 2026-08-14 (native, commit 5f76643 — accepted deviation of record).* The
  store/document rule above STANDS and stays gated; what changed is the transient SEAM. The
  rule's UX consequence was a user-reported MAJOR: a fresh app, a loaded design, and a design
  preset all hold a preset REFERENCE (`{name:"Copper", k:390}`, no density/cp), so "Run
  transient march" stayed greyed until a `Custom… → Copper` combo round-trip — the only path
  through `plateMaterialForKind`. Resolution now happens AT USE (the `effectiveTcoolant`
  idiom — derived, displayed, never serialized): `cryo::app::materialWithPresetThermalMass`
  (native/libs/app/ plate_material.{hpp,cpp}) resolves a material that (a) identifies as a
  preset via `plateMaterialKind` (name AND k) and (b) carries NEITHER field to that preset's
  300 K catalog density/cp, applied at both march seams (`window_app.cpp` submit lambda,
  `transient_cli.cpp` — the `lowerTransientSpec` two-seams-cannot-drift discipline) and in the
  run-gate predicate `materialTransientCapable` (`transient_panel.cpp`). This is NOT the
  "never silently defaults" this decision forbids: a non-preset material (`{"Weirdium",
  k:390}`) is returned verbatim and still refuses with `TRANSIENT_MATERIAL_INCAPABLE`, and a
  HALF-set material (exactly one of density/cp) is likewise untouched — one deliberate user
  value is never paired with a catalog value behind the user's back. Enriching the store or
  `AppState::plateInput()` instead was REJECTED because two byte gates pin the reference
  semantics: `cryostudio::plate_e2e_import --check-input-vs-lower` byte-compares the
  app-derived `PlateSimInput` against `cryo::plate::lowerDesign`'s (whose fixture
  `validation/designs/cpu-evap-import.design.json` carries exactly `{name:"Copper", k:390}`,
  and `lowerDesign` lives in the solver lane with no catalog knowledge), and
  `app_state_test`'s workshop gate asserts an unedited load of `segmented-suction-v4.json`
  re-serializes byte-equal. Steady solves are unaffected (density/cp are read only at the
  Lane-B mass-term seam; pinned by test — a bare preset design marches byte-identically to
  one carrying explicit values). UI: density/cp render pre-filled read-only under a preset,
  editable under Custom with carry-over (the k-field pattern).

- **D-E9-7 Design-file round-trip strictness — RESOLVED: content-preserving at the plate
  section, opaque `transientRaw` re-emitted at the native writer's key position; whole-file
  byte parity is NOT the contract.** Inspection of record (this kickoff):
  - `native/apps/cryostudio/save_roundtrip_cli.cpp` enforces SCALAR preservation only: reopen
    of both the doc-preserving save and the fresh-build save must reproduce `material.k`,
    `hCoolant`, `tcoolantManual`, `voxelSize`, the source count, and `sources[0].power`
    (`scalarsMatch`, lines 33-41). It never byte-compares the file.
  - `native/tests/design_roundtrip_test.cpp` enforces byte-IDEMPOTENCY of the NATIVE
    open→save→open→save (same text twice) plus preservation of untouched subtrees through a
    load-patch-save — the native `DesignFile` is document-preserving, so a native-authored
    `plate.transient` block survives native round-trips automatically, no new native mechanism
    needed for PRESERVATION (the native reader/writer for the block itself is Lane C).
  - No harness anywhere demands that a WEB save byte-reproduce a NATIVE save (the two writers
    already differ in indentation policy and key coverage); inventing that contract now would
    gate E9 on a pre-existing non-goal.
  Therefore the web change is minimal preserve-but-ignore: `ParsedPlateSection` carries an
  OPAQUE `transientRaw` (the unmodified JSON subtree of `plate.transient`), and
  `serializeDesignFile` re-emits it at the SAME key position the native writer uses (beside
  `ihsBlock`, before the cap overrides) so a native → web → native trip is content-preserving
  and key-order-stable; the web engine NEVER interprets it. Absent ⇒ absent (pre-E9 web saves
  byte-identical). Material `density`/`cp` are NOT opaque — they are modeled fields (D-E9-6).
  Implementation: Lane A does the material branch; Lane C does `transientRaw` + the native
  transient block R/W.

- **D-E9-8 `simulate_prep.hpp` as an INTERNAL header — ADOPT.** The shared per-solve prep
  (voxelize/faces/loads/spec assembly reused by `simulate.cpp` and `transient.cpp`) is factored
  into `native/libs/plate/src/simulate_prep.hpp`, `src/`-private, NOT a public `PreparedPlate`
  type in `include/cryo/plate/`. Rationale: (1) the forward fast path must stay byte-identical —
  an internal refactor is provable by the existing goldens, while a public type invites callers
  and freezes a contract mid-epic; (2) the public surface of libs/plate is mirrored conceptually
  by the web engine, and the web has NO twin for a prepared-plate object (the web orchestration
  doesn't exist) — publishing it would violate the module boundary D-E9-2 draws; (3) narrower
  surface = cheaper γ-stage churn. If β/γ needs cross-lib access it gets its own decision.

- **D-E9-9 α pool posture: FROZEN — ADOPT.** The α transient marches the PLATE against the
  pool/coolant state captured at t=0 (exactly the steady solver's boundary condition,
  time-invariant). Rationale: it is the honest α scope cut — pool inventory/boil-off dynamics
  are β's whole point, and a half-dynamic pool (e.g., level fixed, Tsat drifting) would be a
  fiction with no validation anchor. The α UI copy must say the pool is frozen (Lane D). The
  quasi-static consistency gate in β (constant power → α steady limit) is what retires the
  posture.

- **D-E9-10 IHS inherits plate ρcp unless given its own — ADOPT.** The E8 meshed-IHS slab
  already inherits the plate's k (D-E8-1: single-material FDM, Cu-on-Cu exact); the transient
  primitive is single-`rhoCp` for the same reason (one scalar in the ConductionProblem). An
  IHS-specific ρcp would require per-cell mass — a multi-material extension the α mesh cannot
  express. Rationale: self-consistent with D-E8-1 (same-material slab means same ρ·cp is
  EXACT for the shipped Cu-on-Cu case, not an approximation); "unless given its own" is
  recorded as the future extension point (per-cell rhoCp array behind the same guard —
  additive), NOT implemented in α.

- **D-E9-11 `E9_ENGINE_VERSION` — ADOPT.** Constant `E9_ENGINE_VERSION = 'e9-0.1.0'`. Web home:
  `src/engine/plate/transient/version.ts` (a version-only module, the `bath`/`tec`/`ihs`
  `version.ts` house pattern — no web orchestration code lives beside it). Native twin:
  `cryo::plate::E9_ENGINE_VERSION` in `native/libs/plate/include/cryo/plate/transient.hpp`.
  Stamped by the additive `plate-e9-*` golden family (cryoparity dispatches by caseId prefix)
  and carried in TransientResult provenance; bump+regenerate semantics identical to
  `E1_ENGINE_VERSION`/`COUPLED_ENGINE_VERSION`. Lane C implements the golden family and the
  constant; Lane A only RECORDS the name here so the module-parity golden (which rides the
  existing `e1` engine block of the modules suite) does not collide with it.

- **D-E9-12 Orchestration (native-only, Lanes B/C/D — condensed for the record).**
  Data model: `PowerProfile { pts: Breakpoint[] } ({t, powerW})` riding `HeatSourceRect`
  (round-trips free on web per Context); `TransientSpec { durationS, step{dtMaxS,
  refineAfterBreakpoint?, maxSteps}, frames{budgetBytes, keyframeStride, keepPeak},
  junctionLimitK? }`; `TransientResult { timeS[], Series TjBySource/Tmax/TbaseAvg/energyLedger/
  residual/chfRatio, peakTjK, timeToLimitS?, timeAboveLimitS?, timeToCHFS?, frames:
  Keyframe[], lastStep: PlateSimResult }`. Persistence: native writes the `transient` block
  beside `ihsBlock` (`app_state.cpp loadMapToOjson` ~:216-229 neighborhood; `design_file.cpp`
  ~:325); web preserve-but-ignore per D-E9-7. Threading: a NEW SolverThread transient mailbox
  (`submitTransient`/`takeTransientResult`, coalescing) + a NEW atomic `cancelRequested_`
  polled BETWEEN steps (no mid-solve cancel exists today; a running per-step solve completes);
  on cancel publish the partial TransientResult. Per-step `publishProgress(stepIndex/totalSteps,
  "t = … s")`. Memory: scalar series always; full fields decimated into a keyframe ring under a
  byte budget (default ~512 MB → ~200 frames @600k cells), ALWAYS keeping breakpoint steps +
  the peak-Tj step; scrubbed non-keyframes re-marched on demand from the nearest earlier
  keyframe (a deterministic pure function of (spec, k)); GPU device-resident `lastField` for
  zero-copy viz. UI (native-only new files): `profile_editor.cpp`, `transient_panel.cpp`,
  `tj_chart.cpp` (adapts the ph_diagram polyline pattern; junction-limit rule), time scrubber
  into the existing field-agnostic viz, transient results section (peak Tj, time-to-limit,
  time-above-limit, timeToCHF). The solve-for analog (power-vs-duration envelope) is STAGED
  LATER; the XOC answer is a single forward march.

- **D-E9-13 Validation plan (no web goldens for orchestration).**
  1. Module-parity golden (Lane A, gates the twin): ONE backward-Euler step on a small grid —
     web `solveConduction` with `{rhoCp, dt, prevT}` — committed as a new `fdm` module in the
     modules suite (`validation/golden/modules/fdm/`), byte-gated on win32/node24 like every
     module fixture; the native consumer ctest re-runs the case from the fixture inputs and
     tolerance-gates (D-N7) at ≤ 1e-9 K with bit-exact self-determinism. Suite count 55 → 56.
  2. Analytic ctests (native, label plate): lumped-capacitance exponential decay
     (`\tau = \rho cp V/hA`), 1-D semi-infinite slab erfc, per-step energy ledger
     (`\int q_{in} - \int q_{out} = \Sigma \rho cp V \cdot \Delta T` — the transient analog of
     `energyBalance.relError`), and the steady-limit tie-back (constant profile to large t →
     the EXISTING steady golden).
  3. CLI `--run-transient`/`--dump-transient-json`: canonical dump of scalar series + probe
     cells + per-frame hashes; byte-replay across runs AND thread counts (D-N5); CPU-vs-GPU
     tolerance comparison (NATIVE_GATES precedent).
  4. Golden family `plate-e9-*` (cryoparity dispatch), additive-only, stamped
     `E9_ENGINE_VERSION` (D-E9-11).
  Lane A additionally lands unit tests both engines: single-cell BE step vs the closed form
  derived from the assembly (`T^1 = (\Sigma hA \cdot Tf + Q + mC \cdot T^0) / (\Sigma hA + mC)` —
  for one cell `deg = 0` so no G term), absent-fields BIT-identity (steady problem with and
  without defaulted
  transient fields), and material density/cp parse + design-file round-trip.

## Stages

- **α — plate transient.** Frozen pool (D-E9-9) + full profile vocabulary + chart/scrub/
  keyframes. Delivers the XOC answer. Omits: boil-off, loop dynamics, TEC-transient,
  film-boiling switch, envelope solve-for. Gate: the 4 analytic benchmarks + byte-replay +
  module-parity golden (D-E9-13), adversarial review before the gate closes (house rule).
- **β — dynamic pool.** Inventory/boil-off + quasi-static cycle re-solves along the trajectory
  (REUSES the v0.5 coupled module and v0.6 stage-1 capacity). Newly-wetted-cell IC fallback
  (T0/ambient). Gate: boil-off mass ledger; quasi-static consistency (constant power → the α
  steady limit).
- **γ — reduced-order loop dynamics.** Compressor pulldown, HX metal masses, moving-boundary/
  lumped two-phase inventory + film-boiling regime switch. EXPERIMENTAL flag (E7ζ precedent).
  Research-grade; self-consistency validation.

## Lanes (α)

- **A — primitive twin (this lane, small, unblocks all):** mass term
  (`fdm.ts` + `assemble.cpp` + `conduction.hpp`), PlateMaterial ρ/cp both engines + web parse +
  native adapters/writer, presets + `plateMaterials.parity.json` + manifest gates, the `fdm`
  module-parity golden + unit tests.
- **B — orchestrator:** `transient.cpp` (+ `simulate_prep.hpp` factor-out), schedule, per-step
  reuse, keyframes, TransientResult.
- **C — app plumbing:** SolverThread mailbox + cancel; CLI; native design-file R/W for the
  transient block + `powerProfile`; the web `transientRaw` preserve change (D-E9-7);
  `E9_ENGINE_VERSION` + the `plate-e9-*` golden family.
- **D — UI:** profile editor, transient panel, Tj chart, scrubber, results section.
Adversarial review before the α gate.

## Risks (carried from the design, with owners)

1. ρcp provenance — cp(Cu) @80 K ≈ ½ of 300 K → provenance manifest + honest confidence tier +
   the caveat documented in-manifest + cp(T) tables as the scoped follow-up (Lane A records;
   post-α work item).
2. steps × cells memory → keyframe ring + on-demand re-march + caps (Lane B).
3. Per-step Picard cost → warm start + GPU + frozen pool in α + relaxed mid-transient
   tolerance (Lane B).
4. CSV determinism → canonical resample, persist the resampled PWL, locale-guarded parse
   (Lane C/D).
5. Native-only drift → primitive parity golden + analytic pins + steady tie-back + this
   module-boundary document (Lane A gate + all lanes).

## Revision notes

- **2026-07-22 — adopted.** Plan authored from the user-approved design; open decisions 1-5
  resolved as D-E9-7..11 (design-file strictness via `save_roundtrip_cli.cpp` +
  `design_roundtrip_test.cpp` inspection; `simulate_prep.hpp` internal; α pool FROZEN; IHS
  inherits plate ρcp; `E9_ENGINE_VERSION` at `src/engine/plate/transient/version.ts` /
  `cryo/plate/transient.hpp`). Lane A begins: types twin → mass term → presets + manifest →
  module golden + tests.

- **2026-07-22 — α integration (e9-integrator).** Lanes A–D merged on `e9/alpha`
  (`1e786b1` = e9/app, `b745a44` = e9/ui; both clean — the only shared file,
  `apps/cryostudio/CMakeLists.txt`, auto-merged to the union). Seam resolutions:
  - **2a profile binding (label vs index)** — Lane D's `transientProfileFor`/`setTransientProfile`
    accessor family (its declared single seam) repointed onto the PERSISTED label-keyed
    `PlateLabState::transientProfiles` store (`TransientProfileStore`), so editor edits persist
    into the design file and lower to Lane B's `SourceProfile` label binding with one copy of
    truth. Unlabeled sources keep Lane D's warning and additionally get the profile UI disabled
    (nothing label-keyed can hold their rows). The `TransientUiState::profiles` index map is
    deleted. (`eac1f51`; also fixes a latent same-frame Clear-then-deref in the editor.)
  - **2b remarch signature** — Lane C's scrub mailbox predated Lane B's post-85d4d17
    `remarchFieldAtStep` SatTable parameter; the merged tree did not compile (loud seam). The
    worker now retains `lastTransientTable_` beside the replay context and passes it, so pool
    scrub re-marches use the SAME table the march seeded with (`9cb592e`). The CLI already
    matched the final signature.
  - **2c run/cancel/scrub wiring** — the shell's controller now calls the REAL
    `submitTransient`/`requestTransientCancel`/`submitScrub`; a per-frame drain retains chart
    series, results summary (incl. cancel-partial flagging), keyframe/tick/peak scrub metadata,
    and the final-step field; progress rides `progressSnapshot` ("t = … s" + pct). CSV import
    wired to the real `compileCsvProfile`. Spec drafts persist to `plate.transient` on Run via
    ONE shared lowering (`transient_cli.hpp`) used by CLI and shell. (`965fefd`, `74231dd`.)
  - **2d scrubbed-field viz** — a DEDICATED `transientFieldTex` (created/torn down beside
    `fieldTex`) backs the transient viewport, per Lane D's flagged omission; keyframe scrubs
    resolve same-frame from the ring, re-marches adapt `lastStep` + f64→f32 T swap.
  - **2e refusal surfacing** — `TransientLiveData` gained `error`/`warningLines`; ok=false
    marches render "March refused: …" and every march warning (TRANSIENT_CHF_APPROX badge,
    PROFILE_UNMATCHED, …) renders as a warn line. Never silent.
  - **Golden family `plate-e9-*` (D-E9-13 row 4, deferred by Lane C, generated here)** — three
    additive cases (`plate-e9-tieback-constant`/`-step-junction`/`-pulse-keyframes`) authored as
    ordinary kind:"plate" STEADY-SEED system cases (web solves the t=0 seed → standard wasm-cpu
    fixtures; the 38 pre-E9 fixtures byte-frozen) carrying a native-only `transient` block. New
    gate `cryostudio::transient_golden` marches each block and BYTE-gates committed
    `expected/native-transient/*.json` dumps (native self-goldens, the N6 layout precedent),
    stamped `e9-0.1.0` in-dump. Cross-engine anchor: the constant case's marched final f64
    keyframe holds the WEB steady field to 1.53e-05 K (pure f32 fixture quantization; the f64
    seed agrees to ~1e-13 K). Web count guard 38 → 41. (`710d58c`.)
  - **Numeric evidence (cascade pot rig, flooded R1150, 480 steps)** — byte-replay MATCH across
    thread counts 1 vs 4 AND across two full CLI runs (fc /b identical dumps); CPU-vs-GPU on the
    shaderFloat64 device: `\lvert \Delta T_{max} \rvert_\infty` = 4.12e-4 K,
    `\lvert \Delta T_{base} \rvert_\infty` = 3.8e-4 K (tol 1e-3 K) — the first
    end-to-end proof GPU transient marches work (Lane B had left them unproven beyond the
    primitive).
  - **α live proof (the XOC answer)** — user cascade rig + Copper ρ/cp preset + PL2-style spike
    on "GPU die" (150 W → 600 W @ t=15 s for 30 s → 150 W; 60 W HBM background; dtMax 0.25 s,
    120 s horizon; junction limit 223.15 K = −50 °C): seed Tj 212.47 K, peak Tj 236.70 K at
    t = 45 s, timeToLimit 15.247 s, timeAboveLimit 30.229 s, CHF never approached (ratio max
    0.480), full recovery by end-of-horizon. The 2 kW/30 s variant answers honestly: peak Tj
    312.09 K, timeToLimit 15.060 s, timeAboveLimit 32.713 s, **timeToCHF 16.362 s** (ratio max
    1.542) — the frozen-pool diagnostic flags CHF 1.4 s into the spike, i.e. "no, and here is
    when it lets go".
  - Recorded α postures: the shell submits transient marches OUTSIDE the engine-coordinator
    token system (own running flag; progress transport shared with steady solves — a queued
    steady solve's progress could interleave in display only); the scrubbed viewport's scalar
    readouts describe `lastStep`, not the scrubbed instant (the viewport draws the field; the
    results section reads the summary); the UI spec draft emits all UI-visible fields into
    `plate.transient` (not present-IFF-override) and maps the refine toggle to count 4.
    *(Superseded in part by the 2026-07-23 remediation below: transient submits/scrubs are now
    stamped with shell run-generation tokens — still outside the coordinator CLAIM system — and
    the draft preserves the persisted refine count / elides stride.)*

- **2026-07-23 — α adversarial review + remediation (e9-remediation).** Combined-lens review of
  `e9/alpha` @ `5b4835c` returned **FAIL-WITH-FIXES (3 MAJOR / 7 MINOR / 10 NOTE)**; all
  FIX-NOW findings are remediated on this branch and re-gated (full battery). Full review +
  finding→commit map: `review-e9alpha.txt` (review scratchpad), REMEDIATION section.

  **FIX-NOW → commits:**
  | Finding | Severity | Fix | Commit |
  |---|---|---|---|
  | F-1 cp-bias safety direction INVERTED in the honesty manifest + this plan | MAJOR | direction corrected everywhere it appears: constant 300 K cp ⇒ thermal mass OVERSTATED ⇒ modeled rise SLOWER ⇒ timeToLimit reads LATE (OPTIMISTIC for heat-up, conservative for cool-down; time-above is PHASE-DEPENDENT — see NEW-2, corrected at β start) | `b528581` |
  | F-2 dt=0 schedule collapse silently degraded a step to steady physics | MAJOR | strict-ascent invariant on every emitted node → loud `TRANSIENT_BAD_SPEC` refusal + default-caps-collapse ctest | `22b2638` |
  | F-3 stale transient state across design loads (result/scrub/spec-draft attribution) | MAJOR | FULL fix: shell run-generation tokens on submit/scrub, drain drops non-current completions, worker refuses token-mismatched scrubs (empty field), loadDesign/loadDemo reset shell state + reseed the draft; view-model + solver-thread regression ctests | `9f08aac` |
  | F-4 no machine-readable badge for the dominant cp bias | MINOR | `TRANSIENT_CP_CONSTANT` (Info) on every march + corrected-direction timeToLimit tooltips | `7efd044` |
  | F-5 Run silently rewrote the persisted spec (refine count→4, stride pinned 8, cap dropped) | MINOR | draft carries the refine COUNT + `maxStepCellProduct`; stride 0 = auto default-elided; config⇄draft round-trip ctest-pinned (mapping moved into the view-model) | `6cdc670` |
  | F-6 label rename orphaned its keyed profile; writer dropped zero-match profiles silently | MINOR | `renameTransientProfileLabel` rename-carry hook (refuses shared/clobbering renames) + loud stderr writer warning on zero-match omission | `da649cc` |
  | F-8 web `E9_ENGINE_VERSION` twin ungated | MINOR | `version.test.ts` pins the constant against the committed native-transient goldens' `engineVersion` stamp (web test count 1892 → 1893) | `5bb09ce` |
  | F-9 progress "step k/N" scaled onto the PREVIOUS march's totalSteps; stale chart/scrubber during a march | MINOR | clear-at-submit of all previous display state (the review's recommended variant — closes the whole stale-display family) | `9f08aac` |
  | F-10 token-less transient submits / unfiltered shared progress slot | MINOR | **FIXED-VIA-F-3**: submits are tokened and the live-data snapshot adopts only the in-flight march's tokened progress | `9f08aac` |

  **RECORDED (no gate-blocking code; one-line rationale each):**
  - **F-7** — e9 golden parser maps unknown `wettedMode` to InternalChannels: latent,
    authoring-time-only (all 3 shipped cases spell `internalChannels`); **β checklist**: parse
    the two supported strings explicitly + flip `buildE9CaseInput` to an input-key ALLOWLIST as
    a precondition of the next `kE9FamilyCount` bump.
  - **N-1** — post-run UI saves pin maxSteps/frameBudget at engine-default values: verbatim
    integration deviation #3, post-run-saves-only, values numerically equal defaults; reconcile
    the `plate_transient_config.hpp` present-IFF doc at post-α polish.
  - **N-2** — cancel auto-clear at SUBMIT can un-cancel across an API-level cancel→submit race:
    unreachable by every current caller; header comment corrected to record the truth (this
    commit); move the clear to the worker's job-capture point when β adds a second submitter.
  - **N-3** — extend TRANSIENT_CHF_APPROX message + Time-to-CHF tooltip with the late-biased/
    optimistic ramp direction: message-only, no golden impact; do with the β CHF work.
  - **N-4** — scrubbed-result scalar fields describe lastStep: declared non-authoritative;
    NaN-or-caption hardening when a consumer appears.
  - **N-5** — GPU-backed scrub byte-equality unproven (all byte gates CPU-only): **β
    checklist** — prove ring-keyframe vs GPU-re-march byte-equality or force CPU re-march.
  - **N-6** — profile bound to a LOAD_OUTSIDE_PLATE-dropped source is silently inert: warn in
    buildMarchContext when a binding's source is absent from loadTracks (β polish).
  - **N-7** — `--transient-duration/--transient-dtmax` parse via locale-sensitive atof:
    harmless test-infra flags; switch to from_chars for consistency at next CLI touch.
  - **N-8** — golden tier exercises no refine/cancel/thinning/finite-chfRatio path: **β
    checklist** — one refined-schedule + one pool-mode delegated case (CoolProp-in-gate);
    F-2's fix already added the refinement-edge ctest.
  - **N-9** — duplicate source labels silently share one profile entry in the editor: show
    warnText + disable the profile UI on ambiguous labels (defer; engine warns at run time).
  - **N-10** — takeTransientLiveData deep-copies series every frame: fold spans/shared_ptr
    into any β touch of the live-data seam.
  - **B-1** (unverified appendix) — CLOSED with F-3 (`9f08aac`): scrub adoption is token/
    generation-matched and an empty-field response clears the re-marching indicator.
  - **B-2** (unverified appendix) — corroborated by inspection: the writer emits
    `frames.keepPeak` unconditionally, so a minimal foreign-authored block gains keys on
    open→save; make keepPeak optional-or-ratify + add the minimal-block idempotency case at
    the post-α polish alongside N-1.
  - **B-3** (unverified appendix) — subsumed by F-1 + F-4 as shipped (tooltip + per-march
    badge).
  - **Docket #6 obligation** — any future web GoldenCase strictness pass must allowlist the
    top-level `transient` key (**β checklist**).

## β design addendum — dynamic pool inventory + quasi-static loop dynamics (D-E9β-1..10)

Adopted 2026-07-22 (lane-e9beta, design-first — committed BEFORE implementation). β retires the
D-E9-9 frozen-pool posture behind an explicit spec choice and adds the quasi-static pool model
the α design staged. α behavior is byte-frozen: the new posture key ABSENT ⇒ frozen ⇒ not one
byte of change on any existing march, dump, golden, or design file (gate D-E9β-10d).

- **D-E9β-1 Posture is a spec choice; scope is floodedPool.** `TransientSpec` gains a `pool`
  block: `posture` ∈ {frozen (DEFAULT), dynamic} + `macroStepK` (positive int, default 8).
  Persisted as `plate.transient.pool { "posture": "dynamic", "macroStepK"? }`, present-IFF
  non-frozen (a frozen posture never writes the key — pre-β files and all α saves are
  byte-identical; the web's opaque `transientRaw` preserve already round-trips the block).
  DYNAMIC supports **floodedPool rigs only**: bath pots (open, pressure-pinned — their dynamics
  are a different model) and E0/uniform-h rigs (no pool) REFUSE loudly with
  `TRANSIENT_BAD_SPEC`; channel/TEC rigs already refuse in α. Film-boiling/regime switches stay
  γ; β refuses only what is genuinely unanswerable (D-E9β-4 guards), never the merely hard.

- **D-E9β-2 Pool state, properties, and vessel geometry.** Pool state = liquid-column inventory
  (mass `m`, kg — the SWELLED mixture column mass, the same quantity the E4/P3 level model
  reports as `liquidMassKg`) + saturation state (`P_pool`, with `T_sat = Tdew(P_pool)`).
  All properties (ρ_f, ρ_g, h_fg = hG−hF, cp_f, cp_g, σ, Tdew) come from the march's ONE
  caller-built SatTable through the existing Fritsch–Carlson `SatInterp` (`C^1` monotone cubic in
  ln P) — the module stays CoolProp-free. Table-range guard (fail-closed, the F-2 posture):
  the marched `P_pool` must stay strictly INSIDE the table's knot span; stepping outside aborts
  the march at that macro boundary with a well-formed partial, `ok = false`, and a critical
  `TRANSIENT_POOL_RANGE` (extrapolated saturation props are wrong physics, refused — callers
  building dynamic-march tables should span the excursion they expect). Dry-out guard: an
  update driving `m \leq 0` aborts identically with `TRANSIENT_POOL_DRYOUT` (a dry pool is the
  film/transition regime — γ). Vessel geometry: the bbox-minus-solid `FreeVolumeProfile` over
  the solid z-extent (level.hpp machinery verbatim, `baseLayers`-aware per D-E8γ-2), built once
  at march start; `V_free` = its total free volume.

- **D-E9β-3 Macro-step cadence (K from spec, deterministic).** Macro-window boundaries = every
  K-th schedule step ∪ every forced node (profile breakpoints + the horizon) ∪ the seed — a
  pure function of (schedule, K), byte-reproducible. Within a window the pool state and the
  pool-derived boundary condition are FROZEN (piecewise-frozen quasi-static march); at each
  boundary the pool state updates from the window's ledger and the BC rebuilds (D-E9β-5).

- **D-E9β-4 Per-window pool update — the equations of record.** Over window [t_a, t_b),
  `\Delta\tau = t_b - t_a`, with every coefficient evaluated at the window-start state (P_a, m_a):

  - Plate→pool heat: `\bar{Q}_{pool} = (\Sigma_{steps} qOut \cdot dt) / \Delta\tau` — the march's
    per-step ledger `qOutW`
    restricted-by-construction to the pool (in flooded mode EVERY Robin face reads Tf = T_sat:
    submerged boiling faces + vapor-space faces; there is no ambient Robin in this mode).
  - Cycle draw: `Q_pump = Q_evap(P_a)` from the quasi-static cycle evaluation (D-E9β-6);
    `Q_pump = 0` for a manual (no-cycle) pool — sealed-vessel semantics, badged
    `TRANSIENT_POOL_NO_CYCLE` (Info).
  - Net: `Q_{net} = \bar{Q}_{pool} - Q_{pump}`.
  - Saturated two-phase closed-vessel update (2×2 linear solve; the loop's draw/return is
    mass-neutral and enters only through Q_net). Unknowns: net boil-off rate ṁ (column →
    vapor space) and saturation drift Ṗ:

        Energy:      Q_net = ṁ·h_fg + C_eff·(dT_sat/dP)·Ṗ,   C_eff = m·cp_f + M_v·cp_g
        Vapor space: ṁ·(1 − ρ_g/ρ_mix) = V_vap·(dρ_g/dP)·Ṗ

    where `V_{vap} = V_{free} - m/\rho_{mix}` (vapor space above the column),
    `M_v = \rho_g \cdot V_{vap}` (saturated vapor fills it), and the derivation of the second
    equation is `d(\rho_g \cdot V_{vap})/dt = \dot{m}` with `dV_{vap}/dt = \dot{m}/\rho_{mix}`
    (the column shrinks as it boils). Closed form:

        Ṗ = Q_net / D,   D = h_fg·V_vap·(dρ_g/dP)/(1 − ρ_g/ρ_mix) + C_eff·(dT_sat/dP)
        ṁ = V_vap·(dρ_g/dP)·Ṗ / (1 − ρ_g/ρ_mix)

    Explicit update: `P_b = P_a + \dot{P} \cdot \Delta\tau`, `m_b = m_a - \dot{m} \cdot \Delta\tau`,
    boil-off ledger `boilOff += \dot{m} \cdot \Delta\tau` (net; negative windows RECOVER inventory
    when the cycle out-pumps the plate). Both physical effects fall out consistently:
    Q_net > 0 ⇒ the pool pressurizes AND
    boils off; Q_net < 0 ⇒ it relaxes back. The energy split between latent and sensible is not
    an ad-hoc fraction — it is fixed by the vapor space having to hold saturated vapor at the
    drifting pressure. First-order (coefficients frozen at the window start, ρ_mix lagged one
    window — D-E9β-5); K bounds the lag. Derivatives `d\rho_g/dP` and `dT_{sat}/dP` by centered
    differences of the `C^1` interpolant at `\delta = 1e-4 \cdot P_a` (deterministic pure
    arithmetic). Guards:
    D must be finite and > 0 (true strictly below critical; violation ⇒ `TRANSIENT_POOL_RANGE`
    abort). Equilibrium:
    `Q_{net} = 0 \Leftrightarrow Q_{pump}(P_{eq}) = \bar{Q}_{pool} \Leftrightarrow P_{eq} = Pe(\bar{Q}_{pool})`
    — exactly the
    v0.6 coupled steady operating point, which is what gate D-E9β-10b measures.
  - Ledger closure (gate D-E9β-10a): `\Sigma_j \dot{m}_j \cdot \Delta\tau_j = m_0 - m(t)` holds
    EXACTLY in the scheme's own accounting by construction; physical sanity is checked against
    `\int Q_{net}/h_{fg} dt` (they differ by the sensible share, bounded by the C_eff term).

- **D-E9β-5 Boundary-condition rebuild + level + newly-wetted/dried faces.** At each macro
  boundary, the flooded Robin set rebuilds as a PURE function of (P_a, level_a, wall field at
  the boundary step):
  - `T_sat,a = Tdew(P_a)`; Cooper prefactor `K_a = cooperPoolH(P_a/Pcrit, M_g/mol, 1)`;
  - per-face h via the EXACT α closure at the marched wall field: `dT_i = T_{wall,i} - T_{sat,a}`;
    `dT_i > 0 \Rightarrow q_i = (K_a \cdot dT_i)^{1/0.33}, h_i = q_i/dT_i`;
    `dT_i \leq 0 \Rightarrow h_i = 0` (subcooled face,
    no Robin entry — the pinned flooded rule);
  - `buildFloodedRobin(level_a, floodVaporH, T_sat,a, h)` — ONE closure evaluation, no inner
    Picard: the march's own BE steps relax the coupling (each window is one lagged-Picard leg;
    risk #3's per-step cost answer). The t = 0 SEED keeps the α full steady Picard verbatim
    (frozen-posture byte-identity + the honest initial condition).
  - Level from inventory: level_a inverts `freeVolumeBelow(profile, L) \cdot \rho_{mix} = m_a` by
    monotone bisection on [0, 1] to LEVEL_BISECT_TOL. `\rho_{mix} = (1-\alpha) \cdot \rho_f + \alpha \cdot \rho_g`
    with the EXISTING Zivi/x_char machinery:
    `x_{char} = clamp(0.5 \cdot Q_{liq}/(\dot{m}_{loop} \cdot h_{fg}), 0, 0.3)` at the
    PREVIOUS window's pool duty (seed window: the seed applied power — the flooded bootstrap
    rule) and the cycle eval's ṁ_loop (no cycle ⇒ the level.hpp degradation rules). Seeding:
    a chargeInverse rig adopts the seed solve's own `FloodedChargeResult`
    (levelFraction/liquidMassKg — the v0.6 semantics verbatim); an M1 user-level rig seeds
    `m_0 = freeVolumeBelow(profile, L_0) \cdot \rho_{mix,0}`.
  - Newly-wetted/dried faces: entirely emergent from `classifySubmerged` at the new level —
    a dried face falls to the vapor-space BC (floodVaporH at T_sat, or NO entry when 0 =
    adiabatic; the existing partial-flood semantics verbatim), a newly-wetted face enters the
    closure at its CURRENT marched wall temperature. The design memo's newly-wetted-cell IC
    fallback (T0/ambient) is DISCHARGED BY ARCHITECTURE: the conduction domain never changes —
    every solid cell carries its own marched temperature history, so there is no cell that
    needs an invented IC. Recorded here so the memo clause has an explicit disposition.
  - CHF diagnostic goes state-tracking: `q_{CHF,a} = zuberCHF(\rho_f, \rho_g, h_{fg}, \sigma \text{ at } P_a)`
    per window; `chfRatio(t) = \text{peak submerged } q''/q_{CHF,window}`. The `TRANSIENT_CHF_APPROX`
    badge text now states the posture-dependent validity + the late-biased/optimistic ramp
    direction (N-3 discharged here; message-only, dumps serialize no warnings).

- **D-E9β-6 Quasi-static cycle evaluation (the v0.6 coupled machinery, native-only).**
  - Module boundary: libs/plate stays CoolProp- and cycle-free. `runTransient` gains an
    optional `PoolCycleHook`: `f(P_pool, warmQ) → {ok, QevapW, mdotKgS}` (a std::function —
    deterministic by contract). A new NATIVE-ONLY surface `cryo::coupled::transient_pool`
    (libs/coupled, the Vulkan-backend new-files precedent) builds the hook from
    (SystemSpec, PropsAPI, commandedChargeKg), REUSING coupled.cpp's mirrored internals
    (`cycleFeasible` incl. the v0.6 LOOSE hardening, `withImposedLoad`, stage-1
    `loopCapacity`/`turndownFloorOf`) via a src-private internal header — pure code motion for
    the mirrored arithmetic (coupled goldens byte-frozen prove it).
  - The evaluation: `Q_evap(P_pool)` = the imposed cold-loop load Q whose solved cycle sits at
    suction `Pe(Q) = P_pool`. Pe(Q) is monotone increasing, so a bracketed bisection
    (warm-started at the previous window's Q, deterministic expansion) inverts it to
    `\lvert Pe(Q) - P_{pool} \rvert \leq 1e-3 \cdot P_{pool}` — the RELAXED mid-march tolerance. Determinism
    discipline (the v0.6 LOOSE knife-edge lesson): every Pe that the inversion READS comes
    from a solve passing the STRICT v0.6 `cycleFeasible` predicate (ok ∧ ¬LOOSE_CONVERGENCE ∧
    ¬CASCADE_DT_INVERTED ∧ ¬Pc-pinned); an infeasible Q reads as `Pe = +\infty` (monotone). No
    DECISION boundary sits on the relaxed inversion: the only regime decision
    (capacity-exceeded, below) compares Q̄_pool against the stage-1 x, which is bisected on
    the strict boolean predicate to its own kStage1AbsW. The relaxed tolerance perturbs only
    the CONTINUOUS Q_pump value (bounded by the local slope dQ/dPe), never a branch.
  - Capacity + the honesty anchor: stage-1 `loopCapacity` x (+ turndown floor) is evaluated
    ONCE at march start (strict predicate, deterministic). When a window's Q̄_pool > x, NO
    feasible operating point can absorb the load — the pool MUST climb. That transient
    headroom is physical (it is why the α XOC answer works) and is ANSWERED, not refused:
    badge `TRANSIENT_POOL_RISING` (Warning, once) + the capacity-exceeded window readout
    (first entry time, cumulative duration). The inversion domain is clamped to
    [turndownFloor, x]: outside it Q_pump saturates at the boundary value (below the floor the
    real machine short-cycles — recorded β approximation, readout unaffected).
  - `mdotKgS` (the solved cold loop's massFlow at the accepted Q) feeds the Zivi x_char.
  - App/CLI wiring: the compiled cycle spec + commandedChargeKg already ride
    `PlateRunRequest.coupledCycleSpec` (v0.5 seam) — the CLI passes them through; the shell
    adds a const AppState accessor mirroring the beginRunPlate coupled-condition (fromCycle
    pool ∧ resolved). The worker/CLI builds the hook where props live ("the worker owns
    props"). A dynamic march on a fromCycle pool WITHOUT a compilable graph refuses
    `TRANSIENT_BAD_SPEC` (loud), a manual pool runs sealed-vessel (badged).

- **D-E9β-7 Result, dump, and version.** `TransientResult` gains a pool-state series, 1:1 with
  `timeS`, PRESENT-IFF posture=dynamic (empty vectors otherwise — the present-IFF rule):
  `poolPressurePa, poolTsatK, poolLiquidMassKg, poolLevelFraction, poolQpoolW (plate→pool),
  poolQevapPumpedW (the capacity-at-state readout: what the loop pumps at the current
  suction)`; scalar readouts `poolBoilOffKg`, `poolPeakPressurePa`, `loopCapacityW?`
  (stage-1 x, absent without a cycle), `poolCapacityExceededEnterS?` +
  `poolCapacityExceededDurationS` (the regime window). Series values within a macro window
  hold the window-start state (piecewise-constant — the honest representation of the scheme).
  CLI dump: a `pool` object appended present-IFF-dynamic; frozen-posture dumps are
  BYTE-IDENTICAL to α (gate D-E9β-10d). `E9_ENGINE_VERSION` stays `e9-0.1.0`: β is additive —
  no existing path changes numerics, no dump changes bytes; the new golden case is new.

- **D-E9β-8 Keyframes, scrub, re-march, cancel (dynamic).** The re-march contract survives by
  restricting re-march BASE frames to MACRO BOUNDARIES and replaying the pool trajectory from
  the RESULT (never re-invoking the hook):
  - `planKeyframes` (dynamic only): candidate steps are macro boundaries (forced nodes already
    are); stride frames snap to boundary multiples; seed + final always. The peak-Tj frame is
    retained as in α and servable EXACTLY (kf.stepIndex == k) but is never a re-march base
    when off-boundary.
  - `remarchFieldAtStep` (dynamic): base = nearest MACRO-BOUNDARY keyframe at/below k; the BC
    for each window rebuilds from the STORED pool series values at that boundary (P, level —
    the keyframe snapshot of pool state the design memo requires, carried by the series the
    keyframe's stepIndex indexes) + the re-marched wall field at the boundary — byte-equal by
    the same shared-solveStep argument as α, and independent of CoolProp (scrubs never touch
    the cycle). Gate D-E9β-10 extends ctest (f) to a dynamic march.
  - Cancel/partial: the pool series truncates with the scalar series at the cancel step —
    well-formed partial, same contract as α (gate D-E9β-10e). Generation tokens are untouched
    (the F-3 discipline is posture-blind).

- **D-E9β-9 UI (native-only, the α surfaces extended).** Posture control (Frozen (α default) /
  Dynamic) + macro-K field in the transient panel, persisted with the spec block; pool series
  charted beside the Tj chart per the existing chart idiom (stacked sub-panel: P_pool/T_sat +
  liquid mass/level); pool rows in the results section (end/peak pool pressure, T_sat drift,
  total boil-off, end level, loop capacity + capacity-exceeded window, badges as warn lines);
  SCRUB COHERENCE (docket #2 class): every pool readout that describes a scrubbed instant
  reads the pool series AT `shownStep` — never lastStep leakage. New live-data fields ride
  shared_ptr/spans (the N-10 obligation applied to the β touch of the seam).

- **D-E9β-10 Validation gates (β).**
  (a) Boil-off mass ledger closes exactly (`\Sigma \dot{m}_j \cdot \Delta\tau_j = m_0 - m(t)`) +
      physically sane vs `\int Q_{net}/h_{fg}` (sensible-share bound) — ctest.
  (b) Quasi-static consistency: constant power below capacity, dynamic pool → settles to the
      v0.6 coupled STEADY pool state (`\lvert P_\infty - Pe(Q) \rvert` within the inversion tolerance + drift
      floor) and the α steady field at that pool state (documented tolerance) — coolprop ctest.
  (c) Byte-replay across runs + thread counts for a dynamic-pool march — ctest + the CLI gate
      extended (the replay exercises the REAL hook: two full runs must byte-match through the
      cycle solves).
  (d) Frozen-posture byte-identity: α marches (all 3 committed plate-e9 goldens + the replay
      rigs) BYTE-unchanged. Any pre-existing golden shift = STOP AND REPORT, never regen.
  (e) Cancel mid-dynamic-march yields a well-formed partial (series + pool series truncated
      coherently) — ctest.
  (f) Golden family +1: `plate-e9-dynpool-pulse` (floodedPool samplePlate rig, dynamic pool,
      pulse profile, `refineAfterBreakpoint: 2` — one delegated case closes BOTH N-8 tier gaps:
      pool-mode AND refined-schedule). Precondition honored in the same change: the F-7
      allowlist flip + explicit two-string `wettedMode` parse in the e9 case parser, extended
      deliberately for the pool keys (flooded/floodLevel/floodVaporH/satTableBuild,
      CoolProp-in-gate). Counts: web 41 → 42, `kE9FamilyCount` 3 → 4.
  Plus the full union battery (tsc → FULL npm test → goldens → modules → native build +
  ctest -E gpu → exe smoke), SEQUENTIAL under gate-lock. N-5 (GPU-scrub byte-equality) is
  addressed with a gpu-labeled ctest extension where hardware permits, else recorded again
  with evidence of the attempt.

### β implementation notes (lane-e9beta, recorded deviations from the addendum text)

- **poolQpoolW is the PER-STEP instantaneous plate→pool heat** (the ledger's qOut), not the
  window average the addendum sketched — strictly more informative on the chart and the window
  average is recoverable (∫ over the window / Δτ); the UPDATE still consumes the window
  average exactly as specified. The other five pool series hold window-start states as
  specified (piecewise-constant).
- **Mass-ledger exactness by construction**: `m` is maintained as `m_0 - \Sigma \dot{m} \cdot \Delta\tau` (not
  sequentially decremented), so gate (a)'s closure is bitwise, not merely to rounding.
- **N-2/NEW-1 cancel**: implemented as a monotone SUBMIT-SEQUENCE pair (no clear anywhere)
  rather than the review's capture-point clear — same guarantee for the un-cancel race,
  strictly stronger for cancel-immediately-after-submit (deterministically pinned in the
  solver-thread ctest, which a capture-point clear would make a timing lottery).
- **Update stabilization (semi-implicit + trust region)**: the pure-explicit macro update
  oscillated and diverged into the fail-closed aborts on the REAL cascade-pot rig (window ≫
  the pool relaxation constant: P over-relaxed past equilibrium, fully submerged + fully
  subcooled the plate, and hit the recorded α no-Robin-face guard). The DOMINANT feedback —
  the plate duty's first-order response to the T_sat move, `d\bar{Q}/dP \approx -G_{eff} \cdot dT_{sat}/dP`
  with `G_{eff} = \Sigma h \cdot A` over the current Robin set — is now treated SEMI-IMPLICITLY:
  `\dot{P} = Q_{net} / (D + \Delta\tau \cdot G_{eff} \cdot dT_{sat}/dP)` (backward over the window; unconditionally
  stabilizing for that mode, inert at equilibrium, deterministic pure arithmetic), backed by a
  hard slew clamp `\lvert \Delta P \rvert \leq 0.1 \cdot P` per window (a deterministic trust region, rarely active). The
  mass split (Eq B) consumes the ACTUAL Ṗ taken, so the bitwise ledger closure is untouched.
  The lane's own new golden was regenerated under the stabilized update (delete + regen in the
  same change, pre-review; the 3 α goldens + all 38 pre-E9 fixtures stayed byte-frozen
  throughout — gate d).
- **Dynamic-table span**: raised to `[0.4 \cdot Pe, \min(6 \cdot Pe, 0.9 \cdot Pcrit)]` — an OVERLOADED pool
  climbs until T_sat chases the plate (the duty collapses as the superheat closes), several
  times the seed pressure for a deep-cryo seed; the span covers the honest climb-and-recover
  story instead of aborting POOL_RANGE mid-overload.
- **Vessel-volume honesty (inherited)**: the free volume is the E4/P3 bbox-minus-solid
  approximation — a real pot has more vapor volume (pot walls, suction line) than the plate's
  bbox, so β OVERSTATES the pressure slew on pot rigs (the state drifts faster than reality;
  direction: pessimistic on pool excursion, conservative on the transient headroom — **N-2
  qualification (β+γ review)**: that direction holds on the PRESSURE axis only; on the γ
  FILM-ENTRY axis it runs ANTI-conservative — a larger real vapor volume ⇒ lower P ⇒ lower
  T_sat and Zuber anchor ⇒ film MORE likely under knobs). Recorded;
  a vessel-volume field is the scoped follow-up alongside cp(T).
- **Gate (b) split**: the coupled ctest pins a HOLD at Pe(A) (<0.5% drift, field within
  0.5 K of the α steady anchor) and a monotone no-overshoot CONTRACTION from a 2%
  perturbation (≥30% gap closure in the horizon) — full closure rides the PLATE's own
  thermal constant (~4 s on that rig), physically outside a ctest horizon.
- **Chart idiom**: the pool state rides the Tj chart as the SAME-AXIS "Pool T_sat" series
  (it is a temperature; the junction rides above it); pressure/level/mass/pumped-duty read
  from the shared result handle in the scrubber line + results rows. The addendum's
  "secondary axis or stacked panel" was satisfied with the same-axis overlay — within the
  existing chart idiom, zero new chart machinery.
- **Cycle context for MANUAL pools**: the addendum's app wiring named the fromCycle coupled
  condition; implemented RELAXED — a manual pool pressure is the dynamic march's INITIAL
  condition and the attached graph (when it compiles) still pumps the pool. Without this a
  manual-pool dynamic march could never RECOVER (sealed vessel), and the α proof rig — a
  manual R1150 pool with the cascade attached — is exactly that shape. A design with no
  compilable graph stays sealed-vessel, badged.
- **Dynamic-march tables**: the CLI/worker rebuild the pool table over
  `[0.4 \cdot Pe, \min(3 \cdot Pe, 0.9 \cdot Pcrit)]` (vs the steady prep's `[0.4, 1.6] \cdot Pe`), so a dynamic march's
  SEED interpolates on different knots than the same rig's frozen march — recorded; dynamic
  is a new output surface, and the frozen posture is untouched.
- **β-start docket sweep, discharged in this lane**: NEW-1 + N-2 (sequence-scoped cancel +
  cancel-on-design-load), NEW-2 (time-above phase-dependence, four surfaces), NEW-3
  (refineCount clamp removed — UI defers to the engine refusal), N-3 (CHF message
  direction + posture wording), N-6 (TRANSIENT_PROFILE_INERT), N-7 (CLI from_chars),
  N-8 + F-7 (the dynamic-pool golden with refineAfterBreakpoint 2 + the parser ALLOWLIST
  flip + explicit wettedMode strings as the kE9FamilyCount 3→4 precondition), N-10 (the β
  live-data additions ride a shared result handle). Still open for γ/later: N-5 (GPU-scrub
  byte-equality — see the lane report), N-1/B-2 post-α polish, N-4, N-9, docket #6.

## γ design addendum — reduced-order refrigerant-side dynamics + film-boiling regime switch (D-E9γ-1..9)

Adopted 2026-07-22 (lane-e9gamma, design-first — committed BEFORE implementation). γ is the
honest answer to β's headline finding: on the user's XOC rig the state-tracked chfRatio crosses
1.0 at t = 17.7 s and β keeps marching the nucleate closure it has just invalidated (badged).
γ shows what the die actually does after 17.7 s — an EXPERIMENTAL, research-grade stage by
explicit approval, with engineering discipline NOT relaxed: determinism, flag-off
byte-identity, and honest badging are hard requirements.

- **D-E9γ-1 EXPERIMENTAL gating (the E7ζ precedent, applied end-to-end).** `TransientSpec`
  gains a `gamma` block: `{ enabled (default false), tauPulldownS, tauCondenserS, evapWallJK,
  loopVaporVolM3, rewetFraction }`. Persisted as `plate.transient.gamma { "enabled": true,
  knobs… }`, PRESENT-IFF enabled (absent ⇒ off ⇒ NOT ONE BYTE of change on any α/β march,
  dump, golden, or design file — γ code paths are guarded, never arithmetic-neutralized).
  γ requires `pool.posture = dynamic` on a floodedPool rig — anything else refuses
  `TRANSIENT_BAD_SPEC` loudly (the film switch and the loop dynamics are meaningless against a
  frozen pool; never a silent fallback). Every γ march that produces a result carries
  `TRANSIENT_GAMMA_EXPERIMENTAL` (Info — the SC_EXPERIMENTAL pattern: always on the result,
  absent on refusals); every γ readout is badged EXPERIMENTAL in the UI and the CLI dump
  carries the γ block present-IFF γ ran. `E9_ENGINE_VERSION` stays `e9-0.1.0` (γ is additive:
  no existing path changes numerics, no existing dump changes bytes).

- **D-E9γ-2 Film-boiling regime switch (per-face state machine at macro cadence).**
  Per-wetted-face regime ∈ {NUCLEATE, POST_CHF} (uint8, indexed over the prep's wetted-face
  ordering — deterministic), seeded all-NUCLEATE (the seed IS the α/β steady nucleate Picard;
  a seed already above CHF is a flagged-dubious rig and flips at the first boundary — recorded),
  updated ONLY at macro boundaries as a pure function of (previous regime, marched wall field
  at the boundary, window pool state). The boiling curve of record at each window state (every
  property from the march's ONE SatInterp at the window P; g = 9.81, the house constant):
  - Nucleate branch: the EXACT β Cooper closure, expression byte-verbatim (`q = (K·dT)^(1/0.33)`).
  - `q_CHF`: Zuber flat-plate CHF re-derived per window (β verbatim).
  - `\Delta T_{CHF} = q_{CHF}^{0.33} / K_{cooper}` (the Cooper inversion at the CHF point).
  - `q_{min} = 0.09 \cdot \rho_g \cdot h_{fg} \cdot [\sigma \cdot g \cdot (\rho_f - \rho_g)/(\rho_f + \rho_g)^2]^{1/4}`
    — Zuber/Berenson minimum film-boiling flux (Berenson, J. Heat Transfer 83:351, 1961).
  - `\Delta T_{MFB} = 0.127 \cdot (\rho_g \cdot h_{fg}/k_g) \cdot [g(\rho_f - \rho_g)/(\rho_f + \rho_g)]^{2/3} \cdot [\sigma/(g(\rho_f - \rho_g))]^{1/2} \cdot
    [\mu_g/(g(\rho_f - \rho_g))]^{1/3}` — Berenson's minimum-film-boiling (Leidenfrost) superheat,
    all inputs carried by SatSample (μ_g, k_g included); guarded
    `\Delta T_{MFB} \geq 1.05 \cdot \Delta T_{CHF}` so the
    transition branch is always well-formed (documented guard, active only at odd states).
  - Post-CHF flux `q_{post}(\Delta T)`: FILM branch for `\Delta T \geq \Delta T_{MFB}` —
    `q = q_{min} \cdot (\Delta T/\Delta T_{MFB})^{3/4}` (the Bromley/Berenson film scaling
    `h \propto \Delta T^{-1/4}`, anchored at the MFB point: a documented
    simpler bound chosen over a free-standing Bromley coefficient so the curve is `C^0` at the
    MFB junction and needs no vapor-film length scale); TRANSITION branch for
    `\Delta T_{CHF} < \Delta T < \Delta T_{MFB}` — the log-log straight line between
    `(\Delta T_{CHF}, q_{CHF})` and `(\Delta T_{MFB}, q_{min})` (the classical boiling-curve
    construction, Incropera & DeWitt §10.4);
    deadband continuation for `0 < \Delta T \leq \Delta T_{CHF}` — constant
    `h = q_{CHF}/\Delta T_{CHF}` (`C^0` at the CHF
    junction; only reachable inside the re-wet deadband below). `\Delta T \leq 0 \Rightarrow h = 0` (the pinned
    subcooled rule, both regimes).
  - Transitions (evaluated per submerged face at each boundary, BEFORE the window's Robin
    build): NUCLEATE → POST_CHF iff `\Delta T \geq \Delta T_{CHF}` (the Cooper flux would exceed
    q_CHF — the same decision the chfRatio diagnostic reports, made per-face); POST_CHF → NUCLEATE
    (re-wet) iff `\Delta T \leq rewetFraction \cdot \Delta T_{CHF}` (spec knob, default 0.90,
    refused outside (0, 1)).
    The band `(rewetFraction \cdot \Delta T_{CHF}, \Delta T_{CHF}]` is a genuine hysteresis
    deadband: a face hovering
    at the CHF point cannot chatter (gate c). RECORDED research-grade simplification: physical
    re-wet is the Leidenfrost collapse at the MFB point; on a temperature-marched wall the
    post-CHF curve already carries the wall THROUGH ΔT_MFB continuously in both directions, so
    the collapse's hysteresis is expressed as a superheat deadband at the CHF junction (the
    transition-boiling hysteresis of Witte & Lienhard, Int. J. Heat Mass Transfer 25:771,
    1982, reduced to one deterministic knob). A face that is NOT submerged at a boundary
    resets to NUCLEATE (re-submerging is a quench from the vapor space; recorded).
  - A γ march whose faces never leave NUCLEATE is BYTE-IDENTICAL to the β march of the same
    rig (the nucleate h expression is verbatim and the transition checks write nothing) —
    gate (a) pins this bitwise.

- **D-E9γ-3 Reduced-order refrigerant-side dynamics (the PoolCycleHook seam consumed
  UNCHANGED — libs/coupled untouched; β's macro-step extended, not rewritten).** The hook
  remains β's quasi-static Pe(Q)-inversion cycle evaluation. γ wraps its output in
  deterministic lag/storage states inside the macro update (libs/plate, pure arithmetic):
  - Compressor pulldown lag: `Q_1 \leftarrow Q_{qs} + (Q_1 - Q_{qs}) \cdot e^{-\Delta\tau/\tau_{pull}}`
    — the pumped duty
    relaxes toward the suction-state-dependent quasi-static value over each elapsed window.
    `\tau_{pull} = 0` takes an assignment branch (`Q_1 = Q_{qs}`), never limit arithmetic.
  - Condenser-side lag: `Q_2 \leftarrow Q_1 + (Q_2 - Q_1) \cdot e^{-\Delta\tau/\tau_{cond}}`;
    `Q_{pump} = Q_2`. Two cascaded
    first-order lags = the reduced-order transfer of compressor/control response + condenser
    wall thermal mass between the refrigerant and its sink. Time constants from spec,
    research-grade estimates, documented — there is no validated small-cascade τ dataset;
    the honest default is 0 (quasi-static, the β limiting case) and the knobs are opt-in.
  - Evaporator wall metal: lumped `C_ev = evapWallJK` (J/K) rides the pool saturation state —
    the wall between pool and loop tracks T_sat through the pumped-heat path, so its stored
    energy enters the 2×2 energy balance as `C_eff += C_ev` (honest lumped reduction when the
    wall-refrigerant conductance is large against 1/Δτ; recorded).
  - Lumped two-phase loop inventory: an effective additional saturated-vapor volume
    `V_loop = loopVaporVolM3` appended to the vapor space in BOTH balance equations
    (`V_{vap} \to V_{vap} + V_{loop}` in M_v, D, and ṁ): as P climbs the loop coil densifies and
    stores refrigerant drawn from the column. DECISION RECORDED (the memo allowed either):
    LUMPED over moving-boundary because (i) the quasi-static Pe(Q) inversion already carries
    the loop's steady distribution at each suction; (ii) in-coil void-migration time constants
    sit far below the macro cadence K·dt, so a moving boundary would resolve dynamics the
    scheme cannot see; (iii) a moving boundary needs per-segment coil geometry no design-file
    field supplies. Level inversion is UNCHANGED (the vessel column only — the loop volume is
    not vessel free volume).
  - Seeding: `Q_1 = Q_2 = Q_{qs}(P_{seed})`; all knobs default 0 ⇒ the EXACT β limiting case
    (assignment branches + additive zeros ⇒ bitwise, gate a). Hook warm starts unchanged
    (β's expression verbatim). The β semi-implicit stabilization + slew clamp are inherited
    unmodified (C_eff and V_vap growth only deepen the stabilizing denominator).
  - γ energy ledger (research-grade honesty, gate b): per window,
    latent = `\dot{m} \cdot \Delta\tau \cdot h_{fg}`;
    pool+vapor sensible = `(m \cdot cp_f + M_v \cdot cp_g) \cdot (dT_{sat}/dP) \cdot \Delta P`;
    wall sensible = `C_{ev} \cdot (dT_{sat}/dP) \cdot \Delta P`;
    defect = `Q_{net} \cdot \Delta\tau - (\text{latent} + \text{sensible} + \text{wall})` — nonzero exactly
    where the β-inherited semi-implicit correction and trust-region clamp bite; accumulated
    into `gammaLatentJ / gammaPoolSensibleJ / gammaWallSensibleJ / gammaDefectJ` readouts.
    The MASS ledger stays bitwise by the β construction (untouched).

- **D-E9γ-4 Result, series, dump (present-IFF γ).** Series 1:1 with timeS, piecewise-constant
  per window like the pool series: `gammaFilmAreaFrac` (fraction of submerged wetted-face area
  in POST_CHF — equal-area faces, so a face-count fraction), `gammaQevapQsW` (the PRE-lag
  quasi-static evaluation; on a γ march `poolQevapPumpedW` carries the DELIVERED lagged duty —
  a γ-only meaning shift, recorded, invisible off-γ). Scalar readouts: `gammaFilmOnsetS`
  (first series time with film area > 0), `gammaRewetS` (the end of the LAST film episode —
  the first film-free time after the final film sample, absent while film persists at the
  horizon; **F-2 correction of record, 2026-07-23**: the addendum originally specified the
  first return to 0 after onset, which on multi-episode marches — the norm under the recorded
  waterline flap — reports the first FLAP GAP as "re-wet": the acceptance dump read 17.25 s
  while film persisted to 46.25 s. Committed golden single-episode ⇒ byte-frozen),
  `gammaPeakFilmAreaFrac`, + the four ledger scalars. `gammaRegime`: per macro boundary that
  rebuilt a window BC, the per-face regime byte-array (the re-march contract's state,
  in-memory). CLI dump gains a `gamma` object present-IFF γ: the two series, the scalars, and
  per-boundary regime records serialized compactly as {stepIndex, postChfFaces, hash}
  (FNV-1a over the regime bytes — byte-replay-gated). Frozen and β dumps byte-identical (no key).

- **D-E9γ-5 Keyframe / re-march contract (regime state rides it).** planKeyframes unchanged
  (γ rides the dynamic macro-boundary restriction). `remarchFieldAtStep` on a γ march replays
  the stored pool series (β verbatim) AND the STORED regime records: each window's Robin
  rebuild reads the regime bytes at that boundary — transitions are NEVER re-evaluated on a
  scrub — plus the boiling curve re-derived from the stored window P through the same
  SatInterp. Byte-equality holds by the shared-solveStep argument extended with
  shared-curve + stored-regime (ctest-pinned incl. re-marches spanning regime flips). A γ
  re-march whose result lacks the covering regime records returns empty (malformed/foreign
  result — the existing refusal shape).

- **D-E9γ-6 App plumbing.** `PlateTransientConfig` gains `gammaEnabled` + optional knobs;
  parse under the malformed-stays-absent rule (`enabled` must be literal true; knobs adopt
  finite values only) + writer emits the block present-IFF enabled, right after `pool` (same
  canonicalization class as the β pool block: an explicit-disabled foreign block canonicalizes
  to absent — the recorded B-2 posture). ONE shared lowering (`lowerTransientSpec`) extended;
  CLI `--transient-gamma` (test-infra: enables γ with default knobs, the
  --transient-duration pattern); the SolverThread worker is UNTOUCHED (γ state rides
  TransientResult through the existing shared result handle — the N-10 seam).

- **D-E9γ-7 UI (minimal, native-only).** Transient panel: γ toggle ("Film boiling + loop
  dynamics (γ)") with an EXPERIMENTAL badge + research-grade hint, enabled only when the pool
  posture is Dynamic; the knobs are design-file-only and ride the draft FAITHFULLY with no UI
  fields (the F-5 maxStepCellProduct pattern — Run never drops or rewrites them). Chart: the
  film-boiling episode(s) drawn as translucent overlay band(s) labeled "FILM (EXPERIMENTAL)"
  — a pure `filmEpisodeSpans(timeS, filmAreaFrac)` helper in tj_chart_model (ctest-pinned)
  feeds the painter. Results section: γ rows (film onset / peak film area / re-wet / ledger
  defect) under an EXPERIMENTAL-badged header row, tooltips carrying the research-grade
  caveats. Scrubber status line gains the shownStep film fraction (the docket-#2 coherence
  rule, read from the shared result handle at shownStep — never lastStep leakage).

- **D-E9γ-8 Validation gates (γ).**
  (a) Limiting-case tie-back: γ ON, all knobs 0, sub-CHF dynamic rig ⇒ every temperature AND
      pool series BYTE-EQUAL to the β march of the same rig (documented tolerance = 0 — the
      memo's "within documented tolerance" strengthened to bitwise) — ctest.
  (b) γ energy-conservation ledger: the reservoir identity re-derived in-test from the dump
      series closes against the accumulated scalars, |gammaDefectJ| bounded (documented
      fraction of the moved energy) on a mild rig, and the mass ledger stays bitwise — ctest.
  (c) Regime-switch hysteresis sanity: a synthetic CHF-hover rig (duty tuned so hot faces sit
      at ratio ≈ 1) must NOT flip regimes every window — total flips bounded — ctest.
  (d) Byte-replay across runs + thread counts for a γ march WITH film flips (all series +
      regime records byte-equal), and ring-vs-seed re-march byte-equality across flip
      boundaries — ctest; the CLI replay gate exercises γ whenever the design enables it.
  (e) Cancel mid-γ-march: well-formed partial (γ series 1:1 with timeS, regime records only
      for completed boundaries) — ctest.
  (f) The acceptance scenario: the user's XOC rig (600 W/30 s spike), dynamic pool + γ ON —
      the post-CHF story (film onset against β's t = 17.7 s crossing, the honest Tj excursion
      magnitude, re-wet or not on recovery), dump saved as the lane proof artifact and
      narrated in the lane report.
  (g) Golden family +1: `plate-e9-gamma-film` (floodedPool samplePlate, dynamic + γ, a
      CHF-crossing pulse with re-wet) — the E7ζ precedent DOES golden experimental features
      (plate-sc-sco2 / plate-sc-sco2-mild are committed goldens carrying SC_EXPERIMENTAL), so
      γ gets one committed case: web 42 → 43 (steady seed fixture), `kE9FamilyCount` 4 → 5,
      the e9 transient-block parser extended DELIBERATELY for the gamma spec keys. All 42
      existing goldens byte-frozen; any pre-existing golden shift = STOP AND REPORT.
  Plus the full union battery, SEQUENTIAL under gate-lock, and the flag-off byte-identity
  proofs: the committed α AND β proof-rig dumps re-marched under the final γ build must be
  `fc /b`-identical to their committed artifacts.

- **D-E9γ-9 Honest non-scope (recorded).** No subcooled-film or transition-boiling wetting
  fraction model; no radiation term in the film branch (cryogenic ΔT keeps it small — bounded
  and recorded, not modeled); no vapor-blanket/geometry interaction (each face switches
  independently); no compressor envelope/short-cycle protection dynamics (the turndown clamp
  is inherited from β); TRANSIENT_POOL_DRYOUT still aborts (the regime switch handles LOCAL
  film patches on a wetted plate, not global inventory exhaustion); bath pots remain excluded
  (D-E9β-1). cp(T) (α risk #1) and the vessel-volume field (β follow-up) still apply to every
  γ number — the badges ride every march.

### γ implementation notes (lane-e9gamma, recorded deviations/findings)

- **All-nucleate γ marches are BITWISE β** (gate a landed as byte-equality, ctest-pinned):
  the nucleate h expression is verbatim, the transition checks write nothing, zero knobs take
  assignment branches or add bitwise zeros. The Robin rebuild for γ lives in its own
  `rebuildPoolRobinGamma` (regime in-out, evalFlips off on scrubs).
- **Regime replay contract**: `TransientResult.gammaRegime` records the post-flip per-face
  state at every BC-rebuilding boundary; `remarchFieldAtStep` reads the record (never
  re-evaluates transitions) and re-derives the window curve from the STORED pool P through a
  fresh SatInterp over the same table (identical values — the interpolator is stateless in
  its outputs). A γ result stripped of its records refuses the re-march (empty).
- **chfRatio semantics shift on a γ march** (message updated): the series reports the ACTUAL
  peak submerged flux against the window Zuber anchor — post-CHF faces' flux COLLAPSES onto
  the transition/film curve, so the ratio can fall back under 1 while the wall excursion
  continues; read beside the film-area series. timeToCHFS may be ABSENT on a γ march whose
  fuller dynamics keep the pool pressure (and with it the Zuber anchor) high — see the lane
  report's acceptance finding.
- **The acceptance finding (recorded for the review docket)**: on the user's XOC rig the
  post-17.7 s outcome is KNOB-SENSITIVE — both runs ship as lane artifacts.
  - Zero-knob γ (pure film switch): bitwise-β through t = 16.50 s, then the PER-FACE entry
    fires at 16.75 s — EARLIER than β's interpolated ratio crossing (17.72 s), confirming the
    N-3 direction by mechanism (the frozen-h ratio under-reads; the ΔT-based state machine
    does not). A LOCAL film patch (≤ 0.7% of submerged area, 279 faces, under the die) rides
    the spike; honest peak Tj 242.0 K (+10.2 K over the β nucleate-forever fiction); full
    re-wet 1.25 s after the spike ends. The film episode's duty feedback + the E4 level swing
    drive the pool to a 848 kPa peak (vs β's 570) through vapor-space crush.
  - Research-grade knobs (pulldown/condenser lags, wall mass, loop inventory): the delivered
    duty lags quasi-static, the pool peaks at 829 kPa, T_sat rides up under the die (peak Tj
    240.9 K), and the state-tracked Zuber anchor climbs AWAY from the flux — the β CHF
    crossing DISSOLVES into a pressure excursion (timeToCHFS absent).
  Either way the honest post-17.7 s answer is "no thermal runaway: peak Tj ≈ 241-242 K, and
  the new headline risk is the POOL-PRESSURE excursion" — with the recorded vessel-volume
  pessimism biasing that number high. **N-2 (REQUIRED wording wherever this finding is
  quoted)**: the E4 vessel-volume bias is ANTI-conservative on the film-entry axis (a larger
  real vapor volume ⇒ lower P ⇒ lower T_sat/Zuber anchor ⇒ film MORE likely under knobs), so
  "the β CHF crossing dissolves" is VOLUME-CONDITIONED, and zero knobs is the β limiting case
  — a MODELING CHOICE, not a validated point.
- **F-1 + F-5 remediation (β+γ review MAJOR + MINOR, landed 2026-07-23)**: the pool
  energy-conservation ledger (latent / pool-sensible / wall-sensible / defect, plus the new
  `\Sigma \lvert Q_{net} \rvert \cdot \Delta\tau` honesty scale) is now computed UNCONDITIONALLY on dynamic marches — it was
  γ-gated, leaving the flagship β numbers with ~86-90% of net window energy off the books and
  no readout while the Boil-off row said "closes exactly" (true only as mass BOOKKEEPING —
  ṁ is derived from the damped Ṗ). Surfaced as `pool*` result fields + a "Pool energy
  defect" results row + β dump keys (`pool.latentJ/poolSensibleJ/defectJ/absNetJ`), and badged
  `TRANSIENT_POOL_STABILIZED` (Warning) past 25% of `\int \lvert Q_{net} \rvert` naming the mechanism. F-5:
  slew-clamp engagements are counted and badged `TRANSIENT_POOL_SLEW_LIMITED` (Warning, count
  in message) on every dynamic march. **Attribution correction of record** (review-verified
  against all three proof dumps): the defect is dominated by the semi-implicit DENOMINATOR
  (Dimpl ≈ 7-10× D on stiff windows) — the slew clamp NEVER engaged on any proof dump (max
  `\lvert \Delta P \rvert/P` = 9.34% β, 7.54% γ-film, 1.40% γ-proof); the earlier lane-report copy blaming clamp
  saturation was wrong (this section's D-E9γ-3 text was already correct). **Conscious golden
  decision (the review's one authorized regen)**: the new pool-block dump keys appear on β
  marches only (the γ dump already carries the identical ledger in its `gamma` block, which
  stays byte-frozen — unify at the next `E9_ENGINE_VERSION` touch), so exactly ONE committed
  expected file regenerates: `expected/native-transient/plate-e9-dynpool-pulse.json` (additive
  keys, no numeric change, `E9_ENGINE_VERSION` unchanged — a version bump would force all 5
  family regens against the review's 41-frozen requirement). All other goldens byte-frozen.
- **F-2 remediation (β+γ review MAJOR, landed 2026-07-23)**: `gammaRewetS` redefined as the
  end of the LAST film episode (engine + hpp doc + results-row tooltip aligned). The shipped
  first-gap scalar reported 17.25 s as "Film fully collapsed" on the acceptance dump while the
  film-area series held four episodes to 46.25 s — the row contradicted the chart ON-SCREEN
  and the lane narrative ("full re-wet at 46.25 s") quoted a number the scalar did not
  contain. After the fix the scalar IS 46.25 s on that rig ("1.25 s after the spike ends"
  stands, now backed by the readout). Golden-safe: the committed plate-e9-gamma-film case is
  single-episode (last == first), byte-verified frozen; the ctest pin strengthened from
  has_value to a series-recomputed last-episode equality.
- **Waterline regime flap (residual, recorded)**: a face at the swinging waterline (the β
  level-flap risk #3) resets to NUCLEATE when it dries and can re-enter POST_CHF when it
  re-submerges hot — per-face flips at the waterline can exceed the pinned-pool hover bound
  (gate c pins a PINNED pool; the proof rig shows 4 film-area episodes from this coupling).
  Deterministic, byte-replayed, honest per the recorded E4 swell model — but a reviewer
  should weigh a level-hysteresis follow-up alongside the vessel-volume field.
- **Sealed-vessel γ goldens**: the gamma golden runs cycle-free (the gate builds no hook), so
  its lag knobs are inert by construction (Q_qs = 0); they ride the spec bytes deliberately.
  The reservoir knobs (evapWallJK / loopVaporVolM3) ARE active in the 2×2 update and are
  byte-pinned by the dump.

## β+γ combined adversarial review — dispositions of record (review-e9betagamma, closed 2026-07-23)

Verdict PASS-WITH-CONDITIONS (MAJOR 2 / MINOR 7 / NOTE 12; zero refuted outright). The two
MAJORs + the riding MINOR landed pre-ship (delta spot-check only, per the review); everything
else is recorded here with a one-line rationale. Full text: the review artifact
`review-e9betagamma.txt` (ship-review scratchpad).

| id | sev | disposition | one-line rationale |
|---|---|---|---|
| F-1 | MAJOR | **FIX-NOW (landed)** | Pool energy books ~86-90% open on flagship rigs with no readout + "closes exactly" row + refuted clamp attribution — unconditional ledger + STABILIZED badge + row copy + ONE conscious golden regen (dynpool-pulse, additive keys only). |
| F-2 | MAJOR | **FIX-NOW (landed)** | gammaRewetS reported the first flap gap (17.25 s) as "Film fully collapsed" while film ran to 46.25 s on the acceptance dump — redefined as LAST-episode end; golden-safe (committed case single-episode). |
| F-5 | MINOR | **FIX-NOW (landed, rides F-1)** | Slew-clamp/stabilization activation was invisible on β — clamp engagements counted + TRANSIENT_POOL_SLEW_LIMITED; defect accumulator hoisted out of the γ gate (one patch with F-1). |
| F-3 | MINOR | RECORDED | Re-wet deadband secant h sits ABOVE Cooper below ΔT_CHF (~24% flux excess, self-hastening re-wet) — inverted transition-boiling ordering vs the Witte-Lienhard citation; EXPERIMENTAL-badged; fix (curve at/below Cooper + ordering ctest) queued with the γ curve follow-up, 1 γ-golden regen when taken. |
| F-4 | MINOR | RECORDED | x_char pairs FULL pool duty with LOOP mass flow and sealed vessels peg the 0.3 quality ceiling from the seed (+inf clamp) — root of the level flap / waterline regime flap; folded into the level-hysteresis + vessel-volume follow-up: (a) min(Q_pool,Q_pump)+boil-off split into x_char, (b) sealed-vessel void closure, (c) vapor-space non-closure note. |
| F-6 | MINOR | RECORDED | UI-Run degrades a FAILED capacity eval to a sealed-vessel march under the factually-false NO_CYCLE badge while the CLI refuses the same file — fix queued (worker treats pctx.failed as refusal, or dedicated TRANSIENT_POOL_CYCLE_EVAL_FAILED badge); bounded pessimistic-HIGH on pressure. |
| F-7 | MINOR | RECORDED | Post-CHF-crossing β rows under-surface the invalidated nucleate closure (~10 K measured optimism vs γ) — posture-aware Time-to-CHF tooltip (+ optional TRANSIENT_CHF_EXCEEDED on non-γ marches) queued; copy-only, golden-safe when taken. |
| F-8 | MINOR | RECORDED | gammaRegime records escape both the frame budget and the step-cell ceiling (~560 MB worst LEGAL case) — count regime bytes against frames.budgetBytes with a loud deterministic refusal at next touch; change-only storage NEEDS an engine-version decision (golden pin + replay exact-match). |
| F-9 | MINOR | RECORDED | Toggle-off + Run + save silently destroys hand-authored γ knobs — the present-IFF posture STANDS (B-2/D-E9γ-6 ratified, extended to the UI toggle path); queued: writer stderr warning (orphan-profile precedent) + comment scoping ("Run must never drop them" → "while γ stays enabled") + disabled-with-knobs round-trip pin. |
| N-1 | NOTE | RECORDED | Mid-march cycle-hook ok=false → Q_pump=0 is structurally near-unreachable; the one corner (sub-watt turndown floor substitutes an unverified 1.0 W) fires deterministically from the seed and shows as poolQevapPumpedW == 0 — badge (TRANSIENT_POOL_CYCLE_LOST) or verify loQ when substituted, at next touch; zero draw is the conservative direction. |
| N-2 | NOTE | RECORDED (wording landed) | Vessel-volume bias is ANTI-conservative on the film-entry axis — REQUIRED sentence added to the acceptance finding + the β-4 "conservative on the transient headroom" phrase qualified (this document, above). |
| N-3 | NOTE | RECORDED | EXPERIMENTAL badging verified sound (engine badge renders atop every γ result; present-IFF dump key; persistent panel tag) — optional polish only (CLI stdout line, "on this march" wording, film-free chart tag). |
| N-4 | NOTE | RECORDED | Regime flips are macro-cadence-quantized (film-entry h-collapse depends on intra-window overshoot set by K·dtMax) — add a K=2-vs-K=1 onset/peak-band ctest (the γ analog of dt-refinement) at next touch. |
| N-5 | NOTE | RECORDED | transient.hpp:345 still documents poolQpoolW as "window average" vs the shipped per-step instantaneous (PLAN records it; the header contract does not) + overcharged edge silently clamps level to 1.0 — two one-line doc fixes at next touch. |
| N-6 | NOTE | RECORDED | Stale comments: transient_pool_context.hpp says span hi 3·Pe (code: 6·Pe, c279abc); window_app.cpp:725 says manual pools march sealed (transientCycleSpec deliberately supports them, f647407) — update both at next touch. |
| N-7 | NOTE | RECORDED | Persistence/parse edges: foreign macroStepK 2.5 silently truncates + canonicalizes; malformed/NaN γ knobs take engine defaults instead of refusing; e9 golden parser accepts pool.macroStepK without a posture key — align at the next persistence touch. |
| N-8 | NOTE | RECORDED | CoolProp guess-state defense HOLDS (r1/r4 byte-match through one shared PropsAPI doubles as the guess-state gate); residual: a feasible/infeasible probe FLIP near the capacity boundary remains in-principle guess-state-sensitive (the accepted v0.6 class); bisection best-probe accept can land outside the 1e-3 band on bracket collapse — deterministic, accepted. |
| N-9 | NOTE | RECORDED | POOL_RANGE/DRYOUT abort text promises the partial series — TRUE for the CLI dump, FALSE in the UI (drain populates series only when ok) — adopt partial-series-on-pool-abort (cancelled-partial presentation) or reword, at next touch. |
| N-10 | NOTE | RECORDED | Level results row shows endpoints only, hiding the 0.53 trough / 1.00 crush — add min/max to the row (+ optional waterline-flap note in the band tooltip) at next touch. |
| N-11 | NOTE | RECORDED | N-10α per-frame copy debt GREW (Pool T_sat deep-copied per frame; filmEpisodeSpans recomputed per frame) — trivial at 481 steps, O(N)/frame at long-march scale; keep N-10 OPEN, fold into the next seam touch. |
| N-12 | NOTE | RECORDED | Dense CSV profiles make every forced node a macro boundary — macroStepK irrelevant, Pe(Q) inversion every step, hours-scale marches ×2 for byte-replay; deterministic cost only — consider a boundary-density floor with the β-6 solve-count follow-up. |
| B-1 | (unverified) | RECORDED (advisory) | γ knob VALUES invisible in the UI (the two acceptance runs indistinguishable on screen) — skeptic budget cap left it unverified; spot-check + read-only knob line at any γ panel touch. |
| γ-1 copy ask | — | RECORDED | State explicitly that zero knobs = the β limiting case, a MODELING CHOICE, not a validated point (wording landed with N-2 above). |

Reviewer-verified-sound in passing (recorded for the record): the 2×2 closed-vessel algebra,
bitwise mass ledger, Pe(Q) LOOSE discipline, verbatim coupled code motion, three-tier flag-off
byte-identity, regime byte-replay, present-IFF persistence incl. γ idempotency, the monotone
cancel/submit pair, and all four posture × load-authority combos. Gates-blindspot inventory
(what green gates cannot see) retained in the review artifact §"WHAT THE GATES DO NOT COVER".

## D-071 — v0.7.1 transient quick wins (lane-071, 2026-07-23, branch `v0.7.1/quickwins`)

The ten quick wins from the E9 usability audit (audit-usability-e9 §4 "Quick wins"), shipped
as-specified with one commit per win (`[QW-1]..[QW-10]`). Footprint verified per item: every
touch is in native-exempt `ui/transient/*` or the shell (`window_app.cpp`) — zero mirrored-file
edits, zero `bathStringParity.json` churn, zero engine changes, zero web changes. All goldens
stay byte-frozen (nothing here reaches a dump).

- **QW-1** entry point renamed "Transient load" (epic tag dropped from menu + window title) and
  relocated to its own **Simulate** menu; `--open-transient` staging unchanged.
- **QW-2** "Single pulse" preset (power, width) — first-listed + default; compiles through the
  SAME authoritative `stepProfile(W, 0, width)` generator (no engine code).
- **QW-3** stale marker: the shell snapshots the submit payload (emitted config + profile store
  + `plateInputRevision`) and compares by VALUE each frame (`transientConfigsEquivalent` /
  `transientProfileStoresEquivalent`, ctest-pinned); drift renders the cycle's asterisk idiom
  on chart, results, and scrubber. Never marked mid-march; dropped on design load.
- **QW-4** previous-run retention: the last adopted summary is moved aside at submit and shown
  as one "Last march: peak X @ t=Y, limit at Z s · run <stamp>" line (also while the next march
  runs). **Retention decision of record:** scalars+metadata ONLY — the full previous
  `TransientResult` (fields + keyframe ring) is NOT kept, so the frame budget applies once,
  the previous run can never be scrubbed, and the F-3 generation model is untouched. Each march
  gains Run-at + Spec echo rows (wall-clock stamp is shell/UI-boundary only; the γ echo keeps
  its EXPERIMENTAL badge).
- **QW-5** CSV export of the march series (`transientMarchCsv`, ctest-pinned): SI, %.17g,
  chart series + pool per-step state + γ film fraction (EXPERIMENTAL marker in the header).
- **QW-6** deep-linked run-gate reasons ("import "<expectedMeshName>" in Plate Lab ▸ Geometry",
  Heat load map, Plate sim) — wording only; refusal surfaces intact per the DO-NOT-BREAK list.
- **QW-7** junction limit pre-seeded from solve-for's Max junction temperature on window open /
  design load, IFF the draft holds none (never overwrites; visible + editable before Run
  persists it) — kills T1-F5.
- **QW-8** the six numerics/memory knobs fold behind a collapsed "Numerics & memory"
  disclosure; all stay visible under the labeled header and file-persisted (DO-NOT-BREAK #5).
- **QW-9** the cp-300K late-read caveat PROMOTED to a visible caption under Time to limit /
  Time above limit (both branches; tooltips retained).
- **QW-10** "Transient load…" button in the Plate Lab right column (native view composition
  only — the mirrored panels are untouched; web has no transient by design).
