# Cryo Studio (native app)

The native Cryo Studio desktop application — a GLFW + Vulkan + Dear ImGui (docking) window that
builds refrigeration systems, runs cycle and cold-plate simulations, and renders plate results.
It reads web-authored v5 designs and preserves document sections it does not model. The native
product has its own physics and feature roadmap.

## Where the executable is

The full app-dev build produces this executable (the `build/` tree is git-ignored):

```
native/build/dev-w64devkit-full/apps/cryostudio/cryostudio.exe
```

The Windows executable needs no MinGW runtime DLLs or PATH setup. Vulkan is loaded from the
driver at runtime. For a portable package, keep `shaders/compiled` beside the executable for GPU
conduction; the build-tree executable can use its configured source-tree shader path. The local
release script packages the executable and shaders together; see [the native build guide](../../README.md).

## Build

Uses the vendored toolchain at `D:\cryo-toolchain` (w64devkit GCC + CMake + Ninja); MSVC is
not required locally. From `native/`:

```powershell
$env:PATH = "D:\cryo-toolchain\w64devkit\bin;" + $env:PATH
$env:CRYO_TOOLCHAIN_ROOT = "D:\cryo-toolchain"
cmake --preset dev-w64devkit-full
cmake --build build/dev-w64devkit-full --target cryostudio
```

The full preset enables CoolProp, needed for cycle and fluid-property-dependent plate solves.
Initialize its submodule recursively on a fresh clone as described in the native build guide.
The lighter `dev-w64devkit` preset omits CoolProp for narrower library work.

## Run — interactive window

Double-click the exe, or:

```powershell
.\build\dev-w64devkit-full\apps\cryostudio\cryostudio.exe                         # empty Builder document
.\build\dev-w64devkit-full\apps\cryostudio\cryostudio.exe --open my.design.json   # load a design
.\build\dev-w64devkit-full\apps\cryostudio\cryostudio.exe --open my.design.json --mesh part.stl  # load + import STL
```

The four top-level views are: **Builder**, **Workshop**, **Plate Lab**, and
**Results**. The window layout persists to `%APPDATA%\CryoStudio\imgui.ini`. File ▸ Open / Save
uses native Win32 dialogs; saving preserves document sections that the app does not model.

User guides for the window are in [`docs/user/`](../../../docs/user/): [getting started](../../../docs/user/getting-started.md) and [exporting from SolidWorks](../../../docs/user/solidworks-export.md). The **Help** menu opens them. A change to a label those guides quote updates the guide in the same commit; `cryostudio::help_docs` checks the labels.

**File ▸ Open Recent** lists the ten most recently opened or saved design files, newest first.
Selecting one uses the same unsaved-changes prompt as **Open**. Cryo Studio stores the list in
`recent.json` under `%APPDATA%\CryoStudio` on Windows, or `$XDG_STATE_HOME/CryoStudio` on Linux
with `$HOME/.local/state/CryoStudio` as the fallback (a relative `XDG_STATE_HOME` or `HOME` is
ignored). A selected entry whose file is gone is reported and dropped without the prompt. Pass
`--state-dir <dir>` to use a different folder. Window smoke tests using `--frames` access the list
only when given `--state-dir`.

**File ▸ Autosave for crash recovery** is on by default. While it is on, Cryo Studio writes a copy
of a modified design to the `autosave` folder in the same state folder about once a minute, and
offers that copy the next time it starts after a crash. The copy is a whole design file, so it can
hold imported geometry. When you turn the item off, Cryo Studio deletes this session's copy, its
information file and its lock file at once, and writes nothing of the open design there until you
turn it on again. A crash, a forced quit or a power cut then leaves nothing of the session in that
folder, and unsaved work is lost. If a file cannot be deleted at once (on Windows another program
can hold it open), a banner names the folder, and Cryo Studio keeps trying while it runs and once
more when it closes. The choice is stored in `crash-recovery.txt` in the state folder and applies
to later sessions too; it is not part of any design and cannot be undone with Edit ▸ Undo. With the
item off, a copy left by an earlier crash is still offered at startup, because it may be the only
copy; Recover then opens the design and deletes that copy. The item is unavailable when there is no
state folder (a `--frames` run without `--state-dir`).

