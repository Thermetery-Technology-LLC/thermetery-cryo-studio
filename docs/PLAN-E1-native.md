# Cryo Studio — E1 + E2 Plan: Correlation-Coupled Plate & the Native CHT Moat

Planned 2026-07-05 via a 3-explorer + 3-Plan-agent panel (designs verified against code at
`C:\Users\Administrator\cryobench`, HEAD 738681c). This plan supersedes the E2 "Electron shell +
sidecar" shape in `docs/research/gpu-strategy.md` Lane C — see Decisions below.

## Context

PLAN-v2.md's North Star: the product moat is **conjugate heat transfer of the evaporator/cold-plate
region + faithful suction/discharge line hydraulics**. E0 (3D conduction FDM, uniform h) is shipped.
This plan covers:
- **E1** — per-channel two-phase march (local boiling h via Gungor-Winterton/Kandlikar, parallel-channel
  flow split, outer-iterated with the conduction FDM), CPU f64, in the TS engine.
- **E2** — the moat: coupled 3D-conduction ↔ 1D two-phase network CHT at engineering precision — now
  delivered as a **native C++ / Vulkan / Dear ImGui application** (user decision, 2026-07-05), plus
  distributed line segments in the cycle engine.

## Decisions of record (user, 2026-07-05)

1. **Go native.** No Electron shell. Native app = C++20 + Vulkan (compute f64 **and** rendering,
   zero-copy) + Dear ImGui (docking) — all-MIT stack (ImGui, ImPlot, GLFW zlib, volk/VMA MIT,
   CoolProp MIT). The former "sidecar" design is promoted: its compute core, frame/design-file
   model, CPU-f64 floor, and parity-golden machinery become the application core.
2. **Dual surface + OSS branch.** Web app stays the zero-install demo/reach surface. A branch
   `web-classic` is cut from main immediately before the first `native/` commit — the lightweight
   web-only snapshot that seeds the future OSS drop (2D frontend). OSS boundary discipline continues
   on main.
3. **Native first-release scope: 3D workshop + CHT lab.** 2D builder + results stay web-only
   (they're the OSS candidates). Consequence: the full engine (cycle solver, lineLoss, charge,
   plate, channels) ports to C++ with the TS implementation as golden reference. Design files
   (JSON v3) interchange between surfaces.
4. **Cross-vendor Vulkan f64 required** (not AMD/HIP-first). `shaderFloat64` is a required device
   feature; deterministic threaded CPU-f64 is the universal fallback. HIP demoted to an optional
   AMD-tuning lane, indefinitely deferred.
5. **E1 implemented in the TS engine first** — ships in the current app within the E1 milestones and
   produces the goldens the C++ port must match.
6. **Apply-to-loop scope: evaporator Q + new `LoopSpec.evapDP` only.** Exit superheat is shown as a
   discrepancy readout vs the TXV setpoint, never written into it.
7. **Bench validation: harness now, data when ready.** CSV schema + agreement scripts ship with E1;
   the measurement campaign (single-phase water ΔP-vs-flow ≥8 pts over 3× span, then Rjc at ≥3
   loads) runs whenever Thermetery rig time is free. Not a gate on E1 shipping.
8. **License hygiene:** license-gate CI step (allowlist MIT/BSD/Apache/ISC/0BSD/CC0/zlib; flag MPL;
   deny GPL/LGPL/AGPL in shipped deps) for both npm tree and native third_party.

Product-default decisions taken without asking (veto in review): port regions auto-proposed as
axis-aligned bands at channel-bbox ends with click-to-place sphere override; PlateLab refrigerant
list restricted to graph refrigerants with a manual-override toggle; determinism policy sentence:
*"Truth results are byte-identical per backend; f32 previews are device-stable, always badged,
never persisted."*

## Panel-synthesis corrections (load-bearing)

- **Wall-flux closure is NOT Picard.** GW's enhancement term E ∝ Bo^1.16 ∝ q″^1.16 makes the local
  fixed point q″ = h(q″)·(Tw − Tf) non-contractive exactly in boiling-dominated states. Mandate:
  **safeguarded bisection on ln q″, fixed 40 steps**, bracket [h_l·ΔT·0.1, q_cap],
  q_cap = min(10 MW/m², 0.8·q_CHF Zuber); r(q_cap) < 0 ⇒ clamp + DRYOUT_RISK(critical, marginK=0).
  Deterministic + smooth for every FD layer above.
