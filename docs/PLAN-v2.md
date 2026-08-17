# Cryo Studio v2 — Implementation Plan (3D Workshop + Line-Loss Physics)

Authored 2026-07-04. Decisions of record: full 3D builder ships in v2; tube routing **coupled to physics
from day one**; 2D builder retained (both views project the same graph store); parts DB = schema +
provenance only (see `docs/legal/parts-data-legality.md`); private GitHub repo + CI in M0.
Stack rationale in `docs/research/3d-stack-2026.md`.

Updates 2026-07-04 (post-planning):
- **Renamed CryoBench → Cryo Studio** ("CryoBench" collides with a Princeton project). Repo:
  `https://github.com/jiacheng-thermetery/thermetery-cryo-studio` (private). User-visible strings and the
  design-file sentinel renamed (`app: 'cryo-studio'`; legacy `'cryobench'` files still load).
- **3D part models: generic + CC0 only.** Ship procedural/self-modeled generic lookalikes and, where
  useful, CC0-licensed HVAC part models (CC0 = public-domain dedication — commercially safe; keep a
  per-asset provenance file `assets/CREDITS.md` with source URLs anyway). No branded replicas, no CAD-
  portal downloads (see legality memo §6). This supersedes nothing — it confirms the plan's default.
- **Mentor pattern, two levels.** (a) Harness level (what the milestones use): Sonnet/Opus workers with
  the stuck-report protocol, Fable mentor via subagent + SendMessage resume — smoke-tested 2026-07-04.
  (b) API level, for future in-product/tooling use: Anthropic's **advisor tool** (beta
  `advisor-tool-2026-03-01`, type `advisor_20260301`) officially supports executor `claude-sonnet-5` +
  advisor `claude-fable-5` (Fable advisors return `advisor_redacted_result`); 1P API / Claude Platform on
  AWS only. Ready-to-run smoke script: `scripts/advisor-smoke.sh` (needs ANTHROPIC_API_KEY).
- **R508B partially usable**: worker discovered `'R508B.MIX'` produces valid low-temperature saturation
  calls (dew at 1.5 bar = 192.85 K, plausible) even though bare `'R508B'` returns Infinity and the
  critical region is broken. Future option: re-add R508B in a degraded mode (no dome above ~273 K).

Model-tier delegation (user directive): easier tasks → Sonnet/Opus subagents; contracts, thermo-critical,
solver internals, cross-module design → Fable; stuck [S]/[O] agents escalate to a Fable mentor after two
attempts with a stuck-report (what was tried, failing test, hypothesis).

---

## 1. ENGINE — Line-loss + refrigerant-charge model

### 1.1 Contract changes (`src/engine/types.ts`)

```ts
/** One refrigerant line run. Absent or zero length ⇒ v1 behavior exactly. */
export interface LineSpec {
  length: number;             // developed centerline length, m (from 3D router or manual)
  innerDiameter: number;      // m
  bendCount: number;          // fillet arcs along the route
  /** Sum of bend angles, rad. Optional refinement over bendCount (router provides it);
      when absent each bend is treated as 90°. */
  totalBendAngle?: number;
  /** Heat gain from ambient into the line, W (meaningful on suction). Default 0. */
  heatGain?: number;
}

export interface LoopLines {
  suction?: LineSpec;     // evaporator outlet → compressor suction
  discharge?: LineSpec;   // compressor discharge → condenser (or cascade HX hot) inlet
  liquid?: LineSpec;      // condenser outlet → expansion device inlet
  twoPhase?: LineSpec;    // expansion outlet → evaporator inlet
}

/** Per-component refrigerant-side internal volumes for charge inventory, m³. */
export interface ComponentVolumes { condenser?: number; evaporator?: number; }

export interface LoopSpec {
  // ... existing fields unchanged ...
  lines?: LoopLines;          // NEW, optional
  volumes?: ComponentVolumes; // NEW, optional
}

export interface LineDrops { suction: number; discharge: number; liquid: number; twoPhase: number; } // Pa
export interface ChargeItem {
  segment: 'suctionLine' | 'dischargeLine' | 'liquidLine' | 'twoPhaseLine' | 'condenser' | 'evaporator';
  volume: number; meanDensity: number; mass: number;
}
export interface LoopResult {
  // ... existing fields unchanged ...
  lineDrops?: LineDrops;                            // present iff spec had lines
  charge?: { total: number; items: ChargeItem[] };  // present iff any line/volume given
  /** Compressor-flange pressures (P1 = Pe − ΔPsuc, P2 = Pc + ΔPdis). Equal Pe/Pc when no lines. */
  P1?: number; P2?: number;
}
```

Nothing in `SystemSpec`, the worker protocol, or `PropsAPI` changes shape — optional fields pass through
structured clone; viscosity comes through the existing `props('V', ...)` pass-through (cached by
`propsCache.ts`).

### 1.2 Solver integration — ΔP inside residual evaluation, unknowns unchanged

Verified against the real code. Unknowns `[ln Pe, ln Pc]` (4 for cascade) keep their meaning as
**heat-exchanger saturation pressures** — every residual that uses pressure does so through
`TsatE/TsatC/TdewE/TbubbleC` (ε-NTU balances in `singleStage.ts`, cascade coupling in `cascade.ts`, TXV
superheat/subcooling references in `loopModel.ts`), so the index-wise residual↔unknown pairing that the
coordinate-bisection fallback depends on survives.

`evalCycleCore` gains an optional `lines?: LoopLines` parameter. **Fast path**: `lines` absent/all-zero →
existing v1 code verbatim (`P1 = Pe`, `P2 = Pc`) — guarantees the byte-identical determinism test and zero
cost for v1 designs. With lines:

1. Evaporator outlet (new state `eo`): P = Pe, T = TdewE + superheat → h_eo, s_eo, rho_eo.
2. Suction line: `ΔP_suc = lineDP(suction, mdot, rho_eo, mu_eo)`; state 1 at
   `P1 = max(Pe − ΔP_suc, 0.6·Pe)`, `h1 = h_eo + heatGain/mdot` → (P1,h1) flash. Lower rho1 → lower mdot →
   the physical capacity penalty.
3. Compressor: `compressorFlow(comp, P1, P2, rho1)` — pressure ratio becomes the physical flange ratio
   P2/P1 (reduces to Pc/Pe with zero lines; etaVolSlope behavior v1-identical).
4. Discharge line: `P2 = Pc + ΔP_dis(mdot, rho2, mu2)`; `h2s = h(P2, s1)`; `wShaft = (h2s − h1)/ηis`;
   `h2 = h1 + wShaft(1 − heatLoss)`. Discharge line adiabatic (stated in code comment).
5. State 3 unchanged at Pc (subcooling vs Tbubble(Pc) as today).
6. Liquid line: `P3' = Pc − ΔP_liq`; `h3' = h3`. If `h3 > h(P3', Q=0)` emit LIQUID_LINE_FLASH (decoration
   time, not per-residual).
7. Two-phase line: expansion discharges to `P4 = Pe + ΔP_2ph`; `h4 = h3'` (isenthalpic through expansion +
   line, lumped). Inert for TXV loops; matters for cap-tube back-pressure and charge.
8. Duties: `Qevap = mdot·(h_eo − h4)` (suction heat gain is NOT capacity), `Qcond = mdot·(h2 − h3)`,
   `Wcomp = mdot·wShaft`. New invariant: `Qcond = Qevap + Wcomp·(1 − heatLoss) + heatGain_suction`.

**mdot↔ΔP circularity**: fixed two-pass update inside `evalCycleCore` (pass 1: mdot⁰ at ΔP=0; pass 2: ΔPs
from mdot⁰, re-flash state 1, recompute mdot). Fixed pass count — NOT tolerance-driven — keeps the residual
surface smooth for the FD Jacobian (fdStep 1e-4 in ln P) and preserves determinism. Error O((ΔP/P)²). If
`ΔP_suc > 0.2·Pe` emit SUCTION_DP_EXCESSIVE (critical) rather than iterating further.

**Cap tube**: `capTubeMassFlow` gets post-line conditions `(d, L, rho3', P3', P4, subcoolEff)` with
`rho3' = D(P3', h3')`, `subcoolEff = max(0, Tbubble(P3') − T3)`. Note: the existing cap-tube test recomputes
the correlation from `(loop.Pc, loop.Pe)` — it stays green only because its spec has no lines; new tests
assert the primed form.

**CycleCore additions**: `P1, P2, hEvapOut, TevapOut, lineDrops?, suctionHeatGain`. `report.ts` copies
lineDrops/P1/P2 into LoopResult and calls the charge module once at the solved point.

### 1.3 Correlations (`src/engine/cycle/lineLoss.ts` — pure, no CoolProp imports)

```ts
export function churchillF(Re: number, relRough: number): number;
export function singlePhaseDP(mdot: number, line: LineSpec, rho: number, mu: number): number;
export function twoPhaseDP(mdot: number, line: LineSpec,
  rhoF: number, rhoG: number, muF: number, muG: number, x: number): number;
export function ziviVoidFraction(x: number, rhoG: number, rhoF: number): number;
export function ziviMeanDensity(x: number, rhoG: number, rhoF: number): number;
```

- Single-phase: Darcy–Weisbach, `Re = 4·mdot/(π·μ·D)`, **Churchill 1977** friction factor (single smooth
  laminar→turbulent expression — no branch discontinuity, Newton-friendly), roughness ε = 1.5e-6 m
  (drawn copper).
- Bends as equivalent length: `L_eq = L + 15·D·(totalBendAngle/(π/2))`, fallback `15·D·bendCount`.
  Crane TP-410 gives Le/D ≈ 12–16 for r/D ≈ 3–5 — exactly the router's fillet regime. Equivalent length
  rides the same friction factor so bend losses scale with Re.
