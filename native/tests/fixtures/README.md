# Native module reference fixtures

These JSON files are deterministic inputs and expected results for native CTest
module suites. They are owned by the native engine.

On 2026-08-04 they were detached from the retired web/native mirror: the
TypeScript module-fixture generator, byte gate, and npm scripts were removed.
The files are deliberately static native test data, not web golden outputs.

When a fixture-covered native behavior changes intentionally, update the
corresponding fixture in the same reviewed native change and retain the
determinism assertion in its CTest. Do not reintroduce a TypeScript generator
or an npm gate for this directory. System-level web validation remains under
`validation/golden/`.

CTest locates this directory through `CRYO_NATIVE_FIXTURES_DIR` (or the
CMake-configured default); a missing or malformed fixture is a hard failure.

## Loop-bearing design fixtures (E13/P2, E15/M1)

`plate-e13-loop-2x1.design.json` and `plate-e13-loop-series-e0.design.json` are the E13/P2
loop-of-plates designs (`cryostudio::plate_e2e_loop_{parallel,series}`); their
`--dump-plate-loop-json` SHA-256 is the absent-⇒-byte-identical proof every E15 lane re-reads.

`plate-e15-loop-secondary-setpoint.design.json` (E15/M1, `cryostudio::plate_e2e_loop_secondary_setpoint`)
is the M0 channels plate on a SECONDARY coolant loop: `plate.loop` carries the four D-E15-11
sub-objects after `inlet` — `fluid` INCOMP `MCA` (calcium-chloride brine) at a mass fraction of
0.28 (`freezeT` 234.17 K), `lines` 2 × 6 m of 19 mm tube, `pump` fixed flow at 30 L/min
(`volumeFlow` 5e-4 m³/s, converted at the table's low-knot = setpoint density in the engine),
`sink` setpoint 258.15 K (−15 °C), 200 W of bodies. The driver asserts the brine name and its
`freezeT`, and the ABSENCE of `COOLANT_TABLE_CEILING` and of the freeze rows (the functional
demo); its refusal arm re-runs the design at 230 K and requires `COOLANT_BELOW_FREEZE` first, and
its remap arm re-runs it with library IPA and requires exactly one `COOLANT_TABLE_CEILING` on the
station (the loop-station remap's positive half). History: M1 shipped this fixture as library IPA
through 12 mm at 20 L/min (ceiling present by design); superseded by the 2026-10-30 demo retarget
(`docs/design/e15-coolant-loop-status.md`, "Demo retarget").

`plate-e15-loop-secondary-curve.design.json` (E15/M4, `cryostudio::plate_e2e_loop_secondary_curve`)
is the MCA-28 % brine setpoint loop (the demo retarget: 2 × 6 m of 19 mm line, −15 °C, 200 W)
with the fixed-flow pump replaced by a pump CURVE `\Delta P_{pump} = a_0 + a_2 \dot m^2`
(`a_0` 135 kPa, `a_2` −187.5 kPa·s²/kg², efficiency 0.6; `volumeFlow` 5e-4 m³/s is the bisection
seed). The operating point is the fixed-40 bisection on `\ln \dot m`; the driver also runs the
design with `heatToFluid: true`, the 12 mm pressure-floor trial on the setpoint fixture
(`LOOP_PRESSURE_BELOW_FLOOR`, before the manifold at 30 L/min and post-solve at 22.5 L/min), a 10 Pa shutoff-head refusal (`PUMP_CURVE_NO_INTERSECTION`) and a zero-line 30 kPa arm whose station march clamps (`LOOP_PRESSURE_BELOW_FLOOR`).