- **Determinism rulebook (goes into ARCHITECTURE):** fixed iteration counts wherever an FD Jacobian
  differentiates through the loop (wall-flux bisection, channel march steps, anything inside the
  cycle Newton); data-deterministic tolerance exits allowed where nothing differentiates through
  (outer CHT loop, flow-split Newton on its own residual). No Date.now/Math.random/
  hardwareConcurrency in solver paths (grep-guard test). CPU reductions in array-index order.
- **Properties for the march:** per-solve saturation table (128 log-spaced pressures, Fritsch–Carlson
  monotone cubic ⇒ C¹, Newton-friendly), built worker-side from PropsAPI; propsCache is unusable for
  the march (exact-float keys ⇒ ~0% hits). Columns: Tbubble, Tdew, hF, hG, rhoF, rhoG, muF, muG, kF,
  kG, cpF, cpG, sigma + scalars Pcrit/Tcrit/molarMass. Clamp + PROPS_TABLE_CLAMP, never NaN.
  Native FluidTables: same shape at 256 points + vapor h(P,T) subgrid.

## E1 contracts digest (types.ts, [F])

```ts
PortRegion = box{min,max} | sphere{center,radius}          // plate-local m
ChannelFlowSpec { refrigerant, mdotTotal, inletPressure, inletEnthalpy,
                  inlet: PortRegion, outlet: PortRegion,
                  correlation?: 'gungorWinterton'|'kandlikar', maxOuterIterations? }
PlateSimInput  += channels?: ChannelFlowSpec               // absent ⇒ E0 byte-identical
PlateSimResult += channels?: PlateChannelsResult           // per-channel results + channelId/sBin arrays
ChannelResult  { id, cellCount, length, volume, avgHydraulicDiameter, mdot, dP,
                 exitQuality|null, exitSuperheat, dryout, dryoutS|null, dryoutMarginK,
                 hMean, charge, profiles s/h/x/P/Tf/qpp (Float64Array, nBins) }
LoopSpec       += evapDP?: number    // Pa, added to suction ΔP in existing pass-2 (fast path untouched)
// Observability (validation lane):
AccuracyClass = 'exact'|'discretization'|'correlation20'|'correlation30'
SolveAudit    { level, iterations, cap, residual, converged }
ResultProvenance { backend, precision, deterministic:'byte'|'device-stable', engineVersion, audits }
```

Signature-only changes: `runPlateSim(input, onProgress?, satTable?)`;
`solveConduction(..., initialT?)` warm start. Worker protocol shape unchanged for E1 (channels ride
inside runPlate; worker builds the SatTable since it owns props; channelId/sBin buffers added to the
transfer list).

## E1 algorithm digest (full detail in the committed design docs, task M6.0)

- **Labeling/ports (`label.ts`):** `classifyVoidsSealed` — boundary flood fill that never traverses
  port-region void cells ⇒ open-port channels classify internal; per-component ids by first-encounter
  linear scan; fed channel = component touching both port regions; unfed → E0 uniform-h Robin +
  CHANNEL_UNFED; leak → CHANNEL_PORT_LEAK (critical, E0 fallback). Port sphere snap for closed plates.
- **Geodesic (`geodesic.ts`):** multi-source 26-neighbor chamfer Dijkstra (weights dx/dx√2/dx√3,
  (dist, linearIndex) tie-break), s-bins nBins = clamp(ceil(L/dx), 10, 200), per-bin A/Pw/Dh with
  3-bin moving average; sample-plate hand anchors A=20 mm², Pw=18 mm, Dh=4.444 mm, L=56 mm.
- **March (`march.ts`):** fixed-step (P,h) at bin edges; energy h_{j+1}=h_j+Q_j/mdot (invariant to
  1e-12); momentum via lineLoss.ts (Churchill/homogeneous) on synthetic per-bin LineSpec + homogeneous
  acceleration term; local Tsat from table (in-plate ΔP eats superheat — captured).
- **Local h (`hField.ts`):** GW-1986 primary (h_l Dittus-Boelter, E, S, Cooper pool with p_r/M),
  Fr correction when Fr < 0.05; subcooled Gnielinski/laminar blend; x∈[0,0.05] ramp; dryout at
  x ≥ 0.95 → linear ramp to vapor Gnielinski + DRYOUT_RISK (warning exit-bin ≥0.90, critical
  interior ≥0.95) with continuous `dryoutMarginK`; Kandlikar as cross-check option (F_fl table,
  fallback warning). Wall-flux closure per the bisection mandate above.
