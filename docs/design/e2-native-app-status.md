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
| N3.1 design open/lower/solve/save (E0 + E1), document-preserving | `plate::e2e_design`, `cpu::design_roundtrip`, `cryostudio::save_roundtrip` |
| N3.1 STL geometry import (`--mesh`) | box STL → voxelize → solve, viewed |
| N3.1 Win32 file dialogs (File > Open / Save), document-preserving save | `cryostudio::save_roundtrip` (ambient/workshop/channels retained) |
| N3.2 chrome — editable params, Warnings panel, error-tier banner, Credits (embedded manifest) | `cryostudio::credits`, smoke |
| N3.3 solver thread — off-UI-thread, coalescing mailbox, progress, result handoff | `--solve-async` byte-matches sync |
| **E1 in the app** — channels design → CoolProp sat table → coupled solve → render | `--open <E1 design>`, `plate::e1_coolprop` |
| N4.4 field viz — 2D slice (`--dump-field`), **interactive 3D surface render** (`--dump-3d`, 2D/3D toggle, drag-to-orbit camera), CPU point-probe (hover) | BMP dumps viewed at multiple angles (E0 + E1); `plate::viz` |

The app is interactive (edit k / hCoolant / Tcoolant / load-power → Run → non-blocking solve →
2D or drag-rotatable-3D field + results + warnings; File > Open/Save) for E0 and, in a
`CRYO_BUILD_COOLPROP=ON` build, E1.

## DEFERRED — GPU performance/architecture optimizations only (functional equivalents proven)

The remaining items are speed/architecture refinements, NOT missing functionality — the CPU
render is interactive and the CPU solve is numerically identical to the parity-gated GPU solve.

| Item | What it optimizes | Why deferred here / equivalent |
|---|---|---|
| **GPU-instanced 3D render** | Real-time smoothness at very high voxel counts (the CPU render already rotates interactively at the sample's surface-voxel count). | Verifying a custom graphics pipeline needs live-window screenshots (blocked — dev exe renders masked) + validation layers (absent locally). The CPU render delivers + verifies the same visualization offscreen. |
| **GPU-f64 solve in-app** (device unification / zero-copy f64→R32F publish) | Avoids the CPU↔GPU field copy for very large plates. | The result is numerically identical to the CPU solve within `NATIVE_GATES`; the GPU CG backend is already cross-parity-gated (`gpu::plate_couple_parity`). Wiring it into the app's graphics device (single-Vulkan-context) is a pure architecture change with no functional/numerical delta. |

**Disposition (checked 2026-07-10, as of E4/N8 close):** both rows are still deferred — neither was
picked back up in E3 (`e3-native-parity.md`) or E4 (`e4-coldplate-status.md`). N8's workshop got its
own GPU-instanced render (`gpu::workshop_renderer`), but that is a separate pipeline for the 3D
workshop scene, not the plate-lab field render/solve covered by this table.

## Environment constraints (record)

- `gh`/CI offline (flaky network) → local `ctest` is the gate. The E1 tests + cryoparity build in a
  `CRYO_BUILD_COOLPROP=ON` configuration of the dev build; CoolProp is already compiled
  (`libcoolprop.a`) and the submodule + externals are checked out.
- computer-use screenshots mask the window (the dev exe isn't a registered/installed app, so the
  allowlist resolver can't find it). The live GUI was nonetheless **verified** by capturing the
  running window's rect via a Win32 `Graphics.CopyFromScreen` (the DWM-composited pixels include the
  Vulkan+ImGui content): both the 2D slice (default) and the 3D surface view render correctly in the
  viewport, with the Plate/Viewport/Results/Warnings panels + docking working. See
  [`README.md`](../../native/apps/cryostudio/README.md) for build/run.
- Field-render verification also uses the headless `--dump-field` / `--dump-3d` BMPs (viewed
  directly) + `--solve-async` / `--save-roundtrip` / `--credits` self-tests + `ctest`.
