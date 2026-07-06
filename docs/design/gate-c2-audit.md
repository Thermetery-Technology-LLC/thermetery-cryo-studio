# Gate C2 (numerical) — independent adversarial audit + closure record

> **Verdict: Gate C2 (NUMERICAL) PASSED.** The native cold-plate CHT lab reproduces the web E1
> engine at engineering precision on CPU-f64 and GPU-f64. N4.4 zero-copy field visualization and
> the E2E "web-saved design opens/solves/renders natively" clause are **legitimately deferred to
> N3** (they require the ImGui shell) and are out of the numerical-Gate-C2 scope — they do NOT
> count against this verdict.
>
> Method: not self-report. An independent 5-auditor adversarial workflow (`gate-c2-audit`, Opus,
> high-effort) re-derived every criterion from the committed artifacts — most importantly the
> first independent audit of `couple.cpp` (the moat, authored [F] by the orchestrator). It
> returned **PASS_WITH_CAVEATS** with the solver-math moat verified faithful and **5
> gameability/named-requirement blockers** (none a faithfulness defect). All 5 were closed
> (commit `a2e35e2` + `0a8865b`); verdict upgraded to PASSED.

## Moat verified: couple.cpp is a faithful 1:1 port of couple.ts (e1-0.1.0)

The couple-faithfulness auditor read both files side by side and confirmed byte-for-byte
equivalence of the solver math: OMEGA_Q 0.5, PICARD_OMEGA 1.0, SAFEGUARD_OMEGA 0.25, W_TOL_K 0.05,
Q_TOL_REL 0.01 (with the `max(|prev|, 0.02·max(appliedPower,1))` denominator), LADDER_TOL 1e-5,
FINAL_TOL 1e-6; the damped-Picard growth-safeguard block including ordering and the streak reset;
**the E/S lag reads the RAW previous extraction while the march reads the relaxed duty** (the
convergence-war invariant); the duty under-relax; cap `min(30,max(2,spec.maxOuter??12))`;
best-iterate fallback + CHANNEL_OUTER_NOT_CONVERGED; the CG ladder → final polish warm-started from
the accepted iterate; sampleWall/extractDuty/buildRobin/evalG structure; final duty re-extraction;
audit + provenance assembly. The `ConductionBackend` substitution (couple.cpp) for the free
`solveConduction` (couple.ts) is behavior-equivalent (same assembly, same problem shape,
`initialT` warm start, default 5000 iters). Only cosmetic divergences (integer-division progress
percentage; omitted `E1_DEBUG` console log) — neither touches the solve or any gated surface.

## Criteria

| # | Gate C2 numerical criterion | Result | Evidence |
|---|---|---|---|
| 1 | E1 module goldens green on BOTH toolchains | **PASS** | 10 module ctests (stl/voxelize/label/geodesic/satTable/correlations/wallFlux/march/hField/flowSplit) `cpu;plate`, GCC local + MSVC CI (`native-msvc` runs `ctest -LE gpu`). Each module adversarially audited CLEAN. |
| 2 | Coupled CPU-conduction solve matches TS trajectory | **PASS** | `plate::couple` — per-outer `{evalIndex, cgIterations}` EXACT, `fNorm`/`qRes` ≤1e-6, final T @200 idx \|ΔT\|∞ ≤1e-4 K, FULL per-channel ChannelResult + per-bin h/x/P/Tf/qpp/s ≤1e-6 (1e-9 geom), audits/warnings/wettedArea/solIterations. Both cases (synthetic converged; r134a non-converged + dryout). |
| 3 | Physical invariants natively re-derived | **PASS** | `plate::couple_invariants` — mass Σṁ=ṁ_total ≤1e-12; zero-load T≡Tcoolant + duty≈0; mirror common-ΔP ≤2e-3 + duty ±5% + total 200W ±2%; energy closure fluid-side duty→300W ±2% **and conduction-side Qout→300W <1%**. |
| 4 | Byte-identical rerun per backend | **PASS** | CPU: `plate::couple` reruns byte-identical **and** re-derives 1-thread-vs-8-thread byte-identity of the WHOLE outer loop. GPU: `gpu::plate_couple_parity` reruns couple(GPU) same-device byte-identical. |
| 5 | GPU-vs-CPU cross-backend parity (toleranced, never byte) | **PASS** | RX 6800M: r134a \|ΔT\|∞ 2.83e-4 K, duty 7.7e-6, ṁ 6.4e-6; synthetic 2.47e-4 K — all ≪ gate (1e-3 K / 5e-4). Outer counts identical (12/12, 11/11) ⇒ backend-invariant fixed point. Cannot be gamed by silent CPU fallback (degraded → kind()="cpu" → SKIP). |
| 6 | No Anderson criterion | **PASS (N/A)** | Anderson(3) not implemented; the safeguarded Picard is the shipped scheme and its own golden reference (Amendment 2). |
| 7 | Perf: 1mm ≤5s / 0.5mm ≤25s / GPU not slower @0.5mm | **PASS** | 1mm couple solve 4.76 s; **0.5mm (230k cells) GPU 3.51 s vs CPU 18.02 s** — GPU 5.1× faster, both <25 s. |
| 8 | couple.cpp faithful to couple.ts (the moat) | **PASS** | Independent line-by-line audit (above) — solver math byte-for-byte; only cosmetic divergences. |
| 9 | 3 consecutive green matrix runs (build + native-gcc + native-msvc) | **PASS** | **4 consecutive green: `dc76796`, `a242427`, `f7ee62d`, `0a8865b` (CI run 28761729876)** — the last carries all 5 blocker fixes. `couple_test` (label `cpu`) runs in the MSVC job, so the coupled solve is verified on both compilers, not just local GCC. |

