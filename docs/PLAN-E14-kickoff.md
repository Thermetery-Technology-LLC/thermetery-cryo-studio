# Cryo Studio — E14 Kickoff: 3-D Load Placement (heat regions, loads on any face, mesh-backed bodies)

Status: APPROVED 2026-09-26; M0–M3, M5, Q1 and Q6 merged in PR #71. M4 and M6 completion is
tracked in [the status record](design/e14-load-placement-status.md); the
[Amendment 2026-10-28](#amendment-2026-10-28--m4m6-gate-names-and-two-recorded-deviations) at the
end corrects their gates and records two deviations. Native-first under the 2026-08-04 policy of record
(`CLAUDE.md:69-78`): new blocks are preserved raw by the web and, where the web would otherwise
execute them on the wrong geometry, explicitly REFUSED there (a correction to the plain
preserve-raw pattern — see D-E14-20). The 2-D load map stays exactly as shipped.

## Why

The owner's ask (2026-09-26) is two capabilities: **(A)** load a model of the GPU and *"dictate
where exactly on the region of that GPU we expect heat"*, and **(B)** *"place the load on every
surface of the 3-D preview instead of just one surface (keep the default -y axis though)"*.

Today neither is expressible. A `SourceBodySpec` is an axis-aligned box dissipating uniformly
(`native/libs/core/include/cryo/types.hpp:1086-1099`), and **every** load lands on the bottom:
`findLoadedCells` takes, for each (i,j) column whose centre is inside the rect, the LOWEST solid
voxel (`native/libs/conduction/src/faces.cpp:186-216`), and `HeatSourceRect` is four in-plane
numbers with no z and no face (`types.hpp:706-731`).

**This is cheaper than it looks, in exactly one place, and we measured how much it is worth.** Heat
already enters as per-cell RHS power — `b[m] += src.Q` (`libs/conduction/src/assemble.cpp:464-471`)
— so the operator is blind to *where* the heat is. E13/P0 already proved it: body power is
scattered through the identical `NeumannSource` path with no operator change
(`libs/plate/src/simulate_prep.hpp:822-834`). The "2-D bottom plane" is purely a placement
convention, and the entire uniform-body power model is ONE expression at `simulate_prep.hpp:827`:

```
const double perCell = t.body->power / static_cast<double>(t.cells.size());
```

Measured on this box at the branch tip (`native/tests/fixtures/plate-e13-two-dies-p1.design.json`,
`--plate-use-sample`, caps raised), the junction converges cleanly at second order:

| dx | grid | cells | cells/die | backend | wall | iters | Tmax (K) | Rjc (K/W) | drop gpu-1 (K) | RSS |
|---|---|---|---|---|---|---|---|---|---|---|
| 1.0 mm | 60×60×10 | 36,000 | 960 | CPU | 0.57 s | 259 | 275.83913 | 0.1031883 | 11.45833 | 17 MB |
| 0.5 mm | 120×120×20 | 288,000 | 7,680 | CPU | 1.94 s | 512 | 275.77809 | 0.1024595 | 11.45833 | 55 MB |
| 0.25 mm | 240×240×40 | 2,304,000 | 61,440 | CPU | 7.87 s | 1018 | 275.76056 | 0.1022694 | 11.45833 | 357 MB |
| 0.25 mm | ″ | ″ | ″ | GPU | 1.73 s | 100 | 275.76057 | 0.1022694 | 11.45833 | 846 MB |
| 0.125 mm | 480×480×80 | 18,432,000 | 491,520 | GPU | 9.07 s | 100 | 275.75608 | 0.1022230 | 11.45833 | 4.34 GB |

Successive differences 0.06104 / 0.01753 / 0.00448 K ⇒ observed order p = 1.97, Richardson
T∞ = 275.75454 K, so the 1 mm answer carries **84.6 mK** of discretization error — 0.33 % of the
25.84 K junction rise. Against that, concentrating the SAME 100 W into a centred quarter of gpu-1's
footprint moves the junction **275.84 → 325.65 K, +49.8 K**. *Placement is worth 590× resolution.*

**How that number was measured, and what it does and does not prove** (re-run and confirmed at review
time, 2026-09-26: `275.83913 → 325.64617 K`, gpu-1 `cellCount` 960 → 224, interface drop
`11.4583 → 49.1071 K`). Concentration is not expressible today, so it was emulated the only way the
shipped contract allows — by SHRINKING gpu-1's body footprint from 16 × 30 mm to a centred
8 × 15 mm at the same 100 W. That is exactly the "die smaller than package" case, and it is the
honest measurement of how much footprint placement is worth. It is an UPPER BOUND on the M1 region
effect specifically: a hot region inside a full-size die still spreads laterally through the
surrounding silicon before it reaches the TIM, so the same 100 W in an 8 × 15 mm REGION of the
intact 16 × 30 mm die will land somewhere between 275.84 K and 325.65 K. M1 acceptance (vii)
therefore realizes that value on its first run rather than asserting this one.

E14 therefore spends its budget on WHERE the heat is and explicitly not on finer grids (still P3).
Three sub-capabilities, in cost order: **heat regions** inside a body (one expression, ~200 engine
lines, answers most of (A)); **face-directed loads** (a sibling of `findLoadedCells` plus one real
physics decision — (B)); **mesh-backed bodies** sourced from a component of the already-imported
assembly (answers (A) literally, for a tenth of what a second STL import would cost).

## Decisions of record

- **D-E14-1 Regions land FIRST; the epic is one epic with two lanes.** Lane A (mesh-backed bodies +
  heat regions) and lane B (loads on any face) share almost no engine code — A is placement + power
  partition (`voxelize.cpp`, `simulate_prep.hpp:822-834`), B is cell selection + the wetting rule
  (`faces.cpp:186-216`, `:147`) — but they share the authoring surface, which dominates both costs
  and must be built once. **Heat regions ship first** because they are one expression at
  `simulate_prep.hpp:827`, touch zero lines of `voxelize.cpp` / `faces.cpp` / `assemble.cpp` / any
  `.comp`, are byte-identical by construction rather than by test, and deliver the +49.8 K above.
  Order: M0 (recorded D-E13-21) → M1 regions → M2 faces → M3 `rasterizeMeshInto` → M4 component
  bodies → M5 pick → M6 authoring. Engine milestones ship before GUI so every capability has a
  realized number behind it before it has a widget (the owner's standing rule).
- **D-E14-2 M0 is the already-recorded D-E13-21, and it is a sequencing requirement, not a
  courtesy.** `PLAN-E13-kickoff.md:223` scopes bodies-under-channels at ~150 lines with three named
  breakages. It is pulled forward for two reasons: without it every E14 demo is a uniform-h rig
  rather than a tray of dies on a channelled cold plate (the product story), and lane B's exclusion
  mask threads through the SAME four production `collectBoundaryFaces` call sites
  (`simulate_prep.hpp:707`, `channels/couple.cpp:129`, `channels/singlePhase/couple.cpp:119`,
  `channels/supercritical/couple.cpp:129`) and the same `CoupleArgs` extension. Landing them
  concurrently conflicts inside the one function whose emission ORDER is a byte contract.
- **D-E14-3 Heat regions are a partition of the body's cell list; the operator never learns about
  them.** `SourceBodySpec` gains `std::vector<HeatRegionSpec> regions{}` declared LAST after
  `material{}` (`types.hpp:1098`) per the E5α arity rule the struct already documents at `:1094-1097`.
  A region is a body-local box `{id, x, y, z, w, d, h, power}` with **z measured DOWNWARD from the
  mating plane** — the datum `SourceBodySpec::h` already uses (`types.hpp:1092`), so a region
  survives a body drag and matches how a die is dimensioned on a package drawing. The whole engine
  change is `simulate_prep.hpp:827` becoming a partition of `t.cells` with a per-region `perCell`
  plus a remainder `perCell` over unclaimed cells. Nothing downstream changes: `p.neumann`,
  `p.nonTecNeumann`, `p.loadedCellPower`, `p.appliedPower`, `assemble.cpp:464-471`, the three `_gf`
  GPU kernels and the scalar-G preconditioner are all index-agnostic. With `regions` empty the
  expression, the division and the push order are the SHIPPED ones ⇒ absent ⇒ byte-identical by
  construction. Membership uses the body fill's **eps-EXCLUSIVE** convention
  (`voxelize.cpp:527-530`), because a region is a sub-volume of a body; this is recorded rather than
  inherited (D-E14-16).
- **D-E14-4 Region power is absolute WATTS; `\Sigma \leq \text{body power}`; oversubscription refuses.** Watts match
  how an engineer reads a spec sheet and keep regions dimensionally identical to `HeatSourceRect.power`.
  The cost is one line: `plate_loop_config.cpp:79-82` scales `rect.power` and `body.power` per
  station (only when `scale != 1.0`, deliberately, for byte identity) and must scale region watts in
  the same guarded branch, or a scaled station silently under-applies or trips oversubscription.
  Rules, all loud: Σ regions > `body.power` + 1e-12 ⇒ `SOURCE_BODY_REGION_OVERSUBSCRIBED` (Critical,
  refuse — normalising would silently rewrite the user's numbers); two regions claiming one voxel ⇒
  `SOURCE_BODY_REGION_OVERLAP` (Critical, refuse — a partition is the only structure under which
  "`\Sigma \leq \text{power}`" and "the remainder goes to unclaimed cells" mean anything); a sub-dx region selecting
  zero cells ⇒ `SOURCE_BODY_REGION_EMPTY` (Warning) with its watts booked to `p.droppedPower`,
  raising the existing `POWER_DROPPED` (the `LOAD_OUTSIDE_PLATE` precedent). Σ < `body.power` is
  legal; the remainder spreads uniformly over unclaimed cells, which is exactly today's behaviour at
  zero regions. Overlapping RECTS keep superposing silently (`simulate_prep.hpp:780`) — a shipped
  wart, frozen.
- **D-E14-5 Face-directed placement is a SIBLING of `findLoadedCells`, never an edit, and `dir = 4`
  degenerates element-for-element.** New `cc::findLoadedCellsOnFace(const GridView&, const LoadRect&,
  int64_t dir)` in `native/libs/conduction/src/faces.{hpp,cpp}`, `dir` in the shipped
  `BoundaryFaces::dir` convention (0:−x 1:+x 2:−y 3:+y 4:−z 5:+z, `faces.hpp:47-52`) naming the
  OUTWARD normal. Sweep axis = `dir/2`; even `dir` walks that index from 0 upward taking the first
  solid, odd walks from the high end downward. With `dir = 4` the body is the shipped inner loop of
  `faces.cpp:206-211` verbatim, and the eps-INCLUSIVE column expressions (`faces.cpp:193-197`,
  `eps = 1e-9 \cdot dx`) carry over unchanged, so the degeneracy is a GATE, not a hope (M2 (ii)).
  `findLoadedCells` is not touched: it is pinned by the `loadedCells` key in FOUR of the five
  `native/tests/fixtures/modules/voxelize/*.json` fixtures (`voxelize-oversized-grid.json` is the
  refusal case and carries no such key), by `jet_seam_test.cpp:203-212`, and by the 48-case
  fail-closed `validation/golden/` ledger. Emission order stays outer-in-plane-major then inner. The
  face rides on the SPEC, not on `cc::LoadRect`, so all nine `cc::LoadRect{x,y,w,d}` brace-init sites
  across three modules stay valid untouched.
- **D-E14-6 The face tag goes on `HeatSourceRect`, declared LAST; the "web drops unknown rect keys"
  objection is verifiably false.** `HeatSourceRect` gains `std::optional<LoadFaceDir> face{}` after `tim2R`
  (`types.hpp:730`), where `LoadFaceDir` is a NEW enum in `types.hpp` itself — it CANNOT be
  `cryo::app::LoadFace` (that lives in `libs/app`, `cryo_core` may not depend on it, and it means
  something else entirely — D-E14-19). ~18 sites brace-init the struct positionally, so LAST-with-`{}`
  is forced. **The claim that an unknown per-rect key is dropped on a web save is FALSE**:
  `src/store/designValidation.ts:79` builds `const clean: Record<string, unknown> = { ...source, x,
  y, w, d, power }` (the spread preserves unknown keys), `:88` returns `{ ...rawLoad, sources }`, and
  `src/store/designFile.ts:617` emits `load: snapshot.plate.load` wholesale; the repo says so in a
  committed comment at `src/store/designFile.test.ts:447` ("per-source powerProfile rides the raw
  load subtree with no web change (sanitizeLoadMap spread)"). The key round-trips. Keeping the tag on
  the rect also preserves the four decorations (`contactResistance`, `tec`, `tim1R`, `tim2R`) on a
  face load and preserves `LoadTrack::rect` pointer identity, which `transient.cpp:254-257` does
  arithmetic on — a design that synthesized sub-rects would break it.
- **D-E14-7 In-plane parameterisation is ascending world-axis order, and the side-face datum is the
  plate's bottom bbox plane — NOT the augmented grid origin.** For a face whose axis is `a`, `(x,w)`
  maps to the lower-numbered remaining world axis and `(y,d)` to the higher: axis x ⇒ (y,z); axis y ⇒
  (x,z); axis z ⇒ (x,y), the shipped meaning. **The trap, and it is real:** for ±x and ±y faces the
  in-plane vertical coordinate is a z, and plate-local z is NOT stable —
  `augmentGridForBodies` shifts `origin[2]` down by `addedLayers \cdot dx` (`voxelize.cpp:600`, and
  `augmentGridForIhs` identically at `:491`) while leaving origin x/y alone. A side-face rect
  authored on a body-less design would silently slide by `addedLayers \cdot dx` the moment a source body is
  added. Therefore side-face rect z is measured from the PLATE's bottom bbox plane as authored, and
  placement adds `p.addedLayers \cdot dx` before dividing by dx. One line; without it lane B ships a
  geometry bug no existing test would catch. ±z faces are unaffected (the walk supplies z).
- **D-E14-8 A loaded face may not also be a wetted face — resolved by an ADDITIVE per-(cell,dir)
  exclusion mask, with the base-plane rule textually untouched.** `faces.cpp:147` reads
  `const bool loadFaceExcluded = k < baseLayers || (dir == 4 && k == baseLayers);` — a LAYER-INDEX
  rule that knows nothing about where any load landed. A +z or side load under `AllExceptBase` or
  `floodedPool` would therefore land power on cells whose own face is Robin-wetted: heat injected
  straight into the coolant film. `collectBoundaryFaces` gains a TRAILING defaulted
  `const std::vector<std::uint8_t>* loadFaceMask = nullptr` (mirroring exactly how `baseLayers` was
  added in E8γ, which is why all **15** call sites — 4 production, 11 test/parity — survive
  unchanged), and the predicate becomes
  `k < baseLayers || (dir == 4 && k == baseLayers) || (mask && ((*mask)[idx] >> dir) & 1)`. The mask
  is allocated ONLY when at least one rect carries a NON-DEFAULT face, so absent ⇒ `nullptr` ⇒ the
  third term short-circuits and the loop — which contains no floating-point arithmetic at all — is
  byte-identical, including the ascending-block emission order the E9γ per-face regime state and the
  Robin `\Sigma h \cdot A` accumulation depend on (`faces.cpp:164-177`). **Honest magnitude:** this is the
  conservative and physically correct direction (a die pressed against a face blocks coolant), but it
  is NOT the order-of-magnitude effect it has been described as — at the fixture's h = 5000 and
  dx = 1 mm copper one Robin face is `h \cdot dx^2 = 5e{-}3\ \text{W/K}` against a conduction face's `k \cdot dx = 0.39\ \text{W/K}`,
  about 1.3 % PER FACE. **Measured at integration (2026-09-27), that per-face ratio badly
  under-states the SOLVE-level effect: the realized masked-vs-unmasked ΔTmax is 6.30 K, roughly 24 %
  of the junction rise on the M2 rig.** The reason the two numbers disagree is that the mask removes
  every Robin face under the load footprint at once, and those are precisely the faces the load's own
  heat would have left through first — so the comparison that matters is not one face against one
  conduction face, it is the whole extraction path against the detour the heat must now take. The
  per-face arithmetic above is kept because it is the right sanity check on a SINGLE face; the
  solve-level number is the one to quote to a user. M2 (v) MEASURES the delta and pins the realized
  value rather than asserting either.
- **D-E14-9 The mask is built by a no-warning PRE-PASS, so the warnings vector's byte order is frozen
  too.** The mask must exist before `collectBoundaryFaces` at `simulate_prep.hpp:707`, but loads are
  placed at `:766-821`. Hoisting that loop would move `BAD_LOAD_RECT` / `LOAD_OUTSIDE_PLATE` ahead of
  `PLATE_NOT_WETTED` / `AMBIENT_BC_INCOMPLETE` in the warnings vector, which is part of the result and
  therefore part of byte identity. So a pre-pass runs between void classification and face collection,
  iterates only rects carrying a NON-DEFAULT face, and emits no warnings, mutates no counters and
  allocates nothing when there are none. Cost: one duplicated placement walk per non-default rect.
- **D-E14-10 A degenerate `-z` load unwets nothing extra — so "the same load authored two ways"
  agrees.** Because the mask is built only from NON-DEFAULT faces (D-E14-9), a load tagged `NegZ`
  explicitly behaves exactly like an untagged one, and the shipped recessed-underside behaviour
  (a load column at `k > baseLayers` whose own −z face IS wetted) is inherited unchanged for both
  spellings. Fixing that recessed hazard would move an already-shipped population and is therefore a
  version event — recorded as a model boundary, deliberately not fixed here (D-E14-17).
- **D-E14-11 Loads stay in WATTS; the engine REPORTS the realized landed area and q″.** With W/m² the
  applied total becomes a function of dx and "the same design at two resolutions applies the same
  watts" dies, taking `powerScale`, the `appliedPower`/`droppedPower` ledger and every conservation
  gate with it. The real need is served better by reporting, and we measured how much better: the
  same centred 8×15 mm feature inside gpu-1 lands as **112 cells = 112.0 mm² at dx = 1 mm**
  (authored 120 mm², −6.7 %, drop 49.1071 K) and as **480 cells = 120.0 mm² at dx = 0.5 mm** (drop
  45.8333 K) — a **4.5 K** junction gap that is ALIGNMENT, not resolution, and is invisible today
  because `ContactSourceResult::junctionTemp` computes q″ from the AUTHORED `w \cdot d`
  (`simulate_prep.hpp:256, 275`) while the field is charged over the LANDED cells. A NEW present-IFF
  `PlateSimResult::loadPlacements` block carries `{key, kind, appliedPower, cellCount, landedArea,
  fluxDensity, depthSpanCells}` for every placed rect AND region. It is deliberately NOT bolted onto
  `ContactSourceResult`, which is present-IFF a rect carries `contactResistance`
  (`types.hpp:1406`, `:715`) — a plain +z face load would emit nothing, i.e. the remedy would be
  absent in exactly the new case it was written for. Note also that `sourceBodies` is documented as
  present-IFF-authored (`types.hpp:1407-1409`) but implemented as present-IFF-PLACED
  (`simulate_prep.hpp:286`, `bodyTracks != nullptr && !bodyTracks->empty()`); `loadPlacements`
  follows the CODE, not the comment. `LOAD_FOOTPRINT_QUANTIZED` (Warning) fires when
  |landed − authored| / authored > 0.05, which also finally surfaces the shipped silent-clip hazard
  (`findLoadedCells` clamps i/j and renormalises `perCell` at `simulate_prep.hpp:777` while
  `appliedPower += rect.power` at `:782` books the full amount, so a half-off-plate rect runs at 2×
  the authored flux with no warning today).
- **D-E14-12 A mesh-backed body is a COMPONENT of the already-imported assembly, not a second STL
  import.** `SourceBodySpec` gains `std::optional<int> component{}` (LAST, `{}`) naming an index into
  the imported mesh's `splitComponents` output. Verified affordable: component order is PINNED
  deterministic ("ascending by each component's smallest triangle index; triangle order WITHIN a
  component is preserved … makes the persisted `hiddenBodies` indices deterministic across
  re-imports", `libs/plate/include/cryo/plate/stl.hpp:56-66`), `AppState::plate.bodies`
  (`app_state.hpp:399`) already holds the split, and `MeshImportSettings::hiddenBodies`
  (`app_state.hpp:259`) already persists per-component integer indices. So geometry is already in the
  file the user opened; placement is where the CAD says it is (no positioning UI, no transform, no
  arbitrary-yaw problem — `rotateMesh90` is pinned trig-free at `stl.hpp:36-49` precisely so f32
  passes through bit-identically); persistence is ONE INTEGER with an existing precedent; and the
  component is already in the merged solve mesh, hence already mask-adjacent (D-E13-3). A second
  named STL would need a second mesh slot, a second unit selector, a second orientation control, a
  transform primitive the f32 parity regime does not have, and a new persistence format.
  **OWNER DECISION 2026-09-26 (Q2):** *"Outline for now. Bonus if we can load CAD models of a given
  GPU."* Outline-via-component is adopted as specified. The CAD bonus is RECORDED, not scheduled, and
  its cost is stated so it is chosen deliberately: STL is a triangle soup the tree already parses
  (`stl.hpp:23`), whereas STEP is a B-rep format needing a geometry kernel (OpenCASCADE the only
  realistic option) to tessellate — a third-party dependency of a different order from anything
  vendored today, on a build that is deliberately submodule-light and cross-compiles to Windows and
  arm64. Two honest paths, in cost order: (a) document the export-to-STL step for the CAD tools the
  customers actually use, which costs nothing and works today; (b) a separate `cryo_cad` epic linking
  a kernel behind a build flag and converting STEP → `TriangleMesh` at import, leaving every
  downstream contract unchanged. E14 assumes (a) and is unaffected by (b) landing later, because a
  component body names an index into whatever mesh was imported.
- **D-E14-13 `rasterizeMeshInto` is an EXTRACTION whose entire acceptance is "nothing moved".**
  `voxelize()` derives grid shape AND origin from the one mesh it is handed (`voxelize.cpp:143-176`,
  `origin = {min[0], min[1], min[2]}` at `:402`) and enforces both caps internally, so a second mesh
  cannot go through it. The extracted helper takes (ox, oy, oz, nx, ny, nz, dx) as GIVEN, with
  `voxelize()` becoming a thin wrapper. **One trap decides byte identity:** `xyScale`/`denomEps`
  (`voxelize.cpp:205-206`) are computed from the MESH bbox (`max[0] - min[0]`), which equals the grid
  extent only because origin == bbox min today; they MUST stay mesh-bbox-derived inside the helper.
  Everything else is verbatim-carry (the JITTERS ladder, the signed-winding intervals, the zEps
  collapse, the bucket-order-dependent tie-break, the ascending-block counter reduction). REJECTED:
  merging GPU triangles into the plate mesh before `voxelize()` — that moves the bbox, which moves
  `origin`, which silently retranslates every plate-local `HeatSourceRect` / `SourceBodySpec` /
  `IhsBlockSpec` / `PortBox` in the document, and changes nx/ny/nz so every golden moves.
- **D-E14-14 Re-check both cell caps AFTER augmentation, GATED on E14 inputs so nothing shipped
  moves.** Verified hole: `MAX_TOTAL_CELLS` (2,500,000) and `MAX_SOLID_CELLS` (600,000)
  (`voxelize.hpp:25, 31`) are enforced only inside `voxelize()` (`:120`, `:387`); neither
  `augmentGridForIhs` nor `augmentGridForBodies` re-checks, and the latter adds `addedLayers \cdot nx \cdot ny`
  cells with no gate — at dx = 0.25 mm on a 60×60 plate that is 57,600 per layer, so a 20 mm package
  adds **4,608,000** cells past a 2.5 M cap that was checked before the body existed. A mesh-backed
  body makes this trivial to trip. NEW Critical `GRID_CAP_EXCEEDED_AFTER_AUGMENT`, gated on
  `!anyBodyHasRegions && !anyBodyHasComponent` being false — i.e. it fires only for E14 inputs, so
  the shipped IHS-augment and box-body populations keep their current (hole-bearing) behaviour
  bit-for-bit. Closing the hole for IHS is a separate, recorded change that IS a version event.
- **D-E14-15 No engine-version bump, with a recorded `(NO BUMP)` ledger entry.** The engine-version
  constants are a MOVEMENT ledger, not a feature ledger (`types.hpp:214-266`) and require an entry
  explaining a non-bump, not silence. Every E14 input is opt-in with a `{}` default; absent ⇒ the
  shipped expressions in the shipped order, so no already-shipped population's outputs move.
  `NATIVE_ENGINE_VERSION` stays `native-0.3.0`; `COUPLED_ENGINE_VERSION` stays `coupled-0.9.0`. **Two
  things in scope would force a bump and are therefore NOT done here:** closing the cap hole for the
  IHS path (D-E14-14) and redefining `TbaseAvg` (D-E14-17).
- **D-E14-16 The epsilon conventions are a FOUR-way split; each new consumer declares its own.**
  (1) eps-INCLUSIVE column selection — `findLoadedCells` (`faces.cpp:193-197`) and
  `ihsLandingContained` (`voxelize.cpp:434-457`); (2) eps-EXCLUSIVE fill — `augmentGridForIhs` /
  `augmentGridForBodies` (`voxelize.cpp:472-479, 527-530`); (3) a CONTINUOUS AABB test — the
  rect-over-body refusal (`simulate_prep.hpp:522-523`); (4) **no eps at all** — `junctionEstimates`
  (`libs/app/src/plate_geometry.cpp:158-183`) independently reimplements the lowest-solid-voxel walk
  with `floor(...)−1` / `ceil(...)+1` bounds and a bare `cx < x0 || cx > x1` centre test, so the GUI
  can already display a column count the engine will not produce. E14 declares: **regions
  eps-EXCLUSIVE** (sub-volumes of a body, D-E14-3); **face loads eps-INCLUSIVE** (they are rects,
  D-E14-5). The divergence is real and measurable — the same authored centred quarter of gpu-1 at
  dx = 1 mm selects **112** cells under the exclusive rule and **128** under the inclusive one.
  Reconciling (4) with (1) is a recorded follow-up, not E14 scope.
- **D-E14-17 `TbaseAvg` / `Rjc` are frozen and served by new per-placement readouts instead.**
  `TbaseAvg` is an UNWEIGHTED mean over every `loadedCellPower` key (`simulate_prep.hpp:171-182`) and
  since E13 already mixes body VOLUME cells with plate base cells; `Rjc = (TbaseAvg − TfluidRef) /
  appliedPower` inherits that and is the headline K/W. Regions and multi-face loads make it worse — a
  hot spot in 5 % of the volume leaves the mean dominated by the cold 95 %. Redefining it would move
  an already-shipped population under D-E14-15. It stays, this document states its meaning as a model
  boundary, and the honest numbers live in the present-IFF blocks. Frozen for the same reason:
  `finalizeResult`'s hand-rolled interface-drop recovery (`simulate_prep.hpp:320-345`) rebuilds
  `Gface` locally with ONE `ka` per body and a hard-coded `cell + nxny` neighbour — a second,
  independent copy of `assemble.cpp:407-427`. Derived mating faces (M4) must fix it (read
  `(*p.cellK)[cell]` per face, carry the neighbour index on the track) or the REPORTED drop silently
  goes wrong while the SOLVE stays right — the class of bug that passes every existing test.
- **D-E14-18 Refuse loudly; retire refusals with the lane that earns them.** E14 inherits the entire
  E13 refusal wall for free: `simulate_prep.hpp:492-505` keys on `!input.sourceBodies.empty()` and
  `transient.cpp:171-176` on `!pin.sourceBodies.empty()`, not on body shape, so regions and component
  bodies compose no new mode interactions. New codes in `warnings_registry.cpp`:
  `SOURCE_BODY_REGION_OVERLAP`{crit}, `SOURCE_BODY_REGION_OVERSUBSCRIBED`{crit},
  `SOURCE_BODY_REGION_EMPTY`{warn}, `BAD_HEAT_REGION`{warn}, `LOAD_FACE_UNSUPPORTED`{crit}
  (M2 retires it for all six plate faces; body-owned faces stay ±Z until M4),
  `GRID_CAP_EXCEEDED_AFTER_AUGMENT`{crit}, `SOURCE_BODY_COMPONENT_UNRESOLVED`{warn},
  `SOURCE_BODY_COMPONENT_NOT_ADJACENT`{crit} (a component whose mask touches no other solid would be
  dropped by `componentKeep` (`assemble.cpp:212-229`) and its power booked to `excludedPower` behind a
  generic code — exactly the silent-heat-loss failure D-E13-3 exists to prevent),
  `LOAD_FOOTPRINT_QUANTIZED`{warn}, `LOAD_FACE_NON_PLANAR`{info}, `LOAD_FACE_UNWETTED`{info}.
- **D-E14-19 "Keep the default -y" names the Geometry card's fresh-import default; E14 freezes it and
  the naming goes to the owner.** Verified: `apps/cryostudio/ui/platelab/geometry_panel.cpp:71` sets
  `next.loadFace = cryo::app::LoadFace::NegY` on a FRESH STL import, commented "Users overwhelmingly
  wire the load face to -y … instead of the engine's -z identity". So `-y` IS a real default in the
  one place the owner sees. What it actually does is rotate the imported mesh 90° about X in
  `deriveImportedMesh` (`app_state.cpp:806-816, 824-825`) so the chosen face lands at z-min: it is a
  mesh-IMPORT ORIENTATION, applied before voxelization, and the solver never learns it exists. **Four
  defaults disagree**: the struct/engine default is `NegZ` (`app_state.hpp:257`); the native GUI
  fresh-import default is `NegY`; the web leaves `'-z'` (`src/store/plateMeshState.ts:81`); and `"-z"`
  is the identity sentinel the legacy CLI refuses on (`legacy_plate_cli.cpp:170`) — while the combo
  labels `-z` "bottom, as authored". **OWNER DECISION 2026-09-26 (Q1), superseding the freeze this bullet
  originally proposed:** *"Make it that anything that loads a STL/STEP loads by -y by default."* E14
  UNIFIES THE IMPORT DOORS on `-y` and leaves the stored-value semantics alone — a distinction that
  is load-bearing and must not be collapsed later. (a) **Import doors move to `-y`:** the native
  fresh-import default is already `NegY` (`geometry_panel.cpp:71`, untouched); the web fresh-import
  default (`src/store/plateMeshState.ts:81`) moves `'-z'` → `'-y'`; the legacy CLI's `--mesh` path
  adopts `-y` as the default it applies when a design carries no `meshImport` block; any future
  STEP/CAD door inherits it by construction (D-E14-12). (b) **The STRUCT default stays `NegZ`:**
  `MeshImportSettings::loadFace` (`app_state.hpp:257`) is what a design that OMITS the key
  deserializes to, and `"-z"` is the legacy CLI's identity sentinel (`legacy_plate_cli.cpp:170`)
  meaning "no transform applied". Flipping it would silently re-orient every saved design predating
  the key — a byte-identity break AND a wrong-answer break. The two meanings are now named apart: the
  struct default is the ABSENT/identity value, `-y` is the FRESH-IMPORT default. (c) **Byte identity,
  stated honestly:** every saved design carries `loadFace` explicitly and is unchanged; the one
  behaviour that DOES change is importing a fresh STL through the web or the legacy CLI, which
  previously landed `-z` and now lands `-y`, matching what the desktop has always done. That is the
  point of the owner's decision, it is NOT covered by the absent ⇒ byte-identical claim, and the
  lane that makes the change carries it as its own acceptance bullet naming all three doors.
  (d) The per-load enum stays `LoadFaceDir` so import orientation and per-load face never collide.
- **D-E14-20 Web: the face key round-trips for free, and the web must REFUSE to execute it.**
  Preserve-raw discharges parity only for blocks the web does not execute (the `transientRaw` /
  D-E13-19 pattern). This is not one: `src/engine/plate/voxelize.ts:554` is the bit-exact twin of
  `findLoadedCells` and is executed by `src/engine/plate/forward.ts:323` and
  `src/engine/plate/solveFor.ts:141`, so a preserved-but-ignored `face` key would be silently solved
  on the BOTTOM — a wrong answer, strictly worse than a refusal. Lane B therefore ships a web guard:
  a source carrying a non-default `face` marks the plate input unexecutable with a named reason,
  preserving the key. Regions ride `sourceBodiesRaw`, which the web already preserves at seven sites
  (`designFile.ts:62, 506, 572, 624`; `plateInput.ts:302`; `designAdoption.ts:64`;
  `plateSlice.ts:224`) and never executes, so lane A needs no web change. `src/engine/` is textually
  untouched by every milestone.
- **D-E14-21 Determinism: every new cell set is produced in a fixed index order and consumed in it.**
  Grep guards unchanged. Region partitions are emitted in the body's existing fixed (k, j, i) scan
  order (`voxelize.cpp:584-593`) filtered by membership, never by a hash or set iteration; region
  order is input order; face-load cells keep their in-plane scan order; the D-E14-8 mask is a plain
  `vector<uint8_t>` indexed by cell, order-free by construction. D-N5 thread-count byte-replay applies
  to every new reduction; `-ffp-contract=off` unchanged. Note `cryostudio::determinism_guard` is a
  **directory scan** over `apps/cryostudio/ui/platelab` (`apps/cryostudio/CMakeLists.txt:601-603`
  passing `-DPLATE_SRC_DIR=.../ui/platelab` to `DeterminismGuard.cmake`), so any new authoring file
  dropped there is auto-guarded and may not time-throttle a stroke, animate a selection flash, ease a
  rubber band on a wall clock, or seed from a clock. `render3d.cpp` sits OUTSIDE that scan — that
  loophole must not be used to hide pick math.
- **D-E14-22 Fixtures: additive `modules/voxelize` cases for placement; hand-built ctests with
  realized pins for physics.** `validation/golden/` is a fail-closed ledger (48 cases, retired as
  policy, still enforced) and takes NOTHING. New placement cases go into the EXISTING
  `native/tests/fixtures/modules/voxelize/` directory via `ct::loadModuleCase` — `voxelize-face-load-*.json`,
  `voxelize-rasterize-into-*.json`, and one **non-flat-underside (pedestal) case**, which no existing
  fixture provides and which is the only way the skyline walk's divergence from a naive z-slab becomes
  visible. The five committed files and their `loadedCells` key are not edited. Physics acceptance
  follows E13/P0's shape — hand-built ctests with inline realized pins
  (`plate/tests/source_body_test.cpp` pins `cellCount == 6*6*3`, `grid.nz == 9`,
  `|got − expected| < 5e-3`) — because the closed forms below are dimensionless ratios and analytic
  scalars, not fixture tables. No new `modules/plate/` directory: creating the first one is a
  decision this epic does not need to make.
- **D-E14-23 What E14 deliberately does NOT unify.** D-E13-5 already deferred unifying rects and
  bodies; E14 adds a third load kind, so the deferral is re-recorded with its price rather than left
  to accrete. `HeatSourceRect` carries four decorations with five consumers of their own (TEC
  inversion, IHS split-TIM, solve-for, the jet seam, the transient march), an executed web twin, and
  pointer-identity binding; a region carries none of them. Likewise NOT unified:
  `SOURCE_BODY_RECT_OVERLAP` (`simulate_prep.hpp:520-531`) stays standing — the gesture "draw a rect
  where the hot spot is on this die" is answered by a REGION on that body, which is body-local,
  survives a body move, composes with `powerScale`, and does not require reconciling the four eps
  conventions of D-E14-16.

- **D-E14-24 The under-resolution remedy is an OFFER, not a lecture: a voxel-size advisor with
  one-click apply (OWNER DECISION 2026-09-26, Q6).** The owner's words: *"the size of voxels might be
  too small for the set up, would you like to adjust the size of voxel to the minimum size
  recommended given the current data at X.XXmm?"* — when the authored geometry is finer than the grid
  can resolve, the app proposes the number instead of emitting a warning the user must decode. Shape:
  a PURE `recommendVoxelSize(const PlateSimInput&)` in `cryo_app` (ImGui-free, its own ctest)
  returning `{recommendedDx, reason, limitingFeature, projectedTotalCells, projectedSolidCells,
  exceedsCaps, capToRaise}`. The rule is the shipped one made explicit: every authored feature —
  region, body, rect, IHS slab — needs its smallest extent resolved to at least 2 cells
  through-thickness (the E8 `addedLayers >= 2` rule, `simulate_prep.hpp:397`) and 2 in plane, so
  `recommendedDx = min over features of (smallest extent / 2)`, quantized DOWN to 2 significant
  figures so the offer reads as a round number. It fires only when `recommendedDx < input.voxelSize`
  (the grid is too COARSE for what was authored — the owner's case) and always states the consequence
  in the same breath: projected cell count, projected memory at 64 B/cell
  (`controls_panel.cpp:921-955` already prints that ratio), and, when the recommendation would cross
  `MAX_TOTAL_CELLS` / `MAX_SOLID_CELLS`, WHICH cap and by how much, with raising it offered as an
  explicit second choice rather than done quietly. GUI: a native-only offer card in the Plate sim
  panel (an ImGui popup is acceptable, but the decision and every string live in the model) with two
  buttons — apply, or dismiss for this edit. Accepting writes `plate.voxelSize` through the ordinary
  store action: one undoable edit, one `markPlateInputChanged()`. It never fires mid-solve and never
  changes a value on its own. This REPLACES the "state a target resolution now" recommendation: the
  app computes the target from the data in front of it, and each lane's acceptance keeps stating the
  resolution it was measured at.

## Lanes

Seven independently mergeable stacked PRs, each with a local demo before any push.

- **M0 — bodies under channels (adopt the recorded D-E13-21).** `CoupleArgs::{addedLayers, cellK,
  interfaces}` + `&prep.bodyTracks` at the three coupled sites and the three `finalizeResult` calls
  (`simulate.cpp:306, 356, 401`); lift `input.channels` from the `SOURCE_BODY_MODE_UNSUPPORTED` arm
  (`simulate_prep.hpp:492-505`). All new parameters defaulted. ~150 lines.
  Acceptance: (i) all 48 `validation/golden/cases` byte-identical (`npm run goldens:check` reports 0
  modified) and `coupled::coupled_golden` (7 cases), `coupled::coupled_parallel`, `plate::couple`,
  `plate::couple_invariants`, `plate::singlephase_unit`, `plate::supercritical_unit` pass unchanged;
  (ii) a 60×60×8 mm channelled plate with one 20×20×2 mm body at 100 W solves with
  `r.sourceBodies->size() == 1`, `cellCount == 800` (`==`, the eps-EXCLUSIVE fill at dx = 1 mm),
  `energyBalance.relError < 1e-8`, and `SOURCE_BODY_MODE_UNSUPPORTED` absent; (iii) body faces are
  adiabatic under `InternalChannels` — zero wetted faces at `k < addedLayers`, asserted on the cell
  set, not inferred; (iv) with `cellK` present the body-face conductances match a hand-computed
  `dx·harmonic(k_Si, k_Cu)` to 1e-12 rel on every mating face, and with `cellK` absent the run is
  bitEqualF32 to the pre-M0 channels run; (v) `CRYO_HOST_THREADS=1` vs `=4` CLI dumps byte-equal;
  (vi) no `*_ENGINE_VERSION` bump, `(NO BUMP)` ledger entry present.
  Gate: `ctest -R "coupled::(coupled_golden|coupled_parallel|determinism_guard)|plate::(couple|couple_invariants|source_body|singlephase_unit|supercritical_unit|system|determinism_guard)"` + `npm run goldens:check`.
  Demo: two dies on a channelled plate, junction numbers read from `--dump-plate-json`.

- **M1 — heat regions inside a source body (engine + design file + CLI).** `SourceBodySpec::regions{}`;
  the partition at `simulate_prep.hpp:827`; the present-IFF `loadPlacements` block; four warning codes;
  the design-file read/write/patch triple; `powerScale` coherence. ~450 lines. No GUI — authored in
  JSON, demoed through the CLI.
  Acceptance: (i) **absent ⇒ byte-identical**, proven by `plate::heat_region absentIsAbsent`: with
  `regions` empty the result carries no `loadPlacements` block, the field is bitEqualF32 to the
  pre-M1 run, and the CLI dump of `plate-e13-two-dies-p1.design.json` is byte-identical before/after
  the branch; plus `ctest -LE gpu` at 197/198 (the one pre-existing `cryostudio::solver_thread` arm64
  CHF drift) and all 48 goldens unmoved; (ii) partition completeness on a 20×20×2 mm die at dx = 1 mm
  (`cellCount == 800`) with one 6×6 mm full-depth region at 60 W: `regionCellCount == 72` (`==`),
  `unclaimedCount == 728` (`==`), sum `== 800` (`==`); (iii) `appliedPower == 100.0` (`==`),
  `|Σ p.neumann over body cells − 100.0| ≤ 1e-12`, `energyBalance.relError < 1e-8` (realized E13/P0
  tier 7.9e-9); (iv) **the dimensionless gate** — for an N-layer body of footprint area A,
  `T_0 - T_{N-1} = \frac{P \cdot dx}{k \cdot A}\sum_{m \leq N-2} F_m`, so all-power-in-the-far-layer / uniform is EXACTLY
  **2.000** for every N, dx, k and A, and mating-layer-only is exactly 0; pinned at **2.000 ± 5e-4
  relative** (the band the shipped `source_body_test.cpp:194-197` 5 mK-on-9.259 K pin actually holds;
  1e-6 is not achievable because 3-D edge spreading does not cancel between the two profiles) and the
  mating-only span at `\leq 1e-9\ \text{K}`; (v) the shipped uniform closed form `P \cdot dx \cdot (N-1)/(2 k A)` still holds
  to 5 mK, and one region covering the whole body at 100 % reproduces the uniform field to `\leq 1e-9\ \text{K}`;
  (vi) **realized-footprint readout** — a centred 8×15 mm region at 100 W inside gpu-1 reports
  `landedArea` 112.0 mm² / `fluxDensity` 892857.1 W/m² / interface drop 49.1071 K at dx = 1 mm and
  120.0 mm² / 833333.3 W/m² / 45.8333 K at dx = 0.5 mm, with `LOAD_FOOTPRINT_QUANTIZED` firing at
  1 mm (−6.7 %) and silent at 0.5 mm; (vii) **junction payoff** — the same 100 W concentrated into
  that region lands the junction STRICTLY between the uniform 275.83913 K and the
  shrunken-die upper bound 325.64617 K (both re-measured at review time; the bound is a smaller
  BODY, not a region, so it over-states the region effect — see "Why"), the realized value is pinned
  EXACT at 1e-6 rel on the first run, and the rise over uniform is asserted `\geq 5\ \text{K}` so the gate proves
  the feature does something a reader can feel; (viii) refusals
  fire with exact multiset + text: `\Sigma\ 1.2\times` ⇒ `SOURCE_BODY_REGION_OVERSUBSCRIBED` critical with
  `ok == false`; two regions sharing a cell ⇒ `SOURCE_BODY_REGION_OVERLAP`; a 0.4 mm region at
  dx = 1 mm ⇒ `SOURCE_BODY_REGION_EMPTY` with its watts in `droppedPower` and `POWER_DROPPED` raised;
  regions + transient ⇒ `TRANSIENT_UNSUPPORTED_MODE`; (ix) design file — a design without `regions`
  serializes byte-identical (`--save-roundtrip` doc-preserving=1 fresh-build=1), a two-region block
  round-trips with exactly those bytes, one malformed entry ⇒ the WHOLE array absent with the design
  otherwise loading, preset apply clears, `loadDesign` without the key clears a stale block;
  (x) `CRYO_HOST_THREADS=1` vs `=4` byte-equal, GPU vs CPU `\leq 1e-3\ \text{K}` (realized 1.4e-5 K at 0.25 mm), a
  second in-process run bitEqualF32.
  Gate: `ctest -R "plate::(heat_region|source_body|system|voxelize|determinism_guard)|cpu::conduction_golden|app::(app_state|plate_loop_config)|cryostudio::(plate_cli_json|plate_e2e)"` + `npm run goldens:check`.
  Demo: `plate-e14-die-region.design.json` through the CLI with the (vi)/(vii) numbers.

- **M2 — loads on any faceS, simultaneously (engine only).** `HeatSourceRect::face{}` + `LoadFaceDir`;
  `findLoadedCellsOnFace`; the side-face bottom-bbox-plane datum with `addedLayers` compensation; the
  additive `loadFaceMask` plus the no-warning pre-pass; `solve_for.cpp:61-73` dispatch; the web
  unexecutable guard. ~350 engine + ~40 web lines. No GUI.
  **PLURAL BY REQUIREMENT (owner, 2026-09-26).** The lane is "loads on any faceS": N loads on N
  DIFFERENT faces must compose in ONE solve, not one chosen face per run. The owner's case is a
  memory module — *"if you cool RAM with anything that's not stagnate air, the cooling takes place
  over the RAM sticks from above, and the load from the ICs are from the side of the sticks"* — heat
  entering through ±x while the coolant wets +z, simultaneously. The design already admits it (the
  face tag is per `HeatSourceRect`, D-E14-6; the exclusion mask is per (cell, dir), D-E14-8), but it
  is now a STATED requirement with its own gate rather than an emergent property, because two things
  could quietly break it: a mask keyed per CELL instead of per (cell, dir) would unwet a cooled face
  the moment an adjacent face is loaded, and a placement walk that assumed one face per solve could
  reuse a scratch buffer across rects. Both are forbidden. Added acceptance: **(xii) the RAM case** —
  a 120 × 30 × 8 mm bar wetted on +z under `AllExceptBase`, carrying 40 W on `NegX` and 40 W on
  `PosX` SIMULTANEOUSLY, solves with `appliedPower == 80.0` (`==`), `energyBalance.relError < 1e-8`,
  a `loadPlacements` block of exactly two entries, the +z wetted-face count IDENTICAL to the same
  design with no loads at all (the mask unwets only the two loaded dirs — asserted on the face set,
  not inferred), and mirror symmetry `|T[i] − T[mirror_x(i)]| ≤ 1e-9 K` over every finite cell; and
  **(xiii) corner ownership** — a single cell carrying one loaded face and one wetted face appears
  exactly once in the Neumann list and exactly once in the Robin list.
  Acceptance: (i) **byte freeze with `face` absent** — 48 goldens, `ctest -LE gpu` 197/198, every CLI
  dump bit-frozen; the `wetted` / `wettedVoid` / `dir` / `exteriorUnwetted` arrays bit-identical on
  the sample plate under both `AllExceptBase` and `InternalChannels`; the warnings vector identical
  in content AND order; `git diff main..HEAD -- native/libs/conduction/src/assemble.cpp
  native/libs/conduction/src/cg_cpu.cpp native/libs/conduction/shaders
  native/libs/conduction/src/mg_hierarchy.cpp` EMPTY; (ii) **exact degeneracy** —
  `findLoadedCellsOnFace(·, dir = 4)` is ORDER-EQUAL (element for element, not merely set-equal) to
  `findLoadedCells(·)` on the four `modules/voxelize` grids that carry the key and on all five
  `jet_seam_test.cpp:203-212` rect cases including `cell-centre-aligned corners`; (iii) **±X and ±Y
  mirror isotropy at the plate layer** — on an x-symmetric plate with uniform h, a 200 W load on
  `NegX` and its mirror on `PosX` give `|T_a[i] − T_b[mirror(i)]| ≤ 1e-9 K` over every finite cell
  with identical NaN masks and `\left|Rjc_a - Rjc_b\right| \leq 1e-9 \cdot Rjc_a`; repeated for the ±Y pair. The ±Z pair
  is deliberately EXCLUDED from this gate and covered by (iv) instead, because `faces.cpp:147`
  unconditionally unwets the base plane in every mode, so a NegZ/PosZ pair is not a mirror image and
  the assertion could not hold; (iv) **±Z closed form at the conduction layer**, where the Robin list
  is built by hand: the six rotations of one 1-D column give bit-identical T sequences after index
  permutation and each matches `T = \frac{Q \cdot (N-1) \cdot dx}{k \cdot A} + \frac{Q}{h \cdot A}` to `\leq 1e-6\ \text{K}` (the shipped
  `cpu::conduction_perface` tier); (v) **the wetting delta is measured, not asserted** — a 200 W +z
  load on the sample plate under `AllExceptBase` conserves energy to relError `\leq 1e-8`, and the same
  case with the mask disabled by a debug switch is run once, its ΔTmax REALIZED and pinned EXACT at
  1e-6 rel, with the test asserting only its SIGN (masked is hotter) rather than a fabricated
  magnitude; (vi) **side-face datum stability** — the same ±x rect with and without a source body
  present selects an IDENTICAL cell set (set equality, not count equality); (vii) depth/skyline on
  the new pedestal fixture — landed cells follow the per-column skyline, `depthSpanCells > 0`, and
  `LOAD_FACE_NON_PLANAR` (info) fires; (viii) an overhanging rect that today runs at 2× the authored
  flux silently now reports `landedArea` < authored and raises `LOAD_FOOTPRINT_QUANTIZED`; (ix) web —
  a non-default `face` round-trips byte-for-byte through parse→save (vitest) AND marks the plate
  input unexecutable with a named reason; `git diff --stat -- src/engine` EMPTY; (x) thread-count
  byte-replay on a +x case, GPU vs CPU `\leq 1e-3\ \text{K}` on a +z case.
  Gate: `ctest -R "cpu::conduction_golden|conduction::|plate::(voxelize|jet_seam|heat_region|source_body|system|solvefor|couple)|coupled::coupled_golden"` + `npx vitest run src/store` + `npm run goldens:check`.
  Demo: a six-face dump with the realized isotropy spread and the (v) masked/unmasked delta.

- **M3 — `rasterizeMeshInto` (pure extraction).** ~150 new / ~250 touched lines, no new type, no
  caller change, no behaviour delta. Independently mergeable; de-risks M4 completely.
  Acceptance: (i) all five `modules/voxelize` cases reproduce BIT-EXACTLY — `nx/ny/nz/dx/origin`,
  `solid`, `solidCount`, `solidHash`, `cls`, `wetted`, `wettedVoid`, `exteriorUnwetted`,
  `loadedCells`, `warnings` — including `voxelize-small-box-shifted-origin` (origin
  [0.0032, −0.0047, 0.0011]) and the `voxelize-oversized-grid` refusal path; (ii) a direct
  differential test — `rasterizeMeshInto(voxelize-derived shape, same mesh)` produces a `solid` array
  `==` to `voxelize()`'s for all five fixture meshes and for the sample plate at dx ∈ {1.0, 0.5} mm
  (`solidCount` 23,200 and 185,600 respectively, `==`); (iii) two-mesh sanity — a 10 mm box and a
  disjoint 4 mm box into one 1 mm grid yield `solidCount == 1000 + 64` (`==`) and the union mask
  equals the OR of the two single-mesh masks (`==`); (iv) `CRYO_HOST_THREADS=1` vs `=4` byte-equal on
  the two-mesh case; (v) `git diff --stat` on `native/libs/conduction` and `native/libs/core` EMPTY.
  Gate: `ctest -R "plate::(stl|voxelize|system|e2e_design)|cpu::conduction_golden"` + `npm run goldens:check`.
  Demo: the five-fixture bit-exact rerun plus the two-box union count.

- **M4 — mesh-backed source bodies from assembly components.** `SourceBodySpec::component{}`; a
  component arm in `augmentGridForBodies`; DERIVED mating cells (six-neighbour adjacency) replacing
  the `k == addedLayers − 1` assertion (`voxelize.cpp:590`); `{bodyCell, plateCell, R″}` interface
  pairs (the operator already recovers direction by neighbour-table scan, `assemble.cpp:407-427`, so
  this is producer-only); the component's exterior faces joining the M2 mask; a column-set
  rect-overlap test; the D-E14-14 cap re-check; the `finalizeResult` drop-recovery fix of D-E14-17.
  ~450 lines.
  Acceptance: (i) **the cross-check that matters** — a two-component STL (a 60×60×8 mm plate with a
  flush 20×20×2 mm box beneath) tagged `component = 1` produces a cell set EXACTLY EQUAL to the
  equivalent analytic box body, `cellCount == 800` (`==`), and the two solves are bitEqualF32 on
  every finite cell; (ii) derived mating — `matingCells.size() == 400` (`==`) for the flush box, and
  for a stepped component the derived set equals the hand-enumerated adjacency list (`==`) where the
  flat-layer assertion would have been wrong; (iii) an L-shaped component places a hand-counted
  `cellCount` (pinned `==`), reports `fidelity == "p1-in-matrix"`, `energyBalance.relError < 1e-8`;
  (iv) regions on a component body select the hand-enumerated cell set (`==`) and their `TpeakRegion`
  exceeds uniform by a realized, pinned margin; (v) refusals — index out of range / hidden / no
  imported mesh ⇒ `SOURCE_BODY_COMPONENT_UNRESOLVED` with power in `droppedPower`; a non-adjacent
  mask ⇒ `SOURCE_BODY_COMPONENT_NOT_ADJACENT` critical with `ok == false`; a component pushing past
  the caps ⇒ `GRID_CAP_EXCEEDED_AFTER_AUGMENT`, **and the SAME design with a BOX body of equal extent
  still succeeds** (proving the new check is gated and nothing shipped moved); (vi) the reported
  interface drop after the D-E14-17 fix matches the analytic `q'' \cdot R''_{eff} \cdot 1e-6` to 1e-9 on a
  two-material stepped body, where the pre-fix single-`ka` recovery is provably wrong; (vii) byte
  freeze with `component` absent across every M1/M2 gate and the 48 goldens; `component` round-trips
  as one integer key after `material`; (viii) thread-count byte-replay; GPU vs CPU `\leq 1e-3\ \text{K}`.
  Gate: `ctest -R "plate::(voxelize|source_body|heat_region|system|e2e_design|determinism_guard)|cpu::conduction_golden|app::app_state|cryostudio::plate_cli_json"` + `npm run goldens:check`.
  Demo: an assembly STL whose package component is tagged as a die, solved, with per-body numbers.

- **M5 — pre-solve 3-D pick infrastructure (read-only).** `pickVoxelFace` beside `pickVoxelRay`; a
  ray-triangle test over `CadSurfaceRef` for the PRE-solve preview; `CadSurfaceRef::bodyIndex{}`
  (trailing optional, the `tint{}` precedent); a hover readout naming the picked (owner, face,
  plate-local u/v in mm). No authoring — demonstrable alone, and it isolates the pick's correctness
  from the editor's. NOTE the face is NEW code, not a recovered discard: the DDA at
  `render3d.cpp:312-321` takes the winning branch but stores no axis index, and the slab test at
  `:259-272` does `tEntry = std::max(tEntry, t1)` with no axis tracking and `tEntry` initialised to
  0.0, so a ray originating inside the grid AABB has no entry face at all and must be handled
  explicitly.
  Acceptance: (i) `pickVoxelFace` returns the analytic entered face for six axis-aligned camera
  positions on a unit box at every cell of a 7×7 probe grid (294 assertions, all `==`), bit-stable
  across reruns; (ii) a ray entering through the +x slab returns `dir == 1` (`==`), and a ray
  originating INSIDE the AABB returns the documented no-entry-face sentinel rather than a wrong face;
  (iii) ray-triangle against `sourceBodyBoxMesh`'s 12 triangles returns the analytic face and a hit
  `t` within 1e-12 of hand-computed for the six face normals, and a grazing ray at 89.9° returns a
  miss, not a wrong face; (iv) `CadSurfaceRef::bodyIndex` absent ⇒ every existing `render3d_test`
  pixel probe byte-unchanged (note the shipped shape is ONE owned surface per body —
  `cad_plan.cpp:97-98` — i.e. 2 bodies add 24 triangles across 2 surfaces, the E13/P2-GUI (v) pin);
  (v) the picker is disabled with a pinned model string while `cutoff3d >= 0`, because the documented
  DDA/renderer divergence (`render3d.hpp:100-115`) can return a cell the renderer never painted —
  accepted for a tooltip, not for authoring; (vi) plate-local readback matches
  `(world − grid.origin)·1e3` to 1e-9 and agrees with the 2-D load-map editor for the same point;
  (vii) **measured interaction cost** — per-frame hover pick over the largest committed assembly
  mesh is timed and pinned under 4 ms (the 60 fps budget quarter) on this box, or a BVH lands in this
  milestone rather than being discovered as necessary in M6; (viii) `cryostudio::determinism_guard`
  green with the new files.
  Gate: `ctest -R "cryostudio::(render3d|plate_viewport_model|determinism_guard)|app::plate_geometry"`.
  Demo: hover any face of the pre-solve CAD preview and read back the coordinates you would type.

- **M6 — region and face authoring in the 3-D preview.** A new ImGui-free
  `ui/platelab/region_editor_model.{hpp,cpp}` with its own ctest holding ALL logic; a MODAL "Place
  region" / "Place load" toggle flipping `orbitable`; `LoadMapPaintKind::Region` via a NEW 6-arg
  `loadMapPaintPlan` overload (the 5-arg one forwards); tinted quads in 3-D; per-placement result
  rows; the advisory string set. Typed fields land with M1/M2 in the body list
  (`loadmap_editor.cpp:1134-1403`, under the shipped `PlateDraftDomain::LoadMapBodies` idiom) so no
  engine milestone blocks on the GUI.
  Acceptance: (i) **pick↔engine agreement** — over `\geq 200` sampled rays across the sample plate the
  picked (cell, dir) equals what `findLoadedCellsOnFace` charges for the resulting rect, 200/200, and
  a deliberate overhang case reports the disagreement at authoring time rather than producing it in a
  result; (ii) `regionFromPick` for all six faces with exact mm values and the snap/clamp ladder
  mirroring `withIhsBlockGeom`; `withRegionFace` re-projects u/v onto the new axis pair with pinned
  values; `withDuplicatedRegion` tiles right with a unique id and falls back to +2/+2; `normalizeRegionIds`
  fills empties (`design_file.cpp:349-353` drops the WHOLE block on one empty id); (iii)
  `loadMapPaintPlan` layering plate → IHS → body → region → source with exact mm values and the y
  flip, the 5-arg forward keeping `loadmap_test.cpp` byte-unchanged, and `applyHeatRegions` advancing
  `plateInputRevision` by exactly 1; (iv) **gesture** — any new control line is drawn BEFORE
  `const ImVec2 avail = ImGui::GetContentRegionAvail()` (`plate_viewport.cpp:327`) or it reintroduces
  the documented frame-to-frame scrollbar oscillation (`:305-326`); with the tool armed `orbitable`
  (`:450`) is false and a drag places instead of orbiting; disarmed, the camera drag is byte-identical
  to today; the `InvisibleButton` at `:374` is widened to
  `ImGuiButtonFlags_MouseButtonLeft|Right` so right-drag still orbits; (v) advisory sentences
  byte-pinned with fixed join order and wrap plans at 340·us and 400·us with every new cell < 340;
  controls stay ENABLED (the disable-with-reason class was retired); (vi) result rows present-IFF
  `result->loadPlacements`, an unresolved region ⇒ tone Warning with a tooltip naming ONLY fired codes
  via `hasWarning`, every new constant passing `isRegisteredCode`; (vii) `geometry_panel.cpp:71`
  untouched — the fresh-import load face is still `NegY`, verified by the existing marker test;
  (viii) `cryostudio::determinism_guard` green; no `*_ENGINE_VERSION` bump.
  Gate: `ctest -R "cryostudio::(region_editor_model|plate_panel_model|results_panel_model|render3d|plate_lab_view_model|plate_viewport_model|determinism_guard)|app::(loadmap|app_state)"` + `npx vitest run src/store`.
  Demo (owner rule, recorded in the status doc before any push): on the DGX Spark
  `native/build/dev-linux-gcc`, import an assembly STL, tag a component as a die, click a 60 W
  hot-spot region onto its top face, click a 30 W load onto the plate's +z face, solve, read both
  placement rows, and confirm the advisory names the wetted-area delta.

## Risks and model boundaries

- **Die resolution is the credibility risk and E14 does not fix it.** A real GPU die is ~25×31 mm and
  ~0.8 mm thick; two layers through-thickness needs `dx \leq 0.4\ \text{mm}`. On the 60×60×8 mm sample plate the
  **solid** cap binds first, at `dx \approx 0.34\ \text{mm}` (~541 k solid at 0.35 mm, 600 k at ~0.338 mm) while the
  total is still only ~680 k of the 2.5 M allowance — so the warning a user gets names the solid cap,
  not the voxel size they were reaching for. Both caps are per-solve overridable up to `2^{31}-1`
  (`types.hpp:1141, 1146`), and the measured 18.4 M-cell run above fits in 4.34 GB, so memory is not
  the wall — wall-clock and honesty are. A region smaller than a voxel resolves to ZERO cells and
  books its power to `droppedPower` with `SOURCE_BODY_REGION_EMPTY`, which is honest but may read as
  "it did nothing". The real fix is P3.
- **The cap hole is real and partly left open on purpose** (D-E14-14). Closing it for the shipped IHS
  path would turn currently-succeeding solves into refusals — a MOVEMENT — so that half stays open
  and is recorded as its own version event. The asymmetry is deliberate.
- **A loaded face stops being a cooled face, and the user must see it.** Authoring a +z region removes
  wetted area there, so `Qout`, `wettedArea` and `Rjc` all move relative to the same design without
  it. Correct physics, still absent ⇒ byte-identical, but `LOAD_FACE_UNWETTED` must state the delta in
  m² plainly or it reads as a bug. **The magnitude is NOT modest, and the estimate this bullet
  originally carried was wrong:** the per-face ratio is `\approx 1.3\%`, but the realized solve-level effect
  measured at integration is **6.30 K, about 24 % of the junction rise** (D-E14-8). A user who moves
  a load onto a cooled face will see a number move by more than they expect, so the disclosure has to
  be prominent, not a footnote.
- **A pre-existing hazard is named and NOT fixed.** On a non-flat underside a recessed load column
  sits at `k > baseLayers`, so its own −z face is exterior and IS wetted under `AllExceptBase` —
  simultaneously a Neumann source and a Robin face. E14 inherits it identically for tagged and
  untagged `-z` loads (D-E14-10); fixing it would move an already-shipped population.
- **`TbaseAvg` / `Rjc` get less meaningful, by decision** (D-E14-17). Anyone quoting `Rjc` from a
  multi-face or region design is quoting a mixed quantity, and the results panel must not present it
  as the junction-to-coolant resistance of any particular thing.
- **`finalizeResult` carries a second, hand-rolled copy of the operator** (`simulate_prep.hpp:320-345`).
  Derived mating faces, non-+z interfaces and any future per-region material break the REPORTED drop
  while leaving the SOLVE correct — the class of bug that passes every existing test. M4 fixes the
  recovery before it needs to; per-region material is a non-goal until then.
- **Four eps conventions, and E14 adds two consumers to them** (D-E14-16). An author who expects a
  region and a rect at identical coordinates to agree at edge-flush positions will be wrong — measured:
  112 vs 128 cells for the same authored box at dx = 1 mm.
- **Footprint quantization is worth 4.5 K and is invisible today.** The 5 % `LOAD_FOOTPRINT_QUANTIZED`
  threshold is a judgement call that will either nag or miss; expect to tune it once against real
  designs.
- **Iteration cost.** E13/P1 measured +18 % CG iterations (219 → 259) from the scalar-G preconditioner
  on a TIM-heterogeneous field. E14 adds no new heterogeneity (per-region material is a non-goal), so
  the number should not move; mitigation of record remains restricted-conductance MG, never a looser
  tolerance. Note `buckets` is one heap vector per XY column (`voxelize.cpp:178`) — 57,600 vectors at
  dx = 0.25 mm on a 60×60 plate — which M3's two-mesh path will meet before the solver does if caps
  are ever raised.
- **Schema fragility multiplies.** `design_file.cpp:345-415` adopts `sourceBodies`/`interfaces`
  ALL-OR-NOTHING: one bad field and the entire array is absent while the design otherwise loads. A
  richer per-body schema widens that blast radius; moving to per-entry rejection with a warning is a
  live question E14 does not answer.
- **Seven stacked PRs on top of four already open** (#70 → #69 → #68 → #67). A rebase storm is the
  likeliest schedule risk, and it is the reason M1 and M2 — which need only M0 — are sequenced ahead
  of M3 and M4.

## Non-goals (E14)

Web EXECUTION of regions, face loads or component bodies (`src/engine/` is textually untouched;
`git diff --stat -- src/engine` EMPTY is an acceptance bullet, not a hope). Any change to
`findLoadedCells` or to the 2-D load-map editor's existing behaviour. Any change to the STORED
meaning of `MeshImportSettings::loadFace`: the struct default stays `NegZ` (the absent/identity
value) while the IMPORT DOORS unify on `-y` per the owner's Q1 decision (D-E14-19). STEP/CAD import
(recorded in D-E14-12; its own epic). Non-uniform,
locally-refined or octree grids (still P3). Redefining `TbaseAvg`/`Rjc`. Closing the cap hole for the
IHS path. Per-region MATERIAL (only per-region POWER). A second imported STL with its own unit,
orientation and transform — geometry comes from a component of the already-imported assembly
(D-E14-12); a sidecar re-import or a content-hash mesh library is the recorded next step, never
embedded base64. Arbitrary (non-90°) mesh rotation. Unifying rects, bodies and regions (D-E14-23).
Lifting `SOURCE_BODY_RECT_OVERLAP`. Regions or component bodies in the transient march, or with
flooded pool, bath, TEC, solve-for or a meshed IHS slab (inherited E13 refusals; channels retires in
M0). Making `classifyJetFootprint` face-general — it stays +z-only by decision. A new
`modules/plate/` fixture directory.

## Owner decisions (answered 2026-09-26)

The plan was APPROVED on 2026-09-26 and all seven questions answered. Verbatim answers and what each
changed:

1. **Import default.** *"Make it that anything that loads a STL/STEP loads by -y by default."* ⇒
   D-E14-19 rewritten: the import doors (native, web, legacy CLI, any future STEP door) default to
   `-y`; the struct default stays `NegZ` as the absent/identity value; the web + CLI change is called
   out as a deliberate, NOT-byte-identical behaviour change with its own acceptance bullet.
2. **Model fidelity.** *"Outline for now. Bonus if we can load CAD models of a given GPU."* ⇒
   component-outline bodies as planned (M4); STEP/CAD import recorded in D-E14-12 with its honest
   cost (a B-rep kernel is a new dependency; export-to-STL works today).
3. **Region power.** *"Watts."* ⇒ D-E14-4 stands; oversubscription refuses.
4. **Face patches.** *"No separate kind as you suggested."* ⇒ a one-layer region IS the face patch.
5. **Bodies under channels.** *"Yes, let's ship."* ⇒ M0 is the first stacked PR of E14.
6. **Under-resolution.** A pop-up offering the recommended voxel size ⇒ NEW D-E14-24 (voxel-size
   advisor with one-click apply), replacing the "state a target resolution" recommendation.
7. **3-D placement gesture.** *"Place región toggle for now."* ⇒ the modal toggle in M6 as
   recommended; a held-modifier variant stays unbuilt.

Plus one scope instruction, folded into M2: loads on any *faces*, plural and simultaneous (the RAM
case — cooled from above, loaded from the sides).

## Open questions as originally put to the owner (all answered above)

1. **"-y" — confirming what we found, plus one real bug behind it.** Your sentence is correct and we
   can point at the line: a FRESH STL import overrides the load face to `-y`, commented "Users
   overwhelmingly wire the load face to -y". What it actually does is rotate the imported mesh so that
   face lands at the bottom — it is a mesh-IMPORT orientation, not a per-load face, and the engine only
   ever loads the bottom. **Recommendation:** read your sentence as "don't change the authoring
   behaviour", which is what E14 commits to — that default untouched, per-load default = the plate
   underside, every pre-E14 design byte-identical. **Separately, please confirm you want this LOGGED as
   a bug rather than fixed inside E14:** the same STL gives a different solve mesh depending on which
   door you came in (app `-y`, web `-z`, CLI `-z`). Folding that in would mix a behaviour change into
   an epic whose whole claim is byte identity.
2. **"Load a model of the GPU" — outline fidelity or stack fidelity?** A voxelised outline buys package
   silhouette; a stack of boxes with materials and interfaces (die / TIM1 / IHS / TIM2) buys the IHS
   spread term, which is what actually sets junction temperature. **Recommendation:** take outline
   fidelity now via component tagging (M4) because it is unexpectedly cheap — one integer, no second
   import — and schedule stacks as the immediate follow-on epic. That ordering gives you the literal
   ask this epic and the better physics next.
3. **Region power in absolute watts or as a fraction of the body?** **Recommendation:** watts. They
   match the spec sheet ("the die is 700 W of the 750 W package"), cost one line of `powerScale`
   coherence, and a hard refusal when regions oversubscribe the body. Fractions compose automatically
   but force every authoring surface to speak in ratios and have no meaning for a plate-face load.
4. **Should a heat region also be authorable as a 2-D patch on a die's underside?**
   **Recommendation:** no separate kind — a one-layer-thick box IS the face patch, and keeping one
   concept avoids a second region type. Revisit only if authoring proves clumsy in M6.
5. **Land M0 (bodies under channels) first as part of E14?** It is recorded E13 scope at ~150 lines.
   **Recommendation:** yes. Without it every E14 demo is a uniform-h rig rather than a tray of dies on
   a channelled cold plate, and it collides with lane B in the same four files if deferred.
6. **What is the smallest die feature the product must resolve?** **Recommendation:** state a target
   now — e.g. "a 25×31 mm die resolved to 0.5 mm in-plane and one layer through-thickness, on plates
   up to 120×120 mm" — so E14's acceptance numbers are honest about what they do and do not prove, and
   so the cap defaults get raised deliberately rather than by accident.
7. **Modal placement tool, or a modifier-key gesture?** Left-drag is unconditionally orbit today.
   **Recommendation:** a modal "Place region" toggle that disarms orbit — discoverable, one boolean,
   and it avoids porting the Workshop's interaction-state machine. A modifier key is faster to use and
   worse to discover.

## Amendment 2026-10-28 — M4/M6 gate names and two recorded deviations

M4 and M6 landed in PR #74 and were audited on 2026-10-28; the dispositions are in
[the status record](design/e14-load-placement-status.md#audit-and-completion--2026-10-28). The plan
text above is unchanged. Three corrections matter to anyone running the gates or reading D-E14-3
and D-E14-18.

1. **Gate names.** The M4 gate above omits the component tests that discharge it, and the M6 gate
   omits the picker model. Corrected gates (every name is a registered ctest):
   - M4: `ctest -R "plate::(voxelize|source_body|component_body|heat_region|load_face|system|e2e_design|determinism_guard)|cpu::conduction_golden|app::(app_state|loadmap|voxel_advisor)|cryostudio::(plate_cli_json|component_authoring_input|component_authoring_e2e|component_no_plate_refusal|component_no_plate_refusal_transient)"`
     + `npm run goldens:check`; and, locally on a box with a working Vulkan driver,
     `ctest -R "gpu::plate_component_body_parity"` (gpu-labelled, so `-LE gpu` excludes it).
   - M6: `ctest -R "cryostudio::(region_editor_model|plate_panel_model|results_panel_model|pick3d_model|render3d|plate_lab_view_model|plate_viewport_model|determinism_guard)|app::(loadmap|app_state)"`
     + `npx vitest run src/store`.

   Registered for M4/M6 after the plan was written: `plate::component_body`,
   `gpu::plate_component_body_parity`, `cryostudio::component_authoring_input`,
   `cryostudio::component_authoring_e2e`, `cryostudio::component_no_plate_refusal` and
   `cryostudio::component_no_plate_refusal_transient`. No new UI ctest exists for M6;
   `cryostudio::pick3d_model` is M5's and is added to the M6 gate because it now also pins the
   pre-solve cutoff rule and tagged-component picking.
2. **D-E14-3 — component-region datum (deviation, recorded and accepted).** D-E14-3 measures region
   z downward from the mating plane. A component body has no single mating plane, so for a
   component the datum is its CAD bbox: x/y from the min corner and z downward from the max z.
   For a component above the plate, z = 0 is therefore the face farthest from the plate. Box
   bodies keep the mating-plane datum. Pinned by `plate::component_body` (a half-depth region on a
   lower component selects k = 1, on an upper component k = 9).
3. **D-E14-18 — component adjacency (stricter than the plan, recorded and accepted).** D-E14-18
   refuses a component whose mask touches no other solid. As built, every component voxel island
   must be six-neighbour face-adjacent to the untagged plate mask: a component whose only contact
   is another source body (a tagged component or an analytic box) refuses with
   `SOURCE_BODY_COMPONENT_NOT_ADJACENT`, because interfaces mate only to `plate` (D-E13-4) and
   body-to-body mating is not modelled. Pinned by `plate::component_body`'s "stacked component
   touching only another body refuses".

The remaining deviations and boundaries (the D-E14-14 gate reaching v0.10.0 region-bearing box
designs, `SOURCE_BODY_COMPONENT_OUTSIDE_GRID`, region-key qualification, the analytic-box swap) are
in the status record's "Recorded, accepted" list.
