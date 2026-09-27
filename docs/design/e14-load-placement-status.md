# E14 3-D Load Placement — status record

Kickoff: `docs/PLAN-E14-kickoff.md` (PROPOSED 2026-09-26). Adoption gate = merge of
`feat/e14-m0-bodies-channels`, the first of seven stacked increments. Nothing implemented yet.

## Decisions of record

| Item | State | Evidence |
|---|---|---|
| D-E14-1 regions land first; one epic, two lanes, M0..M6 | not started | |
| D-E14-2 M0 = the recorded D-E13-21, sequenced first | not started | |
| D-E14-3 regions are a partition of the body cell list | not started | |
| D-E14-4 region power in absolute watts; Σ ≤ body power | not started | |
| D-E14-5 `findLoadedCellsOnFace` sibling; `findLoadedCells` frozen | not started | |
| D-E14-6 `HeatSourceRect::face{}` declared LAST | not started | |
| D-E14-7 ascending world-axis in-plane pair; bottom-bbox z datum | not started | |
| D-E14-8 additive per-(cell,dir) load-face exclusion mask | not started | |
| D-E14-9 no-warning placement pre-pass (warning order frozen) | not started | |
| D-E14-10 degenerate `-z` load unwets nothing extra | not started | |
| D-E14-11 watts in, landedArea/fluxDensity out; `loadPlacements` block | not started | |
| D-E14-12 mesh bodies from assembly components, not a 2nd STL | not started | |
| D-E14-13 `rasterizeMeshInto` extraction (mesh-derived xyScale) | not started | |
| D-E14-14 post-augment cap re-check, gated on E14 inputs | not started | |
| D-E14-15 no `*_ENGINE_VERSION` bump; `(NO BUMP)` ledger entry | not started | |
| D-E14-16 four eps conventions; each new consumer declares one | not started | |
| D-E14-17 `TbaseAvg`/`Rjc` frozen; drop-recovery fix scheduled M4 | not started | |
| D-E14-18 refusal set registered; retire per lane | not started | |
| D-E14-19 `-y`/`-z` mesh-import defaults all frozen | not started | |
| D-E14-20 web preserves the face key AND refuses to execute it | not started | |
| D-E14-21 determinism: fixed index order for every new cell set | not started | |
| D-E14-22 additive `modules/voxelize` fixtures incl. a pedestal case | not started | |
| D-E14-23 rects/bodies/regions deliberately not unified | not started | |

## M0 — bodies under channels

| Item | State | Evidence |
|---|---|---|
| (i) 48 goldens + coupled/plate suites byte-identical | not started | |
| (ii) channelled plate + 1 body solves, `cellCount == 800` | not started | |
| (iii) body faces adiabatic under InternalChannels | not started | |
| (iv) `cellK` harmonic-mean faces to 1e-12 rel; absent ⇒ bitEqualF32 | not started | |
| (v) thread-count byte-replay 1 vs 4 | not started | |
| (vi) no version bump; ledger entry present | not started | |
| Demo: two dies on a channelled plate | not started | |

## M1 — heat regions inside a source body

| Item | State | Evidence |
|---|---|---|
| (i) absent ⇒ byte-identical (`plate::heat_region absentIsAbsent`) | not started | |
| (ii) partition completeness 72 + 728 == 800 | not started | |
| (iii) power exactness + `relError < 1e-8` | not started | |
| (iv) dimensionless ratio gate 2.000 ± 5e-4 rel | not started | |
| (v) uniform closed form to 5 mK; full-cover region ≤ 1e-9 K | not started | |
| (vi) landedArea 112.0/120.0 mm², `LOAD_FOOTPRINT_QUANTIZED` | not started | |
| (vii) junction payoff 325.65 ± 0.05 K vs 275.84 K | not started | |
| (viii) four refusals, exact multiset + text | not started | |
| (ix) design-file round trip, malformed ⇒ block absent | not started | |
| (x) thread replay, GPU vs CPU ≤ 1e-3 K, in-process rerun | not started | |
| Demo: `plate-e14-die-region.design.json` through the CLI | not started | |

## M2 — loads on any face