- Two-phase line: homogeneous equilibrium model (ρ_h harmonic in quality; McAdams viscosity), then
  Darcy/Churchill on the mixture. Defensible: line is short, downstream of expansion (well-mixed,
  moderate-high quality), smooth/closed-form. ±30% accuracy class — emit TWO_PHASE_DP_APPROX (info) when
  ΔP_2ph > 2%·Pe. Lockhart–Martinelli deferred to v3 (named in comment).
- Charge void fraction: **Zivi (1964)** `α = [1 + ((1−x)/x)·(ρg/ρf)^(2/3)]⁻¹`. Liquid holdup dominates
  inventory error; homogeneous over-predicts void/under-predicts mass; Zivi is the standard closed-form
  choice. Both exposed; Zivi used.
- Blend viscosity fallback: try/catch(PropsError) → fixed representative values (vapor 12 µPa·s, liquid
  200 µPa·s) + LINE_VISCOSITY_FALLBACK info warning. Never NaN.

### 1.4 Charge inventory (`src/engine/cycle/charge.ts`)

Decoration-time only (from `report.ts` at the solved state):

- Lines: `V = (π/4)·ID²·length`. Suction at mean of (Pe,eo) and (P1,1) densities; discharge at (P2,h2);
  liquid at (Pc − ΔP_liq/2, T3). Two-phase line: `ρ̄ = ziviMeanDensity(x4, ρg(Pe), ρf(Pe))`.
- Evaporator volume: mean liquid fraction via 20-point quadrature of `1 − α_Zivi(x)` over x ∈ [x4, 1]
  (linear-quality-with-length ⇒ uniform flux, stated). Condenser: three zones (desuperheat / condensing /
  subcooled) weighted by per-zone enthalpy change, Zivi in the wet zone.
- Excluded and documented: compressor shell gas, oil-dissolved refrigerant, receiver/accumulator.

### 1.5 Tests

Must stay green unchanged: all 146 v1 tests (the byte-identical determinism test enforces the fast path).

New `lineLoss.test.ts` (pure, hand-calculable): churchillF vs 64/Re at Re=500 ±2%; Re=1e5 → f ≈ 0.0180 ±3%
(Blasius); Hagen–Poiseuille laminar DP to 0.5%; zero length → 0; 4×90° bends add exactly 4·15·D;
Zivi hand case x=0.5, ρg/ρf=0.05 → α=0.8805; ziviMeanDensity monotonic/bounded; twoPhaseDP monotonic in x.

New `lineLossIntegration.test.ts` (real WASM via the test adapter): zero-length lines JSON-identical to
no-lines spec; R134a 6 m × 10 mm suction line → mdot and Qevap strictly decrease, reported drop matches
hand Darcy at the solved state ±2%; 50 W suction heat gain → energy invariant ±0.2% and discharge T rises;
15 m liquid line at 0.2 K subcool emits LIQUID_LINE_FLASH; cap tube satisfies correlation at (P3′,P4);
cascade with lines on both loops converges deterministically.

New `charge.test.ts`: liquid-line mass = ρAL exact; Zivi mass > homogeneous mass > all-vapor mass;
evaporator inventory decreases with inlet quality; total = Σ items.

---

## 2. 3D WORKSHOP ARCHITECTURE

### 2.1 Module layout

```
src/ui/workshop/
  WorkshopView.tsx            default export for ViewHost lazy(); Canvas + panels + HUD
  workshop.css
  scene/    WorkshopScene.tsx (bench/lights/grid) · PartsLayer.tsx · TubesLayer.tsx ·
            CameraRig.tsx (OrbitControls + presets) · PartGizmo.tsx (PivotControls)
  parts/    registry.ts (PartVisualRegistry — THE art swap boundary) · ports.ts (PORT_ANCHORS) ·
            procedural/ (7 part meshes)
  tubes/    routeMath.ts (pure) · ArcCurve3.ts · defaultRoute.ts · gauges.ts · TubeMesh.tsx ·
            TubeInspector.tsx
  hud/      HudPanel.tsx · PhHud.tsx (reuses results/PhDiagram) · LiveReadouts.tsx
  bindings/ liveValues.ts · segments.ts
  picking/  bvh.ts (three-mesh-bvh install + boundsTree lifecycle)
  materials/ index.ts (factory = TSL/WebGPU seam) · tempScale.ts (pure T→color)
```

`AppView` gains `'workshop'`; ViewHost adds the lazy import; TopBar gets the tab (same error-boundary
pattern).

### 2.2 Workshop sub-store (`src/store/workshopStore.ts`)

```ts
export interface PartTransform { position: [number, number, number]; rotationY: number; }
export interface TubeRoute {
  waypoints: [number, number, number][]; // INTERIOR waypoints; endpoints derive from ports
  gaugeId: string;
  autoRouted: boolean;
}
export interface WorkshopStore {
  transforms: Record<string, PartTransform>;
  routes: Record<string, TubeRoute>;
  selected: { kind: 'part' | 'tube' | 'waypoint'; id: string; waypointIndex?: number } | null;
  setTransform(nodeId: string, t: PartTransform): void;
  setRoute(edgeId: string, r: TubeRoute): void;
  select(sel: WorkshopStore['selected']): void;
  syncToGraph(nodes: PartNode[], edges: PartEdge[]): void; // seed defaults, drop orphans
}
```

Sync: `useAppStore.subscribe` (shallow on [nodes, edges]) installed by WorkshopView on mount →
`syncToGraph` (edge deleted in 2D → route pruned; new nodes → bench-grid auto-placement; new edges →
defaultRoute seeds). Persistence: `serializeDesign` → version 2 adding `workshop: { transforms, routes }`;
`loadDesign` accepts v1 (workshop regenerates) and v2 (sanitize: finite vectors, known gaugeIds, drop
orphan routes). appStore.ts changes are contracts-tier.

### 2.3 Part visuals — the swap boundary

`registry.ts` maps `PartKind → PartVisual { Component, ports, footprint }`. v2.0 ships `procedural/`
(cylinder+dome compressor, finned-slab condenser, etc.); a later glTF pass replaces only `Component` per
kind; `ports` stay data-driven in `ports.ts` so routing is unaffected by art swaps.

### 2.4 Ports / anchors

`ports.ts` anchors in part-local space; world pose = part Matrix4 × local. Port id namespace **is** the 2D
handle namespace (PART_PORTS) — edges bind without translation. Mandatory straight lead-out
`max(2·minBendRadius, 30 mm)` at every port before the first fillet.

### 2.5 Selection / inspector reuse

Part click → `appStore.setSelectedNode` → existing `Inspector.tsx` renders in the workshop right panel
(store-driven, view-agnostic). Tube click → new `TubeInspector`. Workshop selection in
`workshopStore.selected`, part selection mirrored to `appStore.selectedNodeId`.

### 2.6 P-h HUD + live values

`PhHud.tsx` reuses `PhDiagram` (props all available from the store) in a collapsible overlay; bring
`results.css` `rv-ph-*` styles along. `liveValues.ts`: `LoopResult.loopId === compressor node id`
(verified); segments — discharge shows point '2', liquid '3', twoPhase '4', suction '1' (gradient e.g.
Te+SH → T1). Part tints: condenser '2'→'3', evaporator '4'→'1'. `cycleStale` desaturates paint + badge.

### 2.7 Risks addressed

- **R3F Canvas vs raw-three PlateLab**: one view mounted at a time; both dispose promptly on unmount;
  React 19 StrictMode double-mount is dev-only noise. **Single three instance mandatory** (lockfile audit
  when adding R3F/drei).
- **zustand + R3F**: per-frame data via transient `subscribe` into refs/uniforms; store `set()` only at
  interaction boundaries (drag end, gauge change). PartsLayer selects id/kind lists shallowly; 3D positions
  come from workshopStore.
- **Bundles**: `manualChunks: { three: ['three'], r3f: ['@react-three/fiber','@react-three/drei','three-mesh-bvh'] }`
  → PlateLab and Workshop share one three chunk. Member-level drei imports. CI bundle budget: workshop
  chunk (excl. shared three) < ~350 kB.
- **Renderer**: WebGLRenderer default in v2.0; `workshopRenderer: 'webgl'|'webgpu'` flag (URL param +
  setting); materials factory + pure tempScale.ts make the TSL migration one-module. Flip default in v2.x
  after field validation.

---

## 3. TUBE ROUTER

### 3.1 Data model

Per edge in `workshopStore.routes`: interior waypoints + gaugeId + autoRouted. Endpoints always derive from
port poses — tubes never dangle; moving a part re-terminates automatically. `gauges.ts`: soft-copper ACR
presets (1/4, 3/8, 1/2, 5/8, 3/4, 7/8: od, wall, minBendRadius ≈ 3.5·od) — hand-authored typical values
with provenance comments.

### 3.2 Path construction (`tubes/routeMath.ts` — pure)

```ts
export interface PortPose { position: Vector3; direction: Vector3; }
export interface RouteInput {
  start: PortPose; end: PortPose; waypoints: Vector3[];
  minBendRadius: number; leadOut: number;
}
export interface BendInfo { vertex: Vector3; angle: number; radius: number; ok: boolean; }
export interface RouteGeometry {
  curve: CurvePath<Vector3>;   // LineCurve3 straights + ArcCurve3 fillets
  developedLength: number;     // Σ shortened straights + Σ r·θ (exact/analytic)
  bends: BendInfo[]; bendCount: number; totalBendAngle: number;
  violations: { waypointIndex: number; requiredRadius: number; achievedRadius: number }[];
}
export function buildRoute(input: RouteInput): RouteGeometry;
```

