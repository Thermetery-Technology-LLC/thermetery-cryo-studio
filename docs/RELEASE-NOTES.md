# Release notes

This file is the release-lane PROSE ledger: user-facing behavior changes per release, newest
first. `scripts/native/release.ps1`'s `RELEASE.json` `notes` field and the `gh release` notes
remain infra-static (packaging/versioning metadata, not a changelog); this file is where a change
that alters what a user sees or gets — a new result, a different number for an existing design, a
badge swap — gets recorded in prose, so anyone updating release tooling or writing release
copy has a single place to read from.

## Unreleased

- **The Windows crash dump no longer holds the memory of an open design (E17 1A.10, native app
  only).** On Windows a crash writes a text report and a minidump to
  `%APPDATA%\CryoStudio\crashes`, whatever **File** > **Autosave for crash recovery** says. The
  minidump no longer holds the heap memory that stack variables point to, where the geometry and
  the arrays of an open design live. Cryo Studio also filters the memory of the dump itself before
  it keeps the dump (E17 1A.11). (In the first run of the test on a Windows machine, Windows' own
  filter flag alone left a test pattern in the stack memory.) A stack value stays only when it is
  an address inside a loaded module or inside a thread's stack; every other stack value is set to
  zero. All other memory of the dump, outside the thread stacks, is set to zero. What stays: a
  stack value that is such an address; a number of a design that happens to equal such an
  address; and the registers of every thread, the floating-point and vector registers included,
  which can hold numbers a thread was computing with when it crashed. So the values of local
  variables on the stack are gone, except those that equal such an address, and values held in
  registers stay. If Cryo Studio cannot filter a dump, it writes no minidump, and the text
  report's `minidump:` line says why. The minidump still holds the loaded modules with their
  paths (which hold the name of the Windows account) and the exception. It is meant to still give
  the call stack of each thread; this has not yet been checked in a debugger. The text report is
  unchanged except for its `minidump:` line: its `detail:` line can quote the text of an uncaught
  exception. The app's own filter is compiled but has not yet run on Windows.

- **An Adaptive run that has built its finest level ends with its resolution result (E17 1D.12,
  native app only; the Adaptive algorithm version moves to `adaptive-hmm-0.1.3`).** An Adaptive
  run that had already built and solved the level at its minimum cell size could still end with
  the warning "Physical refinement request budget exhausted; all earlier requests and the latest
  completed level are retained.", because cells already at the minimum size kept asking to be
  refined and used up the request budget. Those cells no longer ask, and such a run now ends with
  its Resolution check: either met, or the warning "A complete field is available, but the
  requested inter-level temperature target was not established." with its reason. A run that
  runs out of budget above its minimum cell size still ends with the budget warning. No other
  Adaptive result changes: the meshes, temperatures and warnings are the same, and only the count
  of stored refinement requests per level in the exported result (`markedCells`) is lower where
  cells at the minimum size used to be counted. Adaptive results now carry the algorithm version
  `adaptive-hmm-0.1.3`, so the run history marks an Adaptive run made before this release
  "stale: engine updated" and explains "This run was solved by an engine version this build does
  not have (…). Run it again to compare with this build."

- **The 2hp single-stage 404A + 14900K die template is a Uniform template (E17 1D.11, native app
  only).** A new design from this template (the pool variant, not the jet-array one) is now
  created with Uniform/manual at a voxel size of 0.25 mm and no Adaptive policy, as the Waterblock
  is, so it is no longer the exception to the rule that a template's first run ends without a
  resolution warning. Before, its first run stopped on the refinement request budget with the
  warning "Physical refinement request budget exhausted"; now it ends with no resolution warning.
  It ends without one only because a Uniform run has no Resolution check, and the template's
  notice under **Discretization** says so: the result carries no evidence of its own accuracy. The
  notice gives the measured accuracy: against a refinement series from 1 mm to 0.125 mm, the source
  mean is about 0.03 K above the estimated limit and the hottest cell about 0.2 K below it (the
  limit is an estimate from the series, not a measurement). The first run takes about as long as
  before, about 20 s on the Linux aarch64 build machine. The template also sets **Solid cell cap**
  to 2,000,000: at 0.25 mm it has 1,484,800 solid voxels, above the default of 600,000, so unlike
  the Waterblock it is refused with "Too many solid voxels" if you remove the cap. The default cap
  is planned to rise in a later release. The "peak pool flux is 100.64% of Zuber CHF" caution of
  the pool model still shows. A design saved earlier keeps its own discretization, and you can
  still choose Adaptive in Plate Lab. This replaces the exception that the E17 1D.9 entry below
  describes.

- **Crash recovery can be turned off (E17 1A.9, native app only).** **File** > **Autosave for crash
  recovery** is on by default and works as before: a copy of a modified design is written to the
  state folder about once a minute and offered after a crash. Turned off, Cryo Studio deletes this
  session's autosave files at once and writes nothing of the open design there, so a crash leaves
  nothing of the session behind and unsaved work is lost. The choice is kept for later sessions in
  `crash-recovery.txt` in the state folder. Copies left by an earlier crash are still offered at
  startup, and Recover deletes them once the design is open. The recent-files list, the run history
  file beside a saved design, the files a Save writes and the crash report (on Windows a text
  report and a minidump under `%APPDATA%\CryoStudio\crashes`; see the E17 1A.10 entry for what
  the minidump holds) are not covered.
  The Windows side is compiled but not yet run on Windows.

- **Help opens the guides in Notepad on a PC with no program for Markdown files (E17 1D.13, native
  app only).** **Help** > **Getting started guide** and **Exporting from SolidWorks** now open the
  packaged guide in Notepad, as plain text, when Windows has no program for `.md` files; before,
  they opened the GitHub pages, which a tester without access to the repository cannot read. With a
  program for `.md` registered, that program opens the guide as before, and when Notepad cannot be
  started either, Help goes on to the GitHub page and then to the **Open link** window. Compiled
  but not yet run on Windows.

- **Autosave hardening (E17 1A.8, native app only).** If an undo takes a design back to its saved
  state, its autosave is deleted at the next autosave check (usually within a minute), so a crash
  after that no longer offers the undone edits. The next edit is autosaved again. On Windows, the
  Save As dialog of a recovered design now shows the original file name correctly when it has
  non-ASCII characters; before, those characters were garbled. Two instances started at the same
  moment on Linux no longer make one of them turn autosave off, and on Windows an oddly named file
  in the autosave folder no longer hides the sessions offered for recovery. The two Windows
  changes are compiled but not yet run on Windows.

