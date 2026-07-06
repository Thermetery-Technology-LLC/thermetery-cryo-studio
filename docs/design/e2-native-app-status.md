# E2 — Native application (Cryo Studio) status

Records the state of E2 (the native app: N3 ImGui shell + N4 CHT lab + viz) as of the design→
solve→render→match closure. Companion to [gate-c2-audit.md](gate-c2-audit.md) (Gate C2 numerical,
PASSED). All local gates run on the vendored w64devkit toolchain + RX 6800M; `gh`/CI is offline on
this box, so the local `ctest` suite is the gate of record.

## Marquee gate — Gate C2 E2E (design → solve → render → match)

**Closed for the E0 path, adversarially audited.** A web-shaped design file opens natively,
lowers to the same `PlateSimInput` the web engine produces, solves, and matches the web
(`wasm-cpu`) oracle within the case's own tolerance gates.

Chain: `validation/designs/plate-e0-sample-200w.design.json`
→ `DesignFile::open` (document-preserving v1..4; `save()` **byte-reproduces** the on-disk file =
the web's `JSON.stringify(_, 2)` shape, untouched `ambient`/`workshop` sections preserved)
→ `cryo::plate::lowerDesign` (1:1 port of the web store→worker lowering:
`effectiveTcoolant` / `effectiveChannelSpec` / `channelsPrep`)
→ `cryo::plate::simulatePlate`
→ compared to `validation/golden/expected/wasm-cpu/plate-e0-sample-200w.json`
within `toleranceGates.plate` (dTmaxK 1e-3, rjcRelTol 5e-4).

Evidence: `plate::e2e_design` ctest (PASS); the shipping app runs the same chain
(`cryostudio --open <design>` → Tmax 261.86 K, byte-identical field to the sample). An Opus
adversarial audit confirmed the test is a genuine web-oracle parity proof (not circular) and found
no Critical/High bugs; its Medium/Low findings were fixed (refrigerant-unresolvable and blank-mesh
now error instead of silently mis-solving; the interchange proof strengthened to `save()==file`).

## DONE (this cycle)

| Item | Evidence |
|---|---|
| N3.0 shell — GLFW + Vulkan + Dear ImGui docking, main loop | `--frames N` clean; RX 6800M |
| N3.A `simulatePlate` orchestrator (runPlateSim port) | `plate::system` (E0 + E1-synthetic) |
| N3.1 design open/lower/solve/save (E0), document-preserving | `plate::e2e_design`, `cpu::design_roundtrip` |
| N3.2 chrome — editable params, Warnings panel, error-tier banner, Credits (embedded manifest) | `cryostudio::credits`, smoke |
| N3.3 solver thread — off-UI-thread solve, coalescing mailbox, progress, result handoff | `--solve-async` byte-matches sync |
| N4.4 v0 viz — CPU-colorized 2D slice, `--dump-field` BMP export, CPU point-probe (hover) | visual dump + `plate::viz` |
| Field render | `--dump-field` BMP (blue-cool→red-hot under the load, 5 channel voids); viewed |

The app is interactive (edit k / hCoolant / Tcoolant / load-power → Run → non-blocking solve →
field + results + warnings update) and non-blocking.

## DEFERRED (with reasons)

| Item | Why | Note |
|---|---|---|
| **E1 in the interactive app** (channels → CoolProp sat table → coupled solve) | CoolProp submodule is not checked out + `CRYO_BUILD_COOLPROP=OFF`; a fetch (flaky network on this box) + multi-minute CoolProp build + reconfigure is needed. | The E1 **numerics are already gated** (`plate::system` e1-synthetic, `plate::couple*`). Only the app wiring + build config is pending. The app rejects E1 designs cleanly with a clear message. |
| **Full zero-copy 3D viz** (surface-voxel instancing, slice-plane raster, CAD toggle, device-unified f64→R32F publish) | Large Vulkan work; visual correctness needs live-window screenshot review, which is blocked here (the dev exe isn't name-resolvable for computer-use allowlisting → windows render masked). | v0 delivers a verifiable CPU-colorized 2D slice + BMP dump + CPU probe. The device-unification hook (design R4) is scoped in `context.hpp`. |
| **GPU-f64 solve inside the app** | The app links the CPU solver; the GPU CG backend exists + is cross-parity-gated (`gpu::plate_couple_parity`) but the app has its own graphics device (single-Vulkan-context constraint) — unifying is the zero-copy refinement above. | Numerically equivalent within `NATIVE_GATES` (proven). |
| **Win32 `IFileOpenDialog` open/save + STL geometry re-import** | UI plumbing; `--open <design>` (CLI) covers the interchange path; STL parser is ported (`plate::stl`) but a design's STL geometry isn't serialized, so it needs a `--mesh` override / session mesh. | Blank/named-STL designs error cleanly. |

## Environment constraints (record)

- `gh`/CI offline (flaky network) → local `ctest` is the gate; 6 unpushed local commits.
- Live-window screenshots blocked → field verification is via the headless `--dump-field` BMP +
  `--solve-async` / `--credits` self-tests + `ctest`, not live UI capture.
