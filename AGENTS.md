# AGENTS.md

This file provides guidance to coding agents working in this repository.

Cryo Studio: a refrigeration-system builder + steady-state cycle and transient thermal simulator
(vapor-compression cycles via CoolProp, plus a voxel/FDM cold-plate solver for CAD-imported
evaporators). Two
implementations ship from this repo: the web app (Vite + React 19 + TS, `src/`) and a native
C++20/Vulkan/ImGui app (`native/`). Architecture docs: `ARCHITECTURE.md` (v1 engine),
`docs/ARCHITECTURE-v2.md` (workshop/line-loss, cross-cutting rules).

`AGENTS.md` and `CLAUDE.md` are byte-identical below the header line; edits must update both.

## Commands

Web (repo root; **never run `npm install`** — dependencies are preinstalled):

```
npm test                      # vitest run (all)
npx vitest run src/engine/plate/contact.test.ts   # single file (any vitest filter works)
npx tsc -b                    # typecheck
npm run lint                  # oxlint
npm run goldens:check         # byte-compare all golden fixtures (see Validation below)
npm run goldens:gen           # regenerate goldens (refuses to overwrite without an engine-version bump)
npm run gates:web             # web CORRECTNESS battery in gate order (typecheck→lint→test→goldens); ~15 min
```

A fresh clone has no `node_modules` (dependencies are preinstalled on the Windows box, and `npm
install` stays forbidden everywhere). On a fresh clone, including the Linux build machine, run
`npm ci`: it installs exactly what `package-lock.json` pins and does not change it.
`goldens:check` reads each expected file's minting environment (`platform`, `nodeMajor`) back
from the file. It compares bytes in the environment that minted the file and applies the case's
`toleranceGates` anywhere else; the 48 expected files were minted on linux/node22.

`npm test` alone does not typecheck (vitest transpiles without checking), which is how a type error
confined to a test file sat red on `main` — `pretest` now runs `tsc -b` for exactly that reason. Run
`gates:web` before closing a gate. It is the CORRECTNESS half only: `check:licenses`, `build`,
`check:bundle` and `bench:validate` run CI-side (`.github/workflows/ci.yml`).

Native on Windows (PowerShell; the compiler there is w64devkit GCC — **PATH must include the
toolchain bin in a shell whose children inherit it**, or g++ dies with `cannot execute 'as'`):

```powershell
$env:PATH = "D:\cryo-toolchain\w64devkit\bin;" + $env:PATH
$env:CRYO_TOOLCHAIN_ROOT = "D:\cryo-toolchain"
cd native
cmake --preset dev-w64devkit-full          # the app-dev preset (CoolProp ON); dev-w64devkit = lighter
ninja -C build\dev-w64devkit-full
ctest --test-dir build\dev-w64devkit-full --output-on-failure
ctest --test-dir build\dev-w64devkit-full -R "plate::system"   # single test; labels: -L cpu|plate|app|coolprop|gpu
```

Native on Linux (aarch64, system GCC; x86-64 unverified; supported platform per D-E17-12; the
packages it needs are listed in `native/README.md`, "Build on Linux"):

```bash
git submodule update --init --recursive native/third_party/CoolProp   # once per clone
cd native
cmake --preset dev-linux-gcc               # CoolProp ON, committed SPIR-V, same FP policy
ninja -C build/dev-linux-gcc -j 8
ctest --test-dir build/dev-linux-gcc --output-on-failure
ctest --test-dir build/dev-linux-gcc -R 'plate::system'   # single test; labels: -L cpu|plate|app|coolprop|gpu
```

`cmake --preset check-mingw-cross` then `cmake --build --preset check-mingw-cross -j 8`, from
`native/`, compile-check the `_WIN32` branches from Linux (compile only, nothing runs; see
`native/README.md`). Natively, the floodedPool transient goldens use their tolerance tier on
every machine unless `-DCRYO_GOLDEN_BYTE_REFERENCE=ON`, and the other native goldens stay
byte-gated.
`gpu` tests need a Vulkan device with `shaderFloat64`.

