# 1D · Guides and feedback forms

Ship a SolidWorks export guide, a getting-started guide and two GitHub issue forms, and open them from a new native Help menu. A thermal engineer can then reach a solved liquid cold plate without a developer, export geometry the importer reads correctly, and log each fallback to SolidWorks or ANSYS.

**Size:** M, 3.75 to 5.25 engineer-days. **Depends on:** 1A, 1B, 1C.

Basis for the estimate: The text is drafted here and the code is one table, one Win32 call, one JSON read, one pure release-line function and about 45 lines in window_app.cpp. The rest is four test edits, one release-lane run and a second guide pass after 1A and 1B. Version wiring moved to 1C; the Copy button moved in; the net is unchanged.

## What the user gets

- Help in the native menu bar lists Getting started guide, Exporting from SolidWorks, Report a usability problem…, I went back to SolidWorks or ANSYS…, then About / Credits.
- In a release folder, the two guide items open the local docs copy that matches that release. In a build tree they open the GitHub page.
- If nothing opens, an 'Open link' window shows the address with a Copy link button.
- About / Credits shows a Release line: 1C's build_info::releaseLine() string 'Cryo Studio \<version> (\<commit>)', the same one 1C stamps into exports, plus the RELEASE.json name when present. A 'Copy release line' button copies it, and both forms ask for it.
- Following docs/user/getting-started.md, a new user solves the Waterblock plate and reads Mixed exit T of about 29.2 °C.
- GitHub's New issue page offers a Usability report form and a Went back to SolidWorks or ANSYS form.

## How it works today

