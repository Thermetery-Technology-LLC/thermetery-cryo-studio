> **Current-reading note:** This is a historical E1/E2 panel record, not the current validation
> policy or an inventory of shipped features. The 2026-08-04 open-core / closed-native decision
> retired cross-engine warning parity and byte-identical round trips as gates; per-engine
> determinism and validation remain binding. WebGPU f32 preview remains deferred. See
> [AGENTS.md](../../AGENTS.md), [scope status](../SCOPE-STATUS.md), and
> [validation](../validation.md) for the current rules and status.
>
> **Provenance.** Authored 2026-07-05 by the E1/E2 design panel (panel seat 3 of 3; verified against
> code at `C:\Users\Administrator\cryobench` 2026-07-05). Status: **adopted**, with the
> panel-synthesis corrections listed in `docs/PLAN-E1-native.md` — the corrections are consistent
> with this document (this panelist independently derived the same bisection mandate for the
> per-point wall-flux closure in §4.1, and the determinism-rulebook table in §4.2 is the one carried
> into `docs/PLAN-E1-native.md` and `docs/ARCHITECTURE-v2.md` verbatim).
>
> **Amendment 2 (2026-07-05) — partial supersessions.** Kept intact below as the engineering
> record, but the following details drifted from the as-built E1 and are superseded:
> (a) §2/§3's `'native-sidecar'` backend discriminator and `SIDECAR_GATES` — as-built is
> `'native'` and the gates are named `NATIVE_GATES` (native-app decision, no sidecar);
> (b) §4.2's flow-split row ("damped Newton, cap 30, FD step 1e-6 in ln ṁ, backtracking 8")
> — shipped `flowSplit.ts` is a secant-to-common-ΔP scheme: damping 0.7, FD step 1e-3 rel,
> ±50% clamp, floor 2%/N, cap 12, spread exit 1e-3;
> (c) §D4/§4.2's illustrative outer-CHT exit ("|Δh|/h < 1e-3 AND |ΔT|max < 0.01 K, cap 30")
> — shipped gates are ‖G(w)−w‖∞ < 0.05 K AND per-channel duty totals < 1%, cap
> min(30, max(2, spec ?? 12)) (`couple.ts`, PLAN-E1-native Amendment 1);
> (d) §3's `scripts/parity-report.mjs` — deferred to the native phase
> (`generate-goldens.mjs --check` covers the single-backend need; `native/apps/cryoparity`
> is the cross-backend ledger CLI);
> (e) §6's milestone numbering is historical — `docs/PLAN-E1-native.md` Track A/B numbering
> governs (M10 = ledger+bench, M11 = line segments, W1 = WebGPU preview).

---

# Cross-Cutting Design: Validation Strategy, Risk Register, Delegation Plan for E1+E2

Panel seat 3 of 3. Scope: how we know the numbers are right, what can kill us, and who builds what. Verified the digest against code (voxelize.ts labels discarded at `src/engine/plate/index.ts:104-106`; propsCache exact-float keying confirmed; 13 warning-emission sites in `warnings.ts`; protocol has no backend discriminator yet). Digest holds.

---

## 1. Design Decisions (rationale)

**D1 — Validation is a shipped artifact, not a dev activity.** Thermetery's product is credible numbers. Every fidelity tier (E0/E1-CPU/E2-preview/E2-sidecar) gets a machine-checkable *validation ledger*: correlation anchors, solver invariants, cross-backend parity certificates, and bench-data agreement reports. The ledger is versioned in-repo (`validation/`) and surfaced in the UI ("this build passed 214/214 validation gates"). Rationale: it converts test infrastructure into a sales asset and forces honesty about accuracy classes.

**D2 — Frozen-property test vectors, not literature-transcribed ones.** Published GW/Kandlikar worked examples embed property lookups whose provenance we can't pin (which R12 table, which edition). Instead: freeze *all* fluid properties as literal test inputs, hand-derive the full correlation chain including intermediates (E, S, h_l, h_pool, Co, Bo, both Kandlikar branch values), and assert each intermediate at ±0.2%, final at ±0.5%. A transcription error in any term fails at exactly that term. I derived two complete vectors below (§5) that an [O] executor can encode directly. Cross-check requirement: an independent scratch reference script (Python or plain Node, hand-coded by a different agent than the implementer, F-reviewed) must reproduce the vectors before they become canon.