The item does not cover four things, and none of them changes when you turn it off: the Open Recent
list (`recent.json`), the run history file beside a saved design (`<design>.cryoruns`), the files a
Save writes, and the crash report. On Windows a crash writes a text report and a minidump to
`%APPDATA%\CryoStudio\crashes`. Since E17 1A.10 the minidump no longer holds the heap memory that
stack variables point to. In the first run of the test on a Windows machine, Windows' own filter
flag alone left a test pattern in the stack memory. Since E17 1A.11 Cryo Studio filters the memory
of the minidump itself before it keeps it: a stack value stays only when it is an address inside a
loaded module or inside a thread's stack, and the rest of the stack is set to zero; memory of the
dump outside the thread stacks is set to zero. What stays: a stack value that is such an address,
a number of a design that happens to equal such an address, and the registers of every thread, the
floating-point and vector registers included, which can hold numbers a thread was computing with.
If it cannot filter a dump, it writes no minidump. The minidump still holds the module paths and
the exception, and it is meant to still hold the call stack of each thread (not yet checked in a
debugger). This filter is compiled but has not yet run on Windows. The text report can quote the
text of an uncaught exception, and its `minidump:` line says whether the dump was kept.

**File ▸ Export** writes a result to a file, after Save As. Its items are *Cycle state points (CSV)*,
*Cycle summary (CSV)*, *Plate summary (CSV)*, *Coolant channel march (CSV)*, *Per-source results
(CSV)*, *Temperature field for ParaView (VTK)* and *Transient march (CSV)*. An item is enabled only
when the result it exports exists and is ok; a greyed-out item shows its reason when hovered, and
no item re-solves. A save dialog opens with a default name (the table name with dashes and the local
date, for example `plate-summary-2026-11-24.csv`, `temperature-field-2026-11-24.vtk`); Cancel
writes nothing. Every CSV file starts with the stamp block (app version, commit, engine version,
`input_hash`, mesh, `exported_utc`) and says `inputs_current: false` when the inputs were edited
after the run; such a result is still exported, never refused. The VTK file carries no stamp block:
its title holds the release line, the `input_hash` and `units=m,C`, plus `inputs_current=false`
for a result whose inputs changed. The files come from the same builders and writer as
`--export-dir`, so a file exported from the menu equals the one the command line writes for the
same result, apart from `exported_utc`.

The byte contract of every export file is [`docs/export-formats.md`](../../../docs/export-formats.md).
A text cell that starts with `=`, `+`, `-`, `@`, a tab or a carriage return (a label, an id, a
warning text) is written with a leading single quote, so a spreadsheet shows it as text and never
runs it as a formula; numbers keep their minus sign. Every export, from the menu or
`--export-dir`, is written to a temporary file beside the target and renamed over it, so a failed
write keeps the earlier file and leaves no cut-off one. The export of a transient march the user
cancelled adds the stamp line `# cancelled: true; partial; reached_t_s=<t>; requested_duration_s=<d>`.
On Linux the save dialog (zenity) asks before it replaces a file and adds the default extension
to a name typed without one.

The last two items, *Window image (PNG)* and *Plate viewport image (PNG)*, save what the screen
shows as an 8-bit RGB PNG: the window below the main menu bar, or the Plate Lab viewport (field,
legend and controls). After the click the menu closes for one frame, then the next frame is copied
out of the swapchain once and a one-line footer is drawn over the bottom of the captured area for
that frame only: `<release line> | result: <cycle|plate|none> | <input_hash> | <mesh> |
<exported_utc>`, plus `| inputs_current: false` for a stale result (it wraps at its separators in a
narrow viewport). The window image stamps the cycle result in Builder and Results, the viewport's
result in Plate Lab and `result: none` elsewhere; the viewport image needs an ok result in the
viewport (a retained earlier result counts; it is stamped current only when its input hash equals
that of the current inputs). Default names are
`window-image-<date>.png` and `plate-viewport-image-<date>.png`. The items are disabled with the
reason when the display driver cannot copy the swapchain (no `TRANSFER_SRC`), its pixel format is
not one of the eight 8-bit RGB orders the crop reads, or the window is minimized.

