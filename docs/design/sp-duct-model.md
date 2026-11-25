# Single-phase duct model (native engine `e7-sp-native-1.1.0`)

Spec: [2D · Corrected coolant pressure drop and laminar heat transfer](../specs/2D-corrected-coolant-pressure-drop-and-laminar-heat-transfer.md).
Decision: D-E18-6 in the [E18 kickoff](../PLAN-E18-kickoff.md), recorded in the dated
amendment of 2026-11-24 in [PLAN-v2.md](../PLAN-v2.md), and the corrections of [F] ruling 44 in
that kickoff (step 2D.8, engine `e7-sp-native-1.1.0`). Evidence: steps 2D.1 to 2D.8 in
[e18-plate-authoring-status.md](e18-plate-authoring-status.md).

This note records the model the native single-phase channel march uses since E18 2D: what it
computes, where each formula comes from, how far it can be trusted, and where the code lives. It
replaces, in the native engine only, the fully developed laminar `Nu = 4.36` of D-E7-8 and the
round-pipe friction of `singlePhaseDP`. The web engine keeps both (`e7-sp-0.3.0`), so one design
gives different single-phase h and pressure drop in the two apps, by policy (D-E18-8).

## Scope

- Native engine, Uniform and Adaptive. Single-phase liquid channels only: the two-phase,
  supercritical and refrigerant-line paths keep `singlePhaseNu` and `singlePhaseDP` unchanged.
- One duct shape per channel, taken from one leg (2D.8). Per-bin area and `D_h` stay as the
  geodesic or Adaptive binning gives them. On Uniform every bin runs at the channel flux
  `G_c = \dot{m}/A_c` (2D.8); Adaptive keeps the per-bin flux of its CAD sections.
- Not modelled (follow-up 2D-B): turn, header, contraction and expansion losses. The pressure drop
  of a serpentine or manifold plate is therefore a lower bound (D-E18-5). Also out of scope: equal
  flow split inside one connected cavity, user loss coefficients, wall roughness input and
  calibration multipliers (2D question 5 stays with the owner), a Sieder-Tate viscosity correction,
  a simultaneously developing Pr term and a turbulent entrance.
- No design-file key. One new warning code, native only: `SP_PARALLEL_LEGS` (Info, 2D.8). The
  result gains two optional fields: `ChannelResult::dPParts` and
  `ResultProvenance::channelsEngineVersion`.

## Code

