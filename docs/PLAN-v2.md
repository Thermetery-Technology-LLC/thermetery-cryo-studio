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

**mdot↔ΔP circularity**: fixed two-pass update inside `evalCycleCore` (pass 1: `mdot^0` at ΔP=0; pass 2: ΔPs
from `mdot^0`, re-flash state 1, recompute mdot). Fixed pass count — NOT tolerance-driven — keeps the residual
surface smooth for the FD Jacobian (fdStep 1e-4 in ln P) and preserves determinism. Error `O((\Delta P/P)^2)`. If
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
  `\Delta P_{2ph} > 2\% \cdot P_e`. Lockhart–Martinelli deferred to v3 (named in comment).
- Charge void fraction: **Zivi (1964)** `α = [1 + ((1−x)/x)·(ρg/ρf)^(2/3)]⁻¹`. Liquid holdup dominates
  inventory error; homogeneous over-predicts void/under-predicts mass; Zivi is the standard closed-form
  choice. Both exposed; Zivi used.
- Blend viscosity fallback: try/catch(PropsError) → fixed representative values (vapor 12 µPa·s, liquid
  200 µPa·s) + LINE_VISCOSITY_FALLBACK info warning. Never NaN.

### 1.4 Charge inventory (`src/engine/cycle/charge.ts`)

Decoration-time only (from `report.ts` at the solved state):

- Lines: `V = (π/4)·ID²·length`. Suction at mean of (Pe,eo) and (P1,1) densities; discharge at (P2,h2);
  liquid at `(P_c - \Delta P_{liq}/2, T_3)`. Two-phase line: `ρ̄ = ziviMeanDensity(x4, ρg(Pe), ρf(Pe))`.
- Evaporator volume: mean liquid fraction via 20-point quadrature of `1 − α_Zivi(x)` over x ∈ [x4, 1]
  (linear-quality-with-length ⇒ uniform flux, stated). Condenser: three zones (desuperheat / condensing /
  subcooled) weighted by per-zone enthalpy change, Zivi in the wet zone.
- Excluded and documented: compressor shell gas, oil-dissolved refrigerant, receiver/accumulator.

### 1.5 Tests

Must stay green unchanged: all 146 v1 tests (the byte-identical determinism test enforces the fast path).

New `lineLoss.test.ts` (pure, hand-calculable): churchillF vs 64/Re at Re=500 ±2%; Re=1e5 → f ≈ 0.0180 ±3%
(Blasius); Hagen–Poiseuille laminar DP to 0.5%; zero length → 0; 4×90° bends add exactly `4 \cdot 15 \cdot D`;
Zivi hand case x=0.5, ρg/ρf=0.05 → α=0.8805; ziviMeanDensity monotonic/bounded; twoPhaseDP monotonic in x.

New `lineLossIntegration.test.ts` (real WASM via the test adapter): zero-length lines JSON-identical to
no-lines spec; R134a 6 m × 10 mm suction line → mdot and Qevap strictly decrease, reported drop matches
hand Darcy at the solved state ±2%; 50 W suction heat gain → energy invariant ±0.2% and discharge T rises;
15 m liquid line at 0.2 K subcool emits LIQUID_LINE_FLASH; cap tube satisfies correlation at (P3′,P4);
cascade with lines on both loops converges deterministically.

New `charge.test.ts`: liquid-line mass = `\rho A L` exact; Zivi mass > homogeneous mass > all-vapor mass;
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
presets (1/4, 3/8, 1/2, 5/8, 3/4, 7/8: od, wall, minBendRadius `\approx 3.5 \cdot od`) — hand-authored typical values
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

`Polyline = [portA, portA + dirA \cdot leadOut, ...waypoints, portB + dirB \cdot leadOut, portB]`. At each interior
vertex with turn angle θ: tangent setback `t = r·tan(θ/2)`; if t exceeds half of either adjacent segment,
clamp r to the feasible max and record a violation (geometry stays valid; physics still gets a length; UI
paints red). Exact circular ArcCurve3 (center = `vertex + bisector \cdot r/\cos(\theta/2)`, θ = turn/deflection angle —
equivalently `r/\sin(interiorAngle/2)`; consistent with setback `t = r \cdot \tan(\theta/2)`) ⇒ analytic developedLength.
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

Tests: `routeMath.test.ts` — straight A→B length = `\lvert AB \rvert + 2 \cdot leadOut`, 0 bends; L-shape 1 m + 1 m, r=50 mm →
developedLength = `2 - 2\cdot0.05 + (\pi/2)\cdot0.05` exactly; collinear waypoint adds no bend; hairpin clamps radius +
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
2. `pressureBounds` clamps Pe near the EOS floor; `P1 = Pe − ΔP_suc` can undercut it — clamp `P1 \geq 0.6 \cdot Pe` +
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
`\partial r_2/\partial SH` monotonicity; structural gates replacing naive direction gates — measured equilibrium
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
ratios, the shipped ε-chain bounds (flow ratio `1.0342 \in [1.0, 1.10]`; the A2-rejected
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

## Amendment 2026-08-15 — perf: component flood fill parallelized on an order-inert fast path

`buildTopology`'s connected-component flood fill was the largest single-threaded host block left
in a cold solve — measured 64.3 ms (34.9 ns/cell) at 1.84M cells and 1267 ms (44.0 ns/cell) at
the 28.8M-cell transient grid shape. A previous arc refused to touch it because its running
`rSum` is one FP sum in DFS pop order. That refusal was right for the general input and
over-broad: `rSum` never leaves the fill, and the only thing assembly reads out of it is one bit
per cell (`keep`). When every Robin addend `f.h · area` is a non-NaN value ≥ 0, a sum of such
addends is > 0 iff SOME addend is > 0, so the verdict collapses to a boolean OR over each
component — order-, partition- and thread-count-free, over a component partition that is a
mathematical invariant. Inputs failing that gate (any negative h, any NaN product) still take the
VERBATIM serial fill. `native/libs/conduction/src/floodfill.hpp` carries the full argument;
`parallel.hpp` gained a THIRD sanctioned body form for it (partition-dependent intermediates
projected through a partition-invariant function), since the two existing forms both require
every intermediate to be width-identical and this one does not.

Measured: fill 10.7× at 1.84M and 13.7× at 28.8M; full `assemble()` 3.39× / 4.45×; ~1.17 s off
each cold topology build at transient scale. Byte evidence: the a14a232 28-leg dump-SHA matrix
identical vs a pre-change binary; a ref-vs-new harness over 12 rigs (negative-h, NaN, subnormal,
−0.0, degenerate masks, order-sensitive pairs, a 1M multi-component rig) collapsing to one
SHA-256 across CRYO_HOST_THREADS {1,3,20,unset}; and `assemble()` over the real 1.84M mask
hashing identically for the reference build, this build, and this build at widths 1/3/20.

**Post-review remediation** (5-lens adversarial review; the algorithm survived every attack,
including an independent exhaustive differential harness — `2^{12}`-mask sweeps on seven shapes
across widths, ~200k randomized rigs, 0 mismatches. The defects were in the GATE, not the code):

- **The gate admitted a class it documented as excluded.** Keying only on the product let a
  STRICTLY NEGATIVE h whose product underflows to −0.0 (h = −1e-320 at dx = 1e-3) onto the fast
  path, and on that class soundness silently depended on `-ffp-contract=off` — under FMA the
  serial fill could sum an exact negative product the gate only ever saw rounded. The gate now
  screens `f.h >= 0.0` AND `f.h * area >= 0.0`, which makes the invariant literally true and
  contraction irrelevant to it.
- **The test gate ran the merge zero times.** Every rig is a few thousand cells against
  `kParallelGrain` = 1 Mi, so every fill was single-block, `hostParallelWidth()` was never
  called, and the CRYO_HOST_THREADS {1,3,20} re-exec legs compared three identical
  single-threaded runs. The suite now forces multi-block partitions through
  `componentKeepParallel`'s `grain` seam, PINS its own width, ASSERTS the block count it got
  (parent 4; children 1/3/20, the width-20 child at chunk 384 < nx·ny 768 — the multi-cut-
  spanning shape), and digests the grain-1 fills so a child's partition tracks its width.
- **Untested arms, now pinned by rigs that fail without them**: the gate's NaN arm (serial
  excludes on NaN, the fast path would keep — asserted as an actual divergence), PRODUCT-not-h
  keying in both directions, and the non-0/1-mask decline at a multi-block partition. Added an
  exhaustive 12-cell sweep (65,536 shape × mask × robin cases) and a randomized multi-block
  sweep at grain 1 as permanent property gates.
- **MUTATION-VERIFIED**, which is the evidence that the gate now bites: a NaN-blind gate, an
  h-keyed hot test, reverting the h conjunct, skipping the cross-cut union entirely, and merging
  only the +z stride are each killed by exactly the assertions written for them; the unmutated
  suite survives.

**Recorded, found and handed off — NOT accepted:** while gathering the byte evidence above, the
app proved nondeterministic run-to-run (~1 in 5) at 1.84M cells on BOTH this branch and a binary
built from `main@62b5391`, at every width INCLUDING `CRYO_HOST_THREADS=1`. `result.residual`
moves at ~1e-13 relative, `Tmax`/`energyBalance` follow, and occasionally 1–2 of the 1.48M
float32-quantized `T` entries flip by one ULP. It is DOWNSTREAM of assembly — `assemble()` over
the identical mask is provably stable — so it lives in `cg_cpu`'s PCG or the plate finalization.
The whole ctest battery is blind to it because `MAX_SOLID_CELLS` ships at 600'000 and every rig
sits under that cap; reproducing it needs a design that raises the cap. Handed to the
`fix/plate-cpu-determinism` lane; this entry is the discovery record, not a dispensation.

## Amendment 2026-08-16 — web-core OSS mechanics: Apache-2.0, the exporter, web-classic deprecated (user decision; counsel review pending)

