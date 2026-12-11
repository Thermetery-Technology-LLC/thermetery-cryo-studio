> Exported on 2026-11-16 from the Claude doc "Cryo Studio reference case for the ANSYS twin" (https://claude.ai/artifact/247r8iHivG9AvmoULahGgb). The live doc is the current copy. Drawings are not in this export, and links to other tabs appear as plain words.

# Cryo Studio reference case for the ANSYS twin

Nov 16, 2026 · @Jiacheng Liu

Draft. This sheet asks for 13 ANSYS solves on two small models of one simple cold plate. The results stand in for bench measurements until hardware exists, and Cryo Studio's predictions are compared against them.

## Plate

The plate is a solid block with 8 straight, closed, rectangular channels and no manifolds. It is the default parallel-channel plate of Cryo Studio's planned plate generator (spec 2A), so the app can rebuild the same plate later.

&#91;embedded content: plate sections · across the channels and along one channel, to scale\]

| Dimension | Value | Where it comes from |
| --- | --- | --- |
| Length, along x | 80 mm | Spec 2A test values |
| Width, along y | 60 mm | Spec 2A test values |
| Height, along z | 10 mm | Spec 2A test values |
| Channels | 8, straight, along x | Spec 2A test values |
| Pitch | 6 mm | Spec 2A test values |
| Floor under the channels | 3 mm | Spec 2A test values |
| Cover over the channels | 3 mm | Spec 2A test values |
| Side wall | 7 mm each side | Spec 2A test values |
| Channel width | 4 mm | Derived from the pitch, the side wall and the 60 mm width |
| Fin between channels | 2 mm | Derived |
| Channel depth | 4 mm | Derived: 10 mm less the floor and the cover |
| End wall | 5 mm each end | Proposed here. Spec 2A names no default |
| Channel length | 70 mm | Follows from the end wall |

Coordinates: the origin is a bottom corner of the block, x runs along the channels, y across them and z upward. The channels fill x from 5 to 75 mm and z from 3 to 7 mm. Channel k, for k from 1 to 8, fills y from 7 + 6(k - 1) mm to 11 + 6(k - 1) mm. All corners are sharp.

Each channel is a 4 x 4 mm square duct with a hydraulic diameter of 4 mm and a flow area of 16 mm2.

## Models and boundary conditions

The twin should solve the problem Cryo Studio assumes, not a more realistic one. Cryo Studio has no 3-D flow field. It marches the coolant along each channel in one dimension, takes the heat-transfer coefficient from a correlation, and solves 3-D conduction in the solid. The settings below follow its code.

| Setting | Hydraulic model (TW-P runs) | Heated model (TW-R runs) |
| --- | --- | --- |
| Domain | Fluid only: the 8 channels between an inlet plenum and an outlet plenum | The full copper block with water in its 8 closed channels. No plenums |
| Inlet | Total mass flow, uniform, on the far face of the inlet plenum | Uniform velocity on each channel's end face at x = 5 mm, one eighth of the total flow each, at 300 K |
| Outlet | Constant pressure on the far face of the outlet plenum | Constant pressure on each channel's end face at x = 75 mm |
| Water properties | Constant, for 300 K and 2 bar: about 996.6 kg/m3 and 8.54e-4 Pa s | Varying with temperature at 2 bar |
| Solid | None | Copper, constant conductivity 390 W/m K |
| Heat input | None | Uniform flux on the heater: 20 x 20 mm, centred on the bottom face, x from 30 to 50 mm and y from 20 to 40 mm |
| Other outer surfaces | Not applicable | Adiabatic. No radiation, no ambient convection |
| Flow regime | Steady, laminar, no gravity | Steady, laminar, no gravity |
| Symmetry allowed | One channel pitch with symmetry planes | Half the plate about y = 30 mm |

Three points need care:

- **Plenums.** The corrected model assumes a still plenum at each channel end and charges a sharp-entrance and an exit loss. Give each plenum a cross-section of at least 10 times the total channel area of 128 mm2, for example 60 x 24 mm, and a length of 30 mm. Lengthen the outlet plenum if the exit jets reach the outlet boundary. Keep the channel mouths sharp-edged and flush with the plenum wall.
- **Why the heated model has no plenums.** Cryo Studio's plate keeps its 5 mm end walls as solid copper. Plenums cut into them would remove metal the app keeps.
- **Property values.** Cryo Studio reads water properties from CoolProp. Use your own library's values and state them in the notes.

## Run matrix

The request is 13 solves on two small models: 9 on a fluid-only hydraulic model and 4 on a heated model of the plate. Water enters at 300 K in every run.

**Hydraulic runs, isothermal.** Eight flows, evenly spaced on a log scale, covering a 4x range.

| Test id | Total flow (kg/s) | Reynolds number per channel |
| --- | --- | --- |
| TW-P01 | 0.0100 | 366 |
| TW-P02 | 0.0122 | 446 |
| TW-P03 | 0.0149 | 544 |
| TW-P04 | 0.0181 | 663 |
| TW-P05 | 0.0221 | 808 |
| TW-P06 | 0.0269 | 985 |
| TW-P07 | 0.0328 | 1201 |
| TW-P08 | 0.0400 | 1464 |
| TW-P05-FINE | 0.0221 | 808, on a finer mesh |

**Heated runs.** Three loads, each at its own flow, on a 20 x 20 mm heater.

| Test id | Heat load (W) | Total flow (kg/s) | Reynolds number per channel | Coolant temperature rise (K) |
| --- | --- | --- | --- | --- |
| TW-R01 | 100 | 0.010 | 366 | 2.4 |
| TW-R02 | 200 | 0.020 | 732 | 2.4 |
| TW-R03 | 300 | 0.040 | 1464 | 1.8 |
| TW-R02-FINE | 200 | 0.020 | 732, on a finer mesh | 2.4 |

Why these points:

- **Eight flows over a 4x range.** Cryo Studio's comparison tool rejects a pressure-drop set with fewer than 8 points or less than a 3x flow range.
- **All laminar.** The first comparison is of the laminar model. The flow is still developing along the whole 70 mm channel at every point, which is the effect the corrected model adds.
- **Load and flow change together.** Thermal resistance hardly depends on the load, so three loads at one flow would test the same thing three times. Changing the flow tests the heat-transfer model at three Reynolds numbers.
- **Finer-mesh repeats.** One per model, so the twin's own numerical error is known. Refine by about 1.5x in each direction.

For orientation only: the formulas in spec 2D put the channel pressure drop near 12 Pa at the lowest flow and 81 Pa at the highest, with a further 5 to 74 Pa of entrance and exit loss. These are estimates, not results. The numbers are small, so please converge pressure tightly.

## What to report

Two numbers per run carry the comparison: the plenum-to-plenum pressure drop for the hydraulic runs, and the heater's average temperature for the heated runs. The rest lets Thermetery explain a mismatch without asking for new solves.

| Run | Quantity | Definition |
| --- | --- | --- |
| TW-P | Pressure drop | Mass-weighted average total pressure on an inlet-plenum plane 10 mm upstream of the channel mouths, less the static pressure in the still part of the outlet plenum, away from the jets. This goes in the CSV |
| TW-P01, P05, P08 | Pressure along a channel | Static pressure against x on the centreline of a middle channel, as a small table |
| TW-P | Flow per channel | Only if all 8 channels were modelled |
| TW-R | Case temperature | Area-average temperature over the 20 x 20 mm heater footprint. This goes in the CSV, with sensor layout `SL-TWIN-AVG` |
| TW-R | Hottest point | Maximum solid temperature and its x, y, z |
| TW-R | Centre temperature | Temperature at the heater centre, x = 40 mm, y = 30 mm, z = 0 |
| TW-R | Coolant outlet temperature | Mass-weighted average over the 8 outlet faces |
| TW-R | Channel pressure drop | Inlet face to outlet face, per channel |
| TW-R | Energy balance | Heat picked up by the water against the heat applied |
| Both FINE runs | Mesh sensitivity | The change in pressure drop and in case temperature against the base mesh |

On the outlet side use static pressure, not total pressure. The exit jets still carry kinetic energy there, and the corrected model counts that energy as lost.

The case temperature is defined as an average because Cryo Studio computes its thermal resistance that way: the mean temperature of the heated cells, less the coolant inlet temperature, divided by the load. The hottest point and the centre temperature are for the later bench comparison, where a thermocouple reads one point.

Please add a short notes file: ANSYS product and version, mesh sizes, the water property values used, the symmetry used, and the residual levels reached.

## Files to return

Four files: two CSVs in Cryo Studio's bench layouts, the plate STL, and the notes file. The comparison tool reads the CSVs strictly, so please keep these rules:

- Line 1 starts with `#`. Save as plain UTF-8 with no byte-order mark.
- Column names, their order and the header keys are exactly as below. An extra, missing or renamed column is an error.
- SI units only: kg/s, Pa, K, W.
- Each `test_id` appears once. The FINE runs are not rows. Report them in the notes file.

**Pressure-drop file**, for example `twin-dpflow.csv`:

```
# schema: cryobench-bench-dpflow-v1
# rig_id: ANSYS-TWIN-01
# fluid: Water
# stl_sha256: <SHA-256 of the plate STL, 64 lowercase hex characters>
# dp_uncertainty_rel: <change in pressure drop between TW-P05 and TW-P05-FINE, as a fraction>
# t_uncertainty_K: <change in case temperature between TW-R02 and TW-R02-FINE, in K>
# mdot_uncertainty_rel: <the solver's mass imbalance, as a fraction of the flow>
# notes: ANSYS twin, not a rig measurement. <product, version, date>
test_id,mdot_kg_per_s,dP_Pa,T_in_K
TW-P01,0.0100,<dP>,300
TW-P02,0.0122,<dP>,300
TW-P03,0.0149,<dP>,300
TW-P04,0.0181,<dP>,300
TW-P05,0.0221,<dP>,300
TW-P06,0.0269,<dP>,300
TW-P07,0.0328,<dP>,300
TW-P08,0.0400,<dP>,300
```

**Thermal file**, for example `twin-rjc.csv`:

```
# schema: cryobench-bench-rjc-v1
# rig_id: ANSYS-TWIN-01
# fluid: Water
# stl_sha256: <same value as above>
# dp_uncertainty_rel: <same value as above>
# t_uncertainty_K: <same value as above>
# mdot_uncertainty_rel: <same value as above>
# notes: ANSYS twin, not a rig measurement. T_case_K is the area average over the heater footprint.
test_id,Q_W,T_case_K,T_coolant_in_K,mdot_kg_per_s,sensor_layout_id
TW-R01,100,<T_case>,300,0.010,SL-TWIN-AVG
TW-R02,200,<T_case>,300,0.020,SL-TWIN-AVG
TW-R03,300,<T_case>,300,0.040,SL-TWIN-AVG
```

**Plate STL.** Export the heated model's solid, the copper block with its 8 internal channels, as one STL in millimetres at the coordinates above. Its hash goes in both CSV headers. On Windows: `certutil -hashfile plate.stl SHA256`, pasted in lowercase.

The three uncertainty lines are required by the file format. For a twin they hold the mesh sensitivity and the mass imbalance, as shown, in place of instrument accuracy.

## Open items before sending

These are for Thermetery to settle. Delete this section before the sheet goes to the ANSYS engineer.

| Item | Proposed here | Why it is open |
| --- | --- | --- |
| End wall | 5 mm | Spec 2A names no default. Check every dimension against the generator's default plate once build step 2A.1 exists |
| Heater position | Centred on the bottom face | Spec 2A gives the size and 200 W, not the position |
| Heated runs | Load and flow change together | The validation guide asks for 3 or more loads. This meets it, but each load has its own flow. The plain alternative is all three at 0.020 kg/s |
| Names | `ANSYS-TWIN-01` and `SL-TWIN-AVG` | Both are new. The repo's rig names are `THM-RIG-NN`, and twin files must never be mistaken for rig data |
| Case temperature | Average over the heater | It matches the app's own thermal resistance. A bench thermocouple reads one point, so the bench needs its own sensor layout |
| Pass bands | The tool's own: 15 % for pressure drop, 25 % for thermal resistance | A twin has no sensor noise, so tighter bands may be right |
| Size of the request | 13 solves | Confirm it fits the ANSYS time. The smallest useful set is the 8 TW-P runs, TW-R02 and TW-R02-FINE |

Two things to expect:

- **Today's model should miss on pressure drop.** It charges no entrance or exit loss and uses round-pipe friction. By the spec's formulas those losses are a quarter to a half of the total here. Closing that gap is the purpose of spec 2D.
- **This plate is probably not the bench plate.** The estimated total pressure drop is about 17 to 155 Pa, which suits a twin but is small for a bench transducer. A bench plate also needs real manifolds and fittings, which this plate leaves out on purpose.