| Piece | File |
| --- | --- |
| Duct shape, section between the ports and leg count (`ductSectionFromVoxels`, `ductShapeFromSection`), friction, port loss, Nusselt correlations, uncertainty constants, tooltip text | `native/libs/plate/include/cryo/plate/channels/singlePhase/duct.hpp`, `src/channels/singlePhase/duct.cpp` |
| Momentum march (friction, ports, acceleration, the pressure floor; `channelFlux`) | `src/channels/singlePhase/march.cpp` |
| h field (bin-mean laminar entrance value, transition; `channelG`; the developed h of the inlet port region's walls, `inletPortFace` and `singlePhaseDuctNuDeveloped`) | `src/channels/singlePhase/hField.cpp`, `duct.cpp` |
| Uniform orchestrator (section between the ports, legs, `SP_PARALLEL_LEGS`, channel flux, `dPParts`) | `src/channels/singlePhase/couple.cpp` |
| Adaptive orchestrator (`A_c = V/L`, one leg, per-bin flux, `dPParts`, `channelsEngineVersion`) | `src/adaptive_channels.cpp` |
| `SP_PARALLEL_LEGS` factory and registration | `src/channels/singlePhase/warnings.cpp`, `native/libs/core/src/warnings_registry.cpp` |
| Result fields and version | `native/libs/core/include/cryo/types.hpp` (`ChannelDpParts`, `E7_SP_ENGINE_VERSION`) |
| Panel chip, tooltip, split row, channel-table units | `native/apps/cryostudio/ui/platelab/results_panel_model.cpp` |
| `plate_summary` split rows | `native/apps/cryostudio/export_tables.cpp` |

## Duct shape

Each orchestrator builds one `DuctShape {areaC, gamma, alpha, fReD, nuH1, nuT, legs}` per channel
with `ductShapeFromSection(bins, extraLength, section)`:

- Section between the ports (Uniform, 2D.8). Every inlet-port cell is a geodesic seed at
  `s = 0`, so a port box `k` layers deep puts `k` layers into bin 0 and shortens `L`; spec 2D's
  `A_c = \frac{V}{L + \Delta x}` then grew with the depth of the port box. Now a station is the
  channel's cells that are not in a port region and share one value of
  `\mathrm{round}(s/\Delta x)`; its area is its cell count times `\Delta x^2`, and
  `A_c = \mathrm{median}_{stations}(A_{station})`. On an axis-aligned straight run every column
  of cells puts exactly one cell into each station, so a station's area is the exact cross-section
  whatever the offset of `s`, including the oblique fronts a turn leaves. The per-bin areas are not
  used: where `\Delta s \neq \Delta x` the bins hold alternately two and three layers. A channel
  with fewer than three stations keeps `A_c = \frac{V}{L + \Delta x}`.
- Section on Adaptive: `A_c = \frac{V}{L}`. `L` is the CAD length between the two port mouths,
  which the ports must cover in full, and no port cell is a seed, so the depth of a port box cannot
  move it; `V/L` is the mean CAD section.
- Legs (2D.8). `N` is the lower median, over the same stations, of the number of connected parts
  of a station with 26-neighbour connectivity (a one-voxel shell of the chamfer distance is
  connected through edges and corners; two bores with a fin of one voxel or more between them are
  not). A headered manifold of four bores reads `N = 4`, a wide slot `N = 1`. When `N > 1` the
  channel carries `SP_PARALLEL_LEGS` (Info): the legs are taken as `N` equal ducts with an equal
  flow split, and header losses are not modelled. Adaptive has `N = 1`: its CAD section check
  refuses a channel with more than one section contour anywhere along it, so a manifold is refused
  there (`E16_ADAPTIVE_UNAVAILABLE`), never run at a flat-duct shape. The resolution check
  (`CHANNEL_RESOLUTION_LOW`) judges one leg: it divides the binned area by `N`.
- Diameter: `D_{h,c} = \mathrm{median}_j(D_{h,j})`, one leg's diameter (the binned `D_h` is a
  ratio of two counts, so it does not carry the number of legs or layers).
- Shape factor, one leg's: `\gamma = \frac{A_c / N}{D_{h,c}^2}`. A rectangle of aspect ratio `\alpha \leq 1` has
  `\frac{A}{D_h^2} = \frac{(1+\alpha)^2}{4\alpha}`, so for `\gamma \geq 1`,
  `\alpha = 2\gamma - 1 - 2\sqrt{\gamma^2 - \gamma} = \frac{1}{2\gamma - 1 + 2\sqrt{\gamma^2 - \gamma}}`
  (the second form is evaluated, free of cancellation). A circle has `\gamma = \pi/4`. For
  `\gamma < 1` no rectangle exists, and each value is interpolated between the square and the
  circle: `t = \min\left(1, \frac{1 - \gamma}{1 - \pi/4}\right)`, `v = (1 - t)\,v_{square} + t\,v_{circle}`.
  Below `\pi/4` the circle values hold.