Polyline = [portA, portA + dirA·leadOut, ...waypoints, portB + dirB·leadOut, portB]. At each interior
vertex with turn angle θ: tangent setback `t = r·tan(θ/2)`; if t exceeds half of either adjacent segment,
clamp r to the feasible max and record a violation (geometry stays valid; physics still gets a length; UI
paints red). Exact circular ArcCurve3 (center = vertex + bisector·r/cos(θ/2), θ = turn/deflection angle —
equivalently r/sin(interiorAngle/2); consistent with setback t = r·tan(θ/2)) ⇒ analytic developedLength.
θ < 2° ⇒ no bend. Sweep: `TubeGeometry(curve, ceil(length/od)·2 clamped [16,400], od/2, 12)`.

### 3.3 Interaction

- Picking via three-mesh-bvh acceleratedRaycast; boundsTree rebuilt on geometry swap, disposed after.
- Waypoint drag: drei PivotControls; onDrag rebuilds curve+geometry imperatively per frame; onDragEnd
  commits (`autoRouted: false`).
- Double-click tube inserts waypoint at nearest segment; Delete removes selected interior waypoint.
- Connect gesture (click port A → click port B) calls the existing `appStore.onConnect` — single source of
  connection truth with the 2D builder. Deleting a tube = deleting the edge.
- `defaultRoute.ts`: lead-outs + one/two-elbow axis-aligned dogleg at tube-deck height, segment lengths
  ≥ 2× fillet setback; regenerated on part move while autoRouted.

### 3.4 Validation

Min-bend violations painted red + listed in TubeInspector + compile warning string; they don't block
simulation. **Tube–part / tube–tube collision detection explicitly out of scope for v2.0** (noted in UI).

### 3.5 Writeback to the engine

```ts
// graphTypes.ts (contract rev — deliberate, minimal)
export interface PartEdgeData extends Record<string, unknown> { line?: LineSpec; }
export type PartEdge = Edge<PartEdgeData>;
```

Route commit → debounce 300 ms → `appStore.setEdgeLine(edgeId, { length, innerDiameter: od − 2·wall,
bendCount, totalBendAngle })` (sets cycleStale). `compileGraph` records which edge covered each hop and
assigns `LoopSpec.lines`: comp→rejecter = discharge, rejecter→expansion = liquid, expansion→absorber =
twoPhase, absorber→comp = suction (valid loops are exactly these four hops; cascade maps identically).
Edges without `data.line` → engine v1 path — 2D-only users unaffected. `loadDesign` gains
`sanitizeEdgeLine` (finite positive numbers or drop) — mandatory, since `isEdgeLike` currently passes
arbitrary extra props (NaN-injection risk).

Tests: `routeMath.test.ts` — straight A→B length = |AB| + 2·leadOut, 0 bends; L-shape 1 m + 1 m, r=50 mm →
developedLength = 2 − 2·0.05 + (π/2)·0.05 exactly; collinear waypoint adds no bend; hairpin clamps radius +
reports violation; curve.getLength() vs analytic ±0.5%; <2° bends excluded. `compile.test.ts` — line specs
assigned by segment role (single + cascade hot-side hop = discharge); absent line data ⇒ lines undefined.

---

## 4. MILESTONES (tiers: [S]=Sonnet, [O]=Opus, [F]=Fable)

Escalation: acceptance tests up front; [S]/[O] two attempts → stuck-report → Fable mentor amends spec or
takes over. Contract files (`types.ts`, `appStore.ts`, `graphTypes.ts`, `compile.ts`, `loopModel.ts`) and
`npm install` are [F]-only.

**M0 — Repo, CI, docs (≈0.5 d)**: private GitHub repo + push [S]; `.github/workflows/ci.yml` (Node 22,
npm ci → typecheck → lint → vitest → build, cache, bundle-size step) [S]; legality memo committed [S];
`docs/ARCHITECTURE-v2.md` [O].

**M1 — Engine line-loss + charge (≈2–3 d)** — gate: all v1 tests + new suites green.
types rev [F]; lineLoss.ts + tests [O, F reviews constants]; evalCycleCore two-pass integration [F,
thermo-critical]; singleStage/cascade pass-through + cap-tube priming [F]; charge.ts + report decoration
[O]; warnings [S]; integration tests [F spec + O fill].

**M2 — Workshop skeleton (≈3–4 d)** — gate: place/move/rotate parts over the live graph; sync tested.
deps + manualChunks + single-three audit [F]; workshopStore + syncToGraph + serialize v2 + tests
[F design/O tests]; WorkshopView/Canvas/bench/wiring [S]; registry + ports + 7 procedural meshes [S];
selection/Inspector reuse + part gizmos [O].

**M3 — Tube router (≈3–4 d)** — gate: routed lengths flow into LoopSpec.lines and change solve results.
routeMath + ArcCurve3 + tests [F]; gauges [S]; TubeMesh + bvh [O]; defaultRoute + re-route on move [O];
waypoint gizmos/add/remove [O]; graphTypes PartEdgeData rev + setEdgeLine + loadDesign sanitization +
compile mapping + tests [F].

**M4 — Live physics in 3D (≈2–3 d)** — gate: run from workshop; tubes/parts painted; HUD live.
segments + liveValues [O]; temp/pressure painting via materials factory [O]; PhHud + LiveReadouts (charge,
stale badge, Run) [S]; transient-update audit [O, F review].

**M5 — Parts-DB schema + hardening (≈2 d)**:
`src/data/partsdb/schema.ts` + `docs/parts-db/schema.md` — `PartRecord { id, category, manufacturer?,
model?, params }` (category-discriminated params mirroring CompressorParams/CondenserParams/EvaporatorSpec/
cap-tube geometry + internalVolume) + `provenance { sourceUrl, datasheetTitle, retrievedAt, license,
confidence: 'datasheet'|'derived'|'estimated' }`; validators; **no real data shipped** [F schema, O field
research]. WebGPU flag spike + TSL-seam doc [O]. Perf/bundle pass + CI budget [S].

---

## Flags — where v1 code touches the assumptions

1. mdot↔ΔP must be a fixed-pass update — FD-Jacobian smoothness (fdStep 1e-4 in ln P) + byte-identical
   determinism test.
2. `pressureBounds` clamps Pe near the EOS floor; `P1 = Pe − ΔP_suc` can undercut it — clamp P1 ≥ 0.6·Pe +
   warn instead of letting CoolProp throw mid-Newton.
3. Existing cap-tube test recomputes from (Pc, Pe) — green only while its spec has no lines.
4. `loadDesign`'s `isEdgeLike` passes arbitrary extra edge fields — sanitization mandatory with
   `edge.data.line`.
5. ARCHITECTURE.md ownership table needs a workshop row; contract/npm-install discipline preserved.
6. PhDiagram depends on results.css classes — HUD must import/lift those styles.
7. `LoopResult.loopId === compressor node id` — verified in compile.ts; safe for live binding.

## Critical files

- `src/engine/types.ts` · `src/engine/cycle/loopModel.ts` · `src/store/appStore.ts` ·
  `src/ui/builder/compile.ts` · `src/store/graphTypes.ts`

---

## North Star & Simulation Roadmap (added 2026-07-04, user decision)

**The moat: conjugate heat transfer of the evaporator/cold-plate region + faithful suction/discharge
line hydraulics, in an accessible tool.** Full GPU-strategy evaluation: `docs/research/gpu-strategy.md`
(three-lane decision: browser → WebGPU f32 preview → desktop shell + native f64 compute sidecar).
Reference hardware: AMD RX 6800M (RDNA2, 12 GB, ~384 GB/s — CHT solvers are bandwidth-bound, so the
GPU win is 15–30× per CG iteration).

Fidelity ladder (each level ships value; later levels never invalidate earlier ones):

> **Naming note (added 2026-07-10):** these are physics-fidelity tiers (F0–F3), distinct from the
> execution epics (E1, E2, E3...) tracked in `PLAN-E*-kickoff.md`. F1 shipped as execution epic **E1**
> (`docs/design/e1-plate-march.md`) — same thing, consistent numbering. F2 and F3 below are NOT the
> same as the completed execution epics **E2** (native app, `docs/design/e2-native-app-status.md`) or
> **E3** (native GUI parity, `docs/design/e3-native-parity.md`) — they only happen to share a digit.
> F2/F3 have no kickoff plan; nothing below has shipped beyond F1.

- **F0 — shipped (v1):** 3D solid conduction FDM, uniform manual h, fixed Tsat from the cycle solve.
- **F1 — correlation-coupled plate (v2.x, CPU f64):** per-channel 1D two-phase march (quality, mass
  flux, ΔP evolve along each channel; parallel-channel flow split solved for maldistribution) driving
  LOCAL h(x) via boiling correlations (Gungor-Winterton / Kandlikar), outer-iterated with the 3D
  conduction field. Outputs that matter at the bench: per-channel exit superheat, dryout-risk flags,
  channel-by-channel ΔP feeding the suction-line state. This is most of the engineering value of
  "CHT" for cold plates and needs no GPU. **Shipped as execution epic E1.**
- **F2 — the moat (v3):** coupled 3D-conduction ↔ 1D two-phase flow-network CHT at engineering
  precision, GPU-accelerated: WebGPU f32 for live interactive preview (drag a heat source, watch the
  field re-converge), native sidecar (HIP/Vulkan, f64) for truth runs and transient sims (pull-down,
  load steps). Preview results always visually badged as preview; the engineering number always comes
  from the f64 path. Suction/discharge line model graduates from lumped ΔP (M1) to distributed
  segments (ΔP + heat gain per routed segment). **Not started; no kickoff plan exists.**
- **F3 — out of scope:** full 3D two-phase CFD. Research-grade; revisit only via academic
  collaboration if ever.

Architecture consequences pulled INTO v2 (cheap now, expensive later):
1. Worker protocol gains a `SolverBackend` discriminator ('wasm-cpu' | 'webgpu-preview' |
   'native-sidecar') when M5's WebGPU spike lands — solvers swappable without UI changes.
2. Field solvers stay pure modules with typed-array I/O (already true) — the sidecar implements the
   same protocol over IPC.
