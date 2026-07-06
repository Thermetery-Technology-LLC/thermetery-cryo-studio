# E2 — Native application (Cryo Studio) status

Records the state of E2 (the native app: N3 ImGui shell + N4 CHT lab + viz). Companion to
[gate-c2-audit.md](gate-c2-audit.md) (Gate C2 numerical, PASSED). Local gates run on the vendored
w64devkit toolchain + RX 6800M; `gh`/CI is offline on this box, so the local `ctest` suite is the
gate of record.

## Marquee gate — Gate C2 E2E (design → solve → render → match): CLOSED (E0 + E1)

A web-shaped design file opens natively, lowers to the same `PlateSimInput` the web engine
produces, solves, and matches the web (`wasm-cpu`) oracle within the case's tolerance gates — for
BOTH the E0 (uniform-h) and E1 (coupled channels) paths.

Chain: design JSON → `DesignFile::open` (document-preserving; `save()` **byte-reproduces** the
on-disk E0 fixture = the web's `JSON.stringify(_,2)`) → `cryo::plate::lowerDesign` (1:1 port of the
web store→worker lowering) → E1: build the CoolProp saturation table (`buildE1Table` = channelsPrep
port) → `cryo::plate::simulatePlate` → compared to `expected/wasm-cpu/` within `NATIVE_GATES`.

Evidence (ctest): `plate::e2e_design` (E0 design vs oracle), `plate::system` (E0 + E1-synthetic),
`plate::e1_coolprop` (r134a E1 via CoolProp `satTableBuild` vs oracle). The shipping app runs the
same chains: `cryostudio --open <design>` solves E0 (Tmax 261.86 K) and E1 (R134a coupled, Tmax
280.48 K, 4 outer iterations), async == sync byte-for-byte, and renders the field.

## DONE (this cycle)

| Item | Evidence |
|---|---|
| N3.0 shell — GLFW + Vulkan + Dear ImGui docking, main loop | `--frames N` clean; RX 6800M |
| N3.A `simulatePlate` orchestrator | `plate::system` |
| N3.1 design open/lower/solve/save (E0 + E1), document-preserving | `plate::e2e_design`, `cpu::design_roundtrip` |
| N3.1 STL geometry import (`--mesh`) | box STL → voxelize → solve, viewed |
| N3.2 chrome — editable params, Warnings panel, error-tier banner, Credits (embedded manifest) | `cryostudio::credits`, smoke |
| N3.3 solver thread — off-UI-thread, coalescing mailbox, progress, result handoff | `--solve-async` byte-matches sync |
| **E1 in the app** — channels design → CoolProp sat table → coupled solve → render | `--open <E1 design>`, `plate::e1_coolprop` |
| N4.4 field viz — 2D colorized slice (`--dump-field`), **3D surface-voxel render** (`--dump-3d` + interactive 2D/3D toggle), CPU point-probe (hover) | BMP dumps viewed (E0 + E1); `plate::viz` |

The app is interactive (edit k / hCoolant / Tcoolant / load-power → Run → non-blocking solve →
2D/3D field + results + warnings update) for E0 and, in a `CRYO_BUILD_COOLPROP=ON` build, E1.

## DEFERRED — remaining refinements (env-constrained, not unfinished logic)

| Item | Why | Mitigation |
|---|---|---|
| **Interactive GPU-instanced 3D viewport** (real-time) + **GPU-f64 solve in-app** (device unification, true zero-copy f64→R32F publish) | Live-window screenshots are blocked here (the dev exe isn't name-resolvable for computer-use → windows render masked), and there are no Vulkan validation layers locally to debug a graphics pipeline. | The **CPU** 3D surface render (`--dump-3d`) delivers + verifies the 3D visualization offscreen; the GPU CG backend is cross-parity-gated (`gpu::plate_couple_parity`) and numerically equivalent within `NATIVE_GATES`. |
| **Win32 `IFileOpenDialog` open/save dialogs** | Pure UI plumbing; verifiable only via a live window. | `--open <design>` + `--mesh <stl>` cover the full interchange path headlessly. |

## Environment constraints (record)

- `gh`/CI offline (flaky network) → local `ctest` is the gate. The E1 tests + cryoparity build in a
  `CRYO_BUILD_COOLPROP=ON` configuration of the dev build; CoolProp is already compiled
  (`libcoolprop.a`) and the submodule + externals are checked out.
- Live-window screenshots blocked → field verification is via the headless `--dump-field` /
  `--dump-3d` BMPs (viewed directly) + `--solve-async` / `--credits` self-tests + `ctest`.