- A branched channel (the geodesic's volume heuristic or an unreachable outlet) takes the square's
  values with its measured `A_c`, because leg counting fragments on the branched fixture; its Info
  warning stays, and it raises no `SP_PARALLEL_LEGS`.
- Empty or doubled bins never enter the shape, a loss coefficient or (on Uniform) a flux.

Check values (all reproduced in `plate::duct` and `plate::singlephase_unit`): the straight 5 x 4 mm
fixture gives `A_c = 20` mm², `D_{h,c} = 4.444` mm, `\gamma = 1.0125` and `\alpha = 0.8` to
`10^{-9}`; the serpentine 1 mm square fixture gives the square's `fRe_D = 56.918` and
`Nu_{H1} = 3.610` through the section (58.01 and 3.713 through spec 2D's `V/(L + \Delta x)`). A
4 x 4 mm bore gives `A_c = 16` mm² and `\alpha = 1` with port regions 1, 2, 3 and 5 layers deep;
the reviewers' headered manifold of four such bores gives `A_c = 64` mm², `N = 4` and
`\alpha = 1`; slots of 20 x 2 and 20 x 1 mm give `N = 1` and `\alpha` 0.1 and 0.05. The generated
serpentine (4 x 4 mm at 0.5 mm) reads `A_c = 16.000` mm² but `\alpha = 0.837`: the median binned
`D_h` is 3.984 mm, 0.4 % low, because after a turn the chamfer front is oblique and a bin holds
unequal layer counts in different columns, and `\alpha` has an infinite slope at `\gamma = 1`. Its
`fRe_D` (57.31) and `Nu_{H1}` (3.646) are within 0.7 % and 1.0 % of the square's.

## Fully developed laminar values

Shah and London (1978) rectangular-duct fits, `\alpha \in [0, 1]`:

- `fRe_D = 96\,(1 - 1.3553\alpha + 1.9467\alpha^2 - 1.7012\alpha^3 + 0.9564\alpha^4 - 0.2537\alpha^5)`, circle 64.
- `Nu_{H1} = 8.235\,(1 - 2.0421\alpha + 3.0853\alpha^2 - 2.4765\alpha^3 + 1.0578\alpha^4 - 0.1861\alpha^5)`, circle 4.364.
- `Nu_{T} = 7.541\,(1 - 2.610\alpha + 4.970\alpha^2 - 5.119\alpha^3 + 2.702\alpha^4 - 0.548\alpha^5)`, circle 3.657.

Check values: `fRe_D` 56.918, 62.229, 96 and 84.704 at `\alpha` = 1, 0.5, 0 and 0.1; `Nu_{H1}` /
`Nu_T` 3.610 / 2.979 at the square and 4.126 / 3.389 at `\alpha = 0.5`. Against the tabulated
exact values every point is within 0.09 % (Nusselt) and 0.06 % (friction).

The H1 value (axially uniform heat input, peripherally uniform wall temperature) is the point
value, because metal walls even out the temperature around the perimeter (2D question 4, D-E18-6).
`Nu_T / Nu_{H1} = 0.825` on the square is the stated lower bound of h. The h stays independent of
the wall temperature, so the outer conjugate loop is unchanged.

## Momentum

The march (`marchSinglePhaseChannel`) charges three parts and reports each:
`SinglePhaseMarchResult::dpFriction`, `dpPorts` and `dpAccel`.

1. Apparent friction between the bin edges `x_a = j\,\Delta s` and `x_b = (j + 1)\,\Delta s`, with
   the current bin's Re, `D_h`, G and local density. On Uniform G is the channel flux `G_c` in
   every bin (2D.8, `SinglePhaseMarchInput::channelFlux`); on Adaptive it is `\dot{m}/A_j`. Laminar-equivalent Reynolds number (Jones
   1976): `Re^{*} = Re\,\frac{64}{fRe_D}`, `f_{fd} = f_{Churchill}\left(Re^{*}, \frac{1.5 \times 10^{-6}\ \mathrm{m}}{D_h}\right)`,
   which equals `fRe_D / Re` in laminar flow. Apparent friction product (Muzychka and Yovanovich
   2009, Fanning 3.44 written in Darcy form, `n = 2`):
   `F(x) = x\,f_{app} = \sqrt{13.76^2\,w^2\,\frac{x\,D_h}{Re} + (f_{fd}\,x)^2}`, with `w = 1` for
   `Re \leq 2300`, 0 for `Re \geq 4000` and linear between. The bin's drop is
   `\Delta p_f = (F(x_b) - F(x_a))\,\frac{G^2}{2\rho D_h}`.
2. Port losses, assuming a plenum at each port (Crane TP-410: sharp entrance 0.5, exit 1.0),
   referenced to the channel flux `G_c = \dot{m}/A_c`:
   `\Delta p_{ports} = 0.5\,\frac{G_c^2}{2\rho_{in}} + 1.0\,\frac{G_c^2}{2\rho_{out}}`. The inlet
   part is charged inside bin 0's step, so the existing floor check covers it; the outlet part is
   charged after the last bin at the exit state, and the floor applies after it too. The ports
   read no port coordinates: they follow whatever ports `resolveChannelPorts` (2B) resolves. A
   later per-port K attaches to the same `ChannelFlowSpec` inlet and outlet regions (2D question 3:
   a fixed K for now).
3. Mid-flux acceleration from bin start `j` to bin start `j + 1`:
   `\Delta p_{acc} = \frac{1}{2}(G_a + G_b)\left(\frac{G_b}{\rho_b} - \frac{G_a}{\rho_a}\right)`, the
   discretised `dp = -G\,dv`. At constant area it is `G^2\left(\frac{1}{\rho_b} - \frac{1}{\rho_a}\right)`;
   at constant density it is the Bernoulli change `\frac{G_b^2 - G_a^2}{2\rho}`. On Uniform, at the
   channel flux, the bins sum to `G_c^2\left(\frac{1}{\rho_{out}} - \frac{1}{\rho_{in}}\right)`, which
   is 0 on an adiabatic channel. Before 2D.8 the per-bin flux made it telescope to
   `\frac{G_{last}^2 - G_0^2}{2\rho}` at constant density, so the end bins' binned areas were reported
   as acceleration (3.9 Pa of 63.9 on the Waterblock, about 500 Pa of 4963 on the generated
   serpentine), and the empty and doubled bins put pressure steps of up to 60 Pa into a straight
   bore.

Check values: circle, Fanning `f_{app} Re` at `x^{+} = \frac{x}{D_h Re}`: 37.94 at 0.01 against
Shah's 38.55 (`-1.6\,\%`), 22.20 at 0.05 against 21.72 (`+2.2\,\%`); `F(0) = 0`;
`\frac{dF}{dx} \to f_{fd}` downstream. `plate::singlephase_unit` holds the march identities:
adiabatic constant area `\Delta p = \int dF + 1.5\,\frac{G^2}{2\rho}` and heated constant area
`\Delta p_{acc} = G^2\left(\frac{1}{\rho_{out}} - \frac{1}{\rho_{in}}\right)`, each to `10^{-9}`,
Bernoulli across an adiabatic area step, parts summing to `\Delta p`, and bit-identical reruns.

### The pressure floor and the split

The floor is unchanged: half the inlet pressure on the single-phase paths. When the march would go
below it, the pressure is held at the floor and the channel raises `CHANNEL_MARCH_PRESSURE_FLOOR`.
`ChannelResult::dPParts` (`ChannelDpParts {friction, ports, acceleration}`, Pa) is post-assigned
only when the floor did not act and the drop was not clamped at zero, so where it is present the
three parts sum to the channel's `dP` ([F] rulings 30(c) and 37). Both orchestrators carry their
own copy of that condition; `cryostudio::plate_cli_json` tests a floored channel on each.

## Heat transfer

`liquidH` evaluates `singlePhaseDuctNu(Re, Pr, shape, D_h, x_a, x_b)` over each bin's edges and
returns `h = Nu\,k/D_h`, with `Re = G\,D_h/\mu` at the channel flux `G_c` on Uniform (2D.8,
`SinglePhaseFieldPack::channelG`) and the march's per-bin G on Adaptive. `D_h` is the bin's, so Nu,
Re and h share one length; `DuctShape` has no
diameter of its own ([F] ruling 30(a): the spec's five-argument form is a sixth argument short).
On Uniform the walls of the inlet port region are the exception: they take the developed
`h = Nu_{dev}\,k/D_{h,c}` (2D.8 amendment; see "Port regions" under Edge cases).

- Bin-mean Lévêque term, scaled by wall shear (Shah and London 1978; Muzychka and Yovanovich):
  `Nu_{Lev} = 1.302\left(\frac{fRe_D}{64}\right)^{1/3}(D_h\,Re\,Pr)^{1/3}\,\frac{1.5\,(x_b^{2/3} - x_a^{2/3})}{x_b - x_a}`.
  The local coefficient is 1.302 for the circle and `1.302 \times 1.5^{1/3} = 1.490` for parallel
  plates; the mean from `x_a = 0` is `1.5 \times 1.302 = 1.953` (circle).
- Laminar blend (Muzychka and Yovanovich 2004, `n = 5`): `Nu_{lam} = \left(Nu_{H1}^5 + Nu_{Lev}^5\right)^{1/5}`,
  which tends to `Nu_{H1}` far downstream and is highest at the inlet.
- Transition and turbulence, the existing monotone scheme with the laminar value taken at Re 2300:
  `N_L = Nu_{lam}(2300, x)`; for `2300 < Re \leq 4000`,
  `Nu = (1 - t)\,N_L + t\,\max(N_L, Nu_{Gn}(4000, Pr))` with `t = \frac{Re - 2300}{1700}`; for
  `Re > 4000`, `Nu = \max(Nu_{Gn}(Re, Pr), N_L)` (Gnielinski 1976).

Check values: circle local at `x^{*} = 0.01`, `Nu_{lam} = 6.264` against Shah and London's 6.16;
continuity to `10^{-9}` at Re 2300 and 4000. The spec's "nondecreasing in Re over 2000 to 5000 at
`x^{*} = 10^{-3}`" holds for a fixed bin, which is what the h field evaluates: for a given channel
h never falls as the flow rises. At a fixed `x^{*}` the blend can fall, by up to 11 % at
`x^{*} = 10^{-3}` and 23 % at `10^{-4}` for Pr below about 2, because the laminar value is held at
Re 2300 through the transition band ([F] ruling 30(b)).

Rectangular thermal entry: the Shah and London (Wibulswas) table could not be reached from the
build machine. Against an independent finite-volume H1 Graetz solve, the model reads 0.7 to 8.2 %
high for `\alpha` = 1, 0.5 and 0.25 at `1/x^{*}` from 10 to 200, highest near the inlet of square
ducts, inside the stated band.

## Uncertainty

| Quantity | Stated band | Constant in `duct.hpp` |
| --- | --- | --- |
| h | `+5\,\%` / `-20\,\%` (true h up to 5 % above and 20 % below the model; the lower bound is `Nu_T/Nu_{H1} = 0.83` on a square) | `kDuctHUncertaintyUp`, `kDuctHUncertaintyDown` |
| Friction | `\pm 15\,\%` | `kDuctFrictionUncertainty` |
| Port losses | `\pm 50\,\%` | `kDuctPortUncertainty` |
| Transition, Re 2300 to 4000 | `\pm 25\,\%` | `kDuctTransitionUncertainty` |

One-sided heating in a low-conductivity plate (a polymer plate, for example) can fall below the h
lower bound, because the H1 premise of an even perimeter temperature fails there. Turn and header
losses are omitted, so `\Delta p` is a lower bound for serpentine and manifold plates.

Guards: `\gamma < \pi/4` clamps to the circle values; `F(x)` is finite at `x = 0`; Churchill keeps
its Re floor; `x_b \leq 0` gives `+\infty` on every Re branch (the entrance singularity).

## Edge cases

- A voxelised round channel reads `\gamma \approx 1.27` (`\alpha \approx 0.37`), so its h is about
  10 % high; Adaptive's CAD areas give the circle's values.
- A reachable dead pocket adds cells to a few stations; the median section ignores it unless the
  pockets reach half the stations. Unreachable cells (`s = +\infty`) belong to no station.
- When `L > 200\,\Delta x` the bin length exceeds the cell size; the station-based `A_c` and the
  channel flux are unaffected.
- What is no longer followed on Uniform (2D.8): a channel whose section truly changes along its
  length runs at its median section, and the friction of a header narrower than its legs is
  under-predicted; header, turn, contraction and expansion losses are not modelled (follow-up 2D-B).
- Port regions (2D.8 and its [F] amendments of 2026-11-24). Every inlet-port cell is a geodesic seed
  at `s = 0`, so every wall face whose void cell is an inlet-port cell lies in bin 0: it reads bin
  0's `T_f` and its heat goes to bin 0. On Uniform such a face takes the developed value
  `h = Nu_{dev}\,k/D_{h,c}`, not bin 0's entrance mean. `Nu_{dev}` (`singlePhaseDuctNuDeveloped`,
  beside `singlePhaseDuctNu` and built from the same blend) is the value the model's own Nu tends to
  far downstream at the same Re and Pr: `Nu_{H1}` in laminar flow, and in the transition and in
  turbulent flow the same blend and maximum with the laminar term at `Nu_{H1}`;
  `Re = G_c D_{h,c}/\mu`, with bin 0's properties. The entrance profile is still measured from the
  port edge. The outlet port region is unchanged: its faces lie at their own distance and read the
  last bins. Adaptive has no such faces (its walls are binned by CAD axial position and no port cell
  is a seed), and its results are unchanged byte for byte. The section, the shape, the port loss and
  the per-bin friction and h at equal distance from the port edge do not move with the depth of a
  port box.

  Which numbers include the port-region faces: hMean (the channel table, the summary and the export)
  and bin 0's mean h (`hBinMean[0]`, the first point of the h profile) are means over faces, so they
  include the inlet port region's walls at the developed value. A deeper inlet box therefore lowers
  hMean (sample plate at 200 W: 2001.2, 1982.0, 1964.4, 1947.6 and 1931.1 W/m²K for one to five
  layers), while the peak falls slightly (below).

  Residual. The depth of the inlet box still moves the peak, slightly and to the cool side. One more
  layer moves the port edge one layer downstream; one slice of wall joins the port region at
  `h_{dev}`, and the last slice of the entrance profile, at the outlet end, leaves it. The channel's
  wall conductance changes by about `(h_{dev} - h(L))\,P\,\Delta x` per layer, which is negative
  while the flow at the outlet is still developing and tends to zero once it is developed. On the 4
  x 4 mm test bore of `plate::singlephase_unit` (1 mm voxels) the sum of face h falls by about 0.8 %
  per layer, within 12 % of that expression (2 % and 1 % for the deeper steps), but the peak falls:
  it sits at x = 44 mm, where the h rises by about 0.8 % per layer as the profile moves one layer
  toward it. Measured: on the test bore -0.026 to -0.029 K per layer for a peak 15.7 K above the
  inlet (-0.25 to -0.28 K per layer before the rule); on the sample plate at 200 W -0.015 to -0.019
  K per layer from one to five layers, 340.737 to 340.669 K (-0.42 to -0.49 K per layer before); on
  the reviewers' thick-port bores, inlet box 8 layers deeper and the outlet box too, 306.905 to
  306.834 K (306.415 to 305.460 K before).

  Cost against the first 2D.8 commits: on the sample plate at 200 W with a one-layer inlet box the
  peak rises from 339.55 to 340.74 K and hMean falls from 2295.8 to 2001.2 W/m²K, because the
  port-region walls no longer take the entrance value. The developed value is the lowest the model's
  own correlation gives, so for those walls the model errs to the warm side.

  Not adopted: measuring the entrance profile from the start of the port region. On the test bore it
  makes the peak rise by 0.24 to 0.43 K per layer, a larger dependence on the depth of the box than
  the one the rule removes.
- Above Re 4000 the developing-flow friction term is off, and the laminar entrance value still
  floors h near the inlet.
- Port losses can reach the pressure floor; the channel then raises the existing floor warning and
  carries no split.

## What the user sees

- Plate Lab's accuracy chip reads "single-phase h: developing laminar, duct shape". Its tooltip is
  `kDuctModelTooltip` (model, uncertainty, and the lower-bound sentence) followed by the engine
  version the result was stamped with.
- A "ΔP split" row under Total ΔP gives friction, ports and acceleration of the channel with the
  highest ΔP, read from its `dPParts`; it is absent when that channel has none (a floored channel
  keeps only its warning). The channel table's ΔP column carries its unit in each cell: Pa below
  1 kPa, kPa from there.
- File > Export's `plate_summary` adds `dP_friction`, `dP_ports` and `dP_accel` (kPa) after each
  channel's `length` row, for the channels that carry `dPParts` (additive, format
  `cryostudio-export-1`). The `engine_version` stamp of an Adaptive single-phase result carries
  `;channels=e7-sp-native-1.1.0`.
- `SP_PARALLEL_LEGS` (Info) on a connected channel of `N > 1` parallel legs: "Single-phase channel
  0: its section between the ports holds 4 parallel legs. They are treated as 4 equal ducts with an
  equal flow split, and the header losses are not modelled." A ΔP that rounds to zero prints
  "0 Pa", and the Total ΔP row uses the channel rule (Pa below 1 kPa).
- The web app keeps its chip; its tooltip says that the desktop app gives different single-phase
  h and pressure drop.

On the single-phase Waterblock golden (`plate-sp-waterblock`: the five-bore sample plate, water at
300 K and 0.02 kg/s, 200 W) the native self-golden at `e7-sp-native-1.1.0` against the web oracle:
mean h 628.5 to 1982.2 W/m²K, peak temperature 367.20 to 326.42 K, Rjc 0.324 to 0.118 K/W, channel
pressure drop 29.1 to 64.3 Pa (friction 34.2, ports 30.1, acceleration 0.03 Pa). These are the
figures of record, with the developed h on the inlet port region's walls (the 2D.8 amendment;
before it, at the first 2D.8 commits, 2405.7 W/m²K, 324.77 K, 0.108 K/W and 64.3 Pa). At
`e7-sp-native-1.0.0` they were 2277.6 W/m²K, 325.16 K, 0.110 K/W and 63.5 Pa
(friction 30.5, ports 29.0, acceleration 3.9 Pa), with `A_c` 20.36 mm² and `\alpha = 0.70` from the
two-layer inlet box where the bore is 20 mm² and `\alpha = 0.8`. The mixed exit temperature agrees to
`2 \times 10^{-6}` K, because energy closure does not depend on the closure model.

