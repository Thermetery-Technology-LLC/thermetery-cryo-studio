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
−4.9 °C is real math on counterfactual physics: Cooper's `h(q'') \propto q''^{0.67}` cannot saturate, so
the model never transitions regimes at all.

The follow-up assessment (physics lens + architecture lens) landed on a feasible, honest,
cheap tier 1. Its pivotal result: **fully-developed nucleate boiling is velocity-insensitive** —
one of the most-replicated findings in the jet-boiling literature (the
Wolf–Incropera–Viskanta synthesis; Ma & Bergles' submerged R-113 jets on chip-scale heaters;
Monde's arrays; and most tellingly Buchanan & Shedd's confined refrigerant jet arrays, whose CHF
correlation literally embeds the same Cooper prefactor `55 \cdot pr^{0.12} \cdot (-\log_{10} pr)^{-0.55} \cdot M^{-0.5}`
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
  face walk; per-face effective CHF divisor `M_{face} \cdot zuberCHF`, `M_face` = the jet multiplier
  inside the footprint and 1 outside). `BurnoutState.chfRatio` stays THE single scalar
  downstream; nothing else in either engine learns about jets.
- **Cooper `h(q'')` is untouched** (the FDNB velocity-insensitivity result above).
- Primary correlation, **sourced and verified against primary full text**:
  **V.S. Devahdhanush & I. Mudawar, "Critical Heat Flux of Confined Round Single Jet and Jet
  Array Impingement Boiling", Int. J. Heat Mass Transfer 169 (2021) 120857, Eq. (9)** — confined
  round single-jet / jet-array CHF, the closest published configuration to a flooded plate with
  directed feed. **MAE 16.66 %, RMSE 22.02 %, R² 0.991** over 320 R-134a + FC-72 points; treated
  as **±30–50 % transferred** to this product's parameter space. Every constant was verified
  against a second, independently typeset document — the companion review, IJHMT 169 (2021)
  120893, Table 4. *(Citation hygiene: 120893 is the REVIEW; the correlation itself is in the
  companion 120857. Cite 120857 as primary, 120893 as corroboration.)* Scaling comes out at
  exactly `U^{0.446}` and `p^{-0.795}`, both inside the shapes the evaluation reported.
- **A saturated pool means zero new property plumbing.** `\Delta T_{sub,in} = 0` collapses both of Eq. (9)'s
  Jakob brackets to exactly 1, so the correlation consumes ρf, ρg, hfg, σ — the identical four
  arguments already passed to `zuberCHF` at this very seam. No new `SatTable` column, no worker
  change, no property-side schema change.
- **Mandatory standoff arrival-velocity derate.** A submerged jet ~30 mm off the plate behaves
  like plain pool boiling; the credit must die with standoff, and the die-to-1.0 limit is a
  pinned test, not a comment. See "The standoff derate" below — it is the one part of this model
  that is not lifted from a correlation.
- **Out of envelope: clamp-and-warn, never extrapolate**, with TWO classes that must not be
  collapsed (see "Envelope semantics" below). House patterns reused verbatim: a
  `cooperRange`-style range warning, plus a **`jetChfApplied`** evaluable-style flag that DROPS
  the credit (multiplier → 1) rather than enforce a bogus bound. It composes with the existing
  `chfEvaluable` guard (D-V4-8) — inevaluable CHF still means "unenforceable", never "enforced
  at a jet-scaled bogus number", and an inevaluable Zuber bound gets no jet credit either.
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
- **D-E12-5 Clamp-and-warn is the only out-of-envelope behavior, in TWO classes that must not be
  collapsed.** Cap 3.0. A **hard-drop** yields multiplier 1.0 + `applied = false` + a warning; a
  **transfer-warn** applies the credit AND warns, because the evaluation sits outside the fitted
  database and carries ±30–50 % transfer uncertainty. `jetChfApplied = false` means the hard-drop
  class ONLY. The correlation is never extrapolated upward in velocity — the fitted ceiling
  clamps the velocity at the envelope edge before evaluation. See "Envelope semantics" below.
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
  **SUPERSEDED** — this decision was drafted 2026-08-18, two weeks after web-first physics and
  cross-engine twins were permanently repealed on 2026-08-04, and the web-twin precondition
  therefore does not bind: a native jet golden needs no web twin; see `CLAUDE.md` § "Open core /
  closed native" and `docs/PLAN-v2.md` Amendment 2026-08-04.
