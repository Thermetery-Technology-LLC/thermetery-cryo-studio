> **Provenance.** Authored 2026-07-05 by the E1/E2 design panel (panel seat 1 of 3; verified against
> code at `C:\Users\Administrator\cryobench`, HEAD 738681c). Status: **adopted**, with the
> panel-synthesis corrections listed in `docs/PLAN-E1-native.md` — notably **§D3 and §4.4's wall-flux
> closure below (Picard fixed-point iteration) is SUPERSEDED by the bisection mandate**: safeguarded
> bisection on ln q″, fixed 40 steps, bracket `[h_l·ΔT·0.1, q_cap]` with `q_cap = min(10 MW/m²,
> 0.8·q_CHF Zuber)`, `r(q_cap) < 0 ⇒` clamp + `DRYOUT_RISK(critical, marginK=0)` — see
> `docs/PLAN-E1-native.md`'s "Panel-synthesis corrections" section for the full rationale (GW's
> enhancement term E ∝ Bo^1.16 ∝ q″^1.16 makes the D3 fixed point non-contractive in
> boiling-dominated states; Picard substitution can oscillate/diverge exactly where E1 needs it most).
> The original text is kept intact below as the engineering record; do not re-derive from it without
> applying the correction.

---

# E1 Design — Correlation-Coupled Cold Plate (per-channel two-phase march, CPU f64)

Verified against code at `C:\Users\Administrator\cryobench` (all paths below relative to repo root). The digest checks out; two additional load-bearing facts found: (1) `collectBoundaryFaces` already knows each wetted face's void-neighbor index at enumeration time (`voxelize.ts:415-424`) but throws it away — the per-face channel assignment is a one-line-per-face additive change; (2) `runPlateSim` never touches CoolProp today — the worker (`engine.worker.ts:32-41`) is the only place with `props`, so the saturation table must be built worker-side and injected, keeping the plate module pure.

---

## 1. Design decisions with rationale

**D1 — Channel parameterization: quasi-Euclidean geodesic (26-neighbor chamfer Dijkstra) from the inlet, binned into fixed-width s-bins.** Rejected (a) principal-axis projection: exact only for straight channels; folds serpentine legs onto the same s, corrupting x(s) and q''(s) — disqualifying for the product's stated geometry ambitions. Rejected (c) medial-axis thinning: fragile at 4–6-voxel channel widths (the sample plate is 5×4 voxels at 1 mm), produces spurs needing pruning heuristics, and buys nothing the geodesic doesn't — we need s(voxel), not a centerline polyline. Chosen (b′): plain 6-connected BFS overestimates diagonal runs by up to 41%; upgrading to Dijkstra over the 26-neighborhood with edge weights {dx, dx·√2, dx·√3} (chamfer metric, ≤ ~5% length error, exact for axis-aligned channels) costs O(N log N) on ≤ ~50k void cells — microseconds. Deterministic with (distance, linearIndex) tie-breaking. Degenerates exactly to axis projection for straight channels, so the sample plate anchors are hand-calculable.

**D2 — Ports are user-designated regions that double as flood-fill seals.** One inlet region + one outlet region for the whole plate (not per-channel): every void component intersecting the inlet region is a fed channel. This makes the 5-channel sample plate a two-click setup and makes open-port meshes work: the classification flood fill treats port-region void cells as barriers, so a channel open to the exterior only through a port no longer floods to `VOID_OUTSIDE`. Closed meshes (sample plate) need no sealing — the region just selects the inlet-end cells.

**D3 — h↔q'' circularity: per-face scalar fixed point on q'' with wall T lagged from the previous outer iteration.** Not fully-lagged q'': double lag (q'' and Tw both stale) is the classic source of odd/even outer oscillation. The fixed point q ← (E·h_l + S·C_cooper·q^0.67)·(Tw − Tf) is a provable contraction: g′(q) = 0.67·S·h_pool·ΔT/q ≤ 0.67 everywhere (since q ≥ S·h_pool·ΔT), so **8 fixed Picard iterations** reduce the error by 0.67⁸ ≈ 0.04 — deterministic, no tolerance check needed.

**D4 — Flow-split marches are "hydraulic" (prescribed per-bin duty Q_j from the lagged wall solution); correlation h is evaluated once per outer iteration after the split converges.** This decouples the expensive/stiff part (boiling h) from the split Newton, makes ΔP_i(mdot_i) a cheap smooth-ish function, and keeps the split's FD slopes meaningful.

