# Cryo Studio v2 — Developer Architecture

Distilled, developer-facing companion to `docs/PLAN-v2.md`. PLAN-v2 is the binding spec and the
rationale of record; this document is the "what you need to build against" version: contracts, the
solver integration rules, the workshop/router data models, and the invariants that must not drift.

> **Current-reading note:** This document combines useful architecture with the historical v2
> design and delegation plan. Prospective descriptions, old role assignments, and proposed
> interfaces below are not a current implementation or process specification. For current shipped
> scope and contributor rules, use [SCOPE-STATUS.md](SCOPE-STATUS.md),
> [README.md](../README.md), [AGENTS.md](../AGENTS.md), and the latest plan/status amendments.
> In particular, E9 transients shipped independently of the still-unadopted F2 bundle.

Scope of v2: full 3D workshop (tube routing coupled to physics from day one) + engine line-loss &
refrigerant-charge model. 2D builder is retained — both views project the **same** graph store.

> Read alongside `ARCHITECTURE.md` (v1 model + module ownership) and `docs/PLAN-v2.md` (full rationale,
> milestones M0–M5, tier delegation). For current status, README, SCOPE-STATUS, contributor
> guidance, and the latest dated amendments/status records take precedence over older plan prose.

---

## 0. Cross-cutting rules (do not violate)

> **Current policy:** the 2026-08-04 amendment retired the two-engine mirror discipline.
> The 2026-10-31 decision made both web and native open source. Historical mirror/parity
> language below is not a current policy. Per-engine determinism, design-file compatibility,
> and gates of record are described in [AGENTS.md](../AGENTS.md) and the dated
> amendments in [PLAN-v2.md](PLAN-v2.md).

- **Strict SI in engine + store.** Pa, K, J/kg, kg/s, W, m, m³, kg/m³. Display conversion only via
  `src/ui/units.ts`. CoolProp PropsSI is already SI — never convert around it.
- **Engine independence.** Both implementations are open source and may evolve independently;
  former native-mirror and native-only-exception rules are retired. Solver knowledge never
  lives in UI files, on either side.
- **Shared contracts need coordinated changes.** Engine types, worker protocols, graph compilation,
  and store persistence connect multiple modules. Update their consumers and validate the affected
  behavior together; the historical `[F]` and `[O]` labels below describe the original work plan.
- **The app store is a composition root, not a policy owner.** `src/store/appStore.ts` only composes
  the view, graph, cycle, plate, and persistence slices. The action/type re-export surface is retained,
  with one intentional state-API migration: mutable `workerStatus`/`cycleRunning` fields were removed;
  consumers use `selectWorkerStatus`/`selectCycleRunning`, derived from `engineCoordinator`.
  `graphActions.ts` owns graph transitions, `cycleSlice.ts` owns cycle lifecycle,
  `plateInput.ts`/`plateMeshState.ts`/`plateSlice.ts` own Plate Lab policy and lifecycle, and
  `designFile.ts`/`designAdoption.ts`/`persistenceSlice.ts` own design persistence. Pure workshop
  persistence contracts live in `workshopState.ts`.
- **Plate runtime input has a pure boundary.** `src/store/plateInput.ts` maps plate UI/persistence
  state plus graph/cycle context into `PlateSimInput`; `plateSlice.runPlate` owns only admission,
  progress, and completion. Optional `channels`/`flooded` branches are post-assigned when usable,
  matching native `AppState::plateInput()` and its `std::optional` presence contract.
- **Solve publication owns both a generation and an input revision.** The coordinator token prevents
  one job from releasing another; `cycleInputRevision` and `plateInputRevision` prevent a completion
  captured from older graph/ambient/cycle/plate inputs from publishing. Progress is gated by the same
  plate token + revision. Native mirrors this in `AppState`, and `SolverThread` transports each progress
  snapshot's `pct`/`note`/source token atomically.
- **Native headless dispatch is selected before graphics initialization.**
  `native/apps/cryostudio/headless_dispatch.cpp` owns the fixed first-match command precedence;
  `headless_runner.cpp` exhaustively maps that selection to app-local runner modules, while
  `main.cpp` is only the composition root and `window_app.cpp` owns the GLFW/Vulkan/ImGui lifetime.
  `--frames`, source paths, check paths, and other modifiers do not select runners by themselves.
  Selected commands must return before `GpuWindow` exists because Workshop/plate GPU runners and the
  live window share process-global volk dispatch. Builder layout and the window shell share the single
  `ui/ui_font.cpp` initializer. Whole-result Plate canonicalization remains app-local in
  `plate_cli_json.cpp`; it is not a `cryo_core` adapter.
- **Never run `npm install`** in this pre-provisioned workspace. Follow [AGENTS.md](../AGENTS.md)
  for current build, run, and validation commands.
- **No NaN propagation.** Every property call that can fail surfaces as a `SimWarning`, never a NaN.

---

## 1. Engine — line-loss contract

The line-loss model is a strictly additive, **opt-in** extension. Absent or all-zero `lines` reproduces
v1 byte-for-byte (the determinism test enforces this).