3. Desktop shell (Electron or Tauri) is promoted from "maybe" to a **planned v2.x deliverable** —
   same codebase, pinned Chromium, elevated WebGPU limits, `powerPreference: 'high-performance'`,
   filesystem access for STL/STEP, and the mount point for the sidecar.
4. Plate data model keeps channel topology (not just wetted faces) so E1's per-channel march has
   geometry to walk — voxelizer already flood-fills distinct internal voids; preserve void
   connectivity/labels in PlateSimResult rather than discarding them.

## Licensing & IP posture (added 2026-07-04, user decision)

- Everything is **proprietary / all rights reserved** for now (private repo; LICENSE file states it).
- The **2D frontend may be open-sourced later**; engine, 3D workshop, and CHT solvers stay closed.
- Boundary discipline so a future split is a repo split, not surgery: potential-OSS surface is
  `src/ui/builder/`, `src/ui/results/`, `src/store/graphTypes.ts` + the type-only engine contracts
  they consume. New code in those directories must not import engine internals beyond
  `src/engine/types.ts` (types only). Solver knowledge (correlations, numerics, tuning constants)
  never lives in UI files.

## Amendment 2026-07-05 — collision avoidance + detection (v2.1, supersedes §3.4's out-of-scope note)

Shipped in `src/ui/workshop/tubes/collision.ts` (+ defaultRoute/routeSync/workshopStore wiring):
- **Avoidance (auto-routes)**: part obstacle AABBs (rotation-hulled footprints, bench-seated) steer the
  deck traverse via plan-view corner detours (cheaper side, recursive, depth-bounded); direct low routes
  that would pierce a box escalate to the dogleg first. Inflation = tube radius + 20 mm clearance.
- **Detection (all routes)**: sampled centerlines tested tube-vs-part (own endpoints excluded — riser
  blockers can only be fixed by moving the part) and tube-vs-tube (min segment distance < Σradii + 5 mm; pairs sharing an endpoint part are exempt — manifold convergence is by design).
  Results live in `workshopStore.collisions` (structural no-op setter — loop-safe), paint the offending
  tube with the danger material, and list in the TubeInspector with named parts.
- Still out of scope: avoidance for manual routes (user geometry is never rewritten) and part-vs-part.

## Amendment 2026-07-10 — E5 adopted: contact resistance (IHS + TIM); E6 stubbed

E1–E4 (execution epics) are all CLOSED; see each epic's own status doc under `docs/design/`.
**E5 ACTIVE**: `docs/PLAN-E5-kickoff.md` adopted same day — engine-side IHS/TIM
contact-resistance modeling for `HeatSourceRect` loads (α/β: decoration-time-only
junction/case temperature reporting, no solver changes; γ: solve-for-power under a Tj limit).
Uses Greek-letter phase tags (α/β/γ) rather than another Latin letter — see that doc's naming
note for why.
**E6 kickoff DRAFTED (same day, stub → full plan)**: `docs/PLAN-E6-kickoff.md` — inverse HVAC
system identification (fit the forward cycle solver to one measured operating point, then read
charge off `computeCharge()`; cap-tube length as a multiplicative interval). Scoped to α–ε
(fit core / charge read-off / higher tiers / native parity / bench Cd calibration, ~25–30
agent-days) with decisions D-E6-1..8 answering the stub's Q-E6-1..4. Status: DRAFT, pending
user sign-off.

## Amendment 2026-07-10 — plate solve parallelism (perf/plate-parallel)

Root-caused "only ~2 threads busy during a plate solve": the conduction `ThreadPool` spawned
and joined fresh `std::jthread`s on every `parallelFor` call (~7×(N−1) create/join cycles per
CG iteration around µs-scale bodies). It is now a genuinely persistent pool (workers spawned
once per solve, dispatched via a C++20 atomic epoch; D-N5 partition/reduction shapes unchanged
⇒ byte-identical at any thread count, no width cap; the review also caught and fixed a
workless-worker republication race and a ctor-exception hang before merge). And the
parity-gated GPU-f64 Vulkan CG backend — previously constructed only by tests/cryoparity — is
wired into the app's HEADLESS paths: `SolverThread` accepts a preference or an injected
backend, `--plate-backend gpu` runs the sync+async plate flow on ONE shared GPU context
(SKIP=125 without a device), new `gpu::plate_async_gpu` ctest. The WINDOWED shell deliberately
keeps the CPU engine: creating the conduction Vulkan context volkLoad*s the process-GLOBAL
dispatch tables the live GpuWindow is rendering through (the workshop_renderer.hpp
constraint; adversarial review 2026-07-10) — in-app GPU solves unlock only after the
conduction context moves to per-context dispatch (VolkDeviceTable, the in-tree VMA pattern),
recorded as the follow-up in e2-native-app-status.md. Details + measurements:
`docs/design/e2-native-app-status.md` Amendment 2026-07-10. Reference numbers: `plate::system`
18.26 s → 2.7–4.9 s (3.7–6.8×, spread = laptop power/boost state); full plate ctest label
278.6 s → 44.5 s (6.3×); the cpu-evap 3-body import at 1 mm (1.38 M-cell bbox, 239 k solid)
solves E0 in ~0.4 s on either engine — the threaded CPU CG now sits at the box's memory
bandwidth, so the GPU's ~5× advantage (gate-c2-audit.md row 7) shows on larger active sets
and multi-solve E1/flooded runs, not single small solves. Multi-GPU was evaluated and
REJECTED: a 7-point-stencil CG at ≤100M cells is bandwidth-bound on ONE device; splitting it
across GPUs adds per-iteration halo exchange over PCIe that erases the gain, and the second
device on the reference box is a far slower iGPU (the deterministic device pick already
prefers the discrete one). Still open (recorded, not started): device-resident-across-outers
GPU buffers (v3alpha-native-app.md §3.2), parallel `assemble()`, web-side WASM-threads/WebGPU
lanes (docs/research/gpu-strategy.md).

Amendment 2026-07-05: E1/E2 execution plan adopted — see docs/PLAN-E1-native.md (E2 delivery pivoted
from Electron+sidecar to a native C++/Vulkan/ImGui application).

## Amendment 2026-07-15 — E7 kickoff DRAFTED: non-cycle Plate Lab cooling modes

**E7 kickoff DRAFTED**: `docs/PLAN-E7-kickoff.md` — non-cycle Plate Lab cooling (LN2 pot +
dry-ice/IPA bath as a new `wettedMode: 'bath'` reusing the E4 flooded machinery; single-phase
waterblock channels; per-rect TEC/Peltier stage; Plate Lab UI + parametric preset designs),
milestones α–δ, decisions D-E7-1..17, open questions Q-E7-1..5. Status: DRAFT, pending user
sign-off (adversarial plan review in progress). Independent of E6.

## Amendment 2026-07-16 — E7 scope extension: ε (two-phase immersion baths) + ζ (supercritical channels)

**E7ε/ζ ADDED** (user-directed, mid-epic): ε — two-phase immersion baths (Novec 649 / FC-72
dielectrics + two-phase water) as bath-family extensions: `loop: open|closed` discriminant,
CoolProp-first fluid registry with cited-table fallback, sub-ambient pressure semantics
(**resolves Q-E7-1 as (a)** — pumped pots + 5 kPa vacuum water baths expressible). ζ — sCO2
supercritical channels riding the β enthalpy-state march: dense deterministic property table +
Jackson property-ratio closure + deterioration/pseudo-critical warning set, always
EXPERIMENTAL-tagged. Decisions D-E7-22..29; epic estimate 27–34 → ~36–46 agent-days. ε engine
may start off the α base; ε.4 (UI) requires the δ-bath lane merged; ζ requires β merged.

## Amendment 2026-07-16 — Phase 2 (post-E7): native viz parity + demos/presets
**Landed on `e7/integration`** (two lane merges): native Plate Lab CAD-surface preview + below-plate
orbit (`fix/native-platelab-viz` — closes the native viz-parity gap, new `cryostudio::render3d`
gate), and two Thermetery user-authored cycle demos + four E7 mode-showcase design presets
(`feat/demos-presets` — novec-immersion / water-vacuum-bath / tec-cold-plate / sco2-block, both
engines, app-path solved). Evidence + recorded deviations: `docs/design/e7-noncycle-status.md`
"Phase 2" section.

## Amendment 2026-07-16 — E5 COMPLETE + section-slice/streamlines
**E5 (contact resistance: IHS + TIM) is COMPLETE** — α (decoration-only R″, 2026-07-10) + β
(provenanced materials table + per-source stack calculator, merged `a712e7c`) + γ (D-E5-6
solve-for-power engine, merged `6408bf6`) + γ-UI (solveFor UI + app-path threading, merged
`8fa8d02`); every D-E5-5 adversarial-review gate passed and dispositioned
(docs/design/e5-contact-status.md, incl. the epic-close section). **Also landed this round:** the
section-slice viewer + heat-flux streamline overlay (user-supplied cowork patch, adapted +
hardened, both engines, cross-engine byte-parity gated; merged `2c9f811`) — dispositions in
e7-noncycle-status.md.

## Amendment 2026-07-17 — E8 adopted: meshed IHS (spreading-resolved contact stacks)

The E5 plan's scheduled precision spike ran and was adversarially verified
(`docs/research/e5-contact-precision-memo.md`): at the user's real operating point (150 W per
8-core CCD, user-provided) the lumped-R″ decoration overstates a Threadripper CCD junction by
+17–24 K — the 1-D IHS charge is largely fictitious once lateral spreading is resolved. Its
Option (A) is adopted as **E8**: `docs/PLAN-E8-kickoff.md` (decisions D-E8-1..8, milestones
α engine / β UI+presets) — a single procedural copper slab fused at voxelization through the
EXISTING pipeline (zero solver changes), split-TIM decoration with the geometric-cone spread
ratio, presets migrated to the meshed representation with the Threadripper default corrected
to 1400 W (user directive). Gate α anchors the feature to the memo's independently-reproduced
reference numbers.