**D5 — Cycle coupling: option (a), one-way + manual "Apply to loop".** Full automation is a nested outer loop around the cycle Newton whose inner map (plate CHT) is 3–30 s per evaluation and whose fixed point projects onto a lossy evaporator abstraction (ε-NTU/imposedLoad) anyway — that is E2's coupled solve. The apply action writes: evaporator `Q` (if `imposedLoad`), TXV `superheat` (if `txv`), and a new optional `LoopSpec.evapDP` (Pa) that rides the existing fixed two-pass suction-ΔP machinery as an additive constant — smooth, deterministic, v1-fast-path preserved when absent.

**D6 — Properties: one dedicated per-solve saturation table (64 log-spaced pressure points), built worker-side from `PropsAPI`, interpolated linearly in ln P.** `propsCache` keys on exact floats (0% hit rate for a continuous march) and `saturationDome` lacks transport properties. The table also guarantees determinism (fixed grid → identical interpolants) and never-NaN (range clamps + warnings).

**D7 — Two-phase friction stays homogeneous/McAdams/Churchill, reusing `cycle/lineLoss.ts` verbatim** (engine-internal import, allowed — both closed-side). Consistency with M1's line model beats a one-off Lockhart–Martinelli; ±30% class is flagged.

**D8 — E0 byte-identical guarantee: the E1 path is a branch keyed on `input.channels !== undefined`.** No channels spec → exactly today's code path, zero new allocations in the result, no new result fields (all optional and absent). Enforced by a repeat-solve JSON-equality regression test.

**D9 — Dryout: constant-threshold onset (x_di = 0.95) with a linear h ramp to vapor-phase Gnielinski over x ∈ [0.95, 1], always flagged.** Honest: E1 does not predict dryout position from first principles; it detects that the operating point *enters* the post-dryout regime and says so (`DRYOUT_RISK`). A G-and-flux-dependent x_di correlation is an E2 refinement; a wrong-but-confident correlation is worse than a flagged threshold.

---

## 2. Exact TS contracts (all in `src/engine/types.ts` unless noted; contract-tier [F])

```ts
// --- E1: refrigerant channel simulation ------------------------------------

export type PortRegion =
  | { shape: 'box'; min: [number, number, number]; max: [number, number, number] } // plate-local m
  | { shape: 'sphere'; center: [number, number, number]; radius: number };

export type BoilingCorrelation = 'gungorWinterton' | 'kandlikar';

/** Present ⇒ E1 per-channel march replaces the uniform hCoolant/Tcoolant BC.
 *  Absent ⇒ E0 behavior byte-identical. */
export interface ChannelFlowSpec {
  refrigerant: string;        // CoolProp name
  mdotTotal: number;          // kg/s (from cycle massFlow or manual)
  inletPressure: number;      // Pa (cycle Pe or manual)
  inletEnthalpy: number;      // J/kg (cycle h4, or from manual inlet quality)
  inlet: PortRegion;
  outlet: PortRegion;
  correlation?: BoilingCorrelation;   // default 'gungorWinterton'
  maxOuterIterations?: number;        // default 12, clamp [2, 30]
}

/** Precomputed saturation-property table (built worker-side; plate module stays
 *  CoolProp-free). All arrays length n, ascending P, linear-in-lnP interpolation. */
export interface SatTable {
  fluid: string;
  Pcrit: number; Tcrit: number; molarMass: number; // kg/mol
  P: Float64Array;
  Tbubble: Float64Array; Tdew: Float64Array;
  hF: Float64Array; hG: Float64Array;
  rhoF: Float64Array; rhoG: Float64Array;
  muF: Float64Array; muG: Float64Array;
  kF: Float64Array; kG: Float64Array;
  cpF: Float64Array; cpG: Float64Array;
  sigma: Float64Array;                 // N/m (future correlations; guarded)
}

export interface ChannelResult {
  id: number;                 // 0-based, deterministic (first-encounter order in linear scan)
  cellCount: number;
  length: number;             // m (geodesic inlet→outlet)
  volume: number;             // m³
  avgHydraulicDiameter: number; // m
  mdot: number;               // kg/s
  dP: number;                 // Pa
  exitQuality: number | null; // null when superheated at exit
  exitSuperheat: number;      // K; 0 when two-phase at exit
  dryout: boolean;
  dryoutS: number | null;     // m, onset position (first bin with x ≥ 0.95)
  hMean: number;              // W/(m²·K), area-weighted over wetted faces
  charge: number;             // kg (Zivi mean density per bin × bin volume)
  /** Per-bin profiles, length nBins, for h(s)/x(s)/P(s) plots. */
  s: Float64Array; h: Float64Array; x: Float64Array;
  P: Float64Array; Tf: Float64Array; qpp: Float64Array;
}

export interface PlateChannelsResult {
  channels: ChannelResult[];
  nBins: number;
  totalDP: number;            // common inlet→outlet ΔP, Pa
  mixedExitEnthalpy: number;  // J/kg
  mixedExitSuperheat: number; // K
  duty: number;               // W into refrigerant at convergence
  outerIterations: number;
  converged: boolean;
  /** Per-voxel channel id, -1 = not a fed channel. Indexing = solid. Transferable. */
  channelId: Int32Array;
  /** Per-voxel s-bin index, -1 = n/a. Indexing = solid. Transferable. */
  sBin: Int16Array;
}

// PlateSimInput gains:   channels?: ChannelFlowSpec;
// PlateSimResult gains:  channels?: PlateChannelsResult;   // present iff input.channels
// LoopSpec gains:        evapDP?: number;  // Pa, lumped evaporator ΔP added to suction ΔP in pass 2
```

