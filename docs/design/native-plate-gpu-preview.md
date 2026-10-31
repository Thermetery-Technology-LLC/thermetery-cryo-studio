# Native Plate Lab GPU preview

2026-10-31 follow-up to the native CAD authoring batch. The owner observed lag while
dragging the sample plate, with busy CPU cores and little GPU activity.

## Cause and implementation

The previous native Plate Lab computed shaded pixels in `render3d.cpp` on the CPU and
uploaded the full image through `FieldTexture`. Rendering at physical framebuffer
resolution increased that CPU workload. Vulkan presentation alone did not accelerate
the 3D renderer.

Plate Lab and the transient viewport now render CAD, exposed thermal voxel faces and
temperature relief through the existing Vulkan graphics device. Immutable surface scenes
contain vertices, indices and draw batches. The renderer uploads a changed scene into
device-local buffers once; camera frames reuse those buffers and update a 96-byte uniform.
Three fenced command/uniform slots bound in-flight work without immediately waiting for
each new submission. Same-queue image barriers order previous ImGui sampling, target
rendering and the next ImGui sample. Resize recreates targets only when dimensions change.
Plate Lab, transient and Workshop have separate renderer instances on the shared device.

Scene invalidation depends on geometry owner, import frame, visibility, source-body shape,
result owner and the selected section. Camera, projection and rendering resolution do not
re-extract or re-upload geometry. Loads and regions are independent overlays. Cached CAD
bounds eliminate repeated vertex scans during orbit. History snapshots and placement keys
are also cached: idle and camera-only frames no longer copy whole edits or serialize JSON.
AppState mutations must call `markPlateInputChanged`; lightweight document metadata is
compared separately for names/notices that do not affect solver inputs.

Navigation captures the initial canvas press and consumes absolute screen displacement through
mouse release. Short gestures therefore work even without an intermediate held-motion frame.
Editing/ruler ownership prevents the same gesture from also orbiting. CAD hover raycasts are
suspended during orbit and pan, including right-button and middle-button gestures.

Rendering defaults to physical framebuffer resolution (100% scale), including display DPI.
Only the explicit Render scale control lowers it. The viewport identifies GPU/CPU rendering.
If GPU renderer creation fails, the previous software path remains available with a visible
reason. Later allocation/render failures produce a visible error instead of silently reducing
resolution. No fixed geometry-size cap was added; index/coordinate validity and checked
allocation failures remain enforced.

The thermal GPU mesh contains exposed voxel faces and the actual cut surface. Colors use
the same whole-result temperature range as the legend. CPU command-line image rendering
remains available for existing deterministic golden tests. Thermal solver arithmetic and
backend selection are unchanged. Existing committed Lambert shaders are reused.

Translucent CAD shells render back faces before front faces, with objects ordered by view
depth. This avoids per-camera CPU triangle sorting and stabilizes closed convex shells under
triangle reordering. Interactive clip planes scale with the model and zoom, retaining far-side
geometry at high zoom while preserving historical headless projection defaults.

## Verification

The `--surface-smoke` gate checks camera-only residency, repeat-image equality, independent
scene ownership, resize without geometry upload, invalid-index refusal and empty-scene
clearing. `--plate-preview-benchmark` compares the existing CPU rasterizer with the resident
GPU renderer on the same procedural sample, camera sequence and output dimensions. Its
pass condition is structural (no camera-frame geometry uploads or readbacks), not a timing
threshold. GPU timing includes a final readback to drain submitted work; interactive frames
do not read the image back.

The GPU smoke also reverses a multicolored box's triangle order across perspective and
orthographic poses, compares the resulting pixels and checks the front-over-back blend order.

CPU regression tests cover exposed/cut/cavity faces, winding, world bounds, temperature
range, missing values, CAD tints/ghosts, heightfields, cache invalidation and history reuse.
The hardware and final timing/test results are recorded in `native-cad-status.md`.

## Limits

Surface extraction and geometry uploads still happen when geometry or solved temperatures
change. Large grids can therefore pause during their first display or a section change.
Picking, authoring and the UI remain CPU work. The benchmark isolates preview rendering;
it is not a claim about end-to-end input latency or thermal-solver speed.
Two-pass shell transparency is an approximation for concave or interpenetrating objects;
it is not order-independent transparency. Opaque thermal surfaces use depth testing.