## Amendment 2026-07-17 — E8 COMPLETE: meshed IHS

**E8 (meshed IHS — spreading-resolved contact stacks) is COMPLETE.** The E5 precision memo
(adversarially verified) found the shipped lumped-R″ contact model overstates a Threadripper CCD
junction by +17–24 K at the user's real 150 W-per-CCD operating point because lateral IHS spreading is
unresolved; E8 adopts the memo's Option A — a single procedural copper IHS slab fused at voxelization
(zero solver changes), split-TIM decoration with a clamped geometric-cone spread ratio, and presets
migrated to the meshed representation with the Threadripper default corrected to 1400 W (user
directive). α (engine + contracts + persistence, merged `29c92fd`) and β (UI + presets + calculator,
merged `2147c64`) both passed their D-E8-9 adversarial-review gates, and the full post-merge battery is
green (web `npm test` 1759/1759, `goldens:check` 30/30 with `validation/` byte-frozen, native
`ctest -E gpu` 149/149). Epic-close evidence + the milestone→commit chain: `docs/design/e8-ihs-status.md`
"E8 epic close" section.

## Amendment 2026-07-17 — E8γ: wetted-mode restriction lifted + EOS-only sat tables

**E8 reopened same day for a γ phase, now COMPLETE** (merged `57551b4`). A user rig — the
R404A/R1150 cascade design's CPU pot, pool state from the cycle result, meshed Threadripper IHS —
refused on the D-E8-2 mode guard AND on `buildSatTable('R1150')` (CoolProp 6.6.0 has no
ethylene transport correlations; every row dropped). γ lifts D-E8-2 for ALL wetted modes via the
load-face-region exclusion (`collectBoundaryFaces baseLayers` — slab faces + the original base
plane are never wetted, never ambient; the wetted set is provably the no-slab set index-shifted),
pins the flooded level datum + charge free-volume to the plate (not the slab), retires
`IHS_WETTED_MODE_UNSUPPORTED`, and adds `buildSatTable` column modes (`'eos'` softens
transport columns like sigma; flooded prep only — channels/bath stay `'full'`), generalizing the
E7ε Novec 649 finding. Decisions D-E8γ-1..5 in `docs/PLAN-E8-kickoff.md`; 2-lens adversarial
review PASS (0 BLOCKER/0 MAJOR; 2 MINOR + 3 NOTE fixed `7e0fd15`, 2 residuals recorded).
Battery: web 1771/1771, `goldens:check` 32/32 (30 prior byte-untouched), modules 55/55, string
manifest 145 both engines, native `ctest -E gpu` 149/149.

## Amendment 2026-07-27 — cap-tube suction-line HX: plumbing landed, physics deferred

**Native-only cap-tube suction-line heat exchange (`lengthHX`) plumbing landed on branch
`claude/captube-hx-plumbing`; the physics factor is deferred.** Optional
`ExpansionCapTube.lengthHX` is plumbed native-only end-to-end (contracts, design-file
round-trip, compile bridge, inspector UI); the open-core exception is recorded in
`CLAUDE.md`/`AGENTS.md`. A multi-fleet adversarial review (three verifier panels per material
claim) plus primary-source verification against the licensed 2014 ASHRAE Handbook found the
π3 = 1-anchored Wolf & Pate factor invalid: (1) the level of one extracted π-group is
non-identified (absorbed in the 0.07602 lead coefficient; fitted band spans only 1.133x;
ASHRAE's own method anchors at a reference configuration with L_hx = 1524 mm and its Example 5
applies ×1.018 where the π3 = 1 anchor gave ×1.788); (2) the term modeled only the liquid-side
boost — the suction-side penalty was absent and the superheat closure moved the wrong way;
(3) the golden cap-tube case stops converging beyond ~3 cm of HX length. Decision of record:
"Recorded, accepted: physics deferred — capTubeMassFlow ignores lengthHX (bit-exact adiabatic
at every value); results with lengthHX > 0 carry CAPTUBE_HX_UNMODELED (native-only registry
entry); kPi3HxLengthExponent retained, primary-verified, for a future effectiveness-model
rebuild validated against Handbook Examples 5/6." Rebuild kickoff drafted:
`docs/PLAN-E10-kickoff.md` (DRAFT, pending sign-off).
Battery: native ctest 169/169 (dev-w64devkit-full, gpu label local); web untouched (no web
file in the change; no web gate reads `CLAUDE.md`/`AGENTS.md`).

## Amendment 2026-07-27 — E10α: SLHX ε-NTU model live (native-only)

**E10α closed same day it was adopted.** The cap-tube suction-line HX (`lengthHX`) is now
MODELED: a signed counterflow ε-NTU closure inside `evalCycleCore` (single provisional
`kSlhxUAPerMeter = 1.5 W/(K·m)`; β calibrates against ASHRAE Handbook Example 5) heats the
suction gas and subcools the tube inlet; capacity gains the duty through h4; `CAPTUBE_HX_APPROX`
replaces `CAPTUBE_HX_UNMODELED`; `qSuctionHX`/`TevapOut` surface presence-gated. Three α
amendments recorded in `docs/PLAN-E10-kickoff.md` (signed duty replacing the max(0,·) clamp —
the clamp put a Newton-hostile kink at the counterflow pinch; correlation-facing subcool — the
empirical 0.1/K lever stays condenser-referenced to avoid double-leverage and preserve
∂r2/∂SH monotonicity; structural gates replacing naive direction gates — measured equilibrium
redistribution dominates per-mechanism directions). Known α regime limit recorded: long L_hx on
strongly forward rigs fail-honestly refuses with NEGATIVE_SUPERHEAT_LIMIT (flooded-exit regime
deferred). Absent ⇒ byte-identical held (no engine-version bump; goldens untouched).
Adversarial gate review: see the α-close commit message. Battery: native ctest 169/169
(dev-w64devkit-full); web untouched.

## Amendment 2026-07-28 — E10 β+γ: SLHX validated fail-closed; epic CLOSED

