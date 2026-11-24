# Cryo Studio — E15 Kickoff: Secondary Coolant Loop (pumped single-phase loop between a chiller and the cold plate)

Status: ADOPTED (recorded 2026-11-24, PLAN-v2 amendment "E15 adopted; M5 built by E18 2F"). Proposed
2026-10-30; the adoption gate, the owner's answers to the questions at the end plus merge of the M0
PR, is met: M0 to M4 are on `main`. M5 is built on the E17/E18 integration branch as E18 spec 2F; its
web note (2F.7) is on hold and its walkthrough has not been run. Native-first under the 2026-08-04
policy of record (`CLAUDE.md` § "Open core / closed native"): every new block is preserved raw by the
web (the `sourceBodies`/`interfaces`/`loop` D-E13-19 pattern) and never executed there; `src/` is
textually untouched by every milestone. Planned on `plan/e15-coolant-loop`, branched from the E14
completion head `37bce19` (draft PR #74) because that is the current house style; rebase onto
whatever #74 lands as.

## Why

The owner's business (2026-10-30) is large sub-ambient water-loop chillers: a vapour-compression
machine whose evaporator cools a PUMPED SINGLE-PHASE SECONDARY COOLANT, which is piped to a
waterblock or cold plate carrying the load. The owner's scope instruction, verbatim: *"It doesn't
have to be brine; we should attempt to add most reasonable fluid, such as IPA, regular water, or
custom fluid with set params."* So the capability is a **secondary loop with a fluid-agnostic
property source**, where glycol brine, plain water, isopropanol and a user-defined fluid are four
SOURCES feeding one engine interface that already exists.

Today the Builder models the refrigerant cycle and the Plate Lab solves the cold plate against a
coolant it is simply TOLD about. Nothing closes the loop: return temperature → chiller evaporator →
supply temperature → plate inlet. The audit below names, with file references, what exists, what a
user has to fake, and where each gap is.

### Audit — what exists today

**1. The single-phase channel closure is already fluid-agnostic; only its FEED is not.**
`native/libs/plate/src/channels/singlePhase/couple.cpp` (E7β, [F]) runs the sensible march per
channel and the damped-Picard CHT fixed point on a `cryo::LiquidPropTable` it is HANDED
(`couple.cpp:77`, `:219`). The table is T-keyed at one pressure with `h/rho/mu/k/cp` columns
(`native/libs/core/include/cryo/types.hpp:1638-1648`); `liquidTable.cpp` interpolates it
(Fritsch–Carlson, sticky clamp flags) and `march.cpp:14-93` marches `h` exactly, pressure through
`cryo::cycle::singlePhaseDP` (`march.cpp:61`, Churchill friction on the local `\rho, \mu`), and
`hField.cpp:13-17` evaluates `Nu(Re, Pr)` on the local liquid state. No line of that engine knows the
fluid's NAME. The drive is `ChannelFlowSpec{refrigerant, mdotTotal, inletPressure, inletEnthalpy,
phase = SinglePhase, inletTemperature}` (`types.hpp:981-1001`), and `mdotTotal`, `inletPressure` and
`inletTemperature` are FREE INPUTS. Three things keep it water-only in practice:
- the native channels card hard-codes the fluid: `app_state.cpp:1937` (`spec.refrigerant = "Water"`,
  the E7β D-E7-8 "fixed-Water sensible march") and `controls_panel.cpp:207-209` (`hintText("Water
  (R718)")`); the design-file `channels` block carries no fluid key for the single-phase phase
  (`design_file.cpp:529-537`, `channelsToOjson` at `app_state.cpp:160-163` emits only
  `phase` + `inletTemperature`);
- the table builder is HEOS-only: `prepareSinglePhaseRun` → `buildAppLiquidPropTable`
  (`native/apps/cryostudio/solver_thread.cpp:219-256`) reads `Tsat` through a `Q = 0` call at
  `:224` and samples `H/D/V/L/C` by `(T, P)` through `PropsAPI::props`; the backend resolves every
  fluid through `AbstractState::factory("HEOS", fluid)` (`native/libs/props/src/coolprop_backend.cpp:335`).
  A CoolProp INCOMPRESSIBLE fluid (`INCOMP::MEG-30%`, `INCOMP::Water`, …) has no dome, so the `Q = 0`
  read and the HEOS factory both fail for it;
- `LiquidPropTable::Tsat` is load-bearing in the closure: `couple.cpp:575-579` emits
  `SP_BOILING_ONSET` when the peak wall temperature crosses it and computes the "available
  subcooling" for `SP_HIGH_EXIT_DT` from it. A fluid without a dome needs a DEFINED meaning for that
  field, not a zero.

**2. The coolant property path.** `cryo::PropsAPI` (`native/libs/props/include/cryo/props.hpp:75-99`)
is the only property door: `props(output, n1, v1, n2, v2, fluid)` plus dome helpers. The curated
list `fluids()` (`coolprop_backend.cpp:54-78`) is REFRIGERANTS ONLY — twenty-one entries from R600a to
R728, no Water, no alcohol, no brine. The CoolProp submodule's incompressible backend IS compiled
(`native/cmake/CoolProp.cmake:122` globs `src/Backends/*.cpp`, which includes
`Backends/Incompressible/`), and its fluid data (`dev/incompressible_liquids/json/`, read from the
sibling checkout) carries pure incompressibles (`Water`, `Ethanol`, `Acetone`, `Hexane`, …),
mass-fraction solutions (`MEG`/`MPG` glycols, `MEA` ethanol–water, `MMA` methanol–water, `MKA`/`MKC`
acetate/formate brines, `MNA` NaCl, `MCA` CaCl₂, …) and a freeze-point output (`calc_T_freeze`,
`IncompressibleBackend.cpp:746`). **Isopropanol is in NEITHER CoolProp backend**; the ONLY IPA
properties in the tree are the E7 bath's 8-knot table `native/libs/plate/src/bath_ipa_props.cpp`
(184–300 K, provenance-commented, `AccuracyClass correlation30`, `BathLiquidState{rho, mu, k, cp,
beta}` — no `h`), used by the slurry bath only. That table is the precedent for a NATIVE table-backed
fluid source, and the owner's "custom fluid with set params" is the same table generated from
user-authored constants and slopes. HEOS has `Water`, `Ethanol` and `Methanol` as pure fluids. **Environment note:** the CoolProp
submodule is NOT checked out in this clone (`git submodule status` → `-ba21c74f…`), so every
CoolProp-gated ctest named below is a precondition on `git submodule update --init --recursive
native/third_party/CoolProp` before M0 can be gated on this box.

**3. The loop-of-plates block (E13/P2, D-E13-8 amended, D-E13-12..17) is the loop E15 grows — and it
does NOT live in `transient.cpp`.** The task pointed at `native/libs/plate/src/transient.cpp`; that
file only REFUSES channel modes in the march (`transient.cpp:153-159`, `TRANSIENT_UNSUPPORTED_MODE`)
and carries the E9γ EXPERIMENTAL reduced-order REFRIGERANT-side loop (`transient.hpp:182-235`,
pulldown/condenser lags, lumped inventory) — a refrigerant model, not a secondary coolant. The loop of
plates is:
- types: `native/libs/core/include/cryo/plate_loop.hpp` — `PlateLoopInlet{fluid, phase, mdotTotal,
  pressure, enthalpy, quality, temperature}` (`:44-52`), `PlateLoopSpec{inlet, branches[], e0Reference,
  split{}}` (`:67-72`), `PlateLoopTables{sat | liquid}` (`:76-79`), `CoolantState{P, h, T, x, clamped}`
  (`:83-89`), `PlateLoopResult` (`:108-124`) with its OWN movement ledger
  `PLATE_LOOP_ENGINE_VERSION = "plate-loop-0.1.0"` (`:31`);
- engine: `native/libs/coupled/src/plate_loop.cpp` — `marchBranch` (`:237-381`) carries `(P, h, \dot m)`
  station to station, REWRITES each station's `ChannelFlowSpec` (`:263-286`) or `Tcoolant`
  (`:288-295`) from the carried state, and books `h_{out} = h_{in} + Q/\dot m`, `P_{out} = P_{in} -
  \Delta P` (`:336`); `plate_loop_split.hpp` splits parallel branches to a common ΔP;
- app seam: `plate.loop` design block parsed/written at `app_state.cpp:272-374`
  (`parseLoopConfig`/`loopToOjson`), patched at `plate_document_patch.cpp:362-366, 414` between
  `interfaces` and `transient`; `effectiveLoopInlet()` (`app_state.cpp:2211-2247`) is the ONE inlet
  resolution site; `loopRunBlocker()` (`:2253`) names refusals; `preparePlateLoopRun`
  (`solver_thread.cpp:487-552`) builds the table;
- UI: the "Loop of plates" card `native/apps/cryostudio/ui/platelab/loop_panel.{hpp,cpp}` with its
  ImGui-free model `loop_panel_model.{hpp,cpp}` (ctest `cryostudio::loop_panel_model`); the fluid
  combo at `loop_panel.cpp:243-247` iterates `st.fluids` — the refrigerant list — so **a water loop is
  authorable only by hand-editing the JSON** (which is how the E13 walkthrough fixture
  `plate-e13-loop-series-e0.design.json` carries `"fluid": "Water"`);
- CLI: `--run-plate-loop` / `--dump-plate-loop-json` (`cli_options.hpp:47-48`), ctests
  `cryostudio::plate_e2e_loop_{parallel,series}`, `coupled::plate_loop`, `coupled::plate_loop_split`.
D-E13-12 records header/branch tubing ΔP as "recorded extensions that add optional branch fields".
What the block has: a manifold inlet state, series/parallel plates, a carried coolant state. What it
lacks: a PUMP, LINES, a SINK, inventory, a fluid door wider than HEOS, and any closure of the return
state back to the inlet. Its inlet is authored, verbatim (D-E13-20(e)).

**4. The Builder's cycle already models a secondary medium at the evaporator — by hand.**
`EvaporatorThermal{UA, mediumInletT, mediumFlowCapacity}` (`types.hpp:462-467`) is the ε-NTU hook:
`singleStage.cpp:121-125` closes the cold residual on `Q_e = hxHeatFlow(UA, C, T_{medium,in} - T_{sat,e})`
with `hxHeatFlow` = `(1 - e^{-UA/C})\,C\,\Delta T` (`hx.cpp:13-16`; `C = \infty` ⇒ a fixed-temperature
reservoir). The Evaporator part is literally described as *"Cools a medium stream (chiller / air
coil)"* (`builder_palette.cpp:72`); its Inspector takes `Medium inlet` and `Medium ṁ·cp` as typed
numbers (`inspector.cpp:317-358`). The Coldplate part is the DIRECT-EXPANSION path:
`ColdPlateData{Q, linkedToPlateLab, evapDP, flooded}` (`graph_types.hpp:125-138`) compiles to
`EvaporatorImposedLoad` (`compile.cpp:368-376`), and both "Apply to loop" paths —
`applyPlateToLoop` (`app_state.cpp:2152-2200`) and `applyPlateLoopToLoop` (`:2410-2429`) — write
`Q` + `evapDP` INTO THE COLDPLATE NODE. Nothing writes to the Evaporator part. `compile.cpp:252-290`
requires exactly one heat absorber per loop, so a DX coldplate and a secondary evaporator are
alternatives, never both. The coupled module (`native/libs/coupled/`, `runCoupledPlate`,
`withImposedLoad`) re-solves the cycle around an IMPOSED LOAD; it has no `withThermalEvaporator`
sibling.