Executes the 2026-08-04 open-core decision. The **"Licensing & IP posture (added 2026-07-04)"**
section above is SUPERSEDED on the web side (amend-don't-delete: it stands as history). What
changed against it: the open-source surface is ALL of `src/` (not the 2D-builder subset that
section sketched), and the license is now selected.

- **License: Apache License 2.0** for the web core — permissive with an express patent grant,
  verified compatible with the production npm tree (all-permissive: MIT/ISC/Apache-2.0/
  BSD-3-Clause; `scripts/check-licenses.mjs` remains the gate). Entity of record on every new
  legal artifact: **Thermetery Technology LLC** (the `web-classic` LICENSE still carried the
  superseded "Co., Limited" spelling; fixed on its deprecation branch).
- **Cut mechanism**: `scripts/export-web-core.mjs` (new) materializes the "Cryo Studio Web
  Core" cut from a source ref — the audit-verified manifest (src/ minus three native-fixture
  tests; build config; gate scripts; the 43-case golden ledger; bench examples), the scrub
  transforms (closed-source paths/symbols out of narration comments; `bathStringParity.json`
  reduced to its web half; the rp948 scripts dropped from package.json), the legal artifacts
  (Apache-2.0 LICENSE, NOTICE, README with provenance, THIRD-PARTY-NOTICES.md generated over
  the production npm tree by the new `scripts/generate-web-notices.mjs` — closes audit gap B4),
  a fail-closed disclosure sweep, a manifest log, and a standalone verification battery run in
  the output workspace. Deterministic and idempotent; exact-match transforms fail loudly on
  upstream drift.
- **Staging**: ~~the cut lands on the parentless orphan branch `web-core` in the private repo~~
  **[SUPERSEDED 2026-08-16, same-day user hygiene decision — remediation round]**: NO staging
  branch, ever. The exporter now emits a STANDALONE REPOSITORY (git init + single provenance
  commit in the output workspace, verified in a fresh clone); publication = the user creates an
  empty public repo and pushes FROM THE OUTPUT WORKSPACE, never from the monorepo. The old
  `web-core` orphan branch is superseded and will be disposed of. Unchanged: NOTHING is public
  until the user publishes; the root LICENSE's re-scoped web-core release designation states
  exactly that. The root trade-secret assertion is re-scoped to the NON-published material (a
  post-publication trade-secret claim over published `src/` would be incoherent).
- **web-classic is DEPRECATED**: superseded by the web-core cut; no OSS grant will be issued
  from that branch. Banner + entity fix land on `legal/web-classic-deprecation`.
- Posture ledger: `docs/legal/license-posture.md` (new — also un-dangles the three
  "license-posture.md §5" citations that predated the file). **Counsel review is recommended
  before any publication step**; every commit in this change set carries that flag.

## Amendment 2026-08-17 — CHF-margin resolution exit + composition invariant (authored retroactively)

**PROVENANCE NOTE (recorded honestly, not tidied away).** This amendment is authored on
2026-08-18, one day after its date, by the E12 jet arc. Three files merged in #52 already cite
it — `native/libs/plate/include/cryo/plate/solve_for.hpp`, `src/engine/plate/solveFor.ts`, and
`validation/reports/chf-resolution-exit-2dd4b36.txt` — but the amendment text itself was never
written: PLAN-v2 ended at Amendment 2026-08-16. That is a citation-ordering slip (the artifacts
cited the record before the record existed), corrected here rather than by scrubbing the
citations. The decision it records was genuinely taken on 2026-08-17, during the
CHF-resolution-exit arc, and #52's code and evidence implement it exactly as stated below; the
date is kept so the three committed citations resolve.

**The CHF-margin resolution exit is adopted on BOTH engines** (the 0.7.x/coupled-0.8.x
both-engines precedent, not revived mirror doctrine — the exit moves the landing of the gated
flooded solve-for path, so the web plate controller carries the identical exit and the wasm-cpu
oracle was regenerated with it). A burnout-signal (`over`) bracket terminates once
`ratio(hi) − ratio(lo)` falls inside `kSolveForChfResolutionRel` = `SOLVEFOR_CHF_RESOLUTION_REL`
= **5e-3**, landing `lo` (the feasible side) CONVERGED — the burnout-signal analogue of
`kSolveForTjResolutionK`, and the recorded prerequisite from the pool warm-start negative result
(`validation/reports/pool-warmstart-negative-b780640.txt`). Measured: −33 % solves on the
CHF-bound solve-for family. Full derivation, the analytic-permission sandwich, the per-rig-family
scope note, and the knife-edge record live in `solve_for.hpp` and
`validation/reports/chf-resolution-exit-2dd4b36.txt`.

**The composition invariant — the design decision of record this amendment exists to carry:**

> the exit's resolution constant must be expressed RELATIVE to the CHF denominator (a ratio
> band, never an absolute flux), and the exit must consume the same stashed chfRatio that
> measureBurnout consumes (solve_for.cpp:88-103 -> PlateSimResult::solveForFloodedChf) — this
> makes a future effective-CHF multiplier compose with zero interaction.

The "future effective-CHF multiplier" is the jet-impingement arc (E12, adopted the next day).
The invariant is a standing constraint on both engines: a CHF-margin exit expressed as an
absolute flux, or reading a second scalar, would have to be re-derived every time the CHF
denominator changes. Expressed as a ratio band off the one stashed `chfRatio`, it inherits any
future ceiling change for free — verified by test, never by edit.

**Consequence, also recorded here so it cannot be lost:** the gate for CHF-bound cross-engine
fixtures was amended the same day to a RATIO-metric landing criterion (`flooded_coolprop_test`
`runFloodedCase`, gate amendment 2026-08-17) — under the exit, a cross-engine *power* equality
is bimodal (0 when both engines run the identical sequence, or one full landing quantum on a
knife-edge verdict flip) and never graded, whereas the landing's own `chfRatio` in
`(1 − band, 1)` is exactly the invariant the exit guarantees and stays graded.

## Amendment 2026-08-18 — E12 adopted: jet-impingement effective CHF, tier 1

**E12 is ADOPTED**: `docs/PLAN-E12-kickoff.md` (decisions D-E12-1..10; milestones α native /
β web twin / γ fixtures / δ evidence+close) — an opt-in, region-local **effective-CHF
multiplier** for the flooded pool. It answers a user question (does the model implicitly contain
jet impingement? — it does not; Zuber CHF is a post-solve threshold check and nothing feeds back
into the boiling closure) with the one upgrade the jet-boiling literature actually licenses.

- **Keep Cooper `h`, raise only the ceiling.** Fully-developed nucleate boiling is
  velocity-insensitive (Wolf–Incropera–Viskanta; Ma & Bergles; Monde; and Buchanan & Shedd's
  confined refrigerant jet arrays, whose CHF correlation embeds the very Cooper prefactor this
  engine uses). A submerged jet does not move the boiling curve at design load — it extends its
  ceiling. Primary correlation, verified against primary full text: **V.S. Devahdhanush &
  I. Mudawar, "Critical Heat Flux of Confined Round Single Jet and Jet Array Impingement
  Boiling", Int. J. Heat Mass Transfer 169 (2021) 120857, Eq. (9)** — MAE 16.66 %, R² 0.991 over
  320 R-134a + FC-72 points, treated as ±30–50 % transferred; every constant cross-checked
  against the companion review (IJHMT 169 (2021) 120893, Table 4 — the review restates Eq. (9),
  it is not its source). A saturated pool collapses both Jakob brackets to 1, so the correlation
  consumes exactly the four properties `zuberCHF` already takes — zero new property plumbing.
  RECORDED CORRECTION to the delivered evaluation's "≈1.3–3× at 0.5–5 m/s": that band holds only
  POST-derate and POST-clamp. Unclamped, Eq. (9) reaches **3.3–8.2× at 5 m/s**, so the 3.0 cap is
  load-bearing machinery that fires in normal operation — the printed claim at high velocity is
  "capped at 3.0× Zuber", never the raw correlation value, and the cap-bound case carries its own
  flag.
- **Exactly one seam, face-local.** An opt-in `FloodedJetSpec` (N, nozzle Ø, velocity-or-flow,
  pitch, standoff, target region, plus a labeled `chfMultiplier` escape hatch) produces a
  clamped multiplier (cap 3.0) applied as a per-face effective-CHF divisor inside the jet
  footprint at the flooded post-solve peak walk. `chfRatio` stays THE single stashed scalar;
  everything downstream — the solve-for `over` binding in both controllers, the warnings, the UI
  rows, the transient march's frozen-pool diagnostic — inherits it with zero code change.
- **Honesty machinery, not a new claim.** Mandatory standoff derate: Albertson (1950) arrival
  velocity `U_arr = U_n·min(1, 6.2·D_n/H)` (VERIFIED), composed with an excess fade
  `M_eff = 1 + (M_raw − 1)·f_arr` that is **an ENGINEERING CLOSURE from no paper** — labelled as
  such in the code, the kickoff doc and the evidence artifact, because the velocity derate alone
  still hands out 1.42–1.93× at H = 30 mm where Katto & Kunihiro observed plain pool boiling —
  plus a hard gate at that anchor, `min(30 mm, 25·D_n)` (the absolute observation and its
  dimensionless reading, whichever bites first; the `min()` arm was added by the 2026-08-18 review
  remediation, review A-7, and is labelled an engineering composition at the constant). Out-of-envelope is clamp-and-warn in TWO classes that
  must not be collapsed: HARD-DROP (`jetChfApplied` false, credit withdrawn) for the pool gate,
  the arrival-velocity floor, malformed input and an unavailable Zuber bound (composing with the
  `chfEvaluable` guard, D-V4-8); TRANSFER-WARN (credit applies, warning fires, never silenceable)
  for evaluations outside the fitted database — including, as of the review remediation, a
  STANDING `configurationTransfer` (review A-1: all 320 fitted points are CONFINED jets and this
  product's jet is UNCONFINED in an open pool, which the literature identifies as the lower-CHF
  configuration, so the transfer is optimistic-direction and unquantified) and a
  `cellConsistencyTransfer` / `footprintSpan` pair that close the over-determined
  (N, pitch, target) spec (review A-2). Note for the record: this product's pools sit at
  ρf/ρg 161–295 against a database topping out near 96, so the density-ratio transfer warning
  fires on essentially every jet-enabled run. That is correct and the band will not be tuned to
  silence it. Fins: no credit, no penalty — the flat-plate epistemic status and the "fin-tip
  dryout risk" wording stand. The printed claim stays *"threshold check with a jet-informed
  ceiling (correlation transfer), not a burnout prediction."*
- **Tier 2 REJECTED** (jet `h` in the single-phase region): at design load the plate is in FDNB
  where jet `h` ≈ Cooper `h` by the same velocity-insensitivity result, allowable power is
  decided at the ceiling, and under fins no validated single-phase jet correlation exists.