**E10 closes** (user directive "proceed with both beta and gamma"; status table
`docs/design/e10-slhx-status.md`). β: the D-E10-4 gate landed re-targeted per amendment B1 —
the adiabatic base correlation is ~4× low at the Example-5 geometry (L/D = 4000; recorded,
out of scope) and A2 makes UA′ unidentifiable from flow data, so `cryostudio
--check-slhx-validation` (ctest `cryostudio::slhx_validation`, PASS_REGULAR_EXPRESSION)
fail-closes on the PRIMARY source instead: Wolf & Pate Eq.(5) @ Example 5 (+13.9% vs the
10.5 kg/h four-chart-read product, inside ±16% = their ±10% ⊕ chart-read noise) and Eq.(6) @
Example 6 (+5.2%, the π11-free convention anchor) with 0.5% regression pins, Figure-61 shape
ratios, the shipped ε-chain bounds (flow ratio 1.0342 ∈ [1.0, 1.10]; the A2-rejected
composition measures ×2.11), envelope self-checks, and the Domanski & Didion sign structure
recomputed with CoolProp (R717/R32 negative, six canonical gainers positive).
`cycle_slhx_sweep_test` gates ALL 21 curated fluids (component ε-chain physics + solve tier
absent-and-active with bounded shifts; amendment B2: NTU held comparable at ≈0.3 — the
floodback boundary is dimensionless, and R717-class suction-density feedback reaches it at
~5× less NTU). UI surfaces q_hx + both superheat readings (D-E10-3). γ delivered: the
Eq.(5)/(6) evaluator `cryo/cycle/wolf_pate.{hpp,cpp}` with two primary-source findings
recorded (Table 4's π11 denominator is a typesetting error — μgc, disambiguated numerically;
ASHRAE's own Example 6 sits 32 mm below its own fitted Lc floor), the wet-suction close
(convex-combination analysis + SUCTION_WET_VAPOR detection net, never a floor), and D-E10-8
(condenser-referenced drive retained for flashed inlets; error bounded ~3.5% of drive).
Bench-data recalibration stays recorded-blocked (no dataset). At the time of this closeout,
the D-E10-6 release-note entry was under `docs/RELEASE-NOTES.md` “Unreleased”; it was later
published in the 0.8.0 release from `fbbb33f`. Absent ⇒ byte-identical held throughout (no
engine-version bump; goldens untouched). Battery: see the β/γ close commits.


## Amendment 2026-07-28 — v0.8.0 release and current status

Cryo Studio **0.8.0** was released from `fbbb33f`, including the completed E10
cap-tube suction-line heat-exchanger model. As of that release, execution epics **E1–E5** and
**E7–E10** are closed; **E6** remains an unadopted, unimplemented draft; it is not an execution milestone. Earlier
amendments preserve their contemporaneous wording and should be read as a decision history, not
as the current execution queue. See the [0.8.0 release](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/releases/tag/v0.8.0-fbbb33f) for the packaged release.


## Amendment 2026-07-30 — documentation scope taxonomy

[docs/SCOPE-STATUS.md](SCOPE-STATUS.md) is now the current reading key for scope claims across
the dated plans. Earlier uses of “out of scope,” “deferred,” “stretch,” and “droppable” describe
the relevant epic at adoption unless a current status record explicitly marks a durable product,
safety, physics, or licensing boundary. They are not the current roadmap.

The ledger records later supersessions without rewriting the original decisions: v2.1 collision
handling, E8 meshed-IHS work, and E9 transient/dynamic-pool/experimental-film work all reopened
earlier exclusions. E6 remains design work only; any field inverse-identification or narrower
lab-calibration successor requires a separate adoption decision.


## Amendment 2026-07-30 — RP-948 evidence, E10γ unblocked, E6 narrowed

The licensed ASHRAE RP-948 final report is now available to the company. Direct reconstruction
replaces E10γ's π11 conjecture: Appendix-A inputs and Appendix-F properties reproduce all 13
R-134a Appendix-I Eq. (11.1) predictions within about 0.8% with the implemented μgc denominator;
the repeatedly printed μfc form is about 39.3% low across all 13. The evaluator remains numerically
unchanged, but its decision record is now original-source evidence.

Source geometry also closes an applicability gap. Adiabatic entrance length Li
(0.1524–0.6096 m) and suction-line ID Ds (4.9276–8.1026 mm) were insignificant only inside the
RP-948 apparatus range. They are now required qualification context for Eq. (5)/(6); missing or
out-of-range values fail closed. The report's roughly 3.40 m Dirik comparison is the concrete
long-entrance failure case.

E10γ UA′ recalibration is **unblocked, not completed**. A strict internal harness accepts a
licensed operator-local CSV, fits on a declared split, reports aggregate fit/holdout metrics, and
commits only synthetic tests. The PDF and extracted rows remain outside Git.
`kSlhxUAPerMeter = 1.5 W/(K m)` remains shipped until a dedicated held-out multi-fluid calibration
PR passes the declared procedure and native gates.

The E6 draft is rewritten as **RP-948-qualified capillary characterization**. Its earlier broad
one-point inverse-HVAC proposal is superseded. Charge estimation and fault attribution are durable
non-claims; physical-length inference requires known bore, independently measured mass flow, oil
status, and complete in-envelope geometry/context. Eq. (11.2) quality-inlet use is
forward/compare-only. E6 remains unadopted design work, not an unshipped milestone.

## Amendment 2026-08-04 — mirror discipline retired: open core / closed native (user decision)

The two-engine mirror discipline (TypeScript-reference / native-mirror, physics-lands-web-first,
byte-verbatim UI twins, twin commits) is **permanently retired**. Business model of record: the
web core (`src/`) will be open-sourced soon; the native app (`native/`) remains closed-source for
the foreseeable future, shipping performance updates and features on its own roadmap. The
"native-only capability exception" machinery is dissolved — native work no longer needs an
exception to diverge; the E9/E10-SLHX records stand as history.

Survives, per-engine: design-file read compatibility (native keeps reading web-authored v5 files;
its document-preserving writer keeps unknown keys), per-engine determinism rules (grep guards,
`-ffp-contract=off`, fixed-shape reductions, canonical JSON, absent ⇒ byte-identical), web goldens
as the web gate and the native ctest battery as the native gate, SI-only engine/store tiers, and
"solver knowledge never in UI files."

Retired as policy, with **gate-code removal deferred to a dismantlement epic** (until it lands,
existing parity gates must be kept green but not extended): cross-engine warning parity,
`--check-spec` parity as a gate, the `native-ownership.json` manifest, vertex-for-vertex three.js
tessellator pinning, byte-pinned formatter twins, `goldens:modules` as a cross-engine promise.

Binding text: `CLAUDE.md` / `AGENTS.md` § "Open core / closed native";
`docs/ARCHITECTURE-v2.md` §0 amendment note. Game epic under the new model: E11
(`docs/PLAN-E11-kickoff.md`, drafted this date). NVIDIA SIGGRAPH-2026 ov* libraries
(ovstage/ovrtx/ovui/ovstream) were evaluated for the game layer and rejected
(NVIDIA-proprietary license, pre-release AS-IS, RTX-hardware lean, w64devkit toolchain mismatch);
OpenUSD-the-format is kept as an optional one-way `--dump-usda` export in E11δ.

## Amendment 2026-08-14 — D-E9-6 qualified: preset thermal mass resolved at the transient seam

D-E9-6's store/document rule stands (defaults stay `{name:"Copper", k:390}`, no density/cp;
new-design documents byte-identical to pre-E9), but its UX consequence was a user-reported
MAJOR: every path except the material combo holds a preset REFERENCE, so the transient march
stayed gated until a `Custom… → Copper` round-trip. Accepted deviation (native, 5f76643):
a preset-identified material (name AND k, `plateMaterialKind`) carrying neither field is
resolved to the preset's 300 K catalog density/cp AT THE TRANSIENT SEAM ONLY
(`materialWithPresetThermalMass` / `materialTransientCapable`; both march seams + the run
gate). Non-preset and half-set materials are untouched and still refuse
(`TRANSIENT_MATERIAL_INCAPABLE`) — the "never silently defaults" clause survives. Store /
`plateInput()` enrichment was rejected: `plate_e2e_import --check-input-vs-lower` and the
workshop unedited-serialize gate byte-pin the reference semantics. Full qualification with
gate citations: `docs/PLAN-E9-transient.md` D-E9-6.

## Amendment 2026-08-15 — E9-adjacent perf: transient march zero-copy ownership (D-E9-3 seam, D-N5 preserved)

The transient march rebuilt an entire `ConductionProblem` every step. At 25.5M cells that was
~433 MB of problem copies per step (solid 25.5 + `initialT` 204 + `prevT` 204 — the last two
copies of the SAME source vector), plus a 204 MB `prevT = lastSol.T` chaining copy, plus a
204 MB peak-field capture on heating rigs, around a solve the a14a232 threading work had already
shown to be host-bound. Landed byte-neutrally on `perf/transient-zero-copy` in four commits
(`8a0d005`, `e89d2da`, `680d554`, `3c60eee`); the cd633d9 precedent for recording an
E-adjacent perf change set against its seam.

**Ownership decision.** `ConductionProblem::solid/initialT/prevT` become
`std::shared_ptr<const std::vector<...>>` — the reviewed a1a0a9b shared-immutable-buffer idiom
(`AssembledSystem::active/nbTable`) applied to the INPUT side. `robin`/`neumann` stay plain
vectors. Two rules make it safe, both documented in `cryo/conduction.hpp`:

- **Frozen after handoff.** A buffer handed to a shared field is immutable from that moment;
  `shared_ptr<const>` enforces it through the pointer and callers must not retain a mutable
  alias. Producers copy into a fresh `make_shared` or move a buffer they are done with.
- **ABSENT is null OR pointer-to-empty, in BOTH directions.** This is what carries the D-E9-3
  absent-equivalents trio across the type change intact: the assembly guards became
  `ptr && !ptr->empty()`, so a producer wrapping a possibly-empty warm start or Tⁿ skips the
  mass term at precisely the times the plain-vector version did. No longer prose — GATED, by a
  new `cpu::conduction_transient` Gate-B case asserting pointer-to-EMPTY `prevT`/`initialT` is
  bit-identical to NULL against the same steady baseline.

The fdm.ts-mirror note is amended, not dropped: SHAPES and NUMBERS still mirror
`src/engine/plate/fdm.ts` field for field; OWNERSHIP is native-only, which needs no exception
under the 2026-08-04 open-core/closed-native policy.