**Run history** keeps one record per accepted Plate Lab run, cycle run and sweep point: the key
results in SI units, the input fingerprint and the engine stamp, or the error of a failed run. A
cancelled run, a result made obsolete by an edit during the solve, and loop-of-plates, solve-for
and coupled (From-cycle flooded pool) runs add no record. The history of a saved design lives in `<design file>.cryoruns` next to it (JSON, format
`cryo-runs`, version 1), and the design file's bytes never change: a run does not mark the design
modified. The history is written after every run and every design save. Save As writes it beside
the new file and leaves the old one in place; Open, Open Recent and `--open` read the sidecar of
the opened file; New, a demo and an Untitled recovery start an empty history, and an Untitled
design keeps its history in memory until its first save, which merges it into any sidecar already
at that path. Every write reads the file first and merges by record id, so records written by
another instance are kept. At most 500 records are kept, the oldest going first and the pinned
baseline never. A `.cryoruns` file that cannot be read, is larger than 64 MiB or was written by a
newer version is never overwritten: the runs of that session stay in memory and a status line says
to move or delete the file. A 0-byte file counts as no history. Replacing the design cancels a
running sweep first. The headless commands never read or write a `.cryoruns` file, and autosave
(when it is built, step 1A.4) never touches one.

Window startup accepts at most one source: `--open <design.json>`, `--load-demo <id>`,
`--demo-run <id>`, or `--plate-demo <design.json>`. `--demo-run` and `--plate-demo` also submit
the corresponding solve after engine boot. `--mesh` is the transform-aware STL import modifier
for `--open`; `--import-stl` is the equivalent modifier for `--plate-demo`. `--ws-demo` may be
added to land on Workshop after staging.

**Run window.** A run that is still going after half a second opens a window over the app. Its
title names the run: Solving plate, Preparing plate, Solving loop, Transient march or Sweep. It
shows the engine's current stage, and during a conduction solve the iteration, the residual and
the target. Every value in it is measured; nothing is estimated from the time passed. A bar is
drawn only where a measured fraction exists: the solve in progress for a plate, loop or coupled
run (with `Solve 3 · 40%` when the run has more than one solve), the step for a transient march,
and the settled points for a sweep. Within one solve the bar never goes back, and it is full only
when the run ends. Preparing plate, an Adaptive run and the stages before the first solve show no
bar.

**Cancel** stops the run and leaves the design and the previous result as they were. The button
then reads `Cancelling…`, and so does the engine segment of the status bar, until the engine has
stopped. Then the window closes and the status bar shows `Run cancelled.` (or `Sweep cancelled.`)
for 4 seconds. Inside a conduction solve the run stops at its next iteration on the CPU and within
10 iterations on the GPU. At 20 million cells on the CPU the stop took 0.24 to 0.42 s from the
click on the two machines measured, most of it spent freeing memory. A plate run's preparation
stops inside voxelization and void classification, or between its phases. A refrigeration-cycle
solve or a property table that has started finishes first. A cancelled plate, loop or coupled run
frees the engine memory it held, except the GPU memory of an Adaptive run's executor (up to
512 MiB), which the engine keeps; a cancelled transient march keeps its completed steps. A sweep's
cycle point cannot stop: the window closes and that point finishes in the background. Escape does
not cancel, and the window has no close button. Run cycle opens no window.

The Plate Lab's **CPU solver threads** setting applies to the next solve for the current
session, including CPU fallback from the GPU engine. `0` selects automatic sizing; a positive
value requests that many CPU solver threads. Start the app with `--cpu-threads 8` to seed this
setting, or use the same option with headless plate, loop, and transient commands. Accepted values
are integers from `0` to `256`; malformed or missing values exit with status `2`. This execution
setting is not saved into design files.

Without an explicit width, automatic sizing keeps grids below 16,384 active cells serial,
then admits a pool of up to four workers. It also uses a coarser one-worker-per-32,768-cell
budget for wider pools, taking the larger width. The wider budget rounds down to powers of two
to balance fixed reduction blocks, capped at 32 or the available logical processors, whichever
is smaller. The full hardware cap is retained when reached. On a 64-thread host this selects
four workers at 32k active cells, 16 at 500k,
and 32 at 4M. The `CRYO_SOLVER_THREADS` environment variable can supply a process default
(`0` for automatic, `1`–`256` for an explicit width); a positive session/CLI setting takes
precedence. The environment setting is latched on first use in the process. The engine disclosure
reports the CPU width used.
The transient command retains its single-thread reference march and its default four-thread
validation replay; a positive `--cpu-threads` replaces the replay width.

