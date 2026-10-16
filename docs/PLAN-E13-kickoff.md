# Cryo Studio — E13 Kickoff: Source Bodies (3-D heat sources, interfaces, and the road to multi-GPU loops)

Status: PROPOSED 2026-09-25 (draft; adoption gate: merge of `feat/e13-source-bodies-p0`).
Native-first under the 2026-08-04 policy of record (`CLAUDE.md:69-78`): the web engine
*preserves* the new blocks without executing them (the E9 transient pattern, `CLAUDE.md:105-111`);
native executes. The 2-D load map stays exactly as shipped.

## Why

Today a heat source is a `HeatSourceRect` on the plate's **bottom face** — `{x,y,w,d}` in
plate-local metres, `power` in W spread uniformly, landed on "the lowest solid voxel of each
column" (`native/libs/core/include/cryo/types.hpp:706-731`, `libs/plate/src/faces.cpp:186-216`).
That is too clunky for what the product is actually for: irregular sources, several GPUs under one
plate, dies at different heights, and multi-GPU servers cooled by one loop. Die-height variance
becomes TIM-gap variance, and that gap frequently dominates junction-to-coolant resistance — exactly
the effect a datacenter-tuned tool should capture and generic CAD + FEA workflows handle badly.

The survey found this is cheaper than it looks, and hard in one specific place.

**Cheap:** heat already enters the linear system as **per-cell power scattered into the RHS**, not
as a face-flux boundary condition — `NeumannSource{cell, Q}` and `b[m] += src.Q`
(`libs/conduction/include/cryo/conduction.hpp:63-67`, `libs/conduction/src/assemble.cpp:387-393`).
A volumetric body is representable today as `Q_cell = q‴·dx³` for any cell, anywhere; the "2-D
plane" is purely the `findLoadedCells` placement convention. E8's `augmentGridForIhs` already
extends the grid *downward* and marks slab voxels solid (`libs/plate/src/voxelize.cpp:491`), and
every "contact" quantity is post-solve decoration — `junctionTemp = TbaseAvg + q″·R″`
(`types.hpp:1219-1221`; `contactResistance` "never feeds the solve", D-E5-1).

**Hard:** the operator is single-material with **one scalar conductance** `G = k·dx`
(`libs/conduction/src/assemble.hpp:45`), baked into four implementations — CPU `applyA`
(`cg_cpu.cpp:134-144`), the committed-SPIR-V GPU stencil (`cg_stencil.comp:25,33`), the multigrid
Galerkin family whose coarse operators rely on "edge multiplicity is pure topology"
(`mg_hierarchy.hpp:24-36`), and the Chebyshev λmax bound (`cg_gpu.cpp:97`). Per-body materials and
in-matrix TIM both need per-face conductance. Transient mass is likewise one scalar `rhoCp`
(`libs/plate/src/transient.cpp:179`).

Hence three lanes: **P0** delivers geometry (shape, Z, N bodies) with zero operator change; **P1**
delivers materials and in-matrix interfaces with a *contained* operator change; **P2** takes N
plates onto one loop in `coupled/`.

## Decisions of record

- **D-E13-1 Source bodies are solids in the same voxel domain, not boundary conditions.** New
  optional `plate.sourceBodies[]`. Each body: `id`; `shape` (P0: axis-aligned box `{x,y,w,d,h}` in
  plate-local metres, the `HeatSourceRect` frame; P1: STL/mesh); `power` (W, uniform volumetric
  `q‴ = P/V`; P1: optional hot-spot field); optional `material` (P1, D-E13-7); `matesTo` (`"plate"`
  by default; a body id in P1 for die → IHS → plate stacks). Body voxels are `solid = 1` cells
  appended to the grid by generalizing `augmentGridForIhs` to N footprints (extend downward by the
  tallest body; per-body layer counts). Power is scattered through the existing `NeumannSource`
  path. `findLoadedCells` gains a sibling `findBodyCells` (cells inside the body volume); the rect
  path is untouched.
- **D-E13-2 Placement: bodies hang from the plate's underside; the mating plane is found, not
  typed.** Default `z = auto`: per column in the footprint the mating surface is the lowest solid
  plate voxel — the exact `findLoadedCells` walk (`faces.cpp:206-211`) — so pedestals and stepped
  plates from the STL work without new geometry input. P0 requires the mating surface to be planar
  within the footprint (mirrors `ihsLandingContained`); non-planar ⇒ new warning
  `SOURCE_BODY_MATING_NONPLANAR` and the body's power is booked to `excludedPower` (the
  `LOAD_OUTSIDE_PLATE` precedent, `simulate_prep.hpp:514-517`). P0 additionally requires that
  mating plane to be the plate's **bottom bbox plane** (every footprint column's lowest solid voxel
  at the same, unrecessed height — so all body faces fall inside the existing
  `collectBoundaryFaces(baseLayers)` adiabatic region with no face-collection change); a recessed
  or stepped mating surface is excluded with the same warning and generalizes in P1 together with
  the explicit `z` override. Die-height differences are **not** modeled as voxel gaps: bodies
  always mate face-to-face and the physical gap is a property of the Interface (D-E13-4).
- **D-E13-3 Bodies must be mask-adjacent to what they mate to.** `componentKeep` drops any
  6-connected solid component without a Robin face and books its power to `excludedPower`
  (`assemble.cpp:210-229`); a body separated from the plate by even one void layer would silently
  lose its heat path. Lowering guarantees adjacency by construction (D-E13-2); a body that fails to
  land is a warning, never a silent drop.
- **D-E13-4 Interfaces are contact conductances on shared faces, never voxelized layers.** New
  optional `plate.interfaces[]`: `{a, b, resistance}` with `resistance` = R″ in K·mm²/W (the
  existing `contactResistance` unit), optionally composed from `{timThickness, timK, contactR}`
  (R″ = t/k + contact) so a per-body TIM gap *is* the die-height-variance model. `b` defaults to
  `"plate"`. **P0** applies R″ post-solve at the body's mating faces (junction = mating-face
  average + q″·R″ — the E5/E8 decoration pattern), honest but not in the field. **P1** applies it
  in-matrix as a face conductance `G_f = dx² / (R″·1e-6)` in series with the harmonic-mean
  conduction across that face. A 50 µm TIM under mm voxels cannot be resolved on the uniform grid
  (see Risks); this is the only viable representation short of P3.
  **P1 outcome:** in-matrix on the mating faces `(c, c + nx·ny)` for every body top cell
  (`ConductionProblem::interfaces`, `InterfaceFace{a, b, R″}`; both half-faces take one computed
  conductance so the operator stays SPD). `R″_eff = resistance + timThicknessMm/timK·1e3` via the
  E5 `contactLayerResistance`. The reported `interfaceDrop` is the TIM-only drop RECOVERED from the
  solved face fluxes (mean of `q_f·R″·1e-6/dx²`), which equals `q″·R″_eff·1e-6` by conservation —
  a raw center-to-center ΔT would also carry the half-cell conduction term. `junctionTemp` is the
  body peak itself (the drop lives in the field); `fidelity` = `"p1-in-matrix"`.
- **D-E13-5 Absent ⇒ byte-identical; the rect path is frozen.** With `sourceBodies` /
  `interfaces` absent, every existing result is bit-identical (all goldens frozen).
  `load.sources[]` is **not** rewritten through the body path — conceptually a rect is a one-layer
  body, but unifying them is a later cleanup gated on proven byte-identity, not part of E13. New
  result fields (`bodyResults[]`: per-body mean/peak T, mating-face average, junction T via
  interface, power delivered vs. excluded) are present IFF bodies are present.
