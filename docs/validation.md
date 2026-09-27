# Validation how-to

Audience: a Thermetery bench tech running a measurement campaign, and any
future OSS reader who needs to trust (or debug) the engine's numbers. This
document is the procedure; `validation/README.md` is the ledger spec (fixture
schemas, canonicalization rules, directory layout) — read that first if you
need the exact JSON shapes. This page does not repeat it.

## What the ledger is

`validation/golden/` pins the engine's numeric output: hand-authored inputs
in `cases/`, machine-generated canonical results in `expected/wasm-cpu/`. A
`goldens:check` run re-solves every case and byte-compares against the
committed expected file. If the bytes match, the engine has not drifted since
the fixture was generated. Full schema and canonicalization details live in
`validation/README.md` — link it, don't re-derive it here.

### Selected foundational cases

The enforced system suite currently contains **48** fixture pairs. The nine cases below are
foundational examples rather than a complete inventory; subsequent E5, E7, E8, v0.4–v0.6, E9, E12,
E12γ and E12δ coverage is enforced by the count guard in
`src/engine/validation/goldens.test.ts`.

| caseId | proves |
|---|---|
| `cycle-single-r134a-txv-noline` | single-stage TXV, no lines — the v1 fast path (no lineDrops/charge/P1) |
| `cycle-single-r290-captube-lines` | cap-tube + 4 lumped lines + component volumes → lineDrops / P1 / P2 / charge |
| `cycle-cascade-r404a-r23-lines` | two-stage cascade with lines on both loops; cascade HX coupling |
| `cycle-single-r134a-seg8-suction` | segmented suction line (M11.4): 8 per-leg segments over the lumped scalars |
| `demo1-system` | E3/N5.1 — the "R290 chiller" demo graph as `compileGraph` + default ambient produce it (native in-app solve gate) |
| `demo2-system` | E3/N5.1 — the "Cascade −45 °C" demo graph, same bootstrap (cascade in-app solve gate) |
| `plate-e0-sample-200w` | E0 conduction on the sample plate (no channels, no provenance keys) |
| `plate-e1-sample-synthetic` | E1 per-channel march with the 16-pt constant synthetic SatTable embedded verbatim |
| `plate-e1-sample-r134a` | E1 march with a real-fluid SatTable rebuilt from CoolProp via the `satTableBuild` range policy |

The demo-system pair is bootstrapped once by `scripts/generate-goldens.mjs`
from `src/store/demos.ts` + `compileGraph()` (E3/N5.1) — see
`validation/README.md` for the bootstrap rule.

### Determinism policy

> Truth results are byte-identical per backend; f32 previews are
> device-stable, always badged, never persisted.

`determinismGuard.test.ts` enforces the mechanism behind that sentence: it
statically scans every non-test source file under
`src/engine/{cycle,plate,worker,validation,coupled}`, plus `src/engine/format.ts`
and the two mirrored presentation-math modules
`src/ui/platelab/{slice,streamlines}.ts`, and fails the build if `Date.now`,
`Math.random`, `navigator.hardwareConcurrency`, or a host-locale-dependent
formatter (`toLocale*`, or `Intl.` at a call site) appears outside a comment. The ledger's byte-goldens only mean anything if nothing in the
solver or generator's output path can vary run to run.

The locale tokens are there because the fixtures byte-serialize warning
MESSAGES, not just numbers: `toLocaleString()` with no locale argument renders
`1,000,000,000` on an en-US host and `1.000.000.000` on a de-DE one, which
makes a committed fixture reproducible only on the machine that froze it (it
did — see `voxelize-oversized-grid`). An explicit locale tag is not a sufficient
fix in engine code either: a Node built `--without-intl` degrades
`toLocaleString` to `String(n)` whatever tag is passed, ICU/CLDR revisions move
the bytes of option-bearing formats between Node majors, and the C++ mirror has
no `Intl` at all. Engine-authored strings
format counts through `formatCount` (`src/engine/format.ts`), pure string
arithmetic that mirrors `groupInteger` in `native/libs/app/src/units.cpp`; the
`Intl` lane belongs to the presentation boundary (`src/ui/units.ts`).