**Running the apps.** Web: `npm run dev` (Vite, port 5173; launch config `cryobench-dev` in
`.claude/launch.json` — prefer the preview harness over a bare shell so HMR + the console are
visible). Native: run the built `native/build/<preset>/apps/cryostudio/cryostudio.exe` (no `.exe`
on Linux) — it is self-contained (no PATH/DLL setup, double-clickable). Most verification never
opens the window: the `--run-plate`/`--plate-async`/`--dump-plate-json`/`--check-*` headless flags
(below) are the ctest surface.

`gpu`-labeled ctests run locally only; `scripts/native/run-gpu-gates.ps1` is mandatory for PRs
touching `native/shaders/**` or `libs/conduction/src/vk/**`. Fresh clones need
`git submodule update --init --recursive native/third_party/CoolProp`. **Local ctest + vitest
are the gates of record, and compilation happens LOCALLY whenever possible (user directive
2026-07-17)** — cloud CI is `workflow_dispatch` ONLY (no push/PR/cron triggers; never re-add
them or fire runs unprompted). The one sanctioned cloud use is the manually-dispatched
`native-msvc` second-compiler check, which this box cannot run. Private
releases are cut locally: `powershell scripts/native/release.ps1 [-Version x.y.z] [-Publish]`
— clean clone, full gate battery incl. gpu, portable package under `releases/` (the exe finds
`shaders/compiled` next to itself), packaged-exe GPU smoke. If `cryostudio.exe` fails to link
with "cannot open output file", a running app instance holds the lock — you are authorized to
kill it to unblock the build, escalating as needed: `taskkill /IM cryostudio.exe`, then
`taskkill /F /IM cryostudio.exe` (or the POSIX equivalents up to `kill -9` / `sudo kill -9`).
Any in-flight solve in that instance is lost, which is accepted.

## Open-source web and native implementations

**Policy of record (2026-10-31, user decision):** both the web app (`src/`) and the native app
(`native/`) are open source. The prior closed-native policy is superseded. The two engines may
continue to evolve independently: the former web-first physics, 1:1 transliteration, UI twin,
and twin-commit rules remain retired, and native features need no exception to diverge. See the
2026-10-31 amendment in `docs/PLAN-v2.md` and `docs/legal/license-posture.md`.

**Web app frozen (2026-11-24, user decision).** The web app (`src/`) is frozen: it gets no new
feature and no work to keep it level with the native app, which is the product. It is not
deleted; `src/`, its tests, its goldens and `npm run gates:web` stay. Do not add web features,
web/native parity work, or new tests of native behaviour or of repository documents under `src/`;
new checks go into the native ctest battery. A change under `src/` is limited to the web freeze
track of `docs/PLAN-E17-kickoff.md` and to repairs the owner asks for, and it still runs
`gates:web`. Since E17 W2 no test under `src/` reads a file under `native/` and no native test
reads a file under `src/`: a change confined to `native/` does not run `gates:web`, and a change
under `validation/`, which both trees read, runs both batteries.
The 48 web expected files were last minted on linux/node22 (E18 2B.1);
`goldens:check` byte-gates a file in the environment that minted it and tolerance-gates it
elsewhere. See the 2026-11-24 amendment in `docs/PLAN-v2.md`.

What still binds (per-engine, not cross-engine):

- **Design-file compatibility.** Native must keep READING web-authored v5 design files, and its
  document-preserving writer (`nlohmann::ordered_json` in `libs/core/src/design_file.cpp`;
  `loadMapToOjson` in `libs/app/src/app_state.cpp`) keeps preserving keys it does not model.
  Byte-identical cross-engine round-trip is demoted from gate to non-goal.
- **Per-engine determinism** — the "Determinism rules" below, each engine against itself.
- **Gates of record**: web goldens (`validation/golden/`) gate the web engine; the native ctest
  battery gates the native app. Engine-version bump + regeneration rules apply within each
  engine independently.
- SI-only engine/store tiers, presentation-boundary unit conversion, and "solver knowledge
  never lives in UI files" — still policy on both sides.

