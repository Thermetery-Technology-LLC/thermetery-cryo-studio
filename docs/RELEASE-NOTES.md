# Release notes

This file is the release-lane PROSE ledger: user-facing behavior changes per release, newest
first. `scripts/native/release.ps1`'s `RELEASE.json` `notes` field and the `gh release` notes
remain infra-static (packaging/versioning metadata, not a changelog); this file is where a change
that alters what a user sees or gets — a new result, a different number for an existing design, a
badge swap — gets recorded in prose, so anyone updating release tooling or writing release
copy has a single place to read from.

## Unreleased

- **Jet impingement can now raise the CHF ceiling of a flooded pool, opt-in, inside the jet
  footprint only (E12 tier 1, BOTH builds — web and native; no engine-version bump, see below).**
  **This is an ENGINE-API capability in this release: there is no authoring surface for it yet.**
  A caller of the plate/coupled engine API can attach a jet array to a flooded-pool spec
  (`flooded.jet`: jet count, nozzle diameter, pitch, standoff, target rect, and either nozzle
  velocity or array-total volumetric flow). No design-file key, no UI control and no CLI input
  reads one — wiring an authoring surface is a follow-up lane, not part of this release. Where the
  jets land, the reported peak-flux-to-CHF margin is measured against a **jet-informed ceiling**
  instead of the plain flat-plate Zuber value — on the reference rig that lifts the CHF-limited
  allowable power from 114 W to 239 W at 1 m/s (×2.09), and on a coupled rig from 96 W to 243 W
  (×2.53), with the binding constraint still reported as `chf`. **Runs without a jet block are
  byte-identical to before** — every existing golden case and every jet-absent population is
  unchanged, proven leg by leg against the previous release point.
  What moves and what does not: the jet raises a **ceiling**, never a duty and never the
  boiling closure, so at the same power the temperature field, Tmax, base temperature and Rjc are
  bit-for-bit what they were — only the margin percentage and any CHF-limited solve-for answer
  change. The credit is **clamped at 3.0×** and the clamp is real machinery, not a safety belt:
  above roughly 2 m/s it binds on essentially every geometry, and when it does the result says so
  (`jet CHF: multiplier clamped to the 3.00x cap (correlation gave 3.57x) — the ceiling claim is
  the cap, not the correlation value`). Symmetrically, a weak array whose correlation value falls
  BELOW 1.0 is **floored at 1.0 and says so** — a jet never lowers the ceiling. The credit **dies
  with standoff**: it fades as the nozzle is pulled back and is withdrawn entirely at
  min(30 mm, 25 nozzle diameters), where the literature says a submerged jet behaves like plain
  pool boiling. Out-of-envelope inputs **clamp and warn, never extrapolate**;
  at this product's pool pressures the correlation is being transferred about 2–3× outside its
  fitted liquid-to-vapour density ratio, so a jet-enabled run carries a standing `±30–50 %`
  uncertainty disclosure on the ceiling — and a standing **configuration** disclosure besides: the
  correlation is fitted entirely on CONFINED jets, this product's jet is unconfined in an open
  pool, and the literature identifies confined jets as the highest-CHF configuration, so the
  transfer is in the optimistic direction and is not quantified. Those two disclosures are now
  **two separate rows**: the ±30–50 % band belongs to the fitted-database transfer and never
  described the confinement one, which states its direction and deliberately quotes no number.
  Three limits worth knowing: the
  target rect must **cover the face that actually carries the peak flux** or the credit is a
  measurable no-op; the array must **fit inside that rect**, or the credit is withdrawn outright
  rather than evaluated on a geometry that does not exist; and **fins get no credit and no
  penalty** — a finned plate is still treated as flat here. Two further refusals and one wording
  fix: **nozzles wider than their own pitch are rejected** (the bores would intersect, so the array
  cannot be built — exactly equal is tangent bores and is allowed), a target rect whose edges are
  too large for any grid to index is rejected rather than stamped, and a **floored** credit now
  prints the plain-Zuber margin sentence rather than "the jet-informed ceiling (up to 1.00×)" —
  at 1.00× the effective ceiling IS the plain Zuber ceiling, and the floor is still disclosed on
  its own row. The printed claim stays a threshold check with a jet-informed ceiling, not a burnout
  prediction. Correlation of record: Devahdhanush & Mudawar, *Int. J. Heat Mass Transfer* 169
  (2021) 120857, Eq. (9) (MAE 16.7 %); full provenance, the byte-freeze matrix and the
  solve-for-band re-measure are in
  [`validation/reports/jet-chf-tier1-5dda2d6.txt`](../validation/reports/jet-chf-tier1-5dda2d6.txt).
  No engine-version bump is owed: the feature is opt-in and moves nothing a saved design could
  already express.