- **Flow split (`flowSplit.ts`):** equal-ΔP across fed channels, Σmdot fixed; damped updates
  (0.7, ±50% clamp, floor 2%/N), fixed FD step, cap 12; slope ≤ 0 ⇒ magnitude surrogate +
  LEDINEGG_RISK (multiple distributions exist; hardware may sit on a worse branch);
  spread < 1e-3 exit; FLOW_MALDISTRIBUTION info/warning at 1.5×/2.0× max/min.
- **Outer loop (`couple.ts`):** ω = 0.5 under-relax on per-face h and Tf, per-face h clamp
  [0.25×, 4×]/iter, CG warm start + tolerance ladder (1e-4 early outers → 1e-6 final, indexed by
  iteration not wall-clock), exit on Q-vector L∞ < 1% AND |ΔTmax| < 0.05 K, cap 12, deterministic
  best-iterate fallback + CHANNEL_OUTER_NOT_CONVERGED. Bin flux from Robin outflow ⇒ march/FDM
  energy closure exact at convergence. Perf: sample plate ≪5 s; 0.5 mm ~15–25 s warm-started.
- **Uncertainty comms:** every derived number carries AccuracyClass; optional bracket band = two
  extra outer solves at h×0.75/h×1.25 (opt-out, CPU only). GW-vs-Kandlikar disagreement (~15%)
  displayed as secondary readout — honesty is the differentiator.

## Correlation anchor vectors (hand-derived by the panel; encode verbatim, ±0.2% intermediates, ±0.5% final)

- **GW-1** (D=0.005, G=300, x=0.2, q=20000; ρf=1295, ρg=14.4, μf=2.67e-4, μg=1.07e-5, kf=0.092,
  Prf=3.8, hfg=1.986e5, p_r=0.072, M=102): Re_l=4494.4, h_l=603.4, Bo=3.3568e-4, X_tt=0.50654,
  E=5.699, S=0.58777, h_pool=2810.4 → **h_tp=5090 W/m²K**.
- **GW-2** (G=50 horizontal): Fr=0.0304 → E₂=0.8720, S₂=0.17436.
- **K-1** (same as GW-1, h_l=603.4, F_fl=1.63): Co=0.31967; convective 7.194 vs nucleate 7.219
  (deliberately 0.4% from branch switch) → **h_tp=4356**.
- **K-2** (x=0.5, h_l=450): Co=0.10545, conv 12.626 → **h_tp=5682**.
- **Gnielinski** Re=1e4, Pr=3.8: f=0.031480, Nu=62.79.
- **Honesty check:** GW-1/K-1 ratio asserted > 1.10 (documentation test — the disagreement IS the
  accuracy class; nobody "fixes" it).
- Cross-check requirement: independent scratch reference script (different agent than implementer,
  F-reviewed) reproduces all vectors before they become canon.

## Milestone todo list

Tiers: [S]=Sonnet, [O]=Opus, [F]=Fable. Standing protocol: acceptance tests handed up front;
[S]/[O] get 2 attempts → stuck-report → Fable mentor → retake. Contract files + npm install remain
[F]-only. ⚠ = high stuck-risk (budget mentor time).

### Track A — E1 in the TS engine (v2.2)

- **M6.0** Commit plan + design docs: `docs/PLAN-E1-native.md` (this document distilled), full panel
  designs to `docs/design/e1-plate-march.md`, `e2-native-program.md`, `validation-tiering.md`
  (sources in session scratchpad: design-e1/e2/val.md), amend gpu-strategy.md (Lane C revised:
  native app; Electron considered and rejected — rationale) + ARCHITECTURE ownership rows +
  determinism rulebook [S, F reviews the rulebook wording]
- **M6.1** types.ts contract rev (ChannelFlowSpec/ChannelResult/provenance/audits/evapDP) [F]
- **M6.2** `label.ts` sealed classification + component ids + port assignment [O]
- **M6.3** ⚠ `geodesic.ts` chamfer Dijkstra + bins + per-bin geometry [O] — acceptance: sample-plate
  anchors exact; serpentine within 5% of hand length
