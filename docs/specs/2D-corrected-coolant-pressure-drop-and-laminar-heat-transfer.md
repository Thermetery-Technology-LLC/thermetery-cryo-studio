# 2D · Corrected coolant pressure drop and laminar heat transfer

The native single-phase channel model gets friction from the true flow area and duct shape, developing-flow friction, port losses and a consistent acceleration term. Laminar h now depends on duct shape and thermal entrance length. Cold-plate pressure drop and die temperature then respond to channel shape and length, which an engineer needs when trading flow length against fin pitch.

**Size:** L, 13 to 18 engineer-days. **Depends on:** 2B, 2C; 1C for steps 4 and 7 only.

Basis for the estimate: One new correlation module, a march and h-field rewrite, plumbing in two orchestrators, a self-golden mechanism, six re-pins, loop status re-dumps, an E16 rerun and process docs. The couple.hpp alias moved to 2B; the engine-stamp field, plate_summary split rows and E15 re-dumps moved in. The export_stamp count pin, the export_tables test and the export-formats doc add about one day.

## What the user gets

- Friction uses the real flow area and shape: a square duct uses fRe_D 56.9 and a 10:1 duct 84.7, not a round pipe of the same Dh (today about 1.4x and 2.9x high in laminar flow).
- Laminar h is highest at the channel inlet and falls toward the fully developed value for that duct shape, in both Uniform and Adaptive runs.
- Plate Lab shows a 'ΔP split' row (friction, ports, acceleration) for the highest-ΔP channel; the parts sum to that channel's ΔP. The channel table shows ΔP in Pa or kPa instead of 0.0 kPa.
- The accuracy chip names the model; its tooltip gives the uncertainty and says turn and header losses are not included.
- Single-phase results carry e7-sp-native-1.0.0 (Uniform: provenance engineVersion; Adaptive: new channelsEngineVersion), and the release notes list the changed numbers. 2E run history marks older runs 'stale: engine updated'.
- Two-phase, supercritical and all web results stay byte-identical.

## How it works today