## Regeneration procedure

```
npm run goldens:check     # re-solve every case, byte-compare (CI: goldens.test.ts covers this)
npm run goldens:gen       # rewrite expected/ — refuses unless a version bumped or a file is missing
```

### The drift-vs-version-bump decision tree

When `goldens:check` (or `goldens.test.ts`) reports a mismatch for a case,
the failure message tells you which of two situations you're in — the two
messages are mirrored verbatim between `scripts/generate-goldens.mjs` and
`goldens.test.ts` so the CLI and the test suite never disagree about which
one applies:

- **Committed fixture's `engine` block differs from the current engine
  version consts** (`CYCLE_ENGINE_VERSION`, `E1_ENGINE_VERSION`):

  > Engine version bumped without regenerating goldens — run 'npm run
  > goldens:gen' and commit the reviewed fixture diff.

  This is the expected path after an intentional numeric change: you already
  bumped the version const as part of the change (see below), and just
  haven't regenerated yet. Run `npm run goldens:gen` and review the diff.

- **Committed fixture's `engine` block still matches the current consts**:

  > Numeric drift at `<caseId>` without an engine-version bump — either
  > revert the change or bump CYCLE_ENGINE_VERSION/E1_ENGINE_VERSION and
  > regenerate (docs/validation.md §Regeneration).

  This means the engine's output changed but nothing declared that the
  numerics were supposed to change. Treat this as a bug until proven
  otherwise: either your change unintentionally altered results (revert or
  fix it), or it was intentional and you forgot to bump the version const —
  in which case, bump it and follow the procedure below.

`goldens:gen` (`generate-goldens.mjs --write`) enforces the same rule at the
write step: it **refuses** to overwrite an expected file whose fixture
`engine` block still matches the current consts, printing:

> Refused to overwrite (design §1.3): goldens are pinned to
> `<cycle>/<e1>` and the engine constants still match. If you intentionally
> changed numerics, bump the engine version const in the same commit, then
> rerun with --write. To overwrite anyway (NOT for numeric changes):
> --force.

To regenerate on purpose:

1. If you intentionally changed engine numerics, bump
   `CYCLE_ENGINE_VERSION` (`src/engine/cycle/constants.ts`) and/or
   `E1_ENGINE_VERSION` (`src/engine/plate/channels/couple.ts`) **in the same
   commit** as the change that caused the drift.
2. Run `npm run goldens:gen` and review the fixture diff (below).
3. To overwrite without a version bump — fixture bootstrap or a pure
   formatting migration only, **never** for a numeric change — pass
   `--force`: `node scripts/generate-goldens.mjs --write --force`.

Running `--write` twice produces byte-identical files (the canonicalizer is
pure; no timestamps or absolute paths are ever emitted), so a clean second
run is a good sanity check that the regeneration itself was deterministic.

### Review checklist for a golden diff

Before approving a PR that touches `validation/golden/expected/`:

- [ ] The engine consts (`CYCLE_ENGINE_VERSION` and/or `E1_ENGINE_VERSION`)
      are bumped **in the same commit** as the fixture diff — a fixture diff
      with no version bump in the same commit means an accidental drift
      slipped through, not an intentional change.
- [ ] The diff is limited to `validation/golden/expected/` (plus the
      version-const change and whatever engine source caused it). If
      `cases/` also changed, that's a separate, harder-to-audit review —
      make sure it's intentional and explained.
- [ ] The physics rationale for the numeric change is recorded in the commit
      message — not just "regenerated goldens," but *why* the numbers moved
      (which correlation, constant, or algorithm changed and in which
      direction you expect the result to shift).
- [ ] `expected/**` is marked `-diff linguist-generated=true` in
      `.gitattributes` on purpose — GitHub won't render a line-by-line diff
      of the per-voxel arrays. Reviewing "does this fixture look right" means
      re-running `goldens:check` locally and reading the pass/fail, plus
      spot-checking a few scalar fields (Rjc, mdot, warning codes) by eye if
      you're suspicious, not scrolling a JSON diff.

