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
- **P2 — loops of plates.** D-E13-8 in `coupled/`. Acceptance: a series loop of two identical
  plates puts the downstream plate hotter by exactly the coolant rise; a parallel split conserves
  flow and equalizes ΔP.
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
