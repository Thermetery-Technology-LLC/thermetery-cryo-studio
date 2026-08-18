# Cryo Studio — E12 Kickoff: Jet-Impingement Effective CHF, Tier 1 (region-local ceiling)

Status: PROPOSED 2026-08-18 (drafted alongside PLAN-v2 Amendment 2026-08-18, its adoption
record). Adoption gate: merge of `feat/jet-chf-tier1`. The first physics epic to raise a
*ceiling* rather than change a closure — the flooded pool keeps its Cooper `h` exactly as
shipped and only the CHF denominator moves, face-locally, inside a declared jet footprint.

## Why

The user asked whether the flooded-pool model implicitly contains jet impingement (a −4.9 °C
landing at 143 % of Zuber CHF looked like an implicitly raised ceiling). It does not: Zuber CHF
lives in a POST-solve diagnostic block (`native/libs/plate/src/flooded.cpp` peak-submerged-face
walk / `src/engine/plate/flooded/index.ts`), `chfRatio = peakQpp / qCHF` is computed after the
temperature field is already solved, and nothing feeds back into the boiling closure. The
−4.9 °C is real math on counterfactual physics: Cooper's `h(q″) ∝ q″^0.67` cannot saturate, so
the model never transitions regimes at all.

The follow-up assessment (physics lens + architecture lens) landed on a feasible, honest,
cheap tier 1. Its pivotal result: **fully-developed nucleate boiling is velocity-insensitive** —
one of the most-replicated findings in the jet-boiling literature (the
Wolf–Incropera–Viskanta synthesis; Ma & Bergles' submerged R-113 jets on chip-scale heaters;
Monde's arrays; and most tellingly Buchanan & Shedd's confined refrigerant jet arrays, whose CHF
correlation literally embeds the same Cooper prefactor `55·pr^0.12·(−log₁₀ pr)^−0.55·M^−0.5`
this engine already uses). A submerged jet does not change the boiling curve at design load; it
extends its ceiling. So "keep Cooper `h`, raise only the CHF threshold" is not half-physics —
it is what the experiments show a jet actually does.

The model boundaries are real but livable and are recorded as scope, not as silence: the
single-phase/partial-boiling region *is* velocity-dependent (matters only at light loads where
nothing binds), the collapse blurs in the last ~20–30 % below CHF (the existing 0.7 warning
threshold conveniently marks where Cooper stops being trustworthy), and no credit can honestly
extend to subcooled feed — which does not apply, since the flooded pool sits at saturation.

## Design of record (the delivered evaluation, carried verbatim as obligations)

- Opt-in **`FloodedJetSpec`** on the flooded-pool config: jet count N, nozzle diameter,
  velocity-or-volumetric-flow, pitch, standoff, target region (a rect on the plate, the
  `HeatSourceRect` geometry convention), plus a **labeled `chfMultiplier` escape hatch** — an
  explicit user override, mutually exclusive with the correlation path, clamped the same.
- Produces a **clamped multiplier (cap 3.0)** applied **face-locally within the jet footprint at
  exactly one seam** — the flooded diagnostic where `chfRatio` is computed (the peak-submerged-
  face walk; per-face effective CHF divisor `M_face · zuberCHF`, `M_face` = the jet multiplier
  inside the footprint and 1 outside). `BurnoutState.chfRatio` stays THE single scalar
  downstream; nothing else in either engine learns about jets.
- **Cooper `h(q″)` is untouched** (the FDNB velocity-insensitivity result above).
- Primary correlation: **Devahdhanush & Mudawar (2021)**, confined/submerged refrigerant jet
  arrays — the closest published configuration to a flooded plate with directed feed; ~17 % MAE
  in-envelope, treated as **±30–50 % transferred** to this product's parameter space.
  Enhancement lands ≈1.3–3× Zuber at 0.5–5 m/s, scaling ≈`Un^0.31–0.47`, decaying with per-jet
  cell size.
- **Mandatory standoff arrival-velocity derate.** A submerged jet ~30 mm off the plate behaves
  like plain pool boiling; the credit must die with standoff, and the die-to-1.0 limit is a
  pinned test, not a comment.
