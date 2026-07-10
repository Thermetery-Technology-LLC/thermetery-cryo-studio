# Cryo Studio — E6 Kickoff: Inverse HVAC System Identification

Status: STUB — split out of the E5 kickoff 2026-07-10, where it was briefly drafted as
milestone δ. E5 is contact resistance; this is its own workstream, per the
one-epic-per-`PLAN-En-kickoff.md` convention (`PLAN-v2.md` epic ledger). Not yet scoped to
milestones or decisions of record — the notes below are the verified input for that scoping
pass. Greek phase tags (per the E5 naming note) will be assigned when milestones are cut.

## What E6 is

Estimate refrigerant charge, capillary-tube length, and other parameters of an existing,
working HVAC system from field measurements — the inverse of the forward cycle solver
(`src/engine/cycle/`). The plate-side inverse (solve-for-allowable-power under a Tj limit) is
NOT this epic: it ships as E5's γ.

## Scoping notes (verified 2026-07-10 against the engine)

- **Charge falls out almost for free.** `computeCharge()` (`src/engine/cycle/charge.ts`) is
  already a forward decoration on the converged cycle state — the solver never reads commanded
  charge (`LoopSpec.refrigerantCharge` rides the spec unused by the cycle solve). So "estimate
  the charge" reduces to: fit the forward model to the measured operating point, then read the
  implied inventory off the converged state. No new physics; the work is the fitting wrapper
  and the measurement contract.
- **Cap-tube length inverts in closed form but with brutal error bars.** The Wolf–Pate-class
  correlation (`src/engine/cycle/captube.ts`) has ṁ ∝ (L/D)^−0.48 at ±25% accuracy; inverting
  for L raises the error to the ^(1/0.48) ≈ ^2 power — roughly ±50–60% on length. A point
  estimate would be misleading; the deliverable must be an interval, and this kickoff must
  decide whether that interval is still useful before committing.
- **Identifiability is the real design problem.** N measurements support at most ~N fitted
  parameters, and compressor volumetric-efficiency slope, HX UA values, and cap-tube geometry
  trade off against each other. Milestones can't be cut until we pick, per measurement set,
  which parameters are fitted vs. required as known inputs.
- **Precedent**: the flooded charge→level inverse (`FloodedPoolSpec.chargeInverse`, shipped in
  E4 — `docs/PLAN-E4-kickoff.md`) is a well-posed single-unknown inverse; this is its
  multi-parameter generalization.

## Open questions (answer before milestones are cut)

- **Q-E6-1 Measurement contract**: which of suction/discharge pressure, superheat, subcool,
  compressor power draw, and medium-side temperatures/flows must the user supply, and which
  are optional? This bounds everything else.
- **Q-E6-2 Fitted vs. known**: per measurement set, which parameters are estimated and which
  must be declared (compressor displacement/efficiency map, HX UAs, line geometry)?
- **Q-E6-3 Interval usefulness**: is ±50–60% on cap-tube length actionable for the target
  user, or does that deliverable need a better correlation or bench calibration first
  (calibration-factor policy: `docs/validation.md`)?
- **Q-E6-4 Fitting machinery**: a least-squares wrapper over forward `solveSystem` calls, or
  something that reuses the existing damped-Newton/FD-Jacobian infrastructure directly?

## Out of scope (for the eventual v1)

Fault diagnosis (leak detection, compressor wear trending) and transient/pull-down
identification — this epic targets steady-state parameter estimation of a *working* system
against the existing steady-state cycle model.