### 1.1 Type contract (`src/engine/types.ts`, contracts-tier)

```ts
/** One refrigerant line run. Absent or zero length ⇒ v1 behavior exactly. */
export interface LineSpec {
  length: number;             // developed centerline length, m (router or manual)
  innerDiameter: number;      // m
  bendCount: number;          // fillet arcs along the route
  totalBendAngle?: number;    // rad; refinement over bendCount (each bend = 90° if absent)
  heatGain?: number;          // ambient → line, W (meaningful on suction). Default 0.
}
export interface LoopLines {
  suction?: LineSpec;    // evaporator outlet → compressor suction
  discharge?: LineSpec;  // compressor discharge → condenser (or cascade HX hot) inlet
  liquid?: LineSpec;     // condenser outlet → expansion device inlet
  twoPhase?: LineSpec;   // expansion outlet → evaporator inlet
}
export interface ComponentVolumes { condenser?: number; evaporator?: number; } // m³, charge inventory

export interface LoopSpec { /* existing unchanged */ lines?: LoopLines; volumes?: ComponentVolumes; }

export interface LineDrops { suction: number; discharge: number; liquid: number; twoPhase: number; } // Pa
export interface ChargeItem {
  segment: 'suctionLine'|'dischargeLine'|'liquidLine'|'twoPhaseLine'|'condenser'|'evaporator';
  volume: number; meanDensity: number; mass: number;
}
export interface LoopResult {
  /* existing unchanged */
  lineDrops?: LineDrops;                            // present iff spec had lines
  charge?: { total: number; items: ChargeItem[] };  // present iff any line/volume given
  P1?: number; P2?: number;                         // compressor-flange pressures; = Pe/Pc with no lines
}
```

**Nothing else changes shape.** `SystemSpec`, worker protocol, and `PropsAPI` are untouched — optional
fields pass through structured clone; viscosity comes through the existing `props('V', ...)` path
(cached by `propsCache.ts`).

### 1.2 Solver integration rules — the load-bearing invariants

Primary unknowns are **unchanged**: `[\ln Pe, \ln Pc]` (4 for cascade), and they keep their meaning as
**heat-exchanger saturation pressures**. Every residual reaches pressure only through
`TsatE/TsatC/TdewE/TbubbleC`, so the index-wise residual↔unknown pairing the coordinate-bisection
fallback relies on survives. Line ΔP is applied **inside** the residual evaluation, never as a new unknown.

`evalCycleCore` gains an optional `lines?: LoopLines` parameter.

- **v1-exact fast path (mandatory).** `lines` absent or all-zero ⇒ existing v1 code runs verbatim
  (`P1 = Pe`, `P2 = Pc`). This guarantees the byte-identical determinism test and zero cost for v1
  designs. This is not an optimization — it is a correctness contract. Do not route v1 specs through the
  line-loss branch "for uniformity."

- **With lines**, per evaluation:
  1. Evaporator outlet `eo`: `P = Pe`, `T = TdewE + superheat` → `h_{eo}, s_{eo}, \rho_{eo}`.
  2. Suction line: `ΔP_suc = lineDP(suction, mdot, rho_eo, mu_eo)`; state 1 at
     `P1 = \max(Pe - \Delta P_{suc}, 0.6 \cdot Pe)`, `h1 = h_{eo} + heatGain/mdot` → flash (P1,h1). Lower rho1 → lower
     mdot → the physical capacity penalty.
  3. Compressor: `compressorFlow(comp, P1, P2, rho1)` — ratio is the physical flange ratio `P2/P1`
     (reduces to `Pc/Pe` at zero lines; `etaVolSlope` behavior v1-identical).
  4. Discharge line: `P2 = Pc + \Delta P_{dis}(mdot, rho2, mu2)`; `h2s = h(P2, s1)`;
     `wShaft = \frac{h2s - h1}{\eta_{is}}`; `h2 = h1 + wShaft \cdot (1 - heatLoss)`. Discharge line adiabatic.
  5. State 3 unchanged at Pc (subcooling vs `Tbubble(Pc)`).
  6. Liquid line: `P3' = Pc - \Delta P_{liq}`, `h3' = h3`. If `h3 > h(P3', Q=0)` → emit `LIQUID_LINE_FLASH`
     (decoration time, not per-residual).
  7. Two-phase line: expansion discharges to `P4 = Pe + \Delta P_{2ph}`, `h4 = h3'` (isenthalpic through
     expansion + line, lumped). Inert for TXV loops; matters for cap-tube back-pressure and charge.
  8. Duties: `Qevap = mdot \cdot (h_{eo} - h4)` (**suction heat gain is NOT capacity**), `Qcond = mdot \cdot (h2 - h3)`,
     `Wcomp = mdot \cdot wShaft`.

- **New energy invariant** (replaces the v1 one when lines present):
  `Qcond = Qevap + Wcomp \cdot (1 - heatLoss) + heatGain_{suction}` (tests: ±0.2%).

