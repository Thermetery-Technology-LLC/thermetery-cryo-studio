# Cryo Studio — E6 Kickoff: RP-948-Qualified Capillary Characterization (α–γ)

> **Proposal status.** E6 remains an unadopted, unimplemented product draft—not an active
> milestone. This rewrite supersedes the 2026-07-10 “Inverse HVAC System Identification”
> proposal. The broad one-point charge, fault-attribution, HX-UA, compressor, and replacement-tube
> claims in that draft are rejected, not deferred E6 deliverables. See
> [Scope status](SCOPE-STATUS.md).

Status: DRAFT — rewritten 2026-07-30 after direct review of the licensed ASHRAE RP-948 final
report. Pre-adoption evidence tooling and correlation guards may land independently; they do not
constitute an adopted or user-facing E6 feature. A status record is created only if this proposal
is adopted.

## Goal and claim

E6 is a narrow capillary-tube characterization tool for single-stage systems whose geometry,
refrigerant, operating state, and measurement provenance satisfy the RP-948 evidence envelope. It
may:

- evaluate a declared subcooled-inlet capillary/SLHX geometry against Wolf and Pate Eq. (11.1);
- compare that prediction with independently measured refrigerant mass flow;
- infer a **qualified length interval** from independently measured mass flow when bore and all
  applicability context are known; and
- report a dimensionless/effective flow characterization when the evidence is insufficient for a
  physical-length claim.

“Qualified” means only “the correlation was applied inside the declared source envelope with the
required inputs.” It does not mean that a system is healthy, correctly charged, or free of other
restrictions.

## Durable non-claims

E6 does not estimate refrigerant charge. The current cycle model does not use charge to close the
steady solve, and `computeCharge()` is a partial solved-state inventory decoration. No E6 output
may be presented as a grams target, charging instruction, nameplate replacement, or measured
system charge.

E6 does not attribute faults. A measured/predicted inconsistency may be reported, but it cannot be
labeled as undercharge, overcharge, compressor wear, oil contamination, non-condensables,
restriction, blend fractionation, or any other cause. Those mechanisms are confounded by the
available observables.

E6 also excludes:

- TXVs, fixed orifices, cascade systems, and generalized inverse-cycle fitting;
- inference of bore, oil fraction, suction diameter, adiabatic entrance length, or unmeasured
  geometry;
- a cut-once replacement instruction or a “trim to this length” service procedure;
- SLHX UA′ calibration as a user-facing E6 function (the internal E10γ harness is separate);
- blends with material glide outside the report’s named R-410A basis, transcritical operation,
  and cryogenic/ultralow-temperature conditions; and
- the RP-948 first-principles Fortran/REFPROP model as production physics. That model remains a
  future independent research/validation lane, not the MVP.

## Evidence of record

The licensed RP-948 final report is the primary source. The repository intentionally contains
neither the report nor bulk extracted tables. Page, equation, and appendix references below are
locators for an authorized reader, not reproduced source data.

### Eq. (11.1) π11 publication defect

The report and Handbook print

\[
\pi_{11} = \frac{\mu_{fc}-\mu_{gc}}{\mu_{fc}}
\]

in multiple places: RP-948 Table 5.1 (p. 79), the Eq. (11.1) definitions (p. 183), Appendix H
Eq. (H.31) (p. 444), and the later Handbook table. That repetition is not evidence that the
printed denominator generated the published predictions.

Direct reconstruction is decisive. Using the Appendix A raw inputs and Appendix F property tables
to recompute all 13 R-134a Appendix I Eq. (11.1) predictions:

- the vapor denominator, \(\mu_{gc}\), reproduces every reported prediction within about 0.8%,
  consistent with table rounding and interpolation; and
- the printed liquid denominator, \(\mu_{fc}\), produces values about 39.3% low across all 13
  runs.

Therefore `wolfPateEq5MassFlow()` correctly uses \(\mu_{gc}\). This is recorded as a repeated
publication/typesetting defect established by original-source reconstruction, not as a conjecture
from an analogous equation or a Handbook worked example.

### Applicability evidence that did not survive the regression

RP-948 varied adiabatic entrance length \(L_i\) only from 0.1524 to 0.6096 m and suction-line
inside diameter \(D_s\) only from 4.9276 to 8.1026 mm. Their absence from Eq. (11.1)/(11.2) means
they were not statistically significant **inside that apparatus range**; it does not make them
irrelevant outside it.

