# E13 Source Bodies — status record

Kickoff: `docs/PLAN-E13-kickoff.md` (PROPOSED 2026-09-25). Lanes P0 and P1 implemented and
verified locally on the DGX Spark (Linux/arm64, GB10) 2026-09-25; adoption gates = merge of
`feat/e13-source-bodies-p0` (PR #68) and `feat/e13-source-bodies-p1` (stacked).

## P0 — geometry

| Item | State | Evidence |
|---|---|---|
| D-E13-1 bodies as solids in the voxel domain | done | `augmentGridForBodies` (`libs/plate/src/voxelize.cpp`), `BodyTrack` scatter through `NeumannSource` (`simulate_prep.hpp`); two-dies demo places 2×960 voxels, grid 8→10 layers |
| D-E13-2 mating plane found, not typed | done (bottom bbox plane only) | recessed/stepped ⇒ `SOURCE_BODY_MATING_NONPLANAR`, power booked; explicit `z` + per-column mating = later |
| D-E13-3 mask adjacency by construction | done | body layers `[addedLayers−h, addedLayers)` under the lifted plate; overlap ⇒ `SOURCE_BODY_OVERLAP`, never a silent drop |
| D-E13-5 absent ⇒ byte-identical; rect path frozen | done | full ctest battery 175/176 (only pre-existing `cryostudio::solver_thread` CHF drift); `plate::source_body` `absentIsAbsent` |
| D-E13-9 design-file contract (v5 additive) | done | read `design_file.cpp` (malformed ⇒ block absent); write `app_state.cpp` present-IFF-non-empty after `ihsBlock`; patch chain `plate_document_patch.cpp`; `--save-roundtrip` doc-preserving=1 fresh-build=1 |
| D-E13-10 determinism & gates | done | no `*_ENGINE_VERSION` bump; grep guards untouched; CLI byte-replay threads 1 vs 4 = MATCH; warning codes registered |
| P0 acceptance (ii)–(vi) | pass | conservation 7.9e-9; 1-D layer-mean analytic to 5 mK; byte-replay; GPU vs CPU 2.8e-7 K; two dies rank by R″ |

## P1 — materials + in-matrix interfaces

| Item | State | Evidence |
|---|---|---|
| D-E13-6 precondition: GPU lane is PCG with an opaque preconditioner | verified | `cg_gpu.cpp` outer loop; `recordPrecondApply` is a swappable recording |
| D-E13-6 precondition: shader toolchain | verified | Ubuntu glslang 16.0.0 regenerates all 24 committed `.spv` byte-identically (16.3.0 reference); `spirv_current` 27/27 incl. the 3 new kernels |
| D-E13-6 CPU fine operator | done | `ConductionProblem::{cellK, interfaces, cellRhoCp}`; `AssembledSystem::{Gf, diagScalar}`; `assemble.cpp` per-face branch (harmonic-mean faces, series TIM faces, both half-faces one double); scalar fold kept verbatim as a separate branch; `cg_cpu.cpp applyA(…, Gf)` |
| D-E13-6 GPU fine operator | done | `cg_stencil_gf` / `cg_init_residual_gf` / `cg_true_residual_gf` (bindings 21 `GF`, 22 `DIAGT`); scalar `.spv` untouched; `gfActive` in the arena key; `DIAG` carries `diagScalar` for the preconditioner (`CG_KERNELS.md`) |
| D-E13-6 preconditioner stays scalar | done | MG/Chebyshev/Jacobi kernels unchanged; λmax = 2 bound holds for any `Gf ≥ 0`; measured cost +18 % CG iterations on the two-dies demo (219 → 259) |
| D-E13-7 per-body material | done | `SourceBodySpec::material` → per-cell k over body cells (`simulate_prep.hpp`); invalid ⇒ `SOURCE_BODY_MATERIAL_INVALID`, plate k used |
| D-E13-4 in-matrix interfaces | done | `BodyTrack::interfaceR`, faces `(c, c + nx·ny)` per mating cell; `R″_eff = resistance + t/k·1e3` (`contactLayerResistance`); `SOURCE_BODY_TIM_IGNORED` for half-specified layers; drop recovered from face fluxes |
| P1 acceptance: Si\|Cu + TIM column closed form | pass | `cpu::conduction_perface` — every cell within 1e-6 K; the TIM face carries exactly `Q·R″·1e-6/dx²` |
| P1 acceptance: uniform `cellK` vs scalar | pass | ≤ 1e-6 K (tolerance tier; the fast path itself is bit-frozen) |
| P1 acceptance: interfaces-only ≡ cellK+interfaces | pass | bit-identical T + residualHistory (same `Gf`) |
| P1 acceptance: thread-count byte-replay | pass | threads 1/8/16 bit-identical (unit); CLI dump threads 1 vs 4 = MATCH |
| P1 acceptance: AssemblyCache | pass | same problem twice bit-identical on one backend; changed R″ on the same topology changes the answer |
| P1 acceptance: GPU vs CPU | pass | `gpu::cg_perface` on the GB10 — column + TIM-plane slab ≤ 1e-3 K, byte-rerun, scalar→per-face→scalar arena switching; demo |Δjunction| ≤ 6.4e-6 K |
| P1 acceptance: silicon die analytic | pass | `plate::source_body` `siDieMaterial` — layer-mean ΔT = `P·dx·(N−1)/(2·k_Si·A)` = 9.259 K to 5 mK |
| Transient with bodies | refused | `TRANSIENT_UNSUPPORTED_MODE` (P0 would have placed bodies and silently dropped their heat); body march + per-cell ρcp = follow-up (`cellRhoCp` plumbed in assembly) |
| Design file / app / CLI | done | body `material` object (plate.material adapter), interface `timThicknessMm`/`timK`; writer present-IFF-set; CLI input/result dumps |
| Web engine | preserves raw (sourceBodies/interfaces/loop) | D-E13-19 — transientRaw pattern; vitest pins |
| P2 loops of plates (`coupled/`) | not started | D-E13-8 |

Demos:
- P0: `cryostudio --open native/tests/fixtures/plate-e13-two-dies.design.json --plate-use-sample --run-plate --dump-plate-json out.json`
- P1: `cryostudio --open native/tests/fixtures/plate-e13-two-dies-p1.design.json --plate-use-sample --run-plate --dump-plate-json out.json`
  (two 100 W silicon dies, 16×30×2 mm; TIM 0.05 mm vs 0.20 mm at k = 4 over a 5 K·mm²/W contact →
  R″_eff 17.5 / 55.0; recovered TIM drops 3.646 / 11.458 K = q″·R″_eff·1e-6; junctions 268.31 / 275.84 K).
