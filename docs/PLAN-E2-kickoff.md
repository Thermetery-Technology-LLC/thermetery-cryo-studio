> **Provenance.** Adopted plan of record for the E2 kickoff round (v2.2 close-out + 2D/native
> bifurcation + v3.0-alpha), approved by user 2026-07-05. Supersedes the execution sections of
> docs/PLAN-E1-native.md for the remaining milestones; its Amendment 2 (same commit) records the
> in-place corrections. Panel designs: docs/design/v3alpha-*.md.

---

# Cryo Studio — E2 Kickoff: v2.2 Close-Out + the 2D/Native Bifurcation (v3.0-alpha)

> **Historical scope note.** Exclusions and deferrals below describe this plan at adoption,
> not the current roadmap. See [Scope status](SCOPE-STATUS.md) for their present disposition.
> **Repealed 2026-08-04.** Cross-engine mirror and parity decisions below — web-first
> physics, 1:1 transliteration into `native/libs/`, byte-verbatim UI twins, twin commits, and
> any requirement that one engine or one machine reproduce another's bytes — were
> permanently REPEALED and survive here only as the record of what was decided at adoption
> time; see `CLAUDE.md` § "Open core / closed native" and `docs/PLAN-v2.md` Amendment
> 2026-08-04.

Planned 2026-07-05 against repo HEAD `04efbc5` (main, clean). This plan operationalizes the
remaining milestones of `docs/PLAN-E1-native.md` (M10, M11, Track C through N4) and amends that
plan where the shipped E1 implementation and the verified environment contradict its text. All
eight Decisions of Record from the E1+E2 plan stand unchanged.

## Decisions this round (user, 2026-07-05)

1. **Horizon: through v3.0-alpha (N4).** This cycle executes M10 + M11 (v2.2 close-out), the
   bifurcation (web-classic branch cut + native scaffold), the native compute core + cycle port
   (Gate C1), and the ImGui shell + native CHT lab (Gate C2). N5 (native workshop) is planned but
   scheduled next round; N6/W1 remain stretch/optional.
2. **Sequencing: parallel, side branch.** M10/M11 land on main while the native scaffold + early
   N1 work builds on side branch `native-bootstrap` (disjoint `native/` tree). `web-classic` is
   cut from main after M10/M11 land (tag `v2.2`), THEN the native branch merges to main —
   honoring "branch cut before first native commit on main."