## The 5 audit blockers — all closed

1. **Case-count floor (gameability).** `couple_test`/`couple_gpu_parity` now FAIL if <2 golden
   cases are present (a deleted r134a fixture previously dropped the entire non-converged/dryout
   regime with a green pass). Fixed `a2e35e2`.
2. **Couple-level CPU 1-vs-N-thread byte-identity.** Was only *inherited* from N1.2 bare
   conduction; now explicitly re-derived for the ~12-solve outer loop + CPU marches/reductions via
   an optional `CoupleArgs.threadCount` (result byte-identical per D-N5; the field only lets the
   gate vary it). Fixed `a2e35e2`.
3. **GPU same-device self-rerun byte-identity.** `couple_gpu_parity` now reruns couple(GPU) and
   memcmps the field (design §3.3 per-backend byte gate). Fixed `a2e35e2`.
4. **0.5mm perf + GPU-not-slower.** An explicitly-named Gate C2 item with no prior artifact; now a
   local-only 0.5mm GPU-vs-CPU solve — GPU 3.51 s vs CPU 18.02 s, both <25 s. Fixed `a2e35e2`.
5. **Invariants robustness.** Guarded the `exitQuality` optional deref (was UB on superheat) and
   restored the conduction-side energy balance (`Qout` over the accepted Robin set → 300 W <1%,
   the TS `energyBalance.relError` the earlier port had dropped). Fixed `a2e35e2`.

Non-blocking residuals (documented, verified-correct code): fixture-coverage gaps for the
superheated-exit / non-null-dryoutS branches (no committed golden exercises them; the code is
audit-verified faithful); `expected.TFullFieldHash` is inherently un-gateable cross-implementation
(TS vs native T differ by ~1e-6, so a byte digest cannot match — the per-channel duty, summed over
ALL faces, constrains the full field instead). The pre-Gate-C2 hardening pass (`8ca83ef`) already
pinned the correlations/wallFlux/voxelize untested branches with native assertions.

## Deferred to N3 (out of numerical-Gate-C2 scope)

- **N4.4 zero-copy field visualization** — requires the ImGui shell (N3.0 device unification,
  dockable viewport).
- **E2E: web-saved design opens/solves/renders natively, matches within gates** — requires the
  native app shell (N3.1 design I/O) + the viewport.

Both are gated by N3 (task #20, pending) and are the correct place for them; the numerical truth
backend they render is complete and verified here.

## Bottom line

The numerical spine of Gate C2 is sound and independently verified: `couple.cpp` is a
source-confirmed faithful 1:1 port of `couple.ts` (the moat is intact), the trajectory/final-state
gate loads real committed goldens with exact iteration gating and tight toleranced fields down to
the per-bin arrays, the invariants are physically grounded and non-vacuous, the GPU cross-backend
parity cannot be gamed by a silent fallback, and byte-determinism is re-derived at the
couple-orchestrator level for both thread count (CPU) and same-device rerun (GPU). All five
adversarial blockers are closed. **Gate C2 (numerical) is PASSED**; visualization and E2E proceed
in N3.
