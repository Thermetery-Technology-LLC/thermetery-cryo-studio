# RP-948 SLHX UA′ calibration

This is the internal, license-safe procedure for the E10γ single-constant suction-line
heat-exchanger calibration. Source access is **unblocked** as of 2026-07-30. Calibration is **not
complete**, and the shipped constant remains
`cryo::cycle::kSlhxUAPerMeter = 1.5 W/(K m)` until a candidate passes the fit/holdout procedure
below and the native gates.

## License boundary

The ASHRAE RP-948 final report is licensed to the company. Do not commit or attach:

- the PDF, OCR text, screenshots, or page renders;
- copied/bulk tables or a row-level derivative dataset; or
- a report containing the report’s individual measurements.

Authorized operators prepare source rows locally under either
`validation/bench/private/` or `validation/bench/rp948-local/`. Both locations are ignored by
Git. The committed harness reads a local CSV and emits aggregate counts, UA′ summaries, and
temperature-error metrics only. Repository tests use generated synthetic values.

## What the harness fits

The shipped closure is

\[
\epsilon = 1-\exp\left(-\frac{UA' L_{hx}}{\dot m c_{p,v}}\right)
\]

with

\[
T_{\mathrm{suction,out,pred}} =
T_{\mathrm{suction,in}}+
\epsilon\left(T_{\mathrm{capillary,in}}-T_{\mathrm{suction,in}}\right).
\]

For each measured row the harness also reconstructs an effective value:

\[
UA'_{\mathrm{effective}} =
-\ln(1-\epsilon_{\mathrm{measured}})
\frac{\dot m c_{p,v}}{L_{hx}}.
\]

The fitted constant minimizes the declared-weight squared error in suction outlet temperature over
the `fit` rows. It is then evaluated unchanged on the `holdout` rows. The bounded one-dimensional
minimizer uses a fixed grid plus fixed-iteration golden-section refinement; no random split or
optimizer seed exists.

This is a forward, subcooled-inlet calibration of the current sensible ε-NTU closure. It is not a
calibration of the Wolf–Pate mass-flow equation, the adiabatic cap-tube surrogate, a quality-inlet
ε model, or E6 length inference.

## Strict CSV contract

The metadata preamble is:

```text
# schema: cryostudio-rp948-slhx-calibration-v1
# source_id: <operator-chosen report/extraction identifier>
# units: SI
# property_basis: <backend/version and cp evaluation state>
```

The column row must match exactly, including order:

```text
test_id,fluid,inlet_regime,oil_mass_fraction,split,Li_m,Ds_m,mdot_kg_per_s,cp_suction_J_per_kg_K,Lhx_m,T_capillary_in_K,T_suction_in_K,T_suction_out_K,weight
```

| Column | Contract |
|---|---|
| `test_id` | Unique local identifier; never emitted by the aggregate report |
| `fluid` | Canonical RP-948 identifier: `R134a`, `R22`, `R410A`, `R600a`, `R152a`, or `R12` |
| `inlet_regime` | Exactly `subcooled`; quality-inlet rows require a different model |
| `oil_mass_fraction` | Exactly 0 for this pure-refrigerant calibration; controlled oil tests are excluded |
| `split` | Exactly `fit` or `holdout`; declare before fitting |
| `Li_m` | Adiabatic entrance length, 0.1524–0.6096 m |
| `Ds_m` | Suction-line ID, 0.0049276–0.0081026 m |
| `mdot_kg_per_s` | Positive measured refrigerant mass flow |
| `cp_suction_J_per_kg_K` | Positive vapor \(c_p\) at the measured suction-inlet state, using the pinned property basis |
| `Lhx_m` | Soldered heat-exchange length, 0.508–2.540 m |
| `T_capillary_in_K` | Measured capillary-side inlet temperature |
| `T_suction_in_K` | Measured suction-side inlet temperature |
| `T_suction_out_K` | Measured suction-side outlet temperature |
| `weight` | Positive, preregistered relative inverse-variance weight for outlet-temperature error |

Every numeric cell must be finite. The forward-transfer rows must satisfy

\[
T_{\mathrm{suction,in}} < T_{\mathrm{suction,out}} <
T_{\mathrm{capillary,in}}.
\]

The parser also requires at least three fit rows, three holdout rows, unique IDs, and SI metadata.
Unknown, missing, extra, or reordered columns are hard errors. Use `weight = 1` when a defensible
relative variance model is unavailable; do not tune weights after viewing residuals.

`property_basis` must identify the property backend/version and state convention used for
`cp_suction_J_per_kg_K` (normally the pinned CoolProp basis at measured suction-inlet pressure and
temperature). Changing that basis creates a new extraction revision.

Split by an independent campaign/tube/fluid group where possible. Adjacent operating points from
the same tube on both sides of the split can leak manufacturing and sensor bias into the holdout.
The local extraction note should record the split rule before the first fitted result is viewed.

## Run

```bash
npm run rp948:test

npm run rp948:calibrate -- \
  --input validation/bench/private/rp948/slhx.csv \
  --baseline-uap 1.5 \
  --json validation/bench/private/rp948/aggregate-report.json
```

The console and JSON contain aggregates only:

- row counts by fit/holdout;
- fitted UA′;
- weighted mean and weighted median effective UA′ by split; and
- weighted bias, MAE, and RMSE in suction outlet temperature for the baseline and candidate.

The tool returning exit 0 means the input and calculation were valid. It does **not** mean the
candidate is accepted.

## Preliminary feasibility evidence

A non-qualifying working analysis of the first 15 R-134a subcooled runs established that the report
contains usable temperature and mass-flow evidence for this closure:

- measured effectiveness: 0.544–0.860;
- inferred effective UA′: 1.62–3.01 W/(K m);
- unweighted mean/median UA′: 2.187/2.178 W/(K m);
- the shipped 1.5 constant underpredicted suction outlet temperature by about 4.5 K on average; and
- a same-sample trial near 2.19 removed the mean bias and reduced MAE to about 1.64 K.

These figures are feasibility aggregates, not a calibration result: the sample is one refrigerant,
has no preregistered holdout, and was used to inspect the method. They must not be used to change
`kSlhxUAPerMeter`.

## Acceptance procedure for a future constant change

Before running the qualifying fit, record:

1. the extraction/property procedure and source identifier;
2. the group-level fit/holdout split;
3. weighting and sensor-uncertainty rules;
4. included/excluded fluid and operating-condition rules; and
5. numerical acceptance bands for holdout bias, MAE, and regression behavior.

A candidate may replace 1.5 only through a dedicated PR that:

- reports license-safe aggregate fit and holdout evidence;
- improves the preregistered holdout criteria without hiding fluid-level regressions;
- updates the constant, its regression pin, status records, and user-facing correlation-grade
  wording together;
- runs `npm run rp948:test`;
- runs `cryostudio --check-slhx-validation`;
- runs the full native ctest battery; and
- receives an adversarial calibration/claims review.

The first-principles RP-948 model can be used later as independent research evidence. It is not a
substitute for held-out measured-temperature validation of this one-parameter closure.
