# E19 kickoff — Resolved single-phase coolant flow coupled to voxel conduction

Status: Adopted on 2026-12-08 through the PLAN-v2 amendment "2026-12-08 — E19 adopted: resolved
single-phase laminar coolant flow (F2-SP)" (D-E19-2; see the
[appendix](#appendix-plan-v2-adoption-amendment)). Drafted on 2026-12-03 on branch
`agent/e19/kickoff-draft` at `b4f1046`. Nothing in this document is built. α may run as a spike that
merges nothing; it has not started, and no other milestone has. Each decision's Status line gives
the owner's ruling. Under the reading key of [SCOPE-STATUS.md](SCOPE-STATUS.md) this is an adopted
epic for work in the category "Requires new physics or architecture" (SCOPE-STATUS.md:11-12).

Status table: [e19-sp-flow-field-status.md](design/e19-sp-flow-field-status.md), created at
adoption with every row NOT STARTED; a row leaves that state only with command-verified evidence.
Plan ledger: [PLAN-v2.md](PLAN-v2.md). Scope key:
[SCOPE-STATUS.md](SCOPE-STATUS.md). The 1-D model this epic is checked against:
[sp-duct-model.md](design/sp-duct-model.md) and [PLAN-E18-kickoff.md](PLAN-E18-kickoff.md) (spec
2D). The precedent for a solver-class epic: [PLAN-E16-kickoff.md](PLAN-E16-kickoff.md). Reference
case: [reference-case-ansys-twin.md](specs/plan/reference-case-ansys-twin.md).

Code paths: a path that starts with `libs/` or `apps/` is relative to `native/`. A bare file name is
unique under `native/` (outside `third_party/`). A `singlePhase/` or `label.cpp` path is relative to
`native/libs/plate/src/channels/` for `.cpp` files and to
`native/libs/plate/include/cryo/plate/channels/` for `.hpp` files; `singlePhase/couple.cpp` is the
single-phase couple, not `channels/couple.cpp`.

**What the owner asked for.** A resolved 3-D velocity field for single-phase coolant in cold-plate
channels, coupled to the existing voxel conduction solve (conjugate heat transfer, CHT). The first
deliverable was this kickoff, drafted on 2026-12-03 and adopted on 2026-12-08. The work is native
only: `src/` (the web app) is frozen. Two-phase CFD is F3, which stays a durable boundary.

Work-item tiers are the three tiers defined in the header of section 4 of [PLAN-v2.md](PLAN-v2.md)
(PLAN-v2.md:345-347), used as E18 uses them: [S] is the first tier, [O] the second and [F] the top
tier. [F] owns the contract headers and mentors an [S] or [O] agent that is stuck after two
attempts. Milestones carry Greek tags (α to κ) in landing order (see Landing order). Where a Greek
letter cannot be used, the ASCII name stands in (`e19/alpha`); work-item branches use the item id
(see Branches and pull requests). Work items are `E19.<letter><n>`: a for α, b for β, g for γ, d for δ, e for ε, z
for ζ, h for η, t for θ, i for ι and k for κ.

| Tag | Milestone | Synthesis | Bottom-up | Top-down |
| --- | --- | --- | --- | --- |
| α | Spike and measured baseline (nothing merged) | 5 to 8 | 8.25 to 13 | 6 to 10 |
| β | Opt-in contract, admission, refusals, port faces | 8 to 12 | 9.25 to 14.5 | 9 to 14 |
| γ | Deterministic solver kit and fluid indexing | 9 to 14 | 8.25 to 13 | 10 to 18 |
| δ | Rung (i): isothermal flow field, Diagnostic | 14 to 21 | 11.25 to 17 | 15 to 22 |
| ε | Result member, dump, self-golden, VTK, stamp | 8 to 12 | 6.25 to 9 | 8 to 12 |
| ζ | Section view, readout and the opt-in control | 6 to 10 | 5.25 to 8.75 | 6 to 10 |
| η | Rung (ii): one-way fluid energy, Diagnostic | 6 to 9 | 5.75 to 9.5 | 7 to 11 |
| θ | Rung (iii): Coupled mode, two-way CHT | 15 to 22 | 10.25 to 16.5 | 15 to 23 |
| ι | Energy-only reuse: cache, TEC, transient, solve-for | 12 to 18 | 7.75 to 12 | 11 to 17 |
| κ | Value case, grid study, close-out | 6 to 9 | 7 to 11.5 | 7 to 11 |
| | **Sum of milestones (option R-L1)** | **89 to 135** | **79.25 to 124.75** | **94 to 148** |
| | **Option-level estimate (R-L1)** | 89 to 135 | 79.25 to 124.75 | 83 to 145 |

Engineer-days (ED) show relative weight. They are not calendar time and not a forecast of agent
time, and this document gives no calendar dates. The three columns are three sizing passes made
from the same outline:

- **Synthesis** is the outline's own figure, re-priced from five design angles and two reviews.
- **Bottom-up** prices each work item against a named E18 spec step and its day figure, times a
  stated scale factor.
- **Top-down** prices the epic as a multiple of E16 (about 1.1 to 1.3 times its 75 to 110 ED
  central band) and checks it against a lines-of-code rate, then splits it across milestones.

This draft was prepared from five independent design proposals ("design angles"), two adversarial
reviews of them (a code-fit review and a physics review) and two independent sizing passes ("the
sizers", which made the bottom-up and top-down passes); none of these working files is committed.

The top-down pass gives two R-L1 figures on purpose: 83 to 145 at option level and 94 to 148 as the
sum of its milestones. The gap at the low end is the additive floor of ten [F] gates, each with a
review and evidence (about 1 to 1.5 ED). The passes are not like-for-like: the top-down γ carries
the Poisson contingency's expected cost (judged about 50 % likely, so about half its price) inside
its range, while the other two passes keep every contingency outside. The top-down sizer notes that
its independence was partial, because the synthesis milestone figures were readable in the outline
it priced; the bottom-up sums were frozen before the comparison, though its R-L2 rows sit within 1
to 3 ED of the synthesis per item. Several items this draft added or widened were priced by no
pass, and E19.a5 re-prices them: the E19.b2 mutator and the E19.z3 control (see gate ζ), the
tightened G7 driver of E19.t3, the reporting-only 1-D marches of D-E19-10, the 1/4 mm masks of
E19.a1, the release-script and guide-page work of E19.k1, and two additions made at adoption: the
fluid-cell admission cap (D-E19-19) and the repeat-run byte check of E19.a2. No reconciled figure is
offered. The earlier rough guess of 90 to 300 ED for the whole epic is replaced by the per-option
ranges in [Regime options](#regime-options).

## Outcome and scope

If the epic is adopted as recommended (R-L1), then when E19 closes a user of the desktop app can do
the following.

1. Opt a single-phase plate on the Uniform grid into a resolved flow field with a new optional
   `channels.cfd` block. When the block is absent, results, dumps and run fingerprints stay
   byte-identical.
2. Read an admission verdict before any momentum work: the Reynolds number at a gate temperature
   (the inlet temperature plus the larger of 10 K and 1.5 times the bulk rise, D-E19-3), the cells
   across the short side of each channel, and the port faces found. Each Reynolds-number refusal
   (CFD_REGIME_LAMINAR_MARGIN, CFD_REGIME_TRANSITIONAL, CFD_REGIME_TURBULENT) names the largest
   admissible mass flow at the run's load.
3. Run **Diagnostic** mode. It is a post-pass: an isothermal velocity and pressure field (rung i),
   then a one-way fluid-energy result on the accepted solid field (rung ii). The 1-D result stays
   byte-intact (configurations E19 refuses, such as loops and, until ι, TEC, transient and
   solve-for, are refused in both modes).
4. Run **Coupled** mode (rung iii). A conservative fluid-energy solve replaces the 1-D march and
   h-field step inside the existing CHT Picard loop; the per-bore mass flows still come from one
   1-D split before the loop (D-E19-11), and a CFD re-split is an R-L2 item. The 1-D projection is
   still published:
   mixing-cup duty, `totalDP`, `mixedExitEnthalpy`, per-bin `Tf`, `P` and `qpp`, and
   `channelId`/`sBin`.
5. With milestone ι, run Coupled mode with a TEC, in a transient and in solve-for. Each re-solves
   only the fluid energy against a cached velocity field.
6. See speed and in-plane streamlines on a section, a per-channel readout of the resolved core
   pressure drop against the 1-D model, and `VECTORS`/`T_fluid`/`p` blocks in the Uniform VTK
   export.
7. Open the value-case example, a laminar serpentine that shows the per-turn pressure losses the
   1-D model omits, labelled "shown, not validated". It reaches users through the release package
   and its own user-guide page (E19.k1).

**Admitted as shipped.** Only the generated parallel plate as created (eight sealed 4 x 4 mm bores
at Uniform 0.5 mm, 0.02 kg/s), which is the geometry and flow of the twin's run TW-R02.

**Refused as shipped** (details in [the regime table](#shipped-cases-at-their-shipped-flows)):

- the waterblock preset (Reynolds number about 5,200, turbulent);
- the generated serpentine and the water-cooled-tec example at 0.02 kg/s (about 5,855, turbulent);
- the E15 secondary-loop fixtures (loops are refused; also likely transitional and 5 x 4 cells);
- golden plate-sp-waterblock and the two m0-meg30 fixtures at their authored 1 mm (5 x 4 cells).

**Out of scope for E19:**

- two-phase, boiling or supercritical CFD (F3, a durable boundary);
- turbulent and transitional flow (refused, not modelled);
- the Adaptive grid (refused);
- plate loops, secondary loops and curve pumps (refused; a later route is priced in R-L2);
- GPU execution of the flow (CPU f64 only; the solid keeps the injected backend);
- gravity and buoyancy (diagnosed by an Info code, not modelled);
- temperature-dependent viscosity in momentum (frozen at the inlet temperature);
- header or plenum generators, and fluid-only grid refinement;
- any change to shipped template default flows or powers;
- the web app (`src/` is frozen; nothing in E19 touches it).

**Still open after E19** (if adopted as recommended): every shipped default except the parallel
plate is refused at its shipped flow; turbulent turn losses on the shipped serpentine stay a 1-D
lower bound; a heated twin comparison needs `\mu(T)` or a constant-property twin run (D-E19-17);
roadmap gate 2 stays open, because no comparison between models closes it.

## Positioning

The fidelity ladder in [PLAN-v2.md](PLAN-v2.md) defines F2, "the moat", as coupled 3-D conduction
with a 1-D two-phase flow-network CHT (PLAN-v2.md:427), and F3 as full 3-D two-phase CFD, out of
scope (PLAN-v2.md:433-434). SCOPE-STATUS repeats F3 as a durable research boundary
(SCOPE-STATUS.md:51, :114). A resolved 3-D single-phase laminar field sits on neither rung: it is
not two-phase, so it is not F3, and it is not a 1-D flow network, so it is not F2. It needs a new
solver class and a new validation basis, which SCOPE-STATUS classes as "Requires new physics or
architecture" (SCOPE-STATUS.md:11-12).

Several records say full CFD is not implied or promised: PLAN-v2.md:1181 (E16), PLAN-v2.md:1229
("arbitrary CAD repair/CFD" outside the first Adaptive release), PLAN-E16-kickoff.md:26 and :243,
README.md:46 ("F3 full CFD, out of scope", without the word two-phase) and
reference-case-ansys-twin.md:37 ("Cryo Studio has no 3-D flow field"). The adoption amendment
reconciles them for single-phase laminar flow only; it changes nothing about two-phase CFD.

**PLAN-v2 amendment (summary; applied on 2026-12-08, see the appendix).** On adoption (D-E19-2),
one dated amendment headed E19:

- inserts a named rung, "F2-SP: 3-D single-phase laminar CHT (opt-in, Uniform, CPU f64)", beside
  F2 and not inside it, because the moat is defined as two-phase;
- restates F3 (any two-phase or boiling CFD) as a durable boundary;
- supersedes, for single-phase laminar flow only, the lines above that say full CFD is not implied
  or promised, and lists README.md:46 and the twin sheet's line 37 for the same reconciliation;
- records the owner's rulings on the decisions that were outstanding for the owner;
- opens the status table `docs/design/e19-sp-flow-field-status.md`;
- asks for a SCOPE-STATUS refresh, since that page is current only through 2026-10-30
  (SCOPE-STATUS.md:3).

## Regime options

The regime is the decision that sizes the epic (D-E19-1). Every figure is ED in total for the
option, not an increment. R-L0 is R-L1 without ι; R-L2, R-T1 and R-D add to R-L1; R-T2 adds to R-T1;
R-X adds to R-T2.

| Option | Synthesis | Bottom-up | Top-down | Verdict |
| --- | --- | --- | --- | --- |
| R-L0 — laminar core, standalone steady runs only (ι deferred) | 77 to 117 | 71.5 to 112.75 | 72 to 128 | The floor if energy-only reuse is deferred |
| **R-L1 — laminar-only steady CFD with Reynolds, resolution and steadiness admission; Diagnostic and Coupled; energy-only reuse** | **89 to 135** | **79.25 to 124.75** | **83 to 145** (milestone sum 94 to 148) | **Recommended** |
| R-L2 — R-L1 plus the laminar follow-on ladder | 154 to 237 | 148.25 to 236.75 | 152 to 260 | Priced, each item a later decision |
| R-T1 — R-L1 plus k-omega SST with automatic wall treatment, "estimate, not validated" | 134 to 210 | 114.25 to 184.75 | 126 to 220 | Not recommended now; decide on κ's evidence |
| R-T2 — R-T1 made wall-resolved on stretched fluid-only block grids | 219 to 345 | 169.25 to 279.75 | 206 to 355 | Not recommended: a second mesh architecture |
| R-X — transitional band modelled (intermittency transport) on R-T2 | 249 to 405 | 194.25 to 329.75 | 236 to 420 | Not offered |
| R-D — move shipped default flows into the laminar band, on R-L1 | 92 to 141 | 81.75 to 129.75 | 86 to 152 | Not recommended |

Contingencies are outside every range above, except the Poisson contingency's expected cost (judged
about 50 % likely, so about half its price) that the top-down pass carries inside γ. As priced by
each pass:

| Contingency (decided at gate α; the owner may re-open it at gate θ or for κ's 1/4 mm grid level) | Synthesis | Bottom-up | Top-down |
| --- | --- | --- | --- |
| Production monolithic fluid-energy solve, if the partitioned seam needs more than 30 outer iterations | +6 to 18 | +7 to 14 (incremental on the test-only oracle of E19.t3) | +6 to 18, outside |
| Poisson contingency, option 1: geodesic-bin two-level coarse correction | +6 to 10 | +4 to 7 | expected cost (about half its price) carried in γ |
| Poisson contingency, option 2 (instead of option 1): CPU multigrid | +8 to 12 | +7 to 11 | expected cost (about half its price) carried in γ |

Worst cases for R-L1 with contingencies, as each pass prices them: synthesis 165 ED (135 plus 18 for
the monolithic solve and 12 for CPU multigrid); bottom-up about 150 (124.75 plus 14 and 11);
top-down about 160 (145 plus the monolithic solve, which it excludes; part of the Poisson
contingency's cost already sits inside its γ). The bottom-up pass prices the monolithic solve
incrementally on the test-only oracle that E19.t3 already builds, and warns that the synthesis +6
to 18 may count that oracle twice. CPU multigrid appears both as an R-L1 contingency and as an R-L2
item: if gate α pulls it into R-L1, R-L2 drops it (synthesis minus 8 to 12, bottom-up minus 7 to
11, top-down minus 9 to 14). In the top-down pass the R-L2 multigrid item also overlaps the Poisson
allowance that its γ high end already carries.

**R-L0.** Covers what R-L1 covers for steady standalone runs. TEC, transient and solve-for stay
refused for the whole epic (CFD_TEC_UNSUPPORTED, CFD_TRANSIENT_UNSUPPORTED,
CFD_SOLVEFOR_UNSUPPORTED). The momentum solve is still hoisted out of the Picard loop and kept for
the run. Without ι's translation-identical bore sharing, the eight-bore parallel plate runs eight
momentum solves; that costs run time, not ED (bottom-up: keeping the sharing adds 0.5 to 1). Under
R-L0 the only shipped example, `native/examples/water-cooled-tec.cryostud.json` (a TEC with a
transient profile), stays refused even if re-authored at 0.5 mm and a laminar flow.

**R-L1 (recommended).** Admitted as shipped: the generated parallel plate as created (Reynolds
number 732 at 300 K, about 903 at the gate temperature; 8 x 8 cells, so it carries the below-12
Warning, CFD_RESOLUTION_MARGINAL). Admitted by a parameter change: TW-R01 and TW-R03 (0.010 and 0.040 kg/s; gate Reynolds
numbers about 451 and 1,805); the generated serpentine and the water-cooled-tec geometry up to about
5.1 g/s at 200 W, 5.5 g/s at 100 W or about 3.0 g/s at 400 W (derived; at 400 W the bulk outlet
viscosity ratio is about 0.55, derived), the example re-authored from 1 mm to 0.5 mm; the waterblock
preset up to about 6.0 g/s by the gate, although at 200 W its derived laminar peak at the 6.0 g/s
gate limit (about 448 K, scaled from the shipped turbulent peak by the h ratio) exceeds the
saturation temperature at 2 bar (about 393 K), so strict boiling onset (SP_BOILING_ONSET) is
expected above roughly 125 W (same scaling, derived); the golden plate-sp-waterblock
and m0-meg30 geometry re-authored at 0.5 mm (10 x 8 cells, no cap override). Refused: every shipped
turbulent default, the E15 secondary-loop fixtures, any plate authored at 1 mm (5 x 4 or 4 x 4
cells), loops, curve pumps, Adaptive, two-phase and supercritical runs. Laminar is the only regime
with analytical anchors and the only one the single-`\Delta x` grid resolves at shipped voxel sizes.
It reaches the one shipped geometry with 3-D structure, the serpentine, by cutting its flow to 2 to
4 g/s, 10 to 20 % of the shipped 0.02 kg/s, and it admits the twin geometry as shipped. Both reviews
ranked this family first.

**R-L2.** R-L1 plus the laminar follow-on ladder below. Each item is a separate later decision.
Still refused: turbulent flow, transitional flow and the E15 fixtures at their shipped flow.

| R-L2 item (increment on R-L1) | Synthesis | Bottom-up | Top-down |
| --- | --- | --- | --- |
| Lagged `\mu(T)` in momentum, needed before any TW-R comparison; it breaks the single hoisted momentum solve and changes the cache key | +6 to 10 | +7 to 12 | +7 to 12 |
| Headered Z-manifold generator option, intra-cavity maldistribution (VC-2) | +6 to 9 | +5 to 8 | +6 to 10 |
| Loop route: post-loop station probe, fixed-flow stations from the cache, CFD-calibrated 1-D multipliers for curve pumps | +13 to 20 | +12 to 19 | +14 to 22 |
| CPU multigrid headroom (drops out if gate α pulls it into R-L1) | +8 to 12 | +7 to 11 | +9 to 14 |
| CFD sealed-bore re-split | +3 to 5 | +3 to 6 | +3 to 6 |
| Fluid-only nesting at `r = 2` to `r = 4` for authored 1 mm plates (20 x 16 cells at `r = 4`), with a new fluid sub-cell cap proposed at 2,000,000 | +20 to 32 | +22 to 35 | +22 to 36 |
| Native TW-R comparator (the bench harness lives in the frozen `src/`) | +4 to 6 | +4 to 6 | +4 to 7 |
| 3-D glyphs | +5 to 8 | +5 to 8 | +4 to 8 |
| Per-item review and status | in the items | +4 to 7 | in the items |
| **Total increment** | **+65 to 102** | **+69 to 112** | **+69 to 115** |

The bottom-up rows have no E18 analog and sit within 1 to 3 ED of the synthesis per item, so their
agreement is not independent confirmation. Nesting multiplies the interface conductance by about `r`
and is expected to slow the seam, so its value on straight bores, which the 1-D model already
handles, is questionable.

**R-T1.** Adds k-omega SST on Uniform, axis-aligned walls only, labelled "estimate, not validated":
exact Euclidean wall distance seeded by the wetted faces; `k` and `\omega` transport on the same
BiCGStab, frozen with the velocity; `\omega`/`u_\tau` wall blending; a thermal wall function on the
same Robin seam; turbulent inlet conditions as owner inputs; a `y^+` band check. It would cover the
serpentine at 0.02 kg/s and 0.5 mm (first-cell `y^+ \approx 25`, `Re_\tau \approx 197`) and the
waterblock preset at 0.25 mm (`y^+ \approx 10`, in the buffer layer, `Re_\tau \approx 177`,
flagged). It does not cover the water-cooled-tec example at 1 mm, imported or staircase CAD, or the
E15 fixtures. It cannot meet the analytical-anchor rule: there is no turbulent anchor and no
external data, there is no log layer for a wall function at `Re_\tau` of 177 to 197, linear eddy
viscosity misses duct secondary flows, and refining the preset to 0.125 mm puts its first cell
centre at `y^+ \approx 5`, so grid convergence is ill-posed. Increments: synthesis +45 to 75,
bottom-up +35 to 60, top-down +43 to 75. No pass has an in-repo reference class for R-T1: the
synthesis and top-down increments are general experience and their near-agreement corroborates
neither; the bottom-up increment is itemized (30.5 to 52) plus a risk margin (4.5 to 8).

**R-T2.** R-T1 made wall-resolved (low-Reynolds SST) on procedural stretched fluid-only block grids
coupled to the voxel solid: a second mesh type stretched to `y^+ \leq 1`, conformal block interfaces
at the turns, line or ADI preconditioning for high aspect ratio, a conservative non-matching CHT
face map, and determinism re-proven through the map. The waterblock preset needs about 0.54 million
stretched fluid cells; the serpentine's eight passes need about 5.6 million, impractical on CPU.
Imported CAD and the E15 fixtures stay out. Isotropic nesting to `y^+ = 1` is infeasible: `r = 10`
gives 71.7 million fluid cells for the preset and `r = 25` gives 1.15 billion for the serpentine
(derived). Increments over R-T1: synthesis +85 to 135, bottom-up +55 to 95, top-down +80 to 135. The
top-down pass anchors this to 0.8 to 1.3 times E16 (a second mesh type end to end). The bottom-up
pass calls its own figure closer to a floor than a midpoint, since E16 Adaptive was a whole epic,
and reads the synthesis's higher figure as defensible. In practice R-T2 adds wall-resolved coverage
of the waterblock preset only; the serpentine at its shipped flow would need about 5.6 million
fluid cells, impractical on CPU. It is outside the owner's direction to couple to the existing voxel
conduction.

**R-X.** The transitional band, Reynolds number 2,300 to 4,000, modelled with intermittency
transport on R-T2 (increments +30 to 60, +25 to 50, +30 to 65). Not offered by any pass. Transition
in a duct is intermittent and depends on inlet disturbances the app cannot know, so a steady answer
misleads, and there is no anchor and no data. The E15 fixtures that sit in this band are 1 mm plates
inside loops (three at fixed flow, one on a pump curve that runs 40 probes,
`secondary_loop.cpp:89`), so they would not qualify anyway. The recommendation, as ruled, is a
temporary refusal, CFD_REGIME_TRANSITIONAL (gate Reynolds number above 2,300 up to 4,000), for
steady models, at no extra ED inside β. It stands until a separately adopted phase admits the band;
none is proposed. The E15 designs stay on the 1-D model with its 25 % transition band
(`singlePhase/duct.hpp:110`).

**R-D.** Moves shipped defaults into the laminar band: new serpentines at 4 g/s and a new
waterblock preset at 5 g/s with about 80 W. `createColdPlate` sets one flow for both patterns
(`app_state.cpp:2254`), so R-D needs a per-pattern flow there (priced by no pass); otherwise the
generated parallel plate also drops to 4 g/s and leaves the TW-R02 flow, which is the only case
admitted as shipped. The gate Reynolds number at 4 g/s is about 1,678 at 200 W. At the 400 W, 30 x
30 mm die a fresh session keeps (`app_state.cpp:1213-1214`) it is about 2,250 (derived, same
viscosity fit), so a serpentine created in a fresh session stays refused unless R-D also lowers its
flow to about 3 g/s or changes the default die. Existing documents, the water-cooled-tec example and
the E15 fixtures keep their flows and stay refused. It edits `createColdPlate`
(`app_state.cpp:2254`) and the preset (`app_state.cpp:1577`, `:1581`) and moves
pins in `design_presets_test`, `cold_plate_state_test` and `e16_defaults_test` (increments +3 to 6,
+2.5 to 5, +3 to 7). Not recommended: it bends the product to the solver, every new-design 1-D
result changes even without CFD, the preset changes purpose, and measured E17 and E18 baselines
move. Instead, one laminar serpentine ships as a new example file (E19.k1); no laminar variant of
the waterblock preset is planned.

### Shipped cases at their shipped flows

Reynolds numbers are derived, not run: geometry and flows are read from the code; water density and
viscosity at 300 K (`996.6\ \mathrm{kg/m^3}`, `8.54 \times 10^{-4}` Pa s) come from
reference-case-ansys-twin.md:44; gate-temperature values use an external water viscosity fit
anchored to that value. The code's transition limits are 2,300 and 4,000
(`singlePhase/duct.hpp:96-97`). Cells across are on the short side and long side of the section.

| Case | Geometry and grid | Shipped flow | Reynolds number (derived) | Cells across | R-L1 verdict as shipped |
| --- | --- | --- | --- | --- | --- |
| The waterblock preset (`app_state.cpp:1566-1585`) | One 5 x 4 mm bore, Uniform 0.25 mm | 0.02 kg/s (`:1581`), 200 W die (`:1577`) | About 5,200 at 300 K: turbulent | 20 x 16 | Refused, CFD_REGIME_TURBULENT; admissible up to about 6.0 g/s, with boiling onset expected above roughly 125 W |
| Generated serpentine (`createColdPlate`, `app_state.cpp:2242-2288`) and `validation/designs/plate-generated-serpentine.design.json` | One 4 x 4 mm path of 8 passes, Uniform 0.5 mm | 0.02 kg/s (`app_state.cpp:2254`) | About 5,855: turbulent | 8 x 8 | Refused, CFD_REGIME_TURBULENT; admissible up to about 5.1 g/s at 200 W (the validation design's die), 5.5 g/s at 100 W, or about 3.0 g/s at the 400 W die a fresh session keeps (bulk outlet viscosity ratio about 0.55, derived) |
| `native/examples/water-cooled-tec.cryostud.json` | The generated serpentine at Uniform 1 mm, with a TEC and a transient profile | 0.02 kg/s | About 5,855: turbulent | 4 x 4 | Refused: regime, resolution, and TEC and transient until ι (for the whole epic under R-L0) |
| Generated parallel (`createColdPlate`, Parallel) | Eight sealed 4 x 4 mm bores, Uniform 0.5 mm | 0.02 kg/s total, 2.5 g/s per bore | 732 at 300 K; about 903 at the gate temperature | 8 x 8 | Admitted, with the below-12-cells Warning CFD_RESOLUTION_MARGINAL (TW-R02) |
| TW-R01 and TW-R03 (parameter change on the parallel plate) | As above | 0.010 and 0.040 kg/s at 100 and 300 W (reference-case-ansys-twin.md:79-81) | 366 and 1,464 at 300 K; about 451 and 1,805 at the gate temperature | 8 x 8 | Admitted |
| Golden plate-sp-waterblock (`validation/golden/cases/plate-sp-waterblock.json`) | Five 5 x 4 mm bores (`samplePlate`), 1 mm (`:22`) | 0.02 kg/s total, 4 g/s per bore | About 1,000 to 1,040: laminar | 5 x 4 | Refused, CFD_RESOLUTION_LOW |
| `plate-e15-m0-meg30-channels` and `-ceiling` | Sample plate, 1 mm, no loop | 0.02 and 0.04 kg/s | Laminar for any viscosity above `3.9 \times 10^{-4}` and `7.7 \times 10^{-4}` Pa s; no MEG30 viscosity is pinned in the repo | 5 x 4 | Refused, CFD_RESOLUTION_LOW |
| `plate-e15-loop-secondary-{setpoint,ua,cycle,curve}` | Sample plate, 1 mm, inside a loop | About 0.64 kg/s: the loop overwrites the station flow (`secondary_loop.cpp:323`, `plate_loop.cpp:276`) | About 2,600 to 3,600: likely transitional; the brine viscosity is not pinned in the repo | 5 x 4 | Refused before any solve, LOOP_CFD_UNSUPPORTED; also transitional and under-resolved |

The laminar shipped cases are sealed straight bores, where the 1-D entrance model is already good.
The only shipped geometry with 3-D structure is the serpentine, which is turbulent at its default
flow. The generator makes no headers or plenums (`cold_plate_generator.cpp:536-562`).

## Value case

**VC-1 (primary): the generated serpentine on a laminar ladder.** The plate is the one
`createColdPlate` makes for the Serpentine pattern (`app_state.cpp:2242-2288`; default spec at
`cold_plate_generator.cpp:589-606`): 80 x 60 x 10 mm copper, one 4 x 4 mm path of 8 passes joined by
7 sharp 180-degree turns, the turn rectangles 4 mm in x by 10 mm in y around 2 mm fin tips. With 8
passes both port bands sit at the `x = 5` mm end (`cold_plate_generator.cpp:566-567`). Uniform 0.5
mm gives 8 x 8 cells across and about 73,500 fluid cells in a grid of 384,000. Water at 300 K and 2
bar.

The example would be made from `validation/designs/plate-generated-serpentine.design.json` (a 200 W, 20 x 20 mm
die centred on the plate) by parameter changes only: `mdotManual` from 0.02 to 0.002, 0.003 and
0.004 kg/s; the die from 200 to 100 W on the same footprint; and `channels.cfd` with mode Coupled.
That footprint is the die `createColdPlate` seeds only when the design has no load
(`app_state.cpp:2256-2265`). A fresh session's generated serpentine keeps a 400 W, 30 x 30 mm die
instead (`app_state.cpp:1213-1214`), which must be resized to that footprint as well as set to
100 W. It would be added as a new file, `native/examples/serpentine-laminar-cfd.cryostud.json`. It
reaches users only because E19.k1 also adds it to the release package, which today copies one
example by name (`scripts/native/release.ps1:156`), and adds a user-guide page beside
`docs/user/water-cooled-tec.md`.

The ladder runs lowest flow step first (derived; external viscosity fit as in the regime table):

| Flow | Reynolds number at 300 K | Reynolds number at the gate temperature | Bulk temperature rise at 100 W |
| --- | --- | --- | --- |
| 2 g/s | 585 | about 839 | about 12 K |
| 3 g/s | 878 | about 1,125 | about 8 K |
| 4 g/s | 1,171 | about 1,444 | about 6 K |

The published point is the highest flow step whose steady solve converges, nominally 3 g/s, on the
assumption (unmeasured; E19.a4 decides) that the 4 g/s step may go unsteady in the sharp turns; a
flow step that does not converge refuses with CFD_UNSTEADY_SUSPECTED and is not published. At 100 W
the bulk outlet viscosity ratio is 0.78, 0.84 and 0.88 at 2, 3 and 4 g/s (derived), so
CFD_VISCOSITY_FROZEN is expected as a Warning on every flow step once wall superheat is counted (a
wall at 311 K alone gives 0.795). The 100 W die limits the frozen-viscosity error and keeps the
boiling margin moderate; it does not keep the error below the Warning. Grid levels: 1/2 mm (8 cells across); 1/3 mm
(12 cells, about 1.05 million solid cells, needs a `maxSolidCells` override); 1/4 mm (16 cells,
3,072,000 total cells, needs both the total and the solid override, `voxelize.hpp:25-31`). The 1/4
mm level is an evidence run, not a ctest.

What the 1-D model cannot show, and what VC-1 claims:

1. **Per-turn pressure loss.** The 1-D march has no turn loss and labels the serpentine pressure
   drop a lower bound (`singlePhase/duct.hpp:111-117`). The resolved `P(s)` shows seven per-turn
   steps and the turns' share of the core drop. It is the only claim made at the 8-cell level; its
   magnitude is shown, not validated.
2. **Separation and recirculation** behind each fin tip: the fraction of fluid cells with negative
   axial velocity and the reattachment length, shown with VTK `VECTORS` and section streamlines.
3. **Post-turn thermal re-development**: wall-flux and h peaks after each turn, where the 1-D h
   develops only once, from the inlet.
4. **Peripheral h under one-sided die heating**, where the 1-D h is uniform per bin.

Claims 3 and 4 are made only on grid levels that resolve them. Any face h referenced to the bulk is
bounded by the face conductance `\frac{2k_f}{\Delta x}`: about 2,440 `\mathrm{W/(m^2\,K)}` at 0.5
mm, 3,660 at 1/3 mm and 4,880 at 1/4 mm (with `k_f = 0.61` W/(m K), external). A claim needs that
bound to be at least three times the local h, so at 0.5 mm claims 3 and 4 are qualitative only.

**Status of every VC-1 number: shown, not validated.** There is no analytical anchor for turn loss.
No VC-1 pass develops: the hydrodynamic entrance length `L_h \approx 0.05\,Re\,D_h` is about 117,
176 and 234 mm at 2, 3 and 4 g/s, against 70 mm passes, and a pass end sits at `x^+ \approx 0.015`
to `0.030`, where developed friction needs `x^+` of order 0.05 to 0.09 (derived; the rule and the
bound are general laminar practice). VC-1 therefore has no section that G1 or G2 can check; the
solver is verified against those anchors only on the dedicated straight-bore fixtures of E19.d3 and
E19.h2. The closure gates are exact, and the grid study follows the E16 protocol (G9). Laminar turn-loss evidence does not extrapolate to the shipped
serpentine at 0.02 kg/s, which is turbulent.

**Secondary case: TW-R.** The generated parallel plate is the twin geometry
(reference-case-ansys-twin.md:30-48). TW-R02 (200 W, 0.020 kg/s) is admitted with the plate's
shipped geometry and flow. Its 200 W, 20 x 20 mm heater matches the die that `createColdPlate` seeds
only when the design has no load (`libs/app/src/app_state.cpp:2256-2265`). A fresh session keeps its
400 W, 30 x 30 mm default die instead (`libs/app/src/app_state.cpp:1213-1214`;
`libs/app/tests/cold_plate_state_test.cpp:133-134` and `:171`), so TW-R02 needs the die edited.
Admission does not change: the 10 K floor sets the gate temperature at both loads. TW-R01 (100 W,
0.010 kg/s) and TW-R03 (300 W, 0.040 kg/s) are parameter changes on the same plate, and are
admitted. Predicted CSVs are emitted for the twin comparison when the twin returns; they are
reported, not gated (see [Validation track](#validation-track)).

**Follow-on, VC-2.** A headered Z-manifold generator option (R-L2, about +6 to 9 ED) for
intra-cavity maldistribution, which the 1-D path reduces to an equal split with SP_PARALLEL_LEGS
(`singlePhase/couple.cpp:317`).

## Numerical method

This section is the proposal (D-E19-6 to D-E19-9, D-E19-12, D-E19-13). Gate α measures what it
can before any production code is written. Code paths follow the convention stated at the top of
this document.

**Grid and fluid domain.** The Uniform voxel grid is unchanged: one `\Delta x` for solid and fluid,
x-fastest index `i + n_x(j + n_y k)`, caps of 2,500,000 total and 600,000 solid cells
(`voxelize.hpp:25-31`), no fluid-only refinement. The fluid is the fed `VOID_INTERNAL` cells of each
sealed component, port-band cells included (`chCells`, `singlePhase/couple.cpp:267-273`). Cells are
numbered per component in a bounding-box-local, x-fastest order, so translation-identical bores get
bit-identical fields. Adaptive is refused.

**Layout.** Staggered MAC: pressure, temperature and enthalpy at fluid-cell centres; `u`, `v`, `w`
on fluid-fluid faces and on inflow and outflow faces, in new face index spaces built by a sweep over
the fluid cells. The order of `collectBoundaryFaces` (wetted, wettedVoid and dir triples,
`libs/conduction/src/faces.hpp:42-53`), the Robin order and the int32 active numbering are
untouched. Every wall lies on a cell face, so zero normal velocity is exact; no-slip uses a
half-cell ghost with wall coefficient `\frac{2\mu}{\Delta x}`. There is no Rhie-Chow interpolation
and no cut cell. Staircased CAD walls are first order.

**Momentum.** Steady incompressible laminar Navier-Stokes with `\rho` and `\mu` frozen at `T_{in}`
(D-E19-12), solved once per run and never inside an evaluation of the outer loop. In Coupled mode
the order is fixed: the 1-D sealed-bore split runs once, with the seed duty
(`singlePhase/couple.cpp:339-348`), before the momentum hoist and before the bootstrap evaluation,
and fixes the per-bore mass flow for the run; the momentum solve uses those flows; inside every
`evalG` call, the bootstrap included, the fluid-energy call replaces `runSplit`,
`evaluateSinglePhaseHField` and `buildRobin`. Implicit pseudo-time with a global `\Delta\tau` from a
fixed CFL rule and fixed caps. First-order upwind in the matrix (an M-matrix) with a van Leer TVD
deferred correction (a rational limiter, no libm call); second-order central diffusion. Cell
Reynolds numbers `\frac{U\Delta x}{\nu}` of about 37 to 200 for momentum, and cell Peclet numbers
`\frac{U\Delta x}{\alpha}` of about 210 to 1,180 for energy, at the mean velocity of the admitted
cases (derived; peak velocities are about twice these), rule out central advection.

**Pressure-velocity coupling.** Incremental projection with a constant-coefficient SPD Poisson,
`\nabla^2\phi = \frac{\rho}{\Delta\tau}\nabla\cdot\mathbf{u}^*`, homogeneous Neumann on walls and
inflow faces and a half-cell Dirichlet `\phi = 0` on outflow faces. It is solved by the existing CPU
Jacobi-PCG through a named `ConductionProblem` wrapper: solid set to the fluid mask, `k = 1`,
`RobinFace` with `h = 2/\Delta x` and `T_f = 0` on outflow cells, `NeumannSource` set to the
divergence. The Robin faces also satisfy the "No Robin faces" rule
(`libs/conduction/src/assemble.cpp:143-157`). The wrapper runs on its own CPU backend instance,
because the AssemblyCache holds a single topology. Chosen at gate α: projection or SIMPLEC with a
per-face `AssembledSystem` `p'` producer (the per-face `Gf` member exists,
`libs/conduction/src/assemble.hpp:46-51`) solved by `solveAssembled` with its own `CpuWorkspace`
(`libs/conduction/src/cg_cpu.hpp:15-22`), which sits inside E19.g3's range. Outside the ranges (the
Poisson contingency): a two-level additive coarse correction on geodesic-bin aggregates
(`ChannelBins`, `geodesic.hpp:34-53`) or a CPU multigrid. The existing multigrid is
GPU-only and assumes a symmetric scalar-G M-matrix, so it is not reused. Derived cold Jacobi-PCG
iteration counts to `10^{-6}`: about 284 for a 70 mm bore at 8 cells, about 2,006 for the unrolled
588 mm serpentine path at 0.5 mm, about 3,048 for the same path at 1/3 mm and about 4,089 at 1/4 mm
(uncommitted scratch calculations).

**Energy.** A conservative enthalpy balance per fluid cell,
`\sum_f \dot m_f h_f - \sum_f k_f A_f \partial_n T = \sum_{wall} G_{sf}(T_s - T_P)`, with the same
upwind plus TVD scheme. `h(T)`, `c_p(T)` and `k(T)` come per cell from a second liquid table
(D-E19-12), linearised as `h = h^* + c_p^*(T - T^*)` and lagged in the outer loop, so enthalpy is
conserved exactly at convergence. The inlet is Danckwerts (advective `\dot m h_{in}`, zero diffusive
flux) and the outflow has zero diffusive flux, so per-channel heat closes by construction.

**Conjugate seam.** A partitioned block Gauss-Seidel exchange inside the existing damped Picard
loop: the fluid energy is solved with the wall temperatures fixed, then the solid receives
`RobinFace` with `h = G_{sf}/\Delta x^2` and `T_f` equal to the adjacent fluid-cell temperature. The
exact series conductance is `G_{sf} = \frac{\Delta x^2}{\Delta x/(2k_s) + \Delta x/(2k_f)}`, because
the Robin term acts at the solid cell centre (`libs/conduction/src/assemble.cpp:336-341`). The
partitioned fixed point is therefore the monolithic discrete solution, which a test-only oracle
checks (G7); the accepted iterate lies within about `W_{TOL}\frac{\lambda}{1-\lambda}` of it, with
`\lambda` the measured contraction factor. The solid stays SPD PCG on the injected CPU or GPU
backend. The Robin cell set and the sign of every h stay constant across evaluations, so the
AssemblyCache topology key (`robinCells`, `robinHZero`; `libs/conduction/src/assemble.cpp:113-127`,
`:545-547`) never changes.

Today the damped wall vector `w` (`sampleWall`) is only the convergence gauge: `evalG` reads it
solely for `fNorm` (`singlePhase/couple.cpp:535-543`), and the physical fixed point is the duty,
relaxed by `OMEGA_Q` (`:532`; `singlePhase/couple.hpp:7-9`). In the branch the fluid-energy call
takes its wall temperatures from `*w`, mapped per wetted face, not from the last solid field, so
that `PICARD_OMEGA` 1.0 and `SAFEGUARD_OMEGA` 0.25 (`:598`) act on the seam; `OMEGA_Q` has no role,
and nothing else relaxes the seam. The bootstrap evaluation has no `*w` (`evalG(nullptr)`, `:551`):
its fluid-energy call takes every wetted-face wall temperature equal to `T_{in}`, so the first solid
solve sees `T_f = T_{in}` on the fed faces, and the first `w` is that solve's `sampleWall`. The
acceptance test is unchanged: `W_TOL_K` 0.05 K and `Q_TOL_REL` 1 % (`:37-38`, `:587`).

Coupled mode sets `SinglePhaseCoupleArgs::requireConvergence`, so the run is strict
(`singlePhase/couple.cpp:149`): the outer cap defaults to 30 (`:336`), the solid tolerance is the
strict one (`:464-465`), `cfdHeatClosed` and the global ledger are checked (`:505-507`,
`:716-736`), and non-convergence refuses with CHANNEL_CONDUCTION_FAILED (`:602-609`). Without it, a
steady run defaults to 12 outer iterations (`types.hpp:1088`) and accepts its best iterate with a
warning (`:610-612`). A Coupled run therefore converges within the strict outer cap of 30 or
refuses; the outer counts that decide the D-E19-7 contingency are measured by α's prototype
(E19.a3), which has no cap. No fluid-temperature under-relaxation is added unless α measures a need:
in a 2-D toy a relaxation of 0.5 slowed the contraction factor from 0.81 to 0.90. Toy contraction factors were 0.20
to 0.81, slowest on copper at 0.25 mm and 2 g/s (indicative only, not the 3-D code). Contingency: a
production monolithic fluid-energy solve.

**Linear solvers.** Momentum and energy use a new BiCGStab with Jacobi (and an axial line-Jacobi
option) in `libs/conduction`: a public `cryo/nonsymmetric.hpp` with its own operator struct, never
an `AssembledSystem`; an operator-type assert, because CG has no symmetry guard; breakdown guards on
the BiCGStab scalars that allow one deterministic restart and then return a typed error; convergence
on the true residual. The GPU CSR executor keeps refusing asymmetric matrices
(`libs/conduction/src/vk/csr_gpu.cpp:93`). `conduction.hpp` is not an [F]-frozen header
(`libs/conduction/include/cryo/conduction.hpp:4`).

**Convergence.** Momentum: continuity residual at most `10^{-10}` of the bore mass flow and the
momentum residual reduced by `10^{-8}` within a fixed cap. A stall or oscillation over a fixed
monitor window gives CFD_UNSTEADY_SUSPECTED; reaching the cap gives CFD_NOT_CONVERGED. Neither is
published as steady. Energy: BiCGStab to `10^{-10}` relative per evaluation.

**Determinism.** CPU f64. The fixed-256-block reduction (`libs/conduction/src/cg_cpu.cpp:58-59` for
`kBlocks`, `:92-131` for `blockRange`, `combineTree` and `dotReduce`) is extracted to a shared header
as a byte-identical refactor; the copy in `libs/conduction/src/vk/cg_gpu.cpp:138-162`
(`dotFixedBlocks`) is untouched, so no file under `vk/` or `shaders/`
changes. Elementwise work uses static `ThreadPool` partitions, not `BlockedFor`, which runs inline
below `2^{20}` elements (`libs/conduction/src/parallel.hpp:62`). Width comes from the existing CPU
thread rule; schedules are fixed; there are no atomics; nothing in `libs/plate` uses `chrono` or
`hardware_concurrency`, and nothing in `libs/conduction` uses `chrono` or `rand`. Every new target
calls `cryo_fp_strict` (`native/cmake/Warnings.cmake:32`). Byte gates run at 1, 8, 16, 32 and 64
threads and on rerun.

**Accuracy at the cells across a channel** (derived from a 2-D walls-on-faces MAC square duct, an
uncommitted scratch calculation):

| Cells across | `f\,Re` error | `Nu_{H1}` error |
| --- | --- | --- |
| 8 | -5.55 % | +5.01 % |
| 12 | -2.58 % | +2.36 % |
| 16 | -1.47 % | +1.35 % |

Richardson extrapolation from 8 and 16 cells gives -0.115 % for `f\,Re` and +0.13 % for `Nu_{H1}`.
On developed laminar straight bores the resolved field at 8 cells (`f\,Re` -5.55 %, `Nu_{H1}`
+5.01 %) is less accurate than the repo's 1-D fits, which sit within 0.1 % of the exact values,
though inside the 1-D uncertainty bands (friction `\pm 15\,\%`, h `+5/-20\,\%`,
`singlePhase/duct.hpp:106-110`). Its value is the 3-D structure, and the readout must not present it
as "more accurate" on a straight bore.

**Thermal ceiling.** CFD_THERMAL_UNDERRESOLVED (Info) fires when more than 10 % of the wetted faces
carry a bulk-referenced h above one third of `\frac{2k_f}{\Delta x}` (about 813, 1,220 and 1,627
`\mathrm{W/(m^2\,K)}` at 1/2, 1/3 and 1/4 mm), the same margin the value-case claims use.

**Projection onto the 1-D result contract (Coupled mode).** One `ChannelResult` per fed channel on
the same geodesic bins (`singlePhase/couple.cpp:278-320`), so `channelId` and `sBin` are unchanged.
Per bin: the interface flux `H_{i,j}` sums advective enthalpy and diffusive conduction over the
faces between bins `j-1` and `j`, with `H_{i,0} = \dot m_i h_{in}`; the per-bin identity
`Q_{ij} = H_{i,j+1} - H_{i,j}` closes at solver tolerance; `Tf[j]` is the temperature of the
advective mixing cup, which stays defined under local backflow because the net flux equals the bore
flow; `P[j]` is the area-mean static pressure on the same faces plus the inlet pressure;
`qpp[j] = Q_j/A_j`; `h[j] = \frac{Q_j}{A_j(T_{wall,j} - T_{b,j})}` only when the temperature
difference is at least 1 mK and has the sign of `Q_j`, otherwise NaN (null in canonical JSON) with
Info CFD_BULK_H_UNDEFINED. No correlation value enters the projection. Channel totals:
`mixedExitEnthalpy` from the outflow enthalpy flux, `mixedExitTemperature` as `T(h_{mix})`
(`singlePhase/couple.cpp:706-714`), duty as the sum of wall heat, `totalDP` per D-E19-10. A new
`cfdHeatClosed` replaces `waterHeatClosed` (`singlePhase/couple.cpp:88-107`, which takes march
enthalpy arrays) with the same tolerance shape. The strict global ledger
(`singlePhase/couple.cpp:716-736`) applies unchanged, because Coupled mode is strict (see Conjugate
seam) and the fed walls stay first in the Robin list. TecFold and the backward-Euler mass term stay on the solid side. A later loop route reads
`h_{out} = h_{in} + Q_{duty}/\dot m` and uses `mixedExitEnthalpy` only for the 1 % Info check
LOOP_STATION_ENTHALPY_MISMATCH (`native/libs/coupled/src/plate_loop.cpp:333-358`), so the projection
must keep `h_{mix}` within that band. Diagnostic mode writes nothing into `channels`.

**Cost (estimates, not repo evidence; gate α re-baselines them).** Time: about 1 to 47 s for the
parallel plate's 71,680 fluid cells at 0.5 mm and about 7 to 370 s for its 573,440 at 1/4 mm, from
measured conduction rates of 1.7 to 2.7 ns per cell-iteration and outer-iteration counts from
general CFD practice. Given the derived Poisson counts, the serpentine likely sits above this band.
At 0.5 mm, 73,472 fluid cells times about 2,006 cold iterations times 2.6 ns is about 0.38 s per
cold Poisson solve on one thread, and 200 to 1,000 pseudo-steps (general CFD practice) give about 77
to 383 s (the top-down pass, on about 72,000 cells, the parallel plate's count, gives 75 to 375 s). That is a derived upper bound,
since warm starts and threads reduce it, and it straddles the 120 s envelope of D-E19-16, so the
Poisson contingency, which the synthesis and bottom-up ranges exclude, may be pulled in at gate α.
At 1/4 mm, 587,776 fluid cells (8 times the 73,472 at 0.5 mm) times about 4,000 cold iterations (the
scratch model gives 4,089; counts grow with `L/\Delta x`) times 2.6 ns is about 6 s per cold Poisson
solve on one thread, and hundreds of pseudo-steps make tens of minutes per run (derived; warm starts
reduce it). Memory: about 400 to 600 bytes per fluid cell, so 29 to 43 MB for the parallel plate at
0.5 mm, 229 to 344 MB for it at 1/4 mm, and about 235 to 353 MB for the serpentine at 1/4 mm.

**Codes E19 registers.** E19.b3 registers this set in
`libs/core/src/warnings_registry.cpp`, with these severities (the registry already carries two
severities per code, for example `warnings_registry.cpp:129`). The set is frozen at gate β; later
additions need an [F] ruling, as D-E7-10 froze the single-phase set (`warnings_registry.cpp:246`).
In Coupled mode every code is a warning on the result. In Diagnostic mode only the configuration
refusals enter the result's warnings; every other code is a note inside `flow`, which the diagnostic
invariant (D-E19-5) requires. On 2026-12-08 the owner approved the four names first marked
"proposed name" (CFD_ADAPTIVE_UNSUPPORTED, CFD_PHASE_UNSUPPORTED, CFD_REGIME_LAMINAR_MARGIN and
CFD_RESOLUTION_MARGINAL). CFD_FLUID_CELLS_EXCEEDED (D-E19-19) is a proposed name awaiting approval.

| Code | Raised when | Coupled mode | Diagnostic mode | Tested by |
| --- | --- | --- | --- | --- |
| CFD_ADAPTIVE_UNSUPPORTED | `cfd` on the Adaptive grid, from its own raising site (a refusal returned through `adaptivePlateCapabilityIssue` is raised as E16_ADAPTIVE_UNAVAILABLE, `adaptive_plate.cpp:561`) | Critical | Critical | E19.b3 |
| CFD_PHASE_UNSUPPORTED | `cfd` with any phase other than SinglePhase | Critical | Critical | E19.b3 |
| CFD_TEC_UNSUPPORTED | `cfd` with a TEC, until ι (lifted in Coupled mode by E19.i3) | Critical | Critical | E19.b3, E19.i3 |
| CFD_TRANSIENT_UNSUPPORTED | `cfd` in a transient, until ι (lifted in Coupled mode by E19.i3) | Critical | Critical | E19.b3, E19.i3 |
| CFD_SOLVEFOR_UNSUPPORTED | `cfd` in solve-for, until ι (lifted in Coupled mode by E19.i3) | Critical | Critical | E19.b3, E19.i3 |
| LOOP_CFD_UNSUPPORTED | `cfd` on a plate loop, secondary loop or curve pump, before any solve | Critical | Critical | E19.b3 |
| CFD_REGIME_LAMINAR_MARGIN | gate Reynolds number above 2,000 and up to 2,300 (laminar by the 1-D limits, but without margin for turns) | Critical | `flow.status` Refused | E19.b4 |
| CFD_REGIME_TRANSITIONAL | gate Reynolds number above 2,300 and up to 4,000 (temporary for steady models, D-E19-1) | Critical | `flow.status` Refused | E19.b3, E19.b4 |
| CFD_REGIME_TURBULENT | gate Reynolds number above 4,000 | Critical | `flow.status` Refused | E19.b4 |
| CFD_RESOLUTION_LOW | fewer than 8 cells across the short side | Critical | `flow.status` Refused | E19.b4 |
| CFD_RESOLUTION_MARGINAL | 8 to 11 cells across the short side | Warning | note | E19.b4 |
| CFD_FLUID_CELLS_EXCEEDED (proposed name) | more fluid cells than the fluid-cell admission cap (D-E19-19) | Critical | `flow.status` Refused | E19.b4 |
| CFD_PORT_UNRESOLVED | the port-face rule of D-E19-9 fails | Critical | `flow.status` Refused | E19.b4 |
| CFD_UNSTEADY_SUSPECTED | the momentum solve stalls or oscillates over the monitor window | Critical | `flow.status` NotConverged | E19.d1 |
| CFD_NOT_CONVERGED | the momentum or energy solve reaches its cap | Critical | `flow.status` NotConverged | E19.d1 |
| SP_PROPS_RANGE (existing code, reused) | a property lookup clamps during a CFD solve (D-E19-12) | Critical | `flow.status` Refused | E19.h1 |
| CFD_THERMAL_UNDERRESOLVED | the thermal ceiling above | Info | note | E19.h3 |
| CFD_VISCOSITY_FROZEN | always on a heated run; the hottest-wall viscosity ratio | Info, Warning below 0.8 | note | E19.h3 |
| CFD_BUOYANCY_NEGLECTED | always on a heated run; `Gr`, `Ra` and `Ri` | Info | note | E19.h3 |
| CFD_BULK_H_UNDEFINED | a bin whose bulk-referenced h is undefined | Info | note | E19.h3 |
| CFD_SPLIT_DP_SPREAD | the per-bore core drops spread by more than 2 % | Info | note | E19.t2 |

The three Reynolds-number codes name the largest admissible mass flow at the run's load.

## Execution environment and gates of record

**Build machine.** Linux aarch64 with the `dev-linux-gcc` preset (CoolProp on, build directory
`native/build/dev-linux-gcc`), as in E18. It is the Linux build that [CLAUDE.md](../CLAUDE.md)
describes under "Native on Linux"; the owner's Windows machine is the other supported build. The
native ctest baseline at `b4f1046` has not been run, at adoption either. It is recorded in the
status table on the build machine before α's first measurement (see [Not verified](#not-verified)).

**Gates of record.** The native ctest battery gates every E19 change, run locally. Cloud CI is not
dispatched and `npm install` is never run. E19 touches no file under `native/shaders/**` or
`native/libs/conduction/src/vk/**`, so `scripts/native/run-gpu-gates.ps1` is not triggered. Nothing
under `src/` changes. A change under `validation/`, which both trees read, also runs
`npm run gates:web` (CLAUDE.md).

**Where the golden inputs live.** E19 adds no file under `validation/golden/cases/`: the frozen web
test counts that directory and expects 48 cases (`src/engine/validation/goldens.test.ts:66-72`).
CFD fixture inputs are native fixtures under `native/tests/fixtures/`. The CFD self-golden's
expected file is additive under a new `validation/golden/expected/native-sp-cfd/` (beside the 2D.5
precedent `native-sp/`), so the steps that add it run both batteries; the owner chose this
location on 2026-12-08 (D-E19-18). `validation/` changes stay additive within the epic, except for
the deviation D-E19-18 records as accepted: an expected file that E19 itself minted may be
regenerated inside E19 when the E19 constant is bumped.

**Byte pins.** Native byte pins first minted on Linux aarch64 are listed for confirmation on the
owner's Windows build. Inner loops use only `+`, `-`, `\times`, `\div` and `\sqrt{}`. A split
between platforms is the owner's choice between a per-platform pin and the
`CRYO_GOLDEN_BYTE_REFERENCE` tolerance-tier precedent; nothing is re-minted on Windows (D-E19-18).

**Binding rules for every step** (CLAUDE.md, applied to E19):

- **Absent means byte-identical.** With `channels.cfd` absent, every result, canonical dump, golden
  and run fingerprint is byte-identical; every CFD branch is gated on `cfd.has_value()`. The proof
  is the dump-SHA matrix over phase, TEC, transient, loop and backend (E19.b5) and a "(NO BUMP)"
  entry in the movement ledger of `types.hpp` (`libs/core/include/cryo/types.hpp:227-407` holds the
  existing entries, ending before `NATIVE_ENGINE_VERSION` at `:408`), written by E19.b1.
  `E7_SP_ENGINE_VERSION` is not bumped.
- **Post-assign optional result fields.** `PlateSimResult::flow` is assigned after the result is
  built, beside `result.channels` (`libs/plate/src/simulate.cpp:360`), never in a literal, and is
  present if and only if `cfd` is present.
- **One definition per stamped version.** `E19_SP_CFD_ENGINE_VERSION` is defined once in
  `types.hpp`, beside `E7_SP_ENGINE_VERSION` (`types.hpp:69`), and listed in `knownEngineVersions`
  (`apps/cryostudio/export_stamp.cpp:109-129`). `ResultProvenance` keeps its 9 members
  (`apps/cryostudio/tests/export_stamp_test.cpp:344-346`).
- **Native self-golden.** Hash and probe, never full arrays: scalars, an FNV-1a-64 hash per array
  (`apps/cryostudio/fnv1a64.hpp`) and an 8-point probe; byte-gated; generated only when missing.
- **Determinism.** Fixed-shape reductions, static partitions, FP contraction off on every new
  target, no `chrono` or `rand` in `libs/conduction`, no `hardware_concurrency` or `chrono` in
  `libs/plate`; memcmp at 1, 8, 16, 32 and 64 threads.
- **Document state for the new persisted plate field** (CLAUDE.md "Document state"): `cfd` is a
  trailing member of `PlateChannelsUI` (after `fluid`,
  `libs/app/include/cryo/app/app_state.hpp:179`), so it joins `copyPlateAuthoring`
  (`libs/app/src/app_state.cpp:883`) through the existing whole-struct copy of `channels` (`:892`),
  and the plate section of the document key through `channelsToOjson` (`:153`, called from
  `plateSectionToOjson` at `:806`), which writes no key when `cfd` is unset. The only edit among
  these three functions is in `channelsToOjson`. It does not join `samePlateMetadata` (`:957`),
  because a change of `cfd` stales results. Its user mutator calls `markUserEdit(label)` inside
  `beginDocumentEdit` to `commitDocumentEdit` and advances `plateInputRevision` through
  `markPlateInputChanged`; a row in `libs/app/tests/document_revision_test.cpp` makes the edit
  inside a transaction and checks `canUndo()`. Every bold span in a `docs/user` guide must be a
  string literal in the app (`cryostudio::help_docs`), and a change to a label that a guide quotes
  updates the guide in the same commit.
- **Plate-local ports.** CFD inflow and outflow faces come from the band cells that
  `runSinglePhaseChannels` already resolves through `resolveChannelPorts` with
  `meshBounds(input.mesh).min` (`singlePhase/couple.cpp:204`); no CFD code tests a port against
  world coordinates or `grid.origin` (CLAUDE.md, "Channel ports are plate-local").
- **Run fingerprint.** The plate fingerprint hashes `canonicalPlateInputJson`, which writes
  `input.channels` through the `ChannelFlowSpec` adapter
  (`apps/cryostudio/plate_cli_json.cpp:150-151`;
  `apps/cryostudio/submission_fingerprint.cpp:52-69`), so `cfd` enters it when present and leaves it
  unchanged when absent. E19.b2 confirms this with a pinned case.
- **Reviews.** An adversarial review precedes every [F] gate; its findings are fixed or recorded
  before the gate closes. Accepted deviations are recorded as "Recorded, accepted: ..." in the
  status table.
- **Units and placement.** Engine tiers stay SI; solver knowledge never lives in UI files.

**Engine versions.** Coupled mode stamps `provenance.engineVersion` with
`E19_SP_CFD_ENGINE_VERSION` (proposed `e19-sp-cfd-native-0.1.0`; the precedent is
`singlePhase/couple.cpp:825`). With a TEC the existing tail overwrites `engineVersion` with
`E7_SP_TEC_ENGINE_VERSION` and sets `tecEngineVersion` (`singlePhase/couple.cpp:830-837`;
`types.hpp:71`). In Coupled mode with a TEC (ι) the branch sets `engineVersion` to
`E19_SP_CFD_ENGINE_VERSION` after that assignment, and `tecEngineVersion` stays
`E7_TEC_ENGINE_VERSION`. Because `canonicalPlateResultJson` writes no provenance, neither the
self-golden nor the dump-SHA matrix sees the stamp: E19.t2 adds a test that reads
`provenance.engineVersion` on a Coupled run, and E19.i3 one that reads `engineVersion` and
`tecEngineVersion` on a Coupled run with a TEC. Diagnostic mode leaves `provenance` as the 1-D run
sets it; `flow` carries its own version. A step that changes CFD output bumps the E19 constant
(an E19-F1 row) and regenerates the CFD golden in the same commit, by delete and `--gen` as E18 2D.8
did for `native-sp/plate-sp-waterblock.json`.

**Branches and pull requests.** One pull request per work item from a branch named
`agent/e19/<item-id-lowercase>-<short-slug>`, for example `agent/e19/e19.b2-cfd-persistence`, into
an integration branch `agent/e19-integration`. Nothing merges to main without the owner. An agent
changes only the files its item names, stops and reports when the kickoff and the code disagree,
and does not work around the disagreement. An [S] or [O] agent that fails twice files a stuck
report, and [F] amends the item or takes it over.

**Contract headers.** Every diff to a contract header gets a row in the
[E19-F1 table](#e19-f1--contract-header-changes) and an [F] review before merge.

**Landing order.** α (nothing merged) after adoption; then β, γ, δ and ε in order; then ζ and η in
either order; then θ. ι lands after θ and before κ, or is deferred out of E19 (R-L0, D-E19-11); κ's
close-out amendment and phase-wide review always come last and cover every milestone that landed.

## Decisions of record

The owner ruled on these decisions on 2026-12-08, at adoption. Each Status line gives the ruling; a
part marked open is ruled at the gate it names. A
step builds what its decision says; an agent whose step needs an answer this document does not give
stops and reports.

### D-E19-1 — Regime scope

- Decision: R-L1, laminar-only steady CFD (synthesis 89 to 135 ED; bottom-up 79.25 to 124.75;
  top-down 83 to 145). Admission is three gates: the Reynolds number per geodesic bin at a gate
  temperature, re-checked after the solve at each bore's outflow mixing-cup temperature; at least 8
  cells across the short side; and a steady-convergence refusal as a backstop. A gate Reynolds
  number above 2,000 and up to 2,300 (laminar by the 1-D limits, but without margin for turns) is
  refused with CFD_REGIME_LAMINAR_MARGIN, above 2,300 and up to 4,000 with
  CFD_REGIME_TRANSITIONAL, and above 4,000 with CFD_REGIME_TURBULENT; the last two refusals are
  temporary for steady models, and all three messages name the largest admissible mass flow. The
  turbulent refusal stands until a separately adopted later phase admits turbulent flow: the SST
  estimate tier (R-T1), decided on κ's measured laminar turn-loss share. The transitional refusal
  stands until a phase admits that band; none is proposed (R-X is not offered).
  As shipped, R-L1 admits only the generated parallel plate. Every other shipped single-phase
  default is refused at its shipped flow, and the serpentine is reached only at 2 to 4 g/s (10 to
  20 % of the shipped 0.02 kg/s).
- Rationale: only laminar flow has analytical anchors, and only laminar flow is resolvable at
  shipped voxel sizes. In the turbulent shipped cases the first cell sits at `y^+ \approx 10`
  (preset) or `y^+ \approx 25` (serpentine), with `Re_\tau` of 177 to 197, so there is no log layer.
  Wall resolution needs `y^+` near 1, which means nesting at `r = 10` to `r = 25` (71.7 million to
  1.15 billion fluid cells, derived). Transitional duct flow is intermittent. Both reviews recommend
  the laminar family.
- Alternatives: R-L0 (77 to 117); R-L2 (154 to 237); R-T1 (134 to 210); R-T2 (219 to 345); R-X (249
  to 405, not offered); an admission limit of 2,300 (`singlePhase/duct.hpp:96`), which leaves no
  margin for turns. Ranges are the synthesis pass; all three passes are in [Regime
  options](#regime-options).
- Blocks: β (admission codes), every later milestone, the amendment text.
- Status: Ruled 2026-12-08: R-L1. In the owner's wording, the transitional and turbulent refusals
  are temporary, not permanent.

### D-E19-2 — Positioning on the fidelity ladder, and adoption

- Decision: adopt only through the dated PLAN-v2 amendment in the appendix, which inserts "F2-SP"
  beside F2, restates F3 as durable, supersedes the "no full CFD" lines for single-phase laminar
  flow only, records the owner's rulings and opens the status table. Until then the kickoff stays a
  Draft proposal. κ writes a close-out amendment, not the adoption text.
- Rationale: SCOPE-STATUS classes this work as needing a new solver class and validation basis
  (SCOPE-STATUS.md:11-12). F2 is defined as two-phase (PLAN-v2.md:427), so folding E19 into it would
  misread the moat.
- Alternatives: fold E19 into F2; keep it off the ladder as a tool feature.
- Blocks: adoption, and so every milestone.
- Status: Ruled 2026-12-08: adopted, with the drafted amendment text and the rulings filled in.

### D-E19-3 — Admission thresholds

- Decision: the gate Reynolds number is `Re_{adm} = \max_j \frac{4\dot m_{ch}}{\mu(T_{gate})\,P_j}`
  over geodesic bins, where `P_j` is the wetted perimeter from the bin face counts, which catches
  port bands and turn stubs. The gate temperature is
  `T_{gate} = T_{in} + \max\left(10\,\mathrm{K},\ \frac{1.5\,Q_{app}}{\dot m\,c_p(T_{in})}\right)`,
  with `Q_{app}` the same total the shared table spans (die, TEC electrical allowance and
  component-body power, `apps/cryostudio/solver_thread.cpp:500-510`), `\dot m` the total mass flow
  and `c_p` from the table, mirroring the shared table's span rule. It is evaluated inside
  `runSinglePhaseChannels` after the duct shapes are built, beside the existing resolution check
  (`singlePhase/couple.cpp:322-328`), and re-checked after the solve at each bore's outflow
  mixing-cup temperature. On a single path the re-check can fire only if the solved duty exceeds
  1.5 `Q_{app}`; across parallel bores it is live, because a bore under the die can take more than
  1.5/N of the heat where the power term governs (for example, a bore taking a quarter of 200 W on
  the eight-bore plate at 4 g/s rises about 24 K against a gate rise of about 18 K, derived).
  Thresholds: refuse above 2,000 (CFD_REGIME_LAMINAR_MARGIN up to 2,300, then the transitional and
  turbulent codes, D-E19-1); refuse below 8 cells across the short side (CFD_RESOLUTION_LOW) and warn
  below 12 (CFD_RESOLUTION_MARGINAL); refuse a steady solve that stalls (CFD_UNSTEADY_SUSPECTED) or
  reaches its cap (CFD_NOT_CONVERGED). Gate α may re-propose these values from measurements.
- Rationale: viscosity falls with temperature, so a Reynolds number taken at 300 K under-reads by
  about 19 % where the 10 K floor governs (the gate value is about 23 % higher), and by more where
  the power term governs. Evaluating inside the couple means a loop station that rewrites the mass
  flow (`plate_loop.cpp:276`) cannot bypass the gate. Eight cells keeps the error inside the 1-D
  uncertainty bands (`f\,Re` -5.55 %, `Nu_{H1}` +5.01 %); fewer cells degrade sharply (about -18 %
  at 4 cells, derived).
- Alternatives: a limit of 2,300; the Reynolds number at 300 K; refuse below 6 cells, or warn only;
  refuse below 12 cells, which needs 1/3 mm and a solid-cap override (about 1.05 million cells) on
  the generated plates.
- Blocks: E19.b4, E19.k1.
- Status: Open; the owner rules on it at gate α (a condition of closing the gate). The fluid-cell
  admission cap is a separate decision, D-E19-19.

### D-E19-4 — Shipped template default flows

- Decision: keep every shipped default flow (0.02 kg/s) and load. Refusals name the admissible
  maximum at the run's own load: for the serpentine about 5.1 g/s at 200 W, 5.5 g/s at 100 W and
  3.0 g/s at 400 W (derived; bulk outlet viscosity ratio about 0.55, derived); about 6.0 g/s for the
  waterblock preset, with a note that strict boiling onset is expected at 200 W. One laminar
  serpentine ships as a new example file (E19.k1); no laminar variant of the waterblock preset is
  planned.
- Rationale: at 200 W the preset's derived laminar peak at the 6.0 g/s gate limit (about 448 K,
  scaled from the shipped turbulent peak by the h ratio) exceeds the saturation temperature at 2 bar
  (about 393 K), so strict boiling onset is expected above roughly 125 W (same scaling, derived).
  Changing defaults moves every new-design 1-D result and the
  E17 and E18 baselines.
- Alternatives: R-D (+3 to 6 ED).
- Blocks: E19.b4 (refusal text), E19.k1 (examples).
- Status: Ruled 2026-12-08: keep every shipped default flow and load.

### D-E19-5 — Diagnostic and Coupled modes, landing in value order

- Decision: `ChannelCfdSpec.mode` is Diagnostic or Coupled. Diagnostic runs rung (i), an isothermal
  flow post-pass after the final polish solve, then rung (ii), one-way fluid energy on the accepted
  solid field. Its invariant, for every run that passes the configuration checks: deleting `flow`
  from the canonical dump gives the bytes of the run without `cfd`. That holds because Diagnostic uses a second table, sets no `requireConvergence`,
  leaves the outer-loop evaluation untouched and keeps its notes inside `flow`. Coupled runs rung
  (iii), which replaces the h-field step in the outer loop and meets the owner's CHT direction.
  Configuration refusals are Critical in both modes. Admission failures are Critical in Coupled
  mode; in Diagnostic mode they set `flow.status` to Refused or NotConverged and leave the 1-D
  result intact.
- Rationale: visible value lands before the seam risk is taken, and the diagnostic invariant is a
  strong byte gate. Both reviews asked for it.
- Alternatives: Coupled only (a smaller contract, later value); Diagnostic only (does not meet the
  CHT direction).
- Blocks: E19.b1, δ, η, θ.
- Status: Ruled 2026-12-08: both modes, Diagnostic landing first.

### D-E19-6 — Numerical method and pressure-velocity coupling

- Decision: MAC staggered finite volume on the fed `VOID_INTERNAL` cells. Baseline: a
  constant-coefficient incremental projection whose SPD Poisson reuses the CPU Jacobi-PCG through a
  `ConductionProblem` wrapper on its own backend instance; one new solver, BiCGStab with Jacobi, for
  momentum and energy. Chosen at gate α: SIMPLEC with a per-face `AssembledSystem` `p'` producer,
  inside E19.g3's range; and, outside the ranges (see the contingency table), if the serpentine
  Poisson misses the envelope, a geodesic-bin two-level coarse correction or a CPU multigrid.
- Rationale: walls already lie on cell faces, so MAC needs no Rhie-Chow interpolation, and the
  projection reuses the conduction PCG unchanged. About 2,000 cold PCG iterations per Poisson solve
  on the serpentine path (derived) make the Poisson cost the first thing to measure.
- Alternatives: explicit artificial compressibility (no Krylov solver in momentum and gather-only
  determinism, but estimated up to about 3x slower on the long serpentine), kept as a recorded
  alternative; SIMPLEC from the start; lattice Boltzmann, rejected (at 8 cells its relaxation time
  sits within `2 \times 10^{-4}` to `3 \times 10^{-3}` of the stability limit, it leaves an
  `O(Ma^2)` density error on long paths, a thermal variant is infeasible here, and it gives no exact
  face fluxes for the ledgers).
- Blocks: γ, δ.
- Status: Adopted as proposed (2026-12-08). The projection or SIMPLEC choice and the Poisson
  contingency are made at gate α.

### D-E19-7 — Conjugate seam

- Decision: a partitioned exchange on the existing Robin seam with the exact series face
  conductance `G_{sf} = \frac{\Delta x^2}{\Delta x/(2k_s) + \Delta x/(2k_f)}`,
  `h = G_{sf}/\Delta x^2` and `T_f` equal to the adjacent fluid-cell temperature; a test-only
  monolithic joint BiCGStab oracle checks it (G7); no fluid-temperature under-relaxation by default;
  the fluid-energy call reads the damped wall vector `*w`, so the Picard constants act on the seam
  (see Conjugate seam). Contingency, decided at gate α when the outer count that α's prototype
  measures exceeds 30, or by the owner at gate θ if a Coupled run on TW-R or VC-1 does not converge
  within the strict outer cap of 30: a production monolithic energy solve (synthesis +6 to 18 ED;
  bottom-up +7 to 14, incremental on the oracle; top-down +6 to 18, outside).
- Rationale: the partitioned fixed point equals the monolithic discrete solution; the solid stays
  SPD PCG on the injected backend; the constant Robin cell set and constant sign of h keep the
  AssemblyCache key fixed. A 2-D toy shows monotone contraction of 0.20 to 0.81.
- Alternatives: the reviewers disagreed here. The code-fit review asked to graft a frozen
  bulk-referenced h Robin-Neumann partition, because it keeps the AssemblyCache key constant; the
  physics review rejected the same partition, because in its 2-D toy it diverges for low h and
  low-conductivity plates (contraction up to 2.7). The exact-conductance seam keeps the same cache
  invariant, so this draft takes it and records the disagreement here. Also rejected: a Robin
  `h = \frac{k_f}{\Delta x/2}`, which omits the solid half-cell and overestimates the face
  conductance by `\frac{k_f}{k_s}` (about 0.16 % on copper, about 4 % on stainless, about 300 % on a
  0.2 W/(m K) polymer); a monolithic solve from the start.
- Blocks: E19.a3, η, θ.
- Status: Adopted as proposed (2026-12-08). The monolithic contingency is decided at gate α or θ, as
  stated above.

### D-E19-8 — Dispatch and code placement

- Decision: branch in place inside `runSinglePhaseChannels` at points gated on `cfd`. In Coupled
  mode the 1-D sealed-bore split runs once, with the seed duty, before the momentum hoist and before
  the bootstrap evaluation, and fixes the per-bore mass flow for the run; the momentum solve uses
  those flows; inside every outer-loop evaluation `evalG` (`singlePhase/couple.cpp:471-545`), the
  bootstrap included, `runSplit`, `evaluateSinglePhaseHField` and `buildRobin` are replaced by one
  fluid-energy call that reads the damped `*w` (`T_{in}` at the bootstrap) and returns the
  `RobinFace` set and the per-face duty. In Diagnostic mode the post-pass runs after the final polish
  (`singlePhase/couple.cpp:615-642`). In Coupled mode the branch also covers the post-polish tail:
  the split warnings and pressure-floor refusal (`singlePhase/couple.cpp:633-642`), the per-bin
  boiling ceiling (`:739-757`, evaluated on the resolved fluid temperatures and the resolved
  pressures), the strict property-band check (`:784-792`, on the CFD enthalpies against `cfdTable`),
  `totalDP` (`:802`, per D-E19-10) and the audits (`:813-819`). All CFD
  mathematics lives in a new directory, `libs/plate/src/channels/singlePhase/cfd/`, as pure
  functions over geometry, ports, faces and component ids. The path without `cfd` stays
  byte-identical.
- Rationale: `runSplit`, `buildRobin`, `sampleWall`, `extractDuty` and `evalG` are lambdas local to
  `runSinglePhaseChannels` (`singlePhase/couple.cpp:360`, `:384`, `:403`, `:419`, `:471`). A
  separate translation unit or sibling function cannot reuse them unchanged.
- Alternatives: extract the lambdas into an internal header first, as a byte-identical refactor
  proven by the goldens (+2 to 4 ED); a dispatch into a new translation unit with the body
  untouched, rejected as infeasible for the reason above.
- Blocks: E19.d2, E19.t1.
- Status: Adopted as proposed (2026-12-08).

### D-E19-9 — Port faces and boundary conditions

- Decision: inflow and outflow faces come from the end-cap rule, derived from the band's own open
  side. The faces from band cells to non-band fluid cells of the same component must share one
  dominant axis direction; the inflow (or outflow) faces are the band's wetted faces on that axis
  that point away from the open side. Refuse with CFD_PORT_UNRESOLVED when the port was snapped from
  a sphere (CHANNEL_PORT_SNAPPED, `label.cpp:401`), the face set is empty, the faces are not
  coplanar, the alignment is below `\cos 30^\circ`, the area is under 50 % of a leg section, or
  inlet and outlet share cells. Boundary conditions: plug normal velocity
  `u_{in} = \frac{\dot m_b}{\rho\,N_{in}\,\Delta x^2}` at `T_{in}` with zero diffusive flux (the
  TW-R convention, reference-case-ansys-twin.md:42-43); at the outflow a static-pressure reference,
  which also gives each sealed bore the reference it needs, with zero-gradient velocity and
  temperature. The cap faces stay in place in the fed Robin list with `h = 0` (adiabatic), which
  keeps the face offsets, `sampleWall` and the strict ledger aligned and keeps `robinHZero`
  constant. A developed-inlet profile exists for verification only. Imported CAD whose bore opens
  through the bounding box uses the band's boundary faces (an open mouth); any other leak is already
  refused by CHANNEL_PORT_LEAK (`label.cpp:310`). The open-mouth rule has no fixture yet.
- Rationale: every shipped cavity is closed (`cold_plate_generator.cpp:557-562`; the preset's caps
  sit inside its 1.5 to 4 mm inlet band). The rule reproduces TW-R's end-face inflow and stays
  robust when the eight-pass serpentine puts both bands at `x = 5` mm.
- Recorded, accepted (2026-12-08): the 1-D path gives inlet-port walls the developed h
  (`singlePhase/couple.cpp:296-304`); the CFD path makes the two cap faces, the inlet cap and the
  outlet cap, adiabatic. Both caps together are about 2.8 % of a TW-R bore's wetted area.
- Alternatives: remove the caps from the Robin set; a distributed mass source over the band cells; a
  plenum model.
- Blocks: E19.b4.
- Status: Adopted as proposed, with its deviation accepted (2026-12-08).

### D-E19-10 — Which pressure drop the plate publishes

- Decision: `ChannelResult.dP` is the resolved core drop plus the modelled port terms.
  The core drop is the area-mean static pressure on the inflow faces minus that on the outflow
  faces; it includes friction, development and turns. The port terms are the same still-plenum terms
  the 1-D march charges (`K_{in}` 0.5 and `K_{out}` 1.0 on the channel mass flux `G_c`,
  `singlePhase/duct.hpp:102-103`, `singlePhase/march.cpp:27-29`), labelled "modelled, ±50 %".
  `dPParts` is absent on CFD runs; it is already optional (`singlePhase/couple.cpp:699-702`). The
  `flow` member carries `dpCore`, `dpCoreTotalPressure` and `dpPortsModelled` separately. `totalDP`
  is the mass-flow-weighted mean over bores, with Info CFD_SPLIT_DP_SPREAD above a 2 % spread. The
  readout compares `dpCore` with the 1-D friction plus acceleration only. The 1-D reference values
  for that comparison, in both modes, come from reporting-only 1-D marches per bore, run after the
  final polish at the accepted per-bore mass flow and the solved per-bin duty, stored in `flow` and
  never written to `channels`: one with `\rho` and `\mu` frozen at `T_{in}`, so that its difference
  from `dpCore` isolates turns and development, and one with the 1-D model's bulk-temperature
  properties, so that the frozen-viscosity bias (about 7 to 13 % of the friction drop on the VC-1
  ladder from the bulk change alone, derived) is reported separately. In Diagnostic mode the second
  is the run's own 1-D result. Loops keep the 1-D drop in E19.
- Rationale: the CFD domain has no plenum. About 70 % of the E15 loop-fixture plate drop is that K
  term (23.92 of 34.1 kPa, e15-coolant-loop-status.md:374-375), so a core-only total would move pump
  operating points through model form alone.
- Alternatives: the core drop from cap to cap only, with no port K (honest about the resolved domain
  but drops a modelled loss users see today); repurpose `dPParts.friction` for the resolved core,
  rejected because it overloads a field that the pressure-drop split row of the results panel (E18
  step 2D.7) displays.
- Blocks: E19.t2, E19.z4.
- Status: Ruled 2026-12-08: the resolved core drop plus the modelled port terms, with the parts
  shown separately. Loops keep the 1-D drop in E19.

### D-E19-11 — Where the flow may run, and the energy-only reuse milestone

- Decision: momentum never runs inside an iterate. Loops, secondary loops and curve pumps are
  refused before any solve, in `LoopRun::validate` ("plateSolves stays 0",
  `native/libs/coupled/src/plate_loop.cpp:120-122`) and in `validateSecondary`
  (`native/libs/coupled/src/secondary_loop.cpp:156`), plus a defensive check in the couple, because
  the station march passes `cfd` through (`plate_loop.cpp:262-291`). The sealed-bore split is one
  1-D split, run once with the seed duty before the momentum hoist and before the bootstrap
  evaluation (D-E19-8), which fixes the per-bore mass flow for the run; it never becomes `2N` flow
  solves (the split caps at 12 iterations, `singlePhase/flowSplit.cpp:26`). Strict Picard and TEC are
  allowed with energy only per evaluation. Ruled: include ι (FlowFieldCache with TEC,
  transient and solve-for as energy-only consumers), which can be separated without touching other
  milestones (R-L0).
- Rationale: a curve pump runs exactly 40 probes (`secondary_loop.cpp:89`), and a transient re-runs
  the strict solve each backward-Euler step. Constant-property momentum does not depend on power or
  the time step, and a transient's inlet and flow are prescribed
  (`libs/plate/src/transient.cpp:330-332`).
- Alternatives: refuse TEC, transient and solve-for for all of E19 (R-L0); admit curve pumps now (up
  to `40 \times 20` momentum solves); the R-L2 loop route later.
- Blocks: E19.b3, ι.
- Status: Ruled 2026-12-08: include ι. It lands last, so a later ruling can still defer it.

### D-E19-12 — Properties and buoyancy

- Decision: a second `LiquidPropTable` from the table floor to the fluid ceiling (the saturation
  temperature, or the validity ceiling of a domeless coolant), built only when `cfd` is present and
  passed as `SinglePhaseCoupleArgs::cfdTable`; the precedent is the solve-for widening
  (`apps/cryostudio/solver_thread.cpp:519-520`). The shared table and its span,
  `T_{in} + \max(10\,\mathrm{K},\ 1.5\,\Delta T)` (`solver_thread.cpp:510`), keep their bytes. A
  clamp during a CFD solve refuses in Coupled mode (SP_PROPS_RANGE semantics) or sets `flow.status`
  Refused in Diagnostic mode; the 1-D clamp warning path does not apply in the branch, and the
  strict inlet check (`singlePhase/couple.cpp:331-334`) stays. Momentum uses `\mu` and `\rho` frozen
  at `T_{in}`; energy uses `k(T)`, `c_p(T)` and `h(T)` per cell. Info CFD_VISCOSITY_FROZEN reports
  the ratio of `\mu` at the hottest wall to `\mu(T_{in})`, and becomes a Warning below 0.8. The
  Warning is expected on every heated admitted case in this document, TW-R02 and every VC-1 flow
  step included. Buoyancy is excluded: Info CFD_BUOYANCY_NEGLECTED reports `Gr`, `Ra` and
  `Ri = Gr/Re^2`, with `\beta` from the table's own density slope. For horizontal channels, `Ra`,
  not `Ri`, sets the cross-stream secondary flow; above onset, the effect on h depends on mounting
  orientation, which the app does not model. No gravity input is added.
- Rationale: walls reach 326 to 365 K against a shared table that ends near 310 K, and water
  viscosity roughly halves between 300 and 345 K (external). A frozen field makes momentum
  cacheable. Frozen viscosity is cruder than the 1-D model, which takes properties at each bin's
  bulk temperature, so `\mu` varies along its channel (about `8.54 \times 10^{-4}` to
  `6.9 \times 10^{-4}` Pa s over a 10 K rise, external); the Info code makes that visible. In the
  admitted low-flow band `Ri` rises by `(Re_{shipped}/Re_{admitted})^2`, about 25 to 100 times, and
  laminar heated ducts reach `Ra` of about `3 \times 10^4` to `7 \times 10^4` (derived), so
  disclosure matters; the twin specifies no gravity (reference-case-ansys-twin.md:48), so no planned
  comparison would reveal it.
- Alternatives: widen the shared table when `cfd` is present (breaks the diagnostic invariant);
  lagged `\mu(T)` in E19 (+6 to 10 ED; loses the cache); a gravity vector with a Boussinesq term (+4
  to 8 ED; cannot be validated against the twin).
- Blocks: E19.h1, θ, ι.
- Status: Ruled 2026-12-08: accepted, together with the constant-property TW-R02 repeat of
  D-E19-17, which separates solver error from the frozen-viscosity difference.

### D-E19-13 — Result, stamp and golden shape

- Decision: `std::optional<PlateFlowField> flow` on `PlateSimResult`, post-assigned beside
  `result.channels` (`simulate.cpp:360`), present if and only if `cfd`. The canonical dump writes
  scalars, an FNV-1a-64 hash per f32 array and an 8-point probe, never full arrays. One constant,
  `E19_SP_CFD_ENGINE_VERSION`, in `types.hpp`, listed in `knownEngineVersions`. The export stamp
  gains `;flow=<version>` through a third parameter on the private `plateRuleStamp` helper and its
  two callers (`apps/cryostudio/export_stamp.cpp:75-76`, `:92`, `:98`), after the `;adaptive=`
  precedent. `ResultProvenance` keeps 9 members. The field never enters the `.cryoruns` sidecar; run
  records gain present-only scalars.
- Rationale: the absent-means-identical, post-assign and single-definition rules, and the provenance
  member pin.
- Alternatives: a tenth `ResultProvenance` member (moves the pin and both adapters); full-field JSON
  (about 150 MB at the caps).
- Blocks: E19.b1, ε.
- Status: Adopted as proposed (2026-12-08).

### D-E19-14 — Value case

- Decision: VC-1, the generated serpentine on a 2, 3 and 4 g/s ladder at 100 W in Coupled mode, at
  1/2, 1/3 and 1/4 mm; the published flow step is the highest one that solves steady. TW-R01 to TW-R03
  are the secondary case. VC-2, a headered Z-manifold generator option, is a follow-on.
- Rationale: the serpentine is the only shipped geometry with 3-D structure, and a parameter change
  builds it. At 100 W the bulk rise stays at 6 to 12 K and the gate Reynolds number at about 839 to
  1,444.
- Alternatives: a 200 W ladder to 5 g/s (gate Reynolds number about 1,963, little margin); pull
  VC-2 into E19 (+6 to 9 ED); the waterblock preset at reduced flow (a straight bore with little 3-D
  value, and boiling onset at 200 W); a 1 g/s flow step at 200 W (a 48 K bulk rise and a viscosity ratio
  near 0.45, rejected).
- Blocks: E19.a4, κ.
- Status: Ruled 2026-12-08, provisionally: VC-1 as decided, its results labelled "shown, not
  validated". The published flow step is confirmed at gate α from E19.a4's steadiness map. VC-1
  shows turn losses at low flow; it does not correct the shipped 0.02 kg/s serpentine, whose 1-D
  pressure drop stays a lower bound.

### D-E19-15 — Tier semantics and gate cadence

- Decision: tiers follow the header of section 4 of PLAN-v2 (PLAN-v2.md:345-347), as in E18. Every
  milestone gate is an [F] gate preceded by an adversarial review whose findings are fixed or
  recorded ("Recorded, accepted: ..."), as E16 did for a solver-class epic; each milestone carries
  one [F] item. The E19-F1 table records each diff to the contract headers.
- Rationale: CLAUDE.md requires an adversarial review before every [F] gate, and the solver
  contracts carry the determinism risk.
- Alternatives: E18's pattern, a single [F] item plus one phase-wide review (the bottom-up pass
  prices the ten [F] items at 8.5 to 14.5 ED, and the top-down pass counts ten floors of about 1 to
  1.5 ED; E18's pattern keeps one phase-wide review and the β absent-path proof, so the saving is
  part of that).
- Blocks: every milestone.
- Status: Ruled 2026-12-08: as decided, one [F] gate preceded by an adversarial review at every
  milestone.

### D-E19-16 — Runtime and memory envelope for VC-1

- Decision: VC-1 at 0.5 mm runs within 120 s and 512 MiB on Linux aarch64, also recorded on the
  owner's Windows machine where available. The 1/3 and 1/4 mm runs are validation-only and have no
  envelope. If α measures a run over the envelope, the Poisson contingency is pulled into the epic.
- Rationale: the derived Poisson counts make the 1 to 47 s band optimistic for the serpentine.
- Alternatives: the 45 s and 512 MiB repeat budget of the waterblock preset (E18 spec 2D, acceptance
  test 10), likely too tight on CPU; accept batch runs that take minutes.
- Blocks: gate α, κ.
- Status: Open; the owner rules on the envelope, run time and memory, at gate α (a condition of
  closing the gate). On 2026-12-08 the owner accepted a memory budget of up to 24 GB for the default
  voxel caps (the PLAN-v2 cap amendment of that date); that is a ceiling, and the proposed 512 MiB
  stays the VC-1 figure until gate α.

### D-E19-17 — Additions to the ANSYS twin sheet before it is sent

- Decision: ask for centreline velocity at a few x stations; local wall flux or `Nu(x)` in TW-R; the
  per-channel split in TW-P (the twin's hydraulic-only runs, reference-case-ansys-twin.md:39); and
  one TW-R02 repeat with constant properties, which isolates the
  frozen-viscosity model-form difference.
- Rationale: without these, the resolved field can be compared only on scalar pressure drop and
  `R_{jc}`, with property variation confounding the comparison.
- Alternatives: send the sheet as drafted.
- Blocks: nothing in E19 (the validation track only).
- Status: Ruled 2026-12-08: ask for the additions, attached to TW-R02, whose inlet matches E19's. If
  the twin's solver time is short, keep at least the constant-property TW-R02 repeat. The live twin
  sheet has not been edited yet.

### D-E19-18 — Cross-platform byte policy and location of the new goldens

- Decision: one byte reference minted on Linux aarch64, with Windows confirmation listed for the
  owner; inner loops use only `+`, `-`, `\times`, `\div` and `\sqrt{}`. If a platform splits, the
  owner chooses between a per-platform pin and the `CRYO_GOLDEN_BYTE_REFERENCE` tolerance tier.
  Never re-mint on Windows. Golden inputs live under `native/tests/fixtures/`; each expected file
  goes additively under `validation/golden/expected/native-sp-cfd/`, one file per case, and its
  steps run both batteries. Recorded, accepted (2026-12-08): an expected file that E19 itself
  minted under `validation/golden/expected/native-sp-cfd/` may be regenerated inside E19 when the
  E19 constant is bumped (first at E19.h2); no file that predates E19 changes.
- Rationale: matches E18's practice for native pins minted on this machine; keeps the frozen web
  case count intact. Diagnostic rung (ii) changes the bytes of the rung (i) golden minted at ε, so
  without the deviation `validation/` would not stay additive.
- Alternatives: a tolerance tier from the start; keep the expected files under
  `native/tests/fixtures/` until gate κ, so fewer `validation/` files change and no deviation is
  needed (κ's report under `validation/reports/` still runs both batteries).
- Blocks: E19.e3, E19.h2, E19.t4.
- Status: Ruled 2026-12-08: expected files under `validation/golden/expected/native-sp-cfd/`, with
  the deviation accepted. If a platform splits, the choice between a per-platform pin and the
  tolerance tier stays the owner's; the same choice is already pending for three existing pins
  outside E19.

### D-E19-19 — Fluid-cell admission cap

- Decision: refuse a CFD run whose fluid domain has more cells than a fluid-cell admission cap, with
  CFD_FLUID_CELLS_EXCEEDED (proposed name): Critical in Coupled mode, `flow.status` Refused in
  Diagnostic mode, evaluated in β's admission beside the resolution check (E19.b4). The cap is sized
  at gate α from the measured run time per fluid cell. Until then the placeholder is 0.6 to 1
  million fluid cells, which admits the 1/4 mm serpentine (587,776 fluid cells, derived).
- Rationale: the owner's ruling of 2026-12-08 raises the default solid and total voxel caps, in a
  separate change before E19 (the PLAN-v2 amendment of that date). Under a 10 million total cap
  nothing else limits the fluid domain, and a large one could run for hours on CPU.
- Alternatives: no fluid cap, relying on the total cap; a value fixed now, before α's measurements.
- Blocks: E19.b4.
- Status: Ruled 2026-12-08 that the cap exists. Its value and the code name are ruled at gate α.

## Milestones

Each line is one work item and one pull request. "Tests" names what must pass with evidence in the
status table; "Needs" names the prerequisite items or decisions. A milestone gate is an [F] gate
(D-E19-15): it closes when every row of the milestone carries command-verified evidence and the
adversarial review that precedes it is closed, with findings fixed or recorded. Each gate paragraph
ends with the milestone's ED from the three sizing passes. Nothing below is built; every box is
open.

α starts after adoption, because the status table it writes to is created on adoption. The owner
adopted E19 and authorised α as a spike on 2026-12-08; α has not started.

### α — Spike and measured baseline (nothing merged into the libraries)

- [ ] [O] E19.a1 — Prototype — a test-only target, not under `native/libs`: a MAC projection and a minimal BiCGStab on fluid masks cut from the generated parallel plate and the serpentine at 0.5, 1/3 and 1/4 mm (1/4 mm with both the total and the solid cap override); a fluid-energy prototype with a Robin exchange loop against the real `ConductionBackend`, which E19.a3 needs, with no outer cap so that counts above 30 are observable; a SIMPLEC `p'` variant on one straight bore. Tests: command evidence only; nothing merged. Needs: adoption (or the owner's authorisation of a pre-adoption spike).
- [ ] [O] E19.a2 — Cost measurements — on Linux aarch64, and on the owner's Windows machine where available: pseudo-steps to steady; Jacobi-PCG iterations per Poisson solve, cold and warm, against the derived 2,006 on the serpentine path; BiCGStab iterations; wall time and peak RSS. Decide whether the coarse-correction or multigrid contingency is needed. A repeat-run byte check: every prototype run above 600,000 cells is repeated ten times, at one thread and at the default thread count, and its outputs are compared byte for byte, because run-to-run variation recorded at 1.84 million cells has no recorded fix (PLAN-v2.md:927-935); a difference is recorded and reported to the owner, never toleranced. Tests: rows with commands in the status table. Needs: E19.a1.
- [ ] [O] E19.a3 — Seam measurement — outer-iteration counts of the partitioned exact-conductance seam at the lowest flow step (2 g/s) and the finest `\Delta x` (0.25 mm), on copper and on a low-conductivity solid (about 15 W/(m K)), with and without fluid-temperature under-relaxation, against the strict outer cap of 30 (`singlePhase/couple.cpp:336`). Tests: recorded counts and measured contraction factors; a count above 30 triggers the D-E19-7 contingency decision. Needs: E19.a1.
- [ ] [O] E19.a4 — Steadiness map — the serpentine turns at 2, 3, 4 and 5 g/s. With `\rho` and `\mu` frozen at `T_{in}` and no buoyancy the flow field does not depend on power, so the 100 and 200 W axis only moves the admission gate temperature; it is computed, not re-solved. Every flow step that stalls is re-run with pure first-order upwind (no deferred correction); a flow step that is steady under upwind but stalls with the limiter is recorded as a numerical stall, not CFD_UNSTEADY_SUSPECTED. Record the highest steady flow step, which fixes VC-1's published point. Tests: the recorded map. Needs: E19.a1.
- [ ] [F] E19.a5 — Re-baseline and review — adversarial review of the measurements; amend the ED table and the threshold and envelope proposals (D-E19-3, D-E19-16) from the evidence, each change recorded as "Recorded, accepted: ..."; price the items no pass priced (listed at the top of this document); draft the first status-table rows. Tests: review findings recorded. Needs: E19.a2 to E19.a4.

Gate α ([F]): measured numbers with command evidence are in the status table. The owner rules on the
thresholds and the envelope. The ED table is amended or the epic is re-scoped. The pressure-velocity
coupling (projection or SIMPLEC) is chosen. Each contingency (monolithic seam, Poisson coarse
correction, CPU multigrid) is pulled in or explicitly left out. No production code is merged. The
E19.a5 review is closed, with every finding fixed or recorded. ED: synthesis 5 to 8; bottom-up 8.25 to 13; top-down 6 to 10. The
bottom-up pass is higher because E19.a1 holds throwaway versions of two items that have no E18
analog (the BiCGStab and the projection) plus a SIMPLEC variant, and E19.a3 needs the energy
prototype.

### β — Opt-in contract, admission, refusals and port faces (no physics)

- [ ] [O] E19.b1 — Contract types — `ChannelCfdSpec` {`schemaVersion`, `mode` (Diagnostic or Coupled), `inletProfile` (Plug, or Developed for verification only), optional caps} and a trailing `std::optional<ChannelCfdSpec> cfd{}` after `inletTemperature` in `ChannelFlowSpec` (`libs/core/include/cryo/types.hpp:1076-1096`). It is not a `ChannelPhase`, so the phase switches stay untouched. `PlateFlowField` declared with its members (listed under E19.e1), not populated and not yet a member of `PlateSimResult`. The single definition of `E19_SP_CFD_ENGINE_VERSION` and its `knownEngineVersions` entry. Writes the E19 "(NO BUMP)" entry after the last entry in the `types.hpp` movement ledger (`types.hpp:397-407`). E19-F1 rows. Tests: `export_stamp_test` (the list has no duplicates; the 9-member pin is unchanged); the registry test. Needs: D-E19-1, D-E19-5, D-E19-13.
- [ ] [O] E19.b2 — JSON, persistence and the user mutator — `writeOpt`/`readOpt` in `to_json`/`from_json` of `ChannelFlowSpec` (`libs/core/src/json_adapters.cpp:681-710`, absent key means `nullopt`, never null); `PlateChannelsUI` (`libs/app/include/cryo/app/app_state.hpp:142`; a trailing `cfd` after `fluid`, `:179`); `channelsToOjson` (`libs/app/src/app_state.cpp:153`), present only when set, which is the only edit the plate key needs, because `copyPlateAuthoring` (`:883`) copies `channels` whole (`:892`) and `plateSectionToOjson` (`:602`) writes it through `channelsToOjson` (`:806`); `ChannelsUIView` (`libs/core/src/design_file.hpp:107`) and its parse; design load and `effectiveChannelSpec`; the single-phase lowering in `libs/plate/src/design_lower.cpp:436-458`; the document patch (`libs/app/src/plate_document_patch.cpp:466-471`); an `AppState` mutator that sets or clears `cfd`, calls `markUserEdit` with a step label ("Edit resolved flow", approved 2026-12-08) inside `beginDocumentEdit` to `commitDocumentEdit`, and calls `markPlateInputChanged`. E19-F1 rows. Tests: JSON round-trip with `cfd` absent and present; a `document_revision_test` row that makes the edit inside a transaction and checks `documentDirty()` and `canUndo()`; a pinned plate fingerprint without `cfd` unchanged and one with `cfd` different. Needs: E19.b1.
- [ ] [O] E19.b3 — Refusal arms — refuse Adaptive with CFD_ADAPTIVE_UNSUPPORTED from its own raising site, because a refusal returned through `adaptivePlateCapabilityIssue` (`libs/plate/src/adaptive_plate.cpp:480`) is raised as E16_ADAPTIVE_UNAVAILABLE (`:561`); any phase other than SinglePhase; until ι, TEC, transient (beside TRANSIENT_UNSUPPORTED_MODE, `libs/plate/src/transient.cpp:163-172`) and solve-for (`libs/plate/src/simulate.cpp:635`); loops, in `LoopRun::validate` (`plate_loop.cpp:120-122`) and `validateSecondary` (`secondary_loop.cpp:156`), plus the defensive check in the couple; the temporary CFD_REGIME_TRANSITIONAL refusal. Register every code in the table "Codes E19 registers" (Numerical method) in `libs/core/src/warnings_registry.cpp`, with the severities given there; `singlePhase/warnings.cpp` already hosts a native-only code (`warnings_registry.cpp:253`). Tests: one ctest per refusal arm; a loop refusal with `plateSolves` 0; the registry test. Needs: E19.b1. Four of the code names were approved on 2026-12-08; CFD_FLUID_CELLS_EXCEEDED, which E19.b4 raises, waits for gate α.
- [ ] [O] E19.b4 — Admission, port faces and dormant wiring — gate temperature and per-bin Reynolds number (CFD_REGIME_LAMINAR_MARGIN, CFD_REGIME_TRANSITIONAL, CFD_REGIME_TURBULENT), cells across (CFD_RESOLUTION_LOW, CFD_RESOLUTION_MARGINAL), the fluid-cell admission cap (D-E19-19, CFD_FLUID_CELLS_EXCEEDED once its name is approved), port-face derivation (D-E19-9, CFD_PORT_UNRESOLVED), messages that name the largest admissible mass flow. Byte-neutral wiring in `simulate.cpp`: the `cancelled` hook is passed whenever `cfd` is present (today only with a TEC, `simulate.cpp:301-304`); the TEC failure arm that returns a grid result (`:366-369`) and the missing-table branch (`:370-377`) are extended to Coupled `cfd`. Audit every consumer of `ChannelResult.h` for NaN. Tests: the parallel plate selects exactly the `x = 5` and `x = 75` mm caps; the eight-pass serpentine selects both caps at `x = 5` mm; the waterblock preset selects `x = 2` mm; a mid-bore box and a snapped sphere refuse; golden plate-sp-waterblock gets CFD_RESOLUTION_LOW; the waterblock preset at 0.02 kg/s refuses (hand check: Reynolds number 5,204 at 300 K); a gate Reynolds number between 2,000 and 2,300 gets CFD_REGIME_LAMINAR_MARGIN; a fluid domain one cell over the cap is refused and one at the cap is admitted; the selected port faces are unchanged when the plate is translated or an IHS layer moves `grid.origin`. Needs: E19.b3.
- [ ] [F] E19.b5 — Contract review and absent-path proof — review the contract-header diffs; adversarial review of the "(NO BUMP)" ledger entry beside the existing ones in `types.hpp` and of the dump-SHA matrix over every committed fixture and self-golden (phase x TEC x transient x loop x backend, `cfd` absent). Tests: dump-SHA matrix and submission fingerprints unchanged. Needs: E19.b1 to E19.b4.

Gate β ([F]): with `cfd` absent, every native golden, the dump-SHA matrix and the fingerprints are
byte-identical. Every refusal and port-face test passes. The registry and `export_stamp` tests are
green. The review is closed. ED: synthesis 8 to 12; bottom-up 9.25 to 14.5; top-down 9 to 14. Both
sizers price higher than the synthesis: E19.b2's persistence touch list prices like E18 2A.2 (3 to 4
days), and E19.b4 bundles port faces, admission text, the `simulate.cpp` wiring and the NaN audit.

### γ — Deterministic solver kit and fluid indexing

- [ ] [O] E19.g1 — Shared reductions — extract the fixed-256-block reduction (`libs/conduction/src/cg_cpu.cpp:58-59` for `kBlocks`, `:92-131` for `blockRange`, `combineTree` and `dotReduce`) into a shared header under `libs/conduction/src` as a byte-identical refactor; leave the copy in `libs/conduction/src/vk/cg_gpu.cpp:138-162` (`dotFixedBlocks`) untouched, so no change touches `shaders/` or `vk/`. Tests: `conduction_determinism` unchanged at 1, 8, 16, 32 and 64 threads; every native golden. Needs: nothing.
- [ ] [O] E19.g2 — BiCGStab — public `cryo/nonsymmetric.hpp` with a typed 7-point non-symmetric operator (its own struct), BiCGStab with Jacobi and an axial line-Jacobi option, breakdown guards, an operator-type assert, static `ThreadPool` partitions (not `BlockedFor`) and `cryo_fp_strict`. Tests: G8 (advection-diffusion method of manufactured solutions, MMS: observed order about 1 with upwind and between 1.8 and 2.2 in the L1 and L2 norms with the TVD deferred correction; the maximum norm is reported only, because the limiter is first order at smooth extrema); forced breakdowns; memcmp at 1, 8, 16, 32 and 64 threads (G10). Needs: E19.g1.
- [ ] [O] E19.g3 — Poisson path — the `ConductionProblem` wrapper on its own CPU backend instance, with Robin outflow faces at `h = 2/\Delta x`; or, if gate α chose SIMPLEC, the per-face `AssembledSystem` `p'` producer with `solveAssembled` and its own `CpuWorkspace`. Tests: the wrapper reproduces a hand-assembled constant-coefficient Poisson. Needs: gate α.
- [ ] [O] E19.g4 — MAC structures — in `singlePhase/cfd/`: per-component, bounding-box-local fluid numbering; `u`, `v`, `w` face spaces built by a new sweep; wall flags from the wetted triples (`faces.hpp:42-53`); inflow and outflow face sets. Tests: index round-trip and face-count tests on the generated plates. Needs: E19.b4.
- [ ] [F] E19.g5 — Solver-contract review — adversarial review of determinism, breakdown handling and operator-type safety. Tests: findings recorded. Needs: E19.g1 to E19.g4.

Gate γ ([F]): the reduction refactor is byte-identical across the goldens at every width; the G8
operator orders pass; BiCGStab is byte-identical at every width; the review is closed. ED: synthesis
9 to 14; bottom-up 8.25 to 13; top-down 10 to 18. The top-down high end carries the Poisson
contingency's expected cost (judged about 50 % likely, so about half its price) inside its range,
which the other passes keep outside. Risk outside every range: the undiagnosed 32- and 64-thread repeatability caveat
(docs/design/native-cpu-multicore.md, "Invariants and validation gates") can stall the G10 memcmp
gate.

### δ — Rung (i): isothermal laminar flow field as a Diagnostic post-pass

- [ ] [O] E19.d1 — Projection solver — implicit upwind momentum with the van Leer deferred correction; the constant-coefficient pressure increment; a fixed pseudo-time schedule and caps; a steady test and a stall or oscillation detector (CFD_NOT_CONVERGED, CFD_UNSTEADY_SUSPECTED); cancellation polled every pseudo-step and every 50 Krylov iterations. Tests: G8 Stokes MMS; a forced non-steady case refuses. Needs: gate γ.
- [ ] [O] E19.d2 — Post-pass hook — runs after the final polish solve (`singlePhase/couple.cpp:615-642`) from the channel geometry, ports, faces, component ids and the accepted split mass flow, with `\rho` and `\mu` at `T_{in}` from the existing table; adds a trailing `SinglePhaseCoupleOutcome::flow` (E19-F1 row). Tests: the diagnostic invariant on every committed single-phase fixture that is not a loop, TEC, transient or solve-for case, checked as an unchanged canonical dump until E19.e2 adds `flow`; plus the generated parallel plate and the serpentine. Needs: E19.d1.
- [ ] [O] E19.d3 — Hydrodynamic verification — straight-bore generated fixtures (one channel, aspect 1 and 0.5) at 8, 12 and 16 cells with the developed-inlet option, which needs a 2-D section Poisson solve; a plane slot. Tests: G1 (both stages), G3, the mass part of G6; translation-identical bores bit-identical. Needs: E19.d1.
- [ ] [F] E19.d4 — Numerics and gate review — adversarial review of the scheme, the steadiness detector and the gate design. Tests: findings recorded. Needs: E19.d1 to E19.d3.

Gate δ ([F]): G1 code verification to 0.1 %; Richardson from 8 and 16 cells within 0.5 % of 56.908
(square) and 62.192 (aspect 0.5), with observed order 1.8 to 2.2; the plane slot reaches 96 after
Richardson; G3; mass closure; the diagnostic invariant; G10 byte identity at every width; the review
is closed. ED: synthesis 14 to 21; bottom-up 11.25 to 17; top-down 15 to 22. E19.d1 has no E18
analog, so the bottom-up figure reflects a different prior, not evidence.

### ε — Result member, canonical dump, self-golden, VTK, stamp and cancellation

- [ ] [O] E19.e1 — `PlateSimResult::flow` — adds `std::optional<PlateFlowField> flow` to `PlateSimResult` (`libs/core/include/cryo/types.hpp:1623`; E19-F1 row), post-assigned beside `result.channels` (`simulate.cpp:360`), present if and only if `cfd`. `PlateFlowField` (declared in E19.b1) holds `status` (Solved, Refused, NotConverged) and notes, f32 cell-centred `u`, `v`, `w`, `T_fluid` and gauge `p` (NaN off the fluid), and per-channel summaries (mass flow, `dpCore`, `dpCoreTotalPressure`, `dpPortsModelled`, gate Reynolds number, cells across, maximum speed, recirculation fraction, mass and energy residuals, iterations, status). Tests: presence-rule cases. Needs: gate δ.
- [ ] [O] E19.e2 — Canonical dump — `canonicalPlateResultJson` (`apps/cryostudio/plate_cli_json.cpp:172`) writes `flow` only when present: scalars, an FNV-1a-64 hash per array and an 8-point probe. Extend `canonicalSpResultJson` and `checkNoUncoveredMembers` (`libs/plate/tests/singlephase_golden_test.cpp:150`, `:176`). `plate_singlephase_golden_test` has no include path to `apps/cryostudio` (`libs/plate/CMakeLists.txt:308-310`), so either `checkNoUncoveredMembers` only fails on an unexpected `flow`, with the hashed dump left to `canonicalPlateResultJson`, or the item adds that include directory to the test target and lists the CMake change. Tests: the `plate_cli_json` key pins show `flow` absent on every other path; the sync-against-async canonical gate. Needs: E19.e1.
- [ ] [O] E19.e3 — Self-golden — a native-sp-cfd self-golden case for Diagnostic rung (i) only, on generated fixtures (TW-R02 at 0.5 mm), its own expected file, inputs under `native/tests/fixtures/`, never on golden plate-sp-waterblock, which is refused; minted on Linux aarch64, Windows confirmation listed for the owner; runs both batteries if its expected file is under `validation/`. Tests: the byte gate (D-E19-18). Needs: E19.e2.
- [ ] [O] E19.e4 — VTK, stamp, history, cancel — `uniformFieldVtk` (`apps/cryostudio/export_field_vtk.cpp:85-116`) appends `VECTORS velocity_m_per_s`, `SCALARS T_fluid_C` and `SCALARS p_gauge_Pa` after the solid block only when `flow` is present; update `docs/export-formats.md`; `;flow=` through the new `plateRuleStamp` parameter; `recordFromPlate` gains present-only scalars. Tests: the absent-case pin (`apps/cryostudio/tests/export_field_vtk_test.cpp:194`) unchanged; a present-case test; a run record carries no field; a cancelled run returns within one pseudo-step. Needs: E19.e1.
- [ ] [F] E19.e5 — Output review — adversarial review of the presence rules, hash coverage and the stamp. Tests: findings recorded. Needs: E19.e1 to E19.e4.

Gate ε ([F]): the Diagnostic rung (i) CFD golden is minted and byte-gated; G10: the dump-SHA matrix without `cfd` and
the VTK absent pin are unchanged; the stamp and `knownEngineVersions` tests are green; the review is
closed. ED: synthesis 8 to 12; bottom-up 6.25 to 9; top-down 8 to 12. The bottom-up pass is lower
because the Uniform VTK writer is 32 lines and `fnv1a64.hpp` already exists.

### ζ — On-screen section view, the opt-in control and the CFD-versus-1-D readout

- [ ] [O] E19.z1 — Field view — `PlateFieldSample` (`libs/app/include/cryo/app/plate_field_view.hpp:38`) gains optional velocity, fluid temperature and pressure for fluid cells, which today are `Void` (`:30`); speed colouring on fluid cells. Tests: field-view unit cases. Needs: gate ε.
- [ ] [O] E19.z2 — Streamlines — in-plane velocity streamlines with arrowheads, through a vector-field entry point refactored out of `apps/cryostudio/ui/platelab/streamlines.cpp`. Tests: `cryostudio::slice_streamlines_parity` unchanged; a deterministic synthetic-field test. Needs: E19.z1.
- [ ] [O] E19.z3 — Opt-in control — on the Channels card, a control that sets Off, Diagnostic or Coupled through E19.b2's mutator, shown only for single-phase plates on the Uniform grid, with the admission verdict beside it; every bold span in a `docs/user` guide must be a string literal in the app (`cryostudio::help_docs`), and a change to a label that a guide quotes updates the guide in the same commit. If the control changes a header whose banner marks it [F]-owned, such as `apps/cryostudio/ui/platelab/plate_panels.hpp`, it adds an E19-F1 row. Tests: panel-model cases; one pick is one undo step; `cryostudio::help_docs`. Needs: E19.b2, gate ε.
- [ ] [O] E19.z4 — Results readout — per channel: `dpCore` against the 1-D friction plus acceleration; leg flow fractions; gate Reynolds number and cells across; viscosity ratio, `Ra` against the onset value for heating from below (about 1,708, general practice) and `Ri`; flow status and notes; the label "shown, not validated" wherever no anchor exists. No solver knowledge in UI files. If the readout changes a header whose banner marks it [F]-owned, such as `apps/cryostudio/ui/results_view.hpp` or `apps/cryostudio/ui/platelab/plate_panels.hpp`, it adds an E19-F1 row. Tests: `cryostudio::help_docs`; panel-model cases. Needs: E19.z1; the viscosity-ratio, `Ra` and `Ri` fields are shown only when present, and are added with E19.h3 if η lands after ζ.
- [ ] [F] E19.z5 — UI review — adversarial review of what the readout claims, including the "shown, not validated" wording and that nothing reads as "more accurate" on straight bores. Tests: findings recorded. Needs: E19.z1 to E19.z4.

Gate ζ ([F]): the parity fixtures are unchanged, the app smoke test passes on a Diagnostic run of
the VC-1 geometry (the generated serpentine at 3 g/s and 100 W, set by parameter change), and the
review is closed. ED: synthesis 6 to 10; bottom-up 5.25 to 8.75; top-down 6 to 10. Two items in this
draft were priced by no pass: the opt-in control (E19.z3) and the `AppState` mutator in E19.b2
(`markUserEdit`, `markPlateInputChanged`). In all three passes the ζ items are the field view,
streamlines, readout and review, and the β persistence item has no mutator. The ζ and β ranges, and
every option total, exclude both; E19.a5 prices them.

### η — Rung (ii): one-way fluid energy (Diagnostic)

- [ ] [O] E19.h1 — Second table — `SinglePhaseCoupleArgs::cfdTable` up to the fluid ceiling, built in the single-phase run preparation only when `cfd` is present (`apps/cryostudio/solver_thread.cpp:505-522`); the transient preparation reaches the same code. E19-F1 row. Tests: the preparation bytes without `cfd` unchanged; a clamp refusal. Needs: gate δ.
- [ ] [O] E19.h2 — Energy solve — enthalpy-conservative fluid energy (BiCGStab) on the frozen field, with the accepted solid temperature as the wall condition; local h and wall-flux maps; the CFD duty against the 1-D duty in the flow notes. Adding rung (ii) to the Diagnostic `flow` member changes the bytes of the ε self-golden, so this item bumps `E19_SP_CFD_ENGINE_VERSION` (E19-F1 row) and regenerates that expected file in the same commit by delete and `--gen`, as E18 2D.8 did for `native-sp/plate-sp-waterblock.json`, under the D-E19-18 deviation if the owner accepts it. Tests: G2 (both stages) on the dedicated straight-bore fixtures of E19.d3, which needs a test-only H1-type boundary harness because the production wall condition is the solid temperature; G5 only where the grid resolves the anchor h; G8 energy MMS; one-way closure within `10^{-4} + 10^{-3}|Q|` W; the regenerated golden. Needs: E19.h1, D-E19-18.
- [ ] [O] E19.h3 — Info diagnostics — CFD_THERMAL_UNDERRESOLVED, CFD_VISCOSITY_FROZEN (Warning below 0.8), CFD_BUOYANCY_NEGLECTED, CFD_BULK_H_UNDEFINED. Tests: one ctest each. Needs: E19.h2.
- [ ] [F] E19.h4 — Energy review — adversarial review of conservation and the diagnostics. Tests: findings recorded. Needs: E19.h1 to E19.h3.

Gate η ([F]): G2 code verification to 0.5 %, and Richardson within 1 % of the exact 3.608 (square)
and 4.123 (aspect 0.5); the repo's fits give 3.610 and 4.126 (`singlePhase/duct.cpp:49-51`). G5
passes where the thermal ceiling allows. The diagnostic invariant still holds. The review is closed.
ED: synthesis 6 to 9; bottom-up 5.75 to 9.5; top-down 7 to 11 (both sizers price the test-only H1
harness; the top-down pass prices verification at 2 to 3.5 ED).

### θ — Rung (iii): Coupled mode, two-way CHT closure

- [ ] [O] E19.t1 — In-place seam — the split runs once with the seed duty (`singlePhase/couple.cpp:339-348`), then momentum, hoisted before the bootstrap (`:551`); the `cfd` branch in `evalG` replaces `runSplit`, `evaluateSinglePhaseHField` and `buildRobin` with the fluid-energy call, which reads the damped wall vector `*w` (`T_{in}` walls at the bootstrap `evalG(nullptr)`) and returns the exact-conductance `RobinFace` set (caps at `h = 0`); `sampleWall` and the Picard constants unchanged (D-E19-8). Tests: the path without `cfd` byte-identical; outer counts recorded. Needs: gate η.
- [ ] [O] E19.t2 — Projection and ledgers — Coupled mode sets `requireConvergence`, so the run is strict (`:149`) with the outer cap of 30 (`:336`); `cfdHeatClosed` in place of `waterHeatClosed` in the branch; the bin projection; `dP` per D-E19-10; `mixedExitEnthalpy` and duty; the post-polish tail sites (split warnings and pressure floor `:633-642`, boiling ceiling `:739-757`, `SP_PROPS_RANGE` `:784-792`, `totalDP` `:802`, audits `:813-819`) fed from the CFD field; a grid result on failure; `provenance.engineVersion` set to the E19 constant. Tests: G6 per channel, per bin and on the global ledger; a failure never falls through to the uniform-h path; a test reads `provenance.engineVersion`; `CFD_SPLIT_DP_SPREAD` fires above a 2 % spread. Needs: E19.t1, D-E19-10.
- [ ] [O] E19.t3 — Monolithic oracle — a test-only joint BiCGStab over solid and fluid energy, and the tightened G7 driver. Tests: G7 (a) and (b) on TW-R and on a low-conductivity plate. Needs: E19.t1.
- [ ] [O] E19.t4 — Coupled golden — a new Coupled case in the CFD self-golden, with its own expected file (TW-R02 and the VC-1 flow step). Tests: the byte gate; G4 on its dedicated straight fixture (`Nu_T` through the coupled path with a test solid of `k_s = 10^5` W/(m K), within 2 % of 2.976 after Richardson). Needs: E19.t2.
- [ ] [F] E19.t5 — Seam review — adversarial review of the seam, the ledgers and the failure posture. Tests: findings recorded. Needs: E19.t1 to E19.t4.

Gate θ ([F]): G4, G6 and G7 pass. Coupled runs on TW-R and VC-1 converge within the strict outer
cap of 30 (a run that does not refuses), or the contingency applies by owner decision. Reruns are byte-identical at every width. The review is
closed. ED: synthesis 15 to 22; bottom-up 10.25 to 16.5; top-down 15 to 23. The bottom-up pass marks
its lower figure as a gap, not a correction: E19.t1 and E19.t3 have no E18 analog, and the synthesis
re-pricing may carry seam failure-mode work it cannot price.

### ι — Energy-only reuse: FlowFieldCache, TEC, transient, solve-for (separable, D-E19-11)

- [ ] [O] E19.i1 — FlowFieldCache — modelled on `ThinFeatureMeasurementCache` (`libs/plate/include/cryo/plate/thin_features.hpp:163-210`): an exact-byte key over fluid cells, port faces, `\Delta x`, per-bore mass flow, reference density and viscosity, solver controls, schema and engine version; a test-only disable switch; never stores a cancelled or non-converged solve; translation-identical bores share one solve. Tests: cache on equals cache off (memcmp); hit and miss counts. Needs: gate θ.
- [ ] [O] E19.i2 — Injection points — a trailing `simulatePlate` parameter (`libs/plate/include/cryo/plate/simulate.hpp:57-65`); a trailing defaulted `SinglePhaseCoupleArgs` member (E19-F1 row); the solve-for controller (the `ownThinFeatures` precedent, `simulate.cpp:640-644`); the transient context beside `ctx.waterArgs` (`transient.cpp:306-333`) and the scrub re-march (`remarchFieldAtStep`, `transient.cpp:1093-1097`); the `SolverThread` plate-auto mailbox (not yet read). Tests: a transient of N steps runs one momentum solve; solve-for probes run one; the eight-bore parallel plate runs one. Needs: E19.i1.
- [ ] [O] E19.i3 — Lift refusals — in Coupled mode only, lift the refusals for TEC (TecFold unchanged on the solid side, `singlePhase/couple.cpp:494-507`), transient (energy per backward-Euler step through `solveWaterStep`, `libs/plate/src/transient_step.cpp:60-99`) and solve-for. Tests: TEC `matchesDepositedHeat`; the per-step transient ledger; the long-time limit equals the steady run; the scrub is byte-equal; a Coupled run with a TEC reads `provenance.engineVersion` as `E19_SP_CFD_ENGINE_VERSION` (set after the TEC overwrite at `singlePhase/couple.cpp:830-837`) and `tecEngineVersion` as `E7_TEC_ENGINE_VERSION`. Needs: E19.i2.
- [ ] [F] E19.i4 — Reuse review — adversarial review of key completeness and stale-cache risk. Tests: a forced key mismatch re-solves. Needs: E19.i1 to E19.i3.

Gate ι ([F]): G10: a cache hit gives the same bytes as a miss at every site; the TEC, transient and
solve-for ctests pass with `cfd`; the review is closed. ED: synthesis 12 to 18; bottom-up 7.75 to
12; top-down 11 to 17. The bottom-up pass rests on four of the five injection sites read (each
passes an argument member or owns a cache); the plate-auto mailbox was not read.

### κ — Value case, grid study, documents and close-out

- [ ] [O] E19.k1 — VC-1 example and TW-R runs — `native/examples/serpentine-laminar-cfd.cryostud.json` with a headless e2e; the 2, 3 and 4 g/s flow steps; TW-R01 to TW-R03 predicted CSVs; a line in `scripts/native/release.ps1` that copies the new example into the package beside `water-cooled-tec.cryostud.json` (`:156`); a `docs/user` page for the example, checked by `cryostudio::help_docs`. Tests: the headless e2e; every flow step admitted or refused as recorded; `cryostudio::help_docs`. Needs: gate θ, D-E19-14.
- [ ] [O] E19.k2 — Grid study and report — G9 at 1/2, 1/3 and 1/4 mm with per-design cap overrides (1/4 mm needs both the total and the solid override; an evidence run), and an additive report under `validation/reports/` covering the turn-loss share, the recirculation length, per-pass h at 1/3 mm and finer, and CFD against the 1-D model (reported, not gated). Runs both batteries. Tests: G9 observed order 1.5 to 2.5; `GCI_{fine}(\Delta P) \leq 5\,\%`. Needs: E19.k1.
- [ ] [S] E19.k3 — Documents — a close-out PLAN-v2 amendment; proposed SCOPE-STATUS text; a note on resolved against 1-D results in `docs/design/sp-duct-model.md`; user-guide labels; release notes; status rows with command evidence; the Not-verified list; any CLAUDE.md line E19 adds is made identically in AGENTS.md (the two files are byte-identical below the header line, AGENTS.md:12). Tests: `cryostudio::help_docs`. Needs: E19.k2.
- [ ] [F] E19.k4 — Phase-wide adversarial review — the determinism matrix, refusal coverage, ledger closure, absent-path identity and the value-case claims. Tests: every finding fixed or recorded. Needs: E19.k1 to E19.k3.

Gate κ ([F]): VC-1 is published with the G9 grid-convergence index, the closure results and the
cross-model difference, labelled "shown, not validated". The owner accepts or rejects the value
case. The phase-wide review is closed. ED: synthesis 6 to 9; bottom-up 7 to 11.5; top-down 7 to 11.
Both sizers price higher: the 1/4 mm serpentine is 3,072,000 total cells, over the 2.5 million cap,
with about 588,000 fluid cells (587,776, derived), and the 5 % GCI gate on turn flow carries retry
risk. The bottom-up
pass judges the Poisson contingency likely for the 1/4 mm level and suggests limiting G9 to 1/2 and
1/3 mm, which would break the three-level rule of G9. The owner kept the 1/4 mm level on
2026-12-08, with the default caps raised by a separate change before E19 (the PLAN-v2 amendment of
that date); until that change lands, 1/4 mm needs both cap overrides.

## Validation track

There is no external data. V1 to V7 of the E18 validation track have not started, the ANSYS twin
sheet has not been sent, and the bench harness (`PASS_BAND`) lives in the frozen `src/`. Every E19
gate is therefore analytical, a closure check or a self-consistency check. Agreement between the
resolved field and the 1-D model, or between the resolved field and a twin, never closes roadmap
gate 2 (PLAN-E18-kickoff.md, "Gate 2").

The G1 and G2 code-verification bands are backed by scratch calculations of the discrete scheme.
The G3, G4 and G9 thresholds are proposals that gate α would re-baseline from measurements. Raw
single-level thresholds (for example "`f\,Re` within 1 % at 16 cells") are not proposed: a correct
walls-on-faces MAC scheme misses them by construction (-1.47 % at 16 cells for the square).

**Analytical anchors and gates.**

- **G1, developed laminar friction**, two stages. Code verification: the 3-D developed axial
  gradient equals the 2-D discrete Poiseuille value on the same cross-section grid to 0.1 %.
  Solution verification: observed order 1.8 to 2.2 over 8, 12 and 16 cells, and Richardson from 8
  and 16 cells within 0.5 % of the exact Shah-London `f\,Re_D`, 56.908 (square) and 62.192 (aspect
  0.5); the repo's fits give 56.918 and 62.229 (`singlePhase/duct.cpp:46-48`). In the scratch
  calculation the plane slot reaches 96 after Richardson (single levels give -3.03 %, -1.37 % and
  -0.78 % at 8, 12 and 16 cells).
- **G2, developed `Nu_{H1}`**, the same two stages on the dedicated straight-bore fixtures of
  E19.d3: 0.5 % to the 2-D discrete value, and Richardson
  within 1 % of the exact 3.608 (square) and 4.123 (aspect 0.5), which are external values that the
  repo quotes only in a test comment (`duct_test.cpp:23`); the repo's fits give 3.610 and 4.126
  (`singlePhase/duct.cpp:49-51`). Needs a test-only H1-type boundary harness.
- **G3, developing flow from a plug inlet**: the downstream gradient reaches G1, and the square-duct
  incremental pressure defect is within 15 % of the Shah-London value (external, not verified). The
  repo's developing-friction correlation would be reported only. The circular-tube values in
  `libs/plate/tests/duct_test.cpp:184-185` (Shah's 38.55 and 21.7) are not to be used for a
  rectangular duct.
- **G4, `Nu_T` through the full coupled path** (test solid `k_s = 10^5` W/(m K)): within 2 % of the
  exact 2.976 after Richardson (external; the repo fit is 2.979, `singlePhase/duct.cpp:52-54`). Run
  on a dedicated straight fixture whose measured section lies at `x^* \geq 0.1` with `Pe \geq 100`,
  so the section is thermally developed and axial conduction is small; not on TW-R02 or VC-1, whose
  bores and passes are still thermally developing at their exits (G5; the value case).
- **G5, thermal entry**: against `kRectEntry` (`duct_test.cpp:299-308`; H1, `x^*` from 0.005 to 0.1,
  10 %), and against the Lévêque asymptote `ductLevequeNu` (`singlePhase/duct.cpp:257`) below
  `x^* = 0.005`, where the parallel-plate and golden channel exits lie (`x^* \approx 0.0041` and
  `0.0021`, derived). Run only on grids where `\frac{2k_f}{\Delta x}` is at least three times the
  anchor h. `kRectEntry` comes from an independent finite-volume solution described at
  `duct_test.cpp:17-24`; that solver's source is not in the repo.
- **G6, conservation**: per-bore mass closure within `10^{-10}` of the mass flow; the maximum
  normalized cell divergence `\max_P \frac{|\sum_f \dot m_f|}{\dot m_b}` at most `10^{-9}`, with
  `\dot m_f` the face mass flows of cell P and `\dot m_b` the bore mass flow; per-channel energy within `10^{-4} + 10^{-3}|Q|` W (the
  `waterHeatClosed` shape, `singlePhase/couple.cpp:88-107`); the per-bin identity; the strict global
  ledger at `10^{-3}` W plus 1 % (`singlePhase/couple.cpp:716-736`).
- **G7, partitioned against the monolithic oracle**, on TW-R and on a low-conductivity plate, in two
  parts. (a) A test-only tightened driver (outer tolerance `10^{-9}` K, inner solves at `10^{-12}`,
  no outer cap of 30) lands within `10^{-6}` K of the oracle, which checks that the fixed point is
  the monolithic solution. (b) The production run, with `W_TOL_K` 0.05 K and the cap of 30, lands
  within `W_{TOL}\frac{\lambda}{1-\lambda}` of the oracle, using the contraction factor `\lambda`
  measured in E19.a3 (about 0.01 to 0.2 K for `\lambda` from 0.20 to 0.81, derived).
- **G8, manufactured solutions** for the momentum and energy operators, with the observed orders of
  E19.g2 and E19.d1.
- **G9, grid convergence** per the E16 protocol: at least three levels with the same topology. Walls
  align at 1/2, 1/3 and 1/4 mm on the generated plates. Observed order 1.5 to 2.5 and
  `GCI_{fine}(\Delta P) \leq 5\,\%` on VC-1.
- **G10, determinism and presence**: byte identity at 1, 8, 16, 32 and 64 threads and on rerun; the
  dump-SHA matrix without `cfd`; the diagnostic invariant; cache on equals cache off; sync equals
  async; translation-identical bores bit-identical; mirror-image bore pairs within `10^{-12}`
  relative (a mirror reverses the summation order, so bit identity is not claimed).

**Reported, not gated.** The resolved field against the reporting-only 1-D marches of D-E19-10
(frozen `T_{in}` and bulk properties) on TW-R and VC-1 (pressure drop,
`T_{max}`, `R_{jc}`, axial h, `Tf`, `qpp` and `P` per bin through `channelId` and `sBin`). The mixed
exit temperature is a conservation check only: it agrees with any closure to solver tolerance, so it
would never be presented as model validation. Lid-driven cavity centrelines against published
numbers (optional). TW-R against the twin when it returns, which needs lagged `\mu(T)` or the
constant-property twin run (D-E19-17). A native comparator for profiles is a follow-on (R-L2).

**Not validated by E19.** Turn losses, recirculation length, post-turn and peripheral h (no
analytical anchor); anything turbulent or transitional (refused); the effect of
temperature-dependent viscosity (frozen) and of buoyancy (excluded); port and plenum losses (still
the modelled still-plenum K at `\pm 50\,\%`); the open-mouth port rule for imported CAD (no fixture); the
absolute accuracy of any result against hardware.

**"Shown, not validated".** Every number that rests on no analytical anchor would carry this label
wherever it appears: the results readout (E19.z4), the VC-1 example's description, the κ report
under `validation/reports/`, release notes and the close-out amendment. Grid convergence and exact
closure verify the discrete solution; they do not validate the physics.

**Relation to the E18 validation track.** E19 would add predicted CSVs for TW-R01 to TW-R03 (E19.k1)
and asks for the twin-sheet additions in D-E19-17. It would not change V1 to V7, the gate-2 pass
bands or the bench pack.

## E19-F1 — contract header changes

[F] owns `libs/core/include/cryo/types.hpp` and `libs/app/include/cryo/app/app_state.hpp` (each
banner says "[F]-ONLY CONTRACT FILE", `types.hpp:4`, `app_state.hpp:6`) and `singlePhase/couple.hpp`
(its own banner already marks it [F], `singlePhase/couple.hpp:2`). As in E18 ruling 16
(PLAN-E18-kickoff.md:335), any header whose own banner marks it [F]-owned also counts, for example
`apps/cryostudio/ui/platelab/plate_panels.hpp` and `apps/cryostudio/ui/results_view.hpp`
(`results_view.hpp:2`).
A work item that changes one of them keeps its implementing tier. In the same pull request it appends
one row to the table below with its header diff; [F] reviews that diff and fills in the Reviewed
column. Rows are append-only, as in the E18-F1 table (PLAN-E18-kickoff.md:515-547).

The items expect these rows: E19.b1 (`types.hpp`: `ChannelCfdSpec`, the trailing
`ChannelFlowSpec::cfd`, `PlateFlowField` and `E19_SP_CFD_ENGINE_VERSION`); E19.b2 (`app_state.hpp`:
the trailing `PlateChannelsUI::cfd` and the `AppState` mutator); E19.d2 (`singlePhase/couple.hpp`:
the trailing `SinglePhaseCoupleOutcome::flow`); E19.e1 (`types.hpp`: `PlateSimResult::flow`); E19.h1
(`singlePhase/couple.hpp`: `SinglePhaseCoupleArgs::cfdTable`); E19.i2 (`singlePhase/couple.hpp`: a
trailing defaulted `SinglePhaseCoupleArgs` member); every bump of the E19 constant (E19.h2 and
later); and E19.z3 or E19.z4 if the control or the readout changes an [F]-owned UI header.
`libs/plate/include/cryo/plate/simulate.hpp`, which E19.i2 extends, carries no [F] mark and needs no
row.

| Item | Header | Declarations added or changed | Reviewed |
| --- | --- | --- | --- |

No rows yet: nothing in E19 is built.

## Risks

- **Regime coverage.** Every shipped default except the generated parallel plate is refused at its
  shipped flow, so users meet refusals before results. Mitigation (proposed): the refusal would name
  the admissible flow, and one laminar serpentine example would ship (E19.k1).
- **Steadiness in sharp turns.** Steadiness in 180-degree turns below a Reynolds number of 2,000 is
  unmeasured, so a flow step may refuse with CFD_UNSTEADY_SUSPECTED. Mitigation: the lowest flow
  step first, and α's steadiness map.
- **Poisson cost.** About 2,000 cold Jacobi-PCG iterations per solve on the serpentine path
  (derived) make the parallel plate's 1 to 47 s band optimistic for the serpentine (about 77 to
  383 s, derived). Contingency decided at gate α (option 1: synthesis +6 to 10, bottom-up +4 to 7;
  option 2: synthesis +8 to 12, bottom-up +7 to 11; top-down: expected cost inside γ).
- **Seam convergence.** The partitioned scheme contracts monotonically in a 2-D toy but slows at
  fine `\Delta x` and low flow, and nesting would slow it further; the strict outer cap of 30 may
  bind (a Coupled run that reaches it refuses). Contingency: a production monolithic energy solve.
- **Accuracy claims.** At 8 cells the resolved field would be less accurate than the repo's 1-D fits
  on straight bores (`f\,Re` -5.5 %, `Nu_{H1}` +5.0 %, scratch calculation), though inside the 1-D
  uncertainty bands. Presenting it as "more accurate" there would mislead.
- **Thermal ceiling.** At 0.5 mm any face h is bounded by the face conductance, about 2,440
  `\mathrm{W/(m^2\,K)}`, and a claim needs a margin of three, so only h up to about 813
  `\mathrm{W/(m^2\,K)}` is resolved; post-turn and peripheral h would be under-resolved. Those
  claims need 1/3 mm (about 1.05 million solid cells, a cap override) or finer.
- **Frozen viscosity.** Water viscosity roughly halves from 300 to 345 K (external), giving local
  friction and Nusselt errors of order 10 to 30 % near hot walls; the twin's heated runs use
  temperature-dependent properties.
- **Validation vacuum.** No twin data, no bench, V1 to V7 not started. Turn results would stay
  "shown, not validated", and gate 2 stays open.
- **Cross-platform bytes.** New goldens would be minted on Linux aarch64, and Windows may split
  (D-E19-18).
- **Determinism.** New BiCGStab reductions would inherit the undiagnosed 32- and 64-thread
  repeatability caveat.
- **Cache correctness (ι).** An incomplete key or a cached cancelled solve would break
  hit-equals-miss and the sync-against-async gate.
- **NaN in `ChannelResult.h`.** Where the bulk-referenced h is undefined it would be NaN, which may
  break consumers that assume a finite h. E19.b4 would audit them.
- **Pressure-drop semantics.** A hybrid of resolved core and modelled K may be read as fully
  resolved. Mitigation (proposed, D-E19-10): publish `dpCore` and `dpPortsModelled`
  separately.
- **Buoyancy.** It would be diagnosed only. `Ri` rises 25 to 100 times in the admitted low-flow
  band, with `Ra` about `3 \times 10^4` to `7 \times 10^4`.
- **Absent-path bytes.** The proposed in-place branch would touch `singlePhase/couple.cpp` and
  `simulate.cpp`, so any change not gated on `cfd` would move every single-phase golden. E19.b5 and
  every gate would re-run the dump-SHA matrix.
- **Validation directory.** A new case under `validation/golden/cases/` would break the frozen web
  count; E19 as proposed adds none (see [Execution
  environment](#execution-environment-and-gates-of-record)).
- **Naming.** Golden plate-sp-waterblock (five 5 x 4 mm bores at 1 mm, laminar, refused for
  resolution) is not the waterblock preset (one bore at 0.25 mm, turbulent at 0.02 kg/s). This draft
  names them this way, and every later E19 document and message should.

## Outstanding for the owner

Ruled on 2026-12-08 and recorded in the adoption amendment in PLAN-v2.md:

- E19 adopted (D-E19-2), and α authorised as a spike that merges nothing.
- D-E19-1: R-L1, with the transitional and turbulent refusals temporary.
- D-E19-4, D-E19-5, D-E19-10, D-E19-11 (ι included), D-E19-12, D-E19-14 (provisionally),
  D-E19-15, D-E19-17 and D-E19-18 with its deviation, each as its Status line gives it.
- D-E19-6 to D-E19-9 and D-E19-13 as proposed, with the D-E19-9 deviation (the inlet and outlet
  cap faces adiabatic).
- A fluid-cell admission cap (D-E19-19). A memory budget of up to 24 GB for the default voxel caps,
  a ceiling that the D-E19-16 envelope sits under.
- G9 keeps its 1/4 mm level. The default voxel caps rise to 5,000,000 solid and 10,000,000 total
  cells, in a separate change before E19 (its own PLAN-v2 amendment of the same date).
- The control label "Resolved flow", the saved mode values Off, Diagnostic and Coupled, the undo
  step label "Edit resolved flow", and the four code names first proposed.
- The records reconciled on adoption: README.md:46, SCOPE-STATUS.md and PLAN-v2.md.

Still open:

- At gate α: the D-E19-3 thresholds (Reynolds number 2,000 at the gate temperature; refuse below 8
  cells, warn below 12), the D-E19-16 envelope (run time and memory), the value of the fluid-cell
  cap and the name CFD_FLUID_CELLS_EXCEEDED (D-E19-19), the published VC-1 flow step (D-E19-14),
  and each contingency (monolithic seam, Poisson coarse correction or multigrid).
- At gate θ, whether the monolithic seam contingency applies (a Coupled run on TW-R or VC-1 that
  does not converge within 30 outer iterations). For κ's 1/4 mm grid level, whether to re-open the
  Poisson contingency.
- The D-E19-17 additions are ruled but not yet made in the live twin sheet, which is outside this
  repository.
- Confirm on the Windows build every byte pin first minted on Linux aarch64 (D-E19-18); do not
  re-mint on Windows. If a platform splits, choose between a per-platform pin and the tolerance
  tier; the same choice is already pending for three existing pins outside E19.
- Two suggestions made at adoption that were not part of any decision and are not ruled: whether
  the screen avoids the bare word "Coupled", which the app already uses for cycle coupling (for
  example by adding "(laminar)" to the control label), before ζ; and whether ε and ζ share one
  adversarial review instead of one each, which no sizing pass priced.
- At gate κ, accept or reject the value case. Suggested at adoption, not ruled: a rejection means
  the example and its claims do not ship and the opt-in solver stays.
- Later, on κ's evidence, whether to open R-T1, the SST estimate tier, as a separate phase. Weigh
  it against a cheaper 1-D turn-loss coefficient (not priced) and a turbulent twin run first.
- When δ lands a Diagnostic flow field, reconcile reference-case-ansys-twin.md:37.

## Not verified

- Nothing in E19 has been built or run. Every cost and time figure is an estimate from measured
  conduction rates and general CFD practice, not repo evidence.
- The native ctest baseline at `b4f1046` on the build machine was not run for this draft. E18's
  baseline (242 of 243 at `195252e`) is not carried over.
- The Poisson iteration counts (about 284, 2,006, 3,048 and 4,089), the seam contraction factors, the
  accuracy table at 8, 12 and 16 cells, the plane-slot errors and the lattice Boltzmann stability
  margins come from uncommitted 2-D or straight-path scratch calculations, not from the 3-D code.
- The gate-temperature Reynolds numbers and the admissible maximum flows use an external water
  viscosity fit anchored to `8.54 \times 10^{-4}` Pa s at 300 K (reference-case-ansys-twin.md:44).
  `k_f` 0.61 W/(m K), `c_p` 4,180 J/(kg K) and `\beta` are also external.
- The waterblock preset's laminar peak (about 448 K at 6 g/s and 200 W) and boiling onset above
  roughly 125 W are derived, not run. The VC-1 wall-temperature margin at 100 W is not verified.
- Turn-loss magnitudes (a loss coefficient of about 1.5 to 2 per 180-degree turn) are external
  estimates; measuring them is the value of VC-1.
- The exact Shah-London values (56.908, 62.192, 3.608, 4.123, 2.976) and the square-duct
  incremental pressure defect are external; the repo holds fits (`singlePhase/duct.cpp:46-54`) and
  quotes 3.608 and 4.123 in a test comment (`duct_test.cpp:23`).
- The solver behind `kRectEntry` is described (`duct_test.cpp:17-24`) but its source is not in the
  repo, so its values were not reproduced for this draft.
- The open-mouth port rule for imported CAD has no fixture.
- Whether the brine viscosity puts the E15 secondary-loop fixtures in the transitional band is
  unresolved; no brine viscosity is pinned in the repo.
- Whether every `ChannelResult` consumer, including the channel table and pressure-drop split row
  that E18 step 2D.7 added to the results panel, tolerates a NaN h has not been audited.
- Whether the new byte pins reproduce on the Windows build is unknown.
- The "no full CFD" lines were found by a search of `docs/*.md`, `docs/specs/plan/*.md` and
  README.md for "CFD"; other documents were not searched.
- Persistence sites named without a line number (design load, `effectiveChannelSpec`, the
  `ChannelsUIView` parse) were taken from the design proposals and not re-read; the `SolverThread`
  plate-auto mailbox that E19.i2 names was not read.
- The 2.8 % cap-face share, the 70 % port share of the E15 plate drop and the cell counts per grid
  level are arithmetic on read geometry, not run.
- The figures this revision adds are arithmetic or scratch computation on read inputs, not runs:
  the 1/4 mm serpentine fluid-cell count (587,776), the gate Reynolds numbers (2,250 at 400 W and
  1,678 at 200 W for 4 g/s), the admissible maxima (5.13, 5.54 and 3.02 g/s), the viscosity ratios,
  the bulk-mean viscosity excess (6.6 to 13.3 %), the memory figures and the G7 band (about 0.01 to
  0.2 K).
- Line citations were checked at `b4f1046` where this draft or its reviews re-read the code; the
  sites named in the items above were not re-read, and a citation not re-read in review may have
  drifted.

## Appendix: PLAN-v2 adoption amendment

Applied on 2026-12-08. The text of record is the amendment "2026-12-08 — E19 adopted: resolved
single-phase laminar coolant flow (F2-SP)" in [PLAN-v2.md](PLAN-v2.md). It is the text drafted
here, with the owner's rulings in place of the bracketed notes. The drafted text, with its
bracketed notes, is in this file at `7a3bb1a`. The SCOPE-STATUS line drafted here was applied the
same day under "Current roadmap state" in [SCOPE-STATUS.md](SCOPE-STATUS.md).
