# Native CAD improvement status

## PR isolation verification — 2026-10-31

The CAD snapshot is isolated on `codex/cad-project-usability`, based directly on
`main` at `2db65c7e48ea9d17dbef3912674777ade1401dda`. Publication/documentation
refreshes and the E16 proposal are separate PRs. The native implementation files
were copied byte-for-byte from the original working tree and checked against a
SHA-256 snapshot manifest before verification; the original configured build uses
that same native source snapshot. No numerical changes were introduced by this split.

| Check repeated for this snapshot | Result |
| --- | --- |
| Local Release build, CoolProp enabled | Passed with GCC 16.1.0; warnings treated as errors. |
| `ctest --test-dir native/build/dev-w64devkit --output-on-failure -LE gpu --parallel 8` | 206 enabled tests passed, 0 failed; 34.41 seconds. |
| `scripts/native/run-gpu-gates.ps1 -BuildDir native/build/dev-w64devkit -OutDir <temporary-report-directory>` | 18 tests passed, 0 failed or skipped; 23.12 seconds on Radeon RX 9070 XT. |
| Shader freshness | 27 checks disabled by the existing `CRYO_GLSLANG=OFF` configuration; no shader source or SPIR-V changes in this PR. |

The commands used `CRYO_TOOLCHAIN_ROOT=C:/cryo-toolchain` and its w64devkit bin
on PATH. Cloud workflows and the web suite were not run. The prior interactive
observations below remain evidence from the original CAD implementation session;
they were not re-performed during the split.

## Original implementation evidence

2026-10-31, branch `codex/cad-experience`, based on `2db65c7e48ea9d17dbef3912674777ade1401dda`.
The work was split across three Sol implementation agents with root integration and independent
cross-review. The native desktop is the implementation target; web sources are unchanged.

## Local verification

Toolchain: GCC 16.1.0 / Ninja under `C:/cryo-toolchain`, Release, CoolProp enabled. Build directory:
`native/build/dev-w64devkit` (reconfigured with `CRYO_BUILD_COOLPROP=ON`).

| Check | Evidence |
| --- | --- |
| Full native build | Passed with warnings treated as errors, including final persistence refinements. |
| Full non-GPU suite | Final full rebuild: 205 enabled tests passed, 0 failures (34.34 seconds). |
| GPU window/render smoke | `gpu::window_lifecycle`, `gpu::workshop_renderer`, `gpu::workshop_bmp`: 3 passed. |
| Precision/allocation lane | All 10 focused executables passed independently. |
| Interactive native check | Physical framebuffer raster verified at 100%; ruler translation retained 111.299 mm; zoom retained the point beneath the cursor. |
| Continuous editing/history | A quick 2D drag produced non-grid coordinates; Ctrl+Z restored the original 15 mm coordinates; Ctrl+Y restored the moved coordinates. |
| Direct 3D selection | Selected and dragged an underside load; coordinates updated continuously. Inspector overlay leaves framing unchanged and no longer triggers an ImGui layout assertion. |
| Embedded reopen | Opened the migrated project in the native window with no STL argument; saved transforms and hidden components were restored. |
| Save/import failure handling | Focused checks passed: 16/16, including atomic-save failures and failed migration preserving working state. Unicode filename and legacy hint regressions also passed in the final full suite. |
| Patch hygiene | `git diff --check` passed. |

Commands of record:

```powershell
$env:PATH = 'C:\cryo-toolchain\w64devkit\bin;' + $env:PATH
$env:CRYO_TOOLCHAIN_ROOT = 'C:/cryo-toolchain'
cmake -S native -B native/build/dev-w64devkit -DCRYO_BUILD_COOLPROP=ON -DCRYO_GLSLANG=OFF
cmake --build native/build/dev-w64devkit --parallel 8
ctest --test-dir native/build/dev-w64devkit --output-on-failure -LE gpu --parallel 8
ctest --test-dir native/build/dev-w64devkit --output-on-failure -R '^gpu::(window_lifecycle|workshop_renderer|workshop_bmp)$'
git diff --check
```

Shader freshness tests are disabled because glslang is disabled; the build consumes the committed
SPIR-V. No shader or Vulkan conduction source changed. Web tests and cloud CI were not run for
this native-only change.

## Review dispositions

- Removed physical-size click/drag thresholds; gestures use screen pixels at every zoom level.
  Final mouse-release positions are sampled in the ruler, 3D editor and 2D load map.
- Ruler picks use the displayed CAD or solved voxel surface. Cut views explicitly suspend
  measurement/edit acquisition. Endpoint grip offsets and whole-ruler distance are preserved.