- **Composition is the point.** Amendment 2026-08-17's invariant means the CHF-margin resolution
  exit (5e-3, both engines) inherits the jet ceiling automatically, plate-local and coupled. No
  second constant, no edit to the exit; inheritance is proved by test. The F1 caveat in both
  constant headers is a hard epic obligation: jet-enabled landings sit at higher superheat, so
  the arc RE-MEASURES the exit-band envelope on a jet-enabled CHF-bound rig and records that
  5e-3 still bounds it — and STOPS for a user decision if it does not.
- **Byte discipline**: zero existing golden movement (all 43 cases and every jet-absent
  population byte-frozen against `main@d260749`, proved with a dump-SHA matrix); new jet
  fixtures additive via the sanctioned missing-file path only; native-first, with the web twin
  landing before any jet golden exists.

## Amendment 2026-10-30 — E15 PROPOSED: secondary coolant loop (pumped single-phase loop, fluid-agnostic)

**E15 is PROPOSED** (not yet adopted): `docs/PLAN-E15-kickoff.md` (decisions D-E15-1..18;
milestones α fluid source / β closed loop / γ evaporator-UA sink / δ Builder coupling / ε pump
curve / ζ loop panel; status skeleton `docs/design/e15-coolant-loop-status.md`). Owner's
objective (2026-10-30): the business builds large sub-ambient water-loop chillers, and neither the
Builder nor the Plate Lab can represent the pumped secondary coolant between the chiller's
evaporator and the cold plate without hand-iterating numbers between two panels. Owner's scope
instruction, verbatim: *"It doesn't have to be brine; we should attempt to add most reasonable
fluid, such as IPA, regular water, or custom fluid with set params."*

- **What exists (audit in the kickoff, with file references).** The single-phase channel closure
  (`libs/plate/src/channels/singlePhase/`) is already fluid-agnostic on a `LiquidPropTable`; its
  feed hard-codes Water (`app_state.cpp:1937`) and the table builder is HEOS-only
  (`solver_thread.cpp:219-256`). The E13/P2 loop of plates (`cryo/plate_loop.hpp`,
  `coupled/src/plate_loop.cpp`, the `plate.loop` block, the Loop card) carries a coolant state
  through stations but has no pump, lines, sink or inventory, and its fluid combo lists only the
  refrigerant list. The cycle already models a secondary medium at the evaporator
  (`EvaporatorThermal{UA, mediumInletT, mediumFlowCapacity}`, `singleStage.cpp:121-125`) — typed by
  hand. Both "Apply to loop" paths write into the DX coldplate node; nothing writes to the
  Evaporator part. CoolProp's incompressible backend (glycols, alcohol brines, salts, water, with
  `T_freeze`) is compiled but unreachable through `PropsAPI`; isopropanol exists only as the E7
  bath's 8-knot table.
