# Cryo Studio (formerly CryoBench) — web-classic

> **DEPRECATED 2026-08-16.** This branch is superseded by the web-core cut — a fresh,
> clean extraction of the current web software from `main`, produced by the main repo's
> `scripts/export-web-core.mjs` as a standalone repository. **No OSS grant will be
> issued from this branch.** It remains only as a historical snapshot; do not
> cherry-pick into it, base work on it, or publish from it.

> **Superseded 2026-08-16 — historical.** Everything below this line describes the
> pre-deprecation state of this branch and is retained unedited for the record.

> **OSS-prep snapshot.** This branch is the web-only snapshot of Cryo Studio, cut 2026-07-05 at
> tag `web-classic-base` (commit `962995d`, = tag `v2.2`) — immediately before the first
> `native/` commit landed on `main`. It contains no native code and seeds a future open-source
> drop of the 2D builder surface. **Do not merge `main` into this branch**; web fixes reach it
> only by explicit cherry-pick when an OSS release is being prepared. The license remains
> proprietary until a separate OSS grant is published (see [`LICENSE`](LICENSE)).
>
> **Cherry-pick pass (2026-07-08).** Mesh-import + flooded-evaporator support was picked from
> `e3/n5-core` (`cf1325e..0419ac5`, 11 commits: `cf1325e`, `a489452`, `7aa0966`, `c40bbf1`,
> `d0b768c`, `382d53a`, `9294846`, `8bb2940`, `dc779de`, `d93c068`, `5e29f3e` — the `e4/p1*` and
> `e4/p2*` milestones only; `e4/p3`/`e4/p4` were not picked). Drop policy: `native/`,
> `validation/designs/`, `scripts/`, `docs/` content excluded from every pick; the flooded
> golden gates (`validation/golden/{cases,expected/wasm-cpu,modules/flooded}/…`) were included.
> `platelab.css` resolved cleanly as a pure addition; the golden case-count guard in
> `src/engine/validation/goldens.test.ts` is pinned to 8 (this branch's 7 base cases + the
> flooded case) rather than upstream's count. Because `docs/` is excluded from picks, this
> branch has the E4 code without its design rationale — see `main`'s
> `docs/PLAN-E4-kickoff.md` and `docs/design/e4-coldplate-status.md` for that. `ARCHITECTURE.md`
> here is carried over unmodified from `main` except for a scoping note: this branch has no
> `native/` directory, so its native-ownership row and the native-program sections of
> `docs/ARCHITECTURE-v2.md` do not apply — everything else (engine, store, 2D UI, channels,
> line-loss) does.

A refrigeration-system builder + faithful simulator — "PC Building Simulator for HVAC /
phase-change." Assemble vapor-compression systems from parameterized parts, run a steady-state
thermodynamic solve backed by CoolProp, and analyze cold plates / evaporators against spatially
resolved heat loads. Engine and store are strict SI; unit conversion is isolated to the
presentation layer.

## What's here

- **Cycle builder** (`src/ui/builder/`) — a React Flow 2D graph editor for assembling
  vapor-compression systems (single-stage, cascade, cap-tube) from parameterized parts; solved
  by a damped-Newton cycle solver (`src/engine/cycle/`) with an opt-in line-loss /
  refrigerant-charge model that reproduces the base solve byte-identically when unused.
- **Cold-Plate Lab** (`src/ui/platelab/`) — a three.js STL/plate viewer over a 7-point FDM
  conduction solver (`src/engine/plate/`), including the E1 per-channel two-phase march
  (`plate/channels/`: boiling correlations, flow split, wall flux, damped-Picard coupling).
  Post cherry-pick, it also supports **STL mesh import** (auto-orient to a picked thermal
  contact face, re-center, hide extraneous bodies) and a **flooded pool-boiling mode**
  (Cooper correlation below a user-set liquid level, vapor-space coefficient above it, with
  dryout/CHF-margin warnings) for evaporators that plain flow-through channels can't represent.
- **3D workshop** (`src/ui/workshop/`) — an R3F scene with procedural part meshes and a
  tube router (collision avoidance/detection), coupled to the same graph store as the 2D
  builder.
- **Props + worker** (`src/engine/props/`, `src/engine/worker/`) — CoolProp (WASM) thermodynamic
  properties, with all solves run off the main thread in a Web Worker.
- **Validation** (`validation/`, `src/engine/validation/`) — hand-authored golden cases with
  machine-generated expected results, byte-gated on this platform; a bench harness
  (`bench:validate`) compares against measured CSV data.

## Development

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
