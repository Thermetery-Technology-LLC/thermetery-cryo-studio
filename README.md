# Cryo Studio (formerly CryoBench)

A refrigeration-system builder + faithful simulator — "PC Building Simulator for HVAC /
phase-change." Assemble vapor-compression systems from parameterized parts, run a steady-state
thermodynamic solve backed by CoolProp, and analyze cold plates / evaporators imported from CAD
(STL) against spatially resolved heat loads. Engine and store are strict SI; unit conversion is
isolated to the presentation layer.

The web and native applications share a mirrored solver baseline, with documented native-only
capability exceptions:

- **Web** (`src/`) — Vite + React 19 + TypeScript, zustand, React Flow, three.js. The 2D graph
  builder, the 3D "workshop" scene, the cycle/plate solvers, and CoolProp (WASM) all run in a
  Web Worker.
- **Native** (`native/`) — a self-contained C++20 / Vulkan / Dear ImGui Windows desktop app
  (`cryostudio.exe`, Track C). It opens the same design files as the web app and runs the mirrored solver baseline plus approved native-only
  capabilities: a Workshop 3D view, a Builder canvas, a Plate Lab (channels + flooded pool +
  mesh import), and a Results view with a hand-rolled P-h diagram. Every native feature is
  gated by ctests comparing its output against web-generated goldens within numeric tolerance —
  see [`native/README.md`](native/README.md) and
  [`native/apps/cryostudio/README.md`](native/apps/cryostudio/README.md) for the build and the
  full UI surface.

For shared surfaces, the web TypeScript engine is the reference baseline: physics lands web-first
with tests/goldens, then is transliterated 1:1 into native libraries with the same arithmetic.
Approved native-only capability modules—currently E9 transient orchestration and E10 SLHX—follow
the canonical-absent and absent-byte-identity rules in `AGENTS.md` / `CLAUDE.md`.

## Architecture

- [`docs/SCOPE-STATUS.md`](docs/SCOPE-STATUS.md) — current scope and supersession ledger; use it
  to interpret “out of scope” and “deferred” language in dated plans.
- [`ARCHITECTURE.md`](ARCHITECTURE.md) — the v1 engine: 2D graph builder, steady-state cycle
  solver, and a uniform-h cold-plate FDM lab.
- [`docs/ARCHITECTURE-v2.md`](docs/ARCHITECTURE-v2.md) — the v2 additions: the 3D workshop
  (coupled to physics from day one), an opt-in line-loss / refrigerant-charge model (byte-
  identical to v1 when absent), and the F0–F3 cold-plate fidelity ladder (F0 uniform-h → F1
  per-channel two-phase march → F2 coupled 3D-conduction/1D-flow-network CHT, GPU-accelerated →
  F3 full CFD, out of scope). F-numbers (physics fidelity) are distinct from E-numbers
  (execution epics below) despite sharing digits.
- [`docs/PLAN-v2.md`](docs/PLAN-v2.md) — the dated planning ledger of record; per-epic kickoff
  docs live alongside it (from `docs/PLAN-E1-native.md` through `docs/PLAN-E10-kickoff.md`) next to the
  version-milestone ledgers (`docs/PLAN-v0.4-batch.md`, `PLAN-v0.5-coupled.md`,
  `PLAN-v0.6-two-stage.md`), and command-verified status tables live under
  [`docs/design/`](docs/design/).

## Status

The latest release is **[0.8.0](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/releases/tag/v0.8.0-fbbb33f)** (commit `fbbb33f`). It includes the
completed **E10** cap-tube suction-line heat-exchanger (SLHX) effectiveness model.

All adopted execution epics are closed:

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
  warnings. It shipped in **[0.8.0](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/releases/tag/v0.8.0-fbbb33f)**. Licensed RP-948 access has since unblocked a
  held-out UA′ recalibration, but no replacement constant has yet qualified.

**E6** is now a narrow proposal for **RP-948-qualified capillary characterization**. It remains an
**unadopted, unimplemented product draft**, not an active execution milestone. Charge estimation
and fault attribution are explicitly outside its claims; see the
[scope ledger](docs/SCOPE-STATUS.md).

Three release batches also landed on their own ledgers: **0.4.x** (correctness + 3D-view
polish, pool-boiling burnout feasibility), **0.5.x** (coupled solve-for-power honoring loop
capacity), and **0.6.0** (two-stage solve-for `p = min(x, y)`). See `docs/PLAN-v2.md`, the
per-epic status tables under [`docs/design/`](docs/design/), and the
[0.8.0 release](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/releases/tag/v0.8.0-fbbb33f) for release detail.

## Development

Web (repo root):

```
npm test                      # vitest run (all)
npm run typecheck             # tsc -b
npm run lint                  # oxlint
npm run goldens:check         # byte-compare all golden fixtures
npm run goldens:gen           # regenerate goldens (refuses to overwrite without an engine-version bump)
npm run goldens:modules:check # per-module port-parity fixtures
npm run dev                   # vite dev server
npm run build                 # tsc -b && vite build
```

`npm install` is pre-run — do not re-run it per-agent.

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

Proprietary — see [`LICENSE`](LICENSE). No license is granted to use, copy, modify, or
distribute this repository without prior written permission from the copyright holder.