**Disclaimer retired.** `transient_step.cpp:38-39` ("no buffer-reuse claim is made without an
end-to-end byte-equivalence proof through every backend's `ConductionProblem` ownership path")
is REPLACED by that proof: the ownership argument (frozen shared fields; `assemble.cpp` is their
only consumer; neither backend retains a pointer past `solve()`), the value argument (the reused
Neumann vector is refilled in the same track/cell order; one Tⁿ buffer read independently as
warm start and mass term), and the evidence below. A per-march `transient_detail::StepSolver`
now owns the problem; `runTransient` marches a shared chain under one stated invariant
(`prevTShared` owns the bytes `lastSol.T` carries, restored by ONE post-loop statement covering
horizon / cancel / step-failure / pool-advance-failure), the pool hook reads `*prevTShared`,
keepPeak is an alias materialized at most once, and `remarchFieldAtStep` moves its answer out at
`s == k`.

**AssemblyCache identity-first.** `AssemblyTopology::solid` aliases the caller's frozen buffer
instead of snapshotting it, so `topologyMatches` answers the mask half of the key by pointer
identity — equal pointers are the same bytes by construction. Distinct pointers still run the
exact `std::equal` content compare, so every producer keeps its previous verdict; null and
pointer-to-empty differ as pointers but agree as content. Negative-h bypass and
never-evict-on-bypass are untouched.

**New maintenance invariant (`assembleValues`).** The Robin sums now accumulate straight into
`diag`/`b` instead of into `sumHA`/`sumHAT` temporaries. From the Robin walk onward **`diag` and
`b` are LIVE ACCUMULATORS: only `+=`, never `=`.** A future assignment silently discards the
Robin contribution with no diagnostic — the system stays well-formed and is merely wrong. Named
in the `assemble.cpp` header; recorded here because it is a standing trap, not a one-time note.

**Evidence.** 193/193 ctest on `dev-w64devkit-full` at every commit, zero warnings under
`-Wall -Wextra -Werror`, both grep guards green; `run-gpu-gates.ps1` 12/12 pass after C2 and C4
(`validation/reports/gpu-3c60eee.json`). Dump-SHA matrix (the a14a232 protocol) byte-identical
to a binary built at the pre-change parent `30d0949` — 28 legs, 0 differing, at EVERY commit:
`--dump-transient-json`, `--dump-plate-json` and `--dump-3d`, each across
`CRYO_HOST_THREADS ∈ {1,3,20,unset}` × backends `{cpu,gpu}`, plus the GPU transient's CPU-vs-GPU
tolerance line and its N-5 ring-vs-GPU-re-march byte verdict. With
`CRYO_GOLDEN_BYTE_REFERENCE=1` armed manually, HEAD's `--check-transient-goldens` output is
byte-for-byte identical to the reference binary's, including the pre-existing 2026-07-25 byte-30
drift on `plate-e9-dynpool-pulse` (committed `285.89935514952253` vs this box's
`285.899355149522`) — evidence FOR neutrality, not against it. Full artifact:
`validation/reports/transient-zero-copy-3c60eee.txt`.

**Measured**, sample plate at 0.1 mm = 600×600×80 = 28.8M cells, GPU backend, default host
width, medians of 3 interleaved reps, baseline **at `e89d2da` (post-C1/C2), not the branch
point**: 8-step march 9.590 → 8.115 s (−15.4%), 16-step 13.954 → 11.247 s (−19.4%), **per-step
0.546 → 0.393 s/step (−28%)** (min-based; median-based differencing gives the same −28.2%),
**peak RSS 5232.5 → 4485.0 MB (−747.5 MB)**. So the totals are the C3+C4 delta. They are
expected to equal the four-commit delta on this rig for a structural reason: C1 is copy-for-copy
identical to what it replaced, and C2's identity shortcut provably never fired on a march until
the remediation below. Result bit-unchanged throughout (peakTj 261.950688 K; a fold over the
whole TmaxK series identical).

**Benchmark recipe of record.** `cryostudio --run-transient` structurally cannot time one march:
it runs the march TWICE (threadCount 1 and 4) for the D-N5 byte-replay gate, and the threads-1
march at this scale does not finish in ten minutes. March numbers therefore come from a scratch
harness built OUTSIDE the repo (the a14a232 pattern) calling `runTransient` once, with per-step
cost isolated by `(T16 − T8) / 8` so voxelization, face collection and the seed solve difference
out. Not committed — which is also what keeps `<chrono>` out of `libs/plate` under the
determinism guard.

**Post-review remediation** (same branch; 8 findings confirmed, 0 refuted, none MAJOR; all
byte-neutral — the 28-leg matrix re-ran identical against the same stashed reference, 193/193
ctest, gpu gates 12/12). Four fixes worth carrying in the ledger:

- **Degenerate-mask guard.** `buildTopology` indexed `solid[0..total)` unguarded while this
  header documents a NULL mask as the "no solid cells" input. It now short-circuits any mask
  shorter than nx·ny·nz to the all-excluded topology — the answer an all-void mask of the right
  length already gives, so byte-neutral for every valid input. MUTATION-VERIFIED: with the guard
  disabled the new `cpu::conduction_anchor` case exits `0xC0000005`. Unreachable from current
  callers; it was a contract defect, not a live bug.
- **The march identity fast path never fired.** `buildMarchContext`'s seed solve primed the cache
  with its own mask while `StepSolver` allocated a second one, so every step still content-scanned
  and C2 bought the march nothing. `MarchContext::solidMask` is now built once and handed to both.
  Honest measurement: this does NOT move march wall time (16-step totals agree to 0.2%; the
  retired scan is ~3 ms, ~0.8% of a step) — it buys a repeatable −27.1 MB peak RSS and makes the
  shortcut do what C2 claimed. Recorded that way rather than as a speedup.
- **Cache test gap.** `cpu::conduction_assembly_cache` had lost coverage of the content-compare
  HIT branch (distinct buffer, identical bytes ⇒ hit) — the branch every steady Picard producer
  actually rides. Restored, asserted through `nbTable` pointer identity.
- **`freezeMask`/`freezeField`.** Frozen-after-handoff was advisory; production code now fills the
  three shared fields through rvalue-consuming helpers that leave the caller nothing to write
  through, making the copy explicit at the call site. Direct `make_shared` is reserved for tests.

**Steady Picard mask hoist — DONE on `perf/steady-mask-hoist`, and the estimate above it was
wrong.** The chains (`channels/couple`, `singlePhase/couple`, `supercritical/couple`, `bath`,
`flooded`, `tec`) each now freeze ONE mask per solve scope and share it across every rung, so
the identity shortcut fires there too. The figure originally recorded here — "~100 × ~25 MB" —
mistakenly carried the 25.5M-cell TRANSIENT grid's mask size onto the coupled ladder; the
coupled rig is ~1.8–2.8M cells, so the mask is ~1.8–2.8 MB and the true retired traffic is
~120–280 MB per run, not ~2.5 GB. Measured at the ~1.5M-active coupled scale: dumps
byte-identical, wall and CPU unchanged within noise (the retired copy+compare is ~1% of the
run), and a clean **−31,326 page faults (−7.9%)** = 122 MiB = exactly 70 retired per-rung mask
allocations. Recorded as an allocation-churn win, not a wall-clock one. Also still recorded
from the original scope: `TransientKeyframe`/`TransientResult` ring sharing,
`ConductionSolution::T` / `VoxelGrid::solid` ownership, `robin` as a shared field,
`buildTopology`'s dense per-grid-cell `sumHA`, and cp(T) tables.

## Amendment 2026-08-15 — solve-for perf remediation R2+R3: probe warm start + two-tier chunk exit

Branch `perf/warmstart-chunk-schedule` (stacked on R5 `perf/mg-hierarchy-cache`), two commits,
each 194/194 ctest + 13/13 gpu gates; evidence artifact
`validation/reports/warmstart-chunk-schedule-c7c7c83.txt`, parity series
`couple-gpu-parity-c7c7c83.txt` (headroom IMPROVED on every case — the f16325e criterion-3
"chunk follow-up" re-measure landed the good way, so the pre-registered fallback ladder was
not taken).

**R3 (native-0.1.3, GPU-only).** The chunk protocol's exit resolution — not per-chunk overhead
(measured 0.19%) — was the waste: every solve rounded UP to a multiple of K = 50. The engine
now submits a deterministic TWO-TIER schedule (fine K = 10 chunks for the first 50 iterations,
coarse K = 50 after) — a pure function of executed-iteration count + the new `CRYO_GPU_CHUNK`
construction latch (`uniform` = pre-R3 rollback; REJECT-policy dev grammar; disclosed in
`describe()`). The boundary set is a strict superset of the old one, so any solve needing > 50
iterations is byte-identical; the ≤ 50 population exits within 10 of its true convergence
point. CG_KERNELS.md invariants 3/4 amended in place; `residualHistory` stays the
rerun-compared surface at the new boundaries; new gate `gpu::cg_chunk` pins boundary
preservation (byte-compare vs the uniform latch), fine-exit resolution, the rr0 pin, a
convergence-independent cap rig, the grammar fuzz, and cross-process latch inheritance.

**R2 (native-0.1.4, both engines).** `PlateSimInput::warmStart` (v0.7, flooded-only) is now
consumed by the E0 uniform-h branch into `ConductionProblem::initialT`, and the plate-local
solve-for controller threads each NON-POOL probe's field into the next (the coupled `keepWarm`
idiom; "most recent converged field", no probe-order assumptions — R1 composes freely). The
verification replay stays COLD (the solvefor strong-equivalence gate binds the returned
artifact to a user-runnable forward). POOL probes stay cold — measured, not argued: a
warm-started flooded Picard probe moved `plate-flooded-solvefor-chf-r1150`'s CHF-bound landing
~1e-3 rel, past the 5e-4 cross-engine gate, because this controller lacks the coupled module's
Tj-resolution exit (v0.7 amendment 1b); the gate was not widened, the injection was scoped.
Porting a resolution exit to the plate-local pool paths is the recorded follow-up.

**Measured** (TITAN RTX; harness = plate-local E0 bisection solve-for, 1.84M cells, 17 solves,
medians of 3): cold+K50 1.911 s with the profiled rr0-frozen-at-0.15 fingerprint → warm+two-tier
1.636 s (**−14.4% wall, −39% executed CG iterations**, rr0 decaying to 2e-4, landing power
identical to 6 digits in all four A/B configs). R2-alone at K = 50 is +0.9% — the package
coupling the profiling predicted ("warm-start pays nothing while K = 50 rounds up") measured
exactly. CLI coupled recipe: 0.5 mm 4.44 → 4.29 s, 1 mm 2.41 → 2.33 s (no regression).

## Amendment 2026-08-15 — solve-for perf remediation R1: cut redundant solves out of the controllers

**Branch `perf/solvefor-controller` (stacked on R2+R3), commits 098d95b (C1) → cc57abb (C2,
coupled-0.8.0) → 668d842 (C3, coupled-0.8.1) → c0812aa (C4, native-0.2.0). Evidence artifact:
`validation/reports/solvefor-controller-c0812aa.txt`; gates 194/194 ctest at every commit,
run-gpu-gates 13/13 at the head, web gates + goldens:check 43/43 at C2 and C3.**

**C1 — Qtotal → SystemResult memo (native, byte-neutral).** RunCache memoizes the imposed-load
cycle solve on the exact double; the stage-2 ceiling probe and finish() re-solved loads stage 1 /
the search had already solved. Byte-neutrality by the Lane C memo argument, proven by the 8-leg
dump-SHA matrix (all legs byte-identical vs the R2+R3 head binary).

**C2 — finish() served from the accepted probe (both engines, coupled-0.8.0).** The 0.7.2
remediation bound final verification to the accepted probe's input warm field, making the replay
byte-identical BY CONSTRUCTION; both engines now retain that probe (`ProbeSnapshot`, bound at
exactly the `loField` assignment sites) and finish() returns it instead of re-solving. The five
coupled fixtures' regen diff — `solves` −1 on the four replay cases, provenance-only on
infeasible-at-zero, nothing else — is the recorded byte-identity proof. `solves` now counts
plate forwards actually run; new exact pins (loop-limited == 1, infeasible-at-zero == 1 with the
uncached finish RUNNING) keep both directions loud.

