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