- **What E15 does.** ONE fluid door (`CoolantFluidSpec`: CoolProp liquid / incompressible solution
  with mass fraction / native library table (IPA) / custom knots) resolving ONCE at prep into the
  shipped `LiquidPropTable` — the determinism rule for properties: fixed knot count, built from
  the spec only, the loop CoolProp-free, knots + SHA in the dump. The E13/P2 loop GROWS a trailing
  optional `secondary{fluid, pump, lines, sink}`: the plate's coolant inlet becomes a DERIVED loop
  state (pump → supply line → manifold → return line → sink → pump) closed on one scalar
  (`T_{ret}`) by damped Picard with a data-deterministic mK exit (nothing differentiates through
  it). Sinks in cost order: setpoint (today's authored inlet, the byte gate), evaporator-UA
  (`hxHeatFlow`, the Builder's own evaluator), from-cycle (a `withThermalEvaporator` sibling of
  `withImposedLoad`; `coupled.cpp` untouched). The Evaporator part becomes the receiving end of a
  NEW apply verb; the DX apply verbs are untouched. Lines reuse `singlePhaseDP`/Churchill with the
  coolant's `\rho, \mu`; pump fixed-flow first, curve-vs-system-curve by fixed-40 bisection later.
- **Byte discipline.** Every input opt-in, absent ⇒ byte-identical; `(NO BUMP)` entries in both the
  `types.hpp` ledger and `PLATE_LOOP_ENGINE_VERSION`'s; proved by SHA matrices over the committed
  fixtures. Web untouched (`git diff --stat -- src` EMPTY per lane); the `loop` subtree is already
  preserved raw.
- **Open owner decisions** (kickoff § "Owner decisions needed before M1 starts"): extend `plate.loop`
  vs a separate block; custom-fluid authoring as knots only; fixed-flow pump in M1 with the curve
  in M4; the initial fluid library; standalone UA sink before the Builder binding.
- **Preconditions recorded:** the CoolProp submodule is not checked out in this clone; the
  toolchain is at `C:\cryo-toolchain` (CLAUDE.md says `D:`); no Node on the box.

## Amendment 2026-10-31 — native CAD authoring and durable projects

The native CAD experience now owns optional embedded STL geometry inside v5 projects,
revision-aware component identity, explicit review of uncertain source-body mappings and hidden
components, and grouped Plate Lab undo/redo. The design and validation surface are recorded in
`docs/design/native-cad-document.md`. Exact geometry retains names, material/power associations,
visibility and import transforms across filenames and triangle/component reorderings. Changed or
missing components require explicit remapping instead of silent reassignment or an automatic
analytic-body solve. The app and standalone lowering restore saved geometry without an external
STL and refuse unresolved revisions. Legacy web v5 designs and document extensions remain
readable/preserved. STEP and a CAD kernel are outside this landing; the web engine is unchanged.

The same batch adds cursor-anchored zoom, pan, standard/orthographic views, physical-resolution
Plate Lab rendering with an explicit scale control, a draggable world-space ruler, direct
load/region selection and editing, and continuous precision authoring. It removes the forced
0.5 mm snap and audited UI-only limits while keeping engine allocation guards. Interaction
decisions are in `docs/design/native-cad-interaction.md`; command evidence is in
`docs/design/native-cad-status.md`.

## Amendment 2026-10-31 — GPU-resident native Plate Lab preview

The owner's sample-plate dragging report exposed CPU rasterization behind the native Vulkan
window. The interactive CAD, thermal surface and temperature relief previews now render from
persistent device-local geometry on the window's GPU. Camera frames update uniforms without
rebuilding meshes or uploading full images. Cached geometry/history/placement data remove
additional repeated CPU work during navigation. Physical framebuffer resolution stays the
default. CPU headless rendering and thermal solver arithmetic remain unchanged. Architecture,
failure handling and residency/performance gates are in `docs/design/native-plate-gpu-preview.md`;
local results are appended to `docs/design/native-cad-status.md`.

## Amendment 2026-10-31 — open-source web and native

The owner has superseded the closed-native product decision: both implementations are open
source. The 2026-08-04 retirement of cross-engine mirror discipline and the per-engine
compatibility, determinism, validation and architecture rules remain in force. The owner confirmed Apache License 2.0 for both implementations; the project grant and
copyright notice are in `LICENSE` and `NOTICE`. The remote root `LICENSE.txt` is retained
and contains Apache HTTP Server notices. Third-party components retain their own licenses. The earlier web-only export
and its proprietary boundary are historical, not the publication model for this repository.
See `docs/legal/license-posture.md` for the current distribution and notice paths.

## Amendment 2026-10-31 — E16 adaptive Cartesian backend direction

The owner selected adaptive Cartesian discretization as the production direction, with an
explicit Uniform/manual override retaining the existing voxel solver and user-selected size.
The execution sketch is recorded in [PLAN-E16-kickoff.md](PLAN-E16-kickoff.md), decisions
D-E16-1 through D-E16-15 and phases α through θ. Implementation is not started; the
native-first sequence and algorithm choices require the stated qualification gates.
Status/evidence lives in [e16-adaptive-cartesian-status.md](design/e16-adaptive-cartesian-status.md).

Existing designs with no new mode retain uniform execution and absent-field byte behavior.
Physical assignments outlive meshes; changes from Adaptive to Uniform are explicit. Geometry,
coarse/fine conservation and consistency, deterministic refinement, coolant exchange and
fixed-mesh transient qualification are separate gates. STEP import and full CFD are not implied.
Phase η establishes engineering readiness; phase θ owns UI integration and workflow acceptance.
The [UI code audit](design/e16-ui-adaptation.md) identifies concrete consumers and task gates
against CAD PR #83. Shared UI/backend contracts start in α and field adapters accompany γ, ε
and ζ; θ is not a postponement of all UI work. Both η and θ must pass before the Adaptive
default is promoted for supported new projects.

## Amendment 2026-10-31 — E16 implementation started

Following the owner's authorization to work through α–θ, the first increment implements the
optional version-1 discretization schema, native persistence/history/lowering, web preservation,
early execution refusals for unavailable Adaptive requests, and explicit native Uniform/manual
recovery. A physical-position field-access contract has a tested Uniform adapter. In parallel,
a Cartesian box-partition primitive provides deterministic refinement and explicit face patches.
The implementation contracts and prototype boundaries are recorded in
[e16-alpha-contracts.md](design/e16-alpha-contracts.md) and
[e16-adaptive-mesh.md](design/e16-adaptive-mesh.md).

The status ledger records local native and web checks and live mode/recovery/undo evidence.
α, β and early θ work are in progress; no phase [F] gate is closed. CAD classification, adaptive
thermal conduction, coolant coupling, fixed-mesh transient integration and full UI adoption
remain subsequent work. Adaptive is not yet an executable plate mode or the new-project default.

Parallel work then added structured preparation/job contracts and a box-only hybrid diffusion
candidate with coarse/fine affine, material/contact, independent heat-balance and manufactured
solution tests. Three small Uniform baseline workloads have reproducible input/binary/output
identities. The candidate's definition and limitations are recorded in
[e16-adaptive-diffusion.md](design/e16-adaptive-diffusion.md), with baseline observations in
[e16-baseline-workloads.md](design/e16-baseline-workloads.md). These increments do not close
any phase [F] or enable adaptive CAD/plate execution.

## Amendment 2026-11-01 — E16 native execution and bounded adoption matrix

The native Adaptive path now executes validated whole-cell Cartesian geometry, CPU HMM
conduction, physical loads/contact, outer resolution checks, admitted channel/loop closures and
fixed-mesh transient replay. It publishes actual leaves and physical patch traces rather than a
fabricated Uniform field. The Uniform implementation and legacy absent-mode behavior remain.
Web preserves native Adaptive specifications and refuses their execution.

The owner's direct-manipulation decision supersedes the global combined-face Load Map: click
and drag a load in CAD, undo the complete drag once, and right-click for exact offsets,
dimensions, watts and Delete. The Loads inspector and optional selected-face diagram support
this workflow. Physical sections, comparisons, engine flux readouts, prepared geometry and
revision-scoped jobs keep display sampling separate from solved resolution.

[Release qualification](design/e16-release-qualification.md) records the concrete capability
matrix, CPU/resource envelopes and accepted scope. Whole cells, bounded CAD/contact/channel
admission, frozen transient coolant closure and CLI steady exports are explicit choices.
Adaptive GPU, arbitrary CAD repair/CFD, dynamic transient regridding, GUI steady export and a
manual local-refinement editor remain outside this initial release.

New eligible generic projects use explicitly authored Adaptive policies. The balanced
waterblock template authors a 0.5 mm minimum; five admitted bath/pool templates use the 0.25 mm
policy. TEC, jet and the unqualified experimental SC template retain explicit Uniform defaults
with a creation notice. Existing saved policies are never replaced by these recommendations.
Final η/θ closure and shell activation are recorded in the
[status ledger](design/e16-adaptive-cartesian-status.md); the earlier dated "not executable"
entries describe their original increments, not the present implementation.

## Amendment 2026-11-01 — Adaptive GPU execution and editor object boundaries

Following the owner's request, Adaptive now has optional Vulkan f64 CSR execution. The
qualified CPU path remains the default/reference; the existing session GPU control applies to
both discretization methods. Geometry, HMM assembly and physical flux/result reconstruction
stay on CPU. Device candidates pass an independent host true-residual check. Unavailable or
failed GPU execution retries the same Adaptive system on CPU with visible provenance;
cancellation does not trigger that retry. Retained transients own their original executor for
replay across worker preference changes.

The initial E16 CPU-only adoption statement is superseded for this optional execution path.
Private per-context dispatch preserves the live window's Vulkan tables. Exact new kernels,
shader/compiler provenance, resource limits and executed checks are in
[e16-adaptive-gpu.md](design/e16-adaptive-gpu.md). No hardware-dependent elapsed-time decision
enters the engine and no default is changed based on these measurements.

The owner also requested stronger visual separation between object editors. Individual surface
loads, bodies, regions and related groups now have filled headers, padded backgrounds, stronger
outlines/accent edges and spacing. Existing section frames are more visible. Direct CAD
commands, physical inputs, history and save behavior remain the same.

## Amendment 2026-11-17 — E17 and E18 opened: roadmap phases 1 and 2

The owner instructed on 2026-11-17 that the phase 1 and 2 plan be executed by coding agents.
Phase 1 opens as E17 and phase 2 as E18. The ten build specs are in [specs/](specs/README.md),
with the [Overview](specs/plan/overview.md) and the [Software plan](specs/plan/software-plan.md).
Each epic has one kickoff and one status table: [E17](PLAN-E17-kickoff.md) with
[e17-document-workflow-status.md](design/e17-document-workflow-status.md), and
[E18](PLAN-E18-kickoff.md) with [e18-plate-authoring-status.md](design/e18-plate-authoring-status.md).

The nineteen open decisions in the Overview are accepted by default at their recommended answers,
under the owner's instruction to execute the plan. They are recorded as D-E17-1 to D-E17-10 and
D-E18-1 to D-E18-9, and the owner may amend any of them. Each kickoff adds one further decision
(D-E17-11, D-E18-10) that takes the specs' own open questions at their recommendations; a question
the spec leaves without a recommendation stays open for the owner. Where a recommendation holds a
check only a person can make, the decision stays accepted and the check is listed as outstanding.

Spec IDs and step IDs stay the primary labels, and the Greek tags follow landing order. E17: α is
1A, β is 1B, γ is 1C, δ is 1D. E18: α is 2B, β is 2C, γ is 2D, δ is 2A, ε is 2E, ζ is 2F. Step
branches are `agent/e17/...` and `agent/e18/...`. Each step is one pull request into the
integration branch `agent/e17-e18-integration`, and nothing merges to main without the owner.

Phase 1 build steps are [S] unless clearly beyond that, in which case [O]. Phase 2 build steps are
[O], except documentation-only or web-note steps, which may be [S]. A step that changes an
[F]-owned contract header keeps its implementing tier, and its header diff is listed in the epic's
single [F] work item and reviewed by the top-tier model. The adversarial review before each gate
is [F].

The build machine is Linux aarch64 (GCC 13.3, CMake 3.28, Ninja 1.11, Node 22.22), native preset
`dev-linux-gcc`. Native ctest at `195252e` passes 242 of 243 tests, and `plate::adaptive_channels`
is the recorded baseline exception. The web gate baseline (`npm run gates:web` on main) passes, with
2069 tests and all 48 goldens matching, 31 of them through the off-environment tolerance gate. No
build step has been started. Three consequences follow. Code in `_WIN32` branches is
compile-checked by a mingw-w64 cross build where that works, and is never executed here.
`release.ps1`, `run-gpu-gates.ps1` and the `native-msvc` check stay with the owner's Windows
machine before anything merges to main. Web goldens are minted on win32/node24, so `goldens:check`
here is a tolerance gate, and any expected file regenerated here is re-minted there before merge.

These stay with the owner and are not done: naming the gate-1 tester, the ANSYS engineer and the
feedback owner; freezing and sending the reference case; the release cut; the gate-1 run-through
(1D.6); the ANSYS twin results (V2) and the comparisons that need them (V4, V5); and the bench
campaign (V7).

Later the same day the owner made Linux aarch64 a supported platform (D-E17-12): "I don't mind that
we add ARM64 compatibility, even adding that as part of the goal." A failure on this platform is
fixed, not excepted; features the specs call Windows only get POSIX implementations whose tests
execute here; and numerical code may not depend on the width of `long double`. The E17 kickoff adds
a platform track, P1 to P4. P1 fixes `plate::adaptive_channels`, whose cause is a convexity check
that tolerates no 1-ulp error in its input points: it passes on 80-bit x87 `long double` by luck and
fails on aarch64's 128-bit type. The kickoffs also record the top-tier model's rulings on the places
where the specs, the Overview and the Software plan disagree, pending the owner's confirmation.

## Amendment 2026-11-17 — E18 2B.1: the plate-local port frame and three engine bumps

E18, milestone α, step 2B.1 ([spec 2B](specs/2B-click-to-place-ports.md), "Coordinate frame" and
"Engine versions"). Decisions cited: D-E18-2 (release notes plus the run-history "engine updated"
status tell users that numbers changed; no one-time notice, per the [F] ruling of 2026-11-17) and
D-E18-10.

**Frame decision.** Channel ports (`ChannelFlowSpec` inlet and outlet) are plate-local: metres
from the plate mesh's bounding-box minimum. Every port writer already assumed this, and the
Adaptive path already subtracted the minimum. The Uniform voxel path did not: it tested ports
against `grid.origin`, the raw mesh minimum, so ports on a centred, load-face-rotated or offset
import missed the channel mouths and the couple fell back to uniform h. Both engines now resolve
ports through one function, `resolveChannelPorts(grid, inlet, outlet, meshMin, addedLayers,
plateTopLayer)` in `channels/label` (the web form has no layer arguments). It shifts a box's
bounds or a sphere's centre by `meshMin`, then runs `classifyVoidsSealed`, `labelComponents` and
`resolvePorts` and returns all three results. The three native and three web couple
orchestrators (E1 two-phase, E7-SP single-phase, E7-SC supercritical) call it with
`meshMin = meshBounds(input.mesh).min`, never `grid.origin`, which body and IHS layers move. A
mesh whose minimum is (0, 0, 0) gives byte-identical port resolution, because adding 0 changes
no coordinate. Out of scope and unchanged: the bath seal and the preset void checks, whose
meshes start at the origin.

**Engine versions.** Each stamped version string now has one definition: the native
`E7_SP_ENGINE_VERSION_NATIVE` is an alias of `cryo::E7_SP_ENGINE_VERSION` in `types.hpp`. The
fix moves results, so E1 goes from `e1-0.2.0` to `e1-0.3.0` (native `channels/couple.hpp`, web
`channels/couple.ts`, and the `TS_E1_ENGINE_VERSION` mirror in `types.hpp`), E7-SP from
`e7-sp-0.2.0` to `e7-sp-0.3.0`, and E7-SC from `e7-sc-0.1.0` to `e7-sc-0.2.0`, on both engines.
2D later moves only the native single-phase version; the web stays at the 2B value. The
`types.hpp` change is listed in the E18-F1 [F] work item.

**Goldens.** All 48 web expected files were regenerated with `npm run goldens:gen` on the Linux
aarch64 build machine. Compared against a regeneration of the same tree before the fix, every
file differs only in its engine version strings: no golden number moved, as expected, because
every golden case with ports uses a mesh whose minimum is (0, 0, 0). The files now record
linux/node22 and must be re-minted on win32/node24 (`node scripts/generate-goldens.mjs --write
--force`) before anything merges to main. The native module fixtures keep their engine labels;
the native couple test ignores them.

## Amendment 2026-11-24 — E18 2C: the thin-feature warning

E18, milestone β, spec 2C ([2C-thin-feature-warning.md](specs/2C-thin-feature-warning.md)), steps
2C.1 to 2C.5 with 2C.3b. Decisions cited: D-E18-4 (Warning severity and two cells across, coolant
gaps included; revisit after the false-alarm count on `cpu-evap.stl`, recorded below), D-E18-2
(users learn of changed numbers from the release notes and the run-history status; 2C changes no
number, so it carries no version bump), and D-E18-10 (spec 2C's open questions at their
recommendations; question 5 assigns this amendment to E18 under D-E18-4). The evidence is in
[e18-plate-authoring-status.md](design/e18-plate-authoring-status.md).

**Codes.** Three native warning codes, registered in `warnings_registry.cpp` beside
IHS_THIN_GRID and emitted at most once each per result: THIN_FEATURE_LOST {Warning},
THIN_FEATURE_UNRESOLVED {Warning} and THIN_FEATURE_CHECK_SKIPPED {Info}. Warning keeps the
headless `--run-plate` exit code at 0 and the red banner above Tmax quiet (2C question 1). Each
message names the thinnest feature of its code (wall or gap, thickness, location in mm, the cell
size, the cell size that resolves it, and how many others there are). The web engine has no thin
check and is unchanged; the web app gains no code, string or golden.

**Measurement.** `measureThinFeatures` casts, from every plate-mesh triangle centroid, one ray along
the inward normal (a wall probe) and one along the outward normal (a gap probe), keeps the nearest
opposing hit (normals at least 150 degrees apart, beyond a floor of 64 float epsilons of the bounding
box span), and is independent of any grid. The tolerance is `\epsilon = 4\,\varepsilon_{f32}\max_i |x_i|`
over the mesh coordinates. A budget of 20,000,000 ray-triangle tests stops the pass with
THIN_FEATURE_CHECK_SKIPPED and no partial result.

**Rule, Uniform.** A probe of thickness `t` in a voxel grid of size `h` is under-resolved when
`t + \epsilon < 2h`, where 2 is `kMinCellsAcross`. Under-resolved probes are grouped by union-find
over their source, hit and edge-adjacent triangles; a group under `h^2` of area is dropped. A group
is Lost when over half its probe midpoints lie in a voxel of the wrong occupancy (void for a wall,
solid for a gap), and Unresolved otherwise. The recommended size is
`\mathrm{floor_{2sf}}\left(\frac{t + \epsilon}{2}\right)`, the one rule shared with the E14 voxel
advisor and 2A's wall hint. `preparePlate` applies it between the voxelization check and the
NO_SOLID_VOXELS guard, so a plate thinner than one voxel refuses with both codes.

**Rule, Adaptive** ([F] ruling 21). On a graded octree a probe crosses leaves of different sizes, so
thickness is counted in cell widths along the probe: `S = \sum_i \ell_i / h_i`, with `\ell_i` the
probe length inside leaf `i` and `h_i` that leaf's size. A surviving feature is Unresolved when
`S + \epsilon / h_{min} < 2`, where `h_{min}` is the smallest leaf the probe crosses over a length
greater than `\epsilon`. On leaves of one size this is the Uniform rule `t + \epsilon < 2h` exactly.
Adaptive Lost keeps the Uniform test, the majority of probe midpoints in leaves of the wrong
occupancy, and since 2C.3b its text names `h_{min}` in the spec's wording ("at a cell size of"),
the same as the Unresolved text ([F] ruling 22). The measurement is taken once per Adaptive
simulate and classified against each published pass; diagnostics carry the feature's location and
the RefineRegion action, and an E16_GEOMETRY_UNRESOLVED refusal keeps its text and appends the
nearest thin feature's thickness and a minimum cell size. The walls of the four pool presets come to
`S = 1.999999` and are silent only through the tolerance term, exactly as a Uniform wall of
`t = 2h` is silent; a change to `\epsilon` moves both together.

**Versions.** No engine-version bump and no design-file change. Temperatures and every numeric result
field are byte-identical; only warnings are added on meshes that trigger the check.
`AdaptivePlateField::algorithmVersion` is unchanged. No stored native fixture changed: the native
byte gates compare a run with a rerun.

Recorded, accepted: `compareWarningSets` (`native/tests/support/golden.cpp`), the comparison of the
retired cross-engine warning-parity gate, drops an actual entry whose code starts with
`THIN_FEATURE_` when the expected side has no entry with that code, and filters nothing else. Web
goldens never carry the native-only check. Without the filter, `cpu::golden_support_test`,
`plate::flooded_coolprop`, `plate::tec_golden_test` and `coupled::coupled_golden` fail; with it the
whole native battery passes with no expected file edited. 2D's web tie-back reuses this comparison
and adds no filter.

**Measured for D-E18-4** (2C.5, Linux aarch64, 2026-11-24; each figure the minimum and range of at
least five runs on a shared machine). On `cpu-evap.stl` as `cpu-evap-import.design.json` imports it
(body 0 hidden, 3,862 triangles), the 1 mm voxel run finds 62 thin groups: 59 Lost gaps and 3
Unresolved walls. Three are features of the part, under two cells at 1 mm: a 1.19 mm gap that the
grid fills, a 1.41 mm floor and a 1.48 mm wall. The other 59 are slivers around the 55 mm rim, at
heights 0 to 7 mm in the solved frame (58 gaps of 0.0184 to 0.0190 mm and one wall of 0.0136 mm), about one fiftieth of
a voxel. They read as artifacts of the CAD export or of the assembly's mating faces, not as features
any voxel size here could resolve; the owner can confirm against the CAD model. Both warnings that the
run shows name a sliver as their thinnest feature, with a recommendation of 0.0092 or 0.0068 mm and
the sentence that this exceeds the cell cap, and count the real features among the others. Adaptive
refuses this mesh (E16_GEOMETRY_INVALID, intersecting surface triangles), so it has no Adaptive count.
Both messages also offer Adaptive meshing at that minimum cell size, which this mesh cannot take:
Adaptive refuses it with E16_GEOMETRY_INVALID. The offer follows the spec's rule, which judges the
design's composition and not the mesh, so on the one real shipped plate the default run warns twice
and recommends an action that fails. The owner decides whether this changes the severity, the
threshold or the Adaptive offer.

The cost crosses the 5 percent line that spec 2C's risks table sets for repeated preparations.
One measurement of `cpu-evap.stl` takes 15.2 to 28 ms (the minima of the per-run figures to the
largest single run). It is 4.5 to 8.8 percent of a single 1 mm
Uniform run on the CPU backend and 3.4 to 4.1 percent on the GPU backend, but every preparation
measures again: 11.1 to 11.2 percent of the cycle-coupled searches on `cpu-evap.stl` in
`coupled::coupled` (3 mm voxels), 6.8 to 8.2 percent of a plate-only solve-for at 1 mm, and 81 to 83
percent of the same solve-for at 3 mm. On Adaptive the check is 0.076 to 0.081 percent of
`cryostudio::e16_defaults`. The spec's mitigation, a measurement cached across preparations through
a trailing `preparePlate` parameter as Adaptive already does, needs engine edits beyond 2C's change
table (the solve-for and coupled orchestrators) and is not built in 2C.5; it is follow-up step
2C.5b ([F] ruling 28 of the E18 kickoff), which re-times the three repeated cases. The Windows
timing is not measured.

Added 2026-11-24 (2C.5b, [F] ruling 28): the cache is built. `ThinFeatureMeasurementCache`
(`thin_features.hpp`), keyed on the exact bytes of `mesh.positions` and the triangle-test budget,
reaches `preparePlate` through a trailing parameter; the solve-for controller and the
cycle-coupled search each share one, and an Adaptive run measures only at the first pass that
classifies or writes a refusal suffix. Warnings are byte-identical with and without it. Re-timed
by 2C.5's method (seven alternating rounds with the cache on and forced off, minimum to maximum,
Linux aarch64, other lanes running, 1-minute load 15.7 to 26.7): the 64 consecutive `cpu-evap.stl`
preparations of `coupled::coupled` measure 16 times (once per search) instead of 64, and the check
falls from 11.35 to 11.48 percent of their span (0.971 to 0.976 s of 8.50 to 8.58 s) to 3.23 to
3.27 percent (0.252 to 0.256 s of 7.76 to 7.86 s); the plate-only solve-for at 3 mm falls from
0.352 to 0.377 s, 83.4 to 84.9 percent of it the check, to 0.068 to 0.090 s, 26.5 to 35.4 percent,
one measurement being the floor for a run that cheap; at 1 mm the check falls from 7.1 to 8.9
percent to 0.48 to 0.82 percent. A refused Adaptive run on `cpu-evap.stl` no longer measures. The
Windows timing is not measured.