**5. Line losses.** `cryo::cycle::singlePhaseDP(mdot, LineSpec, rho, mu)` and `churchillF`
(`native/libs/cycle/include/cryo/cycle/lineLoss.hpp:29-39`, pure, CoolProp-free) with
`LineSpec{length, innerDiameter, bendCount, totalBendAngle, heatGain, segments}` (`types.hpp:513-525`)
are the refrigerant-line primitives of `docs/ARCHITECTURE-v2.md` §1.3 (Darcy–Weisbach, Churchill 1977,
`L_{eq} = L + 15 \cdot D \cdot (\theta/(\pi/2))`, roughness `1.5e{-}6` m drawn copper). They already take
`\rho` and `\mu` as ARGUMENTS, so they serve a glycol or alcohol line unchanged; the single-phase
march uses them bin by bin today (`march.cpp:35-61`). The workshop router produces the
`length/bendCount/totalBendAngle` triple for refrigerant edges (§4.4); nothing routes a coolant line.

**6. The design file.** v5 plate section written by `plateSectionToOjson` (`app_state.cpp:566-763`)
in the order `material, hCoolant, TcoolantMode, TcoolantManual, wettedMode, floodLevel, [floodVaporH,]
[jet,] voxelSize, load, [ihsBlock,] [sourceBodies,] [interfaces,] [loop,] [transient,] [maxTotalCells,]
[maxSolidCells,] meshName, meshImport, channels`; read by `design_file.cpp:285-569` for the cryo_core
fields (`plate.channels` at `:497-568`) and by the app seam for `loop`/`transient`/`jet`; patched
through `plate_document_patch.cpp`. `loadMapToOjson` (`app_state.cpp:72-111`) is the LOAD-MAP writer
(rect keys incl. `face`); no E15 key lands there — the task named it, and it is listed so a reader
knows why it is untouched. The `(NO BUMP)` movement ledger is `types.hpp:214-320`
(`NATIVE_ENGINE_VERSION = native-0.3.0`, `COUPLED_ENGINE_VERSION = coupled-0.9.0`);
`PLATE_LOOP_ENGINE_VERSION` is its own ledger at `plate_loop.hpp:27-31`.

### What a user has to fake today, and where the gap is

To represent "a 30 % glycol loop at 20 L/min between a chiller and this cold plate":

1. **Fluid.** Pick `Water` on the channels card (the only option, `app_state.cpp:1937`), or run the
   E0 uniform-h path with a hand-computed `hCoolant` from a glycol Dittus–Boelter they did by hand.
   Glycol's `c_p` (≈ 15 % lower) and `\mu` (≈ 3× water at 263 K) are silently wrong. IPA is not
   expressible at all.
2. **Supply temperature.** Type `TcoolantManual` / `inletTemperature` as a GUESS of what the chiller
   delivers (`PlateLabState::tcoolantManual`, `app_state.hpp:326`; `PlateChannelsUI::inletTemperature`,
   `:118`). It is a free input (`types.hpp:1232`, `:1000`).
3. **Return temperature and ṁ·cp.** In the Builder, type `Medium inlet` = guessed return temperature
   and `Medium ṁ·cp` = `\dot m \cdot c_p` computed by hand into the Evaporator part
   (`inspector.cpp:317-358`). Solve the cycle. Read `Te`.
4. **Iterate by hand.** `T_{ret} = T_{sup} + Q/(\dot m c_p)` and `T_{sup} = T_{sat,e} +
   (T_{ret} - T_{sat,e})\,e^{-UA/C}` are two equations the user closes by retyping numbers between
   two panels until they stop moving. Line heat gain, line ΔP and pump heat are ignored; the pump
   is absent; inventory is unknown.
5. **The loop-of-plates card** helps only with N plates in series/parallel; its inlet is still the
   typed guess, its fluid combo cannot even select water, and "Apply loop duty + ΔP" writes into the
   DX cold-plate node, which is the wrong part for a chiller.