| Item | State | Evidence |
|---|---|---|
| (i) byte freeze with `face` absent; operator diff EMPTY | not started | |
| (ii) `dir = 4` order-equality on 4 fixtures + 5 jet-seam rects | not started | |
| (iii) ±X and ±Y mirror isotropy ≤ 1e-9 K | not started | |
| (iv) ±Z closed form at the conduction layer ≤ 1e-6 K | not started | |
| (v) masked-vs-unmasked delta realized and pinned (sign asserted) | not started | |
| (vi) side-face datum stability with/without a body | not started | |
| (vii) pedestal fixture: skyline landing, `LOAD_FACE_NON_PLANAR` | not started | |
| (viii) overhang ⇒ `LOAD_FOOTPRINT_QUANTIZED` | not started | |
| (ix) web round-trip + unexecutable guard; `src/engine` diff EMPTY | not started | |
| (x) thread replay; GPU vs CPU ≤ 1e-3 K | not started | |
| Demo: six-face dump with realized isotropy spread | not started | |

## M3 — `rasterizeMeshInto` extraction

| Item | State | Evidence |
|---|---|---|
| (i) five voxelize fixtures bit-exact (incl. shifted origin, oversized) | not started | |
| (ii) differential vs `voxelize()`; solidCount 23,200 / 185,600 | not started | |
| (iii) two-mesh union `1000 + 64` | not started | |
| (iv) thread-count byte-replay on the two-mesh case | not started | |
| (v) `conduction`/`core` diff EMPTY | not started | |
| Demo: five-fixture rerun + two-box union | not started | |

## M4 — mesh-backed bodies from assembly components

| Item | State | Evidence |
|---|---|---|
| (i) component body == analytic box body, bitEqualF32 | not started | |
| (ii) derived mating cells == 400 / hand-enumerated stepped set | not started | |
| (iii) L-shaped component places pinned `cellCount` | not started | |
| (iv) regions on a component body; pinned peak margin | not started | |
| (v) three refusals incl. gated `GRID_CAP_EXCEEDED_AFTER_AUGMENT` | not started | |
| (vi) drop-recovery fix matches analytic to 1e-9 | not started | |
| (vii) byte freeze with `component` absent; one-integer round trip | not started | |
| (viii) thread replay; GPU vs CPU ≤ 1e-3 K | not started | |
| Demo: assembly STL with a tagged die component | not started | |

## M5 — pre-solve 3-D pick infrastructure

| Item | State | Evidence |
|---|---|---|
| (i) `pickVoxelFace` 294 analytic assertions, bit-stable | not started | |
| (ii) slab-entry face; ray-starts-inside sentinel | not started | |
| (iii) ray-triangle vs `sourceBodyBoxMesh` to 1e-12; grazing ⇒ miss | not started | |
| (iv) `bodyIndex` absent ⇒ pixel probes byte-unchanged | not started | |
| (v) picker disabled under `cutoff3d >= 0`, pinned string | not started | |
| (vi) plate-local readback to 1e-9, agrees with the 2-D editor | not started | |
| (vii) measured hover cost < 4 ms on the largest assembly | not started | |
| (viii) `cryostudio::determinism_guard` green | not started | |
| Demo: hover any pre-solve face and read back coordinates | not started | |

## M6 — region and face authoring in the 3-D preview

| Item | State | Evidence |
|---|---|---|
| (i) pick↔engine agreement 200/200 rays; overhang flagged | not started | |
| (ii) `region_editor_model` helpers pinned (six faces, snap/clamp) | not started | |
| (iii) paint-plan layering + 5-arg forward byte-unchanged | not started | |
| (iv) gesture: caption before `avail`; modal toggle; RMB orbit | not started | |
| (v) advisory sentences + wrap plans at 340·us / 400·us | not started | |
| (vi) result rows present-IFF; codes pass `isRegisteredCode` | not started | |
| (vii) `geometry_panel.cpp:71` untouched (marker test) | not started | |
| (viii) determinism guard green; no version bump | not started | |
| Demo (owner rule): interactive walkthrough on the DGX Spark | not started | |

## Owner confirmations outstanding

| Item | State | Evidence |
|---|---|---|
| Q1 `-y` reading + log the native/web/CLI default divergence as a bug | not started | |
| Q2 outline fidelity (M4) vs stack fidelity (follow-on epic) | not started | |
| Q3 region power in watts | not started | |
| Q4 no separate 2-D face-patch region kind | not started | |
| Q5 M0 inside E14 | not started | |
| Q6 smallest die feature the product must resolve | not started | |
| Q7 modal placement tool vs modifier-key gesture | not started | |