- **A Help menu, two user guides, a Release line in About and two issue forms; the release package
  carries the guides (E17 1D.2, 1D.3, 1D.1 and 1D.5, native app only).** The window has a **Help**
  menu with **Getting started guide**, **Exporting from SolidWorks** and two feedback forms,
  **Report a usability problem…** and **I went back to SolidWorks or ANSYS…**. In a release
  package, the two guides open from the `docs` folder beside `cryostudio.exe` when Windows has a
  program for `.md` files, and as GitHub pages when it has none; `release.ps1` now copies
  `docs/user/*.md` there and stops if either guide is missing. From a build tree, where no `docs`
  folder sits beside the exe, they open the GitHub pages, and the two forms open in the browser.
  **Help** > **About / Credits** shows a first line, `Release: Cryo Studio <version>
  (<commit>)`, followed by the package name from `RELEASE.json` when one sits beside the exe, with a
  **Copy release line** button for the forms' version field. The `RELEASE.json` note now says what
  the package needs: the window needs a Vulkan driver (without one it prints `fatal:` and exits),
  and solves run on the CPU by default, since Plate Lab's **GPU (Vulkan f64)** toggle is off until
  you turn it on. Not verified on a Windows machine yet: the release lane has not been run with this
  change, so the `docs` folder in a built package and the Help items of a packaged exe are untested.

- **`--open` at window startup accepts a path with non-ASCII characters (E17 1A.7, native app
  only).** On Windows, `cryostudio --open` (and `--plate-demo`) with a design path that has a
  character of the system code page outside ASCII now opens it; before, window startup failed
  with "cannot open design file". The same decoding now serves the STL name of `--mesh` and
  `--import-stl`, `--save-plate-project` and `--check-golden`. A character outside the system
  code page still does not work, for any flag but `--state-dir`. Not verified on a Windows
  machine yet.

- **The Waterblock and the parallel cold plate are Uniform templates (E17 1D.9, native app only).**
  A new design from the Waterblock template is now created with Uniform/manual at a voxel size of
  0.25 mm, and a new parallel cold plate (**New cold plate**, then **Parallel**) with Uniform/manual
  at 0.5 mm, as the serpentine plate already was. Neither carries an Adaptive policy. The first run
  takes 2 to 3 s on the Linux aarch64 build machine, against about 30 s (Waterblock) and 110 s
  (parallel plate) before, and ends with no resolution warning. It ends without one only because a
  Uniform run has no Resolution check, and the template's notice under **Discretization** says so.
  The notice also gives the measured accuracy of the peak: the Waterblock's is about 0.2 K below a
  run at 0.125 mm and the parallel plate's about 0.15 K below a run at 0.25 mm, and neither finer
  run is the exact answer either. Adaptive did not reach its 0.2 K target on these plates within the
  default budgets; you can still choose it in Plate Lab, where it starts from the default Adaptive
  policy (minimum cell 0.25 mm). What you see change on the Waterblock: the plate peak reads
  364.75 K instead of 364.12 K, and the results have no **Resolution check** row; the mixed exit
  temperature (302.39 K) and the duty (200 W) are unchanged. A design saved earlier keeps its own
  discretization, Adaptive included. One template remains an exception to the rule that a template's
  first run ends without a resolution warning: the 2hp single-stage 404A + 14900K die template stays
  in the list with its warning. Its first run does not meet the Resolution check: refinement stops
  on the request budget one level above the minimum cell, so its temperatures are indicative. A
  measurement on 2026-11-25 showed that a larger budget alone does not clear the warning; what to
  do with this template is an open decision. The Waterblock template also sets **Solid cell cap**
  to 1,200,000, twice the
  default of 600,000, which is a latency guard and not a correctness limit: at 0.25 mm the
  Waterblock has 542,720 solid voxels, so with the default cap its grid line warned that it might
  exceed the cap, and a block with about 10% more solid voxels was refused. Its first run is
  accepted at the default cap too. Under **Voxel size**, the caution "Voxels under 0.5 mm can make
  the solve very slow." is gone: the grid line and its cap note give the cost. A template now starts
  from its own voxel size and cell caps, whatever plate was open before it was created: the
  Waterblock from 0.25 mm and its cap, a new cold plate from 0.5 mm, every other template from 1 mm
  and no cap. One undo restores the earlier ones.

- **The four bath templates meet the Resolution check on their first run (E17 1D.8, native app
  only; the Adaptive algorithm version moves to `adaptive-hmm-0.1.2`).** A new design from the
  LN2 pot, dry-ice pot, Novec immersion or water vacuum bath template now ends its first run with
  the Resolution check met and no "requested inter-level temperature target was not established"
  warning. These templates now ask for a 0.125 mm minimum cell and 5 refinement passes, and mark
  cells for refinement above half the 0.2 K temperature tolerance, so the first run takes a few
  seconds longer (about 2 to 9 s here, against 1 to 2 s) and refines more: the plate peak of the
  LN2 pot and the water vacuum bath rises by 0.16 K, the dry-ice pot's by 0.08 K. The check also
  no longer calls a reversal between levels an oscillation when one of its steps is under 1% of
  the tolerance. Plate Lab's Adaptive controls have a new field, **Marking fraction**, after
  Temperature tolerance: cells are marked for refinement above this fraction of the tolerance; it
  shows 1 for an existing design, which saves exactly as before and marks cells exactly as
  before; the new 1% tie band can still change such a design's Resolution verdict (an existing
  dry-ice pot or Novec design can now meet the check). The Waterblock, the
  R404A pool, the cold plates and every other template are unchanged, and the Waterblock still
  ends with its Resolution warning. A run recorded with the earlier version string
  `adaptive-hmm-0.1.1` reads "stale: engine updated" in the run history.

- **Export corrections (E17 1C.7, native app only; no number in any export changes).** A text
  cell in an exported CSV that starts with `=`, `+`, `-`, `@`, a tab or a carriage return, such
  as a heat-source label, a body id, a warning text or a run label, is now written with a leading
  single quote, so Excel and other spreadsheets show it as text and never run it as a formula.
  Numbers are unchanged: a negative value keeps its minus sign and gets no quote. The export of a
  transient march you cancelled now says so in a stamp line,
  `# cancelled: true; partial; reached_t_s=<t>; requested_duration_s=<d>`, so the file is not
  taken for a complete march; every other export is byte-identical to before. Every export file
  (CSV, VTK and PNG, from File > Export, the sweep window or `--export-dir`) is written to a
  temporary file and renamed into place, so a write that fails (disk full, a dropped share)
  keeps the earlier file and leaves no cut-off one. On Linux the save dialog asks before it
  replaces a file and adds the extension to a name typed without one. The format contract of
  every export file is committed as `docs/export-formats.md`.