**The gap, in one sentence:** the plate's coolant inlet is a free input in three places
(`PlateSimInput{hCoolant, Tcoolant}`, `ChannelFlowSpec{mdotTotal, inletPressure, inletTemperature}`,
`PlateLoopInlet{temperature, pressure, mdotTotal}`) and the chiller's medium is a free input in one
(`EvaporatorThermal{mediumInletT, mediumFlowCapacity}`), and no code path relates them. E15 makes
the loop state DERIVED from a pump, two lines, a fluid and a sink, and makes the Evaporator part the
receiving end.

## Decisions of record

- **D-E15-1 The secondary loop is the E13/P2 loop of plates GROWN, not a second loop engine.**
  `PlateLoopSpec` gains ONE trailing optional `std::optional<SecondaryLoopSpec> secondary{}` after
  `split{}` (the E5α arity rule; `plate_loop.hpp:71`), and the persisted `plate.loop` block gains the
  matching optional keys (D-E15-11). Absent ⇒ `runPlateLoop` takes the shipped path with the shipped
  arguments ⇒ `plate-loop-0.1.0` bytes on both committed loop fixtures. A 1 × 1 loop with a secondary
  block IS "one cold plate on a chiller loop" — the product case — so the existing card, run path,
  mailbox, station table and CLI flags are reused rather than duplicated. REJECTED: a new
  `plate.coolantLoop` block beside `loop` (two loops on one plate have no meaning, and the inlet
  resolution site would be duplicated) and a Builder-graph pump/line part set (a manifold/pump
  PartKind needs new pin geometry and a relaxed `onConnect`, `compile.cpp:466-473` — an epic of its
  own, recorded as the follow-on that would let the workshop router feed coolant line lengths).
  The web preserves the whole `loop` subtree raw already (D-E13-19, vitest-pinned), so no web change.
