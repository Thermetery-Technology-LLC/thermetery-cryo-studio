# Single-phase duct model (native engine `e7-sp-native-1.0.0`)

Spec: [2D · Corrected coolant pressure drop and laminar heat transfer](../specs/2D-corrected-coolant-pressure-drop-and-laminar-heat-transfer.md).
Decision: D-E18-6 in the [E18 kickoff](../PLAN-E18-kickoff.md), recorded in the dated
amendment of 2026-11-24 in [PLAN-v2.md](../PLAN-v2.md). Evidence: steps 2D.1 to 2D.7 in
[e18-plate-authoring-status.md](e18-plate-authoring-status.md).

This note records the model the native single-phase channel march uses since E18 2D: what it
computes, where each formula comes from, how far it can be trusted, and where the code lives. It
replaces, in the native engine only, the fully developed laminar `Nu = 4.36` of D-E7-8 and the
round-pipe friction of `singlePhaseDP`. The web engine keeps both (`e7-sp-0.3.0`), so one design
gives different single-phase h and pressure drop in the two apps, by policy (D-E18-8).

## Scope

- Native engine, Uniform and Adaptive. Single-phase liquid channels only: the two-phase,
  supercritical and refrigerant-line paths keep `singlePhaseNu` and `singlePhaseDP` unchanged.
- One duct shape per channel. Per-bin area, `D_h`, mass flux and Re stay as the geodesic or
  Adaptive binning gives them.
- Not modelled (follow-up 2D-B): turn, header, contraction and expansion losses. The pressure drop
  of a serpentine or manifold plate is therefore a lower bound (D-E18-5). Also out of scope: equal
  flow split inside one connected cavity, user loss coefficients, wall roughness input and
  calibration multipliers (2D question 5 stays with the owner), a Sieder-Tate viscosity correction,
  a simultaneously developing Pr term and a turbulent entrance.
- No design-file key, no new warning code. The result gains two optional fields:
  `ChannelResult::dPParts` and `ResultProvenance::channelsEngineVersion`.

## Code

| Piece | File |
| --- | --- |
| Duct shape, friction, port loss, Nusselt correlations, uncertainty constants, tooltip text | `native/libs/plate/include/cryo/plate/channels/singlePhase/duct.hpp`, `src/channels/singlePhase/duct.cpp` |
| Momentum march (friction, ports, acceleration, the pressure floor) | `src/channels/singlePhase/march.cpp` |
| h field (bin-mean laminar entrance value, transition) | `src/channels/singlePhase/hField.cpp` |
| Uniform orchestrator (shape with `extraLength = dx`, `dPParts`) | `src/channels/singlePhase/couple.cpp` |
| Adaptive orchestrator (shape with `extraLength = 0`, `dPParts`, `channelsEngineVersion`) | `src/adaptive_channels.cpp` |
| Result fields and version | `native/libs/core/include/cryo/types.hpp` (`ChannelDpParts`, `E7_SP_ENGINE_VERSION`) |
| Panel chip, tooltip, split row, channel-table units | `native/apps/cryostudio/ui/platelab/results_panel_model.cpp` |
| `plate_summary` split rows | `native/apps/cryostudio/export_tables.cpp` |

## Duct shape

Each orchestrator builds one `DuctShape {areaC, gamma, alpha, fReD, nuH1, nuT}` per channel with
`ductShapeFromBins(bins, extraLength)`:

- Area: `A_c = \frac{V}{L + L_{extra}}`, from the channel volume `V` and geodesic length `L`.
  Uniform passes `L_{extra} = \Delta x`, because the geodesic length runs centre to centre over
  `L/\Delta x + 1` cell layers; Adaptive passes 0.
- Diameter: `D_{h,c} = \mathrm{median}_j(D_{h,j})`, which does not depend on the ratio of the bin
  length to the cell size.
- Shape factor: `\gamma = \frac{A_c}{D_{h,c}^2}`. A rectangle of aspect ratio `\alpha \leq 1` has
  `\frac{A}{D_h^2} = \frac{(1+\alpha)^2}{4\alpha}`, so for `\gamma \geq 1`,
  `\alpha = 2\gamma - 1 - 2\sqrt{\gamma^2 - \gamma} = \frac{1}{2\gamma - 1 + 2\sqrt{\gamma^2 - \gamma}}`
  (the second form is evaluated, free of cancellation). A circle has `\gamma = \pi/4`. For
  `\gamma < 1` no rectangle exists, and each value is interpolated between the square and the
  circle: `t = \min\left(1, \frac{1 - \gamma}{1 - \pi/4}\right)`, `v = (1 - t)\,v_{square} + t\,v_{circle}`.
  Below `\pi/4` the circle values hold.
- A branched channel (the geodesic's volume heuristic or an unreachable outlet) takes the square's
  values with its measured `A_c`, because leg counting fragments on the branched fixture; its Info
  warning stays.
- Empty or doubled bins never enter the shape or a loss coefficient.

Check values (all reproduced in `plate::duct`): the straight 5 x 4 mm fixture gives `A_c = 20`
mm², `D_{h,c} = 4.444` mm, `\gamma = 1.0125` and `\alpha = 0.8` to `10^{-9}`; the serpentine 1 mm
square fixture gives `fRe_D = 58.01` (within 3 % of 56.9) and `Nu_{H1} = 3.713` (within 4 % of
3.61).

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
   the current bin's Re, `D_h`, G and local density. Laminar-equivalent Reynolds number (Jones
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
   at constant density it is the Bernoulli change `\frac{G_b^2 - G_a^2}{2\rho}`.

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
returns `h = Nu\,k/D_h`. `D_h` is the bin's, so Nu, Re and h share one length; `DuctShape` has no
diameter of its own ([F] ruling 30(a): the spec's five-argument form is a sixth argument short).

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
- Dead pockets inflate `A_c` and flatten `\alpha`.
- When `L > 200\,\Delta x` the bin length exceeds the cell size; the volume-based `A_c` is unaffected.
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
  `;channels=e7-sp-native-1.0.0`.
- The web app keeps its chip; its tooltip says that the desktop app gives different single-phase
  h and pressure drop.

On the single-phase Waterblock golden (`plate-sp-waterblock`: the five-bore sample plate, water at
300 K and 0.02 kg/s, 200 W) the native self-golden against the web oracle: mean h 628.5 to 2277.6 W/m²K, peak
temperature 367.20 to 325.16 K, Rjc 0.324 to 0.110 K/W, channel pressure drop 29.1 to 63.5 Pa
(friction 30.5, ports 29, acceleration 3.9 Pa). The mixed exit temperature agrees to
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