- **Out of envelope: clamp-and-warn, never extrapolate.** House patterns reused verbatim: a
  `cooperRange`-style range warning, plus a **`jetChfApplied`** evaluable-style flag that DROPS
  the credit (multiplier → 1) rather than enforce a bogus bound. It composes with the existing
  `chfEvaluable` guard (D-V4-8) — inevaluable CHF still means "unenforceable", never "enforced
  at a jet-scaled bogus number".
- **Fins: no credit, no penalty.** The literature says jets and fins stack, but only
  geometry-specifically; the check keeps its current flat-plate epistemic status and its
  "fin-tip dryout risk" wording.
- The printed claim stays inside the honesty grammar: *"threshold check with a jet-informed
  ceiling (correlation transfer), not a burnout prediction."*

## Decisions of record (proposed)

- **D-E12-1 One seam, face-local.** The multiplier enters at exactly one place in each engine —
  the flooded post-solve peak walk — as a per-face effective-CHF divisor. No second seam, no
  feedback into the Picard closure, no change to the Robin build, the level ladder, the charge
  inverse, the bath path, or the transient march.
- **D-E12-2 Cooper is out of scope.** No change to `cooperPoolH`, its envelope, or its warning.
  Tier 2 (jet `h` in the single-phase region) is **REJECTED** — see "Epic boundary".
- **D-E12-3 Opt-in, absent ⇒ bit-identical.** No `FloodedJetSpec` ⇒ the jet-absent code path is
  byte-for-byte the shipped path. This is the byte-frozen guarantee the whole arc is gated on
  (SHA matrix vs `main@d260749`), not an aspiration.
- **D-E12-4 The correlation lives in its own module** (`native/libs/plate` next to
  `src/channels/correlations.cpp`, with the web twin under `src/engine/plate/`), with the
  multiplier math isolated in ONE function so provenance, envelope, and the sourced form can be
  audited and swapped in one place.
- **D-E12-5 Clamp-and-warn is the only out-of-envelope behavior.** Cap 3.0; every out-of-range
  input yields multiplier 1.0 + `applied = false` + a warning carrying the reason. The
  correlation is NEVER evaluated outside its fitted envelope.
- **D-E12-6 The escape hatch is labeled, not silent.** `chfMultiplier` bypasses the correlation
  but keeps the same cap and the same `jetChfApplied` labeling, and is mutually exclusive with
  the correlation path. A user override must be visible in the diagnostics, never mistakable for
  a correlation result.
- **D-E12-7 The solve-for exit is inherited, never edited.** See "Composition invariant" below.
  Inheritance is verified BY TEST (allowable power rises; binding stays `chf`; the landing's own
  `chfRatio` lands in-band against the EFFECTIVE ceiling), with zero lines changed in
  `solve_for.cpp` / `solveFor.ts`.
- **D-E12-8 Both-engine bookkeeping, native-first.** Schema, warning registry, and the web twin
  land BEFORE any jet golden is added. No jet golden exists until the web twin does.
- **D-E12-9 New goldens are additive and sanctioned-path only.** Zero existing golden movement;
  new fixtures created only via the sanctioned missing-file path; goldens and gates are never
  hand-edited or widened.
- **D-E12-10 CHF-bound cross-engine fixtures use the ratio metric.** Per the 2026-08-17 gate
  amendment in `flooded_coolprop_test.cpp` `runFloodedCase`: the returned solve's own stashed
  `chfRatio` in `(1 − band, 1)` — which under a jet is already the EFFECTIVE-CHF ratio. Non-CHF
  gates stay verbatim.

## Composition invariant (committed — PLAN-v2 Amendment 2026-08-17)

> the exit's resolution constant must be expressed RELATIVE to the CHF denominator (a ratio
> band, never an absolute flux), and the exit must consume the same stashed chfRatio that
> measureBurnout consumes (solve_for.cpp:88-103 -> PlateSimResult::solveForFloodedChf) — this
> makes a future effective-CHF multiplier compose with zero interaction.