### Environment provenance rule (Node major + platform)

Every expected fixture records `nodeMajor` and `platform` — the environment
that generated it. This exists because V8's `Math.*` implementations drift
very slightly (ULP-level) between major versions AND between OS builds, and
the byte-gate has zero tolerance. The byte gate therefore applies only in a
matching environment; anywhere else (e.g. ubuntu CI checking Windows-born
fixtures) BOTH gates switch to the tolerance parity gates from `parity.ts`:
`goldens.test.ts` has always done so, and `scripts/generate-goldens.mjs
--check` does too as of 2026-09-27 — until then it stamped the LIVE
`nodeMajor`/`platform` into the payload it byte-compared, so off the minting
box all 48 cases failed on the environment leaf and were reported as numeric
drift. Add warning-set identity — a genuine cross-platform
certification using the same machinery the native port will use. Module
goldens byte-gate only on their generation platform (the native ctest
consumer reads tolerance metadata, never bytes). CI pins **Node 24**
(`.github/workflows/ci.yml`) to match the fixtures. If you ever bump the
Node major the project targets:

1. Run `npm run goldens:check` first. If everything still matches, you got
   lucky — Node's `Math.*` output didn't move for these inputs, and you can
   bump `nodeMajor` in the fixtures with `--force` (pure metadata change, no
   numeric review needed).
2. If it doesn't match, you're in the drift case above: the committed
   `engine` block hasn't changed, so the message will say "Numeric drift ...
   without an engine-version bump" even though the real cause is the Node
   upgrade, not an engine change. Regenerate with `--force`, and record in
   the commit message that the diff is Node-major-provenance drift, not an
   engine change, so a future reader isn't misled by the generic message.

## Bench campaign how-to

The bench harness (`src/engine/validation/bench.ts`,
`scripts/validate-bench.mjs`) checks the engine's predictions against a real
measurement campaign on Thermetery hardware. Per Decision of Record 7 (`docs/PLAN-E1-native.md`):
*"Bench validation: harness now, data when ready."* The harness, CSV schema,
and CLI ship now; the templates and examples in `validation/bench/example/`
are synthetic. The harness is not a gate on shipping the engine — running a
real campaign happens whenever Thermetery rig time is available.

### Sequencing: single-phase water first

Run the campaign in this order:

1. **Single-phase ΔP-vs-flow, water, ≥8 points spanning ≥3× flow range.**
2. **Rjc at ≥3 loads**, once (1) passes.

This order is deliberate. A single-phase water sweep isolates the geometry
pipeline and the friction (Darcy/Churchill) model from anything to do with
boiling — no phase change, no correlation uncertainty from GW/Cooper/
Kandlikar. Fitting a **power-law shape exponent** (`dP \approx c \cdot \dot{m}^n`) to that sweep
and comparing the measured and predicted `n` factors out any constant
geometry- or roughness-driven bias: if the exponent matches but the
magnitude is off by a clean scale factor, that's a friction-factor or
roughness calibration issue, not a geometry-model bug. Only after the
single-phase result is trusted does an Rjc campaign (which involves the
conduction + boiling heat-transfer stack) give an interpretable signal — a
miss there can then be attributed to the boiling correlation rather than
confused with a geometry/topology miss underneath it.

The adequacy thresholds are enforced by the harness itself, not just
convention: `computeAgreement` marks a dpFlow report `adequate: false` (and
the CLI exits 2) if there are fewer than 8 points, or if `\max(\dot{m})/\min(\dot{m}) < 3`.

### Sensor-layout map requirement

Every `cryobench-bench-rjc-v1` row carries a `sensor_layout_id` (e.g.
`SL-A`). This id must reference a sensor-placement diagram kept with the rig
log — a bare "Rjc = 0.048 K/W" number is not reproducible or auditable
without knowing exactly where `T_case_K` was measured on the plate. Do not
invent a new `sensor_layout_id` for a placement that isn't documented
somewhere durable (the rig log, not just tribal knowledge).