**D3 — Two-tier determinism policy (recommendation for user sign-off, Q2 in §8).**
- **Truth backends (WASM CPU f64, native sidecar f64): byte-identical per backend.** Same spec → byte-identical result JSON on the same backend, every time, forever within a version. This extends the existing product feature.
- **Preview backend (WebGPU f32): run-to-run stable on one (device, driver) pair; tolerance-parity across devices; never persisted.** Achievable without cost: no float atomics, fixed-shape two-pass reductions (workgroups write partial sums to distinct slots; second pass reduces in fixed order). Cross-device byte-identity is impossible (driver codegen, FMA contraction) and chasing it would waste the bandwidth win. Preview results are never written into design files or reports — they exist only as pixels with a badge.
- **Cross-backend (WASM vs sidecar) parity is a tolerance gate, never a byte gate** (FMA, libm, vectorization order make byte-parity across compilers a lie we shouldn't promise).
- **Native self-goldens are a per-libm promise, not a per-machine one (D-E9β-libm, 2026-07-24).** The native transient self-golden (`cryostudio --check-transient-goldens`) byte-gates on the box that generated it, but the CoolProp/Cooper pool *seed* of the two `floodedPool` cases (`plate-e9-dynpool-pulse`, `plate-e9-gamma-film`) is set by OS-CRT transcendentals (`pow/log10/tanh` via `msvcrt.dll`), which drift ~1 ULP across Windows builds — so byte-identity there is only reproducible on the seeding libm. Off the byte-reference box (env `CRYO_GOLDEN_BYTE_REFERENCE` unset) those two cases fall back to a numeric-tolerance compare (physical/derived leaves 1e-6 rel, absFloor 1e-9; the CG-convergence telemetry `residual` / `energyLedger[*].relError` 1e-3 rel; field-content `hash`es skipped; `engineVersion` / structure / counts stay exact). `internalChannels` cases stay a hard byte gate everywhere (pure IEEE `+ − × ÷` is portable). This is the native analogue of the web module-golden platform-scoping (`docs/validation.md`); it lets a non-seeding box (e.g. a second build machine) cut a release while the seeding box keeps the strict 1-ULP regression gate.
  - **Correction, 2026-07-25 (R-2/R-3).** That last clause described an intent, not a wired mechanism: `CRYO_GOLDEN_BYTE_REFERENCE` had a READER (`transient_cli.cpp`) and this prose and **no setter anywhere in the tree** — the ctest registration set no `ENVIRONMENT`, `release.ps1` ran bare `ctest`, and no preset or documented operator step armed it. So the strict tier was armed by no lane, and sub-1e-6 FP-ordering drift in the two `floodedPool` cases would have taken the fallback and passed. It is now armable: `-DCRYO_GOLDEN_BYTE_REFERENCE=ON` at configure (a CMake `option`, which sets the ctest `ENVIRONMENT`) or `release.ps1 -ByteReference`.
  - **The default is OFF, empirically.** Arming it on this box fails `plate-e9-dynpool-pulse` at byte 30 — committed `285.89935514952253` vs actual `285.899355149522`, ~1e-12 relative, textbook OS-CRT transcendental drift — so **this box is not the machine that seeded that fixture**, even though it is the box `CLAUDE.md` names as the gate of record. (`plate-e9-gamma-film`, the other `floodedPool` case, does byte-match here.) The tolerance fallback is therefore load-bearing locally, and the strict tier should be armed only on a box that byte-matches all five `plate-e9-*` cases. Which machine that is, if any still exists, is not recorded.

**D4 — Tolerance-exit is allowed where no FD Jacobian sits above it; fixed pass counts where one does.** The M1 "fixed two-pass" rule exists because the cycle Newton differentiates through the residual. The E1 outer CHT loop is *not* differentiated through by anything — a data-deterministic tolerance exit (`|Δh|/h < 1e-3 AND |ΔT|max < 0.01 K`, cap 30) is fine and still byte-reproducible. But the per-point wall-flux solve and the flow-split Newton sit *inside* things that get finite-differenced (flow-split residual is FD'd; channel dP feeds the cycle solver in M9's handshake) — those get **fixed iteration counts** (§4). This distinction should be written into ARCHITECTURE as a rule, or workers will cargo-cult the wrong one.

**D5 — Correlation uncertainty = accuracy class metadata + optional bracket band, not warnings.** GW-1986 is ~±21% MAE on its own database; Kandlikar ~±16-19%. Being ±25% off is *normal operation*, not a warning condition. Warnings stay reserved for out-of-validity excursions (`CORRELATION_RANGE`). Every derived quantity carries an `accuracyClass`; the UI shows Rjc as a value with a band computed by two extra outer solves at h×0.75 / h×1.25 (deterministic, opt-out, ~2× cost — acceptable on CPU E1; skipped in preview). Displaying the GW-vs-Kandlikar disagreement (my two anchors differ by 15% at identical inputs) as a secondary readout is the honest move and differentiates us from tools that print 5 significant figures of fiction.

**D6 — Per-solve property tables replace propsCache for the march.** propsCache keys on exact floats (`propsCache.ts:38`) — a march evaluating ~N_ch×N_z×iters unique states gets ~0% hit rate and unbounded CoolProp WASM cost, and `saturationDome()` is uncached. E1 builds one deterministic saturation-line table per solve: 128 log-spaced pressures over `[0.8 \cdot min, 1.2 \cdot max]` expected march range, columns (`T_{sat}, \rho_f, \rho_g, \mu_f, \mu_g, k_f, k_g, cp_f, cp_g, h_f, h_g, \sigma`), monotone-cubic (Fritsch–Carlson) interpolation — `C^1` smooth (Newton-friendly), ~1500 CoolProp calls once, bounded memory, and *identical results regardless of evaluation order* (a raw-cache march would be order-sensitive in failure caching). Out-of-table access clamps + emits `PROPS_TABLE_CLAMP`.

**D7 — Preview self-certification on the user's device.** CI can't test every driver. On first enable of the WebGPU backend (and after driver-version change), run 3 built-in reference cases on both f32-GPU and f64-CPU paths, compare against §5 gates, store a `ParityCertificate`. Badge shows "Preview verified on this device (2026-07-05)" or refuses to enable. Turns the scariest E2 risk (driver zoo) into a feature.

**D8 — Bench validation is milestone M10, gating E1's "done".** E1 without measured-data confrontation is just more correlations. The harness (CSV schema §2, script, agreement metrics §5.6) ships with E1; the *data* needs Thermetery hardware time (Q1 in §8). Shape agreement (`dP \propto \dot{m}^n` exponent match) is weighted above absolute agreement because it factors out geometry/roughness bias and is what the correlation class can actually promise.

---

## 2. TS Contracts (new, validation/observability lane)

These are the fields *my* lane requires; the E1/E2 panelists own the physics payloads — merge point is that their result types must embed these observability/provenance structures.

```ts
// src/engine/types.ts  [F-only contract file] — additions

/** Honest accuracy tier for any reported number. */
export type AccuracyClass =
  | 'exact'            // geometry/mass bookkeeping (e.g., line volume)
  | 'discretization'   // grid-limited only (conduction Rjc at fixed h)
  | 'correlation20'    // boiling h, GW/Kandlikar class (±20–25%)
  | 'correlation30';   // homogeneous two-phase dP class (±30%)

/** Iteration audit for one nested solver level. Every level reports one. */
export interface SolveAudit {
  level: 'outerCHT' | 'flowSplit' | 'channelMarch' | 'wallFlux' | 'cg';
  iterations: number;        // actually used
  cap: number;               // fixed cap (determinism guarantee: cap never adapts)
  residual: number;          // final, level-appropriate norm
  converged: boolean;        // residual < tol at exit (false ⇒ warning emitted)
}

/** Stamped on every plate/CHT result. */
export interface ResultProvenance {
  backend: 'wasm-cpu' | 'webgpu-preview' | 'native-sidecar';
  precision: 'f32' | 'f64';
  deterministic: 'byte' | 'device-stable';   // per D3
  engineVersion: string;                      // solver semver, NOT build timestamp
  audits: SolveAudit[];
}

/** Optional correlation-uncertainty band (two bracket solves at h×0.75 / h×1.25). */
export interface UncertaintyBand { lo: number; hi: number; basis: AccuracyClass; }
```

```ts
// src/engine/validation/parity.ts  (closed side, NEW)

export interface ParityGates {
  dTmaxK: number;          // |T_a − T_b|_max over solid cells
  rjcRelTol: number;       // |Rjc_a/Rjc_b − 1|
  mdotRelTol: number;      // per-channel
  xOutAbsTol: number;      // per-channel exit quality
  flagsMustMatch: boolean; // dryout/Ledinegg flags (with margin escape, §5.4)
}
export const PREVIEW_GATES: ParityGates =
  { dTmaxK: 0.1, rjcRelTol: 0.01, mdotRelTol: 0.01, xOutAbsTol: 0.01, flagsMustMatch: true };
export const SIDECAR_GATES: ParityGates =
  { dTmaxK: 1e-3, rjcRelTol: 5e-4, mdotRelTol: 5e-4, xOutAbsTol: 1e-3, flagsMustMatch: true };

export interface ParityCertificate {
  deviceKey: string;             // adapter vendor/arch/driver hash — no PII
  suiteVersion: string;
  gates: ParityGates;
  cases: { caseId: string; pass: boolean; worst: Record<string, number> }[];
  pass: boolean;
  checkedAt: string;             // ISO date — display only, never in solver path
}
export function checkParity(a: PlateSimResultLike, b: PlateSimResultLike, g: ParityGates): ParityCaseReport;
```

```ts
// src/engine/validation/bench.ts  (closed side, NEW) — bench-data schema

/** Parsed from strict-SI CSV; header comments carry rig metadata. */
export interface BenchMeta {
  rigId: string; fluid: string;
  stlSha256: string;             // binds data to exact geometry
  instrumentUncertainty: { dPRel?: number; TAbsK?: number; mdotRel?: number };
  notes?: string;
}
export interface DpFlowPoint  { testId: string; mdot: number; dP: number; TinK: number; }
export interface RjcPoint     { testId: string; Q: number; TcaseK: number; TcoolantInK: number; mdot: number; sensorLayoutId: string; }
export interface BenchDataset { meta: BenchMeta; dpFlow: DpFlowPoint[]; rjc: RjcPoint[]; }

export interface AgreementReport {
  metric: 'dpFlow' | 'rjc';
  points: { testId: string; measured: number; predicted: number; relErr: number }[];
  maeRel: number;                // mean |relErr|
  biasRel: number;               // signed mean (systematic offset — the interesting number)
  shapeExponent?: { measured: number; predicted: number };  // n in dP ∝ ṁⁿ (log-log LSQ)
  verdict: 'pass' | 'pass-with-bias' | 'fail';
  passBand: number;              // ±0.15 single-phase dP, ±0.25 two-phase Rjc
}
```

```ts
// src/engine/worker/protocol.ts  [F-only] — the backend seam (E2, matches PLAN-v2 §consequence 1)
export type SolverBackend = 'wasm-cpu' | 'webgpu-preview' | 'native-sidecar';
// runPlate request gains: { backend?: SolverBackend }  (absent = 'wasm-cpu', v1-identical)
// new response: { id; kind: 'backendCaps'; backends: { backend: SolverBackend; available: boolean;
//                 precision: 'f32'|'f64'; maxCells: number; certificate?: ParityCertificate }[] }
```

Validation requirement on the E1 contract (for panel merge): per-channel results MUST expose `{ mdot, dPtotal, xIn, xOut, exitSuperheatK, dryout: {flag: boolean, marginK: number}, hMean, audits }` — the continuous `marginK` (not just the flag) is what makes the f32/f64 flag-parity gate non-flaky (§5.4).

---

## 3. Module Layout / File-by-File Change List (my lane)

```
validation/                                 # NEW top-level, closed side, in-repo
  golden/cases/*.json                       # pinned inputs: sample plate variants + 2-3 real STL cases
  golden/expected/wasm-cpu/*.json           # byte-exact expected results per truth backend
  bench/example/                            # example CSVs + rig-meta template (synthetic data)
  README.md                                 # what each gate proves; ledger format
src/engine/validation/parity.ts             # NEW: gates, checkParity, certificate logic
src/engine/validation/bench.ts              # NEW: CSV parse (strict SI), agreement metrics
src/engine/validation/goldens.test.ts       # NEW: byte-identity per truth backend + tolerance cross-backend
scripts/validate-bench.mjs                  # NEW: node CLI → AgreementReport JSON + printable summary
scripts/parity-report.mjs                   # NEW: runs golden suite across available backends
src/engine/types.ts                         # [F] AccuracyClass, SolveAudit, ResultProvenance, UncertaintyBand
src/engine/worker/protocol.ts               # [F] SolverBackend + backendCaps (E2 milestone, not before)
src/engine/plate/index.ts                   # provenance stamping; audits threading (with E1 work)
src/engine/cycle/warnings.ts                # new codes: DRYOUT_RISK, LEDINEGG_RISK, CORRELATION_RANGE,
                                            #   PROPS_TABLE_CLAMP, CHANNEL_STARVED, PREVIEW_UNCERTIFIED,
                                            #   FLOW_SPLIT_MULTIPLICITY
src/ui/platelab/…                           # badge components (accuracy class, preview badge, band display)
docs/validation.md                          # ledger spec, determinism policy (D3/D4), accuracy-class comms
.github/workflows/ci.yml                    # golden-suite job; GPU parity job marked continue-on-error
                                            #   (GPU-less runners) with a required local-runner story (§7 R13)
```

Bundle/OSS notes: everything above is closed-side except badge components, which consume `ResultProvenance`/`AccuracyClass` *types only* — consistent with the OSS boundary. No new eager deps; `validate-bench.mjs` runs under node with the existing WASM engine via a test-adapter import (pattern already exists for `lineLossIntegration.test.ts`).

---

## 4. Algorithms & Numerics (validation-critical pieces)

### 4.1 Per-point wall-flux closure — why Picard diverges and bisection is mandated

Local coupling: `q = h(q, x, G) \cdot (T_w - T_f)`. GW's h has two q-dependencies: Cooper pool term `\propto q^{0.67}` (contraction, slope `\leq 0.67 \cdot S \cdot h_{pool}/h < 1`) **and** the enhancement term `24000 \cdot Bo^{1.16}` with `Bo \propto q` — near boiling-dominated states the combined fixed-point slope is up to `[1.16 \cdot E_{boil} \cdot h_l + 0.67 \cdot S \cdot h_{pool}]/h`, which exceeds 1 exactly where boiling dominates. Plain Picard substitution will oscillate/diverge in the regime we care most about. Mandate:

- Solve `r(q) = q - h(q) \cdot \Delta T = 0` by **safeguarded bisection on ln q**, bracket `[h_l \cdot \Delta T \cdot 10^{-1}, q_{cap}]`, **fixed 40 steps** (resolution `2^{-40}` of the bracket — below f64 noise; no convergence branch → deterministic and smooth-in-inputs for the FD layers above).
- `q_{cap} = \min(10\ \text{MW/m}^2, 0.8 \cdot q_{CHF})` with q_CHF from Zuber flat-plate (or Katto for in-tube, E1 panelist's call). Because `E \cdot h_l` grows like `q^{1.16}`, r(q) can be negative on the whole physical range (thermal-runaway signature) — if `r(q_{cap}) < 0`, clamp to q_cap and emit `DRYOUT_RISK` (critical) with `marginK = 0`. Never iterate past the correlation's validity; never NaN.

### 4.2 Determinism rulebook (binding, per nesting level)

| Level | Exit rule | Why |
|---|---|---|
| wall-flux point solve | fixed 40 bisections | FD-differentiated by flow-split above; smoothness + byte-determinism |
| channel march | fixed N_z steps (grid-derived, spec'd in input) | it's a discretization, not an iteration |
| flow-split Newton | damped Newton, cap 30, tol-exit allowed on `\lVert \Delta P_i - \Delta P_{ref} \rVert_\infty/P < 1e-8`; FD step fixed 1e-6 in ln ṁ; backtracking halving max 8, deterministic schedule | FD'd only by itself; tol-exit is data-deterministic |
| outer CHT | under-relax `\omega = 0.5` fixed on h-field; tol-exit `\max\lvert\Delta T\rvert < 0.01\text{ K} \land \lvert\Delta h\rvert/h < 1e\text{-}3`; cap 30 | nothing differentiates through it (D4) |
| inner CG | existing (tol 1e-6, cap 5000) + **fixed tolerance ladder** by outer index (outer 1–4: 1e-4; `\geq 5`: 1e-6) + warm-start from previous outer field | ~5–10× runtime cut; ladder is indexed by iteration count, never by wall-clock → deterministic |
| all reductions (CPU) | plain forward loops in array-index order; if threads ever added: fixed-tree reduction, thread count from spec not from `navigator.hardwareConcurrency` | byte-identity at any thread count on a given machine and backend (D-N5) |
| GPU reductions (f32 preview) | two-pass fixed-shape: workgroup partial sums to distinct slots → fixed-order second pass; **no float atomics**; Kahan-compensated accumulation in WGSL dot products (delays f32 CG stagnation ~1 decade) | device-stable determinism (D3) |
| forbidden everywhere | `Date.now`, `Math.random`, adaptive caps, `hardwareConcurrency`-dependent tiling in truth paths | product feature |

Audit item: `voxelize.ts` "edge-hit jitter" comment — verify the jitter is a fixed constant epsilon, not random (it must be; add a lint-style test grepping solver dirs for `Math.random|Date.now`).

### 4.3 Bench agreement metric

For dP-vs-flow: pointwise `relErr = \frac{pred - meas}{meas}`; report MAE, signed bias, and the **log-log slope** `n` from LSQ fit of `ln dP` vs `ln ṁ` for both series. Verdict logic: `pass` if `MAE \leq band`; `pass-with-bias` if MAE > band but `\lvert MAE - \lvert bias\rvert \rvert \leq 0.05` **and** `\lvert \Delta n\rvert \leq 0.2` (systematic offset with correct physics shape → candidate for a *documented* per-rig calibration factor, stored with provenance, never silently applied); else `fail`. Bands: ±15% single-phase dP, ±25% two-phase/Rjc (correlation class), tightened only by evidence, never by wish.

---

## 5. Test Plan with Hand-Calculable Anchors

### 5.1 Correlation anchors (frozen-property vectors — derived by hand here; executor encodes verbatim)

**Vector GW-1 (vertical, no Fr correction).** Inputs (all frozen, SI): D=0.005, G=300, x=0.2, q=20 000; `\rho_f = 1295`, `\rho_g = 14.4`, `\mu_f = 2.67\text{e-4}`, `\mu_g = 1.07\text{e-5}`, `k_f = 0.092`, `Pr_f = 3.8`, `h_{fg} = 1.986\text{e5}`, `p_r = 0.072`, M=102.
Asserted intermediates (±0.2%): `Re_l = G(1-x)D/\mu_f =` **4494.4**; `h_l` (Dittus–Boelter) = **603.4** W/m²K; Bo = **3.3568e-4**; `X_{tt}` = **0.50654** (⇒ `1/X_{tt} = 1.9742`); `E = 1 + 24000 \cdot Bo^{1.16} + 1.37 \cdot (1/X_{tt})^{0.86} = 1 + 2.2402 + 2.4590 =` **5.699**; `Re_l^{1.17} = 1.8777e4` ⇒ `S = 1/(1 + 1.15e-6 \cdot E^2 \cdot Re_l^{1.17}) =` **0.58777**; Cooper `h_{pool} = 55 \cdot p_r^{0.12} \cdot (-\log_{10} p_r)^{-0.55} \cdot M^{-0.5} \cdot q^{0.67} = 55 \cdot 0.72925 \cdot 0.92927 \cdot 0.099015 \cdot 761.5 =` **2810.4** W/m²K.
Final (±0.5%): **`h_{tp} = E \cdot h_l + S \cdot h_{pool} = 3438.6 + 1651.9 = 5090` W/m²K.**

**Vector GW-2 (horizontal, low Fr).** Same properties, G=50 ⇒ `Fr_{lo} = G^2/(\rho_f^2 \cdot g \cdot D) =` **0.0304** < 0.05 ⇒ correction factors asserted: `E_2 = Fr^{0.1-2Fr} =` **0.8720**, `S_2 = Fr^{0.5} =` **0.17436** (executor computes full chain with the F-reviewed reference script; these two factors are the hand anchors).

**Vector K-1 (Kandlikar 1990, near regime boundary — asserts BOTH branches).** Same inputs as GW-1, h_l passed in as 603.4, `F_{fl} = 1.63`, vertical (no Fr multiplier). `Co = ((1-x)/x)^{0.8} \cdot (\rho_g/\rho_f)^{0.5} = 3.03143 \cdot 0.10545 =` **0.31967**. Convective branch: `1.1360 \cdot Co^{-0.9} + 667.2 \cdot Bo^{0.7} \cdot F_{fl} = 3.1708 + 4.0234 =` **7.194**. Nucleate branch: `0.6683 \cdot Co^{-0.2} + 1058.0 \cdot Bo^{0.7} \cdot F_{fl} = 0.8395 + 6.3799 =` **7.219**. h/h_l = max = **7.219** ⇒ **`h_{tp} = 4356` W/m²K**. Test asserts each branch ±0.3% *and* the max-pick — vector deliberately sits 0.4% from the branch switch to prove branch handling; a fragile `max` test alone would be flaky.

**Vector K-2 (clearly convective).** x=0.5, h_l frozen = 450, else as K-1: Co = **0.10545**; convective = 8.6025 + 4.0234 = **12.626**; nucleate = 1.0480 + 6.3799 = **7.428**; **`h_{tp} = 12.626 \cdot 450 = 5682` W/m²K.**

**Cross-correlation honesty check:** GW-1 vs K-1 at identical inputs differ by ~15% (5090 vs 4356) — asserted as a *documentation test* (`expect(ratio).toBeGreaterThan(1.10)`) so nobody "fixes" the disagreement; it IS the accuracy class, and it's what the UI band displays.

**Single-phase anchor (Gnielinski):** Re=1e4, Pr=3.8: `f = (0.79 \cdot \ln Re - 1.64)^{-2} =` **0.031480**; `Nu = \frac{(f/8)(Re-1000)Pr}{1 + 12.7 \cdot (f/8)^{0.5} \cdot (Pr^{2/3}-1)} = 134.58/2.1434 =` **62.79** (±0.3%). Churchill/Darcy anchors already exist in `lineLoss.test.ts`.

### 5.2 Solver invariants (E1)

- **Per-channel energy exact-by-construction:** `\sum_j q_j \cdot P_j \cdot \Delta z_j = \dot{m}_i (h_{out} - h_{in})` to 1e-12 rel (conservative update — this is a coding-error tripwire, not physics).
- **Coupling closure:** `\sum_{channels} Q_{wall}` vs `\sum` Robin-face flux from the conduction side < 0.5% (interpolation operator quality); global `Q_{in} = \sum \dot{m}\Delta h + Q_{ambient}` < 1% at outer convergence.
- **Symmetry:** 5 identical channels, symmetric load ⇒ `\dot{m}_i` pairwise within 1e-12 rel; result equals single-channel solve at ṁ/5 (channel-count invariance).
- **Limits:** zero load ⇒ T ≡ Tcoolant exactly and x ≡ x_in; zero-quality subcooled march with small Q matches analytic single-duct `T_{out} = T_{in} + Q/(\dot{m} c_p)` ±0.5% and hits the *same code path* as the standalone Gnielinski function (assert function identity, not just value).
- **Grid refinement:** sample plate at dx = 1.0/0.5/0.25 mm: assert `\lvert Rjc(0.5) - Rjc(0.25)\rvert < \lvert Rjc(1.0) - Rjc(0.5)\rvert` (contraction, ~O(dx) — the Robin BC has no half-cell correction, documented) and Richardson-extrapolated Rjc stored in the ledger as the discretization reference.
- **E0 compatibility:** E1 with a single straight channel and h *pinned* (correlations bypassed via test hook) reproduces E0 result byte-identically.
- **Property table:** interp vs direct CoolProp at 50 off-grid pressures mid-range < 0.1%; clamp warning fires at range edge; table build is input-deterministic (byte-identical serialization test).

### 5.3 Determinism tests

- Byte-identical `JSON.stringify` on repeated E1 solves (extends existing cycle test pattern), including audits.
- Order-shuffle test: permute channel input order ⇒ identical per-channel results after id-sort (no order-dependent accumulation).
- Grep-guard test: no `Math.random|Date.now|hardwareConcurrency` under `src/engine/{plate,cht,cycle}`.

### 5.4 f32 preview acceptance (gates in §2 `PREVIEW_GATES`)

`\lvert \Delta T\rvert_{max} \leq 0.1\text{ K}`, Rjc ±1%, `\dot{m}_i` ±1%, x_out ±0.01 on the golden suite. Dryout flags: must match **unless** `|marginK| < 0.5` on the f64 side, in which case the preview must display "marginal" rather than a firm flag — this is why `marginK` is contract-mandatory. UI: permanent amber badge "PREVIEW — f32, not for engineering use"; certificate line per D7; the Run-for-record button always routes to a truth backend.

### 5.5 Sidecar golden parity (gates in §2 `SIDECAR_GATES`)

`\lvert \Delta T\rvert_{max} \leq 1\text{e-}3\text{ K}`, Rjc ±0.05%, `\dot{m}_i` ±0.05%, x_out ±0.001, identical warning-code sets (order-normalized), iteration counts within ±15% (sanity report, not a gate). Honest about FMA/libm: both backends are byte-deterministic *individually*; cross-backend is tolerance-only. Golden expected files stored per truth backend.

### 5.6 Bench-data protocol (M10)

CSV, strict-SI column names with unit suffixes (`mdot_kg_per_s, dP_Pa, T_in_K, Q_W, T_case_K`), `#`-prefixed metadata header (`# rig_id:`, `# fluid:`, `# stl_sha256:`, `# dP_uncertainty_rel:`). `scripts/validate-bench.mjs` → `AgreementReport` per §4.3. First campaign (needs user hardware, Q1): (a) single-phase water dP-vs-flow on one real cold plate, ≥8 points spanning 3× flow range — validates geometry pipeline + friction model in isolation from boiling; (b) Rjc at 3+ loads, known coolant T, sensor map documented — validates the conduction+h stack. Deliberately sequenced single-phase-first so a boiling-correlation miss can't be confused with a geometry/topology miss.

---

## 6. Milestones & Delegation (continuing from M5; tiers [S]/[O]/[F])

Binding rules honored: contract files, thermo-critical numerics, solver internals, cross-module design = [F]; well-specified pure modules with up-front acceptance tests = [O]; UI/scaffolding/config/docs = [S]. ⚠ = high stuck-risk (mentor fallback likely) with its acceptance test noted.

**M6 — Channel topology + E1 contracts (3–4 d).** Sequential (both O-tasks touch voxelize.ts).
- M6.1 [F] types.ts/protocol/appStore rev: channel+port spec in PlateSimInput, per-channel results + ResultProvenance/SolveAudit/AccuracyClass in PlateSimResult — *contract files are F-only*.
- M6.2 [O] Void-component label retention in voxelize.ts (return labels + per-component face lists) — *mechanical refactor with crisp acceptance: sample plate → exactly 5 components with known per-component face counts*.
- M6.3 ⚠ [O] Port declaration + virtual sealing (open-port voids reclassified internal) — *well-specified but real-STL edge cases bite*. Acceptance: open-cap sample variant classifies 5 internal channels; wetted area = closed-cap value − port disk area ± one voxel ring; port missing ⇒ `PLATE_NOT_WETTED` unchanged.
- M6.4 [F] Channel-reduction operator spec + straight-channel reference impl (voxel faces ↔ segment index; per-slice A, P, Dh) — *this operator IS the moat's coupling seam; cross-module numerics*.

**M7 — Correlations + single-channel march (4–5 d).** M7.1 ∥ M7.2 ∥ M7.4 (disjoint files) after M6.1.
- M7.1 [O] `boiling.ts` pure module: GW-1986 + Kandlikar + Cooper + Gnielinski/DB + branch-smoothing policy, tests = §5.1 vectors verbatim — *pure module, anchors handed up front; F reviews constants (lineLoss precedent)*.
- M7.2 [O] `tables.ts` property tables + Fritsch–Carlson interp, tests §5.2 — *pure, well-specified*.
- M7.3 [F] Wall-flux bisection closure (§4.1) + CHF cap policy — *thermo-critical numerics; divergence trap identified*.
- M7.4 [S] New warning codes + messages — *string plumbing in existing pattern*.
- M7.5 [F] Single-channel two-phase march (discretization, upwind updates, dP integration) — *solver internals*.

**M8 — Flow split + outer CHT (4–6 d).** Mostly [F]; M8.3 parallel.
- M8.1 ⚠ [F] Parallel-channel flow-split Newton: N−1 unknowns in ln ṁ, mass closure by construction, continuation from uniform split, Ledinegg slope detection + `LEDINEGG_RISK` — *hardest E1 numerics; F does it, so "stuck" = panel review rather than mentor*. Self-acceptance: symmetry invariant §5.2; a contrived 2-channel Ledinegg case converges to the uniform-reachable branch and flags multiplicity.
- M8.2 [F] Outer CHT loop (`\omega = 0.5`, tolerance ladder, warm-start CG, audits) — *cross-module orchestration*.
- M8.3 [O] Invariant test-suite implementation from §5.2/§5.3 spec — *tests-to-spec with numbers provided*.

**M9 — E1 UI + uncertainty comms (2–3 d).** Fully ∥ with M10 (disjoint trees).
- M9.1 [S] Per-channel results panel (types-only imports; OSS boundary) — *UI table*.
- M9.2 [S] Accuracy-class badges + band display + docs page — *UI + docs*.
- M9.3 [O] 3D channel overlay (quality/h coloring along channels in PlateLab raw three) — *imperative three.js, needs care but isolated*.
- M9.4 [F] Cycle↔plate handshake (channel dP → suction line state; effectiveTcoolant path; compile.ts) — *contract files + thermo coupling*.

**M10 — Bench validation harness (2–3 d code; data-gated).**
- M10.1 [F] CSV schema + agreement-metric spec (`bench.ts` types, §4.3 verdict logic) — *defines what "validated" means publicly; cross-cutting*.
- M10.2 [O] Parser + metrics + `validate-bench.mjs` + synthetic-data tests (perfect data → MAE 0; +20% bias injected → 'pass-with-bias'; shape-broken → 'fail') — *pure with crisp tests*.
- M10.3 [S] Rig-metadata template, example CSVs, user-facing how-to doc — *docs*.

**M11 — Backend seam + WebGPU f32 preview (5–7 d).** M11.3 ∥ M11.4 after M11.2.
- M11.1 [F] protocol.ts SolverBackend + backendCaps + certificate flow — *contract file*.
- M11.2 [F] WGSL CG numerics spec: kernel set, fixed-shape reductions, Kahan accumulation, stagnation rule (fixed cap + best-residual watchdog over 50-iter window — data-deterministic) — *GPU numerics core*.
- M11.3 ⚠ [O] WGSL kernels to spec. Acceptance: matvec on 8×8×8 pattern vs CPU f32 reference ≤1e-6 rel; dot-product vs Kahan-CPU ≤ 4 ulp; **same dispatch twice → byte-identical readback** (determinism proof); 600k-cell solve under 16 ms/iter on RDNA2-class.
- M11.4 [O] WebGPU backend module: limits negotiation, tiered grid sizing (buffer bytes ≤ 0.5·granted), CPU fallback — *renderer.ts factory pattern exists as template*.
- M11.5 [S] Preview badge + backend picker + settings UI.
- M11.6 ⚠ [O] Parity harness + D7 self-certification + CI wiring (GPU job non-blocking on GPU-less runners; documented local-runner requirement). Acceptance: gates §5.4 on golden suite; certificate persists and invalidates on driver change.

**M12 — Desktop shell (3–4 d).** ∥ with M13 start (disjoint trees).
- M12.1 [F] Shell decision memo + IPC/security architecture (recommendation: Electron for pinned Chromium — WebGPU drift is a validation risk under WebView2; Q3) — *cross-module design*.
- M12.2 [S] Electron scaffold, packaging, window/menu, `powerPreference` flags — *config-heavy scaffolding*.
- M12.3 [O] Filesystem integration (STL/STEP open/save, design files) through shell IPC — *moderate integration*.

**M13 — Native f64 sidecar (7–10 d).** Longest pole; start spike early.
- M13.0 ⚠ [O] **Week-1 de-risk spike:** minimal Vulkan compute f64 (`shaderFloat64` feature) saxpy+dot on the RX 6800M under Windows; measure bandwidth; HIP SDK gfx1031 probe as secondary. Acceptance: f64 dot of 1M elements matches CPU ≤1e-12 rel; sustained ≥200 GB/s streaming. *This spike gates the whole lane; classic stuck-risk (driver/toolchain), mentor likely.*
- M13.1 [F] Sidecar IPC binding: worker protocol over stdio/WebSocket, handshake, version stamps, lifecycle/crash-replace (mirrors client.ts dead-worker logic) — *protocol contract*.
- M13.2 ⚠ [F] Vulkan f64 CG kernels + fixed-order reductions — *hardest task in the program; F-owned*. Self-acceptance: SIDECAR_GATES on golden suite; byte-identical across runs on same machine; 500k-cell CG iter ≤ 2 ms.
- M13.3 [O] Native CPU f64 fallback backend (threads, fixed-tree reductions). Acceptance: byte-identical 1-thread vs 8-thread; SIDECAR_GATES vs WASM.
- M13.4 [O] Golden-parity harness across all truth backends + ledger output.
- M13.5 [S] Packaging/signing/installer + sidecar mount in shell.

**M14 — E2 CHT integration + distributed lines (+ transient stretch) (6–8 d).**
- M14.1 [F] Distributed suction/discharge segment model + **charge source-of-truth switch** (`'lumped' | 'segmented'` union; §7 R9) — *thermo-critical + contract*.
- M14.2 [F] Full CHT orchestration across backends; transient time-stepping design (stretch, explicitly droppable) — *cross-module*.
- M14.3 [O] Transient kernels to spec (stretch).
- M14.4 [S] Transient/segment results UI (timeline scrubber, per-segment readouts).

**Parallel-fleet safety (file-conflict analysis):** F lands contract revs as task 1 of each milestone; then: M7.1∥M7.2∥M7.4 (boiling.ts/tables.ts/warnings.ts disjoint); M9∥M10 fully (ui/ vs validation/); M11.3∥M11.4∥M11.5; M12∥M13.0-13.2 (shell tree vs sidecar tree). **Never parallel:** anything touching voxelize.ts (M6.2→M6.3 sequential); contract files (F serializes); plate/index.ts (M8.2 owns it for the milestone). Highest stuck-risk queue for mentor budgeting: M13.0/M13.2 > M8.1 > M11.3 > M6.3 > M11.6.

---

## 7. Risk Register

| # | Risk | L×I | Mitigation |
|---|---|---|---|
| R1 | **Ledinegg multiplicity / non-monotonic dP(ṁ)** — flow-split has multiple solutions; solver silently picks one | M×H | Continuation from uniform split (deterministic branch choice, documented as "the branch reachable from uniform"); slope-sign scan along each channel's dP(ṁ) at solution → `LEDINEGG_RISK` critical when negative-slope region overlaps operating point; never claim uniqueness; test with contrived 2-channel case (M8.1) |
| R2 | **Channel-topology extraction on real STLs** — open ports flood-fill to VOID_OUTSIDE ⇒ zero internal channels (sample only works because caps are closed); thin walls alias at voxel size | H×H | Explicit port declaration + virtual sealing (M6.3); labels retained per-component so failures are inspectable; "manifold mode" fallback (treat whole void component as one channel via per-slice A/P); acceptance corpus of real Thermetery STLs (Q1); voxel-resolution warning when wall < 2·dx |
| R3 | **q″↔h fixed-point divergence** — Picard slope >1 in boiling-dominated regime (Bo^1.16 term) | H×M | Mandated safeguarded bisection, fixed 40 steps, CHF-capped bracket (§4.1); runaway (`r(q_cap)<0`) ⇒ clamp + `DRYOUT_RISK`, never NaN, never spin |
| R4 | **Open-port voids misclassified** (UX flavor of R2: user loads plate, gets PLATE_NOT_WETTED, churns) | H×M | PlateLab port-marking UI with auto-suggest (small exterior openings); error message names the fix; open-cap sample fixture in tests |
| R5 | **WebGPU adapter-limit denial** (1 GiB request refused; 256 MB defaults) | M×M | Capability negotiation in backendCaps; tier preview grid to ≤0.5·granted bytes; badge "reduced preview resolution"; CPU fallback always solvable — preview is never load-bearing |
| R6 | **gfx1031 Windows HIP SDK uncertainty** (RX 6800M not a first-class HIP target) | H×M | Vulkan compute f64 (`shaderFloat64` — exposed by AMD RDNA2 Windows drivers) as *primary* sidecar path; HIP demoted to optimization lane; native CPU f64 threaded backend as guaranteed sidecar floor (still ~3-5× WASM); M13.0 spike on the actual machine before committing the lane |
| R7 | **f32 CG stagnation** (~1e-6 rel residual floor; worse with high aspect-ratio voxels) | M×M | Kahan-compensated WGSL reductions; Jacobi (exists); stagnation watchdog (fixed 50-iter best-residual window, data-deterministic); acceptance gates vs f64 define "good enough" — preview never claims more |
| R8 | **Electron-vs-WebView2 WebGPU drift** (shell renders/computes differently than dev browser) | M×M | Choose Electron (pinned Chromium = one WebGPU implementation to certify); D7 self-certification runs *in the shipped shell*, not just dev; goldens tolerance-gated, never byte-gated, across render/compute surfaces |
| R9 | **Charge double-count with segmented lines** (E2 distributed segments + M1 lumped LineSpec both feeding charge.ts) | M×H | Discriminated `'lumped' \| 'segmented'` inventory model (M14.1); compile guarantees exactly one per segment role; continuity test: uniform segmented ≈ lumped within a few %, and assert *never both* ChargeItems for one role |
| R10 | **propsCache blowup / dome-edge excursions at low Te** (exact-float keys → 0% hit rate; x→1 near EOS floor fails calls) | H×M | Per-solve property tables (D6): bounded memory, deterministic, C¹; range clamp + `PROPS_TABLE_CLAMP`; march never calls CoolProp point-wise; saturationDome() never used in march |
| R11 | **Correlation branch discontinuities vs Newton** (Kandlikar max(), GW Fr branch → C⁰ kinks in flow-split residual) | M×M | Fixed-β softmax blend across branch boundary (documented model choice, in boiling.ts spec) OR damped Newton + bisection fallback; K-1 anchor deliberately straddles the boundary; flow-split convergence test across it |
| R12 | **E1 runtime blowup** (30 outer × CG(600k) × N_ch marches on CPU) | M×M | Warm-start CG + fixed tolerance ladder (§4.2, ~5–10×); budget test in CI: sample plate @0.5 mm E1 solve < 60 s on CI runner; progress protocol already exists |
| R13 | **GPU CI blindness** (no GPU on hosted runners → parity gates untested at merge time) | H×M | Split gates: CPU-testable (goldens, WGSL-via-reference-interpreter where feasible) blocking; GPU parity job on self-hosted/local runner documented as release-blocking not merge-blocking; D7 device certification as last line |
| R14 | **Coupling instability at extreme h** (microchannel h ~`10^5` W/m²K, partitioned CHT oscillates) | M×M | Robin-form exchange (pass h,Tf; never Dirichlet wall T) + fixed `\omega = 0.5` under-relax on h-field; extreme-h invariant case in golden suite; cap + `NO_CONVERGENCE` path already exists |
| R15 | **OSS-boundary leak** in new UI (per-channel panel importing solver internals) | L×H | Types-only imports enforced by review checklist + a lint rule (no `src/engine/**` imports except `types.ts` under `src/ui/builder|results`); badges consume ResultProvenance only |

---

## 8. Open Questions (user-level, max 3)

1. **Bench-data availability:** Which real cold plate(s) can Thermetery measure first, and with what instrumentation uncertainty? Concretely needed for M10: one STL + single-phase water dP-vs-flow (≥8 points over ~3× flow span) + Rjc at ≥3 loads with a sensor-placement sketch. This gates the agreement bands and the R2 acceptance corpus.
2. **Preview determinism policy (D3):** Confirm the product promise "byte-identical per truth backend; f32 preview is device-stable only, never persisted, always badged." This is a marketing/credibility stance, not just engineering — it should be stated in user-facing docs in exactly one sentence.
3. **Shell + platform scope:** Approve Electron-over-Tauri (pinned Chromium chosen specifically so the *certified* WebGPU surface doesn't drift under us), and confirm v3 ships Windows-only initially (sidecar packaging/signing effort roughly doubles per extra OS).

> Note (2026-07-05): Q3's shell premise is superseded — see `docs/PLAN-E1-native.md` (native
> C++/Vulkan/ImGui application, no Electron/Tauri shell). Q1 and Q2 stand as originally posed.

---

### Critical Files for Implementation
- C:\Users\Administrator\cryobench\src\engine\types.ts
- C:\Users\Administrator\cryobench\src\engine\worker\protocol.ts
- C:\Users\Administrator\cryobench\src\engine\plate\voxelize.ts
- C:\Users\Administrator\cryobench\src\engine\plate\index.ts
- C:\Users\Administrator\cryobench\src\engine\cycle\propsCache.ts