- **M6.4** voxelize.ts `wettedVoid` parallel array (additive) [S]
- **M7.1** `satTable.ts` build + Fritsch–Carlson interp + range guards [O]
- **M7.2** `correlations.ts` GW/Cooper/Kandlikar/Gnielinski + anchor tests [O; F reviews constants]
- **M7.3** Wall-flux bisection closure + CHF cap [F] (thermo-critical numerics)
- **M7.4** New warning codes + messages (DRYOUT_RISK, LEDINEGG_RISK, FLOW_MALDISTRIBUTION,
  CHANNEL_*, PROPS_TABLE_CLAMP, CORRELATION_RANGE) [S]
- **M8.1** `march.ts` fixed-step march [F]
- **M8.2** ⚠ `flowSplit.ts` equal-ΔP split + Ledinegg handling [F]
- **M8.3** `couple.ts` outer loop + relaxation + best-iterate + audits [F]
- **M8.4** fdm.ts warm start + plate/index.ts branch + E0-fallback degradation [O, F review]
- **M8.5** Invariant test suite (energy 1e-12, symmetry, limits, grid contraction, E0 pinned
  snapshot, byte-identical repeat, order-shuffle, grep-guard) [O from F-authored spec]
- **M9.1** engine.worker.ts table build + transfer list [S]
- **M9.2** appStore channels state + effectiveChannelSpec + applyPlateToLoop (Q + evapDP only) +
  serializeDesign v3 + sanitization [F]
- **M9.3** loopModel.ts evapDP in pass-2 [F]
- **M9.4** PlateLab UI: channels card [S]; port pick mode + gizmos + overlay modes (T / channel /
  x(s) / h(s)) [O]; per-channel table + discrepancy banner + Apply button + accuracy badges [S]
- **M10.1** Validation ledger: `validation/` goldens + `parity.ts` gates + goldens.test.ts [F spec, O impl]
- **M10.2** Bench harness: `bench.ts` CSV schema + agreement metrics (MAE, signed bias, log-log
  shape exponent; pass / pass-with-bias / fail; bands ±15% 1-phase ΔP, ±25% 2-phase/Rjc) +
  `scripts/validate-bench.mjs` + synthetic tests [F schema, O impl]
- **M10.3** Rig-metadata template + example CSVs + how-to doc [S] — *measurement campaign
  data-gated on Thermetery rig time; not blocking*

Gate A: all v1/v2 tests + E0 pinned snapshot green; coupled sample-plate integration converges ≤12
outers, duty vs applied power ±1%, byte-identical repeat; perf smoke <30 s CI.

### Track B — Distributed line segments (TS engine; parallel with Track A after M6.1)

- **M11.1** types.ts LineSegment rev (segments authoritative when present; aggregates =
  denormalized summary, loader drops on >0.1% mismatch) + compile.ts mapping + routeSync
  per-leg emission + sanitizeEdgeLine [F]
- **M11.2** `lineSegments.ts` fixed forward march + evalCycleCore pass-2 splice (no new loops;
  determinism + FD smoothness preserved) [F]
- **M11.3** Charge per-segment + LineDrops.profiles decoration + charge source-of-truth switch
  ('lumped' | 'segmented', never both per role) [O]
- **M11.4** Segment tests: N-segment identity = lumped to 1e-12; 2-segment hand case; R134a 6 m/8-seg
  suction bound |ΔP_seg − ΔP_lump|/ΔP_lump ≤ 2·(ΔP/P); determinism suite green [O]

### Track C — Native program (C++20 + Vulkan + Dear ImGui; repo dir `native/`)

- **N0.1** ⚠ Vulkan f64 probe on the RX 6800M: shaderFloat64 feature check + f64 saxpy/dot
  microbench (1M elements, match CPU ≤1e-12 rel, sustained ≥200 GB/s) [O] — *day one, gates N1*
- **N0.2** Repo restructure: `native/` CMake skeleton (GLFW+volk+VMA+ImGui docking+ImPlot vendored),
  MSVC CI compile+ctest job, license-gate CI (npm + native third_party) [S, F reviews layout]
- **N0.3** Cut branch `web-classic` immediately before first native/ merge (OSS-prep snapshot) [S]
- **N1.1** Frame/design-file model: C++ mirror of design JSON v3 + golden frame fixtures shared
  with vitest [F contract, O impl]
- **N1.2** CPU-f64 conduction CG (deterministic threaded: static partition, fixed-tree reductions;
  byte-identical 1-thread vs 8-thread) + golden parity vs WASM (|ΔT|∞ ≤ 1e-3 K, Rjc ≤ 0.05%) [O, F review]