### CSV authoring rules

- **Strict SI.** No unit conversions inside the file — if your DAQ logs °C
  or psi, convert before writing the CSV.
- **Unit-suffixed columns**, exact names, exact order. The three measurement
  schemas:
  - `cryobench-bench-dpflow-v1`: `test_id,mdot_kg_per_s,dP_Pa,T_in_K`
  - `cryobench-bench-rjc-v1`: `test_id,Q_W,T_case_K,T_coolant_in_K,mdot_kg_per_s,sensor_layout_id`
  - `cryobench-bench-predicted-v1`: `test_id,predicted_dP_Pa` or
    `test_id,predicted_Rjc_K_per_W` (whichever metric), plus a `# source:`
    metadata line.
- **No extra columns.** An unrecognized, missing, extra, or reordered column
  is a hard parse error (`requireColumns` in `bench.ts`) — there is no lenient
  mode. This is intentional: a mislabelled or non-SI file must never be
  silently misinterpreted.
- **Unique `test_id`.** Duplicate ids are rejected at parse time.
- **Metadata header**: `#`-prefixed `key: value` lines before the header row
  — see `validation/bench/example/rig-metadata-template.csv` for every key,
  explained inline (units, how to obtain each value, the `rig_id` naming
  convention, and how to compute `stl_sha256`). That template is the
  copy-paste starting point for a new campaign file; don't hand-roll the
  header block from scratch.
- **Fail-closed on physical magnitudes.** `mdot_kg_per_s`, `dP_Pa`, and `Q_W`
  must be strictly positive — a zero or negative reading is treated as sensor
  garbage and rejected at parse time, rather than being allowed to poison the
  span/adequacy or log-log shape-fit math downstream (a zero flow, for
  instance, would make the span check see an infinite range and wrongly call
  a thin dataset "adequate"). Derived Rjc (`(T_case_K − T_coolant_in_K) /
  Q_W`) is checked the same way after the fact: a derived `Rjc \leq 0` means
  `T_case_K` is at or below `T_coolant_in_K` while dissipating power, which is
  nonphysical and points at a sensor swap or wiring fault, not a real
  measurement.

### Running compare mode

```
node scripts/validate-bench.mjs compare \
  --kind dpflow|rjc \
  --measured <measured.csv> \
  --predicted <predicted.csv> \
  [--json <out.json>]
```

Exit codes (from `scripts/validate-bench.mjs`, consumed by CI):

- `0` — pass or pass-with-bias
- `1` — fail
- `2` — parse error, adequacy failure, or bad usage

The CLI prints a point table (`test_id`, measured, predicted, `relErr`),
then a summary block: `metric`, `maeRel`, `biasRel`, `shape n` (dpFlow only,
with `Δn`), `passBand`, `adequate`, and `verdict`. Pass `--json <out>` to
also write the full `AgreementReport` (all per-point data plus the summary
fields) to a file.

CI runs a fixed smoke invocation against the committed synthetic examples
after the test step:

```
node scripts/validate-bench.mjs compare --kind dpflow \
  --measured validation/bench/example/dpflow-example.csv \
  --predicted validation/bench/example/dpflow-predicted-example.csv
```

### Reading MAE, bias, and shape

- **`maeRel`** — mean absolute relative error over all points:
  `mean(|relErr_i|)`. The headline number the verdict is judged against.
- **`biasRel`** — mean *signed* relative error: `mean(relErr_i)`. If
  `maeRel` and `|biasRel|` are close, the error is a consistent systematic
  offset (predictions all high or all low by about the same fraction); if
  `biasRel` is much smaller than `maeRel`, the errors are scattered
  (sometimes high, sometimes low) and don't cancel into a clean average.