- **D-E12-9 New goldens are additive and sanctioned-path only.** Zero existing golden movement;
  new fixtures created only via the sanctioned missing-file path; goldens and gates are never
  hand-edited or widened.
- **D-E12-10 CHF-bound cross-engine fixtures use the ratio metric.** Per the 2026-08-17 gate
  amendment in `flooded_coolprop_test.cpp` `runFloodedCase`: the returned solve's own stashed
  `chfRatio` in `(1 − band, 1)` — which under a jet is already the EFFECTIVE-CHF ratio. Non-CHF
  gates stay verbatim.
  **SUPERSEDED as a cross-engine requirement** — this decision was drafted 2026-08-18, two weeks
  after cross-engine fixtures and parity gates were permanently repealed on 2026-08-04, so the
  ratio metric binds only as the native gate's own tolerance rule (existing parity gate code is
  kept green but never extended); see `CLAUDE.md` § "Open core / closed native" and
  `docs/PLAN-v2.md` Amendment 2026-08-04.

## Envelope semantics (two classes, never collapsed)

**HARD-DROP** — multiplier exactly 1.0, `jetChfApplied = false`, warning. Reserved for: standoff
at/beyond the 30 mm pool-boiling gate; arrival velocity below the fitted floor (0.125 m/s);
malformed spec or degenerate correlation geometry; and an unavailable Zuber ceiling (composing
with the D-V4-8 `chfEvaluable` guard — an unenforceable bound gets no jet credit either).

**TRANSFER-WARN** — the credit applies AND a warning fires, because the evaluation sits outside
the fitted database. Covers ρf/ρg, nozzle diameter, jet-cell side, area ratio, jet count, and
H/D_n outside their fitted bands, plus the velocity-ceiling clamp, plus (added on review) the
**cell-consistency** check and the **standing configuration transfer** below. **This warning is not
silenceable and its bands are not to be tuned.** In particular: the correlation's database tops
out at ρf/ρg ≈ 96, while this product's R-134a/R-404A pools at 0.9–1.5 bar sit at **161–295**.
The density-ratio transfer warning therefore fires on essentially every real jet-enabled run.
That is CORRECT and by design — it is a genuine ~2–3× extrapolation. The reassuring part, and
the reason the "clamped multiplier on Zuber" framing is the right one, is that in RATIO form the
property dependence collapses to `\rho_g^{-1/6} \cdot \rho_f^{0.140} \cdot \sigma^{0.027}`, so the extrapolation costs only
about +25–45 % on M rather than a factor on an absolute flux.

The velocity **ceiling** is a clamp, not a drop: `U_n` above the fitted 10.08 m/s is clamped to
the envelope edge before evaluation (never extrapolated upward) and warns. The velocity **floor**
is a hard drop, tested on the ARRIVAL velocity — a fast jet that has decayed below the floor by
the time it reaches the plate has nothing left to credit.

### THE STANDING CONFIGURATION TRANSFER — confined fit, unconfined product (added on review, A-1)

The six numeric predicates above all ask "is this NUMBER inside the fitted band?". None of them
asks the question that turns out to matter most: **is this the same KIND of jet?** It is not.

Every one of the 320 fitted datapoints is a **confined** jet — the correlation paper's own title
says so, and in that apparatus `H` is the confinement-channel height between nozzle plate and
heater, a fixed rig dimension (4.724 mm for R-134a, 2.03 mm for FC-72), not a free standoff. The
shipped product is an **unconfined submerged jet in an open pool**: `FloodedJetSpec` has only a
`standoff`, there is no confinement plate, and the whole standoff derate exists precisely because
the jet decays into open liquid. The companion review states, verbatim, that *"confined jets
typically give the highest CHF values"* — so this transfer is in the **optimistic direction for a
ceiling**, and its magnitude is nowhere quantified in this model.