That invariant was banked by #52 for exactly this epic. Its consequence here: the solve-for
CHF-margin resolution exit (`kSolveForChfResolutionRel = 5e-3`,
`native/libs/plate/include/cryo/plate/solve_for.hpp`; web twin `SOLVEFOR_CHF_RESOLUTION_REL`,
`src/engine/plate/solveFor.ts`) inherits the jet ceiling automatically, in both the plate-local
and the coupled controller, because both read the same stash. **Do NOT add a second constant;
do NOT touch the exit code.** The epic verifies inheritance by test, not by edit — including one
coupled-path check, since the coupled controller consumes the same stash.

## F1 obligation (the committed caveat in both constant headers)

> the envelope must be re-measured when a family shifts the operating superheat (jet arc)

Jet-enabled landings sit at higher power → higher `q″` → wall superheat grows as ≈`q^0.33`
(a 3× ceiling implies ≈1.4× superheat). The measured family was ΔT_wall 9.3–16.6 K, and the
analytic permission scales as `1/ΔT_wall`, so the "band ≤ permission" ordering inverts only
above ≈30 K. This epic MUST re-measure the exit-band envelope on a jet-enabled CHF-bound rig —
the same three quantities as `validation/reports/chf-resolution-exit-2dd4b36.txt` (end-to-end
crossing displacement, warm-seed scatter, adversarial single-hop worst case) — and record that
5e-3 still bounds it with headroom. **If it does not, the epic STOPS and reports**; retuning
the constant is a user decision, not an executor's.

## Byte discipline (the gate the epic is judged on)

- **Zero existing golden movement.** All 43 existing golden cases and every jet-absent
  population stay byte-frozen, proved with a dump-SHA matrix (the 12-leg matrix pattern in
  `chf-resolution-exit-2dd4b36.txt`) against `main@d260749` binaries.
- New jet-enabled fixtures/goldens are **additive**, created only via the sanctioned
  missing-file path.