- **`shapeExponent`** (dpFlow only) — the log-log least-squares power-law
  exponent `n` in `y \approx c \cdot x^n`, fit separately to the measured series and the
  predicted series against `mdot_kg_per_s`. `\Delta n = \text{predicted} - \text{measured}`
  close to zero means the two curves have the same *shape* even if their
  magnitudes differ — the friction-model exponent is right; only a scale
  factor is off.

### Verdict interpretation

| verdict | condition | meaning |
|---|---|---|
| `pass` | `maeRel \leq passBand` (0.15 dpFlow, 0.25 rjc) | Prediction agrees with measurement within the pass band. Ship it. |
| `pass-with-bias` | `maeRel > passBand`, but `\lvert maeRel - \lvert biasRel \rvert \rvert \leq 0.05` **and** (dpFlow only) `\lvert \Delta n \rvert \leq 0.2` | The error is a clean, consistent offset with matching shape — a correlation-class bias, not a model breakdown. |
| `fail` | neither of the above | Something is actually wrong: scattered error, or (dpFlow) the shape itself doesn't match. |

**Why `pass-with-bias` exists.** A clean systematic offset with a matching
shape exponent is diagnostically different from scattered disagreement: it
means the model's *functional form* is right (friction scales with flow the
way the correlation predicts) and only a scale factor — a roughness
assumption, a discharge-coefficient guess, a calibration constant nobody
measured yet — is off. That is real, useful information: it means the
engine is trustworthy *with a documented calibration factor applied on top*.
It is explicitly **not** the same as "the engine is right" — `pass-with-bias`
is a distinct verdict from `pass` precisely so nobody can point at a green
CI check and claim uncalibrated agreement.

**The calibration factor is never silently applied.** If a campaign comes
back `pass-with-bias`, the resulting scale factor must be recorded
explicitly (in the campaign write-up, the fixture, or wherever downstream
consumers can see it) and applied as a deliberate, documented correction —
never folded into the engine's constants or silently baked into a "fixed"
prediction. Silently absorbing a bias would make the next campaign's
`pass-with-bias` unfalsifiable (you'd always land back at "clean offset")
and would erase the distinction the verdict exists to preserve.

**The fail-closed rules**, restated in one place:

- Non-positive `mdot_kg_per_s`, `dP_Pa`, or `Q_W` in a measured file is a
  parse error, full stop — never a data point.
- A derived `Rjc \leq 0` is a parse-time error on the physics, not a metric input.
- The dpFlow shape/bias exemption requires actual shape *evidence*: if the
  log-log fit can't run at all (fewer than 2 points, or any non-positive
  value in either series — the fit is undefined outside the positive log
  domain), the exemption is **denied**, not trivially granted. A dataset with
  no shape evidence and an out-of-band `maeRel` is `fail`, even if the
  scatter looks clean — an unmeasured shape cannot vouch for anything.
- An unknown, missing, extra, or reordered CSV column is a hard parse error.
- A `test_id` join mismatch (measured/predicted have different id sets) is a
  hard parse error — never a partial or best-effort comparison.

## Predict mode

`scripts/validate-bench.mjs predict` is a stub today — the subcommand exists
and exits 2 with:

> predict: not implemented in v2.2 — predict mode ships with the measurement
> campaign.
> Use "compare" against a predicted CSV produced out-of-band.

Running the simulator per measured point to auto-generate a predicted CSV
was scoped as a droppable stretch for M10 (decision D-a): `compare` mode —
comparing a measured CSV against a predicted CSV produced however you like
(hand model, spreadsheet, or a future simulator run) — is the actual M10
gate. `predict` ships alongside the real measurement campaign, once
Thermetery rig time is available and there's a campaign to run it against.

## Licensed RP-948 SLHX calibration

E10γ has a separate internal harness for the licensed RP-948 temperature/mass-flow evidence. It
does not use or extend the public bench CSV kinds above: source rows remain operator-local in an
ignored directory, repository tests are synthetic, and reports contain aggregates only.

See [RP-948 SLHX UA′ calibration](validation/rp948-slhx-calibration.md) for the exact schema,
physical checks, fit/holdout procedure, and the evidence required before changing the shipped
constant.