It therefore gets a STANDING transfer-warn, `configurationTransfer`, that fires on **every applied
correlation credit**, in-envelope or not. No geometry can silence it; the only configuration that
would is one this product does not have. (The escape hatch bypasses it with the rest of the
correlation path — nothing was transferred there.) Note the knock-on: the `H/D_n` band is a band of
CONFINEMENT-CHANNEL heights being reused as a check on an OPEN-POOL standoff. That reuse is the
best dimensionless proxy available and it stays, but it is not a confinement check and the code no
longer describes it as one.

### THE SPEC IS OVER-DETERMINED — and both remaining questions are now answered (review A-2)

The correlation needs two independent geometry inputs (cell size and nozzle size). The schema
accepts **three** — `jets`, `pitch`, and the `target` rect — and nothing forced them to describe
one array. Two consequences, both closed:

* **A_r is evaluated on the CREDITED surface.** The paper gives `A_r = N \cdot A_n/A_s`, "the same as"
  `A_n/A_c` — the two coincide only when the array's cells TILE the heated surface, which is
  identically true of every rig in the database (their `L_c = L_h/\sqrt{N}`) and was not guaranteed
  here. The implemented `A_r` is the left-hand form on `target.w \cdot target.d`, because that is the
  surface the credit is stamped on. `L_c = pitch` still supplies the cell diagonal.
* **An array that does not FIT its footprint is a HARD DROP** (`footprintSpan`), and one whose
  cells and credited area disagree beyond a derived tolerance gets a transfer-warn
  (`cellConsistencyTransfer`). The array shape is stated once and deterministically: nearest-square
  factorization, degenerating to a 1-D line for a prime count.

### THE FLOOR IS THE SECOND LOAD-BEARING CLAMP (review A-4)

Over a strictly in-envelope sweep at this product's pool state, MORE THAN HALF the sampled
geometries have `M_raw < 1` — a coarse, slow array genuinely predicts less than Zuber. The floor
holds the multiplier at exactly 1.0, which is right (a saturated open pool always retains the
pool-boiling path), but it is a CLAMP and the same honesty rule that governs the cap governs it.
It now carries the cap's full machinery: a `floored` flag, a `Floored` reason and a
`JET_CHF_FLOORED` info warning naming the sub-unity value. The resulting third state — applied,
multiplier exactly 1.0 — is NOT a hard drop and is not collapsed into one.

### THE POOL GATE IS DIMENSIONALLY GUARDED (review A-7)

The gate is `\min(30\text{ mm}, 25 \cdot D_n)`, an engineering composition labelled as such: Katto & Kunihiro's
nozzles put their absolute 30 mm observation at `H/D_n \approx 19-42`, so the `\gtrsim 25`-diameter rule is the
dimensionless reading of the same sentence, and the effective gate is whichever bites first. This
closes the sub-mm hole (a 0.1 mm nozzle is long dead at 20 mm). It does NOT close the symmetric
hole above mm scale — at `D_n = 5 mm` the absolute arm still binds and the multiplier still cliffs
from a capped 3.0 to 1.0 at 30 mm — and that residue is recorded in the constant's comment rather
than papered over.

## The cap is load-bearing machinery, not a safety belt

Unclamped, Eq. (9) reaches **3.3–8.2× Zuber at 5 m/s** across every geometry sampled, and already
binds at 2 m/s on this product's reference array. The 3.0 cap therefore fires in NORMAL
OPERATION. Two consequences, both obligations rather than notes: (1) when the cap binds, the
result carries its own distinct flag and warning, and (2) the printed claim must say **"capped at
3.0× Zuber"** — never the raw correlation value. This also corrects the delivered evaluation's
"≈1.3–3× at 0.5–5 m/s": that band is defensible only as a POST-derate, POST-clamp statement (at a
realistic 10 mm standoff the effective multiplier does span ≈1.43–3.00 over 0.5–5 m/s). Said of
the bare correlation, the upper end is wrong.