- **D-E13-6 P1 operator change: per-face conductance in the fine-level operator only; the
  preconditioner stays on scalar-G topology.** `assemble` gains an optional `Gf[6n]` parallel to
  `nbTable` (`assemble.hpp:48`) plus per-cell `k`/`rhoCp` when bodies carry materials;
  `diag = Σ_f G_f (+ ΣhA + mC_cell)`. Only the two **fine** operators change — CPU `applyA` and the
  GPU `cg_stencil.comp` — while MG/Chebyshev keep the existing scalar-G Galerkin hierarchy as the
  *preconditioner*: PCG converges to the true `Gf` solution regardless, and a uniform-k
  preconditioner costs iterations, not correctness. Chebyshev's λmax bound uses `max_f G_f`. The
  scalar-G path remains a **separate branch**, bit-identical whenever no per-face data is present
  (a sum of six equal G's is not guaranteed bit-equal to `G·deg`). Restricted-conductance MG is a
  later optimization. Preconditions to confirm before P1 starts: the GPU lane is PCG with MG as
  preconditioner (not a standalone MG solve); glslang is available to regenerate the committed
  `.spv` under the `spirv_current` drift guard.
  **P1 outcome (2026-09-25):** both preconditions held — the GPU solve is PCG with the
  preconditioner applied as an opaque `z = M⁻¹r` (`cg_gpu.cpp`), and Ubuntu's glslang 16.0.0
  regenerates all 24 committed shaders byte-identically to the 16.3.0 reference, so the drift
  guard stays valid across both boxes. Two refinements landed: (a) the true operator lives in
  **three** fine kernels, not one — `cg_stencil`, `cg_init_residual`, `cg_true_residual` — so all
  three got `_gf` siblings (bindings 21 `GF`, 22 `DIAGT`; scalar `.spv` untouched; `gfActive` is
  part of the arena key); (b) on a per-face arena binding 5 (`DIAG`) carries the **scalar-family
  diagonal** `G·deg + ΣhA (+ mC)` (`AssembledSystem::diagScalar`) so MG/Chebyshev/Jacobi operate
  on a consistent SPD scalar system and every coarse diagonal stays positive even when a TIM face
  makes `Gf ≪ G`; the fine kernels read the true diagonal from `DIAGT`. Chebyshev's λmax = 2
  Gershgorin bound holds for any `Gf ≥ 0` unchanged. Measured cost of the inexact preconditioner:
  the two-dies demo went from 219 to 259 CG iterations (+18 %) on the CPU; GPU parity 6e-6 K.
- **D-E13-7 Materials per body (P1).** `material {k, density?, cp?}` per body (Si die, Cu IHS…);
  absent ⇒ inherits the plate material — the E8 "same plate k" rule
  (`contact_materials.hpp:110-114`), which is exactly what P0 does. Transient gets per-cell `rhoCp`
  alongside per-face `G` (the same shape of change; `transient.cpp:179` applies one scalar today).
- **D-E13-8 Multi-GPU servers are loops of plates, not one giant grid.** A monolithic cold plate
  under several dies is one plate with N bodies (P0/P1). A manifold feeding N plates is **P2 in
  `coupled/`** — never `plate/` (layering rule): `LoopSpec.evaporators[]` (series stations
  carrying `Pe`/quality along the path; parallel branches with a secant-to-common-ΔP split, the
  `libs/plate/src/channels/flowSplit.cpp` precedent), per-evaporator `LoopResult` state (today
  scalar `Pe/Te/massFlow/Qevap`, `types.hpp:597-608`), `withImposedLoad` taking a vector of Q
  (`coupled_internal.hpp:77-86` writes one scalar today), and the stage-2 solve-for-power search
  generalized to a vector or a scalar total with a fixed split. Each plate keeps its own grid;
  coupling is through the loop. This bounds cell count and keeps per-plate determinism intact.
- **D-E13-9 Design-file contract.** Stay on **v5** — additive optional keys, the
  `floodVaporH` / `ihsBlock` / `tim1R` precedent (`libs/core/src/design_file.cpp:306-334`).
  Readers finite-validate; malformed ⇒ block absent with a warning; present-but-wrong-type rejects
  the block (the E12γ preserve rule, `design_file.cpp:370-390`). The writer
  (`loadMapToOjson` / `patchPlateDocumentSection`, `libs/app/src/app_state.cpp:71-105, 1966-1975`)
  emits present-IFF-set in a fixed key order; unknown keys survive round-trip. Web preserves both
  blocks raw and does not execute them; the load-map editor is unchanged. Adopt the new block in
  golden `system_test.cpp buildInput` (`:63-92`) when native-owned goldens are added.
- **D-E13-10 Determinism and gates.** Grep guards unchanged (no `rand`/`chrono`/
  `hardware_concurrency` in `plate/`, `conduction/`, `coupled/`). D-N5 thread-count byte-replay:
  any new reduction uses the fixed-shape pattern (`cg_cpu.cpp:2-58`). **No `*_ENGINE_VERSION` bump
  in P0** (no existing lane changes numerically); P1 bumps the plate lane iff the scalar-G fast
  path is proven bit-identical — anything else is a regression. New goldens are **native-owned**
  (`native/tests/fixtures/`, `expected/native-transient/`-style) and are *not* registered in
  `native-ownership.json` (retired but still fail-closed; additive-only). New warning codes go in
  `warnings_registry.cpp`. `types.hpp` still carries an [F] freeze from the mirror era
  (`types.hpp:4-5`); under the 2026-08-04 policy native owns its types — confirm at adoption, else
  new types live in `cryo/plate/source_body.hpp`.
- **D-E13-11 Open-source trajectory.** E13 is closed/native by construction (the OSS cut ships
  `src/` only; `scripts/export-web-core.mjs:6-60`). If source bodies are part of the open-source
  pitch, the web implementation is its own later epic under web gates — `fdm.ts` already
  anticipates a per-cell k ("harmonic averaging … kept so a per-cell k would slot in cleanly",
  `src/engine/plate/fdm.ts:1-19`) and the E9 preserve-then-execute pattern is the on-ramp.

## Lanes

- **P0 — geometry (the vertical slice).** D-E13-1/2/3/5/9/10, interfaces as decoration
  (D-E13-4 P0). Zero operator change, no shader work. Acceptance: (i) all existing goldens
  byte-identical; (ii) power conservation `Σ_in = Σ_Robin + excludedPower` on a body case;
  (iii) 1-D slab analytic check — box body of height h, uniform q‴, plate k: internal
  `ΔT = q‴h²/(2k)` — within the CPU tolerance tier; (iv) thread-count byte-replay on a body case;
  (v) GPU-vs-CPU within the existing tolerance on the same case; (vi) two dies with different R″
  under one plate rank by junction temperature.
- **P1 — materials + in-matrix interfaces.** D-E13-4 (in-matrix), 6, 7; preconditions in
  D-E13-6. Acceptance adds: the `Gf` branch with all-equal k agrees with the scalar-G branch within
  the 1-ULP tolerance tier (the fast path itself stays scalar), and a two-material 1-D
  series-resistance analytic check (Si / TIM / Cu).
  **Delivered 2026-09-25** (`docs/design/e13-source-bodies-status.md`): the Si|Cu+TIM column is
  exact to 1e-6 K cell-by-cell; uniform `cellK` matches scalar-G to 1e-6 K; interfaces-only and
  uniform-cellK+interfaces are bit-identical; thread-count byte-replay holds; the AssemblyCache
  rebuilds `Gf` from values on a topology hit; GPU vs CPU ≤ 1e-3 K on the column and a TIM-plane
  slab with byte-rerun and scalar→per-face→scalar arena switching; the silicon-die layer-mean
  analytic (9.259 K) holds to 5 mK; the full battery is byte-identical with bodies absent. Scope
  note: bodies in the transient march are REFUSED (`TRANSIENT_UNSUPPORTED_MODE`) — P0 would have
  placed them but silently dropped their heat; body transients + per-cell ρcp (`ConductionProblem::
  cellRhoCp` is already plumbed) are the recorded follow-up.
- **P2 — loops of plates.** D-E13-8 in `coupled/`, AMENDED 2026-09-25 — see the amendment
  section at the end of this document (D-E13-8 amended + D-E13-12..22, the P2 and P2-GUI lanes with
  their acceptance lists). The original one-line acceptance ("a series loop of two identical plates
  puts the downstream plate hotter by exactly the coolant rise; a parallel split conserves flow and
  equalizes ΔP") is realized as P2 acceptance (vi)/(viii)/(ix) there.
- **P3 (out of scope, recorded).** Non-uniform / octree grid — the honest fix for thin dies at
  plate-scale domains.

## Risks and model boundaries

- **Cell count.** On a uniform grid a 0.8 mm die needs `dx ≤ 0.4 mm` to be ≥ 2 layers (the E8
  `addedLayers ≥ 2` rule, `simulate_prep.hpp:397`); at plate scale (300 × 200 × 10 mm) that is
  ~12 M cells — over today's soft caps (`MAX_TOTAL_CELLS 2.5M`, `MAX_SOLID_CELLS 600k`, both
  overridable, `voxelize.hpp:25-31`) yet far under the `int32` structural limit and trivial for the
  GB10's 128 GB. E13 raises the native-lane defaults deliberately (an adoption decision) and warns
  `SOURCE_BODY_TOO_THIN` when `h < 2·dx`. The real fix is P3.
- **Physics of P0.** Bodies at plate k over-spread a Si die (~150 vs. ~390 W/m·K) and interfaces
  are not in the field. P0 is a *geometry* milestone and says so in its results
  (`bodyResults.fidelity: "p0-decoration"`), not a fidelity claim.
- **P1 iteration cost.** A scalar-G preconditioner on a strongly heterogeneous field (TIM faces are
  orders of magnitude lower conductance) may cost iterations; mitigation is restricted-conductance
  MG later, never a looser tolerance.
- **Determinism traps.** Any change to summation order in `assemble` or the stencil changes bytes —
  hence the separate scalar-G branch (D-E13-6) and the byte-replay gates (D-E13-10).
- **Shader toolchain.** P1 needs glslang; the arm64 box consumes committed `.spv`.
- **Process.** The `types.hpp` freeze and the retired-but-enforced ownership manifest are both
  resolved by explicit adoption decisions, not worked around.

## Non-goals (E13)

Web execution of bodies; non-uniform grids; radiation or convection inside package cavities; a
package/substrate parametric library (a later `parts-db` lane); modeling the die-height gap as
geometry (it is an Interface property by decision).

## Amendment 2026-09-25 — P2 loops of plates + PlateLab 3-D load GUI (branch `feat/e13-p2-loops-gui`)

Adoption gate: merge of `feat/e13-p2-loops-gui` (stacked on #69). Synthesis of three designs; the arch design is the spine (types in a plain cryo_core header, entry point in cryo_coupled, a CoolProp-free split header, sole-owner work packages), with the physics design's bookkeeping/(g) assessment and the GUI design's authoring rules grafted. Every line cited below was re-verified on the branch.

- **D-E13-8 (amended 2026-09-25) Multi-GPU servers are loops of plates — realized as a native-only coupled/ entry point; the cycle keeps ONE lumped evaporator.** The original sketch (`LoopSpec.evaporators[]`, per-evaporator `LoopResult` state, a vector `withImposedLoad`, a vector stage-2 search) is WITHDRAWN: the cycle residual is on total Qevap (`libs/cycle/src/singleStage.cpp:120-123`), `validateSpec` hard-requires exactly one evaporator (`cycle.cpp:99-125`), `withImposedLoad`/`kColdLoopIndex` are byte-frozen by the SEVEN plate-coupled goldens (`validation/golden/native-ownership.json:184-217`; the `types.hpp:224/263` "five/six" ledger text is stale), and any LoopSpec/LoopResult key moves json_adapters, `cycle_demo1 --check-spec` and the web twin. P2 = `cryo::coupled::runPlateLoop` (`native/libs/coupled/include/cryo/coupled/plate_loop.hpp`, the `transient_pool.hpp` no-web-twin precedent) over a "branches of series stations" spec, marching the coolant state (P, h, ṁ) through plates via `cryo::plate::simulatePlate` and rewriting each station's coolant inlet (the carryJetSpec "coupled rewrites cycle-derived quantities into concrete plate inputs" rule, `types.hpp:996`). `coupled.cpp` and `coupled_internal.hpp` stay textually untouched. Cycle coupling stays scalar and app-side: INTO the loop = `loops[0].massFlow` + state point '4' (P, h) + `loops[0].Te` (the FromCycle rule, `app_state.cpp:1812-1832`); OUT = `Q = totalDuty`, `evapDP = dPCommon` into the single coldplate node (`applyPlateToLoop` shape, `:1979-1993` → `compile.cpp:376` → `loopModel.cpp:214-217`). `plate/` never learns about loops. **SUPERSEDED in its web-twin clause** — under the 2026-08-04 policy of record this document's own header cites, a LoopSpec/LoopResult key move requires no web twin and `--check-spec` parity survives at most as a read-compatibility smoke test rather than a gate; see `CLAUDE.md` § "Open core / closed native" and `docs/PLAN-v2.md` Amendment 2026-08-04.
- **D-E13-12 Topology: parallel branches of series stations; no graph in P2.** `PlateLoopSpec { inlet, branches[]{ id, stations[]{ id, PlateSimInput } }, e0Reference, split }`. One branch = pure series; N × 1 = parallel manifold; N × M = tray-per-branch. Every branch shares the header state (the `couple.cpp:258-259` common-header assumption lifted one level); header/branch tubing ΔP (the `lineLoss.hpp` primitives) and nested manifolds are recorded extensions that add optional branch fields without breaking the block. A graph would need a manifold/collector PartKind, a relaxed `onConnect` and new pin geometry (`compile.cpp:466-473`, `builder_layout.hpp:144-146`) — an epic, not P2. Station ids are ASCII `b{i}s{j}` (1-based) — they appear in dumps and warnings.
- **D-E13-13 Station thermodynamics and energy bookkeeping.** State carrier `CoolantState{P, h, T, x?, clamped}`, one fluid and one phase per loop (`LoopPhase::TwoPhase|SinglePhase`). Derived T/x: TwoPhase from `SatInterp::at(P)`: `x = (h - hF)/hfg` UNCLAMPED, `T = Tdew` for `0 \leq x < 1`, `Tdew + (h - hG)/cpG` for `x \geq 1` (the `couple.cpp:600-603` mixed-exit rule), `Tbubble - (hF - h)/cpF` for `x < 0`; SinglePhase T = `LiquidInterp::TfromH(h)` at the table pressure. STATION 1 uses the AUTHORED inlet temperature VERBATIM when `inlet.temperature` is present (never T(h(T)) through a Fritsch–Carlson round trip) — the N = 1 identity argument (D-E13-20). Rewrite on a copy (`warmStart` always reset — cold, the R2 controller-owns-warmStart rule): channels station ⇒ `refrigerant = loop fluid`, `mdotTotal = ṁ_branch`, `inletPressure = P`, `inletEnthalpy = h`, `inletQuality.reset()`; TwoPhase loop ⇒ `phase.reset()`, `inletTemperature.reset()` (absent ⇒ the byte-identical E1 path); SinglePhase loop ⇒ `phase = SinglePhase`, `inletTemperature = T` (the prep layer would otherwise clobber h — `solver_thread.cpp:66-77, 275-279`; no plate/src consumer reads `inletQuality`, verified by grep). E0 station ⇒ `Tcoolant = Tref`, `Tref = T_in` (`E0Reference::Inlet`, DEFAULT) or `(T_in + T(P, h_in + Q_est/ṁ))/2` (`Mean`, option — physically better for a warming coolant under the single Robin T of `simulate_prep.hpp:746-748`), Q_est = Σ finite positive rect power + Σ body power. Duty = `channels->duty` | `totalPower` (appliedPower — INCLUDES bodies, `simulate_prep.hpp:825-834`, net of dropped/excluded power). Advance: `h_out = h_in + duty/ṁ` (NEVER `mixedExitEnthalpy`, which is the ACCEPTED rung's lagged march exit — `couple.cpp:594-599` vs `finalDuty.duty` `:612` — up to Q_TOL_REL = 1 % apart), `P_out = P_in − (channels ? totalDP : 0)` (`pMix` is computed and dropped, `:600`). `energyBalance.Qout` is NOT a coolant duty (it sums ambient Robin faces, `simulate_prep.hpp:184-188`): an E0 station with a valid ambient BC books its ambient loss to the coolant and says so (`LOOP_STATION_AMBIENT_BOOKED`, info). A two-phase E0 station sees Tdew(P) with zero ΔP ⇒ no rise (x rises); the loop card says so.
- **D-E13-14 Property tables are the CALLER's; the lane is CoolProp-free given tables; TwoPhase + SinglePhase in P2, Supercritical P2b.** `runPlateLoop(spec, PlateLoopTables{sat?, liquid?}, backend, onProgress, shouldCancel)` mirrors `simulatePlate`'s table argument (`simulate.hpp:30-36`). `cryostudio::preparePlateLoopRun(PropsAPI&, spec)` (in `solver_thread.{hpp,cpp}` beside `preparePlateRun` — the only TU that owns `buildAppLiquidPropTable`, anonymous-namespace at `solver_thread.cpp:185-237`) builds ONE table set per loop: TwoPhase ⇒ `buildSatTable(props, fluid, 0.4·P_in, 1.6·P_in, 128, warnings)` (Full columns — exactly `prepareChannelsRun`, `:37-58`; pressures only fall along a path and the march floors at `table.P[0]` with `CHANNEL_MARCH_PRESSURE_FLOOR`), and resolves an authored quality as `h = hF + clamp(x,0,1)·hfg` off that table's `SatInterp` at P_in (`:66-70` verbatim); SinglePhase ⇒ `buildAppLiquidPropTable(props, fluid, T_in, T_in + max(10, 1.5·N_br·ΣP_all/(ṁ_total·cp(T_in))), P_in)` (the `kSpMinSpanK`/`kSpRangeMargin` policy widened by the branch count because the whole longest chain at the equal split must fit, not one plate's `dTest` `:262-272`), then `inlet.enthalpy = table->h.front()` (the `:278` rule — a 1×1 SinglePhase channels loop builds the identical table and h). Supercritical refuses (`LOOP_SPEC_INVALID`) — the sc table is single-pressure and EXPERIMENTAL (D-E7-25); recorded P2b. Any interpolator clamp while resolving a state ⇒ `LOOP_TABLE_RANGE` (warn) + `CoolantState.clamped`. A test may hand-build a synthetic constant-cp `LiquidPropTable` (`h = cp \cdot (T - T0)`) for an EXACT analytic rise.
- **D-E13-15 Parallel split: one full branch evaluation per branch per iteration, secant slopes seeded by an exponent model; strict-negative Ledinegg; spread tolerance 1e-2; cold evaluations.** New header-only, CoolProp-free `coupled/src/plate_loop_split.hpp` (never a fourth verbatim copy of `flowSplit.cpp`, whose constants/iteration counts are golden-pinned). Constants: damping 0.7, clamp ±50 %, floor `0.02 \cdot \dot{m}_{total}/n`, cap 12 (never adaptive), seed exponent n = 1.75 (Blasius class), secant only when `\lvert \Delta \dot{m}_i \rvert \geq 0.05 \cdot \dot{m}_i` (else the seed model at the current point — each ΔP is a Picard CHT accepted at Q_TOL_REL = 0.01 / W_TOL_K = 0.05 K, `couple.cpp:43-44, 474`, so a secant over a 1 % step would be noise), slope floor `1e-9 \cdot \max(\Delta P, 1)/\dot{m}`, **default spread tolerance 1e-2** (a loop tolerance tighter than the evaluator's own 1 % consistency is fiction; the analytic mock gates pass a tighter tolerance through `SplitOptions`). `ledinegg` is set only for a STRICTLY negative slope (s == 0 is flat, not Ledinegg — this is the fix all three designs missed: `flowSplit.cpp:108-118` forms slopes BEFORE the spread exit and flags s ≤ 0, so an all-E0 manifold with ΔP ≡ 0 would flag Ledinegg spuriously). All ΔP == 0 at the first evaluation ⇒ `noHydraulics`, converged at iteration 1 on the equal split, `LOOP_SPLIT_NO_HYDRAULICS` (info). PRE-update exit; cap break keeps the last evaluation; exact-mass rescale in the flowSplit order; n == 1 ⇒ zero iterations, one evaluation. Cold plate evaluations every iteration (channels stations never consume `warmStart` — only `simulate.cpp:470-474` E0 and `flooded.cpp` do — so warm start buys nothing for the expensive stations; recorded follow-up). `shouldCancel` is polled BEFORE every plate solve; `plateSolves` counts evaluator calls (realized-value pin).
- **D-E13-16 Public surface, layering, version, provenance, warnings, fixtures.** Types in NEW `native/libs/core/include/cryo/plate_loop.hpp` (cryo_core: `PlateLoopSpec/Tables/Result`, `PLATE_LOOP_ENGINE_VERSION = "plate-loop-0.1.0"`) so cryo_app authors the spec and holds the result without linking the CoolProp-gated cryo_coupled (`libs/app/CMakeLists.txt:80-82`); the [F]-marked `types.hpp` is untouched (D-E13-10's "else a separate header" clause). Entry point + `runPlateLoopWith` (evaluator-injection seam, the stage1_cancel precedent) in cryo_coupled. NO `COUPLED_ENGINE_VERSION`/`NATIVE_ENGINE_VERSION` bump (movement ledger: nothing shipped moves; the 7 coupled goldens are the byte proof); `engineVersion` stamped on `PlateLoopResult` ONLY, never into `ResultProvenance` (web caseRunner gate `caseRunner.ts:246/269`); station `plate.provenance` untouched. Warnings registered in `warnings_registry.cpp` with anchor `"native plate_loop.cpp"`: `LOOP_SPEC_INVALID`{crit}, `LOOP_TABLE_MISSING`{crit}, `LOOP_STATION_UNSUPPORTED`{crit}, `LOOP_STATION_FAILED`{crit}, `LOOP_SPLIT_NOT_CONVERGED`{warn}, `LOOP_LEDINEGG_RISK`{warn}, `LOOP_FLOW_MALDISTRIBUTION`{info,warn}, `LOOP_SPLIT_NO_HYDRAULICS`{info}, `LOOP_TABLE_RANGE`{warn}, `LOOP_STATION_AMBIENT_BOOKED`{info}, `LOOP_STATION_DUTY_REVISED`{info}, `LOOP_STATION_ENTHALPY_MISMATCH`{info}, `LOOP_STATION_FLUID_OVERRIDDEN`{info}, `LOOP_EXIT_SUPERHEATED`{info}. Loop warnings live on `PlateLoopResult.warnings`; station warnings stay on each `plate` (never merged). Fixtures: CoolProp-FREE cases only as native-owned module fixtures under `native/tests/fixtures/modules/plateLoopSplit/` and `modules/plateLoop/` (schema `cryobench-module-golden-v1`, `"engine": {"plateLoop": "plate-loop-0.1.0"}`); CoolProp-seeded real-plate values are REALIZED on first run and pinned INLINE in the test at the 1e-6 rel tier with exact ints/bools + bit-identical rerun (a JSON fixture would promise a byte-exactness the DGX libm cannot). NEVER under `validation/golden/cases` (fail-closed ledger, `golden.cpp:192-236`). A numeric move of the lane ⇒ `plate-loop-0.2.0` + fixtures in the same change.
- **D-E13-17 Design-file `plate.loop` at the app seam; identical plates × per-station power scale; a separate Run path.** `PlateLabState.loop : std::optional<PlateLoopUI>` (`cryo/app/plate_loop_config.hpp`, plain types — the `plate_transient_config.hpp` precedent), PERSISTED as plate-section key `loop` written by `plateSectionToOjson` after `interfaces` and before `transient` (`app_state.cpp:549-569`), patched by `patch.object(desired, "loop", patchLoop)` between `"interfaces"` and `"transient"` (`plate_document_patch.cpp:391-393`), read straight off the document beside `transient`/`jet` (`:2129-2134`; cryo_core's `PlateView` cannot model coupled types), load-authoritative (absent CLEARS), cleared by presets (`:1366-1369`), malformed ⇒ absent. Present-IFF `plate.loop.has_value()` (the jet rule). Shape: `{enabled, branches, stationsPerBranch, inlet:{source:"fromCycle"|"manual", fluid, phase:"twoPhase"|"singlePhase", mdotTotal, pressure, quality, temperature}, e0Reference?:"mean", powerScales?:[...]}` — every manual inlet key persists regardless of `source` (the PlateChannelsUI discipline), `e0Reference` present-IFF `mean`, `powerScales` present-IFF any ≠ 1 (branch-major). The inlet is EXPLICIT (not derived from the channels card): an E0 water loop with channels disabled would otherwise be authored on a greyed card and the SinglePhase channels branch hard-codes "Water" (`app_state.cpp:1779-1791`). FromCycle ⇒ `loops[0].refrigerant/massFlow` + p4 `P/h` + `temperature = loops[0].Te` (TwoPhase). Stations are instantiated from the SINGLE plate document (`instantiateLoopStations(plateInput(), ui)`: `powerScale` multiplies rect AND body powers); per-station documents are P2c. Run affordance: a NEW `AppState::beginRunPlateLoop()` / `finishRunPlateLoop()` / `failRunPlateLoop()` under the same `EngineJobKind::Plate` admission and `activePlateInputRevision_` gate; `beginRunPlate` and `PlateRunRequest` are untouched (absent ⇒ byte-identical trivially); a NEW `SolverThread::submitPlateLoop`/`takePlateLoopResult`/`requestPlateLoopCancel` mailbox; a NEW full-width "Run loop" button in the Loop card (the parity-gated "Run plate sim" label and `canRun` at `controls_panel.cpp:1049-1050` stay untouched). `finishRunPlateLoop` publishes `plate.loopResult`, selects the HOTTEST station (argmax `Tmax`, ties lowest index) and aliases `plate.result` into it (`shared_ptr` aliasing constructor) with a PER-STATION presentation provenance (the station's SCALED rects — else junction/contact rows print the template's powers); `selectLoopStation(i)` re-points without a re-solve; a plain `finishRunPlate`/`failRunPlate` CLEARS `loopResult`. `applyPlateLoopToLoop()` (separate function; refusal strings byte-verbatim from `applyPlateToLoop`) writes `Q = totalDuty`, `evapDP = dPCommon`. `AppState::loopRunBlocker()` names why a loop cannot start (no `plate.loop`, disabled, no mesh, FromCycle without a solved cycle, channels enabled but unresolved, flooded/bath mode) — the card shows it as an advisory, the run refuses.
- **D-E13-18 GUI source bodies: authored in the load-map card; advisories, never disabled controls; body-material catalog; `\Sigma power` mirror includes bodies; empty ids normalize; move-only drag.** A "3-D source bodies" list after the rect footer (`loadmap_editor.cpp:1024-1029`, before the structural apply `:1035`) under its OWN `PlateDraftDomain::LoadMapBodies` with `PushID(generation)` (the `:503-506` idiom; the domain-less IHS drafts at `:438-498` are NOT copied). Pure helpers in `cryo/app/loadmap.hpp` after `applyIhsBlock` (`:236`) — `defaultSourceBody`, `withBodyGeom`, `centerSourceBody`, `withDuplicatedBody`, `renameSourceBody` (carries the interface, the F-6 rename-carry rule), `withRemovedBody`, `normalizeBodyIds` (empty ⇒ next free "die N" — `design_file.cpp:349-353` drops the WHOLE block on one empty id), `bodyInterfaceView`, `withBodyInterface` (canonical-absent: R″ == 0 ∧ no TIM ⇒ erased), `withBodyMaterial`, `totalPlatePower(sources, bodies)`, `applySourceBodies`/`applyInterfaces` (replace, `markPlateInputChanged()` exactly once, mirror `totalPlatePower` into the FIRST linked coldplate Q — `applyLoadSources` adopts the same mirror; identical while bodies are empty), `LoadMapBodyDrag` (move only, snap+clamp like Move, no grip/selection). `LoadMapPaintKind::Body` painted between Ihs and Source via a NEW 5-arg `loadMapPaintPlan` overload (the 3-arg one forwards, so `loadmap_test.cpp:512-530` stays). Engine refusals are PRE-SOLVE ADVISORY TEXT naming the code (`sourceBodyModeNote` etc. in `plate_panel_model`, the `jetFromCycleDriveNote` rule `:576-599`); controls stay enabled (the disable-with-reason class was retired, `loadmap.hpp:215-217`; refusals land in `PlateResultsFailedView`, `results_panel.cpp:224-232`). NEW `cryo/app/body_material.hpp` `BodyMaterialKind{Inherit, Copper, Aluminum, Silicon, Custom}`; Silicon classifies on case-insensitive name "silicon" AND k == 150 and WRITES `{"name":"silicon","k":150}` byte-equal to `native/tests/fixtures/plate-e13-two-dies-p1.design.json:37,47`; `PlateMaterialKind` (`plate_material.hpp:12`, web-mirrored) untouched. A "TIM layer" checkbox seeds BOTH `timThicknessMm` and `timK` so `SOURCE_BODY_TIM_IGNORED` is unreachable from the GUI. Per-body result rows present-IFF `result->sourceBodies` (tooltips name only fired codes via `hasWarning`). 3-D: per-body 12-triangle boxes as OWNED tinted `CadSurfaceRef`s through a NEW `buildCadPlan` overload (`CadSurfaceRef::tint` optional; absent ⇒ `kCadColor`/opacity byte-identical, so every `render3d_test` pixel probe stays); `cadPreviewBounds` extended by the tallest body. The gated preset hint (`geometry_panel.cpp:140-143`) stays byte-verbatim; a native-only SECOND hint line names bodies/interfaces/loop.
- **D-E13-19 Web preserve-raw for `sourceBodies` / `interfaces` / `loop` (corrects D-E13-9).** D-E13-9's sentence "Web preserves both blocks raw" and the status row are FALSE today: `grep -rln sourceBodies src` is empty and `designFile.ts:576-606` serializes a fixed key list. A strict clone of the `transientRaw` pattern at its six sites (`designFile.ts:40-53, 489-491, 545-549, 594-598`; `plateInput.ts:287-293`; `designAdoption.ts:56-59`; `plateSlice.ts:213-219`): `sourceBodiesRaw`, `interfacesRaw`, `loopRaw` captured on parse, re-emitted in the native writer's order (after `ihsBlock`: sourceBodies, interfaces, loop, transient), cleared by preset apply, never executed. Comments in `src/` cite "the closed-source native app's writer" — never a `.cpp/.hpp`, `native/` path, `cryo::`/`app::` scope, `docs/` path or `PLAN-*.md` (`scripts/export-web-core.mjs:1330-1348` hard-fails).
- **D-E13-20 N = 1 / absent ⇒ byte-identical — the proofs.** (a) Nothing existing calls the lane and `beginRunPlate`/`PlateRunRequest`/`applyPlateToLoop`/`finishRunPlate` are textually unchanged except a reset of a new field ⇒ every existing golden and CLI dump is bit-frozen by construction; gated by the unchanged battery + `git diff --stat main..HEAD -- native/libs/plate native/libs/cycle native/libs/conduction native/libs/coupled/src/coupled.cpp native/libs/coupled/src/coupled_internal.hpp native/libs/core/src/json_adapters.cpp native/libs/core/include/cryo/types.hpp` EMPTY. (b) A 1×1 TwoPhase channels loop is BYTE-IDENTICAL to the plain channels run: same `buildSatTable` band/knots/columns, same `hF + x·hfg` resolution, the rewrite writes exactly the prepped (ṁ, P, h) and clears `inletQuality`, which no plate/src consumer reads. (c) A 1×1 SinglePhase E0 loop under `Inlet` with an authored temperature is BYTE-IDENTICAL to the plain plate: `Tcoolant = T` verbatim. (d) A 1×1 SinglePhase channels loop is byte-identical (same table band ⇒ same `h.front()`). (e) A FromCycle two-phase E0 station-1 uses `Te` verbatim ⇒ identical to the plain FromCycle plate; downstream stations are table-derived (tolerance tier). Series exactness: the E0 Robin problem is A·T = b with A independent of Tcoolant and b linear in it, the CG start `x0 = ΣhA·Tf/ΣhA` (`assemble.cpp:476-484`) shifts with the reference, so two identical stations differ from an exact shift only by round-off (≈1e-10 K) before the f32 publish (`types.hpp:1380`; `simulate_prep.hpp:142`, ulp ≈ 3e-5 K at 300 K) — the field gate is 1e-4 K absolute, scalar gates are realized-and-pinned (ceiling 1e-6 K). Warm-start chaining of a downstream station from the f32 field is NOT bit-exact by construction (`cg_cpu.cpp:268-271` returns 0 iterations only when the initial relative residual ≤ 1e-6) — rejected; cold path only.
- **D-E13-21 Bodies under channels (open question g): assessed, P2c.** The refusal (`simulate_prep.hpp:496-505`) is a pure guard; past it prep already augments the grid, scatters body power into `p.neumann`/`p.appliedPower` (`:825-834`) and builds `cellK`/`interfaceFaces`, and `simulate.cpp:370-378` forwards them — the arch design's claim that E1 "never consumes prep.neumann" is WRONG (`couple.cpp:388/506 problem.neumann = args.neumann`; `q0` from `args.appliedPower`, `:228-229`). What actually breaks: (1) `collectBoundaryFaces(gridView, cls, InternalChannels)` WITHOUT `baseLayers` at `couple.cpp:129`, `singlePhase/couple.cpp:119`, `supercritical/couple.cpp:129` (vs `simulate_prep.hpp:707` passing `p.addedLayers`) ⇒ body side/bottom faces and the lifted plate bottom become `exteriorUnwetted` and get the AMBIENT Robin (`couple.cpp:281-285`); (2) six scalar `problem.k = input.material.k` sites with no `cellK`/`interfaces` (`couple.cpp:386`, final polish `:504`; sp `:348/~460`; sc `:386/~498`) ⇒ P1 materials/TIM silently dropped (violates D-E13-3); (3) three `finalizeResult` calls without `bodyTracks` (`simulate.cpp:306, 356, 401`) ⇒ no per-body readout. Unaffected: port resolution in world coords, geodesics/bins (void components), duty extraction, the rect-over-body refusal. Fix = `CoupleArgs::{addedLayers, cellK, interfaces}` + `&prep.bodyTracks` at the three sites, all gated on `prep.bodiesActive`/defaulted fields ⇒ E1/sp/sc goldens byte-identical; ~150 lines + one module fixture + a cellK-vs-scalar parity check. Sequenced as a small stacked PR right after P2 (the channels-station tray with dies IS the product story); flooded/bath/TEC/IHS/solveFor refusals stay.
- **D-E13-22 Recorded follow-ups.** P2b: N plates in one flooded pool (a shared-Pe topology inside `runCoupledPlate`'s stage-2 search: per-plate warm fields/snapshots `coupled.cpp:917-928`, Σ over plates at every Qtotal site `:844-845, 977-978, 992-994, 1169-1170`, `acceptFeasible` ∧ over all plates — a coupled-0.10.0 event regenerating 7 goldens via the web generator); Supercritical loops (the `ScPropsSource` adapter code motion); warm start across split iterations (measure first); body drag resize/marquee membership; body transient (`cellRhoCp` plumbed). P2c: bodies under channels (D-E13-21); solve-for over a loop (a new orchestrator over `runPlateLoop`); per-station plate documents; graph topology; header/branch tubing ΔP.

### P2 lane — loops of plates (`coupled/`, app, CLI)

Acceptance:
(i) Byte freeze: the full ctest battery is green except the pre-existing `cryostudio::solver_thread` CHF drift; the D-E13-20 diff list is EMPTY; the P1 demo dump (`--open native/tests/fixtures/plate-e13-two-dies-p1.design.json --plate-use-sample --run-plate --dump-plate-json`) is byte-identical before/after the branch; `coupled::coupled_golden` (7 cases), `coupled::coupled_parallel`, `plate::system`, `cryostudio::plate_e2e_ui`/`plate_e2e_flooded`, `cycle_demo1 --check-spec` pass unchanged.
(ii) Split algorithm (`coupled::plate_loop_split`, builds WITHOUT CoolProp): `listModuleCaseIds("plateLoopSplit").size() == 4`; `two-identical`: iterations 1, spread 0.0, ratio 1.0, mdot exactly equal halves; `three-asym-powerlaw` (ΔP_i = a_i·ṁ^1.8, a = [1e8, 1.5e8, 2.5e8], ṁ = 0.05, spreadTol 1e-6): iterations EXACT per fixture, mdot/dP/dPCommon/spread/ratio ≤ 1e-9 rel of the fixture, converged true, ledinegg false, |Σṁ − ṁ| ≤ 1e-12 rel, every (m_i/m_j)^1.8 within 1e-4 of a_j/a_i (analytic cross-check); `ledinegg-nshape` (the `flowSplit_test.cpp:231-237` N-shape mock): converged false, iterations 12, ledinegg true, ratio ≤ 1e-9 rel; `no-hydraulics` (ΔP ≡ 0, n = 3): iterations 1, converged true, ledinegg FALSE, noHydraulics true, equal thirds exactly; every case rerun with a fresh evaluator is bit-identical.
(iii) Lane mock gates (`coupled::plate_loop`, `runPlateLoopWith`, no CoolProp calls): `plateloop-two-asym-analytic` (evaluator returns a channels result with dP = a_b·ṁ^1.75, a = [1e8, 2e8], duty 100 W, ṁ_total 0.03, spreadTol 1e-6): converged ṁ within 1e-5 rel of ṁ1 = 0.017932393838919 / ṁ2 = 0.012067606161080 (ratio 2^(1/1.75) = 1.4859942891369484), |Σṁ − 0.03| ≤ 1e-12·0.03, splitIterations EXACT per fixture, `plateSolves == 2·splitIterations`, rerun bit-identical; all-E0 manifold (mock dP 0, 2 × 1): splitIterations 1, spread 0.0, converged, ledinegg false, mdot equal halves, exactly one `LOOP_SPLIT_NO_HYDRAULICS` (order-normalized multiset compare); cancel predicate tripping before the 4th solve on a 1 × 4 series: `cancelled == true`, `ok == false`, `error == "cancelled"`, `plateSolves == 3`, three station results retained; station failure (mock `ok = false` at station 2): `LOOP_STATION_FAILED` once, `ok == false`, `plateSolves == 2`.
(iv) 1×1 TwoPhase channels identity (CoolProp, `validation/designs/plate-e1-sample-r134a` plate: R134a, 0.01 kg/s, 3e5 Pa, x 0.2, the sample ports): `stations[0].plate.T` bitEqualF32 to `simulatePlate(prepareChannelsRun(...).input, table)`; `channels->totalDP/duty/mixedExitEnthalpy`, `Tmax`, `iterations` `==`; warning multiset + text equal; `plateSolves == 1`, `splitIterations == 0`, `splitConverged`, `spread == 0.0`, `ratio == 1.0`.
(v) 1×1 SinglePhase E0 identity (synthetic constant-cp table, sample plate, hCoolant 5000, Tcoolant 300 K authored, `E0Reference::Inlet`): `T` bitEqualF32, `Tmax`/`TbaseAvg`/`Rjc` `==`, warnings equal vs `simulatePlate(input, nullopt)` with `input.Tcoolant = 300`.
(vi) Series exact rise (synthetic liquid table h = 4000·(T − 250), Water-shaped, P 2e5; 1 branch × 2 identical E0 stations, ṁ 0.05 kg/s, 200 W each, hAmbient absent, tolerance 1e-10): `outlet.T − inlet.T` of station 1 within 1e-9 of 1.0 K; station-2 `inlet` == station-1 `outlet` on P/h/T (`==`); under BOTH references, over every finite voxel |T2[i] − (T1[i] + ΔTc)| ≤ 1e-4 K with identical NaN masks (`compareF64Arrays`, absTol 1e-4), |Tmax2 − Tmax1 − ΔTc| and |TbaseAvg2 − TbaseAvg1 − ΔTc| ≤ `kSeriesScalarTolK` (REALIZED on first run and pinned at 2× the observed value; the test also asserts observed ≤ 1e-6 K — the affine-CG ceiling — and fails loudly otherwise), |Rjc2 − Rjc1| ≤ 1e-9·Rjc1; Mean reference: Tref1 within 1e-9 of 300.5 K and Tref2 of 301.5 K (T_in 300 K, ΔTc 1.0 K); `totalDuty == 400.0` (`==`); `plateSolves == 2`; `splitIterations == 0`; rerun bitEqualF32 on both fields.
(vii) Series two-phase bookkeeping (CoolProp, 1 × 2 E1 R134a stations): `outlet.P == inlet.P − plate.channels->totalDP` (`==`), `outlet.h == inlet.h + duty/mdot` (`==`), `outlet.x` equals the test's own `(h − hF)/hfg` from a `SatInterp` on the same table (`==`), station-2 inlet == station-1 outlet (`==`), `totalDuty == Σ channels.duty` (same order, `==`), x_out values realized and pinned at 1e-6 rel.
(viii) Parallel identical (CoolProp, 2 × 1 E1): `mdot == [ṁ/2, ṁ/2]` (`==`), `dP[0] == dP[1]` (`==`), `dPCommon == dP[0]`, `spread == 0.0`, `splitIterations == 1`, converged, `ledinegg == false`, `ratio == 1.0`, `plateSolves == 2`, station fields bitEqualF32 across branches.
(ix) Parallel asymmetric REAL (CoolProp, 2 × 1 E1 with powerScales [1.0, 1.6]): |Σṁ − ṁ_total| ≤ 1e-12 rel; `mdot[1] < mdot[0]` (the hotter two-phase branch carries less); when converged every |dP_i − dPCommon| ≤ spreadTol·max(mean ΔP, 1); `splitConverged`/`splitIterations`/`ledinegg` REALIZED on first run and pinned EXACT (converged is EXPECTED true at 1e-2 — if the first run reports false, D-E13-15's tolerance is escalated before pinning, never widened silently); mdot/dP/dPCommon/totalDuty pinned at 1e-6 rel; `plateSolves == 2·splitIterations`; a second run with a fresh backend is bit-identical (fields bitEqualF32, scalars `==`, warning multiset + text equal).
(x) Refusals: FloodedPool/Bath station, `solveFor`/`flooded`/`bath` present, bodies + channels ⇒ `ok == false`, warnings == {`LOOP_STATION_UNSUPPORTED`/critical}, `plateSolves == 0`; empty branches / duplicate ids / non-positive ṁ ⇒ `LOOP_SPEC_INVALID`; the phase's table absent ⇒ `LOOP_TABLE_MISSING`.
(xi) App/design file (`app::app_state`, `app::plate_loop_config`): a design without `plate.loop` serializes byte-identical (the P1 fixture `--save-roundtrip` stays doc-preserving=1 fresh-build=1); `{enabled, 2, 2, inlet manual R134a twoPhase 0.02/3e5/x 0.2, powerScales [1,1,1.5,1.5]}` round-trips with exactly those bytes at the slot after `interfaces`/before `transient`; all-ones scales ⇒ no `powerScales` key; `e0Reference` absent unless mean; preset apply clears; `loadDesign` without the key clears a stale loop; malformed ⇒ absent; `instantiateLoopStations(2×2)` yields ids [b1s1, b1s2, b2s1, b2s2] with rect AND body powers scaled (`==` pins); `loopRunBlocker()` strings pinned; `beginRunPlateLoop()` claims the Plate job and captures the revision; `finishRunPlateLoop` on a stale revision publishes nothing; the hottest station is selected (hand-built 2-branch result).
(xii) CLI (`cryostudio::plate_e2e_loop_parallel`, `cryostudio::plate_e2e_loop_series`): two runs of `--open <fixture> --plate-use-sample --run-plate-loop --dump-plate-loop-json` exit 0 and `compare_files` EQUAL; the dump carries `result.engineVersion == "plate-loop-0.1.0"`, `plateSolves` as an integer, `branches.size()` per fixture; `plate_cli_json_test` pins the canonical key order of `canonicalPlateLoopSpecJson`/`canonicalPlateLoopResultJson`; `cli_options_test`/`headless_dispatch_test` pin the two flags route to `PlateE2e`.
(xiii) Shell: `window_async_controller_test` pins `beginPlateLoopRun` (nullopt without a loop; a submission with the token otherwise) and the completion drain calling `finishRunPlateLoop`; the loop mailbox is NOT added to the red `cryostudio::solver_thread` binary.
(xiv) Determinism: `coupled::determinism_guard` green with the new files; every CoolProp case rerun in-process is bit-identical; `CRYO_HOST_THREADS=1` vs `=4` CLI dumps byte-equal (demo evidence recorded in the status doc).
Gate: `ctest -R "coupled::plate_loop|app::(app_state|plate_loop_config)|cryostudio::(plate_e2e_loop|plate_cli_json|cli_options|headless_dispatch|window_async_controller)"` green + (i) + (xiv), run locally before any push.

### P2-GUI lane — 3-D load options + Loop card in the native PlateLab

Acceptance:
(i) `app::loadmap`: `defaultSourceBody` == {id "die 1", w 0.02, d 0.02, h 0.002, power 100, centered, material nullopt} then "die 2"; `withBodyGeom` X/Y/W/D snap+clamp pins mirror `withIhsBlockGeom`, H clamps to [1e-4, 0.05] m unsnapped; `withDuplicatedBody` x' == 0.038 for a 16 mm die at x 0.020 on a 60 mm plate, falls back to +2/+2 when it does not fit, unique id; `renameSourceBody` carries the interface (shared old id ⇒ not moved); `withRemovedBody` erases the orphan interface only; `normalizeBodyIds` fills empties with the next free "die N"; `bodyInterfaceView` effective == 17.5 for R″ 5 + 0.05 mm / 4 W·m⁻¹·K⁻¹ (via `contactLayerResistance`), first-wins, halfSpecified; `withBodyInterface` upsert keeps order, 0 + no TIM erases; `totalPlatePower` = rects + bodies; `applySourceBodies` advances `plateInputRevision` by exactly 1 and mirrors 200 + 100 = 300.0 W into the FIRST linked coldplate; `applyInterfaces` +1 and no node write; `applyLoadSources` mirror includes bodies; 5-arg `loadMapPaintPlan` order plate → IHS → body → source with exact mm values and the y flip; body drag: snap → clamp, negative delta, dead-drag guard, no selection change.
(ii) `app::body_material`: `bodyMaterialKind(nullopt) == Inherit`; `{"silicon",150}` and `{"Silicon",150}` ⇒ Silicon; `{"silicon",148}` ⇒ Custom; `bodyMaterialForKind(Silicon, _)` writes `{"name":"silicon","k":150}` (serialized bytes equal the P1 fixture's material object); every kind round-trips.
(iii) `cryostudio::plate_panel_model`: `sourceBodyModeNote` nullopt on a plain E0 plate and the pinned sentence naming `SOURCE_BODY_MODE_UNSUPPORTED` for each arm (IHS, channels, TEC, solve-for, flooded, bath) with the fixed join order; `sourceBodyRectOverlapNote` (touching edges are separate), `sourceBodyOverlapNote` (only a LATER body), `sourceBodyThinNote` (2 mm at 1 mm ⇒ none; 1.5 mm ⇒ note), `sourceBodyDuplicateIdNote`, `sourceBodyTimHalfNote` byte-pinned; wrap plans for the 5-cell body geometry row {0,0,1,1,2} at 340·us / {0,0,0,1,1} at 400·us and the interface row {0,0,1} at both, every new cell < 340.
(iv) `cryostudio::results_panel_model`: body rows present-IFF `result->sourceBodies` (present-but-empty preserved, absent ⇒ nullopt); value bytes `"<peak> peak · <mean> mean"` from a hand-built `SourceBodyResult`; the interface row present-IFF `interfaceR`; an excluded body (cellCount 0) ⇒ tone Warning with a tooltip naming ONLY fired codes; the four new `kSourceBody*` constants pass `isRegisteredCode`.
(v) `cryostudio::render3d`: `sourceBodyBoxMesh` = 12 triangles with exact world corners `[min.x + x, +w] × [min.y + y, +d] × [min.z − h, min.z]`; the 5-arg `buildCadPlan` with 2 bodies adds exactly 24 triangles as OWNED surfaces with tint present and `CadSource` unchanged; a tinted probe pixel differs from the `kCadColor` pixel while every existing untinted probe is byte-unchanged; `cadPreviewBounds` z-min lowered by the tallest body.
(vi) `cryostudio::plate_lab_view_model`: `LoadMapBodies` and `Loop` generations are independent of `LoadMapSources`; `requestPlateLoopRun`/`takePlateLoopRunRequest` drain exactly once.
(vii) `cryostudio::loop_panel_model`: `loopTopologyLabel` for 1×1/1×3/3×1/2×2 bytes; `loopInletReadout` no-cycle warning and the composed from-cycle line; `loopCostNote` 4 ⇒ none, 5 ⇒ note; `presentLoopResults` on a hand-built 2 × 2 result pins the title, row bytes, chip tones, the "(hottest)" suffix, the 7-column station cells and both mixed-exit forms; selection index clamp.
(viii) Web (vitest): `designFile`/`designAdoption`/`plateSlice` suites gain the preserve tests (verbatim capture incl. an unknown key, slot pin between `ihsBlock` and `transient`, save→load→save byte identity, absent ⇒ no key, adopt by reference, absent clears, preset clears); the P1 fixture's arrays inlined survive parse→adopt→serialize; the canonical key-order test passes untouched; `node scripts/export-web-core.mjs` sweep has zero new hard-term hits.
(ix) Manual run (owner rule): on the DGX Spark `native/build/dev-linux-gcc` open `plate-e13-loop-series-e0.design.json`, add a third die by "dup" (tiles right, no overlap advisory), see tinted die boxes pre-solve, set 2 × 2 with scales [1, 1, 0.5, 0.5], press "Run loop", watch "station b1s1 (1/4)", switch stations in the selector, apply to loop — recorded in `docs/design/e13-source-bodies-status.md` before any push.
Gate: `ctest -R "app::(loadmap|body_material|plate_geometry)|cryostudio::(plate_panel_model|results_panel_model|render3d|plate_lab_view_model|loop_panel_model|determinism_guard)"` + `npx vitest run src/store` green + (ix).

### Risks (additions)
- Cost: `\leq 12 \cdot \Sigma_{stations}` cold plate solves per loop; identical branches converge in 1 iteration; cancellation between solves, `loopCostNote` above 4 stations; warm start is the recorded optimization.
- Two-phase parallel branches inherit Ledinegg multiplicity; the split reports ONE admissible solution and flags it. The real-plate convergence at spread 1e-2 is EXPECTED, not proven — (ix) pins the realized verdict.
- `Mean` reference uses an a-priori Q_est (dropped power ⇒ `LOOP_STATION_DUTY_REVISED`); the gates use fully-placed loads.
- Memory: a `PlateLoopResult` carries N full fields; `plate.result` aliases rather than copies.
- Layering: including `cryo/coupled/plate_loop.hpp` from libs/app breaks the COOLPROP-off build — the plain core header is the app's surface.
- The linked-coldplate Q mirror now includes body power — a behavior change for a design with bodies AND a linked node (none committed).
- `cryostudio::solver_thread` is already red; the loop mailbox is covered by the CLI e2e + `window_async_controller_test`, deliberately not added there.
- Web drops the three blocks until WP-E lands — order it first or in the same PR series.

### Non-goals (P2)
Graph topologies; per-station plate documents; solve-for over a loop; flooded/bath stations; supercritical loops; bodies under channels (P2c); header/branch tubing ΔP; body resize/marquee drag; body transient.