- **N1.3** ⚠ Vulkan f64 CG kernels (stencil/axpy/fixed-shape two-pass reductions, no atomics;
  scalars device-resident; chunked convergence checks) — byte-identical rerun same device;
  500k-cell iter ≤ 2 ms on 6800M [F]
- **N2.1** CoolProp native + FluidTables generation + property layer parity vs TS tables (<0.1%) [O]
- **N2.2** ⚠ Cycle engine port (solver, lineLoss, charge, warnings) vs TS goldens: full cycle test
  fixture export from vitest → ctest golden parity (tolerance gates, order-normalized warnings) [F
  design + port review, O transliteration]
- **N3.1** ImGui shell: window/docking/Vulkan renderer + design open/save + STL import [O]
- **N3.2** App chrome: theme, panels, error surfaces, credits/licenses screen [S]
- **N4.1** Voxelizer + label/geodesic port vs TS goldens [O]
- **N4.2** E1 channel modules port (correlations/march/split/couple) vs TS E1 goldens [O, F review]
- **N4.3** ⚠ Coupled CHT steady: Anderson(3) on wall-T fixed point (2 Picard warmup ω=0.5, QR with
  column drop, safeguard restart + ω halving, cap 50, energy closure ≤0.1%) — GPU f64 conduction +
  CPU march/split [F]
- **N4.4** Zero-copy field viz: temperature volume/slice rendering straight from solver buffers +
  probe readouts + channel overlays [O]
- **N5.1** Native 3D workshop: parts/tubes rendering from design file (registry-equivalent
  visuals), camera/picking [O]
- **N5.2** Router port (routeMath/ArcCurve3/defaultRoute/collision — pure math) vs TS goldens [O]
- **N5.3** Workshop interaction: move/rotate parts, waypoint editing, gauge picker, live paint from
  native cycle solves [O]; HUD (ImPlot P-h) [S]
- **N6** (stretch, own gate) Transient CHT: backward Euler + fixed dtSchedule + quasi-steady channel
  assumption (warn if dt < 5× transit) + pull-down playback UI [F design sign-off, O impl, S UI] —
  analytic gates: lumped-capacitance step response ±1% at τ/2τ/3τ; energy conservation ±0.5%
- **W1** (optional, demo surface, droppable) Browser WebGPU f32 preview: WGSL port of N1.3's PCG
  structure + preview badge + device self-certification (PREVIEW_GATES: |ΔT|max ≤ 0.1 K, Rjc ±1%;
  flags match unless |marginK| < 0.5 → "marginal") [O, F numerics review] — only after N1 stabilizes

Gate C1 (N1–N2): native truth backend passes NATIVE_GATES vs WASM goldens (|ΔT|∞ ≤ 1e-3 K,
Rjc/mdot ±0.05%, x_out ±0.001, identical warning sets); byte-identical rerun.
Gate C2 (N4): coupled CHT on sample plate matches TS E1 within correlation-free invariants (energy
closure, symmetry) and TS-golden tolerance; Anderson ≤ 8 iters on the manufactured contraction case.
Gate C3 (N5): a design built in the web 2D builder opens natively, solves, and round-trips.

### Sequencing

1. M6 → M7 → M8 → M9 (serial spine; M7.1∥M7.2∥M7.4 and M9.4∥M10 parallel-safe — disjoint files).
2. M11 parallel with M7+ (disjoint: cycle vs plate trees). N0.1 probe runs day one (independent).
3. N0.2/N0.3 after M9 lands (branch cut captures E1 in the web snapshot). Then N1 → N2 → N3 → N4 →
   N5 → N6; N1.2∥N1.3 after N1.1; N4.1∥N4.2.
4. Never parallel: contract files (F serializes); voxelize.ts (M6.2 → M6.3 sequential);
   plate/index.ts during M8.
5. Mentor budget priority: N1.3/N4.3 > M8.2 > N2.2 > M6.3 > N0.1.

### Effort (agent-time, rough)

Track A ≈ 10–13 d; Track B ≈ 3–4 d; Track C ≈ 25–35 d (N6/W1 stretch excluded). Suggest shipping
cadence: v2.2 = A+B; v3.0-alpha = N0–N4 (CHT lab); v3.0 = +N5 (workshop).

## Verification

