> **Provenance.** Authored 2026-07-05 by the E2-kickoff planning panel (seat 1 of 3: Track A/B
> close-out), verified against as-built code at HEAD `04efbc5`. Status: **adopted** with
> `docs/PLAN-E2-kickoff.md`; reconciliations (golden encoding = plain JSON arrays, directory
> naming, design v4) recorded there. This is the executor brief for M10.1–M10.4 and M11.1–M11.4.

---

# Implementation design — M10 (validation ledger + bench harness) and M11 (distributed line segments)

## 0. Drift: adopted plan text vs as-built code

| # | Adopted text | As-built reality | Resolution |
|---|---|---|---|
| D-1 | `backend: 'native-sidecar'`, `SIDECAR_GATES` (validation-tiering §2) | `types.ts` — `backend: 'wasm-cpu' \| 'webgpu-preview' \| 'native'` | Discriminator is `'native'`; gates named `NATIVE_GATES` |
| D-2 | tiering §6 milestone numbers | PLAN-E1-native numbering governs | Provenance note added (Amendment 2) |
| D-3 | tiering §4.2 flow-split row ("cap 30, FD 1e-6 ln ṁ, backtracking 8") | flowSplit.ts: DAMPING 0.7, FD_REL_STEP 1e-3, CLAMP_FRAC 0.5, cap 12 | Marked superseded (Amendment 2) |
| D-4 | M8.5 listed a grep-guard test | Not implemented | Folded into M10.1 (`determinismGuard.test.ts`) |
| D-5 | "routeSync per-leg emission" | LineSpec derivation lives in `writeback.ts::deriveLineSpec` fed by `routeMath.ts::buildRoute`; routeSync only orchestrates | Reworded: "routeMath legs + writeback per-leg segment emission (routeSync unchanged)" |
| D-6 | `scripts/parity-report.mjs` "runs golden suite across backends" | Only one truth backend exists this phase | Deferred to native phase; `generate-goldens.mjs --check` covers it |
| D-7 | "E0 pinned snapshot" as ledger seed | invariants.test.ts re-solves in-memory; nothing pinned to committed files | M10.1 supersedes: goldens are committed fixtures; re-solve tests stay as smoke |
| D-8 | Cycle results carry an engine version | SystemResult has no version stamp | Add `CYCLE_ENGINE_VERSION` const in `cycle/constants.ts`; recorded in fixture metadata only (no result-shape change) |
| D-9 | tiering §2 `UncertaintyBand` in types.ts | Not present | Not needed for M10/M11; belongs to the bracket-band UI milestone |

## 1. M10 — Validation ledger + bench harness

### 1.1 Directory layout

```
validation/                                   # top-level, committed
  README.md                                   # ledger spec, regen procedure
  golden/
    cases/                                    # inputs + gate metadata (hand-authored)
      cycle-single-r134a-txv-noline.json
      cycle-single-r290-captube-lines.json    # 4 lumped lines + volumes → lineDrops/P1/P2/charge
      cycle-cascade-r404a-r23-lines.json
      plate-e0-sample-200w.json
      plate-e1-sample-synthetic.json          # embeds the 16-pt constant SatTable from invariants.test.ts
      plate-e1-sample-r134a.json              # table rebuilt from props (input-deterministic)
      cycle-single-r134a-seg8-suction.json    # added by M11.4, AFTER M10.1+M11.2 land
    expected/
      wasm-cpu/<caseId>.json                  # canonical results, one per truth backend
    modules/<module>/                         # M10.4: per-module E1 port-parity fixtures
  bench/
    example/
      dpflow-example.csv                      # synthetic, 8 pts, 3.2× span
      dpflow-predicted-example.csv
      rjc-example.csv                         # 3 loads
      rjc-predicted-example.csv
      rig-metadata-template.csv               # header block only, all keys documented
```

`.gitattributes` (new): `validation/golden/expected/** -diff linguist-generated=true`.

### 1.2 Golden fixture JSON schema (dual-consumer: vitest byte-gate + native ctest tolerance-gate)

**Case file** (`validation/golden/cases/<caseId>.json`):