- Selection no longer reserves an empty inspector panel above the viewport. A selected-only
  overlay leaves framing unchanged, hides during an active drag and excludes new scene input.
  Occluded selection requires an explicit option; changed load faces invalidate old edit axes.
- Removing authoring caps exposed allocation hazards. Dimension and total-mask guards now run
  before allocation; the solid-cell budget gates conduction construction. Existing valid solve
  goldens remain unchanged.
- CAD reimport matches exact component geometry rather than filenames or ordering. Uncertain
  mappings survive save, rename and duplication as review requirements. Legacy headless migration
  requires explicit acknowledgement; end-to-end tests then reopen the saved project without STL.
- Saving uses a shared atomic replacement helper; failure leaves the previous project intact.
  Legacy migration validates associations before changing the working model.

## Scope and known limits

The project remains an STL/triangle-mesh workflow, with float32 imported vertices and existing
voxel thermal solves. STEP/B-rep, parametric feature trees and assembly constraints are outside
this batch. The ruler is session-local and unavailable on cut sections. The GPU-preview follow-up
below replaces interactive CPU rasterization; lowering Render scale remains explicit.
Exact numeric authoring does not make sub-voxel features thermally resolved.

## GPU-preview follow-up, 2026-10-31

Implemented after the owner's report of CPU-heavy sample-plate dragging. Three Sol agents
handled the GPU backend, scene extraction and CPU-cache/history work, with root integration,
independent cross-review and live Windows verification. Design: `native-plate-gpu-preview.md`.

The initial native-resolution implementation still rasterized pixels on the CPU. Interactive
CAD, thermal surfaces and relief now use persistent Vulkan geometry at the requested physical
resolution. CPU headless images and solver arithmetic retain their existing paths.

Hardware: AMD Radeon RX 9070 XT, driver 32.0.32015.7029. Release GCC 16.1.0 build. Final
renderer benchmark uses the 80-triangle sample plate, 16 measured CPU orbit frames and
120 GPU orbit frames per size, after warmup:

| Render target | Previous CPU raster median | GPU orbit mean, including final drain/readback |
| --- | ---: | ---: |
| 1280 x 720 | 11.790 ms | 0.158 ms |
| 1920 x 1080 | 26.139 ms | 0.313 ms |

Both sizes: zero geometry uploads and zero image readbacks during the 120 camera frames;
96 uniform bytes per frame. These timings isolate rendering, not whole-app input latency.
Diagnostic output: `native/build/dev-w64devkit/plate-preview-benchmark.txt`.

- Full native build passed with warnings treated as errors.
- Full non-GPU suite: 206 enabled tests passed, 0 failures, 34.31 seconds. The same 27 shader
  freshness checks remain disabled; shaders and committed SPIR-V were not modified.
- Full GPU gate script: 18 tests passed, 0 failures/skips, 22.66 seconds. Includes surface
  residency/transparency, window lifecycle, Workshop and existing conduction/transient parity.
  Local report: `native/build/dev-w64devkit/plate-preview-validation/gpu-2db65c7.json` (the
  script records the base commit; this run includes the uncommitted working-tree changes).
- Live solved sample: GPU label and native pixel dimensions verified; cursor zoom, ruler
  translation (40.797 mm retained), 3 mm cut surface, flat section and GPU relief verified.
  Explicit 47% render scale changed the target from 789 x 677 to 371 x 318 pixels.
- Independent reviews addressed translucent face order, checked Vulkan buffer/image binding
  errors, adaptive clipping and per-frame history/placement work. No new fixed memory cap.
- Final short-gesture correction: navigation measures absolute screen displacement on release
  instead of depending on ImGui's held-frame drag threshold. Eight affected model/GPU/window
  tests passed after the final rebuild. Live quick orbit rotated the CAD sample underneath;
  a subsequent load drag changed (10, 10) mm to approximately (11.6939, 3.28434) mm without
  rotating the camera, and Ctrl+Z restored (10, 10) mm. The final app error log was empty.
- Final `git diff --check` passed. No web, shader or conduction-Vulkan source changes.

Additional commands:

```powershell
scripts/native/run-gpu-gates.ps1 -BuildDir native/build/dev-w64devkit -OutDir native/build/dev-w64devkit/plate-preview-validation
native/build/dev-w64devkit/apps/cryostudio/cryostudio.exe --plate-preview-benchmark
native/build/dev-w64devkit/apps/cryostudio/cryostudio.exe --plate-demo validation/designs/plate-e1-sample-r134a.design.json --view3d -1
```
