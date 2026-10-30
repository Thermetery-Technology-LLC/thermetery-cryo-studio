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
is the M0 MEG-30 % channels plate on a SECONDARY coolant loop: `plate.loop` carries the four
D-E15-11 sub-objects after `inlet` — `fluid` INCOMP MEG 30 %, `lines` 2 × 6 m of 12 mm tube,
`pump` fixed flow at 20 L/min (`volumeFlow` 3.3333e-4 m³/s, converted at the setpoint density
in the engine), `sink` setpoint 263.15 K (−10 °C). The kickoff's −15 °C demo setpoint sits
BELOW the fluid's realized freeze point (258.574 K) and refuses with `COOLANT_BELOW_FREEZE`;
the committed fixture sits 4.58 K above it so the ctest can require `ok=1` and still exercise
`COOLANT_FREEZE_MARGIN` (recorded in `docs/design/e15-coolant-loop-status.md`).
