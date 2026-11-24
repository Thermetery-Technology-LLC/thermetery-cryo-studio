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

## Thin-feature fixtures (E18 spec 2C)

`plate-2c-thin-fin.stl` and `plate-2c-thin-fin.design.json` are the input of
`cryostudio::plate_e2e_thin` (`apps/cryostudio/plate_e2e_thin.cmake`, spec 2C acceptance test 9).
The STL is an ASCII mesh in millimetres: a 20 x 20 x 3 mm base with a 0.4 mm fin at x 9.8 to
10.2 mm, y 0 to 20 mm, z 3 to 9 mm. It is one closed, outward-wound shell of 36 triangles, the
same extrusion as `finSoup()` in `libs/plate/tests/thin_features_test.cpp` (the (x, z) profile swept
along y, end caps tiled by rectangles with no T-junction). How it was generated and checked
watertight is in the 2C.4 entry of `docs/design/e18-plate-authoring-status.md`. The design is v5,
Uniform at a 1 mm voxel, `wettedMode` `allExceptBase`, manual coolant temperature (no CoolProp), one
50 W load rect on the base. It names the mesh and saves `meshImport.loadFace` `-z`, so
`--import-stl` keeps the STL's own frame instead of the `-y` default of a fresh import. At 1 mm the
fin falls between voxel centres and the run raises one `THIN_FEATURE_LOST` (Warning) that names a
0.2 mm voxel; at 0.2 mm the run is silent. The test compares two runs with each other; no expected
output is stored.

The design names its mesh without embedding it, so opening it in the window and importing
`plate-2c-thin-fin.stl` (spec 2C's manual GUI script, test 10) shows the import notice "Legacy design
restored. Component assignments require review because the original geometry was not embedded."
That is expected: the design has no source body and no hidden body, so nothing is pending review and
the run is not blocked (`AppState::importPlateMesh`, the `legacyNamed` branch). The headless
driver does not assert the notice.
