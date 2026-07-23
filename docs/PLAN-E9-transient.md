# Cryo Studio — E9 Kickoff: Transient thermal (α plate transient → γ loop dynamics)

Status: ACTIVE — adopted 2026-07-22 on branch `e9/alpha` (off `main` `d9735fb`). This document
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
- `initialT` warm start (`conduction.hpp:69-71`, `fdm.ts:57-64`) is the natural Tⁿ feed for a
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
  seconds), `prevT` (full-grid Tⁿ, length nx·ny·nz, indexed like `initialT`). Web: optional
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
     (τ = ρcpV/hA), 1-D semi-infinite slab erfc, per-step energy ledger
     (∫qin − ∫qout = Σ ρcpV·ΔT — the transient analog of `energyBalance.relError`), and the
     steady-limit tie-back (constant profile to large t → the EXISTING steady golden).
  3. CLI `--run-transient`/`--dump-transient-json`: canonical dump of scalar series + probe
     cells + per-frame hashes; byte-replay across runs AND thread counts (D-N5); CPU-vs-GPU
     tolerance comparison (NATIVE_GATES precedent).
  4. Golden family `plate-e9-*` (cryoparity dispatch), additive-only, stamped
     `E9_ENGINE_VERSION` (D-E9-11).
  Lane A additionally lands unit tests both engines: single-cell BE step vs the closed form
  derived from the assembly (`T¹ = (ΣhA·Tf + Q + mC·T⁰) / (ΣhA + mC)` — for one cell `deg = 0`
  so no G term), absent-fields BIT-identity (steady problem with and without defaulted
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
    shaderFloat64 device: |ΔTmax|∞ = 4.12e-4 K, |ΔTbase|∞ = 3.8e-4 K (tol 1e-3 K) — the first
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