- **The fixed two-pass mdot/ΔP rule (critical).** mdot and ΔP are circular (ΔP needs mdot; mdot's
  suction density needs ΔP). Resolve it with a **fixed two-pass update inside `evalCycleCore`**:
  - **Pass 1:** compute `mdot^0` at `\Delta P = 0`.
  - **Pass 2:** compute `\Delta P`s from `mdot^0`, re-flash state 1, recompute mdot.
  - **Fixed pass count — NOT tolerance-driven.** A convergence loop here would put an inner tolerance
    inside the outer Newton residual and destroy the smoothness the FD Jacobian needs (`fdStep = 1e-4`
    in `\ln P`) and break determinism. Two passes, always. Error is `O((\Delta P/P)^2)`.
  - If `\Delta P_{suc} > 0.2 \cdot Pe` → emit `SUCTION_DP_EXCESSIVE` (critical) instead of iterating further.

- **Pressure floor.** `P1 = Pe - \Delta P_{suc}` can undercut the EOS floor that `pressureBounds` clamps Pe to.
  Clamp `P1 \geq 0.6 \cdot Pe` and warn — never let CoolProp throw mid-Newton.

- **Cap tube priming.** `capTubeMassFlow` receives post-line conditions
  `(d, L, rho3', P3', P4, subcoolEff)` with `rho3' = D(P3', h3')`,
  `subcoolEff = \max(0, Tbubble(P3') - T3)`. The existing cap-tube test recomputes the correlation from
  `(loop.Pc, loop.Pe)` and stays green **only because its spec has no lines**; new tests assert the
  primed form.

- **CycleCore additions:** `P1, P2, hEvapOut, TevapOut, lineDrops?, suctionHeatGain`. `report.ts` copies
  `lineDrops/P1/P2` into `LoopResult` and calls the charge module **once** at the solved point.

### 1.3 Correlations (`src/engine/cycle/lineLoss.ts`) — pure, NO CoolProp imports

```ts
export function churchillF(Re: number, relRough: number): number;
export function singlePhaseDP(mdot: number, line: LineSpec, rho: number, mu: number): number;
export function twoPhaseDP(mdot: number, line: LineSpec,
  rhoF: number, rhoG: number, muF: number, muG: number, x: number): number;
export function ziviVoidFraction(x: number, rhoG: number, rhoF: number): number;
export function ziviMeanDensity(x: number, rhoG: number, rhoF: number): number;
```

- **Single-phase:** Darcy–Weisbach; `Re = 4 \cdot mdot/(\pi \cdot \mu \cdot D)`; **Churchill 1977** friction factor (one
  smooth laminar→turbulent expression — no branch discontinuity, Newton-friendly); roughness
  `\varepsilon = 1.5e-6` m (drawn copper).