## The standoff derate — and the one invented element in the whole model

There is **no fitted `f(H)` anywhere in the jet-CHF literature**. Eq. (9) has no H term at all
(the authors: "jet height, by itself, does not affect CHF"), and confined-jet studies find H
nearly inert inside the confinement range. What the literature does give is a MECHANISM —
arrival-velocity loss by momentum diffusion into the surrounding pool (Robidou et al., stated
explicitly, and corroborated by their deep-pool result) — and ONE hard anchor: **Katto &
Kunihiro**, submerged jets, D_n 0.71–1.60 mm, U_n < 3 m/s, found the jet effect "essentially
lost … and the system behaved like pool boiling" at **H = 30 mm**. The derate is therefore
CONSTRUCTED, and the construction is disclosed rather than dressed up:

1. **Arrival velocity — VERIFIED.** Albertson, Dai, Jensen & Rouse (1950): potential core
   `6.2 \cdot D_n`, then centreline decay `U_c/U_0 = 6.2 \cdot D_n/H`. So `f_{arr} = \min(1, 6.2 \cdot D_n/H)` and the
   correlation is evaluated at `U_{arr} = U_n \cdot f_{arr}`. (Six later studies bracket the decay constant
   at 5.42–6.22; 6.2 is Albertson's own value, makes the piecewise law continuous with no extra
   constant, and is the least-derating end.)
2. **Excess fade — ENGINEERING CLOSURE, from no paper.** `M_{eff} = 1 + (M_{raw} - 1) \cdot f_{arr}`. It
   exists because the arrival-velocity derate ALONE fails the anchor: at H = 30 mm a velocity-only
   derate still hands out **M = 1.42 at 1 m/s and 1.93 at 2 m/s**, squarely inside the range where
   pool boiling was actually observed. Its defences are (i) beyond the potential core the jet
   half-width grows linearly, so arriving momentum spreads over an area growing like `x^2` and a
   1/H coverage weight is the *mild* single-power version of that, and (ii) it is the weakest
   weight that satisfies the anchor over the range Katto & Kunihiro actually tested — with it,
   M_eff at H = 30 mm and U_n < 3 m/s is 1.01–1.27. The fully-sourced alternative (velocity derate
   plus the hard gate, nothing else) exists and is physically worse. **This closure is kept,
   LABELLED as a closure in the code, in this doc, and in the evidence artifact, and pinned by
   test.** It is the single element of this epic a reviewer should push hardest on.
3. **Hard pool-boiling gate.** The composed fade approaches 1 asymptotically but never reaches
   it, so `H ≥ 30 mm` drops the credit outright. The OBSERVATION is verified primary text;
   turning it into a discrete cut-off is this model's choice, and it is recorded as such.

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