- **Click-to-place coolant ports in Plate Lab, typed port fields, and a port check before you run
  (E18 2B.2 to 2B.5, native app only; no number changes and no engine version moves beyond the
  three of the port-frame entry further down).** With channels on in the Refrigerant channels
  card, the viewport tools gain **Place inlet** and **Place outlet** beside Select / orbit, Place
  region and Place load. Click a plate face over a channel and the port box is placed for you:
  the app looks inward from the click to the cavity under it and sizes the box from the cavity
  and the footprint (drag to size the footprint). The inlet is drawn as a blue wireframe and the
  outlet as an orange one. One pick is one Undo step, "Place inlet" or "Place outlet"; picking the
  box that is already stored changes nothing and adds no step. A pick is refused, with its reason
  in the line under the tool buttons and nothing drawn, when it lands on a source body ("Ports go
  on the plate, not on a source body. Pick a plate face."), on the IHS slab, over solid ("No
  cavity under this point. Pick a face over a channel."), over a cavity that runs through the
  plate ("The cavity under this point runs through the plate. Pick a closed channel."), on a lid
  sunk in a recess (the 2A.7 entry below), where geometry cannot be read, or where the new box
  would overlap the other port ("This outlet would overlap the inlet. Pick a point away from
  it."), and a drag that leaves its face is cancelled. The **Port regions** block of the
  Refrigerant channels card now has typed fields for each port, "min x y z mm" and "max x y z mm"
  in millimetres from the plate's bounding-box minimum (the frame the ports are stored in; a
  sphere port from an old file shows its centre and radius). One committed field is one Undo step
  ("Edit inlet port" or "Edit outlet port"); a maximum not above its minimum is refused with a
  message and nothing is stored. Auto-propose ports and Clear stay. **The ports are checked
  before the run.** In Uniform/manual mode a status line under the fields reads "1 channel fed",
  "N channels fed" or "No channel is fed by both port regions.", followed by the engine's own port
  warnings, and a Critical one such as `CHANNEL_PORT_LEAK` replaces it; it is the check the solve
  makes, run on the preview of the voxel grid. In Adaptive mode **Prepare / check Adaptive** now
  also resolves the ports once the channel flow is set, after the geometry prepares: a port that
  feeds no channel, or a mouth layout Adaptive cannot march, makes the report read "Preparation
  refused; review diagnostics." with a Critical diagnostic, and the line reads "Prepare / check
  Adaptive: both ports feed the channels." when they do. Run is never blocked by either check.
  What happens to ports when the geometry changes: hiding or showing a component, or tagging a
  source body, keeps both ports where they are in the world (the 2A.7 entry below); changing the
  load face of an imported plate clears both ports with the notice "The load face changed, so
  the inlet and outlet ports were cleared; place them again.", and Undo brings them back; a design
  saved before geometry was embedded opens with its saved ports and side-face loads unchanged and
  only the migration notice. On a generated cold plate the port tools and fields are disabled
  with the tooltip "Detach the generator to edit ports", because the ports are the bands its
  parameters derive. **The frame fix that makes the modelled port the drawn port** (Uniform and
  `--run-plate` solves read ports from the plate's bounding-box minimum, with the E1, E7-SP and
  E7-SC engine versions bumped on both engines) is the entry "Coolant ports now land where they are
  drawn..." below and is not repeated here; the native single-phase version has since moved again
  to `e7-sp-native-1.1.0` (the single-phase entry below). The web app is frozen and gets none of
  this.

- **The web app is frozen (E17 W1, web app only).** The owner froze the web app on 2026-11-24:
  it gets no new features, and the desktop app is the current product. The web top bar now says
  so in a line beside the brand ("Web app frozen as of 2026-11-24: no new features. The desktop
  app is the current product."), and its tooltip says that numbers in the web app can differ from
  the desktop app's because the two engines have diverged: treat a web result as the web
  engine's, not as the desktop app's. When a design file is loaded, the web now compares the file
  with what its own save would write and refuses what it cannot do faithfully, naming the content
  each time. Save is refused while the file holds content a web save would remove (for example a
  generated plate's `plate.generator`, an embedded `plate.geometry`, a channel coolant
  `plate.channels.fluid`, or a capillary tube's `lengthHX`), because saving would delete it from
  the file. Run is refused while the cycle side holds such content (a cap tube with `lengthHX`
  would be solved without its suction-line heat exchanger). Run plate sim is refused while the
  plate side holds such content, or while the design puts heat in `plate.sourceBodies` or
  `plate.interfaces`, which the web does not solve (it solves only the load map, so such a design
  would run with part of its heat or none); this is also the refusal of a generated plate that
  D-E18-8 asked for. A loop of plates, a transient block or a source's power profile does not
  refuse a run: a line near the plate Run button says which of them the file carries and that the
  web does not use them. Open such a design in the desktop app. A design the web wrote itself is
  never refused. Loading a demo clears the cycle-side refusals and applying a plate preset clears
  the plate-side ones. No engine changed and no web golden moved.

- **Single-phase channels on the voxel grid: the duct section no longer depends on how deep the
  port boxes reach, a headered manifold gets its legs' duct shape, and the "acceleration" part of
  ΔP is physical (E18 2D.8, native app only; single-phase engine `e7-sp-native-1.1.0`). Numbers
  change for every Uniform single-phase result; Adaptive numbers do not, only the version in their
  stamp.** The channel's flow area
  is now the median cross-section between the inlet and outlet port regions, so a port box two or
  five layers deep gives the same section, duct shape and port loss as a one-layer box (the
  five-bore sample plate now reads its true 5 x 4 mm bore, aspect ratio 0.8, where it read 0.70).
  A connected cavity of several parallel legs, such as four bores joined by headers, takes one
  leg's duct shape and raises a new Info warning, `SP_PARALLEL_LEGS`, that names the number of
  legs, says they are treated as equal ducts with an equal flow split and that header losses are
  not modelled; before, four square bores got the values of a flat duct, with h up to about twice
  too high and no warning. Every bin of a Uniform channel now runs at the channel's mass flux, so
  an unheated straight bore shows an acceleration of 0 Pa (the Waterblock showed 3.9 Pa, the
  generated serpentine about 500 Pa) and its pressure falls steadily along the channel. What you
  see on the Waterblock golden: mean h 2277.6 to 1982.2 W/m²K, peak temperature 325.16 to
  326.42 K, Rjc 0.110 to 0.118 K/W, channel ΔP 63.5 to 64.3 Pa (friction 34.2 Pa, ports 30.1 Pa,
  acceleration 0.03 Pa). The reviewers' manifold at 0.02 kg/s and 200 W now peaks at 332.04 K,
  where four separate bores peak at 331.83 K (327.86 K before, against 330.50 K). In the E15
  coolant-loop walkthroughs the plate's drop moves from 35.6, 39.4 and 38.4 kPa to 34.1, 39.2 and
  38.1 kPa and the pump ΔP from 82.1, 89.9 and 88.1 kPa to 80.5, 89.7 and 87.7 kPa. A ΔP that
  rounds to zero prints "0 Pa" (it printed "-0 Pa"), and the Total ΔP row reads Pa below 1 kPa like
  the split row and the channel table. An Adaptive run of a multi-leg cavity is still refused, as
  before. Two-phase, supercritical, bath, E0 and transient results are unchanged.

  The walls inside the inlet port box now take the fully developed h, the lowest value the duct
  correlation gives, instead of the entrance value of the channel's first bin, so a deeper inlet box
  no longer cools the plate by putting more wall at the highest h; the mean h and the first point of
  the h profile include those walls. What it costs: on the sample plate at 200 W with a one-layer
  inlet box the peak rises from 339.55 to 340.74 K and the mean h falls from 2295.8 to 2001.2 W/m²K,
  so for those walls the model errs to the warm side. What is left: a deeper inlet box still lowers
  the peak a little, by 0.015 to 0.019 K per layer on the sample plate (about 0.46 K per layer
  before), 0.03 K per layer on a 4 x 4 mm test bore and 0.07 K in all for the reviewers' bores with
  boxes 8 layers deeper, because the entrance profile starts at the port edge and moves toward the
  hot spot with it. Starting the profile at the start of the port box instead was not adopted: it
  made the peak rise by 0.24 to 0.43 K per layer, a larger dependence on the box. The figures above
  include this change.

- **Hiding a component no longer moves the dies on the plate, and a few generated-plate and
  port-pick corrections (E18 2A.7, native app only; no engine version moves and no result
  changes for a design that does none of the below).** Hiding or showing a component in the
  Geometry card, or tagging or releasing one as a source body, can move the corner of the
  plate's bounding box that every placed item is measured from. Since 2B the inlet and outlet
  followed that move, but the top- and bottom-face loads, the IHS block, analytic source bodies
  and the jet target did not, so hiding a fitting beside the plate moved a die across the plate
  with no message. Now every placed item keeps its position in the world: loads on every face,
  the IHS block, analytic source bodies, the jet target, both ports and the bath seal. A load
  that sat on the component you hid stays where it was, off the plate (the run reports it as
  `LOAD_OUTSIDE_PLATE`), and comes back when you show the component again. A hide followed by a
  show (or a show followed by a hide) returns every placed value you did not edit in between to
  exactly what it was, to the last digit, so the run history still reads the earlier run as
  current and a save writes the same bytes; a value you edited while the component was hidden
  keeps its new position in the world. The same holds through Undo and Redo: a placed value that
  is back, with the component hidden or shown as it was, at a value it held there before (an undo
  of a show or of an edit, a redo) comes back to exactly its earlier digits on the next hide or
  show. A hide or show made after adding or removing a placed item starts this over: the values
  then present come back by the plain move, which can differ in the last digit, and undoing the
  add or the remove after that hide or show does not bring the earlier digits back. This changes what
  D-E14-7 kept for x and y on a hide; [F] ruling 44 records why and puts it to the owner. On a
  generated cold plate: the inlet and outlet are always the bands its parameters derive. A design
  file that states other ports opens on the derived ones, in the app and in `--run-plate` alike,
  and the Cold plate parameters card says "The inlet and outlet stored in the design are not the
  ones its cold plate parameters derive. The derived ports are used; a save writes them." A file
  that states no ports opens on the derived ones with no message. A design saved by this app
  opens unchanged and saves the same bytes. An
  edit in the Cold plate parameters card of a plate that differs from its parameters (an
  embedded plate, or the sample a design names) now keeps each load's offset from the centre of
  the plate you placed it on, as Regenerate does; before, the load could move by half the
  difference without a notice. The same edit now names the plate "Cold plate" instead of keeping
  the sample's name or an imported file's name, so a save without embedded geometry no longer
  reopens as the sample. The Transient panel's Run now refuses a generated plate whose channels
  merge at the current voxel size, with the same text as the steady Run ("The cold plate does not
  classify exactly ... Reduce the voxel size before solving."), shown as "March refused: ...".
  Click-to-place on a face below the top of the plate (a stepped lid, an end face between
  mounting ears) now finds the channel under the face you clicked and puts the port box in it;
  before, the box landed in the air above that face and the check asked you to widen it. A
  click on a lid sunk inside a rim, with a channel under it, is refused: "The clicked face lies in
  a recess with a cavity under it, so a click cannot tell an open bore from a recessed lid. Type
  the port box in the min x y z and max x y z fields." Before, the box landed in the air above
  the lid with no message.

- **Single-phase coolant channels now get pressure drop from the real duct shape, with developing
  flow and port losses, and laminar h from the duct shape and entrance length (E18 2D, native app
  only; single-phase engine `e7-sp-native-1.0.0`). Numbers change for every single-phase
  (waterblock) result.** Friction now uses each channel's flow area and duct shape instead of a
  round pipe of the same hydraulic diameter, adds the developing-flow term near the inlet, and
  charges a sharp-entrance and an exit loss at the ports (a plenum assumed at each). Laminar h
  depends on the duct shape and is highest at the inlet, falling toward the fully developed value
  for that shape, in Uniform and Adaptive runs alike. This supersedes, in the desktop app, the
  fully developed `Nu = 4.36` the single-phase model used since E7 (D-E7-8; D-E18-6). What you
  see: on the single-phase Waterblock golden (the five-bore sample plate, water at 300 K and
  0.02 kg/s, 200 W) mean h rises from 628.5 to 2277.6 W/m²K, the peak temperature falls from
  367.2 K to 325.2 K, Rjc from 0.324 to 0.110 K/W, and each channel's pressure drop rises from
  29.1 Pa to 63.5 Pa (friction 30.5 Pa, ports 29 Pa, acceleration 3.9 Pa); the mixed exit
  temperature is unchanged. In the E15 coolant-loop walkthroughs the plate's drop rises from about
  21 to 22 kPa to 36 to 39 kPa and the pump ΔP from 67.5 to 72.8 kPa to 82.1 to 89.9 kPa; the
  peak temperatures fall by 1.7 to 9.6 K. Plate Lab's accuracy chip now reads "single-phase h:
  developing laminar, duct shape", and its tooltip gives the uncertainty (h +5 %/-20 %, friction
  ±15 %, port losses ±50 %, transition Re 2300 to 4000 ±25 %), says that turn and header losses
  are not included, so ΔP is a lower bound for serpentine and manifold plates, and names the
  engine version. A new "ΔP split" row under Total ΔP shows friction, ports and acceleration for
  the channel with the highest ΔP; a channel the pressure floor acted on keeps its
  `CHANNEL_MARCH_PRESSURE_FLOOR` warning and shows no split. The channel table prints ΔP with its
  unit, in Pa below 1 kPa (it used to read 0.1 kPa for a waterblock channel). File > Export's
  `plate_summary` gains `dP_friction`, `dP_ports` and `dP_accel` rows in kPa after each such
  channel's `length` row (additive; the format stays `cryostudio-export-1`), and the
  `engine_version` stamp of an Adaptive single-phase result gains `;channels=e7-sp-native-1.0.0`.
  `--dump-plate-json` results gain `dPParts` on those channels and, on Adaptive single-phase runs,
  `provenance.channelsEngineVersion`; every other path writes the same keys as before. Two-phase,
  supercritical, bath, E0 and transient results are unchanged. Per D-E18-2 there is no notice
  when an older design is opened; the version string (and 2E's run history, when it lands) says
  which model made a number. The web app keeps the old model and its chip (`e7-sp-0.3.0`), so the
  same file gives different single-phase h and pressure drop in the two apps; its tooltip now says
  so. The model, its sources and its limits are in `docs/design/sp-duct-model.md`. The native
  single-phase self-golden and the re-recorded E15 loop SHAs were minted on Linux aarch64; they must be
  confirmed on the Windows build before this reaches main, and that has not been done yet.

- **Plate Lab now warns when a fin, wall or coolant gap is too thin for the grid (E18 2C, native
  app only; no engine-version bump, no number changes).** Every Uniform run and every Adaptive
  preparation measures wall and gap thickness on the imported plate mesh itself. A feature that
  vanished from the grid (a fin that holds no voxel centre, or a gap filled solid) gives an amber
  `THIN_FEATURE_LOST` line in the results warnings; one that survives with fewer than 2 cells
  across gives `THIN_FEATURE_UNRESOLVED`. Each line names the thinnest such feature: wall or gap,
  its thickness and location in mm, the voxel or cell size, the size that resolves it, and how
  many others there are. When that size would exceed the total cell cap, the line says so and,
  where the design's composition supports it, offers Adaptive meshing; the offer does not check
  the mesh, so Adaptive may still refuse it. Both are Warnings: no red banner above Tmax, and
  `--run-plate` still exits 0, so scripts that want to fail on them read the codes from
  `result.warnings` in `--dump-plate-json` output. A plate thinner than one voxel still refuses
  with `NO_SOLID_VOXELS`, and the refusal now also lists `THIN_FEATURE_LOST`. On Adaptive, Prepare
  / check Adaptive lists the features as Warning diagnostics whose 'Review global minimum cell
  size' button moves the viewport marker onto the feature, and an `E16_GEOMETRY_UNRESOLVED`
  refusal now ends with the measured thickness and a minimum cell size. Adaptive counts thickness
  in cell widths along the feature, so a wall that crosses a fine and a coarse cell is judged by
  both. A very large mesh may skip the check (`THIN_FEATURE_CHECK_SKIPPED`, Info). Temperatures,
  Rjc and every other number are unchanged; only warnings are added, so per D-E18-2 there is no
  engine-version bump. Expect the warning on coarse grids of the sample-plate templates (the 2 mm
  floor at 2 mm voxels) and on imported assemblies: on the shipped `cpu-evap.stl` at 1 mm both
  lines name sub-0.02 mm slivers on the rim as the thinnest feature, and the real 1.2 mm gap and
  1.4 to 1.5 mm walls are counted among the others. Both lines also offer Adaptive meshing, which
  refuses this mesh (`E16_GEOMETRY_INVALID`, intersecting surface triangles). Every preparation
  measures the mesh again, so repeated preparations pay for it each time, and the cost is worst on
  coarse grids, where each solve is cheap. On the shipped `cpu-evap.stl` (3,862 triangles; Linux
  aarch64) a plate-only solve-for at 3 mm voxels runs about 7 times slower (0.35 s against
  0.05 s) and one at 1 mm about 7 percent slower, cycle-coupled searches spend about 11 percent
  of their time on the check, and a single 1 mm run 3 to 9 percent. Caching the measurement is
  follow-up step 2C.5b.
  The measured cost is in the 2026-11-24 PLAN-v2 amendment. The web app has no thin check and is
  unchanged.
  Since 2C.5b the measurement is taken once per solve-for and per cycle-coupled search, so the
  repeated cost above is gone apart from that one measurement (the 3 mm solve-for runs in 0.07 s
  against 0.35 s; cycle-coupled searches on it spend about 3 percent of their time, not 11); the
  warnings and every number are the same bytes. Three wording fixes ride along: a recommended size
  past the solver's limit no longer also names the cell cap, a size or location never prints in
  exponent form (`1e-05`), and an Adaptive refusal about a source body no longer ends with a plate
  thin feature.

- **Coolant ports now land where they are drawn on a centred, rotated or offset import, in
  Uniform/manual and headless solves (E18 2B.1, BOTH builds — web and native; engine versions
  `e1-0.3.0`, `e7-sp-0.3.0`, `e7-sc-0.2.0`).** Inlet and outlet regions are stored relative to
  the plate's bounding-box minimum, and the Adaptive solve already read them that way. The
  Uniform (voxel) solve, including `--run-plate`, read them against the raw mesh minimum instead,
  so the two agreed only when the plate mesh started at (0, 0, 0). On a mesh centred on the
  origin, turned onto another load face, or simply imported away from the origin, the ports
  missed the channel mouths and the run fell back to the uniform-h solve with
  `CHANNEL_PORT_UNMATCHED` or `CHANNEL_PORT_LEAK`. Both engines now resolve ports through one
  function, `resolveChannelPorts`, that shifts them by the plate mesh minimum first. **Numbers
  change** for a Uniform or headless design that has channel ports and a plate mesh minimum other
  than (0, 0, 0): it now solves the channel it was drawn on. A design whose mesh starts at the
  origin, which includes every shipped preset and golden case, gives the same numbers as before,
  and only its engine version string changes. Adaptive results do not change. The two-phase
  (E1), single-phase (E7-SP) and supercritical (E7-SC) engine versions are bumped on both
  engines, so earlier runs read as made by an older engine; per D-E18-2 there is no one-time
  notice when such a design is opened. The native single-phase stamp is now an alias of the
  shared `E7_SP_ENGINE_VERSION` instead of a second copy of the string. Web golden expected
  files were regenerated on the Linux aarch64 build machine (version strings only) and are
  re-minted on win32/node24 before this reaches main.

- **Plate Lab's IHS, transient, and voxel controls now behave as labeled (issues #61-#63;
  native transient engine `e9-0.2.0`).** Meshed-IHS footprints are visible beneath their heat
  sources in the load map, both footprint coordinate pairs are explicitly lower-left corners,
  and the IHS has its own Center action. The 3D thermal surface now keeps source/IHS category
  colors out of the temperature colormap. Dynamic-pool pressure, inventory, level, boiling
  regime, and Robin boundaries advance at every `dt`; `K` throttles only the expensive cycle
  refresh, and cancellation is checked inside that work. Piecewise-linear power profiles ramp
  between ordinary breakpoints, frozen-pool runs no longer inherit an unintended transient
  cycle callback, and a docked Transient Load panel remains attached to Plate Lab when a Builder
  run opens Results. The voxel-size fields no longer impose arbitrary 0.25 mm/100 mm limits;
  the existing cell budgets remain the safety boundary, and overflow-safe estimates now refuse
  impossible grids instead of wrapping. The intentional dynamic-pool numeric change is recorded
  by the E9 version bump and regenerated native transient goldens.

- **A jet array can now take its flow FROM THE CYCLE it is attached to, instead of you typing a
  number (E12γ, BOTH builds — web and native; no engine-version bump, see below).** The jet drive
  gains a third, mutually exclusive option beside nozzle-exit velocity and array-total volumetric
  flow: **from cycle**. In a From-cycle (coupled) run the array's total liquid flow is resolved
  from the loop the solve actually landed on —
  `flow = mass flow × (1 − evaporator-inlet vapour quality) × circulation ratio ÷ saturated-liquid
  density at the pool pressure` — so the nozzle velocity the CHF credit is computed from is the
  velocity that loop can really deliver, and it **re-resolves at every probe of a solve-for
  search**, because moving the load moves the mass flow. Only the liquid fraction is credited:
  flash gas does not pass a liquid nozzle as liquid momentum, which on the reference rig discards
  37.4 % of the circulating mass — the conservative direction, deliberately. **Circulation ratio**
  defaults to **1.0** (direct-fed, the conservative floor) and is accepted only in **[1, 10]**, so
  recirculating flooded systems can say so without it becoming a free gain — and if a value outside
  that range reaches the engine anyway, **the refusal says so by name**
  (`circulationRatioOutOfRange`), rather than reporting the generic "the drive was not resolved"
  that a missing cycle would also give. Nothing is hidden:
  every run that resolves a flow this way emits an info line naming the numbers it used —
  *"jet flow from cycle: 1.53878e-06 m3/s array total (mdot 0.00142203 kg/s, x_in 0.374498,
  CR 1.00, rhoF 578.045 kg/m3) - nozzle velocity 2.449 m/s."* — and no result field changed to carry
  it. **A resolved flow is not a granted ceiling**, and that line no longer pretends otherwise: the
  resolution happens before the plate solve, so if the solve then declines the credit — the target
  overlaps no eligible face, or the faces it does overlap are above the liquid line — the same line
  is published with the outcome attached (*"NOT APPLIED: the plate landing granted no jet credit…"*)
  and the `JET_CHF_DROPPED` warning beside it names the reason. The realized numbers are still
  printed, because a reader needs them to see what was offered and why it was refused.
  That attached outcome now also stops **promising a warning that did not fire**: on a solve with
  nothing submerged (an empty or vapor-only pool) the engine runs no CHF check at all and states no
  jet reason, so the line no longer ends "`JET_CHF_DROPPED` names the reason" — it says the check
  never ran, in the same words the Plate results readout has been using for that state. And
  **asking for the cycle's flow *and* typing a drive number is refused, not silently reconciled**:
  that was always a spec error, but the resolver used to overwrite the number you wrote with the
  one it derived and hand the result a credit anyway. Both drives are now left exactly as authored
  and the solve withdraws the credit as `specInvalid`, on every path — the forward run, the
  solve-for search and its fallback alike.
  **From cycle only means something where there is a cycle**, and the engines say so instead of
  guessing: a from-cycle drive that reaches the plate solver unresolved — a plate-only run, a
  manual pool — **withdraws the credit outright** (multiplier 1.0, a `fromCycleUnresolved` reason
  and a warning) rather than inventing a flow for a loop it cannot see. **Both apps' jet panels
  now offer the drive**: the Drive selector gains a *From cycle* entry that is selectable only when
  the run would genuinely resolve it — the pool source is From cycle *and* its loop has actually
  been solved. Otherwise it is greyed out and says why, in the same sentence that states what it
  would have done (the liquid fraction only, at the direct-fed circulation-ratio floor of 1),
  because a reader who cannot pick the option still deserves to know what it does; that sentence
  now also renders as an in-panel hint rather than only as a hover tooltip, which Windows draws
  with the OS select popup and does not reliably show. **Circulation ratio** is an advanced field
  beside it, clamped to the same [1, 10] the design-file readers enforce, and left unset it means
  the resolver's floor rather than a number written into your file. A `fromCycle` jet **saves and
  re-opens** in both builds — switching the drive away removes both of its keys, and a design
  without them is byte-identical to a pre-E12γ one. A design that carries the drive into a session
  that cannot resolve it still loads and draws an up-front advisory naming `fromCycleUnresolved`,
  and then gets exactly that verdict from the engine; there are **three** such sessions and each
  gets its own sentence — a manual pool, a cycle-linked pool whose loop has not been solved, and a
  graph edited since the last solve (the run recompiles it, and a graph that no longer compiles
  falls back to the plate-local solve). The readout itself gained nothing: the info line above is
  the surface, and it renders in the ordinary warning list on both products.
  On the corrected reference rig — the same 60 × 60 × 9 mm copper plate, centred 20 × 20 mm die
  and R290 single-stage loop the jet-CHF ledger case uses, now fully flooded with five 0.4 mm
  nozzles aimed at a centred 30 × 30 mm top-surface target — allowable power goes from
  **264.375 W with no jet to 376.25 W** (×1.423) at an applied multiplier of **1.56×**, with the
  binding constraint still `chf`. **The resolution changes the drive and
  nothing else**: the same array driven by a literal nozzle velocity equal to the resolved one
  produces a bit-for-bit identical result, and that is a committed ledger pin, not a claim. Runs
  with no jet block, and jet runs on the other two drives, are byte-identical to before. Full
  evidence — the resolution verified against an independent cycle solve, the per-probe
  monotonicity trace, and the solve-for band re-measure on this family — is in
  [`validation/reports/jet-fromcycle-978a9d6.txt`](../validation/reports/jet-fromcycle-978a9d6.txt).
  No engine-version bump is owed: the feature adds outputs only and moves nothing a saved design
  could already express.

- **Jet impingement can now raise the CHF ceiling of a flooded pool, opt-in, on submerged
  top-facing (+z) faces inside the jet footprint — the exposed top surface, one face per column
  (E12 tier 1, BOTH builds — web and native; no engine-version bump, see below).**
  **You can author one from the UI of either app, and save it in a design file** (E12β — the
  authoring surface that the first cut of this entry said did not exist yet; it ships in the same
  release). A jet array is a **jet group in the flooded-pool section** of the Plate sim panel in
  BOTH apps — Cryo Studio (desktop) and the browser builder: an enable toggle, the seven spec
  fields (jet count, nozzle diameter, the exclusive drive — nozzle-exit velocity **or** array-total
  volumetric flow — pitch, standoff, and the target footprint x/y/w/d with a "Cover the plate
  footprint" button), and, under Advanced, the labeled multiplier override, which is described as
  what it is: an override that **bypasses the correlation entirely** (the cap and the floor still
  bind). Enabling seeds a reference array whose footprint COVERS the plate; to receive credit, a
  modeled +z face inside it must also be submerged **at the level the run solves at** **and be the
  topmost one in its column** — the exposed surface a jet can actually strike, not the floor of a
  bore or channel running beneath it.
  A target that overlaps no such face is rejected loudly, while a footprint that misses the
  governing +z family still buys nothing.
  Beside the CHF-margin readout, a **Jet CHF** section states the effective ceiling as a multiple
  of Zuber and the credit's state — one of five arms in both apps: *applied* / *applied, capped* /
  *applied, floored* / *applied, authored override* / *not applied* — and when the clamp binds it
  says **"capped at 3.00× Zuber"**, i.e. the cap, never the value that was clamped (and it says
  whose value that was: the correlation's, or the multiplier you authored). A run that granted no
  credit reads *not applied* and claims nothing: if the engine named a reason the readout points at
  it, and if the solve never ran a CHF check at all — an empty or vapor-only pool — it says that
  instead of inventing one. The array persists as a `plate.jet` design-file block (same key, same key
  order in both apps, and it sits with the other pool keys), so a design authored in one app opens
  with the same array in the other; a design with no block is byte-identical to before and CLEARS a
  stale array rather than letting it ride onto a different plate. Two **design presets** ship the
  demo in both apps — *2hp single-stage 404A + 14900K die* and *2hp single-stage 404A + 14900K die
  (jet array)*: the same fully flooded 60 × 60 × 8 mm plate in an R404A pool at 1.2 bar with a
  centred 12 × 24 mm die at 253 W, differing in exactly one thing. Loading one after the other
  moves that die from **105.73 % of the plain Zuber ceiling (critical)** to **54.47 % of the
  jet-informed one**, below the 70 % margin-warning threshold, at an applied multiplier of 1.94×,
  with **Tmax, the mean base temperature and Rjc bit-for-bit
  unchanged** (the three closure scalars both products pin; the temperature field itself is not
  compared array-by-array, so we do not claim it is). Both engines reproduce the same demo; their
  app-path tests pin the effective ratios and the realized multiplier (1.9409115734114488) directly
  — the multiplier is closed-form correlation arithmetic and comes out bit-for-bit the same in
  both, while each engine pins the ratios IT realizes: the conduction solve and the peak-flux walk
  land on neighbouring iterates, 1.7e-8 apart at 2 mm, which is why the cross-engine claim there is
  a stated criterion and not a bitwise equality.
  The jet preset also fires the standing correlation-transfer
  disclosure every time, by design: at this product's pool pressures that transfer is permanent,
  and a preset that looked clean would be lying. The engine API is unchanged and still accepts a
  jet array directly (`flooded.jet`: jet count, nozzle diameter, pitch, standoff, target rect, and
  either nozzle velocity or array-total volumetric flow); the desktop CLI lowering now carries the
  saved block too, so a jet design solves as authored there rather than silently solving jet-free.
  One difference worth knowing between the two apps: the desktop readout prints the correlation's
  multiplier as a number, while the browser build keeps that value as an engine-internal diagnostic
  and states the ceiling as "above 1.00× Zuber" unless the clamp, the floor or an authored override
  fixes it — the CHF-margin warning quotes the multiplier in both builds whenever the margin check
  fires.
  Where the jets land, the reported peak-flux-to-CHF margin is measured against a **jet-informed ceiling**
  instead of the plain flat-plate Zuber value — on the reference rig that lifts the CHF-limited
  allowable power from 288.28125 W to 510.9375 W at 1 m/s (×1.772), and on a coupled rig from
  264.375 W to 510 W (×1.929), with the binding constraint still reported as `chf`. **Runs without a jet block are
  byte-identical to before** — every existing golden case and every jet-absent population is
  unchanged, proven leg by leg against the previous release point.
  What moves and what does not: the jet raises a **ceiling**, never a duty and never the
  boiling closure, so at the same power **Tmax, the base temperature and Rjc are bit-for-bit what
  they were** (the pinned scalars) and the temperature field is structurally untouched — only the
  margin percentage and any CHF-limited solve-for answer change. The credit is **clamped at 3.0×** and the clamp is real machinery, not a safety belt:
  above roughly 2 m/s it binds on essentially every geometry, and when it does the result says so
  (`jet CHF: multiplier clamped to the 3.00x cap (correlation gave 3.08x) — the ceiling claim is
  the cap, not the correlation value`). Symmetrically, a weak array whose correlation value falls
  BELOW 1.0 is **floored at 1.0 and says so** — a jet never lowers the ceiling. The credit **dies
  with standoff**: it fades as the nozzle is pulled back and is withdrawn entirely at
  min(30 mm, 25 nozzle diameters), where the literature says a submerged jet behaves like plain
  pool boiling. Out-of-envelope inputs **clamp and warn, never extrapolate**;
  at this product's pool pressures the correlation is being transferred about 2–3× outside its
  fitted liquid-to-vapour density ratio, so a jet-enabled run carries a standing `±30–50 %`
  uncertainty disclosure on the ceiling — and a standing **configuration** disclosure besides: the
  correlation is fitted entirely on CONFINED jets, this product's jet is unconfined in an open
  pool, and the literature identifies confined jets as the highest-CHF configuration, so the
  transfer is in the optimistic direction and is not quantified. Those two disclosures are now
  **two separate rows**: the ±30–50 % band belongs to the fitted-database transfer and never
  described the confinement one, which states its direction and deliberately quotes no number.
  Three limits worth knowing: the
  target rect must overlap a canonical +z face that is modeled, is the topmost one in its column,
  and is **below the liquid line the run itself solves at** — including a level derived from a
  commanded charge rather than authored, which is re-checked at every level iterate and settled
  by the one the run accepts. Zero eligible +z overlap hard-drops the credit as
  `targetNoOverlap`, with no transfer, cap or override disclosure left standing and the margin
  sentence back on the plain Zuber ceiling; missing the governor while still overlapping an
  eligible face is a measurable no-op; the array must **fit inside that rect**, or the credit is withdrawn
  outright rather than evaluated on a geometry that does not exist; and there is **no fin-area,
  fin-efficiency or confinement model** — eligible +z faces on a finned mesh can still receive the
  same flat-plate multiplier. Two further refusals and one wording
  fix: **nozzles wider than their own pitch are rejected** (the bores would intersect, so the array
  cannot be built — exactly equal is tangent bores and is allowed), a target rect whose edges are
  too large for any grid to index is rejected rather than stamped, and a **floored** credit now
  prints the plain-Zuber margin sentence rather than "the jet-informed ceiling (up to 1.00×)" —
  at 1.00× the effective ceiling IS the plain Zuber ceiling, and the floor is still disclosed on
  its own row. And what you author is what gets judged: **the loaders no longer quietly discard a
  jet value they disagree with.** A zero or negative multiplier override, a footprint with no
  extent, and a zero drive number all survive save → reload exactly as written, and the SOLVE is
  what refuses them, in a warning you can read — where before, dropping the override silently
  promoted the array back onto the correlation and handed it a credit nobody asked for, and
  dropping a zero-extent footprint deleted the whole array the panel had only warned about.
  Writing two drive numbers is still the spec error it always was, and now a zero counts as one of
  them. The printed claim stays a threshold check with a jet-informed ceiling, not a burnout
  prediction. Correlation of record: Devahdhanush & Mudawar, *Int. J. Heat Mass Transfer* 169
  (2021) 120857, Eq. (9) (MAE 16.7 %); full provenance, the byte-freeze matrix and the
  solve-for-band re-measure are in
  [`validation/reports/jet-chf-tier1-5dda2d6.txt`](../validation/reports/jet-chf-tier1-5dda2d6.txt).
  No engine-version bump is owed: the feature is opt-in and moves nothing a saved design could
  already express.

- **CHF-limited solve-for-power answers arrive in roughly two-thirds the solves; the reported
  allowable power lands conservatively within the pool model's own CHF-margin resolution
  (native-0.3.0 / coupled-0.9.0, BOTH builds — web and native).** A solve-for search whose
  binding constraint is pool burnout (bindingConstraint "chf") now stops once the bracket's
  peak-flux-to-CHF ratio is resolved to 0.5 % — the finest distinction the flooded pool closure
  actually resolves — instead of grinding the power bracket to a 1e-4-relative width against the
  closure's own noise. A design saved before this change can report a slightly SMALLER allowable
  power — the 0.5 % band bounds the CHF *ratio*; the power movement scales as band divided by the
  rig's ratio-vs-power slope (measured ≈ 1.09–1.13 on the committed rigs, so ~0.45 % in power
  there; e.g. the r1150 reference case moves 367.04 → 365.63 W, its landing at 99.56 % of Zuber
  CHF) — and a smaller `solves` count (17 → 11 on that case). The landing is
  always on the feasible side: the returned solve's CHF ratio sits strictly below 100 %.
  Junction-bound, loop-bound, film-boiling, non-pool solve-for, and every forward run are
  byte-unchanged. Wall clock on the committed CHF rigs: −35 % (plate synthetic), −38 %
  (r1150), −7 % (coupled CHF, cycle-solve dominated).

- **Solve-for-power answers arrive with fewer solves; reported numbers move within the model's
  own resolution (R1, coupled-0.8.1 / native-0.2.0).** The From-cycle (coupled) solve-for no
  longer re-runs its final verification solve — the returned result IS the probe that
  established feasibility (byte-identical by construction since the coupled-0.7.2 remediation) —
  and its bracket starts from the already-certified loop-ceiling probe instead of re-probing it,
  probing the turndown floor only when the authored power is infeasible. A design saved before
  this change can report a slightly different allowable power (observed ~1e-5 relative on the
  reference rigs — inside the pool closure's 0.05 K resolution) and a smaller `solves` count
  (which now counts solves actually run). Flooded plate-local solve-for (manual pool) with a
  junction-bound limit converges in roughly half the probes via value-informed probing plus a
  resolution exit at the pool closure's own 0.05 K wall tolerance; its answer lands feasible-side
  within that band — **native desktop only**: the browser build's plate-local controller keeps its
  pure midpoint search (the coupled From-cycle improvements apply to both builds). CHF-bound
  searches, non-pool solve-for, forward runs, and every plain solve are unchanged. Wall clock on
  the 0.5 mm coupled solve-for recipe: −20 %.

- **SLHX approximation wording follows the RP-948 evidence state.** The native
  `CAPTUBE_HX_APPROX` message now says that RP-948 recalibration is pending held-out
  qualification, rather than saying measured data is unavailable. The shipped UA′ remains
  1.5 W/(K m); this change does not alter cycle results.

## 0.8.0 — 2026-07-28 (`fbbb33f`)

- **Cap-tube suction-line HX effectiveness model is live (native-only, E10, D-E10-6).** Designs
  saved with a cap-tube heat-exchange length (`lengthHX > 0`) under builds that carried the inert
  `CAPTUBE_HX_UNMODELED` badge WILL produce different numbers now that the ε-NTU model is live —
  this is exactly what that badge said would happen ("recorded but not yet modeled"). Designs
  without `lengthHX` (absent) stay byte-identical; no engine-version bump is owed for this change.
  Results with the model active carry the `CAPTUBE_HX_APPROX` (Info) badge in place of the retired
  `CAPTUBE_HX_UNMODELED`, and surface `qSuctionHX` plus both superheat readings (compressor-inlet
  and evaporator-outlet) so the two move in the directions the model predicts. A new
  `SUCTION_WET_VAPOR` (Warning) badge can appear when reverse transfer cools the compressor inlet
  below the dew line (pathological subcool-exceeds-lift configurations, E10γ). See
  [`docs/PLAN-E10-kickoff.md`](PLAN-E10-kickoff.md) (D-E10-6) and
  [`docs/design/e10-slhx-status.md`](design/e10-slhx-status.md) for the full record.


