# Cryo Studio (formerly CryoBench)

A refrigeration-system builder + faithful simulator — "PC Building Simulator for HVAC /
phase-change." Assemble vapor-compression systems from parameterized parts, run a steady-state
thermodynamic solve backed by CoolProp, and analyze cold plates / evaporators imported from CAD
(STL) against spatially resolved heat loads. Engine and store are strict SI; unit conversion is
isolated to the presentation layer.

The repository contains two open-source implementations:

- **Web app** (`src/`) —
  Vite + React 19 + TypeScript, zustand, React Flow, three.js. The 2D graph
  builder and 3D "workshop" scene run in the browser; cycle and plate solves use a Web Worker
  with CoolProp (WASM). The web app is frozen as of 2026-11-24: it gets no new features, the
  native app is the product, its numbers can differ from the native app's, and it refuses to
  save or run a design that carries content it would drop or not solve.
- **Native app** (`native/`) — a C++20 / Vulkan / Dear ImGui Windows desktop
  app (`cryostudio.exe`, Track C). It reads web-authored v5 design files but owns its physics,
  performance work, UI, and roadmap independently. It includes a Workshop 3D view, Builder
  canvas, Plate Lab, and Results view; see [`native/README.md`](native/README.md) and
  [`native/apps/cryostudio/README.md`](native/apps/cryostudio/README.md) for the build and the
  full UI surface.

The engines no longer promise feature or numeric parity. Each keeps its own deterministic gates
and engine-versioned fixtures. The durable cross-product contract is design-file compatibility:
native must keep reading web-authored v5 files and preserve keys it does not model. The binding
policy and transitional legacy-gate rules live in `AGENTS.md` / `CLAUDE.md`.

## User guides

For engineers using the native app (`cryostudio.exe`). They also open from the app's **Help** menu.

- [Getting started](docs/user/getting-started.md) — download, start and solve a liquid cold plate from the Waterblock template in about 15 minutes.
- [Exporting from SolidWorks](docs/user/solidworks-export.md) — STL export settings, orientation and bodies the importer reads correctly.

## Architecture

- [`docs/SCOPE-STATUS.md`](docs/SCOPE-STATUS.md) — current scope and supersession ledger; use it
  to interpret “out of scope” and “deferred” language in dated plans.
- [`ARCHITECTURE.md`](ARCHITECTURE.md) — the v1 engine: 2D graph builder, steady-state cycle
  solver, and a uniform-h cold-plate FDM lab.
- [`docs/ARCHITECTURE-v2.md`](docs/ARCHITECTURE-v2.md) — the v2 additions: the 3D workshop
  (coupled to physics from day one), an opt-in line-loss / refrigerant-charge model (byte-
  identical to v1 when absent), and the F0–F3 cold-plate fidelity ladder (F0 uniform-h → F1
  per-channel two-phase march → F2 coupled 3D-conduction/1D-flow-network CHT, GPU-accelerated →
  F3 full 3D two-phase CFD, out of scope). F-numbers (physics fidelity) are distinct from
  E-numbers (execution epics below) despite sharing digits.
- [`docs/PLAN-v2.md`](docs/PLAN-v2.md) — the dated planning ledger of record; per-epic kickoff
  docs live alongside it (from `docs/PLAN-E1-native.md` through `docs/PLAN-E15-kickoff.md`) next to the
  version-milestone ledgers (`docs/PLAN-v0.4-batch.md`, `PLAN-v0.5-coupled.md`,
  `PLAN-v0.6-two-stage.md`), and command-verified status tables live under
  [`docs/design/`](docs/design/).

## Status

As of 2026-10-30, the latest packaged release is **0.10.0** (`88a0354`); **0.11.0 E14
Preview 1** (`ca4175e`) is also published as a pre-release. See the
[scope status](docs/SCOPE-STATUS.md) for the current roadmap and the
[release notes](docs/RELEASE-NOTES.md) for user-facing changes.

The earlier execution epics E1–E5 and E7–E10 are closed:

- **E1** — plate per-channel two-phase march (the F1 cold-plate).
- **E2** — native app shell + CHT lab (`cryostudio.exe`, C++20 / Vulkan / Dear ImGui).
- **E3** — native GUI parity with the web app.
- **E4** — cold-plate mesh-import + flooded-pool evaporator support.
- **E5** — engine-side contact resistance for heat-source loads: phase α (decoration-only
  contact resistance), β (provenanced materials table + stack calculator), and γ
  (solve-for-power under a junction-temperature limit).
- **E7** — non-cycle Plate Lab cooling modes: LN₂ / dry-ice baths, single-phase waterblock,
  TEC / Peltier stage, two-phase immersion, and (EXPERIMENTAL) sCO₂ supercritical channels.
- **E8** — meshed IHS: spreading-resolved contact stacks fused into the plate at voxelization.
- **E9** — transient thermal: the plate transient march, dynamic pool inventory / boil-off
  model with quasi-static loop re-solves, and an EXPERIMENTAL reduced-order refrigerant-side
  + film-boiling regime. Shipped across the **0.7.x** line.
- **E10** — cap-tube SLHX effectiveness model: signed ε-NTU heat exchange, validated across
  the curated fluid set, visible native results, and explicit approximation / wet-suction
  warnings. Licensed RP-948 access has since unblocked a held-out UA′ recalibration, but no
  replacement constant has yet qualified.

Later work includes E12 jet-impingement CHF, E13 native source bodies and plate loops,
E14 3-D load placement, and E15 secondary coolant loop (adopted; its loop panel, M5, is built
on the E17/E18 integration branch and not yet on `main`). E14's M4/M6 completion remains
subject to final acceptance. E6 (RP-948-qualified capillary characterization) and E11 (game
layer) are proposals; see their kickoff and status records for their boundaries and evidence.

Three release batches also landed on their own ledgers: **0.4.x** (correctness + 3D-view
polish, pool-boiling burnout feasibility), **0.5.x** (coupled solve-for-power honoring loop
capacity), and **0.6.0** (two-stage solve-for `p = \min(x, y)`). See `docs/PLAN-v2.md`, the
per-epic status tables under [`docs/design/`](docs/design/), and the release notes for detail.

## Development

Web (repo root):

```
npm test                      # vitest run (all)
npm run typecheck             # tsc -b
npm run lint                  # oxlint
npm run goldens:check         # check golden fixtures (off-environment tolerance fallback)
npm run goldens:gen           # regenerate goldens (refuses to overwrite without an engine-version bump)
npm run gates:web             # typecheck, lint, tests, and golden check
npm run dev                   # vite dev server
npm run build                 # tsc -b && vite build
```

Install the pinned dependencies with `npm ci` on a fresh checkout.

Native — see [`native/README.md`](native/README.md) for the full build (the only local
compiler on this box is w64devkit GCC; MSVC-only steps are CI-only) and
[`native/apps/cryostudio/README.md`](native/apps/cryostudio/README.md) for running the app.
Local `ctest` + `vitest` are the gates of record; cloud CI is a manually dispatched, non-blocking portability canary.

## Layout

```
src/            web app: engine/ (cycle + plate/CHT solvers), store/ (zustand), ui/ (React)
native/         C++20/Vulkan/ImGui desktop app + native solver libs (see native/README.md)
docs/           architecture + planning docs, per-epic status tables (docs/design/)
validation/     golden fixtures, bench (measured-vs-predicted) data, parity reports
scripts/        Node build/CI helpers (goldens, bundle/license checks, bench validation)
```

## License

Cryo Studio's web and native implementations are licensed under [Apache License 2.0](LICENSE).
See [NOTICE](NOTICE) and the [license posture](docs/legal/license-posture.md) for copyright and
third-party licensing information. The retained [LICENSE.txt](LICENSE.txt) contains Apache HTTP
Server notices and is not a list of Cryo Studio dependencies.