### Code ownership

`main.cpp` is intentionally only the process router: parse options, run one selected headless
command, or transfer ownership to `runWindowedApp`. Headless precedence and execution live in
`headless_dispatch` and `headless_runner`; GLFW/Vulkan/ImGui lifetime stays in `window_app`.
Window-side worker transitions are isolated in `window_async_controller`, startup source policy in
`window_staging`, and component enter/exit policy in `window_view_transition`. The native
`ui/view_registry` owns stable view keys, labels, and dock titles.

## Editing and undo

Cryo Studio keeps one undo history for the whole design. It is not one history per view: a step
made in Builder can be undone from Workshop, and the reverse. The history covers what the design
file holds:

- **Builder**: moving, adding and deleting parts, wiring and deleting wires, every Inspector edit
  of a part, and the ambient conditions.
- **Workshop**: a part move, inserting, moving and deleting a tube waypoint (tube route), deleting
  a tube, and changing a tube's gauge.
- **Plate Lab**: every change to the authored plate (geometry, sources, materials, ports, coolant,
  loop settings), and the Apply buttons that write the plate's result into the cycle loop.

One gesture is one step. A drag is one step however many frames it lasts, and so is an Apply that
writes several fields. The step's name is that of the first edit made in it.

### Undo, redo and the Edit menu

| Action | Shortcut |
| --- | --- |
| Undo | `Ctrl+Z` |
| Redo | `Ctrl+Y` or `Ctrl+Shift+Z` |

The shortcuts work in every view, except while a run is going (see the run window above): from
the start of the run until it has finished or a cancelled run has stopped, `Ctrl+N`, `Ctrl+O`,
`Ctrl+Z`, `Ctrl+Shift+Z` and `Ctrl+Y` are ignored, and so are `Delete` and `Backspace` in the
Builder canvas and in Workshop. `Ctrl+S` still saves.