```json
{
  "schema": "cryobench-golden-case-v1",
  "caseId": "plate-e1-sample-r134a",
  "kind": "plate",                      // "plate" | "cycle"
  "units": "SI: Pa, K, J/kg, kg/s, W, m, W/(m2K)",
  "engine": { "cycle": "cycle-2.2.0", "e1": "e1-0.1.0" },   // consts at authoring time
  "toleranceGates": {                   // cross-backend gates (native ctest); TS side is byte
    "plate":  { "dTmaxK": 1e-3, "rjcRelTol": 5e-4, "mdotRelTol": 5e-4,
                "xOutAbsTol": 1e-3, "flagsMustMatch": true, "marginEscapeK": 0.5 },
    "cycle":  { "TAbsK": 1e-3, "pRelTol": 5e-4, "hRelTol": 5e-4,
                "mdotRelTol": 5e-4, "qRelTol": 5e-4, "warningSetsIdentical": true }
  },
  "input": { ... }
}
```

- **cycle** input = a `SystemSpec` verbatim (plain JSON already).
- **plate** input = `PlateSimInput` with `mesh` replaced by a generator reference
  `{ "generator": "samplePlate" }` (native N4.1 ports `generateSamplePlate`; triangle soup is
  never embedded), `channels` verbatim, plus for the synthetic case `"satTable": { ...all
  columns as number arrays... }` embedded; for real-fluid cases `"satTableBuild": { "fluid":
  "R134a", "pLo": ..., "pHi": ... }` — the worker-side `RANGE_LO_FACTOR/HI_FACTOR` policy from
  `channelsPrep.ts` written out explicitly so native reproduces the build inputs.

**Expected file** (`validation/golden/expected/wasm-cpu/<caseId>.json`):

```json
{
  "schema": "cryobench-golden-expected-v1",
  "caseId": "plate-e1-sample-r134a",
  "backend": "wasm-cpu",
  "engine": { "cycle": "cycle-2.2.0", "e1": "e1-0.1.0" },
  "nodeMajor": 22,                      // V8 Math-fn provenance; risk R-1
  "warningCodes": ["..."],              // sorted unique codes (order-normalized convenience copy)
  "result": { ...canonicalized result... }
}
```

**Canonicalization rules** (implemented once in `src/engine/validation/goldens.ts`, used by the
Node generator AND the vitest side):
- Typed arrays → plain number arrays (`Array.from`); schema documents which fields are f32 vs
  f64 so native re-tightens types. NO base64 (reconciled decision — shortest-round-trip JSON is
  exact for f64 in both V8 and nlohmann/strtod, and the TS byte-gate needs stable text).
- Object keys sorted lexicographically, recursively.
- Numbers via `JSON.stringify` default (shortest round-trip; exact for f32 and f64 values).
- `undefined`-valued keys dropped; no timestamps, no absolute paths, LF, trailing newline,
  2-space indent for cases / no indent for expected (size).

### 1.3 `scripts/generate-goldens.mjs` + regeneration workflow

**TS loading from .mjs:** engine sources are extensionless-import TS, so plain `node` cannot
load them. Use Vite programmatically — `scripts/lib/loadEngine.mjs` exports `loadModule(id)`
built on `createServer()` + `createServerModuleRunner` (Vite ≥6 Environment API, present in
Vite 8); fallback `server.ssrLoadModule` if the runner API differs under rolldown-vite;
last-resort fallback = `tsx` devDependency (MIT, [F]-approved install). ⚠ M10.1's stuck-risk;
the helper's acceptance test is "`node scripts/generate-goldens.mjs --check` exits 0 on a
clean tree".

**CLI contract:**
- `--check` (default): re-solve every case, canonicalize, byte-compare against
  `expected/wasm-cpu/`. Exit 0 clean; exit 1 with a per-case diff summary (first differing
  JSON path + both values).
- `--write`: refuses unless (a) an expected file is missing, or (b) the engine version consts
  (`CYCLE_ENGINE_VERSION`, `E1_ENGINE_VERSION`) differ from the fixture's `engine` block,
  printing: *"Goldens are pinned to cycle-2.2.0/e1-0.1.0 and the engine constants still match.
  If you intentionally changed numerics, bump the engine version const in the same commit,
  then rerun with --write. To overwrite anyway (NOT for numeric changes): --force."*