## Amendment 2026-11-24 — E18 2D: the native single-phase duct model supersedes D-E7-8 natively

E18, milestone γ, spec 2D
([2D-corrected-coolant-pressure-drop-and-laminar-heat-transfer.md](specs/2D-corrected-coolant-pressure-drop-and-laminar-heat-transfer.md)),
steps 2D.1 to 2D.7. Decisions cited: D-E18-6 (approve the duct-shape and entrance model on the
desktop with a dated plan amendment, the H1 wall condition and a fixed port loss coefficient, while
the web keeps `Nu = 4.36`; this is that amendment), D-E18-2 (users learn of the changed numbers from
the release notes and 2E's "engine updated" status; no one-time notice), D-E18-5 (serpentine
pressure drop is labelled a lower bound; turn losses wait for 2D-B), D-E18-8 (the web keeps its
model and gains one tooltip sentence) and D-E18-10 (spec 2D's open questions at their
recommendations; question 1 is answered by this amendment). The [F] rulings that settled what the
spec left open are 26, 30, 34 and 37 of the E18 kickoff. The model is written up in
[sp-duct-model.md](design/sp-duct-model.md); the evidence is in
[e18-plate-authoring-status.md](design/e18-plate-authoring-status.md).

**What is superseded, and where.** D-E7-8 ([PLAN-E7-kickoff.md](PLAN-E7-kickoff.md)) pinned the
single-phase closure to the shipped `singlePhaseNu`, the fully developed laminar `Nu = 4.36`, and
the hydraulics to the round-pipe `singlePhaseDP`. In the native engine only, the single-phase
channel march now charges apparent friction from the channel's duct shape (Shah and London
`fRe_D`, Jones' laminar-equivalent Re, the Muzychka and Yovanovich developing-flow term), plenum
port losses (`K_{in} = 0.5`, `K_{out} = 1.0` at `G_c = \dot{m}/A_c`) and a mid-flux acceleration,
and the h field takes the bin-mean laminar value of the duct shape and the thermal entrance,
`Nu_{lam} = \left(Nu_{H1}^5 + Nu_{Lev}^5\right)^{1/5}`, inside the existing transition blend. H1 is the
point value; `Nu_T / Nu_{H1} = 0.83` on a square is the stated lower bound. Both Uniform and
Adaptive runs use it. `singlePhaseNu` and `singlePhaseDP` keep serving the two-phase, supercritical
and refrigerant-line callers unchanged. D-E7-8's other clauses (single-phase as a discriminant on
`ChannelFlowSpec`, the sensible march, `T = T(h_{local})`, the reuse of the labelling, binning,
flow split and outer loop) stand. The web engine keeps D-E7-8 in full.

