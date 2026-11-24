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

## Cold plate parameters (`plate.generator`)

Added 2026-11-24 (E18, spec 2A, steps 2A.1 to 2A.4; recorded by 2A.6). A plate built by "New cold
plate" carries its parameters in an optional, native-owned `plate.generator` block beside
`plate.geometry`. The design file stays at v5; the block carries its own version.

```json
"generator": {
  "kind": "coldPlate", "version": 1, "pattern": "serpentine",
  "lengthX": 0.08, "widthY": 0.06, "heightZ": 0.01,
  "channelCount": 8, "channelWidth": 0.004, "channelDepth": 0.004,
  "finThickness": 0.002, "coverThickness": 0.003, "endWall": 0.005, "portDiameter": 0.004,
  "inletEnd": "xMin", "firstPass": "yMin"
}
```

Lengths are metres. `pattern` is `parallel` or `serpentine`, `inletEnd` is `xMin` or `xMax`, and
`firstPass` (`yMin` or `yMax`) is written only for a serpentine. The block is present only while a
generator is active and sits after `meshImport` and before `geometry`; a plate without it saves
byte-identically to every design before it, so no golden or engine version moved for 2A.

- **Geometry stays embedded.** A save writes the generated mesh into `plate.geometry` as for any
  direct mesh (`imported: false`, `sourceName` "Cold plate"), and `channels.inlet` and
  `channels.outlet` as the derived port bands. The block does not replace the mesh; it records
  how to rebuild it.
- **Open.** A block with no embedded geometry is regenerated from its parameters, in `loadDesign`
  and in `lowerDesign` alike, so the headless CLI solves such a file
  (`cryostudio::plate_e2e_generator`). Embedded geometry wins over the parameters; when the two
  differ the plate solves as embedded and a notice offers Regenerate. Lowering's sample branch
  comes before its generator branch: a design whose `meshName` is the sample's sentinel and which
  embeds no geometry solves the sample, keeps the block and writes it back (E18 rulings 35(d) and
  39(a)). In lowering, the block wins over a `--mesh` override (ruling 35(a)).
- **Unreadable blocks.** A block of another version, or whose parameters fail validation, or a
  `generator` value that is not an object, is kept verbatim, written back unchanged and shown
  read-only (ruling 35(b)). Without embedded geometry such a design has no plate: lowering refuses
  it with a named error.
- **Edits.** The writer patches a readable version-1 block as an object, so unknown keys inside it
  survive an edit; a block that cannot be read is replaced whole (ruling 35(c)). Each committed
  card field rebuilds the mesh and the port bands, moves top and bottom loads, the IHS block and
  analytic bodies by half the change in length and width (D-E18-1), and is one undo step. Detach
  drops the block and keeps the mesh, loads and ports; importing an STL, using the sample or
  loading a preset also drops it.
- **Ports.** While the block is set, ports are derived from the parameters and the port tools are
  locked ("Detach the generator to edit ports"); after Detach they return, starting from the
  derived bands.
- **Web.** Spec 2A's web preservation (step 2A.5) is on hold (E17 ruling 31). Until it lands the web
  app does not read `plate.generator` (or `plate.geometry`), so a web save drops both. This was
  read from `src/store/designFile.ts`, not run.

Known behaviour, open for the owner (E18 ruling 35, carried to 2A.4 or 2A.6; 2A.4 left it as it
is and 2A.6 changes no behaviour). New cold plate over a design that already holds a readable
version-1 block keeps that block's unknown keys, whatever the old and new patterns, because the
writer cannot tell a replacement from an edit of the same block: the file shows one block either
way. A hand-written `firstPass` is also kept, but only when a Parallel block replaces a Parallel
block; whenever either block is a serpentine, `firstPass` is rewritten or dropped. A version-99 or
unreadable block that is replaced is written whole. Unknown keys mean nothing to this build, and a
Parallel block's `firstPass` is ignored when read.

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

For `plate.generator`: `plate::cold_plate_generator` (spec 2A tests 1 to 3: Adaptive qualification,
Uniform classification and ports, geometry, determinism, validation and JSON);
`app::geometry_document` (test 6: key order, regenerated app and lowering meshes byte-equal to the
saved one, a version-99 subtree byte-equal after save, replaced blocks); `app::document_revision`
(test 5); `app::cold_plate_state` (test 4); `cryostudio::plate_panel_model` (test 7); and
`cryostudio::plate_e2e_generator_mesh` and `cryostudio::plate_e2e_generator` (test 8: the
serpentine fixture `validation/designs/plate-generated-serpentine.design.json`, which embeds no
geometry, opened, saved, reopened and solved, with SHA-256 pins minted on Linux aarch64 that are a
per-environment pin until the Windows build reproduces them).