The report’s comparison with Dirik et al. used an adiabatic entrance near 3.40 m and showed
material overprediction. RP-948 attributes the miss to flashing before the heat-exchange section,
which changes how much of the capillary contains two-phase flow. E6 therefore treats \(L_i\) and
\(D_s\) as mandatory applicability inputs and refuses missing or out-of-range context.

### Fluid and equation basis

Eq. (11.1), for a subcooled capillary inlet, was developed on R-134a, R-22, R-410A, and R-600a.
RP-948 used R-152a and R-12 as independent validation fluids. E6 records these as:

- **development basis:** R-134a, R-22, R-410A, R-600a;
- **validation-only basis:** R-152a, R-12; and
- **unqualified:** other fluids, blends with material glide outside the named R-410A basis, and
  cryogenic conditions.

Eq. (11.2), for a quality inlet, has weaker validation behavior and no \(L_{hx}\) term. E6 may use
it for forward characterization or measured-flow comparison only. It must not infer a physical
capillary length or SLHX length from Eq. (11.2).

## Decisions of record

### D-E6-1 — Three explicit modes

The API exposes modes rather than silently upgrading a weak input into a stronger claim:

| Mode | Required evidence | Permitted output |
|---|---|---|
| Forward | Declared \(D_c,L_c,L_{hx},L_i,D_s\), fluid, pressures, temperatures, provenance | Correlation-predicted mass-flow interval and qualification record |
| Compare | Forward inputs plus independently measured mass flow and uncertainty | Predicted/measured ratio and an unsigned inconsistency; no diagnosis |
| Inverse | Eq. (11.1) subcooled state, known bore, known \(L_{hx},L_i,D_s\), independently measured mass flow, uncertainties | Candidate physical-length interval, only if the entire interval remains source-qualified |

If mass flow is absent, E6 can characterize a **declared** geometry but cannot infer a physical
length. If both mass flow and capillary length are absent, there is no characterization problem to
solve and the API refuses the request.

Mass flow must be independently measured. A mass flow copied from Cryo Studio’s current
`capTubeMassFlow()` surrogate, inferred from compressor displacement, or obtained from the same
forward model is not independent evidence and cannot support Inverse mode.

### D-E6-2 — Fail-closed input and provenance contract

All values are SI in the engine contract. Required fields are:

- refrigerant identity and whether it belongs to the development or validation-only set;
- capillary inside diameter \(D_c\), with bore measurement/manufacturer provenance and
  uncertainty;
- capillary length \(L_c\) for Forward/Compare, or measured mass flow for Inverse;
- soldered heat-exchange length \(L_{hx}\);
- adiabatic entrance length \(L_i\);
- suction-line inside diameter \(D_s\);
- capillary and suction inlet absolute pressures;
- capillary-inlet subcooling and suction-inlet superheat, computed in the engine’s saturation
  conventions from raw measurements;
- measurement stability and uncertainty metadata; and
- oil status: oil-free/controlled, measured oil fraction, or unknown.

Missing provenance, non-finite values, nonphysical state ordering, an unknown oil condition, or an
out-of-envelope field produces an unqualified result. No default geometry is supplied.

The numerical envelope is:

| Quantity | Qualified range |
|---|---:|
| \(D_c\) | 0.66–1.10 mm |
| \(L_c\) | 2.032–4.572 m |
| \(L_{hx}\), Eq. (11.1) | 0.508–2.540 m |
| \(L_i\) | 0.1524–0.6096 m |
| \(D_s\) | 4.9276–8.1026 mm |
| subcooling, Eq. (11.1) | 1–17 K |
| suction superheat | 3–22 K |
| inlet quality, Eq. (11.2) | 0.02–0.10 |

The source range functions are gates, not clamps. An endpoint outside the range is not clipped
back to the nearest valid value.

### D-E6-3 — Length inversion and uncertainty are interval-only

For Eq. (11.1), holding the other dimensionless groups fixed,

\[
\dot m \propto L_c^{-0.4583}.
\]

The inverse is algebraic and monotone, but it amplifies flow error. The correlation’s ±10% flow
class alone maps to approximately

\[
L/L_\mathrm{candidate}\in[0.9^{1/0.4583},\,1.1^{1/0.4583}]
\approx[0.795,\,1.231].
\]