- **D-E15-2 A fluid is a SOURCE that resolves, once, into the engine's existing `LiquidPropTable`.**
  New `CoolantFluidSpec` in `cryo/plate_loop.hpp` (cryo_core, no CoolProp): a discriminated
  `{kind, name, massFraction?, T0?, rho0?, rhoSlope?, cp0?, cpSlope?, k0?, kSlope?, mu0?, muLogSlope?,
  freezeT?, label?}` with four kinds —
  (a) `coolprop`: a HEOS pure liquid (`Water`, `Ethanol`, `Methanol`), today's path verbatim;
  (b) `incomp`: a CoolProp incompressible fluid or solution with a mass fraction
  (`INCOMP::MEG-30%`, `INCOMP::MPG-40%`, `INCOMP::MEA-20%`, `INCOMP::Water`, …), sampled by `(T, P)`;
  (c) `library`: a native table from a NEW `cryo_props` registry, initially ONE entry — isopropanol,
  PROMOTED from `bath_ipa_props.cpp` (same eight knots, same provenance block, `correlation30`),
  with `h` integrated from `c_p`;
  (d) `custom` (**OWNER DECISION 2026-10-30, Q2: constants plus slopes**): a reference temperature
  `T_0` and, per property, a value at `T_0` and a slope — `\rho(T) = \rho_0 + \rho'\,(T - T_0)`,
  `c_p(T) = c_{p,0} + c_p'\,(T - T_0)`, `k(T) = k_0 + k'\,(T - T_0)`, and for viscosity a slope on
  the LOGARITHM, `\mu(T) = \mu_0\,e^{-b\,(T - T_0)}` (the Andrade form; a linear `\mu` slope crosses
  zero inside a brine's 40 K operating band, an exponential never does — `b = 0` is a constant),
  plus an optional `freezeT`. All slopes default to 0, so a constant-property fluid is the
  all-slopes-zero case. The spec is expanded at prep into the SAME fixed-`N` table as kinds (a)/(b)
  over the run's span, and `h` is the closed form `h(T) = c_{p,0}\,(T - T_0) + \tfrac{1}{2}c_p'\,(T - T_0)^2`
  with `h(T_0) = 0`. For (c), `h(T_i) = \sum_{j<i} \tfrac{1}{2}(c_{p,j} + c_{p,j+1})(T_{j+1} - T_j)` —
  trapezoid on the library knots. Either way the march's exact-enthalpy update stays exact and
  `T(h)` stays monotone (refused if `c_p(T) \leq 0` anywhere in the span: `COOLANT_TABLE_INVALID`).
  Every kind lands in the SAME `LiquidPropTable` the closure already consumes
  (`couple.cpp:77`), so `singlePhase/*` is textually untouched by the fluid work.
  **Determinism rule for the property source (the task's named question):** the table is built ONCE
  per run at prep (`preparePlateLoopRun` / `prepareSinglePhaseRun`), with a FIXED knot count
  (`kSpTableN = 64` for (a)/(b), the authored knots for (c)/(d)), from `(fluid spec, P, T_{lo},
  T_{hi})` only; the loop iteration and every station solve are CoolProp-free (they interpolate the
  table — `plate_loop.cpp:35-36` already links only `SatInterp`/`LiquidInterp`); the canonical dump
  carries the table's knots and a SHA of them so a run is reproducible from the dump alone; the
  INCOMP backend is a closed-form polynomial fit (deterministic by construction) reached through the
  SAME `PropsAPI::props` door with a fluid-kind-aware state factory. No property call ever sits
  inside the closure fixed point or a differentiated residual.
- **D-E15-3 Dome-less fluids get a DEFINED `Tsat` and a trailing `freezeT`.** `LiquidPropTable` gains
  `std::optional<double> freezeT{}` LAST (`types.hpp:1648`; [F] file, the one E15 touch to it). For
  kinds (b)–(d) `Tsat` is set to the table's upper validity bound `T_{hi}` and a new
  `COOLANT_TABLE_CEILING`{warn} replaces `SP_BOILING_ONSET` when a wall exceeds it (the closure's
  `peakWallT > table.Tsat` test at `couple.cpp:575` fires unchanged; the EMITTER maps the code by
  table kind — one branch, in the prep-owned warning mapping, not in the closure). `freezeT` comes
  from `T_freeze` for (b), the registry for (c), the author for (d), and `Tmin` for (a); the loop
  emits `COOLANT_FREEZE_MARGIN`{warn} when `\min(T_{sup}, T_{ret}, T_{line}) - T_{freeze} < 5\ \text{K}` and
  `COOLANT_BELOW_FREEZE`{crit, refuse} at or below it. Water (a) keeps today's bytes: `freezeT`
  absent ⇒ no margin check, `Tsat` from the dome as shipped.
- **D-E15-4 The fluid door opens on the CHANNELS card too, in M0.** `PlateChannelsUI` gains
  `std::optional<CoolantFluidSpec> fluid{}`; the design-file `channels` block gains `fluid` (an object)
  present-IFF non-default, emitted after `inletTemperature` (`channelsToOjson`, `app_state.cpp:160-163`)
  and parsed at `design_file.cpp:529-537` next to `phase`; absent ⇒ `"Water"` HEOS, the shipped
  `spec.refrigerant = "Water"` byte for byte. The hard-coded hint at `controls_panel.cpp:209` becomes
  the fluid selector. This is the cheapest visible win and the one the plate-only user needs.
- **D-E15-5 Loop topology: pump → supply line → manifold → (branches × stations) → return line →
  sink → pump.** One header, the shipped branch/station tree inside it. `SecondaryLoopSpec{fluid,
  pump, lines{supply, return}, sink, inventory?}`. The CARRIED state is the shipped `CoolantState`;
  two new named states, `supply` (plate inlet after the supply line) and `return` (sink inlet after
  the return line), join the existing `mixedExit` (manifold outlet). The loop pressure datum is the
  pump DISCHARGE, authored or derived (D-E15-8); the manifold inlet pressure is
  `P_{pump} - \Delta P_{sup}`, exactly where `PlateLoopInlet.pressure` is consumed today.
- **D-E15-6 Lines reuse the refrigerant primitives with the coolant's own properties.** Each line is a
  `LineSpec` (shipped struct, `types.hpp:513-525`) plus an optional `UA_{amb}` (W/K) and `T_{amb}`:
  `\Delta P_{line} = \text{singlePhaseDP}(\dot m, \text{line}, \rho(\bar T), \mu(\bar T))` at the line's mean
  temperature, `q_{gain} = \text{heatGain} + UA_{amb}\,(T_{amb} - \bar T)` (either term may be 0),
  `h_{out} = h_{in} + q_{gain}/\dot m`. Inventory `V_{line} = (\pi/4) D^2 L`, mass `\rho(\bar T)\,V`.
  The mean temperature is the ARITHMETIC mean of inlet and outlet, resolved by ONE fixed re-evaluation
  (inlet-state properties → outlet → mean-state properties → outlet), never a tolerance loop — the
  fixed-two-pass rule of ARCHITECTURE-v2 §1.2 applied to a line whose ΔT is a few kelvin. Reynolds
  number and regime per line are REPORTED (`laminar` below 2300, with `LINE_LAMINAR`{info}, because a
  40 % glycol loop at −20 °C in 12 mm tube is routinely laminar and the user must see it).
- **D-E15-7 Sink models, in cost order: `setpoint`, `evaporatorUA`, `fromCycle`.**
  (a) `setpoint{supplyT}`: the chiller holds its outlet at `T_{set}`; the supply state is
  `T_{chiller,out} = T_{set}` regardless of duty; capacity is REPORTED, not enforced. With no pump
  block, no lines and `T_{set}` equal to the authored inlet temperature this is EXACTLY today's
  authored inlet (D-E13-20(e) identity: station 1 sees the authored value verbatim), which is the
  byte gate of M1.
  (b) `evaporatorUA{UA, Tsat}`: the chiller is an ε-NTU evaporator at a FIXED saturation temperature:
  `Q_{sink} = (1 - e^{-UA/C})\,C\,(T_{ret} - T_{sat,e})` with `C = \dot m\,\bar c_p` over
  `[T_{sup}, T_{ret}]`, `T_{chiller,out} = T_{ret} - Q_{sink}/C`. The shipped `hxHeatFlow` is the
  evaluator (`hx.cpp:13-16`), so the Builder and the Plate Lab agree to the last bit.
  (c) `fromCycle`: the Builder's Evaporator part in thermal mode is the sink and the cycle is
  RE-SOLVED at each outer iterate (D-E15-10). (a) and (b) run standalone in the Plate Lab with no
  graph; (c) needs a compiled graph whose single absorber is a thermal Evaporator.
- **D-E15-8 Pump: fixed flow first; a curve is an operating-point search the plan prices now.**
  `PumpSpec{kind: fixedFlow{mdot | volumeFlow}, curve{a_0, a_1, a_2}, efficiency?, heatToFluid?}`.
  `fixedFlow` (M1) hands `\dot m` to the manifold exactly as the authored `mdotTotal` does today; a
  volume flow is converted at the SUPPLY density, once, at prep. `curve` (M4): `\Delta P_{pump}(\dot m)
  = a_0 + a_1 \dot m + a_2 \dot m^2` (authored, `a_2 \leq 0`), intersected with the system curve
  `\Delta P_{sys}(\dot m) = \Delta P_{sup} + \Delta P_{manifold}(\dot m) + \Delta P_{ret}` by safeguarded
  bisection on `\ln \dot m` with a FIXED 40 iterations (the wall-flux rule of ARCHITECTURE-v2 §8),
  where EVERY probe is a full loop evaluation (a split plus `B \times S` plate solves) — stated cost
  `40 \times` the fixed-flow run, mitigated by warm-starting the split's `initialMdot` from the previous
  probe (the shipped `PlateLoopSplitOptions.initialMdot`). Pump heat: `W_{hyd} = \dot m\,\Delta P/\rho`,
  `W_{shaft} = W_{hyd}/\eta`; `heatToFluid = true` adds `W_{shaft}` to the fluid at the pump
  (`h` after the pump = `h_{sink,out} + W_{shaft}/\dot m`), default false. NPSH and cavitation are a
  recorded non-goal; `PUMP_CURVE_NO_INTERSECTION`{crit} refuses when the system curve exceeds
  shutoff head.
- **D-E15-9 The closure has ONE scalar unknown and a data-deterministic exit.** Unknown: the return
  temperature `T_{ret}` (equivalently `h_{ret}`). Given `T_{ret}`: sink → `T_{chiller,out}` → pump →
  supply line → manifold (the shipped `runPlateLoop` march) → return line → a NEW `T_{ret}'`. Fixed
  point `T_{ret} = T_{ret}'` by damped Picard (`\omega = 0.7`) with a secant acceleration once two
  iterates exist and a safeguard halving on divergence (the `SAFEGUARD_OMEGA` pattern of
  `couple.cpp:30-32`), cap 20 (fixed, never adaptive), exit when `|T_{ret} - T_{ret}'| < 1\ \text{mK}`
  AND the duty changes by less than 0.1 % — permitted because NOTHING differentiates through this
  loop (ARCHITECTURE-v2 §8: tolerance exits are allowed where no FD Jacobian sits above). The
  station solves inside each evaluation are the shipped cold evaluations; `warmStart` is reset per
  station as today (`plate_loop.cpp:251`). The `setpoint` sink converges in ONE iteration by
  construction (the supply state does not depend on `T_{ret}`), which is why M1 can ship the
  machinery before M2 ships a sink that needs it. Non-convergence ⇒ `LOOP_CLOSURE_NOT_CONVERGED`{warn}
  with the best iterate, the `outerNotConverged` precedent. Cost is stated on the card:
  `\text{iterations} \times B \times S` plate solves.
- **D-E15-10 Builder coupling targets the EVAPORATOR part, and the coupled module gets a thermal
  sibling.** A NEW `AppState::applySecondaryLoopToEvaporator()` writes `mediumInletT = T_{ret}` and
  `mediumFlowCapacity = \dot m\,\bar c_p` into the graph's single Evaporator part (refusal strings
  follow the `applyPlateToLoop` shape: no evaporator / multiple evaporators / the loop has not run);
  `applyPlateToLoop` and `applyPlateLoopToLoop` stay textually untouched (they serve DX). The
  `fromCycle` sink (M3) is a NEW cryo_coupled entry `runSecondaryLoop(spec, tables, cycleSpec,
  props, backend)` that, per outer iterate, calls `solveSystem(withThermalEvaporator(cycleSpec,
  T_{ret}, C), props)` — a sibling of `withImposedLoad` with the same memoised props (`coupled.hpp:48-55`)
  — reads `Te` and `Qevap`, and hands `T_{chiller,out} = T_{ret} - Q_{evap}/C` to the pump.
  `coupled.cpp` / `coupled_internal.hpp` stay textually untouched (the seven plate-coupled goldens
  are the byte proof, the E13/P2 rule). The cycle's own `evapDP` is NOT written (it is a
  refrigerant-side ΔP; the coolant ΔP belongs to the pump). Readback into the Builder: the
  Evaporator Inspector shows `Supply T`, `Return T`, `\dot m`, fluid and "from secondary loop" when
  bound; a graph with a DX coldplate refuses with `SECONDARY_LOOP_NEEDS_THERMAL_EVAPORATOR`{crit}
  (the exactly-one-absorber rule, `compile.cpp:252-290`).
- **D-E15-11 Design file: optional keys on `plate.loop`, present-IFF, absent ⇒ byte-identical.**
  After `inlet` and before `e0Reference`, in this order: `fluid{kind, name, massFraction?, T0?,
  rho0?, rhoSlope?, cp0?, cpSlope?, k0?, kSlope?, mu0?, muLogSlope?, freezeT?, label?}`, `lines{supply{…LineSpec…, uaAmbient?, tAmbient?}, return{…}}`, `pump{kind,
  mdot?|volumeFlow?, a0?, a1?, a2?, efficiency?, heatToFluid?}`, `sink{kind, supplyT?, UA?, Tsat?}`.
  `parseLoopConfig` (`app_state.cpp:272-345`) adopts each sub-object ALL-OR-NOTHING (the ihsBlock
  rule: one malformed field ⇒ THAT sub-object absent, the loop otherwise loads — chosen over the
  E13 whole-block drop because a malformed pump must not erase an authored fluid); `loopToOjson`
  emits each present-IFF; `patchLoop` (`plate_document_patch.cpp:362-366`) gains four
  `patch.object` slots in the same order; presets clear; `loadDesign` without the keys clears stale
  state. The web preserves it raw (D-E13-19 covers the whole `loop` subtree). When `secondary` is
  present the authored `inlet.{mdotTotal, pressure, temperature}` keys STILL PERSIST (the
  PlateChannelsUI discipline — switching the sink radio never loses a typed value) but are
  SHADOWED by the derived state; the card says so in words.
- **D-E15-12 No engine-version bump; `(NO BUMP)` ledger entries in BOTH ledgers.** `types.hpp:214-320`
  gets an E15 entry (the D-E14-15 obligation) because M0 touches cryo_core (`LiquidPropTable::freezeT`)
  and the single-phase prep; `plate_loop.hpp:27-31` gets its own because M1 touches the loop engine.
  Rule: every E15 input is opt-in with a `{}`/absent default; absent ⇒ the shipped expressions in the
  shipped order; proved on the seven committed `native/tests/fixtures/*.design.json` and both loop
  fixtures by `--dump-plate-json` / `--dump-plate-loop-json` SHA matrices, exactly as E14/M4 recorded.
  `NATIVE_ENGINE_VERSION` stays `native-0.3.0`, `COUPLED_ENGINE_VERSION` stays `coupled-0.9.0`,
  `PLATE_LOOP_ENGINE_VERSION` stays `plate-loop-0.1.0`. THE NEXT BUMP of the loop ledger is the first
  change that moves a committed `modules/plateLoop/` fixture.
- **D-E15-13 Results: a present-IFF `PlateLoopResult::secondary{}` block.** `{supply, return,
  chillerOut: CoolantState; sinkDuty; lineDrops{supply, return}; lineHeatGain{supply, return};
  pumpDP; pumpHydraulicW; pumpShaftW; reynolds{supply, return}; inventory{lineVolume, plateVolume,
  totalMass}; freezeT?; freezeMarginK?; closureIterations; closureConverged; tableSha}` — declared
  LAST on `PlateLoopResult`, post-assigned, absent for every pre-E15 spec (the `channels`/`flooded`
  presence rule). `plateVolume` is `\sum` station `channels->channels[i].volume` (shipped field) or 0
  for E0 stations, disclosed. `canonicalPlateLoopResultJson` in `plate_cli_json.cpp` learns the block
  (the app-local canonicalisation lane rule, never a cryo_core adapter).
- **D-E15-14 E0 (uniform-h) stations: `Tcoolant` becomes a loop state; `hCoolant` stays authored.**
  E15 does NOT compute `h` for a uniform-h plate (that is a channel-geometry question the E0 mode
  deliberately does not ask); it hands the station the loop's supply temperature exactly as
  `marchBranch` hands `tRef` today (`plate_loop.cpp:288-295`). Recorded model boundary: an E0
  station on a glycol loop keeps whatever `hCoolant` the user typed; the results block says
  "`hCoolant` authored, not derived from the fluid" in that case.
- **D-E15-15 The Plate Lab UI grows a LOOP panel, not plate knobs.** The existing "Loop of plates"
  card gains four collapsible sections below the topology row — **Fluid** (kind radio: CoolProp
  liquid / Brine or solution (name + mass-fraction slider 0–60 %) / Library (IPA) / Custom (`T_0`
  and a value + slope field per property, the viscosity slope labelled as per-kelvin on `\ln \mu`,
  plus `freezeT`); the row shows `\rho, c_p, \mu, k` at
  the supply temperature and the freeze point as read-only text), **Pump** (fixed flow in kg/s or
  L/min, or curve coefficients + efficiency + "pump heat to fluid"), **Lines** (supply/return
  length, ID, bends, ambient UA + T), **Chiller** (sink radio: setpoint / evaporator UA / from
  Builder). Every string, threshold, note, row and tone lives in `loop_panel_model.{hpp,cpp}`
  (ctest `cryostudio::loop_panel_model`), the renderer owns widget order only (the `loop_panel.hpp`
  contract). The results section gains the D-E15-13 rows and a ΔP breakdown bar. The plate-sim card
  (`controls_panel.cpp`) is textually untouched except the D-E15-4 fluid selector replacing the
  fixed-Water hint. The `-y`/import/geometry cards are untouched. `cryostudio::determinism_guard`
  globs `ui/platelab`, so no clock or RNG can enter the editor.
- **D-E15-16 Headless CLI / ctest surface is the gate of every milestone.** New flags, each
  early-returning before `GpuWindow` exists (`headless_dispatch.cpp` precedence table): `--check-coolant-table
  <fluid.json> <out.json>` (M0: builds the table for a `CoolantFluidSpec` at a given P and span and
  dumps it canonically — the property-source gate, and the artefact the status table pins);
  `--run-plate-loop` / `--dump-plate-loop-json` carry the `secondary` block unchanged (M1+);
  `--apply-loop-to-evaporator` (M3: runs the loop, applies, re-solves the cycle, dumps both). New
  ctests: `props::incomp_table`, `props::custom_table`, `props::library_ipa` (M0);
  `coupled::secondary_loop` with injected evaluators (M1–M4, the `runPlateLoopWith` seam);
  `app::secondary_loop_config` (M1); `cryostudio::plate_e2e_loop_secondary_{setpoint,ua,cycle,curve}`
  (M1–M4); `cryostudio::loop_panel_model` extended (M5). CoolProp-gated tests are registered inside
  the existing `CRYO_BUILD_COOLPROP` guards; the CoolProp-free ones (`coupled::secondary_loop`,
  custom-table math) are registered outside them so the light preset gates the closure.
- **D-E15-17 Determinism, restated for the new code.** Grep guards unchanged (`coupled::determinism_guard`
  globs the lane); no `chrono`/`rand`/`hardware_concurrency`; every reduction in array-index order;
  `CRYO_HOST_THREADS=1` vs `=4` byte-replay on every new fixture; `-ffp-contract=off` unchanged; the
  table knots in the dump make a run reproducible; the closure's exit is data-deterministic (D-E15-9).
- **D-E15-18 What E15 deliberately does NOT unify or model.** Two-phase secondary loops (pumped CO₂,
  thermosiphons) — the loop stays `LoopPhase::SinglePhase` by refusal
  (`SECONDARY_LOOP_SINGLE_PHASE_ONLY`{crit}). Transient loop dynamics — the march refuses channels
  today (`transient.cpp:153-159`); loop thermal mass + the E9 march is the recorded follow-on, and
  the inventory block (D-E15-13) is sized so that follow-on has its number. Reservoirs, mixing
  valves, bypass legs, two chillers, a graph of coolant parts (D-E15-1), cavitation/NPSH, glycol
  crystallisation beyond the freeze-point margin, fouling, insulation conduction (ambient gain is
  `UA_{amb}` or watts, authored), the workshop router for coolant lines, any web execution.

## Lanes

Six independently mergeable stacked increments, each with a local demo before any push, each
[F] gate preceded by an adversarial review (D-E3-6/D-E4-6/D-E5-5; findings fixed or recorded
before the gate closes). Tiers: [S] mechanical/tests-to-spec, [O] well-specified modules with [F]
constant review, [F] contracts/numerics/integration.

- **M0 (α) — Fluid source: `CoolantFluidSpec` → `LiquidPropTable` for four kinds; the channels card
  fluid selector.** [F] `CoolantFluidSpec` + `LiquidPropTable::freezeT` + the kind-aware
  `PropsAPI` state factory (`coolprop_backend.cpp:330-344`: `"INCOMP"` factory for kind (b),
  `T_freeze` read); [O] `buildCoolantTable(props, spec, P, tLo, tHi)` in `cryo_props` replacing the
  body of `buildAppLiquidPropTable` (which becomes the kind-(a) arm, verbatim); [O] the IPA library
  entry promoted from `bath_ipa_props.cpp` (the bath keeps calling its own copy — byte-frozen);
  [O] trapezoid `h` for kinds (c)/(d); [S] `--check-coolant-table`; [S] design-file `channels.fluid`
  read/write/patch; [S] the selector on the channels card; [S] a fluid registry for the UI combos
  (`cryo_props::coolantLibrary()` — HEOS names, INCOMP names with their allowed fraction ranges,
  library tables). ~600 lines.
  Acceptance: (i) **absent ⇒ byte-identical**: with no `fluid` key the single-phase prep builds the
  SAME table as today (`cmp` of the canonical table dump before/after on the waterblock preset at
  300 K / 2e5 Pa), `plate::singlephase_golden_test` and `plate::singlephase_unit` unchanged, every committed
  fixture's `--dump-plate-json` SHA unchanged; (ii) `INCOMP::MEG-30%` at 2e5 Pa over [253, 293] K
  builds 64 knots with `h` ascending, `\rho` decreasing in T, `\mu` decreasing in T, `freezeT` present
  and REALIZED (pinned exact at 1e-9 rel on the first run; sanity-checked at M0 against the
  ASHRAE Fundamentals "Physical Properties of Secondary Coolants" freeze-point table for 30 %
  ethylene glycol by mass — the Handbook value is NOT quoted here because it was not opened for
  this plan); (iii) a `custom` constant fluid `\{\rho_0 = 1000, \mu_0 = 1e{-}3, k_0 = 0.6, c_{p,0} = 4000\}`
  with every slope 0 gives `h(T) = 4000\,(T - T_0)` to `\leq 1e{-}12` rel at every knot and the march's
  exit temperature equals `T_{in} + Q/(\dot m c_p)` to `\leq 1e{-}9\ \text{K}` on a 1 × 1 loop; the same
  fluid with `c_p' = 10` and `b = 0.03` gives `h` matching the closed form to `\leq 1e{-}12` rel and
  `\mu(T_0 + 20) = \mu_0 e^{-0.6}` to `\leq 1e{-}12` rel at the nearest knot; (iv) the `library` IPA table
  reproduces the eight `bath_ipa_props.cpp` knots EXACTLY (`==` on `\rho, \mu, k, c_p`) and
  `freezeT == 184` (`==`); (v) `INCOMP::Water` vs HEOS `Water` over [275, 350] K: the worst relative
  differences in `\rho`, `c_p` and `\mu` are REALIZED on the first run and pinned as tolerances
  (expected well inside 1 % for `\rho`/`c_p` and a few % for `\mu`; PROVISIONAL until measured — a
  cross-backend sanity, tolerance-gated, never byte);
  (vi) refusals: an unknown name ⇒ `COOLANT_FLUID_UNKNOWN`{crit}; a mass fraction outside the
  fluid's fitted range ⇒ `COOLANT_FRACTION_OUT_OF_RANGE`{crit} (read from CoolProp's own bounds,
  never a hand-typed table); a custom spec whose `\rho`, `k` or `c_p` reaches `\leq 0` inside the span,
  or any non-finite value ⇒ `COOLANT_TABLE_INVALID`{crit};
  a span clipped by `freezeT` or by the backend's `Tmin`/`Tmax` ⇒ `COOLANT_TABLE_CLIPPED`{warn};
  (vii) `SP_BOILING_ONSET` fires on a Water run whose wall crosses `Tsat` exactly as today and does
  NOT fire on an INCOMP run — `COOLANT_TABLE_CEILING` fires instead at `T_{hi}`; (viii) design file:
  a channels block without `fluid` serializes byte-identical (`--save-roundtrip` doc-preserving=1
  fresh-build=1); `{kind:"incomp", name:"MEG", massFraction:0.3}` round-trips with exactly those
  bytes after `inletTemperature`; a custom block with `T0`, four values and four slopes
  round-trips; malformed ⇒ absent
  with the channels block otherwise loading; (ix) `CRYO_HOST_THREADS=1` vs `=4` byte-equal on an
  INCOMP single-phase run; a second in-process run bitEqualF32.
  Gate: `ctest -R "props::(props_parity|sat_interp|inlet_quality|incomp_table|custom_table|library_ipa)|plate::(singlephase_golden_test|singlephase_unit|system|determinism_guard)|app::app_state|cryostudio::(plate_cli_json|save_roundtrip|headless_dispatch|cli_options)"` + the SHA matrix over the seven committed fixtures.
  Precondition: the CoolProp submodule initialised on the gating box.
  Demo: the waterblock preset solved on 30 % MEG at 263 K vs Water at 283 K from the CLI, with the
  realized `h_{mean}` drop and the laminar-regime disclosure read from `--dump-plate-json`.

- **M1 (β) — The closed loop: lines, fixed-flow pump, setpoint sink, inventory; the inlet becomes
  derived.** [F] `SecondaryLoopSpec` + `PlateLoopSpec::secondary{}` + `PlateLoopResult::secondary{}`
  (`plate_loop.hpp`); [F] the closure driver `runSecondaryLoop` in cryo_coupled wrapping the shipped
  `runPlateLoop` as its manifold evaluator (the `runPlateLoopWith` injection seam stays the test
  seam); [O] `secondary_lines.hpp` (header-only, CoolProp-free: ΔP, gain, Re, inventory per
  D-E15-6); [O] the setpoint sink; [S] `plate.loop` keys `fluid/lines/pump/sink` read/write/patch
  (D-E15-11), `effectiveLoopInlet()` deriving the inlet when `secondary` is present,
  `loopRunBlocker()` refusals; [S] `canonicalPlateLoop*Json` learning the block; [S] the two loop
  fixtures gain a sibling `plate-e15-loop-secondary-setpoint.design.json`. ~700 lines. No GUI beyond
  the run path already wired.
  Acceptance: (i) **absent ⇒ byte-identical**: both committed loop fixtures dump SHA-identical
  before/after; a `secondary` block with `sink.setpoint.supplyT` equal to the authored inlet T, a
  `fixedFlow` pump equal to the authored `mdotTotal`, NO lines and no pump heat dumps a
  `branches`/`mixedExit`/`totalDuty` subtree BYTE-IDENTICAL to the plain loop (the D-E13-20(e)
  identity carried through the derived inlet) with `secondary.closureIterations == 1` (`==`);
  (ii) **series exact rise with lines**: on a 1 × 1 E0 station at `Q` with supply/return lines
  carrying `q_{gain}` each, `T_{ret} - T_{sup} = (Q + q_{gain,ret})/(\dot m\,\bar c_p)` and
  `T_{sup} - T_{set} = q_{gain,sup}/(\dot m\,\bar c_p)` hold to the constant-cp custom fluid's
  `\leq 1e{-}9\ \text{K}` (the E13 `kSeriesScalarTolK` tier); (iii) **line ΔP is the shipped function**:
  `secondary.lineDrops.supply == singlePhaseDP(\dot m, line, \rho(\bar T), \mu(\bar T))` to `\leq 1e{-}12` rel
  recomputed in the test, and against hand Darcy–Weisbach at Re = 1e5 within 2 % (the §1.5 tier);
  (iv) **inventory**: `totalMass == \rho_{sup} V_{sup} + \rho_{ret} V_{ret} + \rho_{plate} V_{plate}` (`==` on
  the constant-density fluid) and `plateVolume == \sum` station channel volumes (`==`); (v) **the
  manifold pressure is the pump datum minus the supply drop**: station 1's `inlet.pressure ==
  pump.P - lineDrops.supply` exactly; (vi) **freeze guard**: a 30 % MEG loop whose setpoint sits
  3 K above `T_{freeze}` raises `COOLANT_FREEZE_MARGIN`; at `T_{freeze}` it refuses with
  `COOLANT_BELOW_FREEZE` and `ok == false`; (vii) **laminar disclosure**: 40 % MPG at 253 K in a
  12 mm line at 0.05 kg/s reports `Re < 2300` and `LINE_LAMINAR`; the same line on Water at 293 K
  reports turbulent and no warning; (viii) **cancel + failure shapes** inherited through the
  wrapper: a cancel before station 2 yields `cancelled == true`, `plateSolves` as pinned, the
  partial station list retained; (ix) design file: the new keys round-trip at the slot after
  `inlet`; a malformed `pump` leaves `fluid` adopted (the sub-object rule); presets clear;
  `loadDesign` without the keys clears stale state; (x) `CRYO_HOST_THREADS=1` vs `=4` byte-equal
  on the new fixture; rerun bitEqual; `coupled::determinism_guard` green; (xi) `(NO BUMP)` entries
  present in both ledgers.
  Gate: `ctest -R "coupled::(secondary_loop|plate_loop|plate_loop_split|determinism_guard)|app::(app_state|plate_loop_config|secondary_loop_config)|cryostudio::(plate_e2e_loop|plate_cli_json|cli_options|headless_dispatch|save_roundtrip)"` + both loop-fixture SHAs.
  Demo: the waterblock on a 30 % MEG loop, 20 L/min, 2 × 6 m of 12 mm line, chiller setpoint
  −15 °C: supply/return temperatures, ΔP breakdown, inventory and freeze margin from
  `--dump-plate-loop-json`.

- **M2 (γ) — The evaporator-UA sink and the real fixed point.** [F] the `evaporatorUA` sink and the
  D-E15-9 closure (damped Picard + secant + safeguard, cap 20, mK exit); [O] `hxHeatFlow` reuse;
  [S] `LOOP_CLOSURE_NOT_CONVERGED`; [S] fixture `plate-e15-loop-secondary-ua.design.json`. ~250 lines.
  Acceptance: (i) **the fixed point satisfies the sink law**: at convergence
  `|sinkDuty - (1 - e^{-UA/C})\,C\,(T_{ret} - T_{sat,e})| \leq 1e{-}9 \cdot sinkDuty` and
  `|sinkDuty - (totalDuty + \sum q_{gain} + W_{pump,fluid})| \leq 1e{-}6` rel (energy closure);
  (ii) **limits**: `UA \to \infty` (authored `1e12`) reproduces the setpoint sink at
  `T_{set} = T_{sat,e}` to `\leq 1e{-}6\ \text{K}`; `UA \to 0` refuses with `LOOP_SINK_INCAPABLE`{crit}
  rather than iterating to a runaway return temperature; (iii) **monotonicity**: raising `UA` by 2×
  strictly lowers `T_{sup}`; raising `\dot m` by 2× at fixed `UA` strictly lowers `T_{ret} - T_{sup}`
  (asserted on the realized values); (iv) **iteration count is a realized pin**: the demo converges
  in a pinned number of iterations (`==`) with the mK exit, the count is bit-stable across reruns
  and thread counts; a deliberately stiff case (small `C`, large `Q`) hits the cap, returns the best
  iterate and `LOOP_CLOSURE_NOT_CONVERGED`; (v) the setpoint fixture's bytes are unchanged
  (closure code path identical when the sink is setpoint); (vi) byte-replay and rerun as M1.
  Gate: `ctest -R "coupled::(secondary_loop|determinism_guard)|cryostudio::plate_e2e_loop_secondary_ua"` + the M1 SHAs.
  Demo: the same loop with a 1.2 kW/K evaporator at −22 °C: the realized supply temperature,
  the return temperature and the iteration count.

- **M3 (δ) — Builder coupling: the Evaporator part is the sink.** [F] `withThermalEvaporator` beside
  `withImposedLoad` in cryo_coupled (memoised props, `coupled.cpp`/`coupled_internal.hpp` textually
  untouched — `git diff` EMPTY is an acceptance bullet); [F] the `fromCycle` sink re-solving the
  cycle per iterate; [S] `applySecondaryLoopToEvaporator()`; [S] `--apply-loop-to-evaporator`;
  [S] the Evaporator Inspector readback rows (`inspector.cpp`, strings in the view model);
  [S] `SECONDARY_LOOP_NEEDS_THERMAL_EVAPORATOR`. ~450 lines.
  Acceptance: (i) **the ARCHITECTURE-v2 energy invariant holds across the seam**: at convergence
  `|Q_{evap,cycle} - sinkDuty| \leq 0.2\%` and `Q_{cond} = Q_{evap} + W_{comp}(1 - heatLoss) + heatGain_{suction}`
  ±0.2 % (the §1.2 tier); (ii) **apply writes the right part**: after apply the Evaporator node
  carries `mediumInletT == T_{ret}` and `mediumFlowCapacity == \dot m \bar c_p` (`==`), the coldplate
  node (if any) is byte-untouched, `cycleStale` is set; (iii) **the seven plate-coupled goldens are
  byte-frozen** and `coupled::coupled_golden` passes unchanged; (iv) **refusals**: a graph whose
  absorber is a DX coldplate ⇒ `SECONDARY_LOOP_NEEDS_THERMAL_EVAPORATOR`; no solved cycle ⇒ the
  `loopRunBlocker()` string pinned; (v) **the standalone and coupled sinks agree**: with the Builder
  evaporator's `UA` and the solved `Te` typed into an `evaporatorUA` sink, the two runs' `T_{sup}`
  agree to `\leq 1e{-}3\ \text{K}` (tolerance: the coupled path lets `Te` float); (vi) rerun bitEqual;
  thread byte-replay; `cycle_demo1 --check-spec` read-compat smoke still passes.
  Gate: `ctest -R "coupled::(secondary_loop|coupled_golden|coupled_parallel|determinism_guard)|app::app_state|cycle::cycle_golden_test|cryostudio::(plate_e2e_loop_secondary_cycle|cycle_demo1|builder_view_model)"`.
  Demo: a single-stage R404A chiller in the Builder with a thermal Evaporator, the loop bound,
  one apply, one cycle re-solve: `Te`, COP and the supply temperature read together.

- **M4 (ε) — Pump curve, operating point, pump heat.** [F] the bisection on `\ln \dot m` over
  `\Delta P_{pump} - \Delta P_{sys}` (fixed 40), warm-started split; [O] pump power + `heatToFluid`;
  [S] `PUMP_CURVE_NO_INTERSECTION`; [S] fixture `plate-e15-loop-secondary-curve.design.json`.
  ~250 lines.
  Acceptance: (i) **both curves meet**: `|\Delta P_{pump}(\dot m^*) - \Delta P_{sys}(\dot m^*)| \leq 1e{-}9 \cdot \Delta P_{pump}`
  after exactly 40 iterations (`==`, never fewer); (ii) **degeneracy**: a flat curve (`a_1 = a_2 = 0`)
  on a loop whose system curve crosses it at the authored fixed flow reproduces the fixed-flow run
  to `\leq 1e{-}9` rel on `\dot m` and byte-identically on every station block once `\dot m` is bit-equal
  (asserted); (iii) **pump heat**: `heatToFluid = true` raises `h` after the pump by exactly
  `W_{shaft}/\dot m` (`==` on the constant-cp fluid) and the sink duty by the same watts within the
  closure tolerance; (iv) a system curve above shutoff head refuses; (v) cost pin: `plateSolves`
  is a realized `==` pin equal to `40 \times` the fixed-flow run's count (the honest cost statement
  of D-E15-8); (vi) byte-replay and rerun.
  Gate: `ctest -R "coupled::(secondary_loop|determinism_guard)|cryostudio::plate_e2e_loop_secondary_curve"`.
  Demo: the M1 loop with a real pump curve: the operating flow, head and shaft power.

- **M5 (ζ) — The loop panel.** [S] the four sections of D-E15-15 in `loop_panel.cpp` with every
  string in `loop_panel_model.cpp`; [O] the custom-fluid editor model (pure, its own ctest rows:
  `T_0` + value/slope pairs, validation, the sign-crossing check, the `region_editor_model`
  precedent); [S] results rows + the ΔP breakdown; [S] the Evaporator Inspector rows (if not
  landed in M3). ~600 lines.
  Acceptance: (i) `cryostudio::loop_panel_model` pins every new string, tone and threshold; (ii) the
  custom-fluid editor surfaces `COOLANT_TABLE_INVALID` text before a run when a slope drives
  `\rho`, `k` or `c_p` through zero inside the authored span, and produces EXACTLY the
  `CoolantFluidSpec` the CLI fixture carries (`==` on the struct);
  (iii) the fluid readout row at the supply temperature matches the built table's interpolation to
  1e-9 rel; (iv) `cryostudio::determinism_guard` green with the new files; (v) **walkthrough
  (owner rule, recorded in the status doc before any push)**: open the M1 fixture, switch the fluid
  to 40 % MPG, set a −25 °C setpoint, see the freeze-margin advisory, switch the sink to
  evaporator UA, run, read supply/return/ΔP/pump power, bind the Builder evaporator, apply,
  re-solve, confirm `Te` moved; (vi) no `*_ENGINE_VERSION` bump.
  Gate: `ctest -R "cryostudio::(loop_panel_model|plate_panel_model|results_panel_model|plate_lab_view_model|determinism_guard)|app::(app_state|loadmap)"`.
  Demo: the walkthrough above.

## Risks and model boundaries

- **The incompressible backend is unverified on this box.** The submodule is not checked out here;
  the INCOMP facts above (`PT_INPUTS` only, `T_freeze`, the fluid set) were read from the sibling
  worktree's checkout and from CoolProp 6.6 as pinned. M0 (vi) reads fraction bounds from CoolProp
  itself for exactly this reason. If `INCOMP` through `AbstractState::factory` misbehaves under the
  w64devkit build, the fallback is the string `PropsSI` path the backend already keeps
  (`coolprop_backend.cpp:187`), slower but equivalent.
- **Isopropanol stays `correlation30`.** The 8-knot table's deeply-subcooled viscosity tail is a VFT
  extrapolation (its own provenance block says so). Promoting it to a loop fluid does not improve
  it; the loop's `Re` and `h` on IPA below ~250 K inherit that band, and the fluid row says so.
- **`Tsat` as a validity ceiling is a semantic overload** (D-E15-3), chosen over changing the [F]
  closure. The emitter mapping is one branch; if a third consumer of `Tsat` appears, split the
  field then.
- **Laminar glycol loops are the common case, and the Nu correlation is the closure's.**
  `singlePhaseNu(Re, Pr)` in `channels/correlations.cpp` is whatever E7β shipped; E15 does not
  retune it. A laminar-regime `h` under-prediction is a model boundary to disclose
  (`LINE_LAMINAR` is for lines; the station's own `SP_*` warnings cover the plate).
- **Cost.** Every closure iterate is a full loop evaluation; a pump curve multiplies that by 40. On
  the 2 × 2 E13 demo (four 1 mm plates) an iterate is seconds; on a 0.25 mm assembly it is minutes
  per iterate. The card prints the cost class (the `loopCostNote` precedent) and the closure
  iteration count is a realized pin, never a hidden retry.
- **Two "apply" verbs now exist** and target different parts (DX coldplate vs thermal evaporator).
  The card must name the target part in the button label, or a user will apply a chiller loop into
  the DX node and read a wrong `Te` with no warning.
- **Schema fragility** is reduced, not removed: sub-object all-or-nothing (D-E15-11) is a deliberate
  departure from E13's whole-block drop and is recorded as such.
- **The web preserves but does not display** the secondary block. A web user opening an E15 design
  sees a loop card that knows nothing about the chiller; that is the policy of record, stated here
  so nobody files it as a bug.

## Non-goals (E15)

Two-phase or transcritical secondary loops. Transient loop dynamics (recorded follow-on with the E9
march; the inventory block is its input). A graph of coolant parts (pump/manifold/reservoir
PartKinds) and routing coolant lines in the workshop. Multiple chillers, bypass or mixing valves,
reservoirs, tank stratification. Pump NPSH/cavitation, pump curves from a catalogue (coefficients are
authored). Freezing beyond a margin warning. Deriving `hCoolant` for E0 stations (D-E15-14).
Retuning `singlePhaseNu`. Any change to `applyPlateToLoop` / `applyPlateLoopToLoop`, to
`coupled.cpp`, to `singlePhase/*.cpp`, to `findLoadedCells`, or to the E14 authoring surfaces. Web
execution of any E15 block (`git diff --stat -- src` EMPTY is an acceptance bullet of every lane).
An engine-version bump.

## Owner decisions needed before M1 starts

1. **Where the block lives.** **ANSWERED 2026-10-30:** *"Trailing field."* ⇒ D-E15-1 stands:
   `PlateLoopSpec::secondary{}` declared last, the four optional keys inside the existing
   `plate.loop` object, `effectiveLoopInlet()` deriving the inlet when present,
   `runSecondaryLoop` wrapping the shipped `runPlateLoop` as its manifold evaluator. The
   separate `plate.coolantLoop` alternative is withdrawn.
2. **The custom-fluid authoring form.** **ANSWERED 2026-10-30:** *"Constants plus slopes sound a
   lot better."* ⇒ D-E15-2(d) rewritten: `T_0` plus a value and a slope per property, with the
   viscosity slope on `\ln \mu` so the curve can never cross zero; expanded into the same fixed-`N`
   table at prep; `h` in closed form. The knots-only form originally recommended is withdrawn;
   the knot TABLE survives only as the internal `LiquidPropTable` and as the library kind (c).
3. **Pump in M1.** **ANSWERED 2026-10-30:** *"We can defer the rest to M4."* ⇒ D-E15-8 stands:
   fixed flow in M1, the curve, operating-point search and pump heat in M4.
4. **Initial fluid library.** Recommendation: HEOS `Water`, `Ethanol`, `Methanol`; INCOMP `MEG`,
   `MPG` (glycols), `MEA` (ethanol–water), `MMA` (methanol–water), `MKA` (potassium acetate),
   `MKC` (potassium formate), `MNA` (NaCl), `MCA` (CaCl₂), `INCOMP::Water`; library `IPA`; `custom`.
   Anything else is a one-line registry row later.
5. **Chiller sink order.** Recommendation: standalone `evaporatorUA` (M2) BEFORE the Builder
   binding (M3), so the closure is gated on a closed form before the cycle solver sits inside it.
   Alternative: Builder-only, which would make the first fixed-point gate depend on a Newton solve.