Jet-enabled landings sit at higher power → higher `q''` → wall superheat grows as `\approx q^{0.33}`
(a 3× ceiling implies ≈1.4× superheat). The measured family was `\Delta T_{wall}` 9.3–16.6 K, and the
analytic permission scales as `1/\Delta T_{wall}`, so the "band ≤ permission" ordering inverts only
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
  - **RESOLVED at commit 5 (the fixtures commit): NO bump. The tag the ledger implies next is
    the CURRENT one.** These constants are *movement* ledgers, not feature ledgers — every entry
    in `native/libs/core/include/cryo/types.hpp` and `src/engine/coupled/version.ts` names the
    inputs whose output MOVES and the fixtures that regenerate. This epic moves nothing that
    existed: `FloodedJetSpec` is opt-in and absent from every pre-E12 input, and the jet-absent
    path is bit-identical. Bumping `COUPLED_ENGINE_VERSION` would additionally *violate* the rule
    above it — it sits inside the web `caseRunner` provenance gate, so a bump forces the five
    committed coupled goldens to regenerate (provenance-strings-only, but a byte move) for a
    change that moved none of their numerics. The three E12 fixtures are therefore authored
    against `native-0.3.0` / `coupled-0.9.0` / `cycle-2.2.1` / `e1-0.2.0`. The FIRST change that
    moves an already-shipped jet-enabled population — a correlation retune, a cap change, or an
    F1-driven retune of `kSolveForChfResolutionRel` — takes **native-0.4.0 / coupled-0.10.0**
    (MINOR, the #52 "landings MOVE" precedent) and regenerates these three fixtures with it.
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
  ratio-metric cross-engine parity fixture (D-E12-10). LANDED — three cases, 43 → 46:
  `plate-flooded-jet-solvefor-chf-r404a` (CHF-bound solve-for, uncapped correlation ceiling,
  the ratio-metric parity fixture), `plate-flooded-jet-capped-r404a` (the same rig forward where
  the 3.0 clamp binds), `coupled-singlestage-r290-jet-chf` (`carryJetSpec` end-to-end).
  RIG NOTE, amended by review issues #56–#58: jet credit is stamped only on canonical +z
  (`BoundaryFaces.dir == 5`) wetted faces. The fixtures therefore use a fully submerged plate,
  a centred load, and a realizable 3x3 array over a centred 30x30 mm top-surface target. A target
  with no top-face cell-centre overlap is a hard drop (`targetNoOverlap`), not an applied no-op;
  an edge target that includes the first cell centre remains credited. The committed pins carry
  both directions: the centred top target moves the answer, while a wholly off-plate target is
  bit-identical to jet-absent apart from the explicit dropped-warning disclosure.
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

Also out of scope (recorded): any change to Cooper `h` or its envelope; non-normal jet
orientation and fin-confinement CHF factors (both would make the check *stricter* — a separate,
welcome epic; this tier now credits only the modeled normal impact on canonical +z faces);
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
- Literature of record:
  - **PRIMARY** — V.S. Devahdhanush, I. Mudawar, *"Critical Heat Flux of Confined Round Single Jet
    and Jet Array Impingement Boiling"*, **Int. J. Heat Mass Transfer 169 (2021) 120857**, Eq. (9)
    + Tables 3 and 5 (envelope and regression statistics).
  - **CORROBORATION** — the companion review, V.S. Devahdhanush, I. Mudawar, *"Review of Critical
    Heat Flux (CHF) in Jet Impingement Boiling"*, **IJHMT 169 (2021) 120893**, Table 4 (restates
    Eq. (9) from independent typesetting) and Table 2 (comparative envelopes). *Note: 120893 is
    the review, not the source of the correlation.*
  - **Standoff** — Albertson, Dai, Jensen & Rouse, *"Diffusion of Submerged Jets"*, Trans. ASCE
    115 (1950) 639–697 (potential core `6.2 \cdot d`, centreline decay); Katto & Kunihiro (the H = 30 mm
    pool-boiling anchor, quoted in 120893 §2.7); Robidou et al. (the momentum-loss mechanism).
  - **Form corroboration** — Copeland (1996) and Johns & Mudawar (1996), confined arrays with the
    same `(\rho_f/\rho_g)^{2/3} \cdot (We^{-1})^{a} \cdot A_r^b \cdot N^{-c}` skeleton and bracketing exponents (different labs,
    different databases); Buchanan & Shedd, ASME J. Heat Transfer 135(11) (2013) 111017 —
    confined refrigerant jet arrays whose CHF correlation is Cooper's 1984 prefactor cubed
    (VERIFIED structurally: `-0.4343 \ln p_r \equiv -\log_{10} p_r`, the 55, the −0.55, the `M^{-0.5}`).
  - **Context** — Monde / Katto & Yokoya / Estes & Mudawar (free-surface families, cross-check
    only — not our configuration); Ma & Bergles (submerged R-113 jets, chip-scale heaters);
    Wolf, Incropera & Viskanta (the FDNB velocity-insensitivity synthesis); Zuber (1959) (the
    incumbent flat-plate hydrodynamic limit); Cooper (1984) (the pool-boiling `h` this epic
    leaves alone).