- **Bends as equivalent length:** `L_{eq} = L + 15 \cdot D \cdot (totalBendAngle/(\pi/2))`, fallback `15 \cdot D \cdot bendCount`.
  Crane TP-410 gives `Le/D \approx 12-16` for `r/D \approx 3-5` (the router's fillet regime). L_eq rides the same
  friction factor so bend loss scales with Re.
- **Two-phase line:** homogeneous equilibrium (`\rho_h` harmonic in quality; McAdams viscosity) then
  Darcy/Churchill on the mixture. ±30% class → emit `TWO_PHASE_DP_APPROX` (info) when `\Delta P_{2ph} > 2\% \cdot Pe`.
  Lockhart–Martinelli deferred to v3.
- **Void fraction:** **Zivi (1964)** `\alpha = [1 + ((1-x)/x) \cdot (\rho_{g}/\rho_{f})^{2/3}]^{-1}`. Standard closed-form;
  homogeneous over-predicts void / under-predicts mass. Both exposed; Zivi used for inventory.
- **Viscosity fallback:** try/catch(PropsError) → fixed reps (vapor 12 µPa·s, liquid 200 µPa·s) +
  `LINE_VISCOSITY_FALLBACK` info. **Never NaN.**

### 1.4 Charge inventory (`src/engine/cycle/charge.ts`) — decoration-time only

Called from `report.ts` at the solved state, never inside a residual.

- Lines: `V = (\pi/4) \cdot ID^2 \cdot length`. Suction at mean of (Pe,eo) & (P1,1) densities; discharge at (P2,h2);
  liquid at `(Pc - \Delta P_{liq}/2, T3)`; two-phase at `ρ̄ = ziviMeanDensity(x4, ρg(Pe), ρf(Pe))`.
- Evaporator volume: mean liquid fraction via 20-point quadrature of `1 - \alpha_{Zivi}(x)` over `x \in [x4, 1]`
  (linear-quality-with-length). Condenser: three zones (desuperheat / condensing / subcooled) weighted
  by per-zone Δh, Zivi in the wet zone.
- Excluded & documented: compressor shell gas, oil-dissolved refrigerant, receiver/accumulator.

### 1.5 Test contract

- All **146 v1 tests stay green unchanged** (determinism test enforces the fast path).
- `lineLoss.test.ts` (pure, hand-calculable): churchillF vs 64/Re @ Re=500 ±2%; Re=1e5 → `f \approx 0.0180` ±3%;
  Hagen–Poiseuille laminar DP to 0.5%; zero length → 0; 4×90° adds exactly `4 \cdot 15 \cdot D`; Zivi x=0.5,
  `\rho_{g}/\rho_{f} = 0.05` → `\alpha = 0.8805`; ziviMeanDensity monotonic/bounded; twoPhaseDP monotonic in x.
- `lineLossIntegration.test.ts` (real WASM): zero-length JSON-identical to no-lines; R134a 6 m×10 mm
  suction → mdot & Qevap strictly decrease, ΔP matches hand Darcy ±2%; 50 W suction gain → invariant
  ±0.2% + discharge T rises; 15 m liquid @ 0.2 K subcool → LIQUID_LINE_FLASH; cap tube satisfies
  correlation at (P3',P4); cascade with lines both loops converges deterministically.
- `charge.test.ts`: liquid-line `mass = \rho A L` exact; Zivi > homogeneous > all-vapor mass; evaporator
  inventory decreases with inlet quality; `total = \Sigma items`.

---

## 2. Workshop module map (`src/ui/workshop/`)

New view. `AppView` gains `'workshop'`; `ViewHost` adds the lazy import; `TopBar` gets the tab (same
error-boundary pattern as existing views).

```
src/ui/workshop/
  WorkshopView.tsx            default export for ViewHost lazy(); Canvas + panels + HUD
  workshop.css
  scene/    WorkshopScene.tsx (bench/lights/grid) · PartsLayer.tsx · TubesLayer.tsx ·
            CameraRig.tsx (OrbitControls + presets) · PartGizmo.tsx (PivotControls)
  parts/    registry.ts (PartVisualRegistry — THE art-swap boundary) · ports.ts (PORT_ANCHORS) ·
            procedural/ (7 part meshes)
  tubes/    routeMath.ts (pure) · ArcCurve3.ts · defaultRoute.ts · TubeMesh.tsx ·
            TubeInspector.tsx
  hud/      HudPanel.tsx · PhHud.tsx (reuses results/PhDiagram) · LiveReadouts.tsx
  bindings/ liveValues.ts · segments.ts
  picking/  bvh.ts (three-mesh-bvh install + boundsTree lifecycle)
  materials/ index.ts (factory = TSL/WebGPU seam) · tempScale.ts (pure T→color)
```

- **Art-swap boundary:** `registry.ts` maps `PartKind → PartVisual { Component, ports, footprint }`.
  v2.0 ships `procedural/` meshes (generic/CC0 only — no branded replicas). A later glTF pass replaces
  **only** `Component` per kind; `ports` stay data-driven in `ports.ts` so routing is art-agnostic.
- **Ports/anchors:** `ports.ts` anchors are part-local; world pose = part `Matrix4` × local. Port-id
  namespace **is** the 2D handle namespace (`PART_PORTS`) — edges bind without translation. Mandatory
  straight lead-out `\max(2 \cdot minBendRadius, 30 mm)` at every port before the first fillet.
- **Selection reuse:** part click → `appStore.setSelectedNode` → existing `Inspector.tsx` renders in the
  workshop right panel (store-driven, view-agnostic). Tube click → new `TubeInspector`. Workshop
  selection lives in `workshopStore.selected`; part selection is mirrored to `appStore.selectedNodeId`.
- **P-h HUD:** `PhHud.tsx` reuses `PhDiagram` in a collapsible overlay and must **lift the
  `results.css` `rv-ph-*` styles** (PhDiagram depends on them). `cycleStale` desaturates paint + badge.
- **Gauge catalog:** `src/domain/workshop/gauges.ts` owns the persisted gauge ids and their SI
  dimensions. Store sanitization, routing, writeback, and presentation all consume this neutral
  contract; the UI does not own persistence policy.

### Rendering & performance seams

- **Single three instance is mandatory** (lockfile audit when adding R3F/drei). Only one view is mounted
  at a time; PlateLab (raw three) and Workshop (R3F) both dispose promptly on unmount. React 19
  StrictMode double-mount is dev-only noise.
- **zustand + R3F:** per-frame data flows via **transient** `subscribe` into refs/uniforms; store `set()`
  only at interaction boundaries (drag end, gauge change). PartsLayer selects id/kind lists shallowly;
  3D positions come from `workshopStore`.
- **Bundles:** `manualChunks: { three: ['three'], r3f: ['@react-three/fiber','@react-three/drei','three-mesh-bvh'] }`
  → PlateLab + Workshop share one three chunk. Member-level drei imports. CI budget: workshop chunk
  (excl. shared three) < ~350 kB.

### Renderer decision (of record)

**WebGLRenderer is the v2.0 default.** A `workshopRenderer: 'webgl' | 'webgpu'` flag (URL param +
setting) selects the backend. The `materials/index.ts` factory + pure `materials/tempScale.ts` keep the
TSL/WebGPU migration a **one-module** change. The default flips to WebGPU only in v2.x **after field
validation**. Do not hardcode `WebGLRenderer` anywhere but the factory; do not put T→color math anywhere
but `tempScale.ts`.

---

## 3. Workshop state + live sub-store (`workshopState.ts`, `workshopStore.ts`)

`workshopState.ts` owns the persistence-facing value types and sanitizer. `workshopStore.ts` keeps
live 3D-only state in a **separate Zustand store**, so per-frame 3D churn never re-renders the graph.
The graph store remains the single source of connection truth.

```ts
export interface PartTransform { position: [number, number, number]; rotationY: number; }
export interface TubeRoute {
  waypoints: [number, number, number][]; // INTERIOR only; endpoints derive from ports
  gaugeId: string;
  autoRouted: boolean;
}
export interface TubeCollision { edgeId: string; kind: 'part'|'tube'; otherId: string; }
export interface WorkshopStore {
  transforms: Record<string, PartTransform>;   // keyed by node id
  routes: Record<string, TubeRoute>;           // keyed by edge id
  selected: { kind: 'part'|'tube'|'waypoint'; id: string; waypointIndex?: number } | null;
  collisions: TubeCollision[];
  setTransform(nodeId: string, t: PartTransform): void;
  setRoute(edgeId: string, r: TubeRoute): void;
  select(sel: WorkshopStore['selected']): void;
  setCollisions(next: TubeCollision[]): void; // structural no-op guard
  syncToGraph(nodes: PartNode[], edges: PartEdge[]): void; // seed defaults, drop orphans
}
```

### Sync design (graph ⇒ workshop is one-directional for existence)

- `WorkshopView` installs `useAppStore.subscribe` (shallow on `[nodes, edges]`) on mount →
  `syncToGraph`:
  - **edge deleted in 2D** → its route is pruned;
  - **new node** → bench-grid auto-placement seeds a `PartTransform`;
  - **new edge** → `defaultRoute` seeds a `TubeRoute`.
- Existence of parts/edges is owned by the **graph** (2D builder + workshop connect gesture both call
  `appStore.onConnect`). The workshop store owns only *placement and routing* of things that exist.
- **Persistence:** the current design format is **version 5**; `src/store/designFile.ts` parses and
  serializes the typed web document, `workshopState.ts` sanitizes finite vectors/known `gaugeId`s and
  drops orphans, and `designAdoption.ts` plans one successful state adoption before the thin
  `persistenceSlice.ts` commits it. The persistence slice is the only app-store seam allowed to write
  both Zustand stores. Loading never calls `syncToGraph`: live graph → workshop default seeding remains
  mount-owned by `WorkshopView`, so an unvisited design is not silently rewritten.

---

## 4. Tube router — data model + writeback

### 4.1 Data model

- Per edge in `workshopStore.routes`: interior waypoints + `gaugeId` + `autoRouted`.
- **Endpoints always derive from port poses** — tubes never dangle; moving a part re-terminates the
  route automatically.
- `src/domain/workshop/gauges.ts`: soft-copper ACR presets (1/4, 3/8, 1/2, 5/8, 3/4, 7/8: `od`, `wall`,
  `minBendRadius \approx 3.5 \cdot od`) — hand-authored typical values with provenance comments.

### 4.2 Path construction (`tubes/routeMath.ts`) — pure

```ts
export interface PortPose { position: Vector3; direction: Vector3; }
export interface RouteInput {
  start: PortPose; end: PortPose; waypoints: Vector3[]; minBendRadius: number; leadOut: number;
}
export interface BendInfo { vertex: Vector3; angle: number; radius: number; ok: boolean; }
export interface RouteGeometry {
  curve: CurvePath<Vector3>;   // LineCurve3 straights + ArcCurve3 fillets
  developedLength: number;     // Σ shortened straights + Σ r·θ (analytic)
  bends: BendInfo[]; bendCount: number; totalBendAngle: number;
  violations: { waypointIndex: number; requiredRadius: number; achievedRadius: number }[];
}
export function buildRoute(input: RouteInput): RouteGeometry;
```

Polyline = `[portA, portA + dirA \cdot leadOut, ...waypoints, portB + dirB \cdot leadOut, portB]`. At each interior
vertex with turn angle θ: tangent setback `t = r \cdot \tan(\theta/2)`; if `t` exceeds half of either adjacent
segment, clamp `r` to the feasible max and record a **violation** (geometry stays valid, physics still
gets a length, UI paints red). Exact circular `ArcCurve3` (`center = vertex + bisector \cdot r/\cos(\theta/2)`,
θ = turn/deflection angle — equivalently `r/\sin(interiorAngle/2)`; consistent with `t = r \cdot \tan(\theta/2)`) ⇒
analytic `developedLength`. `\theta < 2°` ⇒ no bend. Sweep: `TubeGeometry(curve, ceil(length/od)·2 clamped
[16,400], od/2, 12)`.

### 4.3 Interaction

- Picking via three-mesh-bvh `acceleratedRaycast`; boundsTree rebuilt on geometry swap, disposed after.
- Waypoint drag: drei `PivotControls`; `onDrag` rebuilds curve+geometry imperatively per frame;
  `onDragEnd` commits (`autoRouted: false`).
- Double-click tube inserts a waypoint at nearest segment; Delete removes the selected interior waypoint.
- **Connect gesture** (click port A → click port B) calls the existing `appStore.onConnect` — single
  source of connection truth with the 2D builder. Deleting a tube = deleting the edge.
- `defaultRoute.ts`: lead-outs + one/two-elbow axis-aligned dogleg at tube-deck height, segment lengths
  `\geq 2\times` fillet setback; regenerated on part move **while `autoRouted`**.
- **Collision status.** The original v2.0 baseline excluded collision handling. Since v2.1,
  auto-routes attempt part avoidance and all routes receive non-blocking tube–part / tube–tube
  detection with painted and listed conflicts. Manual-route avoidance and part–part detection
  remain deferred.

### 4.4 Writeback flow to the engine

```ts
// graphTypes.ts (contract rev — deliberate, minimal)
export interface PartEdgeData extends Record<string, unknown> { line?: LineSpec; }
export type PartEdge = Edge<PartEdgeData>;
```

1. Route commit → **debounce 300 ms** → `appStore.setEdgeLine(edgeId, { length, innerDiameter: od −
   2·wall, bendCount, totalBendAngle })` (sets `cycleStale`).
2. `compileGraph` records which edge covered each hop and assigns `LoopSpec.lines` **by segment role**:
   `comp→rejecter = discharge`, `rejecter→expansion = liquid`, `expansion→absorber = twoPhase`,
   `absorber→comp = suction`. Valid loops are exactly these four hops; **cascade maps identically**.
3. Edges without `data.line` → engine v1 path — **2D-only users are unaffected**.
4. `loadDesign` gains `sanitizeEdgeLine` (finite positive numbers, or drop) — **mandatory**, since
   `isEdgeLike` currently passes arbitrary extra props through (NaN-injection risk into the solver).

Tests: `routeMath.test.ts` — straight A→B `length = \lvert AB \rvert + 2 \cdot leadOut`, 0 bends; L-shape 1 m+1 m, r=50 mm →
`developedLength = 2 - 2 \cdot 0.05 + (\pi/2) \cdot 0.05` exactly; collinear waypoint adds no bend; hairpin clamps
radius + reports violation; `curve.getLength()` vs analytic ±0.5%; <2° bends excluded. `compile.test.ts`
— line specs assigned by segment role (single + cascade hot-side hop = discharge); absent line data ⇒
`lines` undefined.

---

## 5. Assumptions register (the 7 flags — where v1 code touches v2 assumptions)

Each of these is a place where an existing v1 behavior constrains the v2 implementation. Treat them as
must-verify checkpoints, not suggestions.

1. **Fixed-pass mdot/ΔP.** The mdot↔ΔP resolution must be a **fixed two-pass** update — required by
   FD-Jacobian smoothness (`fdStep = 1e-4` in `\ln P`) and the byte-identical determinism test. No inner
   convergence loop.
2. **Pressure floor.** `pressureBounds` clamps Pe near the EOS floor; `P1 = Pe - \Delta P_{suc}` can undercut
   it. Clamp `P1 \geq 0.6 \cdot Pe` **and warn** instead of letting CoolProp throw mid-Newton.
3. **Cap-tube test coupling.** The existing cap-tube test recomputes from `(Pc, Pe)` — it stays green
   **only while its spec has no lines**. New tests must assert the primed `(P3',P4)` form.
4. **Edge sanitization.** `loadDesign`'s `isEdgeLike` passes arbitrary extra edge fields through;
   `sanitizeEdgeLine` on `edge.data.line` is **mandatory** to avoid NaN injection.
5. **Ownership table + discipline.** `ARCHITECTURE.md`'s ownership table needs workshop/store/cycle/data
   rows (done in this milestone); contract-file and `npm install` discipline preserved.
6. **HUD CSS lift.** `PhDiagram` depends on `results.css` classes — the HUD must import/lift those
   `rv-ph-*` styles.
7. **Live-binding key.** `LoopResult.loopId === compressor node id` (verified in `compile.ts`) — safe
   for live 3D binding of results to parts/tubes.

---

## 6. Fidelity ladder (F0–F3 summary)

Each level ships standalone value; later levels never invalidate earlier ones. The moat: **conjugate
heat transfer of the evaporator/cold-plate region + faithful suction/discharge line hydraulics, in an
accessible tool.** (Full GPU strategy: `docs/research/gpu-strategy.md`. Reference HW: AMD RX 6800M,
RDNA2, 12 GB, ~384 GB/s — CHT solvers are bandwidth-bound; GPU win `\approx 15-30\times` per CG iteration.)

> **Naming note:** F0–F3 are physics-fidelity tiers, not execution epics. F1 = execution epic **E1**
> (shipped, `docs/design/e1-plate-march.md`). F2/F3 are unrelated to — and share no relationship with
> — the completed execution epics **E2** (native app) and **E3** (native GUI parity); F2 ("the moat")
> has no kickoff plan yet.

| Level | Ship | What it adds |
|---|---|---|
| **F0** | v1 (shipped) | 3D solid conduction FDM, uniform manual h, fixed Tsat from the cycle solve. |
| **F1** | v2.x (CPU f64) | Correlation-coupled plate: per-channel 1D two-phase march (quality, mass flux, ΔP along each channel; parallel-channel flow split for maldistribution) driving **local h(x)** via boiling correlations (Gungor-Winterton / Kandlikar), outer-iterated with the 3D conduction field. Outputs: per-channel exit superheat, dryout-risk flags, channel-by-channel ΔP feeding the suction-line state. Most of the CHT engineering value for cold plates — **no GPU needed**. Shipped as execution epic E1. |
| **F2** | unadopted | Future coupled 3D-conduction ↔ 1D two-phase flow-network CHT plus WebGPU f32 live preview. No F2 kickoff exists. Native Vulkan f64 conduction, routed line segments, and E9 native transients shipped independently; they are not evidence that the complete F2 tier shipped. |
| **F3** | out of scope | Full 3D two-phase CFD. Research-grade; only via academic collaboration if ever. |

**v2 architecture consequences (cheap now, expensive later):**

1. A WebGPU-capable `SolverBackend` discriminator remains deferred with any future F2 proposal;
   it is not part of the current worker contract.
2. Web field solvers stay pure modules with typed-array I/O.
3. The shipped native C++20/Vulkan/ImGui application supersedes the earlier Electron/Tauri
   sidecar concept. It owns its filesystem, GPU, and native capability surfaces independently.
4. Plate data model keeps **channel topology** (not just wetted faces) so E1's per-channel march has
   geometry to walk — preserve void connectivity/labels in `PlateSimResult` rather than discarding them.

---

## 7. Ownership additions (E1 + native program, added 2026-07-05)

Full rationale and milestones: `docs/PLAN-E1-native.md`; panel designs: `docs/design/e1-plate-march.md`,
`docs/design/superseded-e2-native-program.md`, `docs/design/validation-tiering.md`. These rows extend
`ARCHITECTURE.md`'s module-ownership table for the E1 channel engine and the native (`native/`)
program. Owner and tier labels record the original delegation; current contributor rules and
the current open-source policy take precedence.

| Path | Owner | Contents |
|---|---|---|
| `src/engine/plate/channels/**` | plate agent | E1 per-channel two-phase march: `label.ts`/`geodesic.ts`/`satTable.ts`/`correlations.ts`/`march.ts`/`flowSplit.ts`/`hField.ts`/`couple.ts`. **march/split/couple/wall-flux = [F]** (thermo-critical solver internals, determinism load-bearing); **label/geodesic/satTable/correlations = [O] with [F] constant review** (well-specified pure modules, but transcription errors in correlation constants are silent). The UI consumes `types.ts` types rather than solver internals; the web engine is open source. |
| `src/engine/cycle/lineSegments.ts` | cycle agent | Distributed suction/discharge line segment march (Track B). **[F]** — thermo-critical, splices into the existing fixed two-pass in `evalCycleCore`; determinism/FD-smoothness invariants are load-bearing. |
| `src/engine/validation/**` + `validation/` goldens | validation lane | Parity gates (`parity.ts`), bench agreement metrics (`bench.ts`), golden fixtures + `goldens.test.ts`. **Spec = [F]** (defines what "validated" means publicly, cross-cutting); **impl = [O]** (tests-to-spec once anchors/gates are given). |
| `native/**` | native agent | C++20 program: CMake build (GLFW+volk+VMA+ImGui docking+ImPlot vendored, all-MIT), Vulkan f64 compute + rendering, ImGui shell, engine (cycle/lineLoss/charge/plate/channels) **native-owned since 2026-08-04** — originally transliterated from the TS engine, which is NO LONGER a golden reference: build new native work against the native gates and the native-owned fixtures, not against `src/` (§0 Amendment 2026-08-04; design-file READ compatibility is the one surviving cross-engine obligation). **contracts/frames/numerics = [F]** (frame/design-file model, CG kernels, CHT coupling loop, the native ctest battery and `native/tests/fixtures/modules/` — thermo-critical and cross-module); **ports = [O] with [F] review** (the historical transliterations, e.g. voxelizer/router/correlation ports; they stay [O] as code, but they are no longer checked against TS goldens). |

## 8. Determinism rulebook (binding, 2026-07-05)

Binding for every solver path added under E1/E2/native — not a suggestion. Full derivation:
`docs/PLAN-E1-native.md` § "Panel-synthesis corrections" and `docs/design/validation-tiering.md` §4.2.

**The governing distinction:** fixed iteration counts wherever an FD Jacobian differentiates through
the loop; data-deterministic tolerance exits are allowed only where nothing differentiates through
it. Getting this backwards is the most likely way a well-intentioned contributor silently breaks the
byte-identical determinism guarantee — treat the table below as exhaustive for the levels it names,
and default to "fixed count" for anything new that sits inside a differentiated residual.

| Level | Exit rule | Why |
|---|---|---|
| wall-flux point solve | fixed 40 bisections (safeguarded bisection on `\ln q''`) | FD-differentiated by flow-split above; smoothness + byte-determinism |
| channel march | fixed `N_z` steps (grid-derived, spec'd in input) | it's a discretization, not an iteration |
| flow-split | damped updates (0.7, ±50% clamp, floor 2%/N), fixed relative FD step (0.001), cap 12; tol-exit allowed on spread `(\max \Delta P_i - \min \Delta P_i)/\max(\overline{\Delta P}, 1 Pa) < 1e-3` | FD'd only by itself; tol-exit is data-deterministic (adopted E1 spec — `PLAN-E1-native.md` flowSplit.ts) |
| outer CHT | under-relax `\omega = 0.5` fixed on h-field, per-face h clamp [0.25×, 4×]/iter; tol-exit `Q-vector L^\infty change < 1\% \wedge \lvert \Delta T_{max} \rvert < 0.05 K`; cap = `maxOuterIterations` (default 12, clamp [2, 30]); deterministic best-iterate fallback on non-convergence | nothing differentiates through it (adopted E1 spec — couple.ts) |
| inner CG | existing (tol 1e-6, cap 5000) + fixed tolerance ladder by outer index (early outers 1e-5; final 1e-6) + warm-start from previous outer field | ~5–10× runtime cut; ladder is indexed by outer-iteration count, never by wall-clock → deterministic |
| CPU reductions | web uses ordered loops; native conduction uses fixed-shape blocks independent of worker count | byte-identity at any thread count for native conduction (D-N5) |
| GPU reductions (proposed f32 preview) | proposed fixed-shape partial sums and ordered reduction; no float atomics | device-stable determinism goal for a future preview |
| truth paths | no wall-clock or random-dependent solver decisions; preserve fixed reduction shapes across worker counts | deterministic results |

**Cross-cutting determinism scope (unchanged product promise, restated for the native program):**
the web and native engines are deterministic against themselves. Native Vulkan f64 results are
byte-deterministic per device and tolerance-compared with CPU; cross-device byte identity is not
promised. The web golden fixtures gate the web engine, and the native ctest battery gates the
native app. Cross-engine warning parity and byte-identical round trips are retired as policy;
legacy comparison code remains until its dismantlement epic. See [AGENTS.md](../AGENTS.md) for
the current determinism and validation rules.

## 9. Native adaptive Cartesian execution (E16, 2026-11-01)

Native plate input optionally selects Adaptive through the versioned discretization contract.
Absence retains the existing Uniform path. `simulatePlate` dispatches the selected method;
changing method is an authored operation, never a hidden execution fallback. Web preserves the
block but refuses Adaptive execution. Release scope is in
[e16-release-qualification.md](design/e16-release-qualification.md).

`libs/plate/adaptive_geometry` validates CAD, ownership/contact and topology, then produces a
balanced whole-cell partition and physical face patches. `adaptive_plate` assigns actual volumes,
materials, rectangle/body power, contacts and boundary data; `libs/conduction/adaptive_diffusion`
assembles the HMM cell/trace operator and performs deterministic CPU f64 CG. Geometry and
solution-driven physical regions refine between complete solves. A logical bath seal receives
its own bounded collar refinement and leak check before a reservoir is accepted.

`adaptive_channels` maps physical wetted patches to fixed flow bins. Loop/cycle caches validate
structural rebinding and hold one mesh through a complete search. The generic adaptive
transient owns actual capacities and compact source schedules; plate orchestration publishes
real fixed-mesh frames and deterministic replay. Unsupported compositions refuse explicitly.

`AdaptivePlateField` carries leaves, patch traces/heat rates, execution backend, fingerprints and
resolution/frame evidence. Legacy grid-shaped result buffers stay empty on this opted-in path.
`libs/app/plate_field_view` supplies physical probing and display sampling. The worker owns
revision/sequence-scoped preparation, progress, cancellation and publication; the UI does not
derive solver observables or reinterpret old results against a revised model. Prepared geometry
is neutral preview data, not a solved result. CAD load commands use authored geometry and history,
independently of either the manual voxel grid or the display raster.

### E16 GPU execution follow-up

`ConductionBackend::adaptiveExecution()` supplies an owned optional CSR executor, separate from
the Uniform stencil interface. `DiffusionInput.execution` is runtime ownership only and is
excluded from authored JSON and physical fingerprints. The executor uploads the actual
eliminated HMM system, runs f64 Jacobi-PCG with fixed reductions/chunks, and returns a candidate.
The shared host path certifies its true residual and reconstructs the physical field. Actual
backend/device/fallback data is published with that field. Pool/channel/loop iteration and
fixed-mesh transient/replay preserve the shared handle; a backend preference reset cannot
invalidate a retained run. The private Vulkan function table coexists with the window device;
process-global volk loading remains forbidden in conduction.