**C3 — certified-ceiling bracket + floor-probe demotion (both engines, coupled-0.8.1).** cCeil
seeds the bracket's upper endpoint (the doubling phase's `hi = xDes` re-probe — which could
contradict cCeil's verdict within closure noise and flip the loop/junction classification — is
deleted); the turndown-floor probe runs only when the authored-power probe is infeasible or out
of range (LIMIT_UNREACHABLE is false by definition once any feasible point exists; certification
still requires an actual infeasible floor probe — new rig pins the new order end to end, and
records the sole-source deep-vacuum finding: at ~2 W total the cascade pool legitimately reaches
~140 K, so low sole-source limits are reachable, not test bugs). **Measured refinement:** a
CHF-over ceiling gives the Tj-secant no signal (the 0.7.2 `over`-exclusion argument), so the
naive certified bracket regressed the CHF-bound leg 18 → 21; the v0.6 geometric tightening is
restored for exactly that case (doubling up from the feasible lo, never probing xDes, never
running under a junction-only-infeasible ceiling) — final counts 19 → 17 with the allowable
BIT-EQUAL to C2. Junction-rig fixture movement: allowable −6.9e-4 W (rel −1.8e-5, 28× inside its
5e-4 gate — the BINDING margin), achieved −7.6e-5 K (262× inside dTmaxK 0.02 K); the full 13-path
enumeration with per-band margins lives in the evidence artifact (remediation-corrected — an
earlier "~1000×" here blurred the binding gate's margin with the T-cell noise margin).

**C4 — plate-local flooded value-informed tail (NATIVE-ONLY, native-0.2.0).** On a floodedPool
bracket whose upper endpoint is junction-infeasible, the simulate.cpp tail runs a guarded
Illinois false-position (10 % guard band, stale-endpoint halving, ≤ 2 consecutive interpolated
probes before a forced midpoint) and exits once the bracket's Tj span is inside the flooded
closure's own 0.05 K wall tolerance (`kSolveForTjResolutionK`, the coupled amendment-1b
provenance incl. the `over` exclusion). CHF-bound brackets keep the exact midpoint sequence
byte-for-byte (freeze pin: the synthetic CHF rig's 17 solves == the closed-form bracket
arithmetic; the CoolProp CHF golden untouched); non-pool paths and the COLD verification replay
(the R2 strong-equivalence contract) unchanged; the web plate controller keeps pure midpoint
(2026-08-04 policy — recorded divergence). **This exit is the enabling piece for the R2-recorded
pool-warm-start follow-up**, which remains a separate, measurable change (NOT taken here).

**Probe counts (realized):** loop-limited coupled 2 → 1; junction golden rig 9 → 8; coupled
junction with feasible authored power 11 → 7; coupled CHF-bound 19 → 17; LIMIT_UNREACHABLE at
floor 3 → 3 (2 at C2; the interior probe precedes the floor certificate — the one accepted +1
class); plate-local flooded junction 17 → 7 (landing 0.012 K under the limit).

**Measured** (recipe of record, coupled solve-for die:85 on cpu-evap + r290 graph, medians of 3,
ref = the R2+R3 head binary): **0.5 mm GPU 4.020 → 3.197 s (−20.5 %)**, 1 mm GPU 2.307 → 1.968 s
(−14.7 %); flooded CHF CPU leg −10.4 %; the small flooded-junction CPU leg +4.0 % (same probe
count; the reordered warm-field lineage costs a few Picard iterations per probe on a rig whose
wall is stage-1/CoolProp dominated — recorded, accepted). Plate-local flooded junction rig:
17 → 7 solves (~2.4× fewer) at ~92 ms/probe on the 1 mm synthetic harness.

## Amendment 2026-08-16 — R1 adversarial-review remediation (5-lens Opus; mechanism intact)

The R1 arc passed review with the implementation intact (one lens independently reproduced the C2
fixture byte-identity proof to the byte). Findings concentrated in one algorithmic contract, the
pin package, and evidence precision — all remediated on `perf/solvefor-controller`:

**Worst-case contract (MAJOR).** The C4 alternation bound's adversarial worst case is 2.31× pure
bisection (an I,I,M cycle shrinks ≥ 0.9·0.9·0.5 = 0.405 per 3 probes), not the "~2×" the comments
claimed — under the shared 40-probe cap an adversarially concave junction-bound flooded rig could
have returned SOLVEFOR_NOT_CONVERGED where pre-C4 midpoint (≤ 34 probes on the default bracket)
always converged. The ARMED path now carries its own cap `kSolveForMaxBisectionsValueInformed =
ceil(2.31·34) = 79` (byte-neutral for every committed rig — realized tail iterations top out at
17), and the derivation is spelled in solve_for.hpp. Realized behavior was never the problem (the
reviewer's physically-shaped concave calibration: 11 vs midpoint's 18); the stated guarantee was.

**Latent hazards made structural.** finish()'s cache consumption now resets the snapshot in both
engines (a moved-from `std::optional` stays ENGAGED with its double key intact — a hypothetical
second finish() must MISS, not return an empty result); the web snapshot's cycle placeholder is a
real empty SystemResult rather than a lied-about `undefined`. C1's memo moves into the map (one
copy per miss) and its key comment now says what std::less<double> actually provides (±0.0 are one
key — correct, they impose the identical load).

**Deliberate arming disposition.** The σ-unavailable flooded degeneracy (burnout bound
unevaluable, SOLVEFOR_BURNOUT_UNBOUNDED) ARMS the C4 tail — Tj is the only signal there and the
search is Tj-only by declaration. Documented in the tail's enumeration and pinned (solves == 8 vs
the frozen 17).

**Pin package** (two lenses proved the originals admitted pre-branch behavior; every pin below
states its realized value): coupled junction budget == 8 (was ≤ 9, which a full revert passed);
replay-identity invariant `totalPower == allowablePower + Σothers` on every cache-hit rig; the
floor certificate's junction must EXCEED the limit (a wrong-power replay reporting 0 W passed the
original five assertions); a POSITIVE-floor LIMIT_UNREACHABLE rig (sole die, 100 K limit:
allowable == tf ≈ 2.25 W > 0, solves == 2); the headline authored-FEASIBLE junction rig (E0
route, allowable > authored 340 W, solves == 7 — the interior-probe-first block now has a
committed witness); a geometric-tightening rig (R290 chiller + 1 cm² box die: CHF-over ceiling
proved by a forward-at-capacity burnout, doubling from lo = 20 W, solves == 18, binding chf); a
mixed-bracket exclusion pin (limit between the CHF landing's Tj and Tj(100 W): the over-exclusions
hold the pure-midpoint sequence — solves == 17, landing BIT-EQUAL to the 1250 K rig; deleting
either 0.7.2-style exclusion moves it); plate budget == 7, landing band tightened to
[limit − kSolveForTjResolutionK, limit], ARMED-path cold-probe RecordingBackend pin
(cold records == solves), and the duplicate flooded junction rigs merged. Web twins: loop-limited
solves == 1, infeasible-at-zero solves == 1 (the uncached finish RAN), and the floor-certificate
rig (solves == 3, achieved > limit, totalPower == 250 W) — the C3 floor path's first web coverage.
coupled_test (d) now earns its "byte-identical" label (full T-field compare, NaN==NaN, + scalars).

**Recorded disclosures.** (1) C2/C3 are both-engines NOT as revived mirror doctrine but because
`coupled_golden_test` gates native output against the web oracle (solves ±2, allowable 5e-4,
dTmaxK 0.02) — bands sized for identical algorithms; the 0.7.x precedent applies until the
dismantlement epic retires that gate. (2) Statement-order divergence: C2 extended each engine's
existing cLo micro-order (web bound loField before its degenerate check, native after); C3 unified
both on evaluate → degenerate-check → bind — behaviorally identical (the degenerate path ignores
the bindings), recorded here. (3) Progress-stream change: a cache-hit finish emits one terminal
`(100, "done")` event instead of the final solve's progress ramp — the app's coupled solve-for
progress bar goes indeterminate→done; user-visible, outside the "only observable movement is
`solves`" claim, which covers the RESULT artifact. (4) `gpu-c0812aa.json` is named for a
pre-rebase sha (the report-name-keeps-its-sha precedent); `gpu-635635b.json` and the follow-up
tip report are the rebased-stack gates of record. (5) The corrected margin enumeration for the C3
junction fixture (binding margin 28×, max T-cell delta 9.1553e-5 K) is in the evidence artifact.

## Amendment 2026-08-16 — pool warm-start un-scoping: measured post-C4, NEGATIVE, reverted

The recorded R2 follow-up — port a resolution exit to the plate-local pool paths, then revisit
the pool-probe warm-start scoping — was measured on the R1/C4 controller (`perf/pool-warmstart`
@ b780640, experiment flipped `warmStartProbes` unconditional, then reverted per the
pre-registered decision rule). Full record:
`validation/reports/pool-warmstart-negative-b780640.txt`.

**Result: the CHF-bound landing still breaches — rel 1.197e-3 vs the 5e-4 cross-engine gate
(2.4×), identical to the pre-C4 measurement.** C4's Tj-resolution exit correctly refuses to arm
on burnout-signal (`over`) brackets, so the CHF crossing has no noise absorber. Mechanism
(verdict-sequence decode, corrected in review): the warm closure's apparent CHF crossing
coherently DISPLACES ~0.44 W (~1.2e-3 relative) — the r1150 verdict flip at depth 7 is followed
by two more warm not-over verdicts, and the landing moves 18 terminal-grid units
(0.439453125 W, a two-term dyadic sum, not any single step) — a systematic closure-level shift
the bisection faithfully tracks, not a knife-edge flip. The armed junction-bound path
conversely HELD its band (landing within 6.1e-3 K of cold, well inside 0.05 K) with −25% wall —
a positive datum for C4's absorber, but not separable at the controller seam (the binding
signal is a bracket property, not an input property). The would-have-been CHF-side win (−33%
wall, −35% inner solves) is unbankable until a **CHF-margin resolution exit** exists: the
burnout-signal analogue of `kSolveForTjResolutionK`, with the chfRatio resolution constant
first derived from W_TOL_K through the Cooper h(q″) slope — sized against the operative
quantity, the ~1.2e-3-relative crossing displacement (not one dyadic step). Scoping stays
`poolKind == PoolBurnout::None`; no pins, goldens, or tolerances were touched.