| Behaviour | Code |
| --- | --- |
| The Help menu holds only About / Credits. No native code opens a URL or file. win32_dialog wraps only COM file dialogs, initialising COM per call. shell32 is already linked. | [window_app.cpp:1681](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1681), [window_app.cpp:1682](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1682), [win32_dialog.cpp:38](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/win32_dialog.cpp#L38), [win32_dialog.hpp:31](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/win32_dialog.hpp#L31), [CMakeLists.txt:132](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/CMakeLists.txt#L132) |
| The exe cannot show its version: the About text has no version line. release.ps1 writes RELEASE.json (name, version, sha) beside the exe and publishes as a 'private repo release'. | [window_app.cpp:1777](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1777), [release.ps1:165](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/scripts/native/release.ps1#L165), [release.ps1:175](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/scripts/native/release.ps1#L175), [release.ps1:196](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/scripts/native/release.ps1#L196) |
| No version reaches cryostudio at build time. CRYO_GIT_SHA is computed after add_subdirectory(apps/cryostudio) and is compiled only into cryoparity. No CRYO_APP_VERSION exists. release.ps1 defaults Version to 0.1.0 and passes no version to cmake. | [CMakeLists.txt:194](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/CMakeLists.txt#L194), [CMakeLists.txt:202](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/CMakeLists.txt#L202), [CMakeLists.txt:48](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryoparity/CMakeLists.txt#L48), [release.ps1:46](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/scripts/native/release.ps1#L46), [release.ps1:116](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/scripts/native/release.ps1#L116), [release.ps1:130](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/scripts/native/release.ps1#L130) |
| The main menu bar today is File (Open design..., Save design...), Edit (Undo plate edit, Redo plate edit), Simulate (Transient load…), View, then Help. | [window_app.cpp:1647](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1647), [window_app.cpp:1652](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1652), [window_app.cpp:1657](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1657), [window_app.cpp:1667](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1667), [top_bar.cpp:175](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/top_bar.cpp#L175) |
| No user documentation exists; READMEs cover building and flags. .github holds only workflows/ci.yml, which is manual-dispatch only. No ISSUE_TEMPLATE folder exists. OPS-04 and NUX-05 confirmed. | [README.md:82](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/README.md#L82), [README.md:37](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/README.md#L37), [ci.yml:10](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/.github/workflows/ci.yml#L10) |
| The window needs a Vulkan loader and device, or it prints 'fatal:' and exits 1. The exe is a console app. The live window keeps solves on the CPU. RELEASE.json notes still say 'Vulkan optional'. | [gpu_window.cpp:49](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/gpu_window.cpp#L49), [gpu_window.cpp:162](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/gpu_window.cpp#L162), [window_app.cpp:1819](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1819), [CMakeLists.txt:5](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/CMakeLists.txt#L5), [CMakeLists.txt:782](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/CMakeLists.txt#L782), [release.ps1:173](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/scripts/native/release.ps1#L173) |
| The parser tries binary by file size first, else ASCII starting 'solid'. ASCII reads only vertex tokens, so solid names are lost. Units stay as authored; degenerate triangles are dropped. | [stl.cpp:269](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/stl.cpp#L269), [stl.cpp:286](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/stl.cpp#L286), [stl.cpp:190](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/stl.cpp#L190), [stl.cpp:297](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/stl.cpp#L297), [stl.cpp:181](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/stl.cpp#L181) |
| The GUI STL units combo defaults to mm (factor 0.001). importStlIntoApp, behind the headless flags, always scales by 1e-3. A Bounding box readout appears after import; nothing checks plausibility (GEO-11). | [plate_lab_view_model.hpp:97](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/plate_lab_view_model.hpp#L97), [plate_panel_model.cpp:93](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/plate_panel_model.cpp#L93), [geometry_panel.cpp:60](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/geometry_panel.cpp#L60), [plate_import.cpp:44](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/plate_import.cpp#L44), [geometry_panel.cpp:294](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/geometry_panel.cpp#L294) |
| One import reads one file, split into bodies by shared welded vertices and named 'Body N'. Visible bodies merge into the solved mesh. Limits are 2,000,000 triangles and 512 MiB. PRC-10's 'component export' means one assembly file, not one file per body. | [stl.hpp:61](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/include/cryo/plate/stl.hpp#L61), [app_state.cpp:996](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L996), [app_state.cpp:1857](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1857), [app_state.cpp:1048](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1048), [project_geometry.hpp:4](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/include/cryo/project_geometry.hpp#L4), [project_geometry.hpp:5](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/include/cryo/project_geometry.hpp#L5) |
| A fresh import sets the load face to -y, an X-axis turn mapping (x,y,z) to (x,-z,y). Heat-source x/y are measured from the mesh bounding-box minimum. | [geometry_panel.cpp:78](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/geometry_panel.cpp#L78), [plate_import.cpp:80](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/plate_import.cpp#L80), [app_state.cpp:980](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L980), [stl.cpp:352](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/stl.cpp#L352), [types.hpp:882](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/core/include/cryo/types.hpp#L882) |
| Adaptive refuses open edges; Uniform only warns. The port-region seal of an open channel end is shown only for the Uniform labeller. The Waterblock channel is sealed internally, with ports over its ends. | [adaptive_geometry.cpp:408](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/adaptive_geometry.cpp#L408), [voxelize.cpp:427](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/voxelize.cpp#L427), [label.cpp:60](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/plate/src/channels/label.cpp#L60), [app_state.cpp:1426](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1426), [app_state.cpp:1430](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1430) |
| Waterblock: copper, 200 W 12x10 mm die, water 300 K, 0.02 kg/s, 2 bar, channels enabled with fluid reset to 'Water (R718)', Adaptive 0.5 mm. Qualification measured 41.1 s with the spatial target unmet. 'Run plate sim' ends the Plate sim card; Results sits right, under the load map. | [app_state.cpp:1416](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1416), [app_state.cpp:1424](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1424), [app_state.cpp:1716](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1716), [plate_panel_model.cpp:393](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/plate_panel_model.cpp#L393), [app_state.cpp:1073](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/libs/app/src/app_state.cpp#L1073), [e16-transient-coupled-qualification.md:275](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/docs/design/e16-transient-coupled-qualification.md#L275), [controls_panel.cpp:1183](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/controls_panel.cpp#L1183), [window_app.cpp:1514](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/window_app.cpp#L1514), [results_panel.cpp:86](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/195252ed0112a1ef16621591ae51c4fb975f2342/native/apps/cryostudio/ui/platelab/results_panel.cpp#L86) |

## Design

### Deliverables and conventions

Add docs/user/getting-started.md and docs/user/solidworks-export.md. In both, bold marks a native UI label quoted whole; composed labels such as "Total ΔP" go in quotes. Italics mark SolidWorks or Windows text. Mathematics is LaTeX in a code span (CLAUDE.md:213). The guides quote only the energy-balance hand check, which 2D (the pressure-drop and laminar heat-transfer correction) does not change. The SolidWorks guide recommends the simplest export: the plate body alone, closed internal channels ending in solid walls as in the Waterblock preset, and dies entered as heat sources. Add three files under .github/ISSUE_TEMPLATE/: two forms and config.yml. Each form requires only five or six fields.

### Help menu

Add a pure table, ui/help_links.{hpp,cpp}, in the view_registry style (ui/view_registry.cpp:8). HelpLink is {label, localFile, url}. kRepoUrl is https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio (docs/PLAN-v2.md:671). Guide entries carry localFile 'getting-started.md' or 'solidworks-export.md' and a blob/main URL. Form entries carry issues/new?template=\<file>.yml and no local file. A pure resolveHelpTarget(link, exeDir, exists) returns the local path when \<exeDir>/docs/\<localFile> exists, else the URL. Decision: local first. The zip copy matches the user's release, works offline and needs no GitHub account; build-tree runs fall through to GitHub. At window_app.cpp:1681 the menu loops over helpLinks(), adds a separator, then keeps About / Credits. A click touches no AppState field, so it creates no undo entry and no dirty flag (relevant to 1A and 1B). Menu bar rule, owned by 1A: File is New, Open, Open Recent, Save, Save As, Export, Exit; Edit holds 1B's labelled Undo and Redo; Simulate is Transient load then 2E's Sweep; Help is guides, forms, then About (1D). Menu changes merge in the order 1A, 1B, 1C's Export submenu, then 1D. A label that docs/user quotes changes only with a docs update.

### Opener and release line

Add openExternal(const std::string&) -> bool and executableDirectory() to win32_dialog.{hpp,cpp}. On Windows, mirror runDialog: CoInitializeEx(APARTMENTTHREADED | DISABLE_OLE1DDE), ShellExecuteW "open", CoUninitialize only if this call initialised COM. Success is a return above 32. executableDirectory() reuses the GetModuleFileName idiom of vk/context.cpp:200. On POSIX openExternal returns false, so the fallback window appears. The header calls the app Windows-only (win32_dialog.hpp:5), so a non-blocking xdg-open is not worth its cost. Version identity rule, owned by 1C: 1C defines CRYO_APP_VERSION and CRYO_GIT_SHA before add_subdirectory(apps/cryostudio), and release.ps1 is the only setter. 1C's build_info::releaseLine() returns 'Cryo Studio \<version> (\<commit 12>)'. About, exports and issue forms all show that one string. 1D defines no version macro, never reads the version macros itself, and reads no version from RELEASE.json. help_links.cpp exports releaseName(exeDir), which reads 'name' from RELEASE.json beside the exe and tolerates a UTF-8 BOM. It also exports a pure aboutReleaseLine(identity, name), returning 'Release: \<identity>' plus ' (\<name>)' when name is present. The distinct name avoids a second function called releaseLine beside 1C's. window_app.cpp passes build_info::releaseLine() as the identity, unchanged. The About line therefore reads 'Release: Cryo Studio \<version> (\<commit 12>) (\<name>)'. ShellState caches the line at startup. The About window prints it first, with a 'Copy release line' button using ImGui::SetClipboardText, because ImGui text is not selectable. A build-tree exe thus shows 1C's 'dev' default and its commit, as its exports do.

### Failure handling

If a local guide fails to open (for example no .md association), try its URL. If that fails too, set ShellState::helpFallback to the address. Next to the About window (window_app.cpp:1773), draw an 'Open link' window with the address as selectable text and a 'Copy link' button using ImGui::SetClipboardText. Only constant table entries and exe-relative paths reach ShellExecuteW, never user text.

### Drift guards and sequencing

Labels are pinned by tests, not review. A native ctest, cryostudio::help_docs, extracts every bold span from docs/user/\*.md. Each span must equal a whole decoded string literal under native/apps/cryostudio or native/libs/\*/src. The check lives in the native gate, so a native-only rename fails ctest, not npm test. A vitest checks word limits, links, the README link and form structure. plate_import_test, plate_panel_model_test and e16_defaults_test pin the importer and Waterblock facts. Quoted-label rule, owned by 1D: cryostudio::help_docs fails when a bold label in docs/user no longer matches a source literal. A spec that renames a quoted label (1A, 1B, 2A, 2B, 2C, 2D or 2F) updates docs/user in the same commit. The code and forms land first. The guides land after 1A and 1B, which change 'Save design...' and 'Undo plate edit' (window_app.cpp:1652, :1657). The guide drafts already follow 1A's agreed File label 'Save' and avoid quoting 1B's undo label. Process ledger rule, owned by 1A: the quoted-label rule enters CLAUDE.md as one sentence inside 1A's single combined rule block, mirrored byte for byte in AGENTS.md in the same commit (CLAUDE.md:12). 1D does not edit CLAUDE.md or AGENTS.md on its own. Its RELEASE-NOTES entry follows 1A's ledger format.

### Web app

No change. Nothing enters the design file, and the guides describe the native app only. A web Help link (WUX-09) is out of scope.

## Formulas

- **Coolant temperature rise (guide hand check and e16_defaults assertion).** `dT = Q / (mdot * cp); Q = 200 W, mdot = 0.020 kg/s, cp(water, 300 K) = 4180.6 J/(kg K)`
    - Valid range: Single-phase liquid, all source heat leaving in the coolant, energy-balance error under 0.1 %, dT under about 10 K so cp is constant
    - Check value: dT = 2.392 K at 20 g/s (Mixed exit T 302.04 K = 29.19 °C); 1.196 K at 40 g/s
    - Source: Steady-flow energy balance; cp from Wagner and Pruss (2002), The IAPWS Formulation 1995 for the Thermodynamic Properties of Ordinary Water Substance, J. Phys. Chem. Ref. Data 31(2)

## Design file

- **Change:** none
- **Versioning:** No design-file key is added or read. v5 and older files are unaffected. RELEASE.json is read-only metadata beside the exe, not part of the design file.
- **Web app:** None. The web app reads and writes the same files and gains no behaviour.

## Changes by file

| File | Kind | Change |
| --- | --- | --- |
| `docs/user/getting-started.md` | add | Getting-started guide (artifact). |
| `docs/user/solidworks-export.md` | add | SolidWorks STL export guide (artifact). |
| `.github/ISSUE_TEMPLATE/usability-report.yml` | add | Usability report form (artifact). |
| `.github/ISSUE_TEMPLATE/went-back-to-solidworks-ansys.yml` | add | Went-back form (artifact). |
| `.github/ISSUE_TEMPLATE/config.yml` | add | Keeps blank issues; contact link to the guide (artifact). |
| `native/apps/cryostudio/ui/help_links.hpp` | add | HelpLink, helpLinks(), kRepoUrl, resolveHelpTarget(), releaseName(), aboutReleaseLine(). |
| `native/apps/cryostudio/ui/help_links.cpp` | add | Constant four-entry table, target resolution, RELEASE.json read (nlohmann, BOM-tolerant) and the pure aboutReleaseLine(identity, name). |
| `native/apps/cryostudio/win32_dialog.hpp` | modify | Declare openExternal and executableDirectory. |
| `native/apps/cryostudio/win32_dialog.cpp` | modify | COM-wrapped ShellExecuteW and GetModuleFileNameW on Windows; POSIX returns false and empty. |
| `native/apps/cryostudio/window_app.cpp` | modify | Help items at :1681, merged after 1A's File, 1B's Edit and 1C's Export changes; ShellState fields helpFallback, exeDir, releaseLine (near :130); in About at :1777, the line aboutReleaseLine(build_info::releaseLine(), releaseName(exeDir)) and a 'Copy release line' button; 'Open link' window near :1773. |
| `native/apps/cryostudio/CMakeLists.txt` | modify | Add ui/help_links.cpp near :93. Register cryostudio::help_docs (cpu;app), compiling help_links.cpp and 1C's build_info.cpp, with ${CMAKE_SOURCE_DIR}/.. as argv[1]. help_docs receives 1C's version definitions the same way cryostudio does, so build_info::releaseLine() compiles there. No version definitions are created here; 1C owns CRYO_APP_VERSION and CRYO_GIT_SHA. |
| `native/apps/cryostudio/tests/help_docs_test.cpp` | add | Help table, target resolution, release name, aboutReleaseLine with the 'Cryo Studio ' prefix, and guide-label checks. |
| `native/apps/cryostudio/tests/plate_import_test.cpp` | modify | SolidWorks-style binary STL cases generated in the test. |
| `native/apps/cryostudio/tests/plate_panel_model_test.cpp` | modify | Pin meshUnitFactor(Inch)==0.0254, meshUnitLabel(Mm) and loadFaceLabel(NegY)=='-y'. |
| `native/apps/cryostudio/tests/e16_defaults_test.cpp` | modify | Waterblock-only duty and exit-temperature assertions inside the existing channel block (:57-67). |
| `src/docs/userGuides.test.ts` | add | Vitest (picked up by vite.config.ts:50): word limits, links, README link, issue-form structure. |
| `README.md` | modify | 'User guides' section before ## Architecture (:27) linking docs/user/. |
| `native/apps/cryostudio/README.md` | modify | Point to docs/user/ under 'Run — interactive window' (:37). |
| `scripts/native/release.ps1` | modify | Before :176, copy (Join-Path $src 'docs\user\\*.md') to \<pkg>\docs. Reword the :173 note: the window needs a Vulkan driver; solves run on CPU. Rebase on 1C's version-setter edit; do not touch the version flow. |
| `docs/RELEASE-NOTES.md` | modify | Unreleased entry (:10) for the Help menu, guides, Release line and forms, in 1A's ledger format. |

## Build steps

1. **Issue forms** (0.25 days). No prerequisite. Commit the three ISSUE_TEMPLATE files and the vitest form checks. The maintainer runs gh label create for usability, went-back and feedback first. Test: both forms appear on the New issue page.
2. **Help menu, opener, About release line** (1-1.25 days). help_links, openExternal, executableDirectory, menu items, fallback window, Release line and 'Copy release line', plus cryostudio::help_docs table, target, releaseName and aboutReleaseLine cases. Needs 1C's build_info::releaseLine() and version wiring, so CRYO_APP_VERSION and CRYO_GIT_SHA reach cryostudio and help_docs. Merges after 1A's File menu, 1B's Edit menu and 1C's Export submenu. Doc targets resolve to URLs until step 3.
3. **Guides and README (after 1A, 1B and step 2 merge)** (0.75-1 days). Commit docs/user/\*.md with labels as 1A and 1B left them; help_docs confirms 'Save' and 'Copy release line'. Add the README links, the help_docs label check and the vitest word and link checks. Hand the one-sentence quoted-label rule to 1A's combined CLAUDE.md and AGENTS.md block. Notify the 1A, 1B, 2A, 2B, 2C, 2D and 2F owners.
4. **Importer and Waterblock pins** (0.75-1 days). No prerequisite. Add plate_import, plate_panel_model and e16_defaults assertions. Run e16_defaults once, record the measured exit temperature in the PR, and tighten the band. Fix the guides if any assertion disagrees.
5. **Packaging and release notes** (0.5-0.75 days). Copy docs/user in release.ps1 after 1C's version-setter edit, reword the RELEASE.json note, add the release-notes entry. Prove it with one full local release lane run (hours of machine time).
6. **New-user run-through** (0.5-1 days). Needs a release cut after 1A, 1B and 1C land. Run the manual GUI script with an engineer new to the app. Fix the guide from their report, then close the phase-1 gate.

## Acceptance tests

1. **Help table, targets, release name and release line** (unit)
    - Where: native/apps/cryostudio/tests/help_docs_test.cpp, ctest cryostudio::help_docs (cpu;app)
    - How: Iterate helpLinks() with the repo root in argv[1]. Call resolveHelpTarget with a stub exists(). Call releaseName on temp dirs holding a BOM-prefixed RELEASE.json, a malformed one and none. Call aboutReleaseLine with build_info::releaseLine() as the identity, with and without a name.
    - Passes when: 4 unique labels; every URL starts with kRepoUrl; each localFile exists under docs/user and each template= file under .github/ISSUE_TEMPLATE. Local path returned only when exists() is true. releaseName yields the 'name' string, then nullopt twice. build_info::releaseLine() starts with 'Cryo Studio ', the prefix 1C's export_stamp test also asserts. aboutReleaseLine returns 'Release: ' plus the identity unchanged, so it starts 'Release: Cryo Studio ', plus ' (\<name>)' only when a name is given.
2. **Guide labels exist in native sources** (docs-check)
    - Where: same test binary, cryostudio::help_docs
    - How: Extract every **span** from docs/user/\*.md. Collect string literals from native/apps/cryostudio/\*\*/\*.{cpp,hpp} and native/libs/\*/src/\*\*/\*.cpp, decoding \xHH escapes.
    - Passes when: Every span equals a whole literal. Changing 'Run plate sim' at controls_panel.cpp:1183 fails the test and names the span.
3. **Guide length, links and README** (docs-check)
    - Where: src/docs/userGuides.test.ts (npm test)
    - How: Replace code spans with one token, strip markdown, count words. Resolve relative links. Read README.md.
    - Passes when: solidworks-export.md under 450 words, getting-started.md under 900. Every relative link resolves. README.md contains docs/user/getting-started.md.
4. **Issue form structure** (docs-check)
    - Where: src/docs/userGuides.test.ts
    - How: Line-based parse, no YAML dependency. Files containing 'body:' are forms; config.yml is checked separately.
    - Passes when: Each form has name, description and body, unique ids, and app and version with required: true. Each version description names the About 'Release' line. config.yml has blank_issues_enabled and a contact URL starting with kRepoUrl.
5. **SolidWorks-style STL import** (unit)
    - Where: native/apps/cryostudio/tests/plate_import_test.cpp, ctest cryostudio::plate_import
    - How: Write a temp binary STL whose 80-byte header starts with 'solid', holding two disjoint mm boxes (60x20x8 and 12x10x1). Call importStlIntoApp. Repeat with the boxes sharing one corner vertex.
    - Passes when: Case 1: true, 2 bodies named 'Body 1' and 'Body 2', loadFace NegY, merged extents equal (dx, dz, dy) of the authored union /1000 within relative 1e-6. Case 2: exactly 1 body.
6. **GUI unit and face labels** (unit)
    - Where: native/apps/cryostudio/tests/plate_panel_model_test.cpp, ctest cryostudio::plate_panel_model
    - How: Call meshUnitFactor, meshUnitLabel and loadFaceLabel.
    - Passes when: Inch gives 0.0254, Mm gives 0.001 with label 'mm (typical CAD export)', NegY gives '-y'.
7. **Waterblock hand check** (headless)
    - Where: native/apps/cryostudio/tests/e16_defaults_test.cpp, ctest cryostudio::e16_defaults (cpu;app;adaptive;coolprop)
    - How: Inside id=='waterblock', after the existing channel checks, read channels->duty, channels->mixedExitTemperature and totalPower.
    - Passes when: mixedExitTemperature.has_value(); |duty - 200| <= 0.4 W; totalPower == 200 W; exit minus 300 K in [2.33, 2.45] K, tightened in step 4 to the measured value plus or minus 0.02 K.
8. **Window build smoke** (headless)
    - Where: existing ctest gpu::window_lifecycle (app;gpu, local only)
    - How: Run unchanged. It never opens Help, so it only proves the new code compiles, starts and closes.
    - Passes when: Exit code 0.
9. **New user solves a plate from the guide** (manual-gui)
    - Where: Unzipped release package on an engineer's PC
    - How: An engineer new to Cryo Studio opens Help > Getting started guide and follows section 2 only, with a 10-minute timer. Then Help > Report a usability problem… to file what confused them. The tester then exports one table through 1C's Export menu.
    - Passes when: The guide opens from the package docs folder. Within 10 minutes Results shows Convergence 'converged', Energy balance under 1 % and Mixed exit T 29.0 to 29.4 °C; at 40 g/s it reads 28.0 to 28.2 °C. The filed issue's Version holds the pasted About line, starting 'Release: Cryo Studio '. It carries the package's RELEASE.json name and the same version and commit as the export stamp.

## Edge cases

- An inch export imported with the mm default comes in 25.4 times too small; only Bounding box shows it.
- Single-file assembly export turned off writes one file per part; only one can be imported.
- A die exported with the plate and left ticked lowers the base plane and joins the solve.
- A die corner that coincides with a plate corner welds into the plate body; Adaptive may then refuse the shared vertex (adaptive_geometry.cpp:417).
- A binary STL with trailing bytes fails the size test and reports 'the file contains no triangles' (geometry_panel.cpp:59).
- No Vulkan driver: the console prints 'fatal:' and closes at once on double-click; the guide says to run from Command Prompt.
- Build-tree exe has no docs folder beside it: guide items open GitHub.
- Build-tree exe has no RELEASE.json: the Release line shows 1C's 'dev' default and the short commit with no name, matching its export stamps.
- A release older than this spec has no Release line: both forms tell the user to copy the RELEASE.json name instead.
- No .md association: ShellExecuteW fails, the URL is tried, then the Open link window appears.
- RELEASE.json written by Windows PowerShell 5.1 Out-File carries a UTF-8 BOM.
- A user without GitHub access can read the local guides but cannot file a form.

## Risks

| Risk | Mitigation |
| --- | --- |
| 1A, 1B, 2A, 2B, 2C, 2D and 2F rename labels the guides quote. | Guides land after 1A and 1B. cryostudio::help_docs then fails any later rename until docs/user is updated in the same commit. |
| 2D changes pressure drop and heat transfer, staling guide numbers. | The guide quotes only the energy balance, which e16_defaults pins. |
| 1C changes its identity string format after About ships, so About and exports disagree. | aboutReleaseLine passes build_info::releaseLine() through unchanged. help_docs and 1C's export_stamp test both assert the 'Cryo Studio ' prefix. The manual run-through compares the About line with an export stamp. |
| GitHub enforces required form fields only on public repositories (recalled, not fetched); release.ps1:196 calls the repo private. | Pass conditions check presence, not enforcement. The triage owner closes reports missing the version. |
| Labels named in the forms do not exist, so reports arrive unlabelled. | Step 1 creates them before merge. |
| Engineers attach customer geometry to issues. | Both forms warn against it; policy is an open question. |

## Out of scope

- Installer, code signing and update check (OPS-04 fix).
- STEP or other CAD import (GEO-01, PRC-10 next step).
- A unit plausibility warning or --stl-unit flag (GEO-11 fix).
- A web Help link or web guide (WUX-09).
- Reference manual and Builder, Workshop and Transient guides (OPS-03 beyond these two).
- Renaming 'Refrigerant channels' for water (NUX-09) and a context-aware Run (NUX-08).
- Full text of the second worked example; only an outline ships.
- A liquid cold-plate starting mode and more templates (CPJ-04, CPJ-10; spec 2A).
- Defining or setting the app version: 1C owns CRYO_APP_VERSION, CRYO_GIT_SHA wiring, build_info::releaseLine() and release.ps1 as the only setter.
- The CLAUDE.md and AGENTS.md rule block itself: 1A writes the combined block; 1D supplies one sentence.

## Open questions

1. Is the GitHub repository public (CLAUDE.md:70) or private (release.ps1:196), and do all engineers get accounts? If not, which tracker takes reports? Recommended: settle this before 1D step 1, because the forms are useless to engineers without accounts.
2. Should the GitHub fallback for guide links target main or the release tag? A tag needs the release name, which releaseName now provides.
3. Who triages the two forms, how often, and should the monthly observed session (PRC-02) file under the same labels? Recommended: name one triage owner and hold a weekly review.
4. May issue attachments contain customer or proprietary geometry? Recommended: forbid it in the forms and route geometry through an internal share.

## Shared with other specs

- window_app.cpp main menu bar (:1647-1686): 1A File, 1B Edit, 1C Export, 2E Sweep; merge order 1A, 1B, 1C, then 1D's Help
- ShellState in window_app.cpp (:117) and the About window (:1773)
- Version identity: 1C's build_info::releaseLine() ('Cryo Studio \<version> (\<commit 12>)'), built from CRYO_APP_VERSION and CRYO_GIT_SHA, shown unchanged in About via 1D's aboutReleaseLine and requested by both forms; help_docs and 1C's export_stamp test both assert the 'Cryo Studio ' prefix
- win32_dialog.{hpp,cpp}: 1A Save As and 1C export dialogs
- native/apps/cryostudio/CMakeLists.txt sources and test list; native/CMakeLists.txt version block (1C)
- README.md and docs/RELEASE-NOTES.md (1A ledger format)
- CLAUDE.md and AGENTS.md: 1A's single combined rule block carries 1D's quoted-label sentence
- tests/e16_defaults_test.cpp (2A templates, 2D physics) and tests/plate_import_test.cpp (2B, 2C)
- Quoted labels: Geometry card (2A, 2C), Refrigerant channels card and Auto-propose ports (2B, 2F), Mixed exit T and Total ΔP (2D), File Save (1A), Edit menu (1B)
- docs/user/ as the home for other specs' user docs
- Issue labels usability, went-back, feedback (2E may cite them)
- scripts/native/release.ps1 packaging (1C edits the version flow in the same file)

## Not verified

These points could not be confirmed without building or running the app.

- No guide step was run in the GUI. Displayed formats are unconfirmed: plateNumberField decimals may show '20.00' g/s, '26.9' °C and '0.500000' mm.
- Whether Enter commits Mass flow ṁ, and whether one Ctrl+Z restores 20 g/s after 1B's undo work.
- Mixed exit T near 29.2 °C and Plate duty near 200 W come from an energy balance, not a run. Whether Resolution check reads target met (the qualification table says the spatial target was unmet).
- SolidWorks option names and defaults by version; whether its binary headers start with 'solid'; whether touching parts share exact vertices.
- Whether Adaptive accepts a channel open at the plate edge under a port region; the guide avoids this case.
- Launch on managed PCs: SmartScreen and Unblock behaviour, Vulkan on integrated GPUs, console behaviour.
- ShellExecuteW on a .md with no association; issue-form rendering, required-field enforcement on a private repo and missing labels (no network here).
- Whether the second-example outline converges with Use sample plate and From cycle, and whether Link to Plate Lab is offered on that demo's cold plate.
- nlohmann BOM handling of RELEASE.json; the help_docs test pins it.
- 1C's final macro names, the build_info header location and the identity string beyond its 'Cryo Studio ' prefix, and 1A's final File label 'Save'. These specs are not merged; no build_info or releaseLine exists in native/ today. help_docs and the manual run-through pin them.

## Draft files

These files are written out in full, ready to commit after review.

- `docs/user/solidworks-export.md`: One-page SolidWorks STL export guide matched to the native importer (about 440 words). The full text is in the tab "Draft · SolidWorks export".
- `docs/user/getting-started.md`: Getting-started guide: obtain and launch, worked Waterblock cold-plate example, outline of a cycle-plus-plate example (about 865 words). The full text is in the tab "Draft · Getting started".
- `.github/ISSUE_TEMPLATE/usability-report.yml`: GitHub issue form for usability reports; five required fields. The text follows below.
- `.github/ISSUE_TEMPLATE/went-back-to-solidworks-ansys.yml`: GitHub issue form for 'I had to go back to SolidWorks or ANSYS because...' reports; six required fields. The text follows below.
- `.github/ISSUE_TEMPLATE/config.yml`: Issue chooser configuration: keeps blank issues for maintainers and links the guide. The text follows below.

### .github/ISSUE_TEMPLATE/usability-report.yml

```yaml
name: Usability report
description: Something in Cryo Studio was slow, confusing or stopped you finishing a task.
title: "[Usability] "
labels: ["usability", "feedback"]
body:
  - type: markdown
    attributes:
      value: |
        Short reports are fine. One problem per report.
        Do not attach customer-confidential geometry.
  - type: dropdown
    id: app
    attributes:
      label: Which app?
      options:
        - Native desktop app (cryostudio.exe)
        - Web app (browser)
        - Both
    validations:
      required: true
  - type: input
    id: version
    attributes:
      label: Version
      description: In Help > About / Credits, click "Copy release line" and paste the line starting "Release:". Older builds without that line - copy the "name" value from RELEASE.json next to cryostudio.exe. For the web app, give the date you used it.
    validations:
      required: true
  - type: textarea
    id: task
    attributes:
      label: What were you trying to do?
      placeholder: Size a cold plate for a 350 W die with water at 1 L/min and 25 °C inlet.
    validations:
      required: true
  - type: textarea
    id: what-happened
    attributes:
      label: What happened?
      description: What went wrong or confused you. Include any warning or error text exactly as shown.
    validations:
      required: true
  - type: dropdown
    id: time-lost
    attributes:
      label: Time lost
      options:
        - Under 5 minutes
        - 5 to 30 minutes
        - 30 minutes to 2 hours
        - Half a day
        - More than a day
    validations:
      required: true
  - type: dropdown
    id: area
    attributes:
      label: Where in the app?
      multiple: true
      options:
        - Install or launch
        - Builder
        - Workshop
        - Plate Lab - geometry and STL import
        - Plate Lab - heat sources
        - Plate Lab - coolant, channels and ports
        - Plate Lab - running a solve
        - Plate Lab - reading results
        - Results
        - Transient load
        - Saving, loading or exporting
        - Documentation
        - Other
  - type: textarea
    id: steps
    attributes:
      label: Steps, if you remember them
      description: Menu paths and button labels help.
  - type: textarea
    id: expected
    attributes:
      label: What did you expect?
  - type: dropdown
    id: outcome
    attributes:
      label: How did it end?
      options:
        - Finished the task in Cryo Studio
        - Finished with a workaround
        - Gave up on the task
        - Moved the task to another tool
  - type: textarea
    id: files
    attributes:
      label: Files and screenshots
      description: Drag in the design file (.cryostudio.json), STL or screenshots if you may share them.
  - type: checkboxes
    id: guide
    attributes:
      label: Guide
      options:
        - label: I was following docs/user/getting-started.md or docs/user/solidworks-export.md
```

### .github/ISSUE_TEMPLATE/went-back-to-solidworks-ansys.yml

```yaml
name: Went back to SolidWorks or ANSYS
description: You had to finish a job in SolidWorks, ANSYS or another tool that Cryo Studio should cover.
title: "[Went back] "
labels: ["went-back", "feedback"]
body:
  - type: markdown
    attributes:
      value: |
        File one report each time it happens, even for the same reason as last time.
        The count sets priorities. Do not attach customer-confidential geometry.
  - type: dropdown
    id: tool
    attributes:
      label: Which tool did you go back to?
      multiple: true
      options:
        - SolidWorks (CAD)
        - SolidWorks Flow Simulation
        - ANSYS Fluent
        - ANSYS Icepak
        - ANSYS Mechanical (thermal)
        - Spreadsheet or hand calculation
        - Other
    validations:
      required: true
  - type: dropdown
    id: app
    attributes:
      label: Which Cryo Studio app were you using?
      options:
        - Native desktop app (cryostudio.exe)
        - Web app (browser)
        - Both
    validations:
      required: true
  - type: input
    id: version
    attributes:
      label: Version
      description: In Help > About / Credits, click "Copy release line" and paste the line starting "Release:". Older builds without that line - copy the "name" value from RELEASE.json next to cryostudio.exe.
    validations:
      required: true
  - type: dropdown
    id: reason
    attributes:
      label: Main reason
      multiple: true
      options:
        - A feature was missing
        - I did not trust the result
        - The result disagreed with test data or the other tool
        - Too slow, or the model was too large
        - Geometry import or export
        - Could not find how to do it
        - Crash or lost work
        - Needed an export, image or report
        - Other
    validations:
      required: true
  - type: textarea
    id: because
    attributes:
      label: I had to go back because...
    validations:
      required: true
  - type: dropdown
    id: time-other
    attributes:
      label: Time spent in the other tool
      options:
        - Under 1 hour
        - 1 to 4 hours
        - About a day
        - More than a day
    validations:
      required: true
  - type: dropdown
    id: job
    attributes:
      label: Kind of job
      options:
        - Liquid cold plate
        - Refrigeration or HVAC cycle
        - Cycle plus cold plate
        - Transient (power pulse, start-up)
        - Geometry change or CAD round-trip
        - Report or export for a customer
        - Other
  - type: textarea
    id: task
    attributes:
      label: What job were you doing?
      placeholder: Pressure drop and junction temperature for a 4-pass serpentine plate, 2 L/min 30 % propylene glycol.
  - type: textarea
    id: numbers
    attributes:
      label: Numbers, if results differed
      description: Give both values with SI units, for example T max 71.3 °C in Cryo Studio vs 66.0 °C in Icepak, and the cell size of each.
  - type: textarea
    id: needed
    attributes:
      label: What would have let you stay in Cryo Studio?
  - type: textarea
    id: files
    attributes:
      label: Files and screenshots
      description: Drag in the design file or screenshots if you may share them.
```

### .github/ISSUE_TEMPLATE/config.yml

```yaml
blank_issues_enabled: true
contact_links:
  - name: Getting started guide
    url: https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/blob/main/docs/user/getting-started.md
    about: Read this first if you are new to Cryo Studio.
```
