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

The CSV follows the export format, whose only text so far is
[the draft `docs/specs/drafts/docs/export-formats.md`](../../../docs/specs/drafts/docs/export-formats.md)
(the final `docs/export-formats.md` does not exist yet): UTF-8 with a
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