- Version tags follow the repo ledger precedent (native-0.3.0 / coupled-0.9.0 were #52). If no
  existing bytes move, existing fixtures need no provenance touch; new fixtures carry the new
  tag.
- The dev box's DRAM instability record stands: all rigs here are cache-resident CPU rigs and
  stay that way; no >1M-cell byte-identity claims.

## Test doctrine

Every pin is a **realized-value pin, mutation-verified** — flip the constant or branch, watch
the pin fail, restore. The recurring review disease in this repo is vacuous gates, and a jet
multiplier is exactly the kind of feature a `> 0` assertion would wave through. ~10 pins:
correlation values in/out of envelope; the clamp cap; the standoff derate including the
die-to-pool-boiling limit; the escape hatch; footprint face-locality (a face outside the
footprint keeps its 1× ceiling); `jetChfApplied` drop semantics; `chfEvaluable` composition;
solve-for inheritance (plate + coupled); warning severities; web-twin parity.

## Milestones

### α — native model (commits 1–3)

- [O] `docs/PLAN-E12-kickoff.md` (this file) + PLAN-v2 Amendment 2026-08-17 (authored
  retroactively — see the docs-debt note below) + Amendment 2026-08-18 (adoption).
- [O] Jet-CHF correlation module in `native/libs/plate` + unit pins (in/out of envelope, cap,
  standoff derate limit, escape hatch).
- [O] `FloodedJetSpec` parse + footprint stamping + the `flooded.cpp` seam + warning-registry
  entries + `jetChfApplied` in the flooded diagnostics + tests (footprint face-locality, drop
  semantics, `chfEvaluable` composition, solve-for inheritance plate + coupled).
- Gate: relevant native ctest subset green at every commit; jet-absent behavior bit-identical.

### β — web twin (commit 4)

- [O] Twin schema + correlation + seam + warnings + vitest twins. The twin lands BEFORE any jet
  golden (D-E12-8).
- Gate: `tsc` / lint / vitest green; jet-absent web behavior byte-identical.

### γ — fixtures (commit 5)

- [O] Jet-enabled golden case(s) on both engines via the sanctioned missing-file path + a
  ratio-metric cross-engine parity fixture (D-E12-10).
- Gate: `goldens:check` — 43 existing byte-matched, new cases additive.

### δ — evidence + close (commits 6–7)

- [O] SHA matrix vs `d260749`, the F1 envelope re-measure, and the evidence artifact
  `validation/reports/jet-chf-tier1-<sha>.txt` (measurement program, matrix, envelope numbers,
  correlation provenance, review disclosure).
- [O] Release notes + version ledger entry; adversarial review (physics / seam+byte / test
  vacuousness) precedes the close.

## Epic boundary at adoption

**Tier 2 is REJECTED, not deferred-with-a-wink.** A jet `h` in the single-phase region (a full
jet-impinged wetted mode) is not worth it for this product: at design load the plate is in FDNB
where jet `h` ≈ Cooper `h` by the velocity-insensitivity result, allowable power is decided at
the ceiling, and under fins there is no validated single-phase jet correlation at all. The cheap
honest middle — a diagnostic line marking the flux below which Cooper overpredicts `h` under a
jet — is recorded as a possible later nicety, not part of this epic.

Also out of scope (recorded): any change to Cooper `h` or its envelope; orientation and
fin-confinement CHF factors (both would make the check *stricter* — a separate, welcome epic);
subcooled-feed credit (does not apply at saturation); transition-boiling / post-CHF modeling
(deliberately out of scope repo-wide — unstable, hysteretic, unreliable correlations); any UI
work beyond surfacing the new diagnostic and warnings.

## Risks (mitigations of record)

- **A transferred correlation reads as a prediction** → the multiplier is capped, labeled,
  dropped out-of-envelope, and the printed claim keeps the "threshold check … not a burnout
  prediction" grammar. Provenance and the ±30–50 % transfer band go in the evidence artifact.
- **Silent extrapolation** → clamp-and-warn is the ONLY out-of-envelope path (D-E12-5), pinned
  by out-of-envelope realized-value tests, and the standoff derate has its own die-to-1.0 pin.
- **A second seam creeps in** → D-E12-1; the seam count is a review lens, and `chfRatio` stays
  the single stashed scalar.
- **The solve-for exit gets "helpfully" retuned** → D-E12-7 forbids the edit; the F1 re-measure
  is the sanctioned way to learn the band is wrong, and it STOPS the epic rather than retuning.
- **Existing goldens move** → D-E12-3/D-E12-9 + the SHA matrix vs `d260749`.
- **Vacuous test gates** → the mutation-verification requirement above, and a dedicated review
  lens whose only job is to hunt vacuity.

## Docs debt cleared by this epic

Three committed files cite "docs/PLAN-v2.md, Amendment 2026-08-17"
(`native/libs/plate/include/cryo/plate/solve_for.hpp`, `src/engine/plate/solveFor.ts`,
`validation/reports/chf-resolution-exit-2dd4b36.txt`), but that amendment text was never
written — PLAN-v2 ended at Amendment 2026-08-16. The docs commit of this epic authors it
retroactively, with an honest provenance note recording the citation-ordering slip, under the
repo's amend-don't-delete discipline.

## References

- `docs/PLAN-v2.md` Amendment 2026-08-17 (CHF-margin resolution exit + the composition
  invariant) and Amendment 2026-08-18 (this epic's adoption).
- `validation/reports/chf-resolution-exit-2dd4b36.txt` (#52 evidence: the 5e-3 derivation, the
  12-leg SHA matrix pattern, the ratio-metric gate amendment rationale).
- `validation/reports/pool-warmstart-negative-b780640.txt` (the recorded prerequisite that
  produced the resolution exit).
- `native/libs/plate/src/flooded.cpp` (the peak-submerged-face walk — the one seam);
  `native/libs/plate/src/channels/correlations.cpp` (`zuberCHF`, `cooperPoolH`);
  `native/libs/plate/src/solve_for.cpp` (`measureBurnout` — the stash consumer);
  `native/libs/core/src/warnings_registry.cpp` (the code→severity table).
- Literature of record: Devahdhanush & Mudawar (2021) confined/submerged refrigerant jet arrays
  (primary); Buchanan & Shedd (confined refrigerant jet arrays, Cooper-embedding CHF
  correlation); Monde (jet-array CHF); Ma & Bergles (submerged R-113 jets, chip-scale heaters);
  Wolf, Incropera & Viskanta (jet-impingement boiling synthesis — the FDNB
  velocity-insensitivity result); Zuber (1959) (the incumbent flat-plate hydrodynamic limit);
  Cooper (1984) (the pool-boiling `h` this epic leaves alone).
