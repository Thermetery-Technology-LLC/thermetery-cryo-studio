# E4 — Cold-Plate Lab upgrades: status

Records the state of E4 (P1–P4: mesh-import tools + v5 schema, floodedPool M1,
level-from-charge M2, flooded cycle exit). Plan of record:
[PLAN-E4-kickoff.md](../PLAN-E4-kickoff.md). Branch: `e3/n5-core` (continued — the E3/E4
interleave is recorded in E3 Amendment 2). Local `ctest` on the vendored w64devkit toolchain
plus the web vitest/goldens suites remain the gates of record.

## Status

| Item | State | Evidence |
|---|---|---|
| P1.0 [F] v5 schema contract (both sides, solve-time guards, round-trip byte tests) | **DONE — gate PASSED** (2026-07-07) | Web: `WettedMode` += 'floodedPool', `PlateSimInput.floodLevel`, `PlateLabState.floodLevel/meshImport` (+ `sanitizeMeshImport`), serializeDesign v5 (key order: floodLevel after wettedMode, meshImport after meshName), `runPlateSim` guard (`FLOODED_POOL_UNAVAILABLE` critical, error "floodedPool wetted mode is not solvable yet (E4/P2)"); vitest 732/732 (+4 new: v5 round-trip, hostile-meshImport sanitize, v4-absent-keys keep session, engine guard), tsc clean, exporter `--check` clean. Native: version bound 1–5 + save stamps 5, `PlateView.floodLevel`, BOTH WettedMode parse sites, `toString` ternary→SWITCH (trap pinned by the new `v5SchemaRoundTrips` byte check in app_state_test — fails against the old ternary), `app_state` encode/patch + `beginRunPlate`/`lowerDesign` thread floodLevel with the SAME value_or(0.5) so `--check-input-vs-lower` stays field-for-field, `simulate.cpp` guard byte-shared with the web. Fixtures regenerated ([F] byte audit: version + floodLevel + meshImport + canonical array reflow ONLY; plate fixtures re-emitted through the real web store WITH the sample mesh loaded so the sentinel meshName survives — first regen attempt nulled it, caught in audit; no trailing LF, e2e_design byte-compares raw file vs save()). `ctest` app 17/17, cpu 44/44 (design_roundtrip now pins v5 stamp + v6 rejection), coolprop 11/11; `--solve-async`; `--frames 60`; minimal-v1 still opens (legacy breadth) |
| P1.1 [S] web mesh helpers (rotate90/translate/splitComponents) + tests | pending | |
| P1.2 [O] web UI (MeshPanel import flow, multi-body store, Viewport3D per-body) | pending | |
| P1.3 [S] native port (stl.cpp helpers, Geometry card, import path) | pending | |
| P1.4 [O] load-map UX native port (typed fields + multi-select) | pending | |
| Gate P1 (v5 round-trips both directions + cpu-evap.stl E2E) | pending | |
| P2 floodedPool M1 | pending | |
| P3 level-from-charge M2 | pending | |
| P4 flooded cycle exit (or formal deferral past N8) | pending | |
| E4 exit review = N8 pre-flight checklist | pending | |

## Baseline (pre-E4 reference for every gate's "nothing regressed" clause)

- Native (post-N7.3, commit 99d1476): `ctest -L app` 17/17, `-L cpu` 44/44, `-L coolprop`
  11/11 in `dev-w64devkit-full`; `--solve-async` "matches sync=1"; `--frames 60` clean.
- Web (post load-map UX merge): vitest 53 files / 728 tests green; `tsc --noEmit` clean.
- Design files are v4; `validation/designs/` fixtures: demo1/demo2, minimal-v1,
  plate-e0/e1, segmented-suction-v4.