That is a floor before bore, property, pressure, temperature, mass-flow measurement, and
manufacturing-flow-check uncertainties are propagated. E6 renders endpoints and contributing
sources; it never renders a bare length.

RP-948’s oil tests found average mass-flow reductions of about 8.5% at 1.5% oil and 10.5% at
4.7% oil. If oil is ignored, a pure-refrigerant inverse can overstate length by roughly 21–27%.
Unknown oil status therefore blocks a physical-length claim rather than merely widening it by an
invented default.

If the computed candidate or either uncertainty endpoint lies outside the \(L_c\) source range,
the result is EffectiveOnly/Unqualified. The code does not extrapolate and then attach a warning.

### D-E6-4 — Output language

Allowed labels:

- “RP-948-qualified correlation prediction”
- “Measured/predicted flow inconsistency”
- “Candidate capillary length interval (correlation-qualified)”
- “Effective characterization only”
- “Unqualified: source envelope/provenance not satisfied”

Forbidden labels include “correct tube length,” “replacement length,” “charge estimate,”
“undercharged,” “overcharged,” “blocked tube,” “weak compressor,” and “fault detected.”

### D-E6-5 — Architecture and determinism

The characterization kernel is a pure calculation over explicit inputs. It does not call
`solveSystem()`, mutate a design, tune the existing cap-tube surrogate, or change the E10 ε-NTU
closure. Correlation evaluation and qualification remain separate: equation values may be
reconstructed for source-validation tests even when a worked example omitted applicability
context, but a user-facing qualified result requires an empty violation set.

If adopted as native-only, E6 must be documented as an approved native-only capability under the
repository’s canonical-absent rules. No new design-file key is justified for a stateless
characterization tool. A future persisted analysis record would require a separate contract
decision.

The licensed RP-948 data path remains operator-local:

- no PDF, screenshots, OCR, or bulk extracted tables in Git;
- no source rows embedded in unit tests;
- synthetic fixtures only in repository tests; and
- aggregate calibration evidence only in review records.

## Proposed milestones

### α — Qualification foundation

- **[F] Evidence record:** replace the π11 conjecture with the direct 13-run reconstruction.
- **[F] Applicability contract:** require and gate \(L_i\) and \(D_s\) for Eq. (11.1)/(11.2).
- **[O] Internal E10γ harness:** strict operator-local CSV, physical checks, declared fit/holdout
  split, aggregate-only output, synthetic tests.
- **Gate α:** focused Node tests, pure C++ guard test, native SLHX validation gate, no licensed
  source material in the diff.

These foundation items may land before E6 adoption because they correct existing E10 evidence and
validation boundaries.

### β — Pure characterization kernel (only after adoption)

- **[F] Contracts:** explicit Forward/Compare/Inverse mode union, provenance, uncertainty, oil
  status, qualification outcome, and stable refusal codes.
- **[O] Engine:** Eq. (11.1) forward/compare and interval inverse; Eq. (11.2) forward/compare
  only; no cycle-solver composition.
- **[O] Tests:** algebraic synthetic recovery; every range boundary; missing \(L_i/D_s\);
  candidate and interval crossing \(L_c\) limits; unknown oil refusal; R-152a/R-12
  validation-only labels; other-fluid refusal.
- **Gate β:** source reconstruction pins plus synthetic/property tests; adversarial review of
  claim language and identifiability.

### γ — Product surface (only after β evidence closes)

- **[S] Native panel:** stateless inputs, provenance display, interval result, and qualification
  ledger.
- **[S] Export:** aggregate/user-entered analysis only; never licensed source rows.
- **[O] End-to-end gates:** no design mutation, no solver/golden drift, all refusal states
  exercised, UI strings pinned to D-E6-4.
- **Gate γ:** full native battery and adversarial service-safety review. Adoption does not imply
  release; release requires an explicit product decision.

## Adoption checklist

E6 may be adopted only after all of the following are answered:

- Who is the intended operator: internal lab, engineering customer, or field service?
- Is Inverse mode product-visible, or should the first release be Forward/Compare only?
- What independent mass-flow instrumentation and uncertainty qualify Inverse mode?
- What oil-state evidence is acceptable?
- What held-out R-152a/R-12 results and acceptance bands qualify the implementation?
- Has legal review confirmed that proposed aggregate evidence and source citations are
  license-safe?

Until then, E6 is design work. The α foundation corrects current documentation and validation; it
does not put an unshipped milestone back on the roadmap.