**Versions.** The native single-phase engine moves alone to a new series, `e7-sp-native-1.0.0`
(`E7_SP_ENGINE_VERSION` in `types.hpp`, with `E7_SP_ENGINE_VERSION_NATIVE` its alias); the web
stays at `e7-sp-0.3.0`, 2B.1's value, and the mirror between the two is broken on purpose. Uniform
single-phase results stamp it as `provenance.engineVersion`; Adaptive results keep their
`algorithmVersion` there and stamp it in the new optional `provenance.channelsEngineVersion`,
present only when single-phase channels ran. Export stamps name it as `;channels=<v>`. No
design-file key is added or removed, and no design-file version moves.

**Results.** `ChannelResult::dPParts` (`friction`, `ports`, `acceleration`, Pa) is present only on a
single-phase channel the pressure floor did not act on and whose drop was not clamped at zero, so
its parts always sum to the channel's `dP` ([F] rulings 30(c) and 37). Absent fields write no key,
so two-phase, supercritical, bath, E0 and transient dumps are byte-identical. On the single-phase
Waterblock golden the native self-golden against the web oracle: mean h 628.5 to 2277.6 W/m²K, peak
temperature 367.20 to 325.16 K, Rjc 0.324 to 0.110 K/W, channel pressure drop 29.1 to 63.5 Pa. The
native self-golden `validation/golden/expected/native-sp/plate-sp-waterblock.json` replaces the web
parity gate for those fields; the web tie-back keeps the mixed exit temperature, the flow split and
the warning codes. The E15 loop-fixture SHAs and walkthrough values were re-recorded in
[e15-coolant-loop-status.md](design/e15-coolant-loop-status.md).

**Presentation.** The native Plate Lab chip reads "single-phase h: developing laminar, duct
shape", with the model's uncertainty, the lower-bound sentence for serpentine and manifold plates
and the engine version in its tooltip; a "ΔP split" row shows the highest-ΔP channel's parts where
that channel carries them; the channel table prints ΔP with its unit. `plate_summary` gains
`dP_friction`, `dP_ports` and `dP_accel` (kPa) per channel with `dPParts`, additive under 1C's rule.
The string-parity manifest no longer lists the single-phase chip or the channel table's
"ΔP (kPa)" header, which are now native-only text.

**Per-environment pins.** The native self-golden, the curve suction, the two residual pins and the
E15 loop SHAs were minted on Linux aarch64 (GCC 13.3). They stay per-environment pins until the
owner's Windows build reproduces them; a mismatch there on the self-golden is an owner decision
between a per-platform golden and the `CRYO_GOLDEN_BYTE_REFERENCE` tolerance tier, never a silent
re-mint ([F] rulings 8, 30 and 34).

Recorded, open for the owner: 2D question 2's bend-K source for mm laminar channels, which 2D-B
needs; 2D question 5, calibration multipliers, which waits for bench data (V7).

## Amendment 2026-11-24 — E18 2A: the parametric cold-plate generator

E18, milestone δ, spec 2A ([2A-parametric-cold-plate-generator.md](specs/2A-parametric-cold-plate-generator.md)),
steps 2A.1 to 2A.4 and 2A.6; 2A.5, the web half, is on hold with the web app (E17 ruling 31).
Spec 2A's change table asks for a kickoff and a status table of its own and an amendment "opening
the epic". Under the rule of one kickoff and one status table per epic, and E18 [F] ruling 4, 2A
has neither: its decisions and rows are in [PLAN-E18-kickoff.md](PLAN-E18-kickoff.md), its evidence
in [e18-plate-authoring-status.md](design/e18-plate-authoring-status.md), and this amendment records
2A inside E18, which the amendment of 2026-11-17 opened. Decisions cited: D-E18-1 (loads anchor to
the plate centre on a resize, with a notice for any load that overhangs), D-E18-5 (serpentines solve
on the Uniform grid and their pressure drop is labelled a lower bound; turn losses wait for 2D-B),
D-E18-8 (the web preserves the block and refuses to solve it) and D-E18-10 (spec 2A's open questions
at their recommendations; question 5 assigns 2A to E18, milestone δ). The [F] rulings that settled
what the spec left open are 27, 35, 39, 40 and 42 of the E18 kickoff.

**What the desktop app gains.** The Geometry card's "New cold plate" builds a parallel-bore or
serpentine liquid cold plate with ports, single-phase water and, on a plate with no load, a
centred 200 W die, and its "Cold plate parameters" card rebuilds the 3-D plate whenever a dimension
is committed; one committed field is one undo step. Parallel plates take Adaptive at a 0.5 mm minimum cell; serpentines take Uniform at
0.5 mm, because Adaptive coupling does not qualify a multi-pass channel. Detach keeps the mesh and
drops the parameters; Regenerate rebuilds the plate from them after a hand edit.

**Geometry.** `generateColdPlate` emits the cavity as the union of channel (and, for a serpentine,
turn) rectangles on a breakpoint grid, as inward float32 quads with no T-junctions, in a plate that
spans the origin to `(L, W, H)`. Ports are derived from the parameters, never stored as authored
coordinates: each is a band from the mouth 2 mm into the channel, spanning the channels it feeds in
y and the channel depth in z, each bound moved outward by 1 µm (ruling 27, which amends the spec's
full-width bands). A wall under `kMinGeneratedWall` (0.5 mm) is refused; a wall under two cells of
the active cell size gives a hint and not an error.

**Design file.** A new optional `plate.generator` block, version 1, present only while a generator
is active, between `meshImport` and `geometry`; the design file stays at v5. Without the block a
design saves and solves byte-identically, so no golden is regenerated and no engine version moves.
The mesh is still embedded; a block with no geometry is regenerated on open and in lowering, and a
block that cannot be read is kept verbatim and read-only. The format is written up in
[native-cad-document.md](design/native-cad-document.md), "Cold plate parameters".

**Gate.** `cryostudio::plate_e2e_generator_mesh` (no CoolProp) and `cryostudio::plate_e2e_generator`
open the serpentine fixture `validation/designs/plate-generated-serpentine.design.json`, which embeds
no geometry, save it, reopen it and solve both to byte-identical dumps with no `CHANNEL_PORT_LEAK`.
Their SHA-256 pins of the saved design and of the dump were minted on Linux aarch64 (GCC 13.3). They
are per-environment pins until the owner's Windows build reproduces them; a mismatch there is an
owner decision between a per-platform pin and a tolerance tier, never a re-mint on Windows ([F]
rulings 8, 30 and 34). The pinned dump is a single-phase water solve whose property table CoolProp
seeds, which is where a Windows difference is most likely.

Recorded, open for the owner: spec 2A question 2 (whether `portDiameter` later drives a real bore);
what New cold plate does with the loads and blocks of the design it replaces (ruling 35(e) and (f));
and ruling 35's carried item, which 2A.4 and 2A.6 leave as built: New cold plate over a readable
version-1 block keeps the old block's unknown keys (any pattern) and, Parallel over Parallel only, a
hand-written `firstPass`, because the file cannot tell a replacement from an edit. The new on-screen labels go into
`docs/user/getting-started.md` with step 1D.3, which creates that guide (ruling 42). Spec 2A's
test 10, the manual build-and-iterate script, is the owner's and has not been run.

## Amendment 2026-11-24 — E15 adopted; M5 built by E18 2F

