# E19 α: choices for the lead

Companion to `/home/jiachengliu/e19-scratch/alpha/a1-plan.md`, revision 2 (section numbers refer
to it; the first draft's version of this file is `a1-open-choices-v1.md`). Each item gives the
recommendation and what it costs. Machine-time figures are estimates for the 20-core aarch64
machine (plan 6.5, arithmetic in `scratch/cost-v2.txt`); none is measured. "T1" means one thread
for the solver pools and the library's host passes (`CRYO_HOST_THREADS=1`).

1. **Where the spike lives.** Recommended: `native/spikes/e19_alpha/` on branch
   `agent/e19/e19.a1-prototype` from the default-cap commit, built only with
   `-DCRYO_BUILD_E19_SPIKE=ON` (a five-line option block in `native/CMakeLists.txt`), never merged,
   no pull request; pushed only if the owner wants the code on record. Cost: none to the battery.
   Alternative: keep the code outside the repository; that makes the Windows repeat harder (a
   separate checkout and CMake project).

2. **What "above 600,000 cells" counts, and whether anything is exempt.** Recommended: total grid
   cells, with no exemption: every 1/3 and 1/4 mm run and every `bore cpm 4` run, including the
   calibration runs C17 and C18, P3 (both variants) and the V4/V7 check at `bore cpm 4` (23 labels
   before re-runs). The smoke ctest uses V4 at cpm 2 and 3 only, so it stays below 600,000.
   Alternatives: (a) "runs whose outputs are α measurements, above 600,000 total cells", which
   exempts C17, C18 and the cpm-4 checks and saves about 12 h of R1 machine time; the plan does not
   take this on its own authority. (b) Fluid unknowns: no flow run qualifies (largest 587,776) and
   only S1 to S4 do (2.48 million solid unknowns); it saves most of the cost but leaves the 1/4 mm
   flows, whose Poisson runs on a 3.07-million-cell grid, without a repeat check.

3. **Repeat-protocol coverage.** The literal protocol (R1, 10 + 10 on all 23 labels) costs 69 to
   851 h serially (central 243 h, about 10 days, up to about 5 weeks) and 27 to 379 h with the
   one-thread repeats packed eight-wide (central 102 h, about 4 days, up to 16 days). Every 1/4 mm
   serpentine flow that runs to the 3,000-step cap adds 77 to 205 h packed. Recommended: R2. 10 + 10
   full on S1, S3 (the 2.48-million-unknown conduction, closest to the recorded 1.84-million-cell
   variation) and F3; for the four 1/4 mm serpentine flows (M2c, F6 = M3c, M4c, M5c) 10 + 10
   truncated at 100 pseudo-steps (`--max-steps 100`, comparing `result.json`, `history.tsv` and the
   step-100 `field.bin`) plus the full one-thread and default-width pair compared byte for byte;
   3 + 3 full elsewhere; any difference anywhere promotes that label to full 10 + 10 and stops α.
   Cost: 42 to 302 h serial (central 113 h), 18 to 168 h packed (central 55 h, about 2.3 days); a
   capped 1/4 mm flow adds only its full pair (20 to 47 h). The truncated repeats are a deviation
   from the kickoff the lead accepts or refuses: they exercise every kernel, but miss a variation
   that appears only after step 100. R3 (10 + 10 full on S1, truncated plus full pair on F6, 2 + 2
   elsewhere): 11 to 133 h packed, central 39 h.

4. **Packed concurrent byte-check repeats.** Recommended: yes. For every label the first
   one-thread and the first default-width run go alone (timing evidence, `load.txt` kept); all
   remaining one-thread repeats of all labels share one 8-wide queue (each with
   `CRYO_HOST_THREADS=1`), byte evidence only; the default-width repeats run one at a time. Cost:
   none; it roughly halves R1 and R2 (each packed run is assumed 1.75 times slower; memory under
   8 GB).

5. **Pseudo-time step rule.** The kickoff says "a fixed CFL rule" without a number; the duct
   analysis (plan 2.10) says the best step does not scale with `\Delta x`, so a fixed CFL number costs
   more steps at 1/4 mm. Recommended: build step B12 calibrates both `\Delta\tau = C\frac{\Delta x}{U_b}` and
   `\Delta\tau = c\frac{\rho D_h^2}{\mu}` (18 runs, about 0.5 to 2.5 hours at the default width, C17 and C18
   then repeated per item 3) and freezes the one with the least work weighted by the measured ns per cell-iteration
   of BP1 and BB1 (built first, in B11), ties within 5 % to the CFL rule; the lead confirms before a2
   starts. The choice carries into δ. A larger step converges faster but makes a damped unsteadiness
   more likely to be missed (item 16).

6. **Energy deferred correction in the seam.** Recommended for the a3 record: converged inside every
   fluid-energy evaluation (sweeps to `10^{-10}` K), so the measured contraction belongs to the seam
   alone. Add one information run with the correction lagged in the outer loop (the cheaper form) at
   1/2 mm only (S5L), outside the repeat protocol. The envelope runs (item 18) use the converged form
   with sweeps to `10^{-8}` K. Cost: one run of 0.2 to 10 minutes.

7. **Extra seam runs.** Recommended: yes to S5-S8 (the four a3 variants at 1/2 mm, the `\Delta x` trend
   of the contraction factor) and S9-S10 (TW-R01 on the parallel plate, the plate G7 names, with the
   Robin list grouped by channel as production builds it). Cost: about 1 to 60 minutes in total at
   the default width, none above 600,000 cells.

8. **a4 grid coverage.** Recommended: all four flow steps at all three grids (12 runs, 3 g/s shared
   with a2), because G9 needs the published point at three levels. Cost against 1/2 mm only: 8 more
   runs, of which the four 1/4 mm ones take 8 to 150 minutes each at the default width (more if they
   reach the cap) and carry most of the repeat-protocol cost. Cheaper alternative: 1/2 mm for all
   steps plus 1/3 and 1/4 mm only for the two highest steps that converge at 1/2 mm.

9. **A third re-run for stalls.** The kickoff re-runs a stalled step with pure upwind. Recommended
   addition: a step whose upwind re-run also ends `stalled`, `oscillating` or `cap` is re-run once
   with the limiter at `\Delta\tau/4`, so a pseudo-time artefact is not recorded as unsteadiness. Cost: at
   most one run per such step (up to 2.5 to 9.4 hours at 1/4 mm at the default width if it reaches
   the cap).

10. **Constant fluid properties in the energy prototype.** Recommended: constant `k_f` and `c_p` at
    `T_{in}` (no second table, no CoolProp in the spike). The contraction factors depend on the face
    conductances, which stay exact. Cost: a3 does not see property variation; η and θ do.

11. **Parallel-plate split.** Recommended: equal split, `\dot m_{tot}/8` per bore (identical bores).
    Cost: none for a2; the CFD re-split is an R-L2 item anyway.

12. **Pressure reference.** The steady equations leave the pressure level per bore free with a
    zero-gradient outflow (plan 9, item 3). Recommended for α: shift every reported pressure so the
    extrapolated outflow-face mean is zero. δ must fix the reference in the solver.

13. **Per-phase timing.** Recommended: no clock in the program; the Poisson, momentum, energy and
    solid shares come from iteration counts times the ns per cell-iteration of the bench modes,
    timed by `/usr/bin/time`. Alternative: a driver-level `steady_clock` file outside the compared
    outputs; it bends the "no chrono" rule for little gain.

14. **Windows subset.** Recommended: F1, F3, F4, F6, the envelope run of the published step (D-E19-16
    asks for it on the owner's machine too), S5, BP1-BP3 and P2, once at one thread and once at the
    default width, with the compared outputs checked against Linux (not `admission.json`) and the
    result reported, not gated (D-E19-18). Cost: about 1.5 to 13 hours on the owner's machine at
    this machine's rates (F6 at one thread dominates).

15. **Decision rules the measurements feed** (proposed, for the gate; the owner rules).
    - Envelope (D-E19-16): measured on the `coupled` run of the published step at 1/2 mm (flow plus
      production-stopped seam, one process), never on a flow-only run. D-E19-16 as written pulls in
      the Poisson contingency on any miss. The estimate says the momentum BiCGStab, not the Poisson,
      would be the larger share of a miss, so the Poisson contingency alone would not close it
      (plan 9, item 14). Options: (a) literal: any miss pulls in the Poisson contingency;
      (b) attribute by phase share: a miss pulls in the Poisson contingency when the Poisson is at
      least half of the run's time, and otherwise goes to the owner with the momentum share as
      evidence for γ's line-Jacobi option or a revised envelope; (c) the owner rules the envelope
      figure itself first (its status is Open), then (a) or (b). Recommended: (b), presented with
      (c).
    - Poisson at 1/2 mm: F4's step-0 cold count and warm mean against the derived 2,006, each with
      its tolerance. At 1/3 and 1/4 mm (no envelope; the kickoff leaves the 1/4 mm Poisson question to
      κ): F5 and F6's cold and warm counts and the warm/cold ratio as evidence for κ, with no α
      trigger. (The first draft's "warm mean on F6 above 2,000" is withdrawn: the cold count there is
      about 4,000, so it would fire by construction.)
    - D-E19-7 contingency: any a3 run with `evalsProduction > 30` (that is `kProduction \geq 30`; the
      bootstrap counts as production's first evaluation, `couple.cpp:550-552`), or with no
      `kProduction`.
    - Projection or SIMPLEC: by the P1-P3 work and robustness numbers at equal absolute targets.
    - Fluid-cell cap (D-E19-19): from the measured seconds per fluid cell of the `coupled` runs and
      F4-F6 against the D-E19-16 envelope.

16. **Pseudo-time convergence versus steadiness (new).** Implicit pseudo-time at
    `\Delta\tau \gg 1/\omega` can converge onto an unstable steady branch (plan 2.10, 9 item 13), so the a4
    map shows "pseudo-time convergent", not "steady". Options: (a) record the map as pseudo-time
    convergent and say so, no extra runs; (b) add two time-accurate probes at 1/2 mm (TA1 on the
    candidate step, TA2 on the next step up), `\Delta\tau = 0.05/\omega_{est}`, 4,000 steps, detection
    threshold about `0.025\,\omega` (about 1 s⁻¹ at 2 g/s), 3 to 11 min each at the default width;
    (c) as (b) with `\Delta\tau = 0.2/\omega_{est}` and 1,000 steps (the numerics check's proposal), 4 times
    cheaper, but the integrator then damps every mode growing more slowly than `0.1\,\omega`.
    Recommended: (b), and name the gap at the gate, because a4 fixes VC-1's published point.

17. **Stall detector semantics (new).** The kickoff's fixed-window detector would cut off a steady
    flow that converges slowly (0.5 per 50 steps is 0.986 per step). Options: (a) stop at the first
    window flag (production-like; may record a steady step as unsteady and lower the published
    point); (b) record `firstStallStep`, continue to the cap unless the residual plateaus over two
    windows, classify after the run. Recommended: (b); it reports both labels, so δ can choose its
    detector from evidence. Cost: slow runs go further, up to the 3,000-step cap (at 1/4 mm, 17.5 to
    37.5 h at one thread for a capped run).

18. **The envelope run's form (new).** Recommended: one `coupled` process per flow step (E2, E3,
    E4 at 1/2 mm; the published step's run is the envelope case) with production's acceptance, cap
    30, solid tolerance `10^{-8}` and 5,000 iterations, the kickoff's energy tolerance `10^{-10}`, and
    deferred-correction sweeps converged to `10^{-8}` K inside each evaluation, so one
    `/usr/bin/time` gives the wall time and the peak RSS of the whole run. Alternative (the numerics
    check's form): a flow run plus a separate seam run, envelope = sum of wall times and the larger
    peak RSS; it counts the setup twice. Cost: 1 to 12 minutes each at the default width.

19. **Energy tolerance in a3 (named deviation).** The kickoff's energy BiCGStab tolerance is
    `10^{-10}` relative per evaluation. Recommended: `10^{-12}` in S1-S10, so `fNorm` resolves to the
    `10^{-7}` K measurement floor and the contraction factor is measured over six decades; the
    envelope runs keep `10^{-10}`. Cost: more BiCGStab iterations per evaluation in a3.