- `--force`: writes regardless (fixture bootstrap, formatting migration).
- Determinism: running `--write` twice produces byte-identical files.

**Failure UX in `goldens.test.ts`** (mirrors the script): on byte mismatch the assertion
message distinguishes: fixture `engine` ≠ current consts → *"Engine version bumped without
regenerating goldens — run 'npm run goldens:gen' and commit the reviewed fixture diff."*;
fixture `engine` == current consts → *"Numeric drift at <caseId> without an engine-version
bump — either revert the change or bump CYCLE_ENGINE_VERSION/E1_ENGINE_VERSION and regenerate
(docs/validation.md §Regeneration)."*

### 1.4 `src/engine/validation/parity.ts`

```ts
export interface PlateParityGates { dTmaxK; rjcRelTol; mdotRelTol; xOutAbsTol; flagsMustMatch; marginEscapeK }
export const NATIVE_GATES: PlateParityGates =
  { dTmaxK: 1e-3, rjcRelTol: 5e-4, mdotRelTol: 5e-4, xOutAbsTol: 1e-3, flagsMustMatch: true, marginEscapeK: 0.5 };
export const PREVIEW_GATES: PlateParityGates =
  { dTmaxK: 0.1, rjcRelTol: 0.01, mdotRelTol: 0.01, xOutAbsTol: 0.01, flagsMustMatch: true, marginEscapeK: 0.5 };
export interface CycleParityGates { TAbsK; pRelTol; hRelTol; mdotRelTol; qRelTol; warningSetsIdentical }
export const CYCLE_NATIVE_GATES: CycleParityGates =
  { TAbsK: 1e-3, pRelTol: 5e-4, hRelTol: 5e-4, mdotRelTol: 5e-4, qRelTol: 5e-4, warningSetsIdentical: true };
export function checkPlateParity(a, b, g): ParityCaseReport;   // worst-offender per gate + pass
export function checkCycleParity(a, b, g): ParityCaseReport;
export function normalizeWarningCodes(w: SimWarning[]): string[]; // sorted unique codes
```

`checkPlateParity` iterates solid cells for `\lvert \Delta T \rvert_\infty` (skips NaN voids), per-channel mdot/x_out by
channel id, dryout flags with the `|marginK| < marginEscapeK` escape (`dryoutMarginK` is
contract-mandatory). Consumed today only by tests; it is the module the native harness
re-implements against the same fixtures — its unit tests feed perturbed copies and assert each
gate trips at exactly the documented threshold.

### 1.5 `goldens.test.ts` + determinism guard

- Per case: load case JSON (`fs` + `JSON.parse`; test file sits in `src/engine/validation/` so
  the vitest include is satisfied), materialize input (sample-plate generator, synthetic
  table, or `buildSatTable` via the same test-only PropsAPI adapter pattern as
  `evapDP.test.ts`), solve (`solveSystem` / `runPlateSim`), canonicalize,
  `expect(actualString).toBe(fixtureString)` with the §1.3 failure UX.
- Double-solve byte-repeat per case.
- `determinismGuard.test.ts`: reads every non-test file under `src/engine/{cycle,plate,worker}`
  and asserts no `Math.random|Date.now|navigator.hardwareConcurrency` outside comments
  (strip `//` and `/* */` first).

### 1.6 M10.2 — bench CSV schema, metrics, script

**`src/engine/validation/bench.ts`** (pure; parsing + math only, no engine, no CoolProp).

CSV grammar: UTF-8, `#`-prefixed `key: value` metadata header lines, then one header row,
comma-separated, CRLF tolerated, strict-SI column names with unit suffixes. Unknown columns →
hard parse error.

```
# schema: cryobench-bench-dpflow-v1
# rig_id: THM-RIG-01
# fluid: Water
# stl_sha256: <64 hex, binds data to geometry>
# dp_uncertainty_rel: 0.02
# t_uncertainty_K: 0.2
# mdot_uncertainty_rel: 0.01
# notes: free text (optional)
test_id,mdot_kg_per_s,dP_Pa,T_in_K
P01,0.0100,4120,298.2
```

```
# schema: cryobench-bench-rjc-v1
... same meta keys ...
test_id,Q_W,T_case_K,T_coolant_in_K,mdot_kg_per_s,sensor_layout_id
R01,100,312.4,295.1,0.0200,SL-A
```