E15, the secondary coolant loop, is adopted. Its adoption gate (the kickoff's status line) was the
owner's answers to its questions and the merge of the M0 PR. The owner answered Q1 to Q3 on
2026-10-30 and Q4 and Q5 took their recommendations; M0 to M4 reached `main` as the stack that
PR #80 merged on 2026-10-31. The amendment of 2026-10-30 above recorded E15 as PROPOSED, and it
stands as the record of that day. This amendment adds no decision number: E18 assigns no new
D-E15 number, and spec 2F cites D-E18-10 for the open questions it settled.

**State of the milestones.** M0 (fluid source), M1 (closed loop, lines, fixed-flow pump, setpoint
sink), M2 (evaporator-UA sink and closure), M3 (Builder coupling) and M4 (pump curve) are on
`main`, each with its rows in [e15-coolant-loop-status.md](design/e15-coolant-loop-status.md).
E18 2D replaced the plate's single-phase march inside every loop, so the E15 loop-fixture SHAs and
walkthrough values were re-recorded on Linux aarch64 (2D.6) and stay per-environment pins until
the owner's Windows build reproduces them. M5 (the loop panel) is E18 milestone ζ, spec
[2F](specs/2F-coolant-loop-panel.md): steps 2F.1 to 2F.6 built it on the integration branch
`agent/e17-e18-integration`, and 2F.8 fixed the review findings E18 [F] ruling 43 carried to it.
The Plate Lab "Loop of plates" card gains a Chiller loop mode with Fluid, Pump, Lines and Chiller
sections, a custom-fluid editor, a property preview, the secondary result rows with a ΔP bar and a
pump-curve plot, and the Evaporator Apply button. No engine version moved: the six loop fixtures
re-dump to the 2D.6 values. None of M5 is on `main` yet.

**What is not done.** Step 2F.7, the web note, is on hold under E17 [F] ruling 31, so `src/` is
untouched. The M5 walkthrough (spec 2F test 12) has not been run: nothing of 2F has been seen on
screen by anyone, and the status record holds its script with the headless CLI values of the same
cases. The phase-2 adversarial review that covers 2F runs under E18-F1, by the [F] session.

**Deviations from the E15 kickoff**, each recorded in the status record under "M5 recorded
deviations": the secondary admission checks move from the run gate into a pure function in
`libs/app` with their strings unchanged; the web note would break the "src untouched" non-goal
(accepted under D-E18-10, on hold); the walkthrough uses the committed MCA-28 % fixtures, because
40 % MPG at −25 °C is below that brine's freezing point; the mass fraction is a number field and not
a slider; pump curves are entered as coefficients; pump and chiller Builder parts stay deferred.

## Amendment 2026-11-24 — the web app is frozen; the native app is the product

On 2026-11-24 the owner decided to freeze the web app (`src/`). The owner's words: "Yes, let's
fossilize Web for now. I think at the end of day we won't provide "hosting" services for less
powerful machines, and I don't mind gating Cryo studio for more hardware capable computers."

**The decision.** The native app (`native/`) is the product. The web app gets no new feature and
no work to keep it level with the native app. It is frozen and not deleted: `src/`, its tests, its
48 golden cases and `npm run gates:web` stay in the repository. Cryo Studio needs a machine that
can run the native app, and there is no plan to host the solver for machines that cannot.

**Why.** Parity with the native app costs more than it returns, which the owner said earlier the
same day (E17 [F] ruling 31). Phases 1 and 2 had already cut the web down to keep-and-note steps,
and those were on hold. The web's remaining purpose was to serve machines too weak for the native
app, and that is not a service the owner will offer.

**What it changes.** The amendment of 2026-10-31, "open-source web and native", stands for
licensing: both implementations stay open source. Where it says the two engines may continue to
evolve independently, the web engine now does not evolve. D-E17-2 (web scope in phase 1) and
D-E18-8 (web parity for phase 2 features) are superseded: phases 1 and 2 build nothing on the
web, and steps 1A.5, 2A.5 and 2F.7 and the web half of 2B.6 are struck (E17 [F] ruling 45, E18
[F] ruling 46). `CLAUDE.md` and `AGENTS.md` carry the rule for agents.

**What still binds.**

- Native keeps reading web-authored v5 design files and keeps preserving keys it does not model.
- `npm run gates:web` still gates every change under `src/`, `scripts/`, the package files and
  the web golden files. Such changes are now limited to the two freeze steps below and to repairs
  the owner asks for.
- The native tests that read `validation/` stay, the web expected files among them: frozen
  goldens are a stable reference. A native result that moves away from one on purpose gets a
  native self-golden, as `native-sp` and `native-transient` already have.

**What the freeze adds**, as the web freeze track of `docs/PLAN-E17-kickoff.md`:

- W1, the last web change. The web app says that it is frozen, and it refuses to run or save a
  design that carries content it would drop or ignore, naming that content. Without it, a design
  written by the native app can lose keys in a web save, or be solved as a different problem,
  with no message.
- W2. Native tests stop reading files under `src/`, and web tests stop reading native sources, so
  a change on one side can no longer fail the other side's gate.

**Two points here are defaults of the [F] session and not the owner's words**, and the owner may
strike either. The first is W1 itself; the alternative is to leave the web app exactly as it is.
The second is that the 48 web expected files minted on linux/node22 by E18 2B.1 stay the files of
record and are not minted again on win32/node24. `goldens:check` reads a file's minting
environment back from the file, byte-gates it there and tolerance-gates it elsewhere, so the
Windows machine runs the tolerance gate on them.

**Not decided.** Deleting `src/`, its goldens and the web tooling is deferred; "for now" is the
owner's wording. The CI workflow is untouched. The license check of the native third-party
manifest runs through a node script that only the dispatch-only CI job calls, and it needs a
native home before anything is deleted.

## Amendment 2026-11-24 — E17 1B: one undo history for the whole design

E17, milestone β, spec 1B ([1B-undo-and-redo-in-every-view.md](specs/1B-undo-and-redo-in-every-view.md)),
steps 1B.1 to 1B.5 built and 1B.6 (this amendment). Decisions cited: D-E17-2 (web scope) and D-E17-3 (a notice when undo
acts in another view, a depth of 64 steps) and, from [PLAN-E17-kickoff.md](PLAN-E17-kickoff.md),
[F] rulings 32, 35, 37 and 38. The evidence is in
[e17-document-workflow-status.md](design/e17-document-workflow-status.md). The web app gets no undo
(D-E17-2, spec 1B question 5; the web was then frozen the same day, ruling 45). In the native app
the silent replacement onto an occupied port (HVJ-04) is now reversible by undo; the prompt before
replacing a port is deferred to phase 3 (D-E17-11, spec 1B question 1).

**One history.** The native app has a single `DocumentHistory` for the design. A snapshot holds
five slices: graph, ambient, Workshop (part transforms and tube routes), plate, and a companion
that keeps the backing design document's nodes, edges and workshop subtrees, copied only when the
document changed. Builder, Inspector, Workshop and Plate Lab edits therefore share one linear
order, because the domains write each other. The plate's earlier history is now a wrapper over it.

**The `markUserEdit` rule.** A user mutator calls `markUserEdit(label)` inside a document
transaction; the first label and the current view win, and outside a transaction it does nothing,
so headless runs record nothing. A commit pushes a step when a mark is set and a slice changed by
value, or when the authored plate changed. Every other change, including `setEdgeLine`, route
sync, writeback ticks and solver completions, is a derived write: it is absorbed into the
present state and never adds a step. `setGraph` and a document replace do not mark. The rule is
written into the "Document state" block of `CLAUDE.md` and `AGENTS.md`.

**Settle on restore (ruling 35).** Spec 1B had a restore run the Workshop settle with route
regeneration, and that made its own acceptance test 1 unsatisfiable: deleting a part that closes
a loop changes the deck heights of the auto-routed tubes left, and the redo then re-routed them
and no longer serialized to the saved bytes. The ruling: a restore reproduces the routes its step
holds. `RouteSyncArgs` gained `regenerateAutoRoutes` (default true) and the restore's settle
passes false, so it only derives each routed edge's line from the restored route and the
current port poses. Ruling 37 accepted it with a test that fails when the flag is forced true.

**Restore order and staleness (ruling 38).** Plate first, then graph, ambient, Workshop and
document slices, then the settle, then staleness once. The graph slice is written back after any
plate restore, so the restored graph is the step's whatever the Plate Lab load mirror derived.
That mirror (`mirrorPlateTotalToLinkedColdPlate`) is a derived writer and no longer marks
(ruling 32 had found it labelling a load edit "Edit cold plate"). Results are never revived: a
change of the physics key (graph without positions, plus ambient) or of the plate marks the cycle
result stale and advances both input revisions, and a layout-only restore bumps nothing.

**Save point.** The history never feeds the dirty state and never calls `markDocumentSaved`.
`documentDirty()` (1A's comparison of serialized bytes) is the only dirty signal, so undo to the
saved state reads clean because the restore reproduces the saved bytes. Saving keeps the history.
Open, Open Recent, New and Load Demo replace the document and clear it.

**Bounds.** 64 steps (D-E17-3), 128 MiB of distinct geometry as the plate history had, and 16 MiB
for the other slices from byte estimates fixed at capture; the oldest steps go first and one
step is always kept.

**Shell.** One document transaction per frame, committed at the end of it; a marked commit flushes
Workshop writes first. Ctrl+Z, Ctrl+Y and Ctrl+Shift+Z and a labelled Edit menu work in every
view. Undo never switches view: a step made in another view shows a 4 s notice, and the notice is
cleared when a later restore acts in the current view (ruling 38).

**What the rulings changed in the spec.** Ruling 32 split `RestoreReport` and
`editHistoryStats()` into the public header and accepted two interim behaviours for 1B.1 to 1B.4.
Ruling 35 changed the settle as above. Ruling 38 fixed the restore order and the one staleness
decision, and recorded that a restore whose settle rewrites a line back to its earlier value
could advance the revisions with equal physics keys (no test reaches it). Not verified by any
run: the manual undo walk-through (spec test 11), and any use of the Edit menu, the shortcuts or
the notice in a window.

## Amendment 2026-11-24 — E18 2B: click-to-place ports

E18, milestone α, spec 2B ([2B-click-to-place-ports.md](specs/2B-click-to-place-ports.md)), steps
2B.2 to 2B.6 with 2B.2b; the frame decision and the three engine bumps of 2B.1 are in the
amendment of 2026-11-17 above and are not restated. Decisions cited: D-E18-2 (users learn of
changed numbers from the release notes and the run-history status), D-E18-3 (Run is not blocked
when a port check fails; the verdict is shown) and D-E18-10. The web half of 2B.6, the frame
warning flag and its test, is struck with the web app ([F] ruling 46). The evidence is in
[e18-plate-authoring-status.md](design/e18-plate-authoring-status.md).

**Built, native only.** `carryPortsWithDatum` moves plate-local ports with the plate's
bounding-box minimum (2B.2). `portBoxFromFacePick` probes inward from a clicked face and sizes the
box (2B.3). The viewport gains Place inlet and Place outlet and a 12-edge wireframe, with
`portCommit` deciding every refusal and `placePort` marked as one undo step (2B.4). Uniform
`checkPorts` runs `resolveChannelPorts` on the placement preview; Prepare / check Adaptive appends
the `prepareAdaptiveChannels` verdict as a Critical diagnostic; typed port fields go through
`withPortField`; the generator lock is built dormant and 2A.4 switches it on (2B.5). Neither check
blocks Run (D-E18-3). The release note, the two rules in the "Document state" block of `CLAUDE.md`
and `AGENTS.md` (ports are plate-local and resolved through `resolveChannelPorts`; the native
single-phase stamp aliases `types.hpp`) and the manual script are 2B.6.

**What the rulings changed in the spec.** Ruling 19 (provisional, for the owner): a load-face
change clears both ports with a notice and Undo restores them; rotating the ports with the face is
not built. Ruling 20 (amended 2026-11-23): the legacy-bindings migration assigns the saved
`meshImport` as `loadDesign` does and skips the `-y` default, so saved ports and side-face loads
return bit for bit; the first form of the ruling, which only kept the port-clear sentence, is
withdrawn. Ruling 24: re-picking the stored box changes nothing and advances no revision, and the
Orbit hint, which had not named the port tools, now does. Ruling 27 (2A.1) fixes a generated
plate's port bands to the mouth section of the cavity, the ports the generator lock leaves
uneditable. Ruling 45 (2A.7) changed
two things 2B built: every placed item, ports included, keeps its world position when a component
is hidden or shown (the carry of 2B.2 had moved ports alone), and a pick on a face below the top of
the plate finds the channel under it, with a pick on a lid sunk in a recess over a cavity refused
as `RecessOverCavity`. Where the spec and these rulings differ, the rulings and the code win.

**Open, not built.** The bath seal is still tested in world coordinates (E18-FU1, ruling 13). The
notice for a Uniform design whose mesh minimum is non-zero and that has ports is open for the
owner (spec 2B question 2); until decided no step builds it. Click-to-place on the web is not
wanted while the web app is frozen (D-E18-8 is superseded, ruling 46).

**Not verified by any run.** Test 12, the manual GUI script (written in the status file's
evidence log for 2B.6, marked NOT RUN), and every use of the two tools, the fields and the status
lines in a window: no run on this build machine has opened the window. The `_WIN32` side of 2B is
compile-checked only.

## Amendment 2026-12-08 — E19 adopted: resolved single-phase laminar coolant flow (F2-SP)

E19 is adopted. Its kickoff is [PLAN-E19-kickoff.md](PLAN-E19-kickoff.md) and its status table is
[e19-sp-flow-field-status.md](design/e19-sp-flow-field-status.md), created today with every row
NOT STARTED; a row leaves that state only with command-verified evidence. The owner directed a
resolved 3-D velocity field for single-phase coolant in cold-plate channels, coupled to the voxel
conduction solve, native only. Nothing is built. Milestone α may run as a spike that merges
nothing.

**The fidelity ladder.** A named rung is added beside F2 and not inside it: **F2-SP — 3-D
single-phase laminar CHT (opt-in, Uniform, CPU f64).** F2, the moat, stays defined as 3-D
conduction coupled to a 1-D two-phase flow network. F3 is restated: any two-phase or boiling CFD
stays a durable research boundary. For single-phase laminar flow only, this amendment supersedes
the statements that full CFD is not implied or promised (the E16 amendment, PLAN-v2.md:1181 and
:1229; PLAN-E16-kickoff.md:26 and :243). README.md:46 now reads "F3 full 3D two-phase CFD", and
the twin sheet's statement that the app has no 3-D flow field is updated when the Diagnostic flow
field (milestone δ) lands.

**Scope.** Opt-in through `channels.cfd`; absent, every result and fingerprint is byte-identical.
Uniform grid, single-phase liquid, CPU f64. Admission: Reynolds number at most 2,000 at the gate
temperature and at least 8 cells across, as proposed in D-E19-3, until the owner rules on D-E19-3
at gate α; a fluid-cell admission cap (D-E19-19), sized at gate α; and a steady-convergence
backstop. As shipped, only the generated parallel plate is admitted at its shipped flow; every
other shipped single-phase default is refused at its shipped flow, and a Reynolds-number refusal
names the largest admissible mass flow. Refused: turbulent and transitional flow (temporarily,
D-E19-1), Adaptive, loops and curve pumps, two-phase and supercritical runs, and TEC, transient
and solve-for until milestone ι lifts them in Coupled mode. No shipped default flow or load
changes. The web app is untouched.

**Rulings.**

- D-E19-1: R-L1, laminar-only steady CFD. In the owner's wording, the transitional and turbulent
  refusals are temporary, not permanent. Turbulent flow waits for a separately adopted phase (the
  SST estimate tier, R-T1, decided on κ's evidence); no phase for the transitional band is proposed.
- D-E19-3: ruled at gate α.
- D-E19-4: keep every shipped default flow and load.
- D-E19-5: Diagnostic and Coupled modes, Diagnostic landing first.
- D-E19-10: the published plate drop is the resolved core drop plus the modelled port terms, with
  the parts shown separately and the port part labelled as modelled. Loops keep the 1-D drop in
  E19.
- D-E19-11: ι is included (the FlowFieldCache, with TEC, transient and solve-for as energy-only
  consumers in Coupled mode). It lands last, so a later ruling can still defer it.
- D-E19-12: the second property table, viscosity and density frozen at the inlet temperature in
  momentum, and no gravity input; accepted together with the constant-property TW-R02 repeat of
  D-E19-17.
- D-E19-14: VC-1, provisionally, its results labelled "shown, not validated"; the published flow
  step is confirmed at gate α.
- D-E19-15: one [F] gate preceded by an adversarial review at every milestone.
- D-E19-16: the VC-1 envelope, run time and memory, is ruled at gate α. The 24 GB memory budget
  the owner accepted for the default voxel caps (the amendment below) is a ceiling for it; the
  proposed 512 MiB stays the VC-1 figure until then.
- D-E19-17: the additions are asked for, attached to TW-R02; if the twin's solver time is short,
  the constant-property TW-R02 repeat is the one kept.
- D-E19-18: expected files under `validation/golden/expected/native-sp-cfd/`, minted on Linux
  aarch64. Recorded, accepted: an expected file that E19 itself minted may be regenerated inside
  E19 when the E19 constant bumps; no file that predates E19 changes. If a platform splits, the
  owner chooses between a per-platform pin and the tolerance tier.
- D-E19-19, added at adoption: a fluid-cell admission cap, its value and its code name ruled at
  gate α.
- D-E19-6 to D-E19-9 and D-E19-13 are adopted as proposed. Recorded, accepted (D-E19-9): the CFD
  path makes the inlet and outlet cap faces adiabatic where the 1-D path gives inlet-port walls the
  developed h; both caps together are about 2.8 % of a TW-R bore's wetted area.
- Approved for β and ζ: the control label "Resolved flow", the saved mode values Off, Diagnostic
  and Coupled, the undo step label "Edit resolved flow", and the code names
  CFD_ADAPTIVE_UNSUPPORTED, CFD_PHASE_UNSUPPORTED, CFD_REGIME_LAMINAR_MARGIN and
  CFD_RESOLUTION_MARGINAL. CFD_ADAPTIVE_UNSUPPORTED gets its own raising site, because a refusal
  returned through `adaptivePlateCapabilityIssue` is raised as E16_ADAPTIVE_UNAVAILABLE.
- G9 keeps its 1/4 mm level. It depends on the default-cap amendment below; until that change
  lands, the 1/4 mm runs need both cap overrides.

**Versions and determinism.** A new constant `E19_SP_CFD_ENGINE_VERSION` has one definition in
`types.hpp` and is listed in `knownEngineVersions`; `E7_SP_ENGINE_VERSION` does not move.
Determinism rules apply unchanged: fixed-shape reductions, FP contraction off, byte identity at
every thread count. Byte pins minted on Linux aarch64 await confirmation on the Windows build. The
run-to-run variation recorded at 1.84 million cells (amendment 2026-08-15, "Recorded, found and
handed off — NOT accepted") has no recorded fix, so α repeats every prototype run above 600,000
cells and compares the bytes before any CFD pin at those sizes is trusted.

**Validation basis.** Analytical anchors, closure and grid convergence only. Results with no
analytical anchor, the per-turn losses of the value case among them, are labelled "shown, not
validated". Roadmap gate 2 is unchanged and stays open.

**Scope status.** SCOPE-STATUS.md lists E19 as an adopted epic, with F3 unchanged.

**Open for the owner.** The gate rulings above; the D-E19-17 additions in the live twin sheet,
which are ruled but not made; and the Windows confirmation of byte pins. The kickoff's
"Outstanding for the owner" section lists them, with two suggestions made at adoption that are not
ruled.

## Amendment 2026-12-08 — the default voxel caps rise (ruled, not built)

The owner ruled that the 600,000 solid-cell default (D-V4-7, `docs/PLAN-v0.4-batch.md`) is a
legacy of the web-era latency guard and is to be raised. The native defaults become 5,000,000 solid
cells (`MAX_SOLID_CELLS`) and 10,000,000 total cells (`MAX_TOTAL_CELLS`), superseding the default
values of D-V4-7 and D-V4-2 natively. The structural ceiling (`MAX_STRUCTURAL_CELLS`,
`2^{31} - 1` cells) is a correctness limit and does not move. Per-design overrides stay as they
are. The web engine's caps do not change, because the web app is frozen. The Adaptive setting of
600,000, saved per design, does not change.

**Why these values.** The owner accepted a default memory budget of up to 24 GB. Run time binds
first, so the defaults are set by run time. At 5 million solid cells a steady CPU run on the Linux
build machine is estimated at about 25 s, scaled from a measured 20.7 s at about 4.34 million
cells, with about 1.8 to 2.0 GB of host memory and about 0.9 GB of GPU memory (derived, not
measured). Around 75 million solid cells, which 24 GB would allow, one run is estimated at 8.5 to
17 minutes (unmeasured). A user can discard a running steady Uniform solve's result, but the solver
stays busy until the run ends (`solver_thread.hpp:32`).

**What the change must carry,** as one step before E19, built and tested before the defaults move:

- A repeat-run byte test above 600,000 cells. Every rig in the battery sits under 600,000 today, so
  no test sees the run-to-run variation recorded at 1.84 million cells (amendment 2026-08-15, NOT
  accepted). If the variation reproduces, the change stops and the owner is told. No tolerance is
  added.
- The pre-run void check for generated cold plates voxelizes with the default caps and ignores a
  design's raised caps (`libs/app/src/app_state.cpp:1766`, used at `:1962` and `:2212`). It is
  fixed in the same change. This was found by reading the code, not by a run.
- The tests that pin the default values or depend on what the defaults refuse are re-pinned:
  `voxelize_test`, `voxel_advisor_test` and `plate_panel_model_test`. The waterblock preset keeps
  its authored 1.2 million cap (its tests in `app_state_test` and `e16_defaults_test`); dropping it
  is a separate choice. Since E17 ruling 64 (a) the 404a template is Uniform at 0.25 mm with its own
  2,000,000 solid-cell cap, which also stays; the `e16_defaults_test` case that refuses it once that
  cap is removed (1,484,800 solid voxels) is re-pinned with the others.
- A measurement before the defaults merge. E17 ruling 58 (c) (`docs/PLAN-E17-kickoff.md`) read the
  owner's "we expect more capable machines" as a yes in principle to higher default caps. The
  kickoff's outstanding entry for that answer proposed 2,000,000 solid cells and asked that a higher
  number be measured first: nothing between about 1.5 million and 11.9 million cells had been
  measured. The records scale differently: the Waterblock at 0.125 mm took 20.4 to
  20.7 s at 4,341,760 solid cells, and the 404a template 19 to 28 s at 1,484,800 solid voxels and
  216 s and 2.1 GB at 0.125 mm (`docs/design/e17-document-workflow-status.md`). So, with the change
  built, the shipped templates are run on the Linux build machine, without other heavy load, at
  voxel sizes that bring them near 5,000,000 solid cells, and wall time and peak memory are
  recorded. The owner then confirms 5,000,000 or names a lower number before the change merges. The
  steps are W3c and W5 of `docs/design/e19-two-machine-runbook.md`.

No golden file is expected to change, and the battery must confirm that. The change is estimated at
3.5 to 7.5 ED (an estimate made at adoption, not one of the E19 sizing passes). Until it lands, the
shipped defaults stay at 600,000 solid and 2,500,000 total cells, and the E19 kickoff's cap figures
describe them. E19's G9 grid level at 1/4 mm (3,072,000 total cells) needs it, or both overrides.