Signature changes (not shape changes): `runPlateSim(input, onProgress?, satTable?)`; `solveConduction` gains optional `initialT?: Float64Array` (warm start; absent ⇒ existing constant-field guess, E0-identical). Worker protocol shape is untouched — `channels`/`SatTable` ride inside existing messages; `engine.worker.ts` builds the table (it owns `props`) and adds `channelId.buffer`, `sBin.buffer` to the transfer list when present.

---

## 3. Module layout + file-by-file change list

```
src/engine/plate/channels/          (all new, closed-side)
  label.ts         void-component labeling + port sealing + port-cell assignment
  geodesic.ts      chamfer Dijkstra s-field + s-binning + per-bin A/Pw/Dh geometry
  satTable.ts      SatTable interpolators (pure) + buildSatTable(props: PropsAPI, ...)
  correlations.ts  gungorWinterton1986, cooperPool, kandlikar1990 (+F_fl table),
                   gnielinski, dittusBoelter, laminar Nu — pure, hand-anchor-tested
  march.ts         single-channel fixed-step hydraulic march (prescribed per-bin duty)
  flowSplit.ts     parallel-channel equal-ΔP split, Ledinegg detection
  hField.ts        per-face h/Tf evaluation (q'' fixed point vs lagged wall T)
  couple.ts        outer orchestrator: split+march ↔ solveConduction, relaxation,
                   convergence, warnings, result assembly
  channels.test.ts / march.test.ts / correlations.test.ts / flowSplit.test.ts
```

| File | Change |
|---|---|
| `src/engine/types.ts` | Contracts above. **[F]** |
| `src/engine/plate/voxelize.ts` | `collectBoundaryFaces` additionally returns `wettedVoid: number[]` (void-neighbor linear index, parallel to `wetted`; captured at line ~418 where `nIdx`/`isInternal` already exist). Additive; existing callers/tests untouched. |
| `src/engine/plate/fdm.ts` | Optional `initialT` warm start (values copied into `x` for active cells; NaN entries fall back to the constant guess). Additive. |
| `src/engine/plate/index.ts` | Branch: `input.channels && satTable` → `couple.runCoupled(...)`; else E0 path verbatim. E1 failures (no ports matched, table too thin) degrade to E0 uniform-h solve + critical warning — never a dead result. |
| `src/engine/worker/engine.worker.ts` | On `runPlate` with `input.channels`: ensure `props`, `buildSatTable`, call `runPlateSim(input, cb, table)`; extend transfer list. |
| `src/engine/worker/protocol.ts` | Comment-only (transferables note). **[F]** |
| `src/engine/cycle/loopModel.ts` | `evapDP` added to suction ΔP in the existing pass-2 (constant term; fast path untouched when absent/0). **[F]** |
| `src/engine/cycle/warnings.ts` | No change (plate warnings live plate-side, matching current pattern). |
| `src/store/appStore.ts` | `PlateLabState` gains `channels` UI state (enabled, refrigerant source, mdot mode+manual, inlet-quality mode+manual, ports, correlation); `effectiveChannelSpec()` deriving `ChannelFlowSpec` from cycle result or manual values; `applyPlateToLoop()` action; serializeDesign **version 3** (`plate.channels`), loader accepts 1/2/3 with full sanitization. **[F]** |
| `src/ui/platelab/ControlsPanel.tsx` | "Refrigerant channels" card (display/input only). |
| `src/ui/platelab/Viewport3D.tsx` | Port-pick mode (raycast → sphere region gizmo), overlay mode switch (T / channel id / x(s) / h(s)), colors fed purely from result arrays. |
| `src/ui/platelab/ResultsPanel.tsx` | Per-channel table + plate totals + Apply-to-loop button (calls store action; disabled w/ tooltip when no cycle). |
| `src/ui/platelab/geometry.ts` | Pure overlay color mapping from `channelId`/`sBin`/per-bin arrays (no solver knowledge — display math only). |