Predicted CSV: `# schema: cryobench-bench-predicted-v1`, `# source: <free text>`, columns
`test_id,predicted_dP_Pa` or `test_id,predicted_Rjc_K_per_W`. Rjc measured is derived:
`(T_case_K − T_coolant_in_K)/Q_W`.

Exports: `parseDpFlowCsv`, `parseRjcCsv`, `parsePredictedCsv`,
`computeAgreement(kind, measured, predicted): AgreementReport`:

```ts
AgreementReport { metric:'dpFlow'|'rjc'; points:{testId;measured;predicted;relErr}[];
  maeRel; biasRel; shapeExponent?:{measured;predicted};       // dpFlow only, log-log LSQ
  adequate: boolean; adequacyReason?: string;                 // dpFlow: ≥8 pts AND span ≥3×
  verdict:'pass'|'pass-with-bias'|'fail'; passBand:number }   // 0.15 dpFlow, 0.25 rjc
```

Verdict logic (tiering §4.3 verbatim): `pass` iff `maeRel \leq band`; else `pass-with-bias` iff
`\lvert maeRel - \lvert biasRel \rvert \rvert \leq 0.05` AND (dpFlow only) `\lvert \Delta n \rvert \leq 0.2`; else `fail`. Join on `test_id`;
missing/extra ids → parse error. All reductions in array-index order.

**`scripts/validate-bench.mjs`**:
- `compare --kind dpflow|rjc --measured <csv> --predicted <csv> [--json <out>]` → point table
  + MAE/bias/shape + verdict; exit 0 (pass/pass-with-bias), 1 (fail), 2 (parse/adequacy error).
- `predict --case <json> --measured <csv> [--out <predicted.csv>]` — **droppable stretch**
  (decision D-a): runs `runPlateSim` per point to emit the predicted CSV. Compare mode is the
  M10 gate; predict is not.

**Synthetic self-tests** (`bench.test.ts`, exact constructions handed to the executor):
measured `dP = 2.9e6 \cdot mdot^{1.78}` at 8 log-spaced points `mdot \in [0.010, 0.032]` (3.2× span):
1. predicted ≡ measured → `maeRel < 1e-12`, shape n both `1.78 ± 1e-9`, verdict `pass`.
2. predicted = 1.20 × measured → `maeRel = 0.20 ± 1e-12`, `biasRel = +0.20`, `\Delta n = 0` →
   `pass-with-bias`.
3. predicted = `c \cdot mdot^{0.90}`, c matched at the geometric-mid mdot → `\lvert \Delta n \rvert \approx 0.88 > 0.2` and
   scatter `\lvert maeRel - \lvert biasRel \rvert \rvert > 0.05` → `fail`.
4. rjc: 3 loads, flat Rjc 0.048: perfect → `pass`; ×1.30 → `pass-with-bias` (band 0.25, zero
   scatter); alternating ±30% → `fail`.
5. Parser: meta round-trip, unknown column rejected, CRLF accepted, dpFlow with 5 pts →
   `adequate:false` + exit-2 path.

### 1.7 M10.3 — templates + how-to [S]

- `validation/bench/example/*` CSVs (from the synthetic generators, committed).
- `rig-metadata-template.csv` — header block with every key + inline comment lines.
- `docs/validation.md` — ledger format, what each golden case proves, determinism policy
  sentence, regeneration procedure (engine-version-bump gate, review checklist for a golden
  diff), bench campaign how-to (single-phase-first rationale, ≥8 pts / 3× span / ≥3 loads,
  sensor-map requirement), verdict interpretation incl. the documented-calibration-factor
  policy (never silently applied).

### 1.8 License gate (npm half)

