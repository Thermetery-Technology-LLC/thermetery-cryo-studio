# E13 Source Bodies — status record

Kickoff: `docs/PLAN-E13-kickoff.md` (PROPOSED 2026-09-25). Lane P0 implemented and verified locally on
the DGX Spark (Linux/arm64, GB10) 2026-09-25; adoption gate = merge of `feat/e13-source-bodies-p0`.

| Item | State | Evidence |
|---|---|---|
| D-E13-1 bodies as solids in the voxel domain | P0 done | `augmentGridForBodies` (`libs/plate/src/voxelize.cpp`), `BodyTrack` scatter through `NeumannSource` (`simulate_prep.hpp`); two-dies demo places 2×960 voxels, grid 8→10 layers |
| D-E13-2 mating plane found, not typed | P0 done (bottom bbox plane only) | recessed/stepped ⇒ `SOURCE_BODY_MATING_NONPLANAR`, power booked; explicit `z` + per-column mating = P1 |
| D-E13-3 mask adjacency by construction | P0 done | body layers `[addedLayers−h, addedLayers)` directly under the lifted plate; overlap ⇒ `SOURCE_BODY_OVERLAP`, never a silent drop |
| D-E13-4 interfaces as contact conductance | P0 decoration | `SourceBodyResult.interfaceDrop = q″·R″·1e-6`, `junctionTemp = TpeakBody + drop`; in-matrix `Gf` = P1 |
| D-E13-5 absent ⇒ byte-identical; rect path frozen | done | full ctest battery 175/176 (only pre-existing `cryostudio::solver_thread` CHF drift); `plate::source_body` `absentIsAbsent` (no block, nz unchanged) |
| D-E13-9 design-file contract (v5 additive) | done | read: `design_file.cpp` (malformed ⇒ block absent); write: `app_state.cpp` present-IFF-non-empty after `ihsBlock`; patch chain `plate_document_patch.cpp`; `--save-roundtrip` doc-preserving=1 fresh-build=1, arrays byte-equal, slot after `load` |
| D-E13-10 determinism & gates | done | no `*_ENGINE_VERSION` bump; grep guards untouched; CLI dump byte-replay `CRYO_HOST_THREADS` 1 vs 4 = MATCH; 8 warning codes registered in `warnings_registry.cpp` |
| P0 acceptance (ii) conservation | pass | two-dies demo energyBalance relError 7.9e-9; unit test `< 1 %` + no `ENERGY_IMBALANCE` |
| P0 acceptance (iii) 1-D slab analytic | pass | layer-mean ΔT = `P·dx·(N−1)/(2kA)` within 5 mK (exact in the discrete FV system; `layerMeansAnalytic`) |
| P0 acceptance (iv) thread-count byte-replay | pass | CLI dump threads 1 vs 4 byte-identical |
| P0 acceptance (v) GPU vs CPU | pass | two-dies demo: \|ΔT_peak\| = 2.8e-7 K on the GB10 |
| P0 acceptance (vi) two dies rank by R″ | pass | R″ 10 → +2.083 K (265.66 K), R″ 40 → +8.333 K (271.91 K); identical body fields (mirror symmetry) |
| Refusals / warnings | done | `SOURCE_BODY_MODE_UNSUPPORTED` (IHS/channels/TEC/solve-for/flooded/bath), `SOURCE_BODY_RECT_OVERLAP`, `BAD_SOURCE_BODY`, `SOURCE_BODY_OUTSIDE_PLATE`, `SOURCE_BODY_TOO_THIN`, `SOURCE_BODY_INTERFACE_IGNORED` — cardinalities witnessed in `source_body_test.cpp` |
| Web engine | preserves, does not execute | E9 pattern; load-map editor unchanged |
| P1 materials + in-matrix interfaces | not started | preconditions in D-E13-6 (GPU lane PCG-with-MG-preconditioner; glslang) |
| P2 loops of plates (`coupled/`) | not started | D-E13-8 |

Demo: `cryostudio --open native/tests/fixtures/plate-e13-two-dies.design.json --plate-use-sample --run-plate --dump-plate-json out.json`
(two 100 W GPUs, 16×30×2 mm, on the procedural sample plate at 250 K coolant; dump carries the `sourceBodies` block).