OSS-boundary note: everything numerical is under `src/engine/plate/channels/` (closed). UI consumes `types.ts` types only.

---

## 4. Algorithms — numerics detail

### 4.1 Labeling + ports (`label.ts`)

1. Run existing `classifyVoids` **unless** `channels` present. With channels: `classifyVoidsSealed(grid, ports)` — identical boundary-seeded 6-connected flood fill, except a void cell whose center lies inside `inlet` or `outlet` region is **never seeded and never traversed**. Remaining unvisited voids = `VOID_INTERNAL`.
2. Component labeling: single linear scan `idx = 0..total-1`; unlabeled `VOID_INTERNAL` cell starts component `c = count++`, iterative 6-connected stack fill (same style as `fdm.ts:114`). Ids are deterministic (first-encounter order = ascending linear index of each component's minimum cell). Output `compId: Int32Array` (−1 elsewhere).
3. Port-cell assignment: for each port-region void cell, if 6-adjacent to a component-c cell → assign `compId = c` (join the channel; these are the "mouth" cells); if adjacent only to `VOID_OUTSIDE` → leave outside. A region adjacent to ≥2 distinct components at once is fine (a manifold band feeding 5 channels — the sample-plate gesture).
4. Fed channels = components with ≥1 inlet-region cell AND ≥1 outlet-region cell. Components with wetted faces but not fed → `CHANNEL_UNFED` (warning; they get the fallback uniform `hCoolant/Tcoolant` Robin BC so E0 behavior covers them). Region matching nothing → `CHANNEL_PORT_UNMATCHED`; for closed plates, sphere regions snap to the nearest internal void cell within 3× radius → `CHANNEL_PORT_SNAPPED` (info). Open channel that still floods outside (region didn't cover the opening) → `CHANNEL_PORT_LEAK` (critical, E0 fallback).

### 4.2 Geodesic + bins (`geodesic.ts`)

Per fed channel: multi-source Dijkstra from all inlet-mouth cells over the channel's void cells, 26-neighborhood, weights dx/dx√2/dx√3, binary heap keyed (dist, linearIndex) — deterministic. `L_ch` = max s over outlet-mouth cells. Bins: `nBins = clamp(ceil(L_ch/dx), 10, 200)`, `ds = L_ch/nBins`; cell bin = `min(nBins−1, floor(s/ds))`. Per-bin geometry: `A_j = count_j·dx³/ds`, `Pw_j = wettedFaces_j·dx²/ds` (faces via `wettedVoid` → `compId`/bin of the void neighbor), then a fixed 3-bin moving average on A and Pw (staircase smoothing; deterministic), `A_j ≥ dx²` floor, `Dh_j = 4A_j/Pw_j`. Cells with s beyond the outlet distance (dead-end pockets past the outlet) fold into the last bin. A channel whose voxel volume exceeds 1.5×(mean A × L) → `CHANNEL_TOPOLOGY_BRANCHED` / `CHANNEL_MANIFOLD_LUMPED` (info: parallel legs inside one component are homogenized at equal split).

Sample-plate anchors (dx = 1 mm, axis-aligned): A = 20 mm², Pw = 18 mm, Dh = 4.444 mm, L = 56 mm — exact, hand-checkable.

### 4.3 The march (`march.ts`) — hydraulic, prescribed duty

State (P_j, h_j) at bin edges, f64. Given mdot_i and per-bin duty Q_j (W):

- `G_j = mdot_i/A_j`; local sat props from table at P_j; `x_j = (h_j − hF)/hfg` (clamped for regime tests).
- Energy: `h_{j+1} = h_j + Q_j/mdot_i` (exact by construction → the Q_wall = mdot·Δh invariant is machine-precision).
- Momentum: `P_{j+1} = P_j − ΔP_fric − ΔP_acc`, where friction reuses `twoPhaseDP`/`singlePhaseDP` from `lineLoss.ts` on a synthetic LineSpec {length: ds, innerDiameter: Dh_j, bendCount: 0} evaluated at bin-mean quality x̄ = (x_j + x_{j+1})/2; acceleration `ΔP_acc = G_{j+1}²/ρ_h(j+1) − G_j²/ρ_j` with homogeneous density; gravity neglected (mm-scale plates, ρgΔz ≲ 100 Pa — documented). Local Tsat updated from the table at each P_j (superheat-eating from in-plate dP is captured).
- Fluid temperature per bin: subcooled `T = Tsat − (hF−h)/cpF`; two-phase `T = Tbubble + x·(Tdew−Tbubble)` (glide linear in x); superheated `T = Tdew + (h−hG)/cpG`.
- Guards: `P` clamped to table range → `CHANNEL_PROPS_CLAMPED` (info) or, below the floor, `CHANNEL_MARCH_PRESSURE_FLOOR` (critical, channel flagged); all outputs finite always.

### 4.4 Local h (`hField.ts`) — per wetted face, once per outer iteration

> **SUPERSEDED (2026-07-05).** The wall-flux fixed point described in this section (D3, "8 fixed
> Picard iterations") is replaced by the safeguarded-bisection mandate in
> `docs/PLAN-E1-native.md` § "Panel-synthesis corrections". Text below is retained verbatim as the
> engineering record of the original design.

For face f in channel i, bin j, with lagged wall T_w = T_cell from the previous conduction solve and fluid state (G_j, x_j, P_j, T_f,j):

- **Subcooled** (x < 0): liquid single-phase. Re = G·Dh/μF; Nu = 4.36 for Re < 2300, Gnielinski (f = (0.79 ln Re − 1.64)⁻²) for Re > 4000, linear blend between. 
- **Saturated** (0.05 ≤ x < 0.95): **Gungor–Winterton 1986**: h_l = 0.023 Re_l^0.8 Pr_l^0.4 kF/Dh with Re_l = G(1−x)Dh/μF (Re_l ≥ 50 clamp); Bo = q″/(G·hfg); X_tt = ((1−x)/x)^0.9 (ρG/ρF)^0.5 (μF/μG)^0.1; E = 1 + 24000·Bo^1.16 + 1.37·X_tt^−0.86; S = (1 + 1.15e−6·E²·Re_l^1.17)⁻¹; Cooper pool h_pool = 55·p_r^0.12·(−log₁₀p_r)^−0.55·M_g^−0.5·q″^0.67 (M_g in g/mol, Rp term at standard 1 µm); horizontal Froude correction when Fr_l = G²/(ρF²·g·Dh) < 0.05: E·Fr^(0.1−2Fr), S·√Fr. h_tp = E·h_l + S·h_pool. Quality ramp x ∈ [0, 0.05]: linear blend from the subcooled-liquid h (kink removal — helps outer-loop stability).
- **q'' fixed point** (D3): ΔT = T_w − T_f. If ΔT ≤ 0 → q″ = 0, h = E(Bo=0)·h_l. Else 8 Picard iterations q ← (E(q)·h_l + S(q)·C_cooper·q^0.67)·ΔT from q₀ = lagged bin flux (outer 0: q₀ = appliedPower/wettedArea uniform). Contraction rate ≤ 0.67 (proof in D3) → deterministic, tolerance-free.
- **Dryout** (x ≥ 0.95): h linearly ramped from h_tp(0.95) to vapor Gnielinski at x = 1; superheated tail uses vapor Gnielinski/DB with table vapor props. `DRYOUT_RISK` warning: warning-severity if only the exit bin crosses 0.90, critical if any interior bin crosses 0.95 (message states the constant-threshold model).
- **Kandlikar 1990** cross-check (spec option): h/h_l = max(0.6683·Co^−0.2·f(Fr) + 1058·Bo^0.7·F_fl, 1.136·Co^−0.9·f(Fr) + 667.2·Bo^0.7·F_fl); F_fl table {R11:1.30, R12:1.50, R22:2.20, R113:1.30, R114:1.24, R134a:1.63, R152a:1.10, water:1.0}; unlisted fluid → F_fl = 1.63 + `KANDLIKAR_FFL_FALLBACK` (info). This is exactly why GW (needs only p_r, M) is the primary.

Robin BC per face: `h_face` as above, `Tf_face` = bin fluid T (Tsat-local for two-phase). Bin flux for the next march: q″_j = Σ_faces h·A·(T_cell − Tf)/ΣA — identical to the conduction solver's own Robin outflow, so energy closure between march and FDM is exact at convergence.

### 4.5 Flow split (`flowSplit.ts`)

Unknowns mdot_i, constraints ΔP_i(mdot_i) = ΔP* ∀i, Σ mdot_i = mdotTotal. ΔP_i evaluated by the hydraulic march (lagged duty pattern Q_j held fixed).

- Init: mdot_i = mdotTotal·A̅_i/ΣA̅ (mean-area weighted).
- Up to **K = 12** iterations (early exit allowed — exit condition depends only on computed values, so determinism holds): slope_i = (ΔP_i(1.001·m_i) − ΔP_i(m_i))/(0.001·m_i) (fixed relative FD step); ΔP* = Σ w_iΔP_i/Σw_i with w_i = 1/max(slope_i, ε); update Δm_i = 0.7·(ΔP* − ΔP_i)/slope_i clamped to ±50% of m_i; floor m_i ≥ 0.02·mdotTotal/N; rescale Σm_i = mdotTotal.
- **Ledinegg**: slope_i ≤ 0 at any iterate → substitute |slope_i| (magnitude surrogate, keeps the update stabilizing) and emit `LEDINEGG_RISK` (warning: "ΔP–ṁ characteristic is non-monotonic; multiple flow distributions exist; the converged split is one solution and real hardware may sit on a worse one").
- Exit when spread = (maxΔP_i − minΔP_i)/max(ΔP̄, 1 Pa) < 1e−3; else after K iters keep last iterate + `CHANNEL_SPLIT_NOT_CONVERGED` (warning). Final: max(m_i)/min(m_i) > 1.5 → `FLOW_MALDISTRIBUTION` (info; warning above 2.0).
- N = 1: trivial assignment, zero iterations (sample plate with one channel selected, or serpentine).

### 4.6 Outer iteration (`couple.ts`)

```
t = 0:  q″ uniform = appliedPower/wettedArea → split+march → h⁰,Tf⁰ per face
loop t = 0 .. Tmax−1 (Tmax = 12):
  relax:  h_face ← ω·h_new + (1−ω)·h_prev  (ω = 0.5, t ≥ 1),
          per-face clamp h ∈ [0.25, 4]×h_prev; Tf relaxed with same ω
  solveConduction(robin = channel faces + unfed/ambient faces, neumann = loads,
                  initialT = previous T, tol = 1e-5 (1e-6 on final iteration))
  extract per-bin duty Q_j from Robin outflow of the solved field
  converged? L∞ relative change of the Q_j vector < 1% AND |ΔTmax| < 0.05 K → break
  split + hydraulic march with new Q_j  →  new fluid states
  hField: per-face fixed point vs new wall T → h_new, Tf_new
after loop: one final conduction solve at 1e-6 if the last was at 1e-5;
non-convergence → keep the iterate with the smallest Q-residual seen (deterministic
best-so-far rule; damps dryout flip-flop) + CHANNEL_OUTER_NOT_CONVERGED (warning)
```

Stability argument: the loop gain is d(q″)/d(q″) through (march → Tf, x) ∘ (h correlation) ∘ (conduction). The Cooper term gives h ∝ q″^0.67 (sub-unity), conduction is contractive for h·dx/k ≪ 1 (boiling h ≈ 20 kW/m²K, dx = 1 mm, k = 390 → 0.05); the dangerous nonlinearity is the dryout cliff, handled by the 4×/0.25× per-iteration h clamp + ω = 0.5 + best-iterate fallback. Determinism: fixed ω, fixed caps, fixed FD steps, deterministic face ordering (existing loop order), f64 throughout, no wall clock, no randomness.

**Perf budget** (sample plate, dx = 1 mm: ~23k solid unknowns): CG ≈ 300–600 Jacobi-PCG iters ≈ 0.1–0.3 s; warm start cuts subsequent solves ~3×; marches/split ~1 ms total. 12 outers ≪ 5 s — comfortably inside the 30 s target with 6× headroom for 0.5 mm grids (184k cells, warm-started ≈ 15–25 s).

### 4.7 Property table (`satTable.ts`)

`buildSatTable(props, fluid, pLo, pHi, n = 64)`: log-spaced P in [max(Pmin, 0.5·P_out_est), min(0.95·Pcrit, 1.5·P_in)]. Columns per §2 via `props('T'|'H'|'D'|'V'|'L'|'C'|'I', 'P', P, 'Q', 0|1, fluid)`; per-point try/catch(PropsError) → drop point; > 10% dropped → `CHANNEL_PROPS_RANGE` (warning); < 8 valid points → abort E1 → E0 fallback + critical warning. Interpolation linear in ln P; queries clamped to table range (info warning emitted once per solve). Scalars: Pcrit, Tcrit, molar mass. Never NaN: every accessor returns clamped finite values.

---

## 5. Test plan (hand-calculable anchors)

**Pure correlation anchors (`correlations.test.ts`)** — closed-form, constants hand-derived in test comments:
- Cooper: p_r = 0.1, M = 100 g/mol, q″ = 20 kW/m² → h = 55·0.1^0.12·1^−0.55·10^−1·20000^0.67 (compute once by hand, assert ±0.1%).
- GW composite: R134a-like inputs (ρF = 1295, ρG = 14.4, μF = 267e−6, μG = 11e−6, kF = 0.092, cpF = 1340, hfg = 198.6e3, p_r = 0.0863, M = 102), G = 300, x = 0.2, q″ = 10 kW/m², Dh = 8 mm: assert E, S, h_l, h_tp separately against hand values ±0.5%.
- Gnielinski Re = 10⁴, Pr = 5 → Nu ≈ 79 ±1%; laminar Nu = 4.36 exact; blend continuity at 2300/4000 endpoints.
- Kandlikar: R134a F_fl = 1.63 case vs hand value; unlisted fluid emits fallback warning.

**Labeling/geodesic (`channels.test.ts`)** — synthetic `VoxelGrid`s built directly (no meshes needed):
- Sample plate at 1 mm: exactly 5 components, ids 0–4 ordered by ascending y, equal cell counts; per-bin A = 20 mm², Pw = 18 mm, Dh = 4.444 mm ±1e−12; L = 56 mm ± ds.
- Straight channel: geodesic s ≡ axis distance (exact). Synthetic serpentine (voxel-painted S): geodesic length within 5% of hand centerline length.
- Open-ended channel grid + box ports → classifies internal, fed; same grid without ports → `PLATE_NOT_WETTED` (E0 behavior preserved); undersized sphere port on open channel → `CHANNEL_PORT_LEAK`.

**March (`march.test.ts`)** — synthetic constant-property SatTable (analytic):
- Energy invariant: uniform Q_j → mdot·(h_out−h_in) = ΣQ_j to 1e−12 relative; x(s) exactly linear.
- Laminar single-phase liquid march vs Hagen–Poiseuille through Churchill (assert vs the code's own Churchill prediction ±0.5%; physics-vs-Dh-approx documented, not tested).
- P monotone decreasing; Tsat(s) decreasing; pressure-floor clamp emits critical warning, output finite.

**Flow split (`flowSplit.test.ts`)**:
- Two identical channels → mdot_i = mdotTotal/2 to machine precision; repeated call byte-identical (JSON.stringify equality).
- Three channels, Dh ratios {1, 1.2, 1.5} → ΔP_i spread < 1e−3, Σmdot exact.
- Synthetic N-shaped ΔP(m) (crafted heated-channel table) → `LEDINEGG_RISK` emitted, finite deterministic result.

**Coupled integration (real WASM, worker test adapter)**: sample plate, R134a, mdot from a solved cycle: converges ≤ 12 outers; duty vs applied power ±1%; symmetric channels get symmetric mdot; exit superheat finite; repeat-solve byte-identical.

**E0 regression**: all existing plate/fdm/voxelize tests unchanged; new test: `runPlateSim(input-without-channels)` result JSON-identical to a pinned pre-E1 snapshot, and identical whether or not `satTable` arg is passed.

**Perf smoke (CI)**: sample plate 1 mm coupled solve < 30 s wall (generous CI margin; local target < 5 s).

---

## 6. Milestones (every task tiered)

**E1-M1 — Geometry: labels, ports, geodesic (≈2 d)** — gate: labeling/geodesic/port tests green, E0 regression green.
- types.ts contract rev **[F]** (contract file, cross-module blast radius).
- `label.ts` sealed classification + component ids + port assignment **[O]** (subtle flood-fill invariants, but fully specified with acceptance tests).
- `geodesic.ts` chamfer Dijkstra + bins + smoothing **[O]** (deterministic-heap details need care).
- `voxelize.ts` `wettedVoid` parallel array **[S]** (mechanical additive change, tests given).

**E1-M2 — Properties + correlations (≈1.5 d)** — gate: all hand anchors ±0.5%.
- `satTable.ts` type/interp/builder + range guards **[O]** (guard-heavy but specified).
- `correlations.ts` GW/Cooper/Kandlikar/Gnielinski **[O, F reviews constants]** (constants are thermo-critical; transcription errors are silent).

**E1-M3 — March + split (≈2 d)** — gate: energy invariant 1e−12, split symmetry exact, Ledinegg test green.
- `march.ts` **[F]** (solver-internal numerics; regime logic + determinism are load-bearing).
- `flowSplit.ts` **[F]** (non-monotonic-map damping is the kind of thing that "works until it doesn't").
- Test fill from F-authored specs **[O]** (mechanical once anchors are specified).

**E1-M4 — Outer coupling (≈2 d)** — gate: coupled sample-plate integration test green + perf smoke.
- `couple.ts` orchestrator + relaxation + best-iterate fallback + warnings **[F]** (the convergence engineering is the hard part of E1).
- `fdm.ts` warm start **[O]** (additive, E0-identical default, easy to verify).
- `plate/index.ts` branch + E0-fallback degradation **[O, F review]** (touches the E0 byte-identical guarantee).

**E1-M5 — Worker, store, apply-to-loop (≈1.5 d)** — gate: serialize v3 round-trip + apply test.
- `engine.worker.ts` table build + transfer list **[S]** (pattern exists at `runPlate`).
- `appStore.ts` channels state, `effectiveChannelSpec`, serialize v3 + sanitization, `applyPlateToLoop` **[F]** (contract file).
- `loopModel.ts` `evapDP` in pass-2 **[F]** (contract file + determinism-test blast radius).

**E1-M6 — PlateLab UI (≈2 d)** — gate: port picking round-trips to a run; overlays render from result arrays only.
- ControlsPanel channels card + numeric port entry **[S]** (form work).
- Viewport3D pick mode + port gizmos + overlay modes **[O]** (imperative three.js lifecycle discipline).
- ResultsPanel channel table + apply button, `geometry.ts` color mapping + tests **[S]** (display-only, patterns exist).

---

## 7. Risk register

| Risk | Mitigation |
|---|---|
| Boiling correlations out of validity range in mini-channels (GW developed for D ≥ ~3 mm tubes; rectangular Dh approximation) | `GW_OUT_OF_RANGE` info when G ∉ [50, 4000] kg/m²s or Dh < 2 mm; Kandlikar cross-check selector; accuracy class stated in warning text and docs. Honesty is the spec. |
| Outer-loop oscillation at the dryout cliff (h collapses → wall heats → rewets) | ω = 0.5, per-face h clamp [0.25×, 4×]/iter, deterministic best-iterate fallback on non-convergence, `CHANNEL_OUTER_NOT_CONVERGED` — never silent. |
| Ledinegg multiplicity: converged split is only one admissible solution | Slope-surrogate keeps iteration stable; `LEDINEGG_RISK` says explicitly that hardware may sit on a worse branch. No pretense of uniqueness. |
| Port sealing fragility on open meshes (wrong region size) | Leak detection (channel still floods outside) → critical warning + E0 fallback; UI paints the port gizmo red; snap + `CHANNEL_PORT_SNAPPED` for closed plates. |
| E0 byte-identity broken by refactors around `classifyVoids`/`collectBoundaryFaces` | E1 uses new entry points (`classifyVoidsSealed`, extended face collector return); pinned-snapshot regression test in CI. |
| Glide blends (R404A/R507A): linear T(x) between bubble/dew + dew-based table | Info warning when glide > 1 K; column pair (Tbubble, Tdew) already in the table so E2 can refine without a contract change. |
| Perf at 0.5 mm grids (184k unknowns × 12 outers) | Warm-started CG + 1e−5/1e−6 tolerance schedule (fixed → deterministic); perf smoke test; UI voxel-size hint when channel cross-section < 3 voxels (`CHANNEL_RESOLUTION_LOW`, warning — h and Dh degrade fast below that). |
| Cycle/plate inconsistency confuses users (plate duty ≠ cycle Qevap until applied) | Persistent PlateLab banner comparing plate duty / exit SH / ΔP against the cycle's values; apply action shows a diff preview. |

---

## 8. Open questions (user-level)

1. **Port-designation default UX**: when channels are detected and E1 is enabled, is it acceptable for the app to auto-propose two axis-aligned band regions at the two ends of the channel bounding box (one click to confirm), with click-to-place sphere ports as the manual override — or do you want manual placement to be the only mode (no magic)?
2. **Apply-to-loop scope**: writing the plate's achieved exit superheat into the TXV `superheat` setpoint changes the meaning of that field from "control setting" to "plate-derived value". Acceptable for your bench workflow, or should apply be limited to evaporator `Q` + `evapDP` (superheat shown as a discrepancy only)?
3. **Refrigerant source in PlateLab when no cycle result exists**: full fluid list (maximum freedom, risk of plate/cycle mismatch), or restricted to refrigerants present in the current graph (with manual override behind a toggle)?

---

### Critical Files for Implementation
- C:\Users\Administrator\cryobench\src\engine\types.ts
- C:\Users\Administrator\cryobench\src\engine\plate\voxelize.ts
- C:\Users\Administrator\cryobench\src\engine\plate\index.ts
- C:\Users\Administrator\cryobench\src\engine\worker\engine.worker.ts
- C:\Users\Administrator\cryobench\src\store\appStore.ts