## Sources

- R. K. Shah and A. L. London, *Laminar Flow Forced Convection in Ducts*, Academic Press, 1978.
- Y. S. Muzychka and M. M. Yovanovich, "Pressure drop in laminar developing flow in noncircular
  ducts: a scaling and modeling approach", J. Fluids Eng. 131:111105, 2009.
- Y. S. Muzychka and M. M. Yovanovich, "Laminar forced convection heat transfer in the combined
  entry region of non-circular ducts", J. Heat Transfer 126:54-61, 2004; and their 2002 Compact
  Heat Exchangers paper (Part II), given in the spec as the source of the Lévêque coefficient, the
  3/2 mean and `n \approx 5` (not checked here).
- O. C. Jones, "An improvement in the calculation of turbulent friction in rectangular ducts",
  J. Fluids Eng. 98:173-181, 1976.
- S. W. Churchill, "Friction-factor equation spans all fluid-flow regimes", Chem. Eng. 84, 1977.
- Crane Co., Technical Paper 410, *Flow of Fluids Through Valves, Fittings and Pipe*, 2009.
- V. Gnielinski, "New equations for heat and mass transfer in turbulent pipe and channel flow",
  Int. Chem. Eng. 16:359-368, 1976.

## Not verified

- The citations above were written from memory and match the spec's. None of their details
  (authors, titles, journals, volumes, pages, article numbers, years) was checked against the
  publications.
- The Shah and London rectangular thermal-entry table itself; the Muzychka and Yovanovich 2004 and
  2009 journal papers as primary sources; Crane TP-410 and Jones 1976 as primary sources.
- Whether the Windows build reproduces the native self-golden's bytes (`std::cbrt` and `std::pow`
  are not correctly rounded by every C library); the pin is per-environment until it does.
- Any bench or ANSYS comparison: that is gate 2 (V4, V5 and V7).