`scripts/check-licenses.mjs` [S]: walk the **production** tree (`npm ls --omit=dev --json` for
the id set, read each `node_modules/<pkg>/package.json` license). Allow `MIT, BSD-2-Clause,
BSD-3-Clause, Apache-2.0, ISC, 0BSD, CC0-1.0, Zlib, Unlicense`; **warn** (exit 0, annotate)
`MPL-2.0`; **deny** (exit 1) `GPL*, LGPL*, AGPL*`, unknown/missing license, unparseable SPDX
(conservative). `--dir` flag points at an alternate root for the fixture-tree self-test.
Current prod deps (react, three, @react-three/*, @xyflow/react, coolprop-wasm, three-mesh-bvh,
zustand) are all MIT — gate lands green. Native third_party half is N0.2's.

### 1.9 npm scripts + CI

```json
"goldens:gen":    "node scripts/generate-goldens.mjs --write",
"goldens:check":  "node scripts/generate-goldens.mjs --check",
"bench:validate": "node scripts/validate-bench.mjs",
"check:licenses": "node scripts/check-licenses.mjs"
```

ci.yml (same ubuntu job): after *Install* → `npm run check:licenses`; after *Test* → CLI smoke
`node scripts/validate-bench.mjs compare --kind dpflow --measured
validation/bench/example/dpflow-example.csv --predicted
validation/bench/example/dpflow-predicted-example.csv`. `goldens:check` is NOT added to CI
(goldens.test.ts already runs inside vitest; running both doubles the E1 solve cost).

## 2. M11 — Distributed line segments

### 2.1 M11.1 — contracts + plumbing [F]

**`src/engine/types.ts`** ([F]-only):

```ts
/** One physical leg of a refrigerant line, flow order. Same units/semantics as LineSpec. */
export interface LineSegment {
  length: number;            // m, > 0
  innerDiameter: number;     // m, > 0 (may differ per segment — reducers)
  bendCount: number;         // ≥ 0
  totalBendAngle?: number;   // rad
  heatGain?: number;         // W, this segment's share (suction); Σ overrides LineSpec.heatGain
}
// LineSpec gains:
//   segments?: LineSegment[];   // AUTHORITATIVE when present; scalar fields become a
//                               // denormalized summary (loader enforces ≤0.1% consistency)
// LineDrops gains:
//   profiles?: { suction?: LineProfilePoint[]; discharge?; liquid?; twoPhase? };
export interface LineProfilePoint { s: number; P: number; h: number; x: number | null; rho: number }
// ChargeItem gains (both absent unless the LOOP has ≥1 segmented line — preserves byte-identity):
//   model?: 'lumped' | 'segmented';
//   segments?: { length: number; volume: number; meanDensity: number; mass: number }[];
```

**`routeMath.ts`**: `RouteGeometry` gains `legs: RouteLeg[]` — `{ straightLength, bendAngle,
bendRadius }` per leg, built analytically during construction (leg i = shortened straight i +
its trailing fillet arc, so `\Sigma(straightLength + bendRadius \cdot bendAngle) === developedLength` and
`\Sigma bendAngle === totalBendAngle` **exactly** — same floats, no re-derivation). Bends < 2° are
already collapsed by `MIN_BEND_ANGLE`, which matches `lineLoss.equivalentLength`'s dead-band —
per-leg vs lumped bend accounting is consistent by construction.

**`writeback.ts`**: `deriveLineSpec` additionally emits `segments` (one per leg: `length =
straightLength + bendRadius·bendAngle`, `bendCount = angle > 0 ? 1 : 0`, `totalBendAngle =
angle`, `innerDiameter` = gauge ID); consecutive zero-bend legs merged. `lineSpecEquals`
extended with exact element-wise segment comparison (undefined-vs-array ⇒ unequal — one extra
write migrates old edges, then stable; the anti-loop guard survives). `heatGain` stays excluded.

**`appStore.ts`** ([F]-only): `cleanLineSpec` validates `segments` (array, each positive
length/ID, non-negative bends/angle/heatGain) and enforces aggregate consistency —
`|Σlength − length| ≤ 1e-3·length`, `Σ bendCount === bendCount`, `|ΣtotalBendAngle −
totalBendAngle| ≤ max(1e-3·totalBendAngle, 1e-4)`; on violation **drop `segments`, keep the
lumped scalars** (fail-safe to the proven path — decision D-c confirmed). `setEdgeLine`'s
unchanged-check gains the same deep segment comparison. `serializeDesign` → version 4
(informational field as-built — loadDesign never gates on it; verified).

**`compile.ts`**: `edgeLine()` copies `segments` (deep copy, known fields only). No other
compile change.

### 2.2 M11.2 — `lineSegments.ts` + evalCycleCore splice [O ⚠ from F spec]

**New `src/engine/cycle/lineSegments.ts`** (takes injected `PropsAPI`; mirrors charge.ts's
viscosity-fallback discipline via callback so `LINE_VISCOSITY_FALLBACK` semantics survive):

```ts
export type LineRole = 'suction' | 'discharge' | 'liquid' | 'twoPhase';
export interface LineMarchInlet { P: number; h: number; rho: number; mu: number }  // caller-computed
export interface LineMarchResult {
  dP: number;
  boundaries: LineProfilePoint[];       // n+1 points, s cumulative from flow-inlet
  perSegment: { dP: number; meanRho: number; volume: number }[];
}
export function marchLine(props, fluid, role, mdot, segments, inlet, opts): LineMarchResult;
```

Algorithm — **fixed single forward pass over segments** (a discretization, not an iteration;
no new loops in `evalCycleCore`):
- **Segment 0 uses the caller-provided inlet ρ/μ verbatim** — the load-bearing identity
  construction: a 1-segment line reproduces the lumped arithmetic **byte-identically** (same
  `singlePhaseDP(mdot, spec, rho, mu)` call on identical floats; `equivalentLength`
  per-segment is the same expression). Segments ≥1 re-evaluate properties at their local inlet
  state (P_i, h_i).
- Vapor roles (suction/discharge): ρ=`D(P,H)`, μ=`V(P,H)` (fallback constants on PropsError,
  flag up). Liquid/twoPhase roles: per segment `x_i = clamp((h - hF(P_i))/(hG-hF), 0, 1)`; if
  `x_i > 0` → `twoPhaseDP(mdot, seg, rhoF(P_i), rhoG(P_i), muF(P_i), muG(P_i), x_i)`
  (continuous at flash onset: `twoPhaseDP(x \to 0)` degenerates to sat-liquid single-phase — no
  `C^0` kink in the FD residual); else `singlePhaseDP` at `D/V(P_i, h)`.
- Pressure update per role, matching the lumped evaluation anchor: **suction** downstream from
  (Pe, hEo), `P_{i+1} = \max(P_i - dP_i, 0.5 \cdot Pe)`; **liquid** downstream from (Pc, h3);
  **discharge** from the condenser inlet (Pc, h2Est) *against* flow, `P_{i+1} = P_i + dP_i`;
  **twoPhase** from the evaporator inlet (Pe, h4) against flow.
- `heatGain`: per-segment `h_{i+1} = h_i + heatGain_i/mdot`; if segment heatGains absent,
  distribute `LineSpec.heatGain` by length share (deterministic). Total h1 adjustment
  identical to lumped.
- No warnings inside the march (residual path); decoration-side warnings unchanged.

**`loopModel.ts` splice** — exactly four call sites in pass 2, each becomes:

```ts
dPsuc = suction.segments?.length
  ? marchLine(props, fluid, 'suction', mdot0, suction.segments,
              { P: Pe, h: hEo, rho: rhoEo, mu: muEo }, ...).dP
  : singlePhaseDP(mdot0, suction, rhoEo, muEo);
```

(discharge keeps mdot0 + h2Est anchor; liquid keeps flow.mdot; twoPhase keeps flow.mdot + x4
anchor). The fixed two-pass structure, the v1 fast path, and every no-segments path are
untouched → byte-identical guarantees hold. FD smoothness: churchillF and PropsSI are smooth,
pass count fixed, flash-onset clamp continuous.

Perf note (gated by test S12): 8-segment liquid line ≈ 6 props calls/segment × ~4 residual
evals/iter × ≤150 iters ≈ 10–30k extra WASM calls → sub-second; acceptance `< 5 s` smoke.

### 2.3 M11.3 — charge per-segment + profiles decoration [O]

- **`report.ts`**: after `buildLoopResult`'s core assembly, iff any role has segments, run
  `marchLine` once per segmented role at the converged state (decoration only) and (a) attach
  `result.lineDrops.profiles.<role> = boundaries`, (b) hand `perSegment` to charge.
  Non-segmented specs: zero new calls, byte-identical output.
- **`charge.ts`**: `computeCharge` gains optional `segmentMarches?: Partial<Record<LineRole,
  LineMarchResult>>`. Segmented line item: `mass = \Sigma V_i \cdot \bar{\rho}_i` with `\bar{\rho}_i` = trapezoid of
  boundary densities (single-phase segments), Zivi mean at segment-mid quality with
  rhoF/rhoG at segment-mid P (two-phase segments). Emits **exactly one ChargeItem per role**
  ("never both" is structural), `model: 'segmented'` + per-segment breakdown; other items in
  that loop get `model: 'lumped'`. Loops without any segmented line: `model` omitted
  everywhere (byte-compat).

### 2.4 M11.4 — segment tests [O ⚠] (+ segmented golden case)

| Test | Construction | Tolerance |
|---|---|---|
| S1 N-seg ≡ lumped | constant-property PropsAPI stub, 8 equal segments, heatGain 0, bends ≥ 2°/segment | `\lvert \Delta P_{seg} - \Delta P_{lump} \rvert/\Delta P_{lump} \leq 1e-12` |
| S2 1-seg ≡ lumped, real WASM props, all four roles | single segment equal to the lumped spec | **byte-identical** dP (`Object.is`) |
| S3 2-segment hand case | hand Darcy/Churchill at frozen ρ/μ per segment | each dP_i ±0.5%, total exact sum |
| S4 R134a 6 m / 8-seg suction, 10 mm ID | full solveSystem vs same spec lumped | `\lvert \Delta P_{seg} - \Delta P_{lump} \rvert/\Delta P_{lump} \leq 2 \cdot (\Delta P_{lump}/Pe)`; solver ok |
| S5 no-segments byte-identity | R290 lines spec duplicated pre/post-M11 | JSON byte-identical |
| S6 segmented determinism | S4 spec solved twice | JSON byte-identical incl. profiles/charge |
| S7 charge continuity | uniform 8-seg suction vs lumped charge item | mass within 5%; exactly one ChargeItem per role; model tags correct |
| S8 profiles shape | — | boundaries n+1, s strictly increasing, P monotone per role, x null in vapor roles |
| S9 flash-onset continuity | liquid line, subcooling swept 0.3→0.1 K across onset | dP continuous, no NaN |
| S10 loader | aggregate mismatch >0.1% → segments dropped, lumped kept; malformed → dropped; valid round-trips | appStore.test additions |
| S11 compile/writeback | segments mapped per role; same totals + different segmentation ⇒ unequal; equal arrays ⇒ equal | compile/workshopStore test additions |
| S12 perf smoke | S4 spec | solve < 5 s |
| S13 segmented golden | `cycle-single-r134a-seg8-suction` pinned | byte, via M10.1 machinery |

## 3. Sequencing, tiers, risks

- **M10 ∥ M11 fully parallel** — zero file overlap (verified; the only cross-tree import,
  `plate/channels/march.ts` → `cycle/lineLoss.ts`, is inert because M11 never modifies
  lineLoss.ts). Internal: M10.1 ∥ M10.2 → M10.3/M10.4; M11.1 → M11.2 → (M11.3 ∥ M11.4-prep) →
  M11.4. Land M10.1 before merging M11.2. M11.4's golden case is the single cross-milestone
  touch (serialized after both).
- Tiers: M10.1 [O spec+impl, F reviews gates/tolerances, ⚠ loadEngine]; M10.2 [O spec+impl,
  F reviews verdict bands]; M10.3 [S]; M10.4 [F spec, S impl]; license gate [S]; M11.1 [F];
  M11.2 [O ⚠ from F spec, F reviews splice + byte-identity]; M11.3 [O]; M11.4 [O ⚠ S4 bound].
- Effort ≈ 9–10 agent-days.
- Risks: R-1 V8 Math-fn drift vs byte-goldens (fixture records nodeMajor; CI pins Node 22;
  documented regen-with-review); R-2 loadEngine API (staged fallbacks); R-3 fixture weight
  (~2 MB, accepted, `-diff`); R-4 flash kink (eliminated by clamped-x twoPhaseDP; S9 guards).
- Decisions taken: D-a predict mode = droppable stretch; D-c aggregate-mismatch = drop
  segments keep scalars; D-d design v4 informational.