- **CHF-limited solve-for-power answers arrive in roughly two-thirds the solves; the reported
  allowable power lands conservatively within the pool model's own CHF-margin resolution
  (native-0.3.0 / coupled-0.9.0, BOTH builds — web and native).** A solve-for search whose
  binding constraint is pool burnout (bindingConstraint "chf") now stops once the bracket's
  peak-flux-to-CHF ratio is resolved to 0.5 % — the finest distinction the flooded pool closure
  actually resolves — instead of grinding the power bracket to a 1e-4-relative width against the
  closure's own noise. A design saved before this change can report a slightly SMALLER allowable
  power — the 0.5 % band bounds the CHF *ratio*; the power movement scales as band divided by the
  rig's ratio-vs-power slope (measured ≈ 1.09–1.13 on the committed rigs, so ~0.45 % in power
  there; e.g. the r1150 reference case moves 367.04 → 365.63 W, its landing at 99.56 % of Zuber
  CHF) — and a smaller `solves` count (17 → 11 on that case). The landing is
  always on the feasible side: the returned solve's CHF ratio sits strictly below 100 %.
  Junction-bound, loop-bound, film-boiling, non-pool solve-for, and every forward run are
  byte-unchanged. Wall clock on the committed CHF rigs: −35 % (plate synthetic), −38 %
  (r1150), −7 % (coupled CHF, cycle-solve dominated).

- **Solve-for-power answers arrive with fewer solves; reported numbers move within the model's
  own resolution (R1, coupled-0.8.1 / native-0.2.0).** The From-cycle (coupled) solve-for no
  longer re-runs its final verification solve — the returned result IS the probe that
  established feasibility (byte-identical by construction since the coupled-0.7.2 remediation) —
  and its bracket starts from the already-certified loop-ceiling probe instead of re-probing it,
  probing the turndown floor only when the authored power is infeasible. A design saved before
  this change can report a slightly different allowable power (observed ~1e-5 relative on the
  reference rigs — inside the pool closure's 0.05 K resolution) and a smaller `solves` count
  (which now counts solves actually run). Flooded plate-local solve-for (manual pool) with a
  junction-bound limit converges in roughly half the probes via value-informed probing plus a
  resolution exit at the pool closure's own 0.05 K wall tolerance; its answer lands feasible-side
  within that band — **native desktop only**: the browser build's plate-local controller keeps its
  pure midpoint search (the coupled From-cycle improvements apply to both builds). CHF-bound
  searches, non-pool solve-for, forward runs, and every plain solve are unchanged. Wall clock on
  the 0.5 mm coupled solve-for recipe: −20 %.

- **SLHX approximation wording follows the RP-948 evidence state.** The native
  `CAPTUBE_HX_APPROX` message now says that RP-948 recalibration is pending held-out
  qualification, rather than saying measured data is unavailable. The shipped UA′ remains
  1.5 W/(K m); this change does not alter cycle results.

## 0.8.0 — 2026-07-28 (`fbbb33f`)

- **Cap-tube suction-line HX effectiveness model is live (native-only, E10, D-E10-6).** Designs
  saved with a cap-tube heat-exchange length (`lengthHX > 0`) under builds that carried the inert
  `CAPTUBE_HX_UNMODELED` badge WILL produce different numbers now that the ε-NTU model is live —
  this is exactly what that badge said would happen ("recorded but not yet modeled"). Designs
  without `lengthHX` (absent) stay byte-identical; no engine-version bump is owed for this change.
  Results with the model active carry the `CAPTUBE_HX_APPROX` (Info) badge in place of the retired
  `CAPTUBE_HX_UNMODELED`, and surface `qSuctionHX` plus both superheat readings (compressor-inlet
  and evaporator-outlet) so the two move in the directions the model predicts. A new
  `SUCTION_WET_VAPOR` (Warning) badge can appear when reverse transfer cools the compressor inlet
  below the dew line (pathological subcool-exceeds-lift configurations, E10γ). See
  [`docs/PLAN-E10-kickoff.md`](PLAN-E10-kickoff.md) (D-E10-6) and
  [`docs/design/e10-slhx-status.md`](design/e10-slhx-status.md) for the full record.
