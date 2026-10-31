# Native CAD interaction improvements

Decision of record, 2026-10-31. This native batch improves the existing triangle-mesh
authoring workflow. Durable geometry and revision review are described in
`native-cad-document.md`.

## Navigation and rendering

Plate Lab uses one camera for the rendered image, picking, authored overlays and measurements.
Wheel zoom retains the surface point under the cursor; empty space uses the camera target plane.
Middle-button or Shift-drag pans, right-drag or empty-space left-drag orbits. Fit, reset, standard
views and orthographic projection are available. Workshop uses the same pointer conventions and
preserves the initial grab offset when moving a part or waypoint.

Three-dimensional Plate Lab rendering defaults to the viewport's physical framebuffer dimensions,
including display scaling. Render scale is an explicit user setting from 25% to 100%; it does not
automatically drop during a drag. The displayed pixel dimensions describe the GPU render target
(or the uploaded image on the CPU fallback). Interactive 3D geometry stays resident on the GPU;
see `native-plate-gpu-preview.md`. Allocation/render failures show a visible recovery error.
The flat temperature section retains its meaningful per-voxel raster rather than inventing new
field samples. Headless image defaults remain unchanged.

## Measurements and direct edits

Enable Ruler and click two visible surface points. The readout shows distance and the three axis
differences in millimetres. Endpoints drag along visible surfaces, with a view-plane fallback off
the model. Dragging the line or label translates both endpoints together and preserves distance.
Escape restores the pre-drag measurement. Camera movement leaves the world-space measurement
unchanged. Clear ruler starts a new measurement. Geometry replacement clears stale measurements.
Cut views suspend surface measurement and editing because their displayed cut faces need separate
surface semantics.

Loads and heat regions can be selected in the three-dimensional view, inspected numerically, and
moved in their own face plane. Movement preserves the initial grab offset and commits once on
release; Escape, an outside release, or an input revision invalidating the gesture cancels it.
Occluded objects require the explicit Select through surfaces option. The inspector overlays the
canvas, so selection does not change the camera framing. Plate edits participate in the Edit
menu's undo/redo history; Ctrl+Z, Ctrl+Y and Ctrl+Shift+Z work while a text field is not being edited.

## Precision and legacy restrictions

Authored coordinates and dimensions no longer snap to the old 0.5 mm grid. Numeric fields preserve
round-trip precision, while pointer movement remains continuous. Removing the snap does not
change the solver's voxel grid. Small features can still receive a no-cell or dropped-power
advisory when the selected grid cannot resolve them.

The audit also removed the source-body 50 mm height ceiling and arbitrary UI-only minima/ranges
for body size, IHS thickness, custom conductivity, interface thickness/conductivity and heat power.
Inputs still must be finite, physically valid and within their parent face where applicable.
The engine checks dimensions and structural/total-cell budgets before allocating augmented masks,
then checks the solid-cell budget before constructing conduction arrays. It refuses an oversized
solve without modifying the authored model.

## Verification

Pure regression tests cover camera anchoring in both projections, physical pixel dimensions,
ruler translation/cancellation, face-plane editing, precise numeric round trips, continuous
placement, Workshop grab offsets, and allocation boundaries. Interactive review uses the native
Vulkan window on an imported multi-component assembly. Final command results are recorded in
`native-cad-status.md`.