| Behaviour | Code |
| --- | --- |
| Friction: the march passes only the bin Dh to the round-pipe singlePhaseDP with bendCount 0. That function rebuilds A = pi\*D^2/4 and Re = 4\*mdot/(pi\*mu\*D) with 1.5 um roughness. The web march is the same (CP-02 confirmed). | [march.cpp:38](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/singlePhase/march.cpp#L38), [march.cpp:61](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/singlePhase/march.cpp#L61), [lineLoss.cpp:61](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/cycle/src/lineLoss.cpp#L61), [lineLoss.cpp:62](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/cycle/src/lineLoss.cpp#L62), [lineLoss.hpp:19](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/cycle/include/cryo/cycle/lineLoss.hpp#L19), [march.ts:113](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/engine/plate/channels/singlePhase/march.ts#L113) |
| Acceleration is G_b^2/rho_b - G_a^2/rho_a. At an area change this is twice the Bernoulli change. No port or other minor loss is charged anywhere. | [march.cpp:64](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/singlePhase/march.cpp#L64), [march.cpp:67](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/singlePhase/march.cpp#L67) |
| h = singlePhaseNu(Re,Pr)\*k/Dh: LAMINAR_NU 4.36 below Re 2300, a linear blend to gnielinskiNu(4000,Pr), Gnielinski above 4000. This is frozen decision D-E7-8 (CP-03, VAL-07 confirmed). | [hField.cpp:16](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/singlePhase/hField.cpp#L16), [correlations.cpp:108](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/correlations.cpp#L108), [correlations.cpp:113](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/correlations.cpp#L113), [correlations.hpp:15](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/include/cryo/plate/channels/correlations.hpp#L15), [hField.ts:13](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/engine/plate/channels/singlePhase/hField.ts#L13), [PLAN-E7-kickoff.md:343](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/PLAN-E7-kickoff.md#L343) |
| Uniform geometry comes from channelGeodesic: nBins clamped to 10..200, A = cells\*dx^3/ds, Pw = faces\*dx^2/ds, 3-bin smoothing, Dh = 4A/Pw. ChannelBins holds no shape data. On the straight 5 x 4 mm fixture bin 23 is empty and the smoothed A reads 13.3 and 30 mm^2 at the dip and ends. | [geodesic.cpp:350](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/geodesic.cpp#L350), [geodesic.cpp:385](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/geodesic.cpp#L385), [geodesic.cpp:390](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/geodesic.cpp#L390), [geodesic.cpp:406](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/geodesic.cpp#L406), [geodesic.hpp:34](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/include/cryo/plate/channels/geodesic.hpp#L34), [geodesic-straight-channel.json:1](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/tests/fixtures/modules/geodesic/geodesic-straight-channel.json#L1) |
| A connected multi-leg cavity sums all legs into one bin area. branched is set by the 1.5x volume heuristic or an unreachable outlet, and raises an Info warning. | [geodesic.cpp:420](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/geodesic.cpp#L420), [couple.cpp:207](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/singlePhase/couple.cpp#L207) |
| Adaptive takes A from cut-cell cross-areas and Pw from projected CAD wall area. It accepts only convex, monotone ducts with area change up to 1.5x, and reuses the same march and h field. | [adaptive_channels.cpp:313](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/adaptive_channels.cpp#L313), [adaptive_channels.cpp:355](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/adaptive_channels.cpp#L355), [adaptive_channels.cpp:142](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/adaptive_channels.cpp#L142), [adaptive_channels.cpp:153](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/adaptive_channels.cpp#L153), [adaptive_channels.cpp:485](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/adaptive_channels.cpp#L485), [adaptive_channels.cpp:488](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/adaptive_channels.cpp#L488) |
| Bend losses exist only for refrigerant lines (Le/D 15 per 90 degrees). Adaptive stores a centreline that nothing uses for losses. | [lineLoss.cpp:23](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/cycle/src/lineLoss.cpp#L23), [lineLoss.cpp:34](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/cycle/src/lineLoss.cpp#L34), [adaptive_channels.cpp:164](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/adaptive_channels.cpp#L164) |
| The split between separately sealed channels balances the march dP with a finite-difference Newton step, audited against a cap of 12. | [couple.cpp:248](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/singlePhase/couple.cpp#L248), [flowSplit.cpp:93](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/singlePhase/flowSplit.cpp#L93), [couple.cpp:606](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/singlePhase/couple.cpp#L606) |
| Versions and pins: native stamps e7-sp-0.2.0 (mirror of web). Adaptive stamps adaptive-hmm-0.1.0 for every closure. The golden test gates native Tmax and dP against the web oracle. Pins: solver_thread dP 29.11 Pa and hMean 628.5; curve e2e -58351.5 Pa; EXPECT_ITER 3 and 6. The GUI Waterblock template defaults to Adaptive. | [couple.hpp:32](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/include/cryo/plate/channels/singlePhase/couple.hpp#L32), [types.hpp:62](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/include/cryo/types.hpp#L62), [adaptive_plate.cpp:624](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/adaptive_plate.cpp#L624), [adaptive_field.hpp:74](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/include/cryo/adaptive_field.hpp#L74), [singlephase_golden_test.cpp:158](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/tests/singlephase_golden_test.cpp#L158), [solver_thread_test.cpp:425](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/tests/solver_thread_test.cpp#L425), [plate_e2e_loop_secondary_curve.cmake:136](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/plate_e2e_loop_secondary_curve.cmake#L136), [CMakeLists.txt:1173](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/CMakeLists.txt#L1173), [CMakeLists.txt:1192](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/CMakeLists.txt#L1192), [app_state.cpp:1073](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1073) |
| The native single-phase stamp is a separate literal, E7_SP_ENGINE_VERSION_NATIVE, not an alias of types.hpp. A bump of types.hpp alone reaches no native single-phase result. | [couple.hpp:32](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/include/cryo/plate/channels/singlePhase/couple.hpp#L32), [couple.cpp:616](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/singlePhase/couple.cpp#L616), [types.hpp:62](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/include/cryo/types.hpp#L62) |
| ResultProvenance has eight members today: backend, precisionF64, deterministicByte, engineVersion, the optional tecEngineVersion, ihsEngineVersion and coupledEngineVersion, and audits. PlateSimResult::provenance is itself optional. ChannelResult carries a 0-based int id. | [types.hpp:481](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/include/cryo/types.hpp#L481), [types.hpp:485](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/include/cryo/types.hpp#L485), [types.hpp:500](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/include/cryo/types.hpp#L500), [types.hpp:501](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/include/cryo/types.hpp#L501), [types.hpp:1653](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/include/cryo/types.hpp#L1653), [types.hpp:1404](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/include/cryo/types.hpp#L1404) |
| The E15 status record (E15 is the secondary coolant loop work) pins loop-fixture dump SHAs and walkthrough numbers, such as dPCommon 5369.2 Pa and pump ΔP 67.5 kPa. The plate inside the loop runs the single-phase march. | [e15-coolant-loop-status.md:84](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/design/e15-coolant-loop-status.md#L84), [e15-coolant-loop-status.md:101](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/design/e15-coolant-loop-status.md#L101), [e15-coolant-loop-status.md:170](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/design/e15-coolant-loop-status.md#L170) |
| The web tie-back in the golden test compares warning codes only, through compareWarningSets. | [singlephase_golden_test.cpp:166](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/tests/singlephase_golden_test.cpp#L166), [singlephase_golden_test.cpp:170](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/tests/singlephase_golden_test.cpp#L170) |
| The chip 'single-phase h: fully-developed laminar (conservative)' is pinned in both UIs by the retired string manifest. The channel table prints dP in kPa to one decimal. | [results_panel_model.cpp:152](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/results_panel_model.cpp#L152), [bathStringParity.json:66](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/src/ui/platelab/bathStringParity.json#L66), [results_panel_model.cpp:132](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/results_panel_model.cpp#L132) |

## Design

### Placement and versioning

Native engine only, Uniform and Adaptive. The 2026-10-31 policy (CLAUDE.md:70-74) lets engines diverge, and a web port would regenerate web goldens for a secondary target. singlePhaseNu and singlePhaseDP stay as they are for the two-phase, supercritical and line callers. 2B lands first: it makes E7_SP_ENGINE_VERSION_NATIVE an alias of cryo::E7_SP_ENGINE_VERSION and bumps native and web together. 2D then moves only native to the new series e7-sp-native-1.0.0. types.hpp E7_SP_ENGINE_VERSION changes, and its comment says the web mirror is broken on purpose. Each stamped version string keeps one definition, so the bump reaches every native single-phase result (couple.cpp:616). Adaptive gets ResultProvenance::channelsEngineVersion, stamped beside adaptive-hmm-0.1.0 only when single-phase channels ran. This follows the tecEngineVersion precedent (types.hpp:489) and avoids bumping algorithmVersion for closures whose numbers do not change. The same PR adds channelsEngineVersion to 1C's engineStamp(result) in export_stamp.cpp. It moves the ResultProvenance member-count pin in export_stamp_test.cpp from 8 to 9 and names the new field there. Export stamps and 2E's 'stale: engine updated' status then read it. 1C owns knownEngineVersions() and the stamp for absent provenance and for SystemResult. types.hpp is [F]-owned (native/libs/app/CMakeLists.txt:10), so its changes go in the single phase-2 [F] work item. Once the native self-golden exists, any warning-text or byte change on it takes a recorded bump (CLAUDE.md:137-140, :166-167).

### Duct shape (one per channel)

New singlePhase/duct.hpp: DuctShape {areaC, gamma, alpha, fReD, nuH1, nuT} and ductShapeFromBins(bins, extraLength). areaC = volume/(L + extraLength). Uniform passes dx, because the geodesic L runs centre to centre over L/dx + 1 layers. Adaptive passes 0. Dh_c is the median of bins.Dh, which is independent of the ds/dx ratio. gamma = areaC/Dh_c^2. Binned per-bin area artifacts (empty or doubled bins) never enter the shape or any loss coefficient. branched channels use the square values, because leg counting fragments on the branched fixture. Per-bin A, Dh, G and Re stay as today. The orchestrators build the shape once per channel. SinglePhaseMarchInput and SinglePhaseFieldPack gain a trailing const DuctShape\* duct; null means ductShapeFromBins(bins, 0). This keeps the aggregate initialisers at adaptive_channels.cpp:485 and :487 valid.

### Momentum

marchSinglePhaseChannel replaces singlePhaseDP with three parts. First, the apparent-friction increment between bin edges j\*ds and (j+1)\*ds, using the current bin's Re and Dh. Second, port losses at bin 0 and after the last bin, referenced to G_c = mdot/areaC, assuming a plenum at each port. Third, the mid-flux acceleration. SinglePhaseMarchResult gains dpFriction, dpPorts and dpAccel. The pressure floor logic is unchanged and also applies after the outlet port. Port losses read no port coordinates, so they follow whatever ports 2B's resolveChannelPorts resolves. A later per-port K must attach to the same ChannelFlowSpec inlet and outlet regions, not a new port list. Turn, header, contraction and expansion losses move to follow-up 2D-B. On the repo's own fixtures, robust event detection needs its own R&D.

### Heat transfer

liquidH becomes singlePhaseDuctNu(Re, Pr, shape, x_a, x_b). It returns the bin-mean laminar value: fully developed Nu_H1 blended (n = 5) with a wall-shear-scaled Leveque term. Transition and turbulence follow the monotone blend in formulas. Nu_H1 is the point value, because metal walls equalise around the perimeter. h stays wall-independent, so the outer CHT loop is unchanged.

### Results and user interface

types.hpp adds ChannelDpParts {friction, ports, acceleration} and optional ChannelResult::dPParts, post-assigned only on single-phase (the presence rule), with writeOpt/readOpt in json_adapters.cpp. The Adaptive FluidChannel (adaptive_channels.cpp:418) carries the parts. Native chip: 'single-phase h: developing laminar, duct shape'. The tooltip text comes from constants in duct.hpp, not from UI code. The split row and the per-channel ΔP use fmtDeltaP. results_panel_model owns the chip, the ΔP column text and the split rows; renderers hold no strings. 1C's plate_summary export carries the split as long-format rows, one set per channel with dPParts. Scope is channel\<id>, as in 1C's other per-channel rows. Quantities are dP_friction, dP_ports and dP_accel, each in kPa, placed directly after that channel's length row. The rows come from the same results_panel_model helper, so screen and file agree. Long-format rows are additive under 1C's rule, so there is no cryostudio-export-N bump. docs/export-formats.md lists the three quantities. 2E's history section sits below the existing warning list. The manifest entry is deleted. The web keeps its engine and chip; its tooltip gains one sentence saying desktop numbers differ. That is the shared web-minimum rule: no file keys are added, so nothing needs raw preservation. If 1D's docs/user quotes the old chip or 'ΔP (kPa)', the same commit updates it, so cryostudio::help_docs stays green.

### Uncertainty and failure handling

Stated as follows. h: +5 %/-20 %; the lower bound is Nu_T/Nu_H1 = 0.83 on a square, and one-sided heating in low-k plates can fall below it. Friction: +/-15 %. Ports: +/-50 %. Transition 2300-4000: +/-25 %. Turn and header losses are omitted, so ΔP is a lower bound for serpentine and manifold plates. Guards: gamma below pi/4 clamps to circle values; the closed-form x\*f(x) is finite at x = 0; churchillF keeps its Re floor. No new warning codes. The pressure floor raises the existing marchPressureFloor warning. The web tie-back keeps comparing codes through compareWarningSets (singlephase_golden_test.cpp:170), which 2C filters to drop unexpected THIN_FEATURE\_\* entries.

## Formulas

- **Shape factor and equivalent aspect ratio.** `gamma = A_c/Dh_c^2; gamma >= 1: alpha = 2*gamma - 1 - 2*sqrt(gamma^2 - gamma); gamma < 1: t = min(1, (1-gamma)/(1-pi/4)), value = v_square + t*(v_circle - v_square)`
    - Valid range: pi/4 <= gamma; branched channels use alpha = 1
    - Check value: Straight fixture: A_c = 20 mm^2, Dh_c = 4.444 mm gives alpha = 0.8 (1e-9); circle gamma = 0.7854
    - Source: Rectangle identity A/Dh^2 = (1+alpha)^2/(4\*alpha); circle A/Dh^2 = pi/4
- **Fully developed laminar friction.** `fRe_D = 96*(1 - 1.3553a + 1.9467a^2 - 1.7012a^3 + 0.9564a^4 - 0.2537a^5); circle 64`
    - Valid range: 0 <= a <= 1, laminar
    - Check value: a=1: 56.9; a=0.5: 62.2; a=0: 96; a=0.1: 84.7
    - Source: Shah and London, 1978, Laminar Flow Forced Convection in Ducts
- **Laminar-equivalent Reynolds number.** `Re* = Re*64/fRe_D; f_fd = churchillF(Re*, 1.5e-6/Dh)`
    - Valid range: all Re; equals fRe_D/Re when laminar
    - Check value: Re\*/Re = 1.125 (a=1), 0.667 (a=0), 1.0 (circle)
    - Source: Jones, 1976, J. Fluids Eng. 98:173-181; Churchill, 1977
- **Apparent friction product.** `F(x) = x*f_app = sqrt(13.76^2*w^2*x*Dh/Re + (f_fd*x)^2); dP_f = (F(x_b) - F(x_a))*G^2/(2*rho*Dh); w = 1 (Re<=2300), 0 (Re>=4000), linear between`
    - Valid range: x >= 0; current bin Re, Dh
    - Check value: Circle, Fanning fRe_app at x+ = 0.01: 37.9 vs Shah 1978 38.55; at 0.05: 22.2 vs 21.7
    - Source: Muzychka and Yovanovich, 2009, J. Fluids Eng. 131:111105 (Fanning 3.44, n = 2)
- **Port losses.** `dP_ports = 0.5*G_c^2/(2*rho_in) + 1.0*G_c^2/(2*rho_out), G_c = mdot/A_c`
    - Valid range: Plenum at each port
    - Check value: Constant rho: 1.5\*G_c^2/(2\*rho)
    - Source: Crane Co., 2009, Technical Paper 410 (sharp entrance 0.5, exit 1.0)
- **Acceleration.** `dP_acc = 0.5*(G_a + G_b)*(G_b/rho_b - G_a/rho_a)`
    - Valid range: Single-phase liquid
    - Check value: Constant A: G^2\*(1/rho_b - 1/rho_a); constant rho: (G_b^2 - G_a^2)/(2\*rho)
    - Source: Discretised dP = -G dv
- **Fully developed laminar Nu.** `Nu_H1 = 8.235*(1 - 2.0421a + 3.0853a^2 - 2.4765a^3 + 1.0578a^4 - 0.1861a^5); Nu_T = 7.541*(1 - 2.610a + 4.970a^2 - 5.119a^3 + 2.702a^4 - 0.548a^5); circle 4.364 / 3.657`
    - Valid range: 0 <= a <= 1
    - Check value: a=1: 3.61 / 2.98; a=0.5: 4.13 / 3.39; a=0: 8.235 / 7.541
    - Source: Shah and London, 1978
- **Thermal entrance, bin mean.** `Nu_Lev = 1.302*(fRe_D/64)^(1/3)*(Dh*Re*Pr)^(1/3)*1.5*(x_b^(2/3) - x_a^(2/3))/(x_b - x_a); Nu_lam = (Nu_H1^5 + Nu_Lev^5)^(1/5)`
    - Valid range: Laminar, liquids
    - Check value: Local coefficient 1.302 (circle), 1.490 (parallel plates); x_a = 0 mean 1.953 (circle). Circle local x\* = 0.01: 6.26 vs Shah-London 6.16
    - Source: Leveque asymptote scaled by wall shear (Shah and London, 1978); n = 5 from Muzychka and Yovanovich, 2004, J. Heat Transfer 126:54-61
- **Transition and turbulent blend.** `N_L = Nu_lam(2300, x); 2300<Re<=4000: Nu = (1-t)*N_L + t*max(N_L, gnielinskiNu(4000,Pr)), t = (Re-2300)/1700; Re>4000: Nu = max(gnielinskiNu(Re,Pr), N_L)`
    - Valid range: Re > 2300
    - Check value: Continuous to 1e-9 at 2300 and 4000; nondecreasing in Re over 2000-5000 at x\* = 1e-3
    - Source: Existing scheme, correlations.cpp:107; Gnielinski, 1976

## Design file

- **Change:** none. No design-file key is added or removed.
- **Versioning:** No design-file version change. Result JSON gains optional ChannelResult dPParts and provenance channelsEngineVersion, both absent on non-single-phase paths. The native single-phase engine version becomes e7-sp-native-1.0.0, after 2B's joint native and web bump.
- **Web app:** None in the engine or goldens; the web stays at the value 2B sets. Files open unchanged in both apps. The same file gives different single-phase dP and h by policy, and the web tooltip says so in one sentence.

## Changes by file

| File | Kind | Change |
| --- | --- | --- |
| `native/libs/plate/include/cryo/plate/channels/singlePhase/duct.hpp` | add | DuctShape, ductShapeFromBins, correlation declarations, uncertainty and tooltip constants |
| `native/libs/plate/src/channels/singlePhase/duct.cpp` | add | Shape, fRe_D, Nu_H1, Nu_T, F(x), singlePhaseDuctNu with transition |
| `native/libs/plate/CMakeLists.txt` | modify | Add duct.cpp; add duct to the test foreach list |
| `native/libs/plate/include/cryo/plate/channels/singlePhase/march.hpp` | modify | Input gains const DuctShape\* duct; result gains dpFriction, dpPorts, dpAccel; header text |
| `native/libs/plate/src/channels/singlePhase/march.cpp` | modify | Friction, ports, mid-flux acceleration; drop lineLoss include; header text |
| `native/libs/plate/include/cryo/plate/channels/singlePhase/hField.hpp` | modify | Pack gains duct pointer; D-E7-8 header note superseded |
| `native/libs/plate/src/channels/singlePhase/hField.cpp` | modify | liquidH calls singlePhaseDuctNu with bin edges |
| `native/libs/plate/src/channels/singlePhase/couple.cpp` | modify | Shape per ChannelGeom (extraLength dx); pass at :251 and :341; post-assign dPParts after :552. Rebase on 2B's port-block edit at :116-133. |
| `native/libs/plate/src/adaptive_channels.cpp` | modify | Shapes per channel (extraLength 0); pass at :485 and :487; FluidChannel parts; dPParts at :609 |
| `native/libs/plate/src/adaptive_plate.cpp` | modify | Stamp channelsEngineVersion when single-phase channels are present |
| `native/libs/core/include/cryo/types.hpp` | modify | ChannelDpParts, ChannelResult::dPParts, ResultProvenance::channelsEngineVersion, version e7-sp-native-1.0.0 (native only, after 2B). Listed in the phase-2 [F] work item. |
| `native/libs/core/src/json_adapters.cpp` | modify | writeOpt/readOpt for dPParts and channelsEngineVersion |
| `native/apps/cryostudio/export_stamp.hpp` | modify | File added by 1C; absent at 195252e. Document channelsEngineVersion as a field engineStamp joins. |
| `native/apps/cryostudio/export_stamp.cpp` | modify | File added by 1C. engineStamp(PlateSimResult) writes ;channels=\<channelsEngineVersion> after ;coupled= and before ;adaptive=, when the field is present. If knownEngineVersions() lists literals rather than the version constants, add e7-sp-native-1.0.0. |
| `native/apps/cryostudio/tests/export_stamp_test.cpp` | modify | File added by 1C. ResultProvenance member-count pin goes from 8 to 9 and names channelsEngineVersion; the field gets a sentinel that must appear in the stamp. |
| `native/apps/cryostudio/export_tables.cpp` | modify | File added by 1C. plate_summary appends long-format rows per channel with dPParts: scope channel\<id>, quantities dP_friction, dP_ports and dP_accel in kPa, directly after that channel's length row, from the results_panel_model helper. |
| `native/apps/cryostudio/tests/export_tables_test.cpp` | modify | File added by 1C. Split rows only for single-phase channels; they sum to the channel dP; format line stays cryostudio-export-1. |
| `docs/export-formats.md` | modify | File added by 1C. plate_summary section lists dP_friction, dP_ports and dP_accel under channel\<id>, in kPa, after length. The engine_version rule lists ;channels=\<v> after ;coupled=\<v>. Marked additive, no format bump. |
| `native/apps/cryostudio/ui/platelab/results_panel_model.cpp` | modify | Chip, tooltip, ΔP split row helper, fmtDeltaP in table; the split-row helper 1C's plate_summary reuses |
| `native/apps/cryostudio/ui/platelab/results_panel.cpp` | modify | Column header 'ΔP (kPa)' becomes 'ΔP' |
| `native/apps/cryostudio/tests/results_panel_model_test.cpp` | modify | New chip text at :1184; split row only for single-phase |
| `native/apps/cryostudio/tests/plate_cli_json_test.cpp` | modify | dPParts and channelsEngineVersion presence rules |
| `native/apps/cryostudio/tests/solver_thread_test.cpp` | modify | Re-pin :419-437 from the new self-golden |
| `native/apps/cryostudio/CMakeLists.txt` | modify | Re-record EXPECT_ITER at :1173 and :1192 with reasons |
| `native/apps/cryostudio/plate_e2e_loop_secondary_curve.cmake` | modify | Re-record the suction pressure at :136; recheck refusal arms |
| `native/tests/fixtures/plate-e15-m0-meg30-ceiling.design.json` | modify | Raise power only if the 600 W case no longer crosses 373.15 K |
| `native/libs/plate/tests/singlephase_golden_test.cpp` | modify | Byte-gate the native self-golden, fail when missing, --gen writes missing only; keep web tie-back on mixed exit T, mdot, warning codes through the 2C-filtered compareWarningSets |
| `native/libs/plate/tests/singlephase_unit_test.cpp` | modify | Momentum identities and parts tests |
| `native/libs/plate/tests/duct_test.cpp` | add | Formula check values and fixture shapes |
| `validation/golden/expected/native-sp/plate-sp-waterblock.json` | add | Native self-golden (additive) |
| `src/ui/platelab/bathStringParity.json` | modify | Delete the single-phase chip entry |
| `src/ui/platelab/resultsPanelModel.ts` | modify | One tooltip sentence at :539 |
| `docs/design/sp-duct-model.md` | add | Model, sources, uncertainty; formulas as LaTeX in code spans |
| `docs/PLAN-v2.md` | modify | Dated, append-only amendment recording the native-only bump; decision number assigned at kickoff in landing order |
| `docs/PLAN-E7-kickoff.md` | modify | Annotate D-E7-8 as superseded natively |
| `docs/design/e7-noncycle-status.md` | modify | Status row with command-verified evidence |
| `docs/design/e15-coolant-loop-status.md` | modify | Re-record the loop-fixture dump SHAs and walkthrough values 2D moves (:84, :101, :170). Loop lines keep singlePhaseDP; plate ΔP and dPCommon move. If 2F merged first, re-dump all six and update its rows. |
| `docs/design/e16-default-workload-evidence.json` | modify | Re-run Waterblock qualification evidence |
| `docs/design/e16-release-qualification.md` | modify | Updated Waterblock repeat times |
| `docs/RELEASE-NOTES.md` | modify | Unreleased entry after 2B's: native version and changed numbers |

## Build steps

1. **Duct module** (2 days). duct.hpp/.cpp and duct_test. No caller yet, so every gate stays byte-identical. No prerequisite.
2. **Momentum rewrite** (2 days). march.cpp parts and singlephase_unit tests. Single-phase pins break from here. No prerequisite.
3. **h field and transition** (1.5 days). hField.cpp; check that ctest -L plate passes except single-phase pins. No prerequisite.
4. **Result plumbing** (2.5 days). Needs 2B merged: its couple.hpp alias, joint bump and couple.cpp port edits. Also needs 1C's stamp plumbing merged (export_stamp and export_stamp_test). Shapes in both orchestrators, dPParts, FluidChannel, provenance field, adapters, native-only version, plate_cli_json test. In the same PR, add channelsEngineVersion to 1C's engineStamp(result) and move export_stamp_test's member-count pin from 8 to 9.
5. **Self-golden** (1.5 days). Needs 2C merged, so its warnings are in the golden when first committed. Generator and fail-on-missing gate; commit native-sp golden; re-pin solver_thread.
6. **Re-pins and qualification** (3 days). Curve cmake, both EXPECT_ITER, ceiling fixture, flow-split convergence check, E16 Waterblock three-process rerun. Re-dump the loop fixtures and re-record the E15 status SHAs and walkthrough values. Land before 2F; if 2F merged first, re-dump all six and update its rows.
7. **UI, release notes, docs, review** (3 days). Chip, split row, table, manifest, web tooltip. dP_friction, dP_ports and dP_accel long-format rows in 1C's plate_summary, with export_tables_test and docs/export-formats.md; this part needs 1C's CSV builders merged. docs/user labels if quoted; release notes and PLAN-v2. Run gates:web. The phase-2 adversarial review covers this before the [F] gate.

## Acceptance tests

1. **Formula check values** (unit)
    - Where: native/libs/plate/tests/duct_test.cpp (ctest plate::duct, labels cpu;plate)
    - How: Evaluate each formula at its check points; add Shah-London rectangular thermal-entry values for alpha 1, 0.5, 0.25.
    - Passes when: fRe_D and Nu at a = 0, 0.5, 1 and circle within 0.5 %; Leveque local 1.302 and 1.490; circle apparent friction within 3 % of Shah; rectangular entry within 10 %; transition continuous to 1e-9 and nondecreasing over Re 2000-5000.
2. **Shape from fixtures** (unit)
    - Where: plate::duct with native/tests/fixtures/modules/geodesic/
    - How: ductShapeFromBins on channelGeodesic output, extraLength dx.
    - Passes when: Straight: alpha = 0.8 within 1e-9. Serpentine (1 mm square): fRe_D within 3 % of 56.9 and Nu_H1 within 4 % of 3.61. Branched: square values.
3. **March identities** (unit)
    - Where: plate::singlephase_unit
    - How: Synthetic bins with the fixture table (rho varies with T).
    - Passes when: Adiabatic constant area: dP = F integral + 1.5\*G^2/(2 rho) within 1e-9; heated constant area: dpAccel = G^2(1/rho_out - 1/rho_in) within 1e-9; adiabatic area step: Bernoulli; parts sum to dP; reruns bit-identical.
4. **Native self-golden** (golden)
    - Where: plate::singlephase_golden_test, validation/golden/expected/native-sp/plate-sp-waterblock.json
    - How: Run the gate; delete the file and run again.
    - Passes when: Byte match with engineVersion e7-sp-native-1.0.0; mixed exit T within 0.001 K of web; missing file fails; --gen refuses to overwrite.
5. **Engine stamp covers channelsEngineVersion** (unit)
    - Where: native/apps/cryostudio/tests/export_stamp_test.cpp (1C's ctest)
    - How: Build engineStamp(result) for an Adaptive single-phase result and for a two-phase result. Run 1C's member-count probe.
    - Passes when: The single-phase stamp contains ;channels=e7-sp-native-1.0.0, after any ;coupled= part and before any ;adaptive= part; the two-phase stamp has no ;channels= part; leaving the field out of engineStamp fails the test. The member-count pin reads 9. e7-sp-native-1.0.0 is in knownEngineVersions().
6. **Plate summary split rows** (unit)
    - Where: native/apps/cryostudio/tests/export_tables_test.cpp (1C's ctest)
    - How: Build plate_summary for a single-phase and a two-phase result.
    - Passes when: Three rows per single-phase channel, scope channel\<id>, quantities dP_friction, dP_ports and dP_accel, unit kPa, directly after that channel's length row. They sum to that channel's dP within 0.1 Pa (1e-4 kPa). The two-phase summary has none. Earlier rows are unchanged and the format line stays cryostudio-export-1.
7. **Other paths unchanged** (golden)
    - Where: ctest -L plate, -L app; npm run gates:web
    - How: Full batteries.
    - Passes when: Two-phase, supercritical, bath, E0, transient pass unedited; no web expected file changes; two-phase dumps carry no dPParts key.
8. **Loop and coolant e2e** (headless)
    - Where: cryostudio::plate_e2e_loop_secondary\_{curve,ua,cycle}, plate_e2e_coolant_ceiling
    - How: Run after re-pinning.
    - Passes when: 1-vs-4-thread dumps byte-identical; refusal arms refuse with the same first code; COOLANT_TABLE_CEILING fires; FlowSplit audit converged; E15 status SHAs match the new dumps.
9. **Results presentation** (unit)
    - Where: cryostudio::results_panel_model, bath_string_parity
    - How: Present single-phase and two-phase results.
    - Passes when: New chip only for single-phase; split row sums to channel dP within 0.1 Pa; manifest gate green on both sides; results_panel.cpp holds no chip or split text.
10. **E16 Waterblock qualification** (headless)
    - Where: docs/design/e16-release-qualification.md procedure
    - How: Three fresh processes at the 0.5 mm policy.
    - Passes when: Each at most 45 s and 512 MiB, converged.
11. **Manual GUI check** (manual-gui)
    - Where: cryostudio.exe, Plate Lab
    - How: 1. Choose design Waterblock (opens Adaptive); run. 2. Read chip, tooltip, ΔP split. 3. Double the mass flow; run. 4. Switch discretization to Uniform; run. 5. Run step 1 in the previous release exe.
    - Passes when: Chip reads 'developing laminar, duct shape'; tooltip names e7-sp-native-1.0.0; parts sum to the channel ΔP; ports part rises 3.6-4.4x in step 3; step 4 shows the same chip; step 5 Tmax is higher than step 1.

## Edge cases

- Empty or doubled bins keep today's per-bin G and Dh artifacts; shape and ports never use them.
- L over 200 dx gives ds > dx; volume-based A_c is unaffected.
- Voxel round channels read gamma about 1.27 (alpha about 0.37), so h is about 10 % high; Adaptive CAD areas give circle values.
- Dead pockets inflate A_c and flatten alpha.
- Branched cavities use square values; the Info warning stays.
- Re > 4000: developing friction off; laminar entrance value floors h near the inlet.
- Port losses can reach the pressure floor (existing warning).

## Risks

| Risk | Mitigation |
| --- | --- |
| Re-pinned e2e arms change meaning. | Record why each pin moved; retune only fixture flow or power. |
| Engineers compare with old reports. | Version string, tooltip, release notes, 2E run history. |
| Overrides user-frozen D-E7-8. | Amendment and open question 1 before merge. |
| Optimistic h for low-k or one-side-heated plates. | Stated lower bound; design note flags polymer plates. |
| Entrance-peaked h adds outer iterations past the 45 s envelope. | E16 rerun in step 6. |
| Serpentine ΔP still low without turns. | Tooltip says lower bound; follow-up 2D-B. |
| 2F pins loop SHAs and walkthrough values that 2D then moves. | Build 2D before 2F; 2F reads the values from the status record at merge. If 2F merges first, 2D re-dumps all six. |

## Out of scope

- Equal flow split within one connected cavity (CP-01); the flow-network tier is a later phase. The split between sealed channels keeps its mechanism.
- Turn, header, contraction and expansion losses (follow-up 2D-B).
- Two-phase, supercritical and loop lines (keep singlePhaseDP and singlePhaseNu).
- Web engine port.
- Sieder-Tate, simultaneous-development Pr term, turbulent entrance.
- User K, roughness or calibration multipliers.
- Tmax/Rjc band (VAL-06), ledger renaming (VAL-03), sub-grid fins (CP-07).
- A one-time notice on opening designs; users learn of the change from release notes and 2E's engine-updated status.

## Open questions

1. Approve superseding D-E7-8 natively while the web keeps Nu 4.36? Recommended: approve it with a PLAN-v2 amendment.
2. Schedule 2D-B (turns, headers, area changes), and which bend-K source for mm laminar channels? Recommended: keep serpentines Uniform-only and labelled as a lower bound, use a parallel-bore plate for gate 2, and schedule 2D-B early in phase 3.
3. Fixed plenum port K, or editable per-port K (new design-file keys on 2B's ChannelFlowSpec regions)? Recommended: a fixed K now; an editable K adds design-file keys and touches 2B's port model.
4. H1 as the point value, or the midpoint of T and H1? Recommended: H1, with the stated lower bound.
5. Calibration multipliers now, or after bench data (CP-09)?

## Shared with other specs

- native/libs/core/include/cryo/types.hpp ChannelResult and ResultProvenance (1C, 2E); phase-2 [F] work item (2A, 2B, 2F)
- native/libs/core/src/json_adapters.cpp
- native/apps/cryostudio/ui/platelab/results_panel_model.cpp and results_panel.cpp (1C, 2E); 2D owns the panel model rule
- 1C's export_stamp: engineStamp and the ResultProvenance member-count pin (2D edits); knownEngineVersions() owned by 1C (1C, 2E)
- 1C's export_tables plate_summary and docs/export-formats.md: 2D adds the dP split long-format rows (1C, 2E)
- Loop e2e fixtures and cmake (2F)
- docs/design/e15-coolant-loop-status.md SHAs and walkthrough values (2F)
- singlePhase/couple.cpp port handling and the E7_SP version alias (2B)
- Geodesic binning and RESOLUTION_LOW (2C); compareWarningSets filter (2C)
- docs/user quoted labels and cryostudio::help_docs (1D)
- src/ui/platelab/bathStringParity.json
- docs/RELEASE-NOTES.md, docs/PLAN-v2.md (1A ledger rule)

## Not verified

These points could not be confirmed without building or running the app.

- Size of the change on plate-sp-waterblock and the Waterblock preset.
- Whether EXPECT_ITER 3 and 6, the curve refusal arms and the 600 W ceiling still hold.
- The E16 45 s envelope after the change.
- That Adaptive ctests pin no single-phase values (adaptive_channels_test reads as invariant checks).
- Shah-London rectangular thermal-entry values (not transcribed offline) and the M&Y 2004 n = 5 citation (from memory).
- Per-channel mdot tie-back to the web within 0.0005.
- Exact attach point for channelsEngineVersion in adaptive_plate.cpp.
- File paths of 2B's resolveChannelPorts and 1D's docs/user. 1C's spec names export_stamp, export_tables, csv_format, their tests and docs/export-formats.md; none exists in the repo yet.
- Whether 1C's knownEngineVersions() derives from the version constants, so e7-sp-native-1.0.0 enters it without a literal edit.
- Which of the six E15 loop dumps actually change; all are expected to, since the plate runs the single-phase march.
