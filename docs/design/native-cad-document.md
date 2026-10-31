# Native CAD project geometry and edit history

Decision of record, 2026-10-31. Native projects keep their existing v5 outer design format and
add an optional, native-owned `plate.geometry` block. The web remains unchanged and legacy
web-authored v5 files remain readable. This work supports the existing STL workflow; it does
not implement STEP import or a boundary-representation CAD kernel.

## Embedded geometry

The version-1 block stores `imported`, `sourceName`, `positions`, `componentNames`, and
`unresolvedBindings`. Positions are the complete triangle soup in SI metres, with float32
coordinates serialized as JSON numbers. Imported geometry stores the raw mesh after unit
conversion and before load-face rotation, visibility filtering, or centering. Procedural and
directly supplied meshes store their actual geometry with `imported: false`.

The existing `plate.meshImport` block carries rotation, centering and hidden component indices.
Source bodies retain their existing `component` field. Those indices address the component
ordering of the embedded raw mesh, so reopening the project reconstructs the same assembly
without the original STL or source path. Component names are editable in Geometry and stored
independently of the source filename. No external absolute path is required or persisted.

The ownership patcher updates documented geometry members and preserves unknown siblings in
the geometry block, as it does for other modeled plate objects. Projects without geometry do
not acquire an empty geometry key. Successful open validates embedded geometry before changing
application state. Malformed coordinate types, incomplete triangles, non-finite coordinates,
float32 overflow, unsupported geometry versions, and oversized geometry reject the open.
The boundaries allow two million triangles and a 512 MiB project or STL file. These allocation
safety limits do not change the solver's separate voxel limits.

Project saves encode the complete document before touching the destination, create an exclusive
temporary file in the same directory, flush and close it, and atomically replace the destination.
Encoding, writing, flush, close or replacement errors preserve the previous project bytes.
The app and CLI share this writer, including UTF-8 dialog paths and Unicode filenames. A legacy
project saved before its missing STL is imported keeps its source filename hint.

## Revision matching and review

Triangle order, vertex order within a triangle, component order, and filenames do not establish
physical identity. Matching canonicalizes each raw component's float32 coordinate triples,
normalizes signed zero, sorts vertices within triangles, and sorts triangles. A versioned FNV
fingerprint accelerates lookup; exact equality of the canonical coordinate arrays authorizes
the match. A hash match by itself is insufficient. Ambiguous matches remain unresolved.

Unique exact matches retain component names, visibility and source-body associations. A changed
or missing component never silently transfers a source body's material, power or regions to the
component occupying its former index. The source body keeps its authored properties and last
resolved bounds, its unsafe index is released, and a durable review record blocks solving.
Geometry offers an explicit component selector or an explicit decision to use the saved analytic
body. Changed or missing hidden components require separate visibility acceptance. Removing an
unresolved source body removes its blocking effect; accepting visibility does not accept a body
mapping. Review state survives save and reopen.

A legacy v5 file has no embedded geometry evidence. Its orientation and centering settings still
load. Its filename alone cannot certify old hidden indices or source-body indices against a newly
imported or currently loaded assembly, so those associations require explicit review. A current
project's own hidden states remain attached to its geometry until another document supplies
replacement indices.

Standalone lowering restores embedded meshes, import settings and source components too.
Unresolved revisions refuse headless solving. An unchecked raw `--mesh` override cannot replace
an embedded imported project; use the app or `--import-stl` so revision matching runs. Existing
legacy raw overrides keep their existing transform restrictions and sample behavior.

For scripted migration, `--accept-legacy-bindings` explicitly accepts the legacy file's saved
indices against the first imported assembly, after checking that every saved index exists.
It does not bypass review for a revised embedded project. `--save-plate-project <path>` saves
the embedded project after import and may run without a solve. For example:

```powershell
cryostudio --open legacy.design.json --import-stl assembly.stl --accept-legacy-bindings --save-plate-project embedded.design.json
cryostudio --open embedded.design.json --run-plate --check-input-vs-lower
```

The CLI import regression drivers first require refusal without migration consent, then save an
explicitly accepted migration, reopen it without an STL argument, compare standalone lowering,
and byte-compare the two solve dumps. Renaming or duplicating an unresolved source body carries
its review record to the new identity; those edits cannot bypass the solve guard.

## Undo and redo

`AppState::beginPlateEdit` captures an authoring snapshot once at the start of a gesture.
Repeated begin calls while a transaction is pending do not overwrite that snapshot.
`commitPlateEdit` adds one entry only when authored state differs; `cancelPlateEdit` restores
the pending snapshot. The shell groups numeric typing and pointer drags until the gesture ends.

Snapshots cover plate settings, loads, source bodies and materials, regions, interfaces, IHS,
channel and bath settings, transient profiles, loop settings, solve-for settings, mesh import
settings, immutable geometry references, names and unresolved revision records. They exclude
solver results, runtime progress, running flags and derived component mesh copies. Restoring
rebuilds derived geometry, clears stale results, advances input revisions and mirrors total heat
load to the linked Builder coldplate. In-flight solves retain their owning job and cannot publish
against the restored revision.

History retains at most 64 undo entries and prunes older undo entries when retained immutable
geometry exceeds 128 MiB, retaining the latest undo step. Mesh references shared between entries
count once. Successful document open clears history; a failed open leaves it intact. A new edit
after undo clears the old redo branch. Sample and preset changes are edits and may be grouped
into a transaction. History is session state and is not written to the project file.

Unchanged frames reuse the last immutable authoring snapshot. The fast path compares the existing
input revision and geometry metadata directly; it neither copies authored vectors nor constructs
JSON. Exact JSON comparison runs only when a changed gesture commits. Physics authoring writes
must call `markPlateInputChanged`, as required by the store mutation contract; geometry labels
are compared separately so renaming does not invalidate a solve. History diagnostics and repeated
idle/camera-frame tests guard this behavior.

## Evidence

`app::geometry_document` covers embedded reopen without STL, stable save/reopen/save, filename
and triangle/component reorder, material and name retention, changed and missing components,
durable review, explicit remapping, legacy v5 and unknown-key preservation, malformed payload
rejection, allocation limits, standalone lowering and its unchecked-override guard, grouped
undo/redo, geometry revision undo, cancel, no-op transactions, redo-branch clearing, and history
reset on document open. `app::app_state` keeps the existing application transition coverage and
now asserts geometry confidence instead of filename confidence for native reimport.