Retired as policy (the gate code still exists and runs until a dismantlement epic removes it —
keep it green or delete it there, but do not extend it):

- the cross-engine warning-parity gate (warning codes are still registered per engine);
- `--check-spec` parity against web-authored case JSON as a gate (may survive as a
  read-compatibility smoke test);
- the `validation/golden/native-ownership.json` cross-engine ownership manifest;
- vertex-for-vertex three.js tessellator pinning in `native/libs/app` (native art may diverge);
- byte-pinned formatter twins (`src/ui/units.ts` stays append-only for the web);
- the `goldens:modules` cross-engine fixture generator and byte gate (removed on 2026-08-04;
  native-owned module reference fixtures now live under `native/tests/fixtures/modules/`).

Native features with no executable web twin (historical records from the exception era, kept
for reference; new native-only work needs no such record):

- **E9 transient orchestration**: the web engine mirrors the backward-Euler conduction primitive
  and preserves the transient design block without executing it. Native owns the transient march,
  dynamic flooded-pool inventory / boil-off, quasi-static and reduced-order loop behavior, and
  the EXPERIMENTAL film/transition-boiling stage.
- **Cap-tube suction-line heat exchange** (`lengthHX`, PR #18 follow-up): plumbed end-to-end
  and, as of E10α, MODELED — a signed counterflow ε-NTU closure in `evalCycleCore` heats the
  suction gas and subcools the tube inlet (single `kSlhxUAPerMeter` constant, effectiveness-
  anchored per E10β amendment B1: flow-side identification from Example 5 is ill-posed once
  A2 keeps the empirical subcool lever condenser-referenced). E10β validates it FAIL-CLOSED:
  `cryostudio --check-slhx-validation` (ctest `cryostudio::slhx_validation`) recomputes the
  Wolf & Pate Eq.(5)/(6) cross-check evaluator (`cryo/cycle/wolf_pate.hpp`, E10γ — including
  the recorded π11-denominator typo disambiguation) against ASHRAE Handbook Examples 5/6 and
  the Figure-61 shape, and pins the shipped ε-chain; `cycle_slhx_sweep_test` gates the FULL
  curated fluid list solving with an active HX. The earlier π3 = 1-anchored multiplier was
  retired by adversarial review plus primary-source verification against the licensed 2014
  Handbook. Results with `lengthHX > 0` carry `CAPTUBE_HX_APPROX` (plus `SUCTION_WET_VAPOR`
  if reverse transfer cools the compressor inlet through the dew line) and surface
  `qSuctionHX`/`TevapOut`; see `native/libs/cycle/include/cryo/cycle/captube.hpp`'s header
  for the model, the α/β amendments, the γ dispositions, and the retired-π3 record.

Determinism rules that gate merges (per-engine):

- **Absent ⇒ byte-identical.** New optional input fields must leave results byte-identical
  when absent; new result fields are present IFF the input opted in (the
  `channels`/`flooded`/`contactSources` presence rule). Post-assign optional result fields —
  never put them in the result literal (an `undefined` value still changes `in` checks).
- **Canonical JSON**: web `src/engine/validation/goldens.ts` (sorted keys, undefined dropped,
  NaN→null); native `writeOpt`/`readOpt` in `libs/core/src/json_adapters.cpp` (absent key ⇔
  nullopt, never null for absent). The whole-result canonical dump lives in
  `apps/cryostudio/plate_cli_json.{hpp,cpp}` (`canonicalPlateResultJson`) — do NOT add
  PlateSimResult adapters to cryo_core (lane rule documented there).
- **Warning codes** are registered per engine (native:
  `native/libs/core/src/warnings_registry.cpp`); the cross-engine code-multiset parity gate is
  retired as policy (see above). Still true regardless: the web golden fixtures byte-serialize
  the full warning objects (message text included), so rewording a message on a goldened web
  path byte-breaks `goldens:check` — treat message edits like numeric changes (engine-version
  bump + regeneration).
- **Grep-guarded determinism**: no `Date.now`/`Math.random` under `src/engine/{cycle,plate,worker,validation}`
  (determinismGuard.test.ts); no `chrono`/`rand` in `native/libs/conduction`; no
  `hardware_concurrency`/`chrono` in `native/libs/plate` sources. FP contraction is OFF
  everywhere (`-ffp-contract=off`, `canary::fp_contract`). The CPU conduction pool (D-N5) uses
  fixed-shape reductions so results are byte-identical at any thread count — preserve that
  when touching `libs/conduction/src/thread_pool.hpp`/`cg_cpu.cpp`.
- Native GPU (Vulkan f64 CG) results are byte-deterministic per device but only
  tolerance-compared vs CPU (`NATIVE_GATES`, `src/engine/validation/parity.ts`). Conduction
  owns private per-context Vulkan dispatch and may coexist with the app's GpuWindow.
  **Never load process-global volk tables from the conduction lane.** Uniform stencil and
  Adaptive CSR executors have separate operators; Adaptive host validation remains authoritative.
  Retained transient runs own their execution handle, including across worker preference changes.

## Validation / goldens

`validation/golden/cases/*.json` are hand-authored inputs (each embeds `toleranceGates`);
`expected/wasm-cpu/*.json` are machine-generated and record their minting environment
(`platform`, `nodeMajor`; linux/node22 today), byte-gated there and tolerance-gated elsewhere;
`modules/` are per-module port fixtures. Adding a system case:
author the case JSON, `npm run goldens:gen` (writes only missing expected files), and bump the
count guard in `src/engine/validation/goldens.test.ts`. Extending
`native/libs/plate/tests/system_test.cpp` (its `buildInput` parses fields explicitly) or the
cycle equivalent is now optional — native adopts the cases it cares about. The
`validation/golden/native-ownership.json` manifest and its fail-closed `cryoparity` assignment
are retired as policy (still enforced by code until the dismantlement epic; new cases must keep
it green until then). Numeric changes require bumping
`CYCLE_ENGINE_VERSION` /
`E1_ENGINE_VERSION` in the same commit and regenerating. `validation/` changes must be
additive-only within an epic. Bench/measured-data comparisons run through
`npm run bench:validate` (fail-closed CSV harness, `docs/validation.md`).

## Architecture (what takes many files to see)

- **Engine** (`src/engine/`): `types.ts` is the contracts tier — every cross-module type.
  `cycle/` solves ln-pressure unknowns with a damped-Newton/FD-Jacobian/coordinate-bisection
  square solver (`solverUtils.ts`; the unknown↔residual index pairing is load-bearing for the
  bisection fallback). Cap-tube systems add superheat as a third unknown. `computeCharge` and
  everything in `report.ts` are decoration-time only — nothing there runs inside residuals.
  `plate/` voxelizes an STL and solves 7-point FDM conduction (Jacobi-PCG in `fdm.ts`).
  Its dispatcher covers uniform-h, two-phase, single-phase, and supercritical channel closures;
  flooded-pool and bath modes; TEC composition; meshed-IHS/contact decoration; and solve-for
  orchestration. Shared post-processing runs through `finalizeResult`. The web mirrors the
  backward-Euler primitive; native `libs/plate/src/transient.cpp` owns E9 orchestration.
  Props come from CoolProp (WASM in the browser worker, submodule natively); the worker owns props
  (`src/engine/worker/`; the native counterparts are `SolverThread` + `channelsPrep`).
- **Store** (`src/store/appStore.ts`): design-file v5 serialize/load; `PLATE_FILE_KEYS` adopts
  the plate section (the `load` key rides raw — new HeatSourceRect fields round-trip without
  store changes). Native counterpart: `libs/core/src/design_file.cpp` (reads via ADL adapters) +
  the hand-rolled writer `loadMapToOjson` in `libs/app/src/app_state.cpp` (must learn new
  optional keys explicitly).
- **Document state** (native, `libs/app`; read this before you add a persisted field). The rules
  below are a list: later steps add their sentences to it, not a second block.
  - The document key. `AppState::documentKey()` is one canonical JSON string of what
    `serializeDesign` writes, in four named sections: graph (`graph_io::graphKey`, positions in),
    ambient, workshop (`graph_io::workshopSectionToOjson`) and plate (`plateDocumentKey`; the
    plate geometry enters as a pointer token, not as its triangles). The design is modified
    when its key differs from the key at the last save or load:
    `documentDirty()` compares the two, `markDocumentSaved()` takes the key (`loadDesign` and
    `newDesign` call it, and the shell calls it after a successful save) and
    `markDocumentUnsaved()` forgets it. Modified is a comparison of values, never a flag a
    mutator sets, so a value edited back to its saved state reads clean. Solver runs, view and
    selection changes are not in the key.
  - A new persisted field is added where it is saved, compared and undone from one place. A plate
    field joins `copyPlateAuthoring` and `plateSectionToOjson` in `app_state.cpp`: the plate
    section of the key and the plate undo slice are built from them. Persisted state outside the
    plate joins a named section of `documentKey`, with its writer in `serializeDesign`. A field
    in neither place is not saved, not compared and not undone. The same change adds a row to the
    mutation-family test in `libs/app/tests/document_revision_test.cpp`, which holds
    `documentDirty()` equal to `serializeDesign() != the bytes at the last save` and makes each
    row's edit inside a transaction, as the shell makes it, so that an edit which changes those
    bytes must also be an undo step (`canUndo()`).
  - A user edit is marked where it is made. A mutator that carries out a user's edit calls
    `markUserEdit(label)` inside a document transaction (`beginDocumentEdit` to
    `commitDocumentEdit`, `cryo/app/app_state.hpp`). The label names the step ("Delete
    condenser"), the first label of a transaction wins, and outside a transaction the call does
    nothing, so headless paths record nothing. A commit pushes one undo step when a mark is set
    and the graph, ambient or workshop changed by value, or when the authored plate changed,
    mark or not; any other change is absorbed into the present state. A new user mutator marks
    itself, because an unmarked edit merges silently into the next step.
  - A write of document data advances its input revision. `commitDocumentEdit` compares the
    graph and the plate by value only past a cheap gate: the graph when `cycleInputRevision`
    moved or its node ids, positions or edge ids changed, the plate when `plateInputRevision`
    moved or `samePlateMetadata` fails (`plateUnchangedCheap`). So every write of a persisted
    plate field advances `plateInputRevision` (`markPlateInputChanged`), and every write of
    graph data advances `cycleInputRevision`. Plate metadata that must not stale results (a
    component name, the mesh name) joins `samePlateMetadata` instead. A marked write that does
    neither is saved and reads modified, but it makes no undo step, and it is reverted together
    with the next plate step.
  - `setGraph` and document replacement (`loadDesign`, `newDesign`) do not mark. `setGraph`
    replaces the graph in bulk and is not a user edit; a replacement of the document clears the
    undo history.
  - A writer of derived state never marks a user edit. Something computed from the design, such
    as a solver result, a preview, a cache or a route settle, does not call a user-edit marker
    and does not touch the saved state. If it changes a saved value, the key changes and the
    design reads modified; that is the key doing its job, not the writer's.
  - The run history sidecar (`<design path>.cryoruns`, `cryo/app/run_record.hpp`) is outside
    the design file and outside the document key. Writing it never makes the design modified.
  - A label quoted in `docs/user` is checked against the native sources by
    `cryostudio::help_docs`: every bold span in a guide must be a string literal in the app.
    A change to such a label updates the guide in the same commit, or the test fails.
  - Channel ports are plate-local. `ChannelFlowSpec` inlet and outlet are metres from the plate
    mesh's bounding-box minimum, in every writer (typed fields, click-to-place, the carry on hide
    and show). Every solve resolves them through `resolveChannelPorts` (`libs/plate`,
    `channels/label.hpp`) with `meshBounds(input.mesh).min`, never `grid.origin`, which body and
    IHS layers move; a new couple path or a new port writer does not test a port against world
    coordinates or the raw grid origin.
  - A stamped engine version string has one definition. The native single-phase stamp
    `E7_SP_ENGINE_VERSION_NATIVE` (`libs/plate/.../singlePhase/couple.hpp`) is an alias of
    `cryo::E7_SP_ENGINE_VERSION` in `cryo/types.hpp` (today `e7-sp-native-1.1.0`) and has no
    literal of its own; a bump is made once, in `types.hpp`, and reaches the stamp.
- **Native app** (`apps/cryostudio/`): one `SolverThread` worker services coalescing plate /
  plate-auto / cycle mailboxes; UI polls per frame, never blocks. Headless CLI flags
  (`--run-plate`, `--plate-async`, `--dump-plate-json`, `--check-*`) are the ctest surface —
  every registered app test early-returns before the window exists.
- **Conduction backends** (`native/libs/conduction/`): `makeConductionBackend(Cpu|Gpu)`;
  Gpu degrades to CPU with a `fallbackReason` (D-N6). Injected via the `backend` parameter of
  `simulatePlate`/`CoupleArgs`; null ⇒ CPU. `adaptiveExecution()` supplies a shared-owned f64
  CSR executor for Adaptive. Runtime execution is excluded from design JSON/physical fingerprints;
  actual device/fallback metadata belongs to the result. Geometry/assembly remain on CPU.

## Process conventions

- Planning is document-driven: `docs/PLAN-v2.md` is the ledger (dated amendments); each epic
  gets `docs/PLAN-En-kickoff.md` (decisions of record `D-En-N`, milestones with [S]/[O]/[F]
  work items and per-milestone gates) and a status table `docs/design/en-*-status.md` whose
  rows carry command-verified evidence. E5+ milestones use Greek phase tags (α, β, …; ASCII
  `e5/alpha` in branch names). Record accepted deviations explicitly ("Recorded, accepted: …").
- An adversarial review precedes every [F] gate (D-E3-6/D-E4-6/D-E5-5); findings are fixed or
  recorded before the gate closes.
- Units: engine and store are SI-only (K, Pa, W, m); convert at the presentation boundary via
  `src/ui/units.ts` / `libs/app` units. `units.ts` is append-only ("Contract — do not edit");
  native owns its own formatters (the cross-engine byte-pinning is retired).
- Solver knowledge (correlations, numerics, tuning constants) never lives in UI files.
- **Mathematics in markdown is LaTeX, in a code span — never plain text (2026-09-27, user
  decision).** Anything beyond basic arithmetic (`+ − × ÷`, a percentage, a ratio of two named
  scalars) is written as LaTeX inside backticks wherever it appears in any `.md` in this repo:
  kickoffs, status tables, amendments, READMEs, design notes, review findings. The backticks are
  required — they stop the renderer and the reader from mangling `_`, `^`, `\` and `{}`, and they
  make the expression copy-pasteable into a solver or a paper.

  A Sturm–Liouville boundary-condition form is
  `-\frac{d}{dx}[p(x)\frac{dy}{dx}] + q(x)y = \lambda{}w(x)y`,
  NOT `-d/dx[p(x) dy/dx] + q(x)y = λw(x)y`.

  This covers derivatives, integrals, sums and products, fractions with more than one term above
  or below the bar, exponents and subscripts, roots, operators (`\nabla`, `\partial`), relations
  that carry a qualifier (`\leq`, `\approx`, `\propto`), Greek symbols inside an expression, and
  any dimensionless group written out (`Nu = 0.023\,Re^{0.8}Pr^{0.4}`). Prose naming a quantity in
  words stays prose: "the junction rises 19.6 K" needs no markup. A bare number, a unit, or a
  single symbol standing alone (`\Delta T`, or just Nu) may stay inline text.

  Rationale: this backend is mathematically dense and its documents are the record of WHY a
  correlation, a discretization or a tolerance is what it is. An ASCII transcription of an
  equation loses precedence and grouping exactly where a reader most needs them, and a
  copy-pasted `λw(x)y` is not a thing any tool can check. Code comments and C++/TypeScript
  identifiers are NOT covered — they keep their existing conventions.
