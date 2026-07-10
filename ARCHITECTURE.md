> **Branch note (added 2026-07-10).** This file is carried over unmodified from `main` and describes
> the full v2 architecture, including native/. This `web-classic` branch is a pre-native snapshot (see
> `README.md`'s provenance banner) and has **no `native/` directory** — the `native/` ownership row
> below and the `docs/ARCHITECTURE-v2.md` §7–8 (native program) references do not apply here; treat
> them as `main`-only. Everything else in this file (engine, store, 2D UI, E1 channels, E2 line
> segments) is accurate for this branch.

# Cryo Studio (formerly CryoBench) — Architecture

A web-based refrigeration system builder + faithful simulator ("PC Building Simulator for HVAC/phase-change").
Users assemble vapor-compression systems from parts (manually parameterized), run a steady-state
thermodynamic solve backed by CoolProp (WASM), and analyze cold plates / evaporators imported from CAD (STL)
against spatially resolved heat loads.

## Stack

- Vite + React 19 + TypeScript (strict). State: zustand. Graph editor: @xyflow/react (React Flow). 3D: three.
- Fluid properties: `coolprop-wasm` (CoolProp 6.6.0 compiled to WASM). All property calls go through
  the `PropsAPI` interface in `src/engine/props/api.ts` — no direct CoolProp imports outside `src/engine/props/`.
- All heavy computation (cycle solve, plate FDM solve) runs in a Web Worker (`src/engine/worker/`).
- Tests: vitest (`npx vitest run [path]`). Engine tests live next to sources as `*.test.ts`.

## Units — non-negotiable

**Strict SI everywhere in the engine and the store**: Pa, K, J/kg, J/(kg·K), kg/s, W, m, m², m³, kg/m³, W/K, W/(m²·K), W/(m·K).
Unit conversion for display (°C, bar, g/s, mm, cm³/rev) happens ONLY in UI components via `src/ui/units.ts`.
CoolProp PropsSI natively uses these SI units — never convert around it.

## Module map & ownership

Each module is owned by one agent. **Do not edit files outside your module.** Shared contract files
(`src/engine/types.ts`, `src/engine/props/api.ts`, `src/engine/worker/protocol.ts`, `src/store/appStore.ts`,
`src/ui/units.ts`) are read-only for module agents — if a contract is wrong/insufficient, note it in your
final report instead of editing it. **Never run `npm install`** — all dependencies are preinstalled.

| Path | Owner | Contents |
|---|---|---|
| `src/engine/types.ts` | contracts | All shared engine types |
| `src/engine/props/` | props agent | CoolProp WASM loader + `PropsAPI` impl + reference-value tests |
| `src/engine/cycle/` | cycle agent | Steady-state cycle solver, single-stage + cascade, component models |
| `src/engine/cycle/lineLoss.ts` + `charge.ts` | cycle agent | Pure line-loss correlations (Churchill/Zivi) + refrigerant-charge inventory (v2; no CoolProp imports in `lineLoss.ts`) |
| `src/engine/plate/` | plate agent | STL parse, voxelizer, FDM conduction solver, load-map presets |
| `src/engine/worker/` | shell agent | Web Worker entry + client wrapper (protocol in `protocol.ts`) |
| `src/store/` | contracts + shell agent | zustand store (`appStore.ts` is contract; shell may add files) |
| `src/store/workshopStore.ts` | contracts | Workshop 3D sub-store: part transforms, tube routes, selection, `syncToGraph` (v2 contract) |
| `src/ui/layout/` + `src/App.tsx` + `src/index.css` | shell agent | App chrome, tabs, toolbar, run button |
| `src/ui/builder/` | builder agent | React Flow canvas, part palette, node components, inspector, graph→SystemSpec compiler |
| `src/ui/results/` | results agent | P-h diagram (SVG), KPI cards, state-point table, warnings |
| `src/ui/platelab/` | plate-lab agent | three.js viewer, STL import, load-map editor, plate sim controls/readouts |
| `src/ui/workshop/` | workshop agent | 3D workshop view: R3F scene, procedural part meshes, tube router, gizmos, live-physics HUD (v2) |
| `src/data/partsdb/` | data agent | Parts-DB schema + validators + provenance (v2, M5; **schema/provenance only — no real data shipped**) |
| `src/ui/units.ts` | contracts | SI ↔ display conversions |
| `.github/workflows/ci.yml` + `scripts/check-bundle.mjs` | shell agent | CI (npm ci → typecheck → lint → test → build → bundle budgets) + workshop-chunk budget check (v2, M0/M5) |
| `src/engine/plate/channels/` | plate agent | E1 per-channel two-phase march (label/geodesic/satTable/correlations/march/flowSplit/hField/couple); march/split/couple/wall-flux are [F]-tier — see `docs/ARCHITECTURE-v2.md` §7 |
| `src/engine/cycle/lineSegments.ts` | cycle agent | Distributed line-segment march (E2 Track B; [F], splices into the fixed two-pass) |
| `src/engine/validation/` + `validation/` | validation lane | Parity gates, bench agreement harness, golden fixtures ([F] spec / [O] impl) |
| `native/` | native agent | C++20 + Vulkan + Dear ImGui program (workshop + CHT lab); TS engine is the golden reference — see `docs/ARCHITECTURE-v2.md` §7–8 |

**Licensing boundary (v2).** Everything is proprietary for now, but the **2D frontend may be
open-sourced later**. Potential-OSS surface = `src/ui/builder/`, `src/ui/results/`,
`src/store/graphTypes.ts`, and the type-only engine contracts they consume. **New code in those
directories must not import engine internals beyond `src/engine/types.ts` (types only)** — solver
knowledge (correlations, numerics, tuning constants) never lives in a UI file. This keeps a future OSS
split a repo split, not surgery. The 3D workshop (`src/ui/workshop/`), engine, and CHT solvers stay
closed. See `docs/ARCHITECTURE-v2.md` for the full v2 architecture (line-loss contract, workshop/router
data models, renderer decision, and the F0–F3 fidelity ladder — not to be confused with the E1/E2/E3
execution epics of the same numbers; see that doc's §6 naming note).

## Simulation model (v1)

### Cycle solver (`src/engine/cycle/`)

Steady-state vapor-compression cycle. **Primary unknowns are pressures (Pe, Pc), not temperatures** — this
handles refrigerants with temperature glide (R404A, R407C) correctly:

- Suction state: dew point at Pe + superheat (TXV setpoint).
- Condenser outlet: bubble point at Pc − subcooling.
- Superheat/subcool reference: superheat vs dew T(Pe), subcooling vs bubble T(Pc).
- Compressor: `m_dot = rho_suction · V_disp · N · eta_vol`; `h_discharge = h1 + (h2s − h1)/eta_is`,
  optionally reduced by `heatLossFraction` of shaft work rejected to ambient.
  `eta_vol` may degrade linearly with pressure ratio (optional coefficient).
- Condenser: ε-NTU against an external medium stream (`mediumFlowCapacity` W/K; `Infinity` = fixed-T reservoir).
  For the condensing refrigerant side treat capacity rate as infinite (isothermal at dew/bubble mean) — v1 single-zone ε-NTU.
- Evaporator, two modes:
  - `thermal`: ε-NTU against a medium stream (chiller/air-coil style).
  - `imposedLoad`: fixed Q in watts (electronics/cold-plate style). The solver floats Pe until compressor
    capacity matches the load. This is the mode the cold plate uses.
- Expansion: isenthalpic. TXV = fixed superheat (balance constraint). Cap tube = empirical power-law mass
  flow model (approximate; superheat becomes an output, solve m_dot_tube = m_dot_comp).
- Cascade HX: both sides near-isothermal ⇒ `Q = UA · (T_cond,low − T_evap,high)` with T taken as
  saturation mid-temps. Couples the two loops; solved by outer iteration on the cascade heat flow.
- Root-finding: damped Newton on residuals with bisection fallback; clamp Pe, Pc to
  [1.05·P_triple-ish min, 0.95·P_crit]. Emit `SimWarning`s: discharge temp limits, pressure ratio,
  sub-atmospheric evaporator, near-critical condensing, solver non-convergence (never silently return garbage).
- Invariant checked in tests: `Q_cond = Q_evap + W_shaft·(1 − heatLossFraction)` to <0.1%.

### Cold plate solver (`src/engine/plate/`)

- STL import (binary + ASCII), mm→m scale option. Voxelize on a uniform grid (default ≈1 mm, cap ~500k solid
  cells with a warning) via z-column ray parity with XY triangle bucketing.
- Wetted-surface detection: `internalChannels` = void regions NOT flood-fill-connected to the domain boundary
  are coolant channels (Robin BC: h_coolant, T_coolant); `allExceptBase` = every exterior face except the
  bottom (z=0) is wetted (plate-in-sealed-housing).
- Load: list of rectangles on the bottom face, each with power (W) — uniform flux per rectangle. Presets:
  uniform die, Threadripper-style (8 CCD + IO die under IHS), A100-style (die + 6 HBM). All geometry editable.
- Solve: 3D steady conduction, 7-point finite-volume Laplacian, harmonic-mean k at faces (single material v1),
  Neumann flux on loaded base cells, Robin on wetted faces, adiabatic elsewhere (optional h_ambient).
  Preconditioned conjugate gradient on Float64Array. Report T field, Tmax, avg base temp, R_jc = (T̄_base − T_coolant)/Q,
  and an energy balance check (flux in vs convected out, must close to <1%).
- Validation test: uniform slab with uniform base flux and top convection vs 1D analytic solution.

### Coupling

Load map total Q → cycle evaporator (`imposedLoad`) → solved T_evap (dew at Pe) → plate sim T_coolant.
One-way in v1 (h_coolant entered manually or estimated; no boiling-curve feedback loop).

## Graph → SystemSpec

The builder canvas is a React Flow graph. Node kinds: `compressor`, `condenser`, `evaporator`, `coldplate`,
`txv`, `captube`, `cascadehx`. The refrigerant is a property of the **compressor** (one compressor per loop).
`cascadehx` has two port pairs: hot side (low-stage condenser) and cold side (high-stage evaporator).
`compileGraph(nodes, edges)` (in `src/ui/builder/compile.ts`, builder agent) walks connections and returns
`{ spec: SystemSpec | null, errors: string[] }`. A valid loop is
compressor → (condenser | cascadehx.hot) → (txv | captube) → (evaporator | coldplate | cascadehx.cold) → compressor.
Cascade = two loops sharing one cascadehx. The store's `runCycle()` action calls this compiler.

## Worker protocol

See `src/engine/worker/protocol.ts`. Request/response pairs matched by `id`. The worker owns the CoolProp
instance; the main thread never loads WASM. Plate solves report `progress` messages.

## Demo seeds (integration agent)

1. "R290 chiller": single stage, R290, 1000 W cold plate imposed load, air-cooled condenser at 25 °C.
2. "Cascade −45 °C": high stage R290 / low stage R507A via cascade HX, 400 W plate load (matches
   sub-zero GPU-cooling experiments).

## Fidelity guardrails

- Every property call that can fail (outside saturation bounds etc.) must surface as a solver warning/error,
  never NaN propagation.
- Reference-value tests for props: e.g. R290 dew T at 101325 Pa ≈ 231.0 K; CO2 P_crit = 7.3773 MPa;
  R134a h(300 K, 1 bar, gas) cross-checked against CoolProp docs.
- R508B is unavailable in the bundled coolprop-wasm build (plain `R508B` is unknown and `R508B.mix`
  has a broken critical region), so the props module ships without it — R23/R170/R1150 are the ULT options.
- The cycle solver test computes expected enthalpies directly via PropsAPI at the solved (Pe, Pc) and
  verifies internal consistency + energy balance, plus sanity ranges for COP (e.g. R134a −10/45 °C, ηis 0.7 ⇒ COP 2.0–3.2).