3. **Expanded Opus delegation + new escalation ladder.** Opus has proven more capable than
   the original tier map assumed. Re-tiered to [O with F review]: M10.1/M10.2 specs, M11.2
   march+splice (from F-authored spec), N1.2 PCG, N1.3 GPU CG engine (kernels stay F),
   N2.2 solverUtils. Still [F]-only: contract files (types.ts, appStore.ts, types.hpp),
   dependency installs, and **N4.3** (the coupled-CHT port — the moat, and where the
   convergence war lived; F review alone can't catch a subtly-wrong scheme replication).
   Escalation ladder revised: [S] stuck (2 attempts) → **[O] advisor** → still stuck →
   [F] mentor. [O] stuck (2 attempts) → [F] mentor directly.

## Plan-drift audit — what the last few changes force (verified by code/environment audit)

1. **N0.1 is DONE (verdict GO)** — remove from pending work. RX 6800M: shaderFloat64=TRUE,
   f64 SAXPY 1 ULP, dot 7.5e-15 tree-order, **byte-identical across process launches**, 333 GB/s
   sustained. Artifacts: `~/tools/vulkan-probe-n01` (probe.cpp = the N1.3 blueprint:
   VK_NO_PROTOTYPES dynamic loader, no-atomics fixed-shape tree reductions),
   `docs/research/vulkan-f64-probe.md`.
2. **MSVC does not exist on this box.** Local native builds use the vendored toolchain at
   `~/tools/native-toolchain`: w64devkit v2.8.0 (GCC 16.1.0, CMake 4.3.2, Ninja 1.13.2),
   glslang 16.3.0, Vulkan-Headers 1.4.356. No Vulkan SDK (no validation layers locally).
   → N0.2 amendment: CI = MSVC on windows-latest (portability gate) + GCC job for local parity;
   GPU stages compile-only in CI, executed locally by script.
3. **Anderson(3) was tested in TS and REJECTED** (duty-state mutation → map too noisy for secant
   extrapolation). The proven scheme is damped Picard on the wall-T field (ω=1 full steps,
   lagged-E freeze, growth safeguard 0.25 after 2 consecutive residual increases, duty ω=0.5).
   → N4.3 amendment: **the Picard scheme ported 1:1 is the baseline AND the gate**; Anderson(3)
   demoted to a flag-gated experiment, off by default. Gate C2's "Anderson ≤ 8 iters" criterion
   is replaced (wording below).
4. **As-built contract details the C++ mirror must carry** (present in code, absent from the old
   plan digest): `ChannelFlowSpec.inletQuality` (worker resolves to enthalpy via sat table),
   `solveConduction(..., initialT?)` warm start, SolveAudit levels
   `'outerCHT'|'flowSplit'|'channelMarch'|'wallFlux'|'cg'`, TS engine version `'e1-0.1.0'`,
   evapDP suction floor `P_1 = \max(P_e - \Delta P_{suc} - evapDP,\ 0.6 \cdot P_e)`.
5. **Design JSON v3 is stable and shipped** (`serializeDesign` version 3 incl.
   `plate.channels: PlateChannelsUI`) — N1.1's mirror target is fixed. The new `uiPrefsStore`
   (HUD collapse, overlay toggles, camera-pose persistence) is volatile web-only UI chrome —
   **no impact on design interchange**; it simply rides into the `web-classic` snapshot along
   with the z-index and context-loss viewport fixes (the snapshot is better for it).
6. **License-gate CI still missing** (Decision 8). npm half lands with M10; native third_party
   half lands with N0.2.
7. **Existing invariants tests are not yet a ledger.** `invariants.test.ts` proves byte-repeat
   and E0 purity by re-solving in-process; M10.1 must add committed fixture files + a
   regeneration workflow so the native ctest can consume the same goldens.

## Milestone details

Synthesized from a 3-explorer + 3-Plan-agent panel (M10+M11 close-out; N0.2–N2.2 core through
Gate C1; N3+N4 shell + CHT lab), verified against as-built code. Full panel designs are
committed as `docs/design/` updates in the first execution commit.

### Track A/B close-out — M10 validation ledger + bench harness, M11 line segments

**Additional drift caught (fold into Amendment 2):** validation-tiering.md still says
`'native-sidecar'`/`SIDECAR_GATES` — as-built discriminator is `'native'`, gates named
`NATIVE_GATES`; the M8.5 grep-guard test was never implemented → folded into M10.1; M11.1
"routeSync per-leg emission" reworded to "routeMath legs + writeback per-leg segment emission
(routeSync unchanged)"; `SystemResult` carries no version stamp → add `CYCLE_ENGINE_VERSION`
const in `cycle/constants.ts`, recorded in fixture metadata only (no result-shape change);
`scripts/parity-report.mjs` deferred to the native phase (`apps/cryoparity` covers it).

**M10.1 — Validation ledger.** New top-level `validation/` with `golden/cases/*.json`
(hand-authored inputs + tolerance-gate metadata; 6 cases: single-stage R134a TXV no-lines,
R290 captube + 4 lumped lines, cascade R404A/R23, plate E0 sample 200 W, plate E1 sample with
the synthetic constant sat-table embedded, plate E1 sample R134a with `satTableBuild` policy
written out) and `golden/expected/wasm-cpu/*.json` (canonical results). Canonicalizer in new
`src/engine/validation/goldens.ts`: typed arrays → **plain number arrays** (reconciled
decision: NO base64 — shortest-round-trip JSON is exact for f64 in both V8 and nlohmann, and
the TS byte-gate needs stable text), keys sorted recursively, no timestamps/paths, LF.
`scripts/generate-goldens.mjs` (`--check` byte-compare / `--write` refuses unless engine
consts differ from fixture's or file missing / `--force`), loading TS engine via Vite
module-runner (`scripts/lib/loadEngine.mjs`; ⚠ rolldown-vite API risk, staged fallbacks:
ssrLoadModule → tsx devDep [F]-approved). `src/engine/validation/parity.ts`: `NATIVE_GATES`
{dTmaxK 1e-3, rjcRelTol 5e-4, mdotRelTol 5e-4, xOutAbsTol 1e-3, flagsMustMatch with
|marginK|<0.5 escape}, `CYCLE_NATIVE_GATES` {T ±1e-3 K, P/h/mdot/Q rel 5e-4, warning multiset
identity}, `PREVIEW_GATES`; self-tests trip each gate at exactly its threshold.
`goldens.test.ts` (byte equality + double-solve repeat + engine-block check, drift-vs-bump
failure UX in the message) + `determinismGuard.test.ts` (grep-guard: no
Math.random/Date.now/hardwareConcurrency in non-test engine sources). Fixture weight ~2 MB
accepted; `.gitattributes` marks expected/ `-diff`. Fixture meta records `nodeMajor` (V8
Math-fn drift risk R-1: Node major bump ⇒ goldens:check; drift without engine change ⇒
regenerate with meta-only diff + review).

**M10.2 — Bench harness.** `src/engine/validation/bench.ts` (pure parsing + metrics, no
CoolProp): CSV schemas `cryobench-bench-dpflow-v1` (# meta: rig_id, fluid, stl_sha256,
uncertainties; columns test_id, mdot_kg_per_s, dP_Pa, T_in_K), `-rjc-v1` (Q_W, T_case_K,
T_coolant_in_K, mdot, sensor_layout_id; Rjc derived), `-predicted-v1`; unknown columns hard
error. `computeAgreement` → MAE, signed bias, log-log shape exponent (dpFlow), adequacy
(≥8 pts AND ≥3× span), verdict pass (`MAE \leq band`) / pass-with-bias
(`\lvert MAE - \lvert bias \rvert \rvert\ \leq\ 0.05\ \text{AND}\ \lvert \Delta n \rvert \leq 0.2`) / fail; bands 0.15 dpFlow, 0.25 rjc. `scripts/validate-bench.mjs compare` CLI
(exit 0/1/2); `predict` mode = droppable stretch (campaign is data-gated). Synthetic
self-tests with exact constructions (`dP = 2.9e6 \cdot \dot{m}^{1.78}`, 8 log-spaced pts, 3.2× span; ×1.20
bias case; n=0.90 shape-broken case; rjc trio).

**M10.3 — Templates + docs** [S]: example CSVs, rig-metadata-template.csv,
`docs/validation.md` (ledger spec, regen procedure, campaign how-to, verdict interpretation,
never-silent-calibration policy).

**License gate (npm half, lands here):** `scripts/check-licenses.mjs` [S] — prod tree walk,
allow/warn/deny buckets, unknown license = deny; current prod deps all MIT (lands green); CI
step after install. Native third_party half stays in N0.2 (same buckets).

**M11 — Distributed line segments.**
- **M11.1 [F] contracts:** `LineSegment {length, innerDiameter, bendCount, totalBendAngle?,
  heatGain?}`; `LineSpec.segments?` AUTHORITATIVE when present, scalars = denormalized
  summary; `LineDrops.profiles?` per-role `LineProfilePoint {s,P,h,x|null,rho}[]`;
  `ChargeItem.model?: 'lumped'|'segmented'` + per-segment breakdown (absent unless the loop
  has a segmented line — byte-compat). `routeMath.ts` RouteGeometry gains `legs[]` built
  analytically (`\Sigma\,\text{legs} \equiv \text{developedLength}/\text{totalBendAngle}` in exact floats); `writeback.ts`
  deriveLineSpec emits segments (zero-bend legs merged), lineSpecEquals deep-compares;
  `appStore.ts` cleanLineSpec validates + **drops `segments` keeping lumped scalars on >0.1%
  aggregate mismatch** (fail-safe reading of the loader rule — confirmed decision);
  serializeDesign → **version 4** (informational field; older builds degrade segments→lumped
  via sanitization). `compile.ts` copies segments per role.
- **M11.2 [O ⚠ from F-authored spec; F reviews the loopModel splice diff + byte-identity
  tests] march + splice:** new `cycle/lineSegments.ts` `marchLine(props, fluid, role,
  mdot, segments, inlet, opts)` — fixed single forward pass (a discretization, NOT an
  iteration; no new loops in evalCycleCore). **Segment 0 uses caller-provided inlet ρ/μ
  verbatim ⇒ 1-segment ≡ lumped byte-identically**; segments ≥1 re-evaluate props at local
  (P_i,h_i). Per-role anchoring mirrors the lumped path: suction downstream from (Pe,hEo)
  with 0.5·Pe floor; liquid downstream from (Pc,h3); discharge and twoPhase against flow
  anchored at Pc/(Pe,h4). Two-phase segments use always-clamped-x `twoPhaseDP` (continuous at
  flash onset — no C⁰ kink in the FD residual). heatGain per segment or length-share split.
  Exactly four splice sites in loopModel pass 2 (`segments?.length ? marchLine(...) :
  <existing call>`); v1 fast path and all no-segments paths untouched.
- **M11.3 [O] decoration:** `report.ts` re-marches once per segmented role at the converged
  state (decoration only) → `lineDrops.profiles` + hands perSegment to `charge.ts` (trapezoid
  ρ̄ single-phase, Zivi at segment-mid quality two-phase; exactly one ChargeItem per role —
  "never both" is structural).
- **M11.4 [O] ⚠ tests:** S1 N-seg≡lumped ≤1e-12 (constant-prop stub); S2 1-seg byte-identity
  all roles (real props); S3 two-segment hand case ±0.5%; S4 R134a 6 m/8-seg suction bound
  `\leq 2 \cdot (\Delta P / P_e)`; S5 no-segments byte-identity; S6 segmented determinism; S7 charge continuity
  5%; S8 profile shape; S9 flash-onset continuity sweep; S10 loader fail-safe; S11
  compile/writeback; S12 perf smoke <5 s; S13 segmented golden case (extends M10.1's ledger —
  the single cross-milestone touch, sequenced after both).

**Sequencing:** M10 ∥ M11 fully parallel (zero file overlap, verified); M10.1 ∥ M10.2 → M10.3;
land M10.1 before merging M11.2 (goldens then mechanically prove M11's absent⇒byte-identical
claim). **Effort ≈ 9 agent-days (7.5–10.5).** Mentor budget: M11.2 byte-identity > S4 bound
derivation > loadEngine.mjs.

### Native foundation — N0.2 scaffold/CI/license gate, N0.3 branch cut, N1 compute core, N2 ports

**Decisions (adopted from panel design):**

- **D-N1 Vendoring:** commit trimmed source copies of the small permissive deps (volk MIT,
  VMA MIT, Dear ImGui docking MIT, ImPlot MIT, GLFW Zlib, Vulkan-Headers Apache/MIT C-headers
  only, nlohmann/json MIT) — ~11–20 MB total, fully offline after clone. **CoolProp is the one
  submodule** (pinned to the tag matching `coolprop-wasm ^6.6.0`, with externals; Eigen is
  MPL-2.0 → "flag" bucket, `EIGEN_MPL2_ONLY` enforced; msgpack-c BSL-1.0 → allowlist addition).
  glslang NOT vendored as source: commit `.comp` GLSL + compiled `.spv` (the exact bytes
  validated on the 6800M); local recompiles via `~/tools/native-toolchain/glslang`, CI verifies
  `spirv_current` byte-match with a pinned glslang download (skip if absent). Every
  `native/third_party/<dep>/` carries LICENSE + UPSTREAM.md; one `MANIFEST.json` with SPDX ids.
- **D-N2 CI matrix:** `native-msvc` (windows-latest, preinstalled MSVC — portability gate,
  catches GCC-16-isms) + `native-gcc` (windows-latest, pinned w64devkit 2.8.0 fetched with
  retry+SHA256, cached — exact-local parity + golden parity). Both compile GPU code (volk needs
  no SDK/import lib); GPU tests are ctest label `gpu`, executed only locally via
  `scripts/native/run-gpu-gates.ps1` → committed report in `validation/reports/`
  (release-blocking, not merge-blocking). FP flags: GCC `-O2 -ffp-contract=off`, MSVC
  `/O2 /fp:precise` + a contraction canary test. CoolProp build cached by
  {submodule SHA, compiler, config}.
- **D-N4 License gate:** `scripts/license-gate.mjs` on the existing ubuntu job — walks
  package-lock v3 (deps hard-fail, devDeps warn) + validates the native MANIFEST. Buckets:
  allow MIT/BSD/Apache-2.0/ISC/0BSD/CC0/Zlib/Unlicense/**BSL-1.0**; flag MPL-2.0 (requires
  `mplAcknowledged`); deny GPL/LGPL/AGPL/SSPL/BUSL.
- **D-N5 CPU determinism model (N1.2):** reduction shape fixed as a constant independent of
  thread count — n cells split into K=256 fixed contiguous blocks, sequential index-order
  partial per block, fixed binary tree over the 256 partials on the calling thread.
  `std::jthread` + latch parallel-for (no TBB/OpenMP). Acceptance: byte-identical T[] and
  residual history at threads 1 vs 8 vs 16.
- **D-N6 GPU CG (N1.3):** kernel set cg_stencil / cg_update_xr / cg_precond_dot1 / cg_dot1_pq /
  cg_dot2 (1 workgroup tree-reduces fixed 1024 partials — the probe's exact pattern) /
  cg_scalar / cg_update_p / cg_true_residual / cg_init; f64 GLSL, workgroup 256, fixed dispatch
  shapes, no atomics; α/β device-resident; command buffer pre-recorded per chunk shape;
  chunked convergence checks at every chunk boundary (8-byte readback; K=50 as designed here —
  since R3 2026-08-15 the shipped schedule is two-tier 10/50, CG_KERNELS.md invariant 3) ⇒
  iterate sequence a pure function of input. `makeConductionBackend()` factory: no shaderFloat64 ⇒ CPU-f64 engine +
  provenance stamp. Perf: ~0.3–0.5 ms/iter at 500k cells (4× headroom under the ≤2 ms gate).
  - *Amendment 2026-08-13 (Chebyshev–Jacobi preconditioner):* the GPU engine's default
    preconditioner is now a k-step Chebyshev polynomial over the exact Gershgorin interval
    (λmax = 2, estimation-free; frozen k=3/α=30 after a 15-config sweep) via three new
    kernels (cg_cheb_init/step/dot1, one extra CHEB buffer, SCAL widened to 16). The
    iterate-sequence purity claim extends to "pure function of inputs + the construction-time
    CRYO_GPU_PRECOND latch". This consciously overturns D4's "same algorithm as the CPU/f64
    paths for iterate-comparable parity testing" rationale (superseded-e2-native-program.md)
    — the parity gates were already tolerance-based (1e-3 K / 5e-4), and the CPU engine stays
    Jacobi as the reference. Measured: coupled solve-for 0.5 mm 25.8 s → 21.3 s (CG lane
    ~1.4×), 1 mm 4.97 s → 4.60 s; coupled readouts agree with Jacobi to ≤ 1.5e-4 K.
    *Parity-margin disclosure (post-flip A/B on gpu::plate_couple_parity, |dT|∞ gate
    1e-3 K, TITAN RTX):* couple-sample-plate-r134a 2.827e-4 (jacobi) → 2.783e-4 K (cheb);
    couple-sample-plate-synthetic 2.474e-4 → 5.694e-4 K — the one gate whose headroom the
    flip materially eats (4.0× → 1.76×); outer-iteration counts unchanged (12/12, 11/11).
    Watch this margin when re-tuning α, changing chunk K, or bringing up multigrid; if it
    erodes further, re-tune the preconditioner configuration — never widen the gate.
    (Corrected 2026-08-13: an earlier revision named "tighten the GPU-side ladder tolerance"
    as the remedy, but no such GPU-only lever exists — the ladder tolerance is shared plate
    code driving BOTH backends in the parity test, so changing it would move the CPU
    goldens. The available levers are the preconditioner knobs themselves.)
    Recorded follow-ups: chunk K=25 (measured, separate change) and the geometric-multigrid
    phase (coarse hierarchy in AssemblyTopology; proceeds regardless of the Chebyshev margin
    per the 2026-08-13 user decision).
  - *Amendment 2026-08-14 (geometric-multigrid V-cycle preconditioner — now the default):*
    the GPU engine's default preconditioner is one V-cycle of a geometric multigrid over the
    ASSEMBLED graph (masked full 2×2×2 coarsening, piecewise-constant transfers, Galerkin
    coarse operator in closed form, Chebyshev smoothers at every level, a wide-interval
    Chebyshev "solve" at the coarsest). Nine new kernels, bindings 11→21, the push block
    16→32 B (frozen 0–3 prefix, so no committed `.spv` changed), SCAL 16→48 doubles. Design of
    record: `docs/design/gpu-multigrid-preconditioner.md` (v2, post-3-lane review); contract:
    CG_KERNELS.md's multigrid section. λmax = 2 stays EXACT and estimation-free at every level
    (the Gershgorin bound survives the Galerkin product), so nothing eigenvalue-estimated ever
    enters the engine — the property that made the Chebyshev flip safe extends unchanged.
    The iterate-sequence purity claim is unchanged: pure function of inputs + the
    construction-time CRYO_GPU_PRECOND latch. **Measured (0.5 mm coupled solve-for, single
    runs):** cheb 21.19 s → **mg 13.14 s (−38 %)** at ν=1/α_s=4/ν_c=12/α_c=200, achieved
    c = 2 (1.5 M → ~187 k → ~23 k); ν=2 14.99 s, ν=3 16.99 s (unsmoothed aggregation is not
    level-independent — the cheapest V-cycle that converges wins); readouts identical
    everywhere (Tmax 265.16 K, Rjc 0.0328).
    *Flip criteria — (1) and (2) pass; **(3) FAILED AS WRITTEN and was AMENDED on the
    evidence** (design §12, "Criterion (3): what the ≥ 1.5× precondition actually measured" —
    read it before relying on the margin).* The coarsening floor `kMgMinCoarseN = 30000` is
    deliberately far above any "coarse solve is cheap enough" threshold: it is the ENGAGEMENT
    POLICY, so multigrid runs only where the sweep proves it wins and every smaller solve takes
    the DEGENERATE branch, which records the #40 Chebyshev sequence bit for bit. Hence (1)
    0.5 mm win 38 % ≥ 10 %; (2) no 1 mm regression — the 1 mm ladder degenerates and is
    byte-identical (verified by `cmp` on dumped results), not merely non-regressed. But that
    same floor makes (3) VACUOUS where it was written: the `gpu::plate_couple_parity` FIXTURES
    degenerate, so they print the exact cheb numbers 2.783e-4 / 5.694e-4 K and assert nothing
    about multigrid. Measured on a rig where the V-cycle actually engages (the 0.5 mm 230 k
    block, which now carries permanent parity gates it never had under ANY preconditioner):
    jacobi 2.093e-4 / 4.778× → cheb 4.701e-4 / 2.127× → **mg 7.840e-4 / 1.276×**, i.e. below
    the ≥ 1.5× precondition. That series orders by OVER-CONVERGENCE past tolerance, not by
    accuracy — every mg configuration lands bit-identically (all converge inside the first
    50-iteration chunk) and `mg:l=1` reproduces cheb exactly, so re-tuning ν/α_s/levels cannot
    move it and "headroom" here measures wasted iterations. Amended: (3a) the engaged path is
    now GATED at 1e-3 K rather than promised in prose; (3b) the series + diagnosis are recorded
    in the artifact and §12; (3c) rollback is one line and the recorded **chunk K = 50 → 25**
    follow-up is the change that would make headroom worth re-measuring (it will shrink cheb's
    margin too). **The margin watch from the 2026-08-13 amendment still applies to the
    Chebyshev configuration**; any future lowering of the floor re-opens criteria (2) and (3)
    and must re-measure both. The "no GPU-side ladder-tolerance lever exists" correction above
    stands unchanged.
    `NATIVE_ENGINE_VERSION` → native-0.1.2 (audit-only). CPU engine, assembly, AssemblyCache
    and all 43 goldens untouched; new gate `gpu::cg_mg` pins the achieved hierarchy shape and
    the recorded dispatch count `c \cdot (2\nu + 3) + \nu_c + 1` as gated facts.
- **D-N7 Golden consumption:** ctest reads repo-root `validation/` via `CRYO_VALIDATION_DIR`
  (default wired by CMake); shared `native/tests/support/golden.{hpp,cpp}` owns JSON loading
  (nlohmann), tolerance comparators from the golden's metadata block, f64-array decoding, and
  the warning comparator. **"Order-normalized warning sets" = sorted multiset of
  (code, severity) pairs; message text report-only.** Generator must keep every fixture ≥1%
  away from any warning threshold (anti-flake margin rule). Parity comparator ignores
  provenance.backend/engineVersion (TS `'e1-0.1.0'`, native `'native-0.1.0'`).

**Layout:** `native/{CMakeLists.txt, CMakePresets.json, cmake/, third_party/, shaders/,
libs/{core,props,cycle,conduction}, apps/{smoke,cryoparity}, tests/}`. Presets:
`dev-w64devkit` (toolchain file reading `CRYO_TOOLCHAIN_ROOT`, default
`C:/Users/Administrator/tools/native-toolchain`), `ci-msvc`, `ci-gcc`. Repo root adds
`.gitmodules`, `.gitattributes` (`*.spv binary`), license-gate + toolchain-fetch scripts.

**Milestones (tier, effort, acceptance highlights):**

| Item | Tier | Acceptance |
|---|---|---|
| N0.2 vendor drop + MANIFEST (2.5 d total) | [S] | tree ≤ 20 MB, every dep stamped |
| N0.2 CoolProp submodule + CMake ⚠ | [O] | static lib builds under GCC 16 AND MSVC (`third_party/patches/` escape hatch) |
| N0.2 CMake skeleton + presets | [S, F reviews] | smoke app creates VK instance via volk on the box |
| N0.2 CI jobs + license gate | [S, F reviews allowlist] | fake GPL dep fails; Eigen prints MPL notice |
| N0.3 branch cut (0.25 d) | [S] | runbook below |
| N1.1 `cryo/types.hpp` contract mirror (2.5 d total) | **[F]** | field-for-field incl. drift-audit item 4 |
| N1.1 design JSON v3 parse/serialize | [O] | round-trips `validation/designs/*`; `"Infinity"` revival; byte-stable re-serialization (ordered_json, %.17g) |
| N1.2 assembly port (3 d total) | [O] | 1D/slab anchors exact to 1e-3 K; exclusion semantics match fdm.ts |
| N1.2 PCG + fixed-block reductions | [O, F reviews reduction shape] | byte-identical across thread counts + reruns |
| N1.3 GLSL kernels + committed SPIR-V ⚠ (5 d total) | **[F]** (small, determinism-critical) | probe reduction pattern verbatim |
| N1.3 VK context + GPU CG engine ⚠ | [O, F review] | byte-identical rerun in- and cross-process; ≤2 ms/iter @500k |
| N2.1 PropsAPI mirror + SatTable port (2.5 d) | [O, F owns contract] | table columns <0.1% off-knot; inletQuality resolution parity; **native SatTable parameterized, default n=128 knot-for-knot with TS** |
| N2.2 cycle port ⚠ (5.5 d) | order: solverUtils [O transliteration, **F review**] → lineLoss∥compressor∥hx∥captube [O] → loopModel [O + **F review**] → charge/report/warnings [O] → singleStage/cascade [O + **F review**] | Gate C1 tolerances below |
| C1 hardening (1.5 d) | [O] | `apps/cryoparity` ledger CLI; 3 consecutive green matrix runs |

**Transliteration conventions (binding):** file-per-module 1:1 with identical names
(`lineLoss.cpp` ↔ `lineLoss.ts`), identical constants and arithmetic association (no
re-bracketing), `double` everywhere, section-anchor comments preserved so review is
line-locked.

**web-classic branch-cut runbook (N0.3):** preconditions — M10+M11 merged, CI green, native
work still on side branch. (1) record `CUT_SHA` on main; (2) tag `web-classic-base`, branch
`web-classic`, push both; (3) single README provenance-stamp commit on the branch (snapshot
date/SHA, "no native code; web fixes arrive by explicit cherry-pick; license remains
proprietary until a separate OSS grant"); (4) protect the branch; (5) rebase the native side
branch onto the cut SHA, merge to main; (6) log both SHAs in PLAN-E1-native.md.

**Gate C1 checklist:** three presets build + `ctest -LE gpu` green ×3 consecutive CI runs;
conduction goldens (sample plate 1 mm & 0.5 mm, asymmetric 3-source, ambient on/off) pass
|ΔT|∞ ≤ 1e-3 K + Rjc ±0.05% on CPU-f64 AND GPU-f64; byte-identity (CPU across thread counts +
rerun; GPU in-process + cross-process); GPU ≤2 ms/iter @500k with committed report; cycle
goldens ±0.05% (mdot/Q/W/COP/pressures), T ±0.02 K, x_out ±0.001, charge ±0.05%, lineDrops
±0.1%, identical warning multisets; props parity <0.1%; license gate green; repo growth
≤20 MB; first native commit on main postdates `web-classic-base`.

**Effort: ~20 agent-days (17–24).** Parallelism: N1.2∥N1.3 after N1.1; N2.1∥N1.x; N2.2 starts
once solverUtils lands. Mentor priority: N1.3 > N2.2(loopModel/singleStage) >
CoolProp-under-GCC16.

**Track-specific risks:** CoolProp 6.6 under GCC 16/MSVC 2022 (patches dir escape hatch); GPU
sync bug masquerading as nondeterminism (probe's proven submit/fence pattern + bit-compare
rerun test from day one; no validation layers locally — SDK install only if a bug bites);
warning-gate flap (generator margin rule); silent GPU regressions with no CI GPU (mandatory
local gate report for PRs touching shaders/vk).

### Native application — N3 ImGui shell, N4 CHT lab

**N3.0 (new sub-milestone, forced by zero-copy viz):** solver compute buffers and render
pipelines must share one `VkDevice` — GLFW `GLFW_NO_API` window + surface, device pick =
N1.3 requirements + present + dynamic rendering; **one queue, mutex-guarded, timeline
semaphores** (solver compute is chunked, so render submits interleave between chunks;
escape hatch = RDNA2 async-compute family). ImGui `.ini` → `%APPDATA%\CryoStudio\` with
DockBuilder default layout + layout-version marker; never disable persistence.

**N3.1 design open/save + STL:** **document-preserving save** — the parsed nlohmann
document is the backing store, UI edits patch into it, sections the native app doesn't model
round-trip losslessly (buys Gate C3's round-trip property now). Port the two parity traps
verbatim: key-scoped `Infinity ⇄ "Infinity"`, unknown-kind rejects / dangling-edge drops.
File dialogs = Win32 `IFileOpenDialog` COM (~150 lines, zero new deps). **STL = port
`stl.ts` verbatim as the single parser** (binary-detect-first via `84 + 50 \cdot n`, negated
degenerate predicate catches NaN, f32 storage) — pulled forward from N4.1, shared with it.

**N3.3 (new sub-milestone): solver off the UI thread** — dedicated solver thread owning
CoolProp (native analogue of "the worker owns props"), SPSC job queue, per-frame progress
poll, results move as `shared_ptr<const PlateSimResult>` + `GpuFieldHandle{buffer,
timelineValue, generation}`; cancel checked only at outer/chunk boundaries (never alters
iterate math).

**N3.2 chrome:** three-tier error rule (status bar transient / Warnings panel for every
SimWarning, never modal, E1→E0 degradation as persistent banner / modal ONLY for file-parse
failure, STL unreadable, device loss with "continue on CPU", crash handler). Credits screen
embedded at build time from the third_party manifest; ctest hash-compares it against the
tree so it cannot go stale.

**N4.1/N4.2 port plan:** one .hpp/.cpp per TS module, same names/constants (module map with
verbatim-carry lists per module is in the panel design; couple belongs wholly to N4.3).
Container rule: any associative container whose iteration order could affect output →
index-ordered dense arrays (geodesic cellPos → dense i32 map; Robin accumulation sums in
robin-array order). **Honest tolerance gates** (fp-contract OFF both compilers + contraction
canary ctest — sibling request R1): stl/voxelize/label/geodesic **bit-exact**; satTable
interp ≤1e-14 rel; correlations ≤2e-13 rel (libm pow/log chains); wallFlux ≤1e-9 rel with
cap-edge cases screened out at generation; march ≤1e-11; flowSplit primary = iteration count
equal AND ṁ ≤1e-9 rel (documented fallback if a count flips: ΔP ≤1e-9, ṁ ≤1e-6, flags
equal); couple (CPU conduction) = outer count equal, per-outer fNorm ≤1e-6 K, duty/ṁ/ΔP
≤1e-6 rel, |ΔT|∞ ≤1e-4 K, identical warning sets. Single-module gate widening only with [F]
sign-off — never global, never per-compiler goldens. Harness: one test binary per module
family, one ctest per golden file, grep-guard ctest (no time/rand/chrono in solver paths).

**N4.3 coupled CHT:** verbatim `couple.ts` port — all constants carried (OMEGA_Q 0.5 with
E/S lag from RAW previous extraction, PICARD_OMEGA 1.0, SAFEGUARD 0.25 after 2 growths,
0.05 K + 1% gates, cap min(30,max(2,spec??12)), best-iterate fallback, ladder 1e-5→1e-6).
Build order: (a) against CPU CG first — trajectory goldens gate here; (b) swap GPU
conduction behind the same `ConductionBackend` interface; (c) cross-backend parity script on
the 6800M. **GPU/CPU boundary per outer eval:** CPU does split/march/wall-flux/Robin
assembly; upload = compact (cell, hA, hAT) scatter list (sub-MB); GPU CG with **T field
device-resident across all outers** (warm start = don't touch x); download = GPU-side wall
gather → one sub-MB readback per outer; full-field readback once after final polish (device
buffer NOT freed — published to N4.4 with a timeline value). Anderson(3) only behind
`--experimental-anderson`, run against a frozen-duty G (the TS rejection root-caused
duty-state mutation), stamped experimental, excluded from every gate.

**N4.4 zero-copy viz:** definition — zero **host** round-trip; a GPU-side f64→R32F publish
pass is allowed (also the only f64 consumer in the viz path — render shaders stay
vendor-plain, containing the RDNA2-only-validation risk). v1 = **surface-voxel instancing at
web-lab parity** (temperature/channels/quality/h overlays, z-slice via instance-count
cutoff, CAD toggle, legend from the same ramp definitions — ctest compares LUT entries to
golden RGB triples from `geometry.ts`) **+ slice-plane raster** (strictly better than the
web's cutoff) **+ point probe** (CPU-side DDA + CPU-array reads — no GPU readback in v1);
raymarched volume deferred to v3.0 stretch. Render-to-texture composited as `ImGui::Image`
in a dockable Viewport (docking-native, format-decoupled). Overlay arrays upload once per
solve (≤15 MB). Acceptance: screenshot pair vs web lab reviewed by user; probe equals CPU
value at 20 scripted voxels; frame-capture assert of zero per-frame host↔device field
transfers; ≥60 fps at 0.5 mm sample plate.

**Requests handed to the foundation lane (already reflected there):** R1 fp-contract
off + canary; R2 per-module golden export (see reconciliations); R3 `lineLoss.hpp` exports
singlePhaseDP/twoPhaseDP/ziviMeanDensity for the E1 march's per-bin synthetic LineSpec;
R4 N1.3 keeps instance/device creation in one swappable module (present-capable later).
Dovetail decision: the plate march keeps its own 128-pt SatTable ported 1:1 (does NOT reuse
N2.1's 256-pt FluidTables — that shape serves the cycle engine).

**Gate C2 (amended) checklist:** module goldens green on BOTH toolchains per the tolerance
table; coupled sample-plate solve vs TS goldens (same outer count, ≤1e-6 rel duties,
|ΔT|∞ ≤1e-4 K, identical order-normalized warnings); correlation-free invariants natively
re-derived (energy 1e-12, mass 1e-12, zero-load, mirror-ΔP ≤2e-3 — assert ΔP not ṁ, duty
±2%); byte-identical rerun per backend incl. 1-vs-N-thread; GPU-vs-CPU cross-backend
|ΔT|∞ ≤1e-3 K + duty/ṁ ≤0.05% (toleranced, explicitly not byte); Picard is the shipped
scheme, no Anderson criterion exists; perf smoke 1 mm ≤5 s, 0.5 mm ≤25 s warm-started, GPU
not slower than CPU at 0.5 mm; E2E web-saved design opens natively, solves, renders,
matches within gates.

**Effort ≈ 23.5 agent-days** + 1 d for the golden exporter (web repo). Sequencing: N3.0 →
{N3.1a ∥ N3.1b ∥ N3.3} → N3.2; N4.1 ∥ N4.2 after the exporter + N2.x; N4.3 after
N4.1+N4.2+N3.3; **N4.4 parallel with N4.2/N4.3 against a synthetic-field generator** (20-line
analytic-T kernel) so viz never blocks on the solver. Mentor priority: N4.3 > N4.4 > N3.0.

### Cross-track reconciliations (conflicts resolved between the three panel designs)

1. **Golden encoding:** plain JSON number arrays everywhere (NO base64) — shortest
   round-trip doubles survive V8→nlohmann/strtod bit-exactly, and the TS byte-gate needs
   stable text. Fixture weight (~2 MB) accepted with `.gitattributes -diff`.
2. **Golden directory naming unified:** `validation/golden/cases|expected/` = system-level
   ledger (M10.1); `validation/golden/modules/<module>/` = per-module E1 port-parity
   fixtures, produced by `scripts/export-e1-goldens.mjs` — scheduled as **M10.4** (F spec /
   S impl, 1 d, after M10.1 since it reuses the canonicalizer; blocks N4.1/N4.2, not
   Gate C1).
3. **Design file version:** M11 bumps serializeDesign to **v4** (adds LineSpec.segments;
   loaders accept 1–4). Native N1.1/N3.1 therefore targets **v4** (accept 1–4, emit 4) —
   not v3 as the older Track C text says. Older builds degrade segments→lumped via
   sanitization (accepted round-trip loss).
4. **fp flags:** GCC `-ffp-contract=off`, MSVC `/fp:precise` + `#pragma fp_contract(off)`
   forced-include, + the contraction-canary ctest — adopted repo-wide for native engine
   targets from N0.2 day one.

## Amendment 2 to docs/PLAN-E1-native.md (committed as the first act of execution)

Exact replacement wording for the drifted Track C text:

1. **N0.1** → *"✅ DONE 2026-07-05 (GO — docs/research/vulkan-f64-probe.md): shaderFloat64
   exercised, f64 SAXPY 1 ULP, tree-order dot 7.5e-15, byte-identical cross-process, 333 GB/s.
   Its dynamic-loader + fixed-shape no-atomics tree-reduction pattern is the binding blueprint
   for N1.3."*
2. **N0.2 "MSVC CI"** → CI matrix per D-N2 (MSVC portability gate + pinned-GCC local-parity
   job; local dev = vendored w64devkit, the only compiler on the box; GPU tests
   local-scripted).
3. **Decision 8 allowlist** → append BSL-1.0 (msgpack-c via CoolProp); Eigen MPL-2.0 flagged +
   acknowledged + `EIGEN_MPL2_ONLY`.
4. **N4.3** → *"1:1 port of the proven TS scheme — fixed point on the wall-temperature field
   with full Picard steps (ω=1; lagged-E map self-contractive, measured gain 0.6–0.83), growth
   safeguard (2 consecutive ‖f‖∞ increases → 0.25 step), duty under-relax ω=0.5, E/S lag from
   the raw last extraction, flow split warm-started; gate walls <0.05 K AND duty totals <1%.
   Anderson(3) demoted to an optional flag-gated experiment (default OFF; Picard is its
   mandatory fallback and golden reference). N1/N2 contracts must not bake in AA assumptions
   (no mixing-history plumbing)."*
5. **Gate C2** → *"Picard (ω=1, safeguarded) matches the TS E1 outer-iteration trajectory on
   the sample plate within ±1 outer and reaches the TS fixed point within golden tolerance;
   the manufactured contraction case converges ≤ 12 outers. AA, if flag-enabled, must
   reproduce the same fixed point ±1e-3 K — never a gate."*
6. **Sequencing item 3** → native develops on a side branch immediately; `web-classic` cut
   after M10/M11 land; side branch rebases onto the cut SHA and merges as the first native
   commit on main.
7. **Verification bullet** → native CI = MSVC compile+ctest (portability) + pinned-GCC
   compile+ctest+goldens (local parity); GPU gates via `run-gpu-gates.ps1` on the 6800M with
   committed reports.
8. **N2.1** → native SatTable builder parameterized, default n=128 to mirror TS knot-for-knot
   (minimizes N4.2 parity noise); 256-pt FluidTables + vapor h(P,T) subgrid stays the native
   CHT-lane format.
9. **Gate C1** → warning-set identity = order-normalized multiset of (code, severity); message
   text report-only; parity comparator ignores provenance.backend/engineVersion.
10. **N4.2 module list** → "(satTable-interp / correlations / wallFlux / hField / march /
    flowSplit)"; couple belongs wholly to N4.3.
11. **N3.1** → append: design model + sanitizers come from N1.1 (document-preserving save,
    design v4); STL import = the stl.ts parser port pulled forward from N4.1; prerequisite
    N3.0 unifies the N1.3 compute device with a present-capable graphics queue.
12. **N4.4** → append the zero-copy definition + v1 scope (slice plane + surface-voxel
    overlays at web parity + probe; raymarch deferred).
13. **validation-tiering.md** → provenance note "§6 milestone numbering is historical;
    PLAN-E1-native Track A/B numbering governs"; §4.2 flow-split row marked superseded by
    shipped flowSplit.ts constants; §2's `'native-sidecar'`/`SIDECAR_GATES` → `'native'`/
    `NATIVE_GATES`; §D4 note that shipped outer gates (0.05 K / 1% / cap min(30,max(2,
    spec??12))) are authoritative.
14. **superseded-e2-native-program.md** → SUPERSEDED banners on §4.5 (Anderson outer loop; damped-Newton
    flow split) and §2.4 (`ChtSteadyInput.outer.andersonDepth` retired to the experimental
    flag; shipped `ChannelBins` authoritative).
15. **M11.1 wording** → "routeMath legs + writeback per-leg segment emission (routeSync
    unchanged — it already flows through deriveLineSpec/lineSpecEquals)".
16. **`scripts/parity-report.mjs`** (tiering §3) → deferred to the native phase;
    `generate-goldens.mjs --check` covers the single-backend need, `apps/cryoparity` is the
    cross-backend ledger CLI.
17. **STALE CODE HEADERS (fix before N4.3 briefs are written — small [S] item):**
    `src/engine/plate/channels/couple.ts` header still says Anderson(3) "is the scheme the
    native program's coupled CHT (N4.3) specifies", contradicting the code below it;
    `src/engine/plate/channels/hField.ts` header has the same stale reference. Reword both to
    state the safeguarded Picard scheme IS the native golden reference.

## Program sequencing & effort rollup

```
main:            M10.1 ∥ M10.2 → M10.3/M10.4 → (M11.1 → M11.2 → M11.3 ∥ M11.4) → tag v2.2
                                     [M10 ∥ M11 fully parallel — zero file overlap, verified]
side branch:     N0.2 scaffold → N1.1 → (N1.2 ∥ N1.3) → N2.1 → N2.2        [starts day one]
bifurcation:     v2.2 tagged → N0.3 web-classic cut → native branch rebases + merges to main
native (cont.):  Gate C1 hardening → N3.0 → {N3.1a ∥ N3.1b ∥ N3.3} → N3.2
                 N4.1 ∥ N4.2 (after M10.4 goldens) → N4.3 → Gate C2
                 N4.4 ∥ N4.2/N4.3 (synthetic-field generator; never blocks on solver)
```

| Chunk | Effort (agent-days) |
|---|---|
| Track A/B close-out (M10.1–4 + M11 + npm license gate) | ≈ 10 (8–11.5) |
| Native foundation N0.2–N2.2 + C1 hardening | ≈ 20 (17–24) |
| Native app N3.0–N4.4 | ≈ 23.5 |
| **Total v3.0-alpha** | **≈ 53 (48–60)** |

Honest note: this is above the "35–45" ballpark quoted when the horizon was chosen — the
detailed designs surfaced N3.0/N3.3/M10.4 as real sub-milestones and priced the golden
machinery honestly. The parallel side-branch structure keeps wall-clock well under the
serial sum; natural pause points exist at v2.2-tagged, Gate C1, and Gate C2 if scope needs a
re-cut mid-flight.

Never parallel: contract files ([F] serializes types.ts/appStore.ts — M11.1 has no M10
contention); `validation/golden/` case list (M10.1 → M10.4 → M11.4's segmented golden,
serialized). Mentor budget priority (global): N4.3 > N1.3 > M11.2 > N2.2(loopModel/
singleStage) > N4.4 > CoolProp-under-GCC16 > M11.4-S4 > loadEngine.mjs.

Tiering (standing protocol, revised this round): acceptance tests handed to executors up
front. Escalation ladder: **[S] stuck (2 attempts) → [O] advisor → still stuck → [F]
mentor; [O] stuck (2 attempts) → [F] mentor directly.** Contract files + dependency
installs remain [F]-only. Re-tiered to [O with F review] per Decision 3: M10.1/M10.2 specs,
M11.2, N1.2 PCG, N1.3 GPU CG engine, N2.2 solverUtils. N4.3 and the N1.3 kernels stay [F].

## Verification

- **v2.2 (Track A/B):** full CI green (typecheck, oxlint, ~642+new tests, build, bundle,
  npm license gate); `goldens:check` is a no-op on clean HEAD twice in a row (regeneration
  determinism); bench synthetic trio yields pass / pass-with-bias / fail exactly; M11 suite
  S1–S13 green incl. 1-seg byte-identity (Object.is), N-seg≡lumped ≤1e-12,
  no-segments byte-identity, segmented-solve determinism; perf smoke <5 s.
- **Bifurcation:** `web-classic` builds + full test suite green standalone at the cut SHA;
  README provenance stamp present; branch protected; first native commit on main postdates
  `web-classic-base`; license gates green on both trees.
- **Gate C1 (native truth backend):** checklist in the foundation section — three presets
  green ×3 consecutive CI runs; conduction + cycle golden parity within NATIVE_GATES;
  byte-identity (CPU thread-count invariance + rerun; GPU in-/cross-process); GPU ≤2 ms/iter
  @500k with committed report; props parity <0.1%.
- **Gate C2 (native CHT lab):** amended checklist in the application section — bit-exact
  geometry ports, toleranced numerics ports per module table on BOTH compilers, coupled-solve
  trajectory parity, invariants re-derived natively, no Anderson criterion.
- **E2E (v3.0-alpha exit):** a design built in the web 2D builder (v4 file) opens in the
  native app, CHT solve runs on GPU-f64, field renders zero-copy with all four overlays +
  slice + probe, results match the web app within gates; screenshot pair reviewed by user;
  save from native reopens in web with untouched sections byte-preserved.
- **Environment discipline:** browser-side verification of the web app continues to require
  a clean single-instance dev server (restart before verifying — multi-instance HMR realm
  splits produce false failures; recurring session pattern).

## Top risks (rollup — full tables in the panel designs)

| Risk | Mitigation |
|---|---|
| GCC/MSVC libm drift breaks module goldens | gates pre-sized to libm reality; fp-contract off + canary; both compilers from day one; single-module widening only with [F] sign-off |
| CoolProp 6.6 under GCC 16 / MSVC 2022 | warnings-off third_party, `third_party/patches/`, worst case trimmed vendor drop |
| GPU sync bug masquerading as nondeterminism | probe's proven submit/fence pattern; bit-compare rerun test from day one; no local validation layers — SDK session only if a bug bites |
| Tolerance-exit iteration-count flips cross-compiler | golden generator margin rules (≥1% warning thresholds, 0.9×tol split exit, cap-edge screening); documented fallback gates |
| V8 Math-fn drift vs byte-goldens on Node bumps | fixture records nodeMajor; CI pins Node 22; regenerate-with-review procedure documented |
| loadEngine.mjs (Vite 8 module-runner API) | staged fallbacks: ssrLoadModule → tsx devDep ([F]-approved install) |
| Stale Anderson wording misleads executors | Amendment 2 items 14/17 land BEFORE N4.3 briefs; briefs link only shipped code + this plan |
| RDNA2-only validation (no NVIDIA box) | per-device byte + CPU-parity tolerance gates are vendor-portable; viz render shaders avoid f64; NVIDIA deferred + release-noted |
| No GPU in CI | compile-only in CI + mandatory committed local gate report for PRs touching shaders/vk |
| Effort overrun vs quoted ballpark | pause points at v2.2 / Gate C1 / Gate C2; N4.4 raymarch + bench predict-mode + AA experiment all pre-marked droppable |

## Kickoff order (on approval)

1. Amendment 2 commit (all 17 items — includes the couple.ts/hField.ts stale-header fixes)
   + task-board update (split M10.4 out; re-scope task #17 to N0.2/N0.3 only since N0.1 is
   done; add N3.0/N3.3 sub-items to #20).
2. Launch parallel fleets: **Fleet A** (main): M10.1 [O spec+impl, F reviews
   gates/tolerances] ∥ M10.2 [O spec+impl, F reviews verdict bands] ∥ license gate [S].
   **Fleet B** (side branch `native/scaffold`): N0.2 vendor drop [S] + CoolProp CMake
   [O ⚠] + skeleton [S, F review].
3. M11.1 [F] once M10 fleets are running (contract serialization is with [F] anyway).
4. Re-arm the /loop heartbeat when the first multi-agent fleet launches.