- Every milestone lands with its acceptance tests (listed above) in the same commit; CI (Node 22:
  typecheck → oxlint → vitest → build → bundle gates; MSVC: compile → ctest → goldens) stays green
  throughout; byte-identical determinism tests extended to E1 and native backends.
- E2E after M9: dev server (`cryobench-dev`), load sample plate, enable channels, auto-ports,
  run → per-channel table + overlays; Apply-to-loop → cycle re-solve shows evapDP in suction state;
  screenshot + console-clean proof.
- E2E after N4: same design file opened in the native app, CHT solve, field rendered, results match
  web-app E1 within gates; after N5: web-built design solves + edits natively (Gate C3).
- Bench harness proof: synthetic CSVs (perfect → MAE 0; +20% bias → pass-with-bias; shape-broken →
  fail).
- GPU work validated on the 6800M via scripted local runs (CI stays compile-only for GPU); NVIDIA
  cross-vendor validation deferred until an NVIDIA box is available (flagged to user).

## Top risks

| Risk | Mitigation |
|---|---|
| Vulkan f64 unavailable/slow on a target driver | N0.1 probe day one; required-feature check at device pick; CPU-f64 floor always ships |
| Real-STL channel extraction (open ports, thin walls) | Port sealing + leak detection + E0 fallback + manifold-mode lump; real Thermetery STL corpus when available; wall<2·dx warning |
| Ledinegg multiplicity | Deterministic uniform-split continuation, slope surrogate, explicit LEDINEGG_RISK wording — never claim uniqueness |
| Outer-loop oscillation at dryout cliff | ω=0.5 + per-face h clamps + best-iterate fallback + audit trail; never silent |
| C++ port drift vs TS reference | Golden fixtures exported from vitest, consumed by ctest; tolerance gates honest about FMA/libm (byte-parity only per-backend) |
| Native program scope creep | Workshop+CHT only; 2D builder/results permanently web; W1/N6 explicitly droppable |
| GW/Kandlikar out of validity in mini-channels | CORRELATION_RANGE warnings (G∉[50,4000], Dh<2 mm), accuracy-class bands, correlation cross-check readout |

## Amendment 2026-07-05 — M8 implementation findings (binding refinements)

Empirical results from the sample-plate coupled solve; these supersede the corresponding
details above and bind the native port (N4.2/N4.3):

1. **Wall-flux closure: E/S frozen at the lagged bin flux.** The full Bo-in-E dependence
   (E = 1 + 24000·Bo^1.16, Bo ∝ q″) is superlinear — in boiling-dominated states (low G,
   e.g. 50 kg/m²s) q = h(q)·ΔT then has NO stable root and h(ΔT) is non-monotone; no outer
   scheme converges on it (Picard, tangent-Newton, Anderson all verified ringing). Bo inside
   E/S is evaluated at the lagged bin flux (bulk-agitation quantity, bin-scale); the closure
   bisects only the Cooper q^0.67 dependence (concave ⇒ unique stable root). Fully
   self-consistent at convergence.
2. **Outer loop = fixed point on the wall-temperature field.** Full Picard steps (ω = 1;
   the lagged-E map is self-contractive, measured gain ≈ 0.6–0.83) with a growth safeguard
   (2 consecutive ‖f‖∞ increases → 0.25 step). Anderson(3) was implemented and REJECTED for
   the TS solver: the duty state mutating under the map makes G too noisy for secant
   extrapolation (residual 4 K → 18 K the moment AA engaged). The native N4.3 solve may
   re-attempt AA against a cleaner fixed-G evaluation; this Picard loop is its mandatory
   fallback and golden reference.
3. **Duty state under-relaxed at ω = 0.5** — damps the cross-channel redistribution mode
   (duty→split/quality→h→duty has positive feedback; observed period-2 duty/split swap).
   The E/S lag reads the RAW last extraction (wall-loop dynamics), the march reads the
   relaxed state.
4. **Convergence gate**: walls ‖G(w)−w‖∞ < 0.05 K AND per-channel duty totals < 1%.
   Per-bin duty L∞ keeps a slow physically-inert slosh at extreme-G corners and is
   diagnostic only (E1_DEBUG).
5. **Flow split warm-starts from the previous distribution** (Ledinegg branch continuation);
   ṁ is the split's soft variable — mirror-symmetric cases match ṁ only to a few percent
   inside the 1e-3 ΔP-spread tolerance, while ΔP matches to ~0.1%. Tests assert ΔP, not ṁ.