**Edit** sits between **File** and **Simulate** and shows the step each item would act on:
**Undo Delete condenser**, **Redo Move compressor**. With nothing to act on the item reads plain
**Undo** or **Redo** and is disabled. The names come from the edit:
`Move <part>`, `Delete <part>`, `Add <part>`, `Edit <part>` (an Inspector edit), `Delete wire`,
`Connect <part> to <part>`, `Edit ambient`, `Insert waypoint`, `Move tube route`,
`Delete waypoint`, `Delete tube`, `Change tube gauge`, `Place inlet`, `Place outlet`,
`Edit inlet port`, `Edit outlet port`, `New cold plate`, `Edit cold plate`, `Detach cold plate`,
`Regenerate cold plate`, `Edit coolant`, `Add pump`, `Edit pump`, `Add supply line`,
`Remove supply line`, `Add return line`, `Remove return line`, `Edit loop lines`,
`Enable chiller loop`, `Disable chiller loop`, `Edit chiller`, `Apply plate to loop`,
`Apply plate loop to loop`, `Apply secondary loop to evaporator` and `Edit transient settings`
(the transient window's settings written into the design, see below), with the part name in
lower case ("condenser", "cold plate"). A Plate Lab change that has no name of its own is called
`Plate edit`.

The shortcuts are ignored while a text field has focus (the field keeps its own text undo),
while an item is being dragged or the left mouse button is down, and while a file action (Open,
New, a save prompt) is waiting. The menu items are disabled during that last case too.

Undo never switches view. When the step was made in another view, a notice appears in the top
bar for 4 seconds: `Undid Delete condenser in Builder` (or `Redid ...`; the view name is the
tab's label). Undoing in the same view shows no notice, and the notice goes when you open another
design.

An undo restores the design to exactly what it was, including the parts of the design file the
app does not model: delete a part, save, undo and save again, and the second file is the first
file byte for byte. The same holds in Plate Lab: a heat source you delete or a cold plate you
detach comes back with every key the file gave it, and an undone STL import writes the old
geometry again. A save that fails leaves the design as it was: the undo history and the next
save behave as if it had not been tried. If you undo back to the state of your last save, the
design reads as unmodified again; if you redo, it reads modified. Saving does not clear the
history. Builder keeps its pan and zoom through a restore, and a Workshop restore resets the
gesture in progress.

Tubes: an undo or redo puts back the tube routes the step held, waypoints included. It does not
re-route tubes. After a restore each tube's line matches its stored route. A tube that routes
itself automatically and that a Builder edit left out of date stays so until Workshop is next
opened, and then its per-frame sync re-routes it, as it did before there was undo.

### Results after an undo

Results are never brought back by undo. If the undo changes anything the solvers use (parts,
wires, ambient or the plate), the cycle result is marked stale, any plate result is dropped when
the plate changed, and a solve that started before the undo is discarded when it finishes. An
undo that changes only layout (positions, tube routes, tube lines) leaves the results fresh and
lets a running solve publish. Every undo and redo also clears Plate Lab's "Applied ..." lines
(the lines under **Apply duty + ΔP to loop**, **Apply loop duty + ΔP to loop** and
**Apply return T and ṁ·cp to Evaporator part**), since the values they report may no longer be
in the cycle.

### Limits

The history keeps the last **64 steps**. It also drops the oldest steps when the geometry they
hold passes **128 MiB** (imported CAD shared between steps counts once), or when the other
saved state they hold passes **16 MiB** (an estimate taken when each step is recorded). At
least one step is always kept. Making a new edit after an undo discards the redo steps.

### What is not undoable

- Solver results, run state and the run history file (`<design>.cryoruns`). They are derived from
  the design, not part of it.
- The view: selection, pan and zoom, camera, the open tab, panel sizes and window layout.
- Unfinished drafts in a field, and the Plate Lab transient run state, which reset when an undo
  changes the plate.
- Execution settings that the design file does not store, such as the CPU solver thread count.
- Saving, exporting and opening files. A save is not a step, with one exception: settings typed
  into the transient window and not yet run are written into the design when you save, and that
  write is one step, `Edit transient settings`, as it is when **Run transient march** writes
  them. It is the same step from `Ctrl+S`, **File > Save**, the top-bar Save, Save As and the
  save prompt, and it never merges with another edit. The design reads unmodified after the
  save; undoing that step makes it read modified, like any step undone past the save. An export
  changes nothing in the design.
- Anything done from the headless command line: the history records only in the window.

### Opening or creating a design clears the history

Open, Open Recent, New and Load Demo each replace the design, and each starts an empty history,
so undo cannot reach across them. The history is not saved in the design file, and opening a file
starts with nothing to undo. (Recover does not replace the design yet in this build.)

Manual check, not yet run: spec 1B's acceptance test 11 (the manual undo walk-through) is a
script for the owner on a built `cryostudio.exe`. Nothing in this section claims that it was
seen.

## Run — scripting and verification

Most command modes exit without opening a window. `--frames` is the exception: it opens the real
Vulkan/ImGui window, renders the requested number of frames, and then exits cleanly.

| Flag | Effect |
|---|---|
| `--frames N` | Open the window, render N frames, then exit 0 (render-loop smoke test). |
| `--state-dir <dir>` | Override the window session's state directory for Open Recent. |
| `--dump-field <out.bmp>` | Solve, write the colorized 2D mid-z slice as a BMP. |
| `--dump-3d <out.bmp>` | Solve, write the 3D surface-voxel render as a BMP. |
| `--cam <az> <el>` | Camera azimuth/elevation (deg) for `--dump-3d` + the interactive default. |
| `--open <design.json>` | Use this design as the source for a compatible command or window startup. |
| `--mesh <file.stl>` | Supply legacy solve geometry, or import the STL into a windowed `--open`. |
| `--solve-async` | Self-test: run the solve on the solver thread; assert it matches the sync solve. |
| `--save-roundtrip <in> <out>` | Self-test: open, save (doc-preserving + fresh), re-open, compare. |
| `--credits` | Print the embedded third-party manifest. |
| `--cpu-threads N` | CPU solver threads for this session/command; `0` = auto, range `0`–`256`. |
| `--run-cycle` | Solve a cycle from `--open` or `--load-demo`; `--dump-results-json <path>` writes results. |
| `--run-plate` | Solve the plate in an `--open` design; `--dump-plate-json <path>` writes results. |
| `--run-plate-loop` | Solve the plate loop in an `--open` design; `--dump-plate-loop-json <path>` writes results. |
| `--export-dir <dir>` | With `--run-cycle`, `--run-plate` or `--run-plate-loop`: after an ok run, write the result tables as stamped CSV files (`cycle_state_points.csv` and `cycle_summary.csv`, or `plate_summary.csv`, `plate_channel_march.csv` and `plate_sources.csv`) into the existing directory `<dir>`, replacing files of the same name. A plate or loop run also writes `temperature_field.vtk`, the 3-D temperature field as legacy binary VTK for ParaView, in metres and degrees C (its title ends with the run's `input_hash` and `units=m,C`). A loop run writes the plate tables and field of its hottest station. The CSV files use the same builders and screen units as the window's export. |
| `--export-time <YYYY-MM-DDTHH:MM:SSZ>` | With `--export-dir`: the UTC time written as `exported_utc`, so two runs give identical files. Exactly this 20-character form; without it the wall clock is used. With `--sweep` (no `--export-dir` needed) it is written as the sweep CSV's `exported_utc` and every row's `created_utc`; without it a sweep writes `unavailable` and empty cells, never the clock. |
| `--sweep <FIELD,FROM,TO,N>` | Run a one-input sweep of the `--open` design: N points (2 to 50) from FROM to TO, in SI units, written by `--dump-sweep-csv`. See [One-input sweep](#one-input-sweep-headless) below. |
| `--sweep-node <node id>` | With a cycle `--sweep` field: the Builder node whose input is swept. |
| `--dump-sweep-csv <out.csv>` | With `--sweep` (required): the CSV the sweep writes, one row per point. |
| `--run-transient` | Run the transient in an `--open` design; `--dump-transient-json <path>` writes results. |
| `--plate-backend cpu\|gpu` | Request a GPU backend for supported headless plate commands; unavailable GPU returns 125 (skip). |
| `--list-plate-devices` | Print each eligible compute GPU's stable ID and name. |
| `--plate-device ID` | Use the listed GPU for the plate solve. This selects the GPU backend. Supported headless plate runs report an unavailable device and return 125. |
| `--plate-cancel-probe <trigger>` | Measure how fast a run stops. With `--run-plate` (a plate run, or a coupled run when the design is one or `--plate-coupled` is given), `--run-plate-loop` or `--run-transient`: the run is not solved in place but sent to the solver worker as the window sends it, and cancelled at the trigger. Triggers: `fraction:<f>` (the solve in progress reaches f), `note:<text>` (the stage note contains the text), `ms:<n>` (n ms after the submit); add `,destroy` to close the worker instead, as closing the app does. It prints `plate-probe:` lines (stages, solve reports, the trigger) and ends with `stopped after X ms; published=0`, for a transient march `stopped after X ms; published=1 cancelled=1 steps=K`, or `destructor returned after X ms`. Exit 0 when the run stopped; 1 when it finished first, went on or published a whole result after the cancel, took over 120 s to stop or was refused; 125 when `--plate-backend gpu` has no GPU or the solve fell back to the CPU. It writes no file and cannot be combined with `--plate-async`, `--dump-plate-json`, `--dump-plate-loop-json`, `--dump-transient-json`, `--apply-loop-to-evaporator` or `--export-dir`. |

Example — render the R134a E1 design from the repository root (requires the full build):

```powershell
.\native\build\dev-w64devkit-full\apps\cryostudio\cryostudio.exe --open .\validation\designs\plate-e1-sample-r134a.design.json --dump-3d e1.bmp
```

### One-input sweep (headless)

`--sweep FIELD,FROM,TO,N` solves the `--open` design N times, changing one input. Point k takes
the value `x_k = FROM + (TO - FROM) \cdot k / (N - 1)` for k from 0, and the last point is TO
exactly. Each point runs exactly as if that value had been typed into the design and Run pressed,
through the window's sweep controller (`WindowAsyncController`) and solver worker. The design
file, its results and its run history are never changed, and a headless sweep never reads or
writes a `.cryoruns` file.

In the window, Simulate > Sweep… runs the same sweep through the same controller: a form in
screen units (W, g/s, °C, `\mathrm{W\,m^{-2}\,K^{-1}}`, rpm) with a node picker for cycle fields,
the progress with Cancel, a table and a plot of the settled points, and Export CSV, which writes
the same columns in screen units (`Tmax_C`, `sweep_value_W`) with each row's status against the
open design (compressor speed stays in rev/s, `sweep_value_rev_per_s`). Its points join the run history like any other run.

| FIELD | Swept input (SI) | Needs |
|---|---|---|
| `heatLoad` | total heat load, W: every load rectangle and source body (with its heat regions) is scaled by the same factor | a plate with a load above 0 W |
| `channelMdot` | channel mass flow, kg/s | channels: single-phase, supercritical, or two-phase with a Manual source |
| `inletT` | channel inlet temperature, K | single-phase or supercritical channels |
| `coolantT` | coolant temperature, K | no channels, flooded pool or bath |
| `hCoolant` | coolant heat-transfer coefficient, `\mathrm{W\,m^{-2}\,K^{-1}}` | no channels, flooded pool or bath |
| `condenserInletT` | a condenser's medium inlet temperature, K | `--sweep-node` naming a condenser |
| `evaporatorInletT` | an evaporator's medium inlet temperature, K | `--sweep-node` naming an evaporator |
| `compressorSpeed` | a compressor's speed, rev/s | `--sweep-node` naming a compressor |
| `coldPlateQ` | a cold plate's heat load, W | `--sweep-node` naming a cold plate that is not linked to Plate Lab |

Solve-for runs, a From-cycle flooded pool (coupled with the cycle), loops of plates and transient
runs cannot be swept. Plate sweeps accept `--plate-use-sample`, `--import-stl` (with
`--accept-legacy-bindings`), `--plate-backend` and `--cpu-threads`, as `--run-plate` does.

The CSV follows the export format,
[`docs/export-formats.md`](../../../docs/export-formats.md): UTF-8 with a
byte-order mark, comma-separated, the `# key: value` stamp block (`table: run_records`;
`engine_version`, `input_hash` and `inputs_current` read `per-row`; `mesh: unavailable`), then
one row per point: `id`, `kind`, `label`, `created_utc`, `status` (empty headless), the row's own
`engine_version` and `input_hash`, `backend`, `ok`, `error`, `sweep_id`, `sweep_field`,
`sweep_value_<unit>`, one column per result (for a plate `Tmax_K`, `TbaseAvg_K`, `Rjc_K_per_W`,
`dT_coolant_K`, `totalPower_W`, then `Tj:<source>_K`, `dP_Pa` and `Tout_K` when the run has
them; for a cycle `netCapacity_W`, `systemCOP` and per loop `loop<i>_Wcomp_W`, `_Pe_Pa`, `_Pc_Pa`,
`_Te_K`, `_Tc_K`, `_dischargeT_K` and `_massFlow_kg_per_s`), and `warnings`. Units are SI, as
for every headless dump (GUI exports use screen units). Numbers are
`%.17g`, so a row's values equal a plain `--run-plate` or `--run-cycle` of the same design with
that value edited by hand. A point that fails is an error row: `ok` is `false`, `error` holds the
reason and the result cells are empty.

Exit codes: 0 when every point solved ok; 1 when the design cannot be opened, the design cannot
be swept on that field (nothing is written), or any point failed or (plate) carries a critical
warning (the CSV is written first); 2 for an invalid option, before anything is solved (the
message names the option); 125 when `--plate-backend gpu` finds no GPU.

Example — the E0 sample from 100 W to 300 W, and demo1's condenser inlet from 15 °C to 35 °C:

```powershell
.\native\build\dev-w64devkit-full\apps\cryostudio\cryostudio.exe --open .\validation\designs\plate-e0-sample-200w.design.json --plate-use-sample --sweep heatLoad,100,300,5 --dump-sweep-csv e0-sweep.csv
.\native\build\dev-w64devkit-full\apps\cryostudio\cryostudio.exe --open .\validation\designs\demo1-r290-chiller.json --sweep condenserInletT,288.15,308.15,5 --sweep-node demo1-cond --dump-sweep-csv demo1-sweep.csv
```

## Status

The [E2 status record](../../../docs/design/e2-native-app-status.md) documents that milestone,
not the full current product. See the [project ledger](../../../docs/PLAN-v2.md) for later work
and decisions.
