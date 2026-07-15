# Cryo Studio — E7 Kickoff: Non-Cycle Cooling Modes in the Plate Lab (α–δ)

Status: DRAFT — proposed 2026-07-15, pending user sign-off. Engine-first, Plate-Lab-only epic:
depends on the E4 flooded-pool machinery (`src/engine/plate/flooded/`), the E1 channel hydraulics
(`src/engine/plate/channels/`), and the E5 per-source decoration pattern (`HeatSourceRect`), NOT on
the cycle solver or on E6 (independent — E6 is inverse HVAC identification, this is forward
non-cycle plate cooling). Phase tags are Greek per the E5 naming note (α–δ; ASCII `e7/alpha` … in
branch/commit names). Companion status record to be created at adoption
(`docs/design/e7-noncycle-status.md`, per the E4 pattern). The user-approved scope (bath family,
single-phase channels, TEC stage, Plate-Lab UI + presets) is **settled** — the decisions below
record it; the "Open questions for sign-off" section lists only what genuinely remains for the
user to settle.

## What E7 is

Every cooling mode the Plate Lab ships today assumes a refrigerant that is part of a *vapor-
compression cycle*: E0 uniform-h and E1 coupled channels take their coolant state from the cycle
solve (or a manual override that stands in for one), and E4 flooded pool takes its pool pressure
and charge from the loop. But three of the most important bench-cooling techniques in this tool's
target domain — extreme-overclocking and thermal validation — are **not cycles at all**:

1. **LN2 overclocking pot** — a copper pot bolted to the die, liquid nitrogen poured in, boiling
   off to the open room. "The atmosphere is the suction line." No compressor, no condenser.
2. **Dry-ice / IPA bath** — a slurry of crushed dry ice in isopropanol held at ≈ −78.5 °C,
   the plate submerged in it, heat carried away by natural convection. No refrigerant loop.
3. **Direct waterblock (single-phase watercooling)** — a coolant loop that never boils; water
   is pumped through internal channels and carries heat away as sensible temperature rise. The
   loop's chiller *is* a cycle, but the plate sees only a fixed inlet temperature and mass flow.

A fourth, orthogonal capability rides alongside all of them:

4. **TEC (thermoelectric / Peltier) stage** — a solid-state heat pump inserted between the die and
   the plate, driven by a user-set current, that actively pumps heat *up a temperature gradient*
   so the die can sit below the plate temperature. It composes with any of the plate cooling modes
   above (or with the existing E0/E1/E4 modes).

E7 adds all four to the Plate Lab, engine-first with goldens and native parity per milestone, then
a shared UI pass with loadable preset designs. The unifying engineering observation is that the E4
flooded-pool solver already contains most of the substrate: a **damped-Picard outer loop on the
wall-temperature field over submerged faces**, a **pure fill-level-from-quantity inverse over the
bbox-minus-solid free-volume profile**, a **submerged-face classifier**, and the Cooper/Zuber
closures. The bath family reuses that substrate directly; single-phase channels reuse the E1 flow
split + geodesic + outer loop with a sensible march swapped in; TEC is a small affine fixed point
around the (linear-in-loads) plate solve.

## Decisions of record (proposed — need your sign-off)

### Bath family (LN2 pot + dry-ice bath)

- **D-E7-1 One new `wettedMode: 'bath'`, discriminated by a runtime-only `bath?: BathSpec` — NOT a
  new wetted mode per fluid, NOT folded into `floodedPool`.** The LN2 pot and dry-ice bath are the
  "bath family": they share fill-from-poured-amount, submerged-face classification, and the outer
  damped-Picard structure, but differ in the per-face closure (nucleate pool boiling vs natural
  convection). Representing them as ONE new `WettedMode` value (`'bath'`) carrying a discriminated
  `BathSpec { family: 'nucleatePool' | 'naturalConvection'; … }` keeps the enum from proliferating
  and matches the task's "bath family beside flooded" framing. `floodedPool` (E4) is left
  **byte-frozen** — its two goldens (`plate-flooded-r134a`, `plate-flooded-charge`) must not move.
  The discriminant is the PHYSICS closure, not the fluid, so LN2-pot ≡ `nucleatePool` + Nitrogen +
  open-atmosphere and dry-ice-bath ≡ `naturalConvection` + IPA + fixed bath-T are *configurations*
  of the family, documented as the two shipped presets. Native: `cryo::WettedMode` gains `Bath`;
  the exhaustive switch in `simulate.cpp:224-235` gains a `case Bath: mode = AllExceptBase` (the
  wetted SET is identical to flooded — every exterior-reachable face except the base; the
  liquid-level cutoff is bath policy applied at the Robin build, exactly as flooded does, verified
  fact #8). Absent `bath` on any existing case ⇒ byte-identical (the new enum value is never
  selected by the 15 goldens).

- **D-E7-2 The bath outer loop is a controlled duplicate of the flooded loop, closure-pluggable —
  the E4 flooded solver is NOT refactored.** A new `src/engine/plate/bath/` module owns the family,
  structured like `flooded/index.ts` but with the per-face `h(ΔT)` closure injected: LN2 uses the
  EXACT Cooper closure the flooded solver uses (`cooperPoolH` reused at `q=1` for K, then
  `q = (K·ΔT)^(1/0.33)`, `h = q/ΔT` — `flooded/index.ts:304-324`), dry-ice uses the new
  Churchill-Chu natural-convection closure (D-E7-6). Rationale: the flooded solver is a
  byte-frozen golden reference; extracting a shared outer loop would risk drift on the two flooded
  goldens and complicate the 1:1 native mirror. Deliberate local duplication of a small,
  well-specified loop (the `ziviVoidFraction`/cryoparity-duplication precedent, CLAUDE.md
  "Grep-guarded determinism" + `level.ts:80-92`) is cheaper and safer than a refactor. **Per-family
  relaxation, pinned:** LN2 (Cooper-dominated, Picard gain ≈ −2) uses ω = 0.4 with the two-growth
  safeguard → 0.25 step, exactly as flooded (`flooded/index.ts:87-89`); dry-ice (natural
  convection, `h ∝ ΔT^{1/4}`, self-contractive map) uses ω = 1.0 with the same growth safeguard,
  exactly as the E1 wall loop (`couple.ts:80-82`). Fixed evaluation cap, best-iterate fallback +
  `BATH_OUTER_NOT_CONVERGED`, final polish solve at 1e-6 — all mirrored from flooded. Determinism
  rulebook §8 "outer CHT" row applies verbatim (nothing finite-differences through it; tol-exit is
  data-deterministic).

- **D-E7-3 Fill level from the poured amount reuses the pure E4 level machinery.** The user
  specifies the amount of coolant poured as **volume (m³) OR mass (kg)** (`BathSpec.poured:
  { volumeM3?: number; massKg?: number }` — exactly one). The engine reuses
  `buildFreeVolumeProfile(grid, kminSolid, kmaxSolid)` (`level.ts:52-72`, the bbox-minus-solid
  vessel profile) and finds the level L with `freeVolumeBelow(profile, L) = V_pour`
  (`level.ts:123-132`), by the same monotone bisection `solveLevelFromCharge` uses. Mass → volume
  via the bath liquid density (`V_pour = massKg / ρ_liq`). This is SIMPLER than the E4
  `chargeInverse` (no external inventory, no vapor-inventory constraint — the pot is OPEN, vapor
  escapes) so no cycle result is consumed. Boiling void-swell of the below-level column is **not**
  modeled at fill (quasi-static liquid-displacement level; a bath is not a swelled evaporator
  column) — recorded as a fidelity limitation, out of scope (below). Over-pour (V_pour > total
  free volume) pins L = 1 with `BATH_OVERFILLED` and continues; a zero/negative pour pins L = 0
  with `BATH_EMPTY` (critical — nothing to solve).

- **D-E7-4 LN2 pot props = CoolProp Nitrogen (R728), same worker table path as flooded; open to
  atmosphere.** Nitrogen IS in CoolProp; at the default 101325 Pa, Tsat ≈ 77.4 K, reduced pressure
  pr ≈ 0.03 and M = 28 g/mol both sit **inside** the Cooper fitted envelope (pr ∈ [0.001, 0.9],
  M ∈ [2, 200] g/mol, `flooded/index.ts:105-109`) — the LN2 pool reuses the Cooper closure with no
  extrapolation and no new correlation (verified fact #3). The worker builds a `SatTable` over
  [0.4, 1.6]·pressure via a `prepareBathRun` twin of `prepareFloodedRun`
  (`channelsPrep.ts:102-127`). Open-atmosphere semantics: the vapor space above the level is
  adiabatic (`floodVaporH = 0` equivalent — no Robin entry above the level, `robin.ts:94`), the
  pressure is fixed at the user's ambient value (no cycle back-pressure), and boil-off leaves the
  system. `BATH_OPEN_ATMOSPHERE` (info) pins the caveat on every LN2 result.

- **D-E7-5 Dry-ice bath props = a hardcoded, provenance-cited IPA (isopropanol) liquid-property
  table — CoolProp has NO isopropanol.** The bath is a *fixed-temperature single-phase liquid*
  (default 194.7 K, user-adjustable), so there is no saturation dome and no `SatTable`: what the
  natural-convection closure needs is subcooled-liquid ρ, μ, k, cp, and the volumetric thermal-
  expansion coefficient β at the bath temperature. Ship a small `bath/ipaProps.ts` table (a
  handful of temperature points bracketing 190–200 K) with a mandatory `provenance` field per the
  E5 materials-table discipline (D-E5-3): each value cites its source (NIST WebBook /
  Yaws' Handbook of Thermophysical Properties / DIPPR — the plan does NOT ship fabricated numbers;
  the [F]/[O] agent populates from cited literature at α). `BATH_IPA_PROPS_RANGE` (info) fires when
  queried outside the tabulated range; `BATH_SLURRY_UNCERTAINTY` (info) pins the slurry caveat (the
  194.7 K figure is the CO₂ sublimation temperature at 1 atm; a real crushed-dry-ice/IPA slurry
  sits slightly warmer and is spatially non-uniform — the tabulated properties carry that
  uncertainty). Note the freezing check: IPA freezes ≈ 184 K, so 194.7 K is a valid liquid bath;
  a user bath-T below the tabulated floor warns rather than extrapolating into the solid.

- **D-E7-6 Natural-convection closure = Churchill-Chu by submerged-face orientation, with a shared
  characteristic length.** The plate wall is *warmer* than the bath (the die heats it; the bath is
  the cold sink), so each submerged face rejects heat by natural convection with h = Nu·k_liq/L_c,
  `Ra = g·β·(T_w − T_bath)·L_c³·Pr / ν²`, orientation-dependent Nu:
  - **Vertical faces** (±x, ±y normals): Churchill-Chu 1975 vertical plate,
    `Nu = {0.825 + 0.387·Ra^{1/6} / [1 + (0.492/Pr)^{9/16}]^{8/27}}²` (all-Ra form).
  - **Horizontal hot-face-up** (+z normal, facing up into the liquid — e.g. the pot interior
    floor): `Nu = 0.54·Ra^{1/4}` (10⁴ < Ra < 10⁷), `0.15·Ra^{1/3}` (10⁷ < Ra < 10¹¹)
    (McAdams / Lloyd-Moran).
  - **Horizontal hot-face-down** (−z normal): `Nu = 0.27·Ra^{1/4}` (10⁵ < Ra < 10¹⁰).

  Face orientation is DERIVED from the existing wetted-face data — the void-cell minus solid-cell
  linear-index delta gives the normal direction (`couple.ts:218` already carries
  `faces.wettedVoid[f]` alongside `faces.wetted[f]`), so no voxelizer change is needed. **Shared
  characteristic length** `L_c` = the submerged solid z-extent (`(zLevel − zBottom)`), NOT the
  per-voxel-face `dx`: a single dx² face is not a physical plate, so a per-face L_c is unphysical
  (a Rayleigh number at dx ≈ 1 mm collapses to the conduction limit). Using the submerged height as
  the plate-scale L_c for every face is the defensible lumped choice at this fidelity — recorded as
  a modeling decision with a documented ±class caveat (`AccuracyClass 'correlation30'`), and flagged
  as the lower-confidence decision in this milestone (Open questions do NOT reopen it — it is an
  engineering call, not user scope). The correlation constants live in `channels/correlations.ts`
  (the pure `[O]-with-[F]-review` module that already holds `singlePhaseNu`/`cooperPoolH`/`zuberCHF`),
  `churchillChuVerticalNu` / `horizontalPlateNu` added beside them.

- **D-E7-7 New bath outputs + `bath?: BathResult` result contract (present IFF `wettedMode ===
  'bath'`, the channels/flooded presence rule) + new warnings.** After the accepted bath solve,
  decorate:
  - **boil-off rate** (LN2 only): `ṁ_boil = Q_liq / hfg` (kg/s), where `Q_liq` is the submerged
    pool duty the flooded solver already computes (`Q` in `flooded/index.ts:337-340`) and
    `hfg = hG − hF` at pot pressure; volumetric `L/h = (ṁ_boil / ρ_liq)·1000·3600`.
  - **quasi-static time-to-dry** (LN2 only): `t_dry = m_poured / ṁ_boil` (s) — the user-specified
    poured mass divided by the *initial-fill* boil-off rate. This is a snapshot, not a transient:
    as the level drops, submerged area and duty fall, so the true dry-out is LONGER; the caveat is
    documented and the number is badged quasi-static (no transient physics — F2/out-of-scope).
  - **CHF margin** (LN2): reuse `zuberCHF` (`correlations.ts:380`); `BATH_CHF_MARGIN` at ratio ≥ 0.7
    (warning) / ≥ 1.0 (critical) — the flooded threshold model (D-E4 `FLOODED_CHF_MARGIN`) with a
    bath-namespaced code so the message is honest ("LN2 pot", not "flooded pool").
  - **film-boiling caution** (LN2): `BATH_FILM_BOILING_RISK` (warning) when the peak wall superheat
    `max(T_w − Tsat)` exceeds a pinned nucleate-validity threshold — the nucleate correlation is
    out of validity there and E7 explicitly does NOT model film/transition boiling (no
    Bromley/transition; the plan warns and reports the best nucleate estimate, matching the task
    scope). The threshold value is pinned at the α.0 contract from the LN2 boiling curve
    (order ~10 K superheat; exact value [F]-reviewed against literature).
  - `BathResult` fields (pinned serialization order): `family`, `levelFraction`, `levelHeightM`,
    `submergedArea`, `poolDuty`, `boiloffKgS?`, `boiloffLh?`, `timeToDryS?`, `chfRatio?`, `Tbath?`
    (dry-ice), `peakWallSuperheat?` (LN2). LN2-only and dry-ice-only fields are post-assigned by
    family so absence is real. New codes: `BATH_CHF_MARGIN`, `BATH_FILM_BOILING_RISK`,
    `BATH_OPEN_ATMOSPHERE`, `BATH_SLURRY_UNCERTAINTY`, `BATH_IPA_PROPS_RANGE`, `BATH_OVERFILLED`,
    `BATH_EMPTY`, `BATH_NO_SUBMERGED`, `BATH_OUTER_NOT_CONVERGED`, `BATH_TABLE_MISSING`,
    `BATH_SOURCE_MISSING` — all registered in `warnings_registry.cpp` (D-E7-15). The final code list
    is frozen at α.0.

### Single-phase channel mode (watercooling / waterblock)

- **D-E7-8 Single-phase is a discriminant on `ChannelFlowSpec`, not a new wetted mode; it reuses
  the E1 hydraulics and never calls the boiling closure.** Add `ChannelFlowSpec.phase?:
  'twoPhase' | 'singlePhase'` (absent ⇒ `'twoPhase'`, so the two `plate-e1-*` goldens stay
  byte-identical). `'singlePhase'` reuses: the sealed-port classification + labelling
  (`label.ts`), geodesic binning (`geodesic.ts`), the parallel-channel flow split
  (`flowSplit.ts` — `splitFlow` takes a per-channel march callback, `couple.ts:289-307`), the
  conduction solve, and the outer damped-Picard wall loop. It swaps: a NEW **sensible march**
  (`channels/singlePhase/march.ts`) that evolves enthalpy by `h_out = h_in + Q_bin/ṁ` and
  temperature by `dT = q/(ṁ·cp)` with NO quality/void, and a NEW **single-phase h-field**
  (`channels/singlePhase/hField.ts`) that sets `h = singlePhaseNu(Re, Pr)·k_liq/Dh`
  (`correlations.ts:100` — already shipped) at the local liquid state. `gungorWinterton`,
  `kandlikar`, `cooperPoolH`, `zuberCHF`, `wallFlux.ts` are NEVER reached. Fluid is R718 (Water),
  fixed inlet temperature + mass flow; `ChannelFlowSpec.inletTemperature?: number` (K) replaces the
  `inletEnthalpy`/`inletQuality` inputs on the single-phase path (the worker resolves it to props;
  see D-E7-9). A parallel orchestrator `channels/singlePhase/couple.ts` (or a `phase` branch inside
  `runCoupledChannels`) drives the reuse — [F] decides the exact seam at β.0; the constraint is
  that already-mirrored two-phase files are not edited without a same-commit native twin.

- **D-E7-9 Single-phase liquid props = a dedicated subcooled liquid-property table keyed on
  TEMPERATURE, built worker-side; the `SatTable` liquid side is explicitly REJECTED.** The
  `SatTable` samples saturated-liquid props at `Tsat(P)` (`satTable.ts`, verified fact #4). A cold
  waterblock runs its water far below `Tsat(P)` (e.g. 300 K inlet at 1 bar, where `Tsat = 373 K`) —
  saturated-liquid μ/ρ/cp/k at 373 K are wrong by up to ~2× (μ especially) for 300 K water, so the
  sat-liquid approximation would silently corrupt Re, Pr, and h. Instead the worker builds a small
  `LiquidPropTable` (a `SatTable`-shaped twin) sampling `PropsSI('D'/'V'/'L'/'C', 'T', T, 'P', P,
  'Water')` over `[T_inlet, T_inlet + ΔT_adiabatic_max]` at the operating pressure, C¹-interpolated
  in T (reuse the Fritsch-Carlson interpolator from `satTable.ts`); the sensible march evaluates
  props at the *local* fluid T so h tracks the temperature rise. `prepareSinglePhaseRun` (a
  `channelsPrep.ts` twin) owns the build; a build failure ⇒ `SP_PROPS_RANGE` critical + uniform-h
  fallback (the E1 fallback discipline). Rejected alternatives recorded: (a) sat-liquid side
  (wrong, above); (b) constant-inlet-property march (defensible for tiny ΔT but silently wrong for
  a hot block — kept only as a documented degraded mode, not the default).

- **D-E7-10 Single-phase reuses `PlateChannelsResult` with a `phase` discriminant; exit
  TEMPERATURE is the meaningful output.** Rather than a parallel result type, populate
  `PlateChannelsResult` with `exitQuality = null`, `exitSuperheat = 0`, `dryout = false`,
  `dryoutMarginK` unused, and let the per-bin `Tf` profile carry the sensible temperature rise (the
  exit T is `Tf[last]`); add `ChannelResult.phase?: 'singlePhase'` and a channels-level
  `mixedExitTemperature?: number`. This keeps the native `PlateChannelsResult` mirror and the
  canonical dump (`plate_cli_json.cpp`) one shape. Provenance stamps the single-phase engine
  version (D-E7-15). A key honesty gate: `SP_BOILING_ONSET` (warning) when any local
  `T_w > Tsat(P)` — the water is actually boiling and the single-phase model under-predicts h; the
  waterblock is being run past its regime. New codes: `SP_PROPS_RANGE`, `SP_BOILING_ONSET`,
  `SP_HIGH_EXIT_DT` (info) — registered at β.0; the E1 split warnings (`LEDINEGG_RISK`,
  `FLOW_MALDISTRIBUTION`, `CHANNEL_SPLIT_NOT_CONVERGED`, `CHANNEL_OUTER_NOT_CONVERGED`) are reused
  as-is.

### TEC (thermoelectric / Peltier) stage

- **D-E7-11 TEC input lives per-`HeatSourceRect` as `tec?: TecStageSpec`, mirroring E5's per-rect
  `contactResistance`.** A TEC is a stage on a specific heat source (a plate can carry TEC-staged
  and direct sources side by side; users compare configurations on one plate — the D-E5-4
  rationale). `TecStageSpec = { qMax, dtMax, iMax, vMax, thRef, current, modules? }` (datasheet
  maxima at the reference hot-side temperature `thRef`, plus the user-set drive `current` and
  optional series/parallel `modules` count, default 1). Absent ⇒ byte-identical (the E5 fast-path
  discipline). Declared AFTER `contactResistance` on both sides so native brace-init literals stay
  arity-stable (the E5 field-order rule, `types.ts:424`).

- **D-E7-12 Datasheet → (α, R, K) by the standard maximum-parameter derivation; the governing
  equations are pinned.** From `Qmax, ΔTmax, Imax, Vmax` at hot-side ref `Th_ref` (per module):
  `α = Vmax / Th_ref`, `R = (Th_ref − ΔTmax)·Vmax / (Th_ref·Imax)`,
  `K = (Th_ref − ΔTmax)·Vmax·Imax / (2·Th_ref·ΔTmax)` (the textbook closed-form inversion of the
  ideal single-stage TEC equations from datasheet maxima; the exact constants are [F]-reviewed
  against the source at γ, the correlation-constant discipline). `modules` scale α, R, K by the
  series/parallel arrangement. Governing equations at drive current I:
  `Qc = α·I·Tc − ½·I²·R − K·(Th − Tc)`, `Qh = α·I·Th + ½·I²·R − K·(Th − Tc)`,
  `V = α·(Th − Tc) + I·R`, `P_elec = V·I = Qh − Qc`, `COP = Qc / P_elec`. The derivation and
  constants live in the engine (`plate/tec.ts`), NEVER in UI (the solver-knowledge rule).

- **D-E7-13 TEC couples to the plate as an affine fixed point on the TEC-rect base temperatures;
  it composes with any cooling mode.** The die dissipates `Q_die` at the TEC cold face; the cold
  load `Qc = Q_die` is fixed. With the plate-side base temperature `Th` known under a rect, `Tc`
  falls out linearly: `Tc = (Q_die + ½·I²·R + K·Th) / (α·I + K)`, and the heat delivered INTO the
  plate is `Qh = Q_die + α·I·(Th − Tc) + I²·R` (die power + electrical power). The plate solve then
  applies `Qh` (not `Q_die`) as the Neumann load at that rect and returns a new `Th`. Because the
  plate solve is LINEAR in loads (E5 verified fact #5) and `Qh` is affine in `Th`, the fixed point
  on the vector of TEC-rect base temps converges in a few damped-Picard steps — near closed-form on
  the uniform-h path, a small outer loop on the E1/bath paths (fixed cap, best-iterate fallback +
  `TEC_NOT_CONVERGED`, determinism §8). It **composes with any plate cooling mode** because it only
  changes the applied load and reads back the base temp — E0, E1, E4 flooded, and E7 bath /
  single-phase all present the same `TbaseAvg`-under-rect interface. Composition with E5
  `contactResistance` on the same rect: the TEC gives the cold-face temperature `Tc`; a present
  `contactResistance` then applies ABOVE `Tc` (`T_junction = Tc + (Q_die/(w·d))·R″·1e-6`), i.e. the
  die → TIM → TEC-cold-face stack. (The TIM between TEC hot face and plate is folded into the
  plate-side base reading for v1; a separate TIM2 is out of scope — see Open questions.)

- **D-E7-14 TEC outputs = `tecStages?: TecStageResult[]` (present IFF any rect carries `tec`) +
  warnings.** Per stage (pinned order): `label?`, `current`, `alpha`, `R`, `K`, `Tc`, `Th`, `Qc`,
  `Qh`, `powerElec`, `COP`. New codes: `TEC_OVERCURRENT` (I > Imax, warning), `TEC_DELTA_T_EXCEEDED`
  (Th − Tc ≥ ΔTmax → no net pumping, warning/critical by margin), `TEC_NO_COOLING` (Qc ≤ 0: the
  stage heats the die at this current/ΔT — the classic over-driven Peltier failure, warning),
  `TEC_NOT_CONVERGED` (outer cap hit, warning). Registered at γ.0.

### Cross-cutting

- **D-E7-15 Engine versioning: bump NOTHING that already exists; every new path stamps its own
  semver.** No E7 change touches a numeric output on an existing path (all four features are
  opt-in, absent ⇒ byte-identical), so `CYCLE_ENGINE_VERSION` and `E1_ENGINE_VERSION` are NOT
  bumped (the convention: bump only when numeric outputs change on existing paths, CLAUDE.md
  Validation). Each new solver path stamps a NEW `ResultProvenance.engineVersion`:
  `E7_BATH_ENGINE_VERSION = 'e7-bath-0.1.0'`, `E7_SP_ENGINE_VERSION = 'e7-sp-0.1.0'`,
  `E7_TEC_ENGINE_VERSION = 'e7-tec-0.1.0'` (TEC composes, so it stamps into the composed result's
  provenance alongside the base mode's version, or as a `tecEngineVersion` on the TEC block — [F]
  decides at γ.0). The golden `engine` block in `caseRunner`/`goldens.test.ts:129` learns the new
  keys so a bath/sp/tec version bump-without-regenerate is caught exactly like `cycle`/`e1` today.
  New warning codes are registered in `native/libs/core/src/warnings_registry.cpp` (each anchored
  to its TS emission site, the existing pattern) — a native ctest already asserts every emitted
  code is registered.

- **D-E7-16 New `PlateDesignPreset` mechanism; geometry is PARAMETRIC/procedural, not a bundled
  binary STL.** There is no plate-*design* preset today (verified fact #12): `demos.ts` is
  cycle designs (nodes+edges), `presets.ts` `loadPresets` is load-map *layouts* only, and meshes
  arrive by STL import or `generateSamplePlate`. E7 adds `PlateDesignPreset` (`src/engine/plate/
  designPresets.ts`, mirrored in `native/libs/plate/src/presets.cpp`) bundling `{ id, name,
  description, buildMesh: (params) => TriangleMesh, wettedMode, material, hCoolant?/Tcoolant? |
  bath? | channels?, load: LoadPreset-ref, ports? }`. A store action `loadPlateDesignPreset`
  seeds the plate slice (mesh + config). Geometry is **parametric procedural** (a `buildMesh`
  generator producing a watertight `TriangleMesh`, like `generateSamplePlate`), NOT a shipped
  binary STL: deterministic, adjustable, watertight-by-construction (voxelizer-friendly), and free
  of binary-asset provenance/licensing overhead — matching PLAN-v2's "generic + CC0 only,
  procedural" asset posture. Three presets ship in δ: an **LN2 pot** (base slab + walls, open top;
  interior flood-fills as boundary-reachable void ⇒ allExceptBase wets the interior, base = die
  face — verified fact #8), a **dry-ice pot** (same family, wider/shallower), and a **waterblock**
  (a slab with an internal channel + inlet/outlet `PortRegion`s for `internalChannels` + the
  single-phase spec — the highest-effort generator, since it must produce an enclosed cavity with
  two ports). If a realistic imported STL is ever wanted it goes under `assets/` with an
  `assets/CREDITS.md` provenance entry (CC0/self-modeled), but v1 is parametric.

- **D-E7-17 Per-milestone web+native ENGINE twins and goldens; UI panels batched into δ.
  Delegation tiers as D-E5-5/D-E6-8.** Physics lands web-first with tests/goldens, then transliterated
  1:1 into `native/libs/plate/` in the SAME milestone (NOT the E6 deferred-δ deviation — E7 keeps
  the E4/E5 per-milestone native-parity discipline for the *engine*, which is the risky, drift-prone
  part). What IS batched into δ is the *presentation* surface: the three features share one Plate Lab
  UI (`src/ui/platelab/` ↔ `native/apps/cryostudio/ui/platelab/`, byte-verbatim strings), the store
  selectors that assemble the runtime specs (`plateInput.ts` + `PlateInputState` — a `[F]` contracts
  file), design-file persistence of the new UI controls (`designFile.ts` +
  native `design_file.cpp`/`loadMapToOjson`), and units-boundary formatters (`units.ts`, append-only)
  — porting one shared UI once at δ beats porting it three times. Compensating control (the D-E6-7
  discipline): no web edits to already-mirrored engine files during α–γ without a same-commit native
  mirror. New golden prefixes `plate-bath-*`, `plate-sp-*`, `plate-tec-*` are added additively
  (`validation/` additive-only within the epic), each wired through `validation/golden/
  native-ownership.json` as **delegated** to a new specialized ctest owner (`bath_golden_test`,
  `singlephase_golden_test`, `tec_golden_test`) — the cryoparity aggregate runner executes only
  `run-cycle`/`run-plate-e0` and records everything else as delegated (verified fact #9), so no new
  aggregate-runner code is needed, only ownership entries + the ctest owners. Each new case bumps the
  `goldens.test.ts` count guard (`.toBe(15)` → 16, 17, …, verified fact #11) and extends the native
  `system_test.cpp` `buildInput` field parser (CLAUDE.md Validation). [S]/[O]/[F] tiers, stuck-report
  rule, and adversarial review before every [F] gate as D-E3-6/D-E4-6/D-E5-5.

## Corrections of record / verified facts (executor briefs must not re-derive these wrong)

1. **The E4 flooded solver already IS an LN2 pool-boiling solver at a fixed level.** `runFloodedPool`'s
   M1 user-set-level path (`flooded/index.ts:517-531`) does exactly: classify submerged faces
   (`classifySubmerged`), evaluate the exact Cooper closure at the lagged wall field
   (`evalG`, `:304-351`), damped-Picard on the wall field (ω = 0.4, growth safeguard), final polish
   solve at 1e-6, and Zuber-CHF diagnostic (`:403-419`). Swap the fluid to Nitrogen and drive the
   level from a poured amount and it is an LN2 pot — the bath module reuses this structure (D-E7-2),
   it does not reinvent boiling physics.
2. **The level machinery is PURE and directly reusable for bath fill.** `buildFreeVolumeProfile`,
   `freeVolumeBelow`, `solveLevelFromCharge`, `classifySubmerged`, `floodedZLevel` (`level.ts`,
   `robin.ts`) take plain numbers, no props/solver calls. Bath fill = `freeVolumeBelow(profile, L) =
   V_pour` by the same monotone bisection (D-E7-3); no new numerics.
3. **Nitrogen is in CoolProp and sits INSIDE the Cooper envelope; IPA is NOT in CoolProp.** N₂ at
   101325 Pa: Tsat ≈ 77.4 K, pr ≈ 0.03 ∈ [0.001, 0.9], M = 28 g/mol ∈ [2, 200] — no extrapolation,
   the `COOPER_RANGE` guard never fires for the LN2 preset. Isopropanol has no CoolProp fluid, which
   is WHY the dry-ice bath needs the hardcoded provenance-cited liquid table (D-E7-5), and why the
   dry-ice closure is single-phase natural convection (no dome) not pool boiling.
4. **`SatTable` is saturation-only — there is no subcooled-liquid-at-arbitrary-T path in it.** Every
   column is sampled at `Q=0`/`Q=1` on the dome (`satTable.ts:213-228`); `at(P)` returns dome
   properties at `Tsat(P)`. Single-phase subcooled water props at the actual (cold) fluid T are NOT
   obtainable from it — hence the dedicated T-keyed `LiquidPropTable` (D-E7-9). Reusing the sat-liquid
   side would be silently wrong for any waterblock whose inlet T is well below `Tsat(P)`.
5. **E1 hydraulics are reusable through clean seams.** `splitFlow` takes a per-channel march callback
   (`couple.ts:289-307`), so a sensible march plugs straight in; `channelGeodesic` bins independent
   of the closure; the outer damped-Picard wall loop (`couple.ts:458-497`) is closure-agnostic;
   `singlePhaseNu`/`dittusBoelterNu`/`gnielinskiNu` already exist (`correlations.ts:61-107`). Single-
   phase reuses all of these and never touches `gungorWinterton`/`kandlikar`/`wallFlux`.
6. **The plate solve is linear in loads (affine `Tj(P)`), so the TEC fixed point is cheap.** E5
   verified fact #5: on the uniform-h path superposition holds and `Tj(P)` is affine; the E1/bath
   paths are a frozen-Robin linear solve per outer iterate. TEC's `Qh` is affine in `Th` at fixed I
   (D-E7-13), so the coupled fixed point converges in a few Picard steps — no new solver
   architecture.
7. **Presence-rule discipline is load-bearing and already mirrored.** Optional result fields
   (`channels`, `flooded`, `contactSources`) are POST-ASSIGNED, never in the result literal, so an
   absent input yields an absent key (not `undefined`) and byte-identical output (`index.ts:204-228`,
   `simulate.cpp:148-174`; canonical JSON `writeOpt`/`readOpt`). `bath`, `tecStages`, the single-phase
   `phase` marker follow it exactly.
8. **`wettedMode` is 3-value (web) mirrored by a 2-value `cc::WettedMode` + an EXHAUSTIVE switch that
   must fail to compile on a mis-mapped new value** (`simulate.cpp:218-235`). `collectBoundaryFaces`
   lands `floodedPool` in the `allExceptBase` branch because the wetted SET is identical; a new
   `'bath'` value maps the same way. A pot's OPEN top means its interior is boundary-reachable void
   (flood-fill from the domain boundary reaches it), so `allExceptBase` wets the interior walls +
   interior floor and excludes only the z-min base (the die face) — exactly the bath geometry.
9. **cryoparity dispatches by the ownership ledger, not by hard-coded prefixes.** `main.cpp:600-635`
   iterates `validation/golden/native-ownership.json`; `ledgerMode ∈ {run-cycle, run-plate-e0,
   delegated}`. `plate-e1-*`/`plate-flooded-*` are `delegated` to specialized ctest owners; the
   aggregate runner only executes cycle + E0. New `plate-bath-*`/`plate-sp-*`/`plate-tec-*` need
   ownership entries (delegated) + new ctest owners — no aggregate-runner code change (D-E7-17).
10. **The warning registry anchors every code to a TS emission site with a multi-severity list**
    (`warnings_registry.cpp`; e.g. `FLOODED_CHF_MARGIN {kWarn, kCrit}`). Every new E7 code is added
    there with its severities; a native test asserts every emitted code is registered, and warning
    parity compares code multisets across engines (CLAUDE.md determinism).
11. **There are exactly 15 goldens and the count is hard-asserted.** `goldens.test.ts:68`
    (`expect(caseFiles.length).toBe(15)`) plus `native/libs/plate/tests/system_test.cpp`'s explicit
    `buildInput` field parser. Each new case bumps the guard and extends `buildInput`.
12. **No plate-DESIGN preset mechanism exists.** `demos.ts` = cycle node/edge designs; `presets.ts`
    `loadPresets` = load-map *layouts* only (`HeatSourceRect[]` fractions); meshes come from STL
    import (`stl.ts parseSTL`) or `generateSamplePlate`. The mesh+config bundle E7 needs is net-new
    (D-E7-16).

## Milestones

Estimate honesty: ~23–27 agent-days — α is the largest (two closures + fill + outputs + native), γ
is novel coupled-stage work, δ is a broad UI + three parametric geometry generators.

### E7α — Bath family: LN2 pot + dry-ice bath (~8–9 agent-days)

Shared fill/level + submerged classification + the closure-pluggable outer loop, web + native +
goldens. α.0→α.1 serial (the schema + closure seam gate the family); α.2 (outputs/warnings) and the
α.3 native lane can run as parallel worktree lanes off α.1.

- **α.0 [F] contracts — FIRST**: `WettedMode` gains `'bath'`; `BathSpec` (`family:
  'nucleatePool' | 'naturalConvection'`; `fluid`; `pressure?` (nucleatePool) | `bathTemp?`
  (naturalConvection); `poured: { volumeM3?; massKg? }`); `BathResult` (D-E7-7 field order pinned);
  the full new warning-code set (D-E7-7); `E7_BATH_ENGINE_VERSION`. Runtime-only `bath` key
  (assembled by the store at δ; goldens author it directly). Absent ⇒ byte-identical everything.
  Native `cryo::WettedMode::Bath` + the exhaustive-switch case; `warnings_registry.cpp` entries.
- **α.1 [F] engine**: `src/engine/plate/bath/` — `fill.ts` (poured → level, reusing `level.ts`),
  `couple.ts` (closure-pluggable damped-Picard outer loop, ω per family, D-E7-2), the two closures
  (`nucleatePool` reusing `cooperPoolH`; `naturalConvection` via new `churchillChuVerticalNu`/
  `horizontalPlateNu` in `correlations.ts` + face-orientation classification from
  `faces.wettedVoid − faces.wetted`). Dispatch in `plate/index.ts` (a `wettedMode === 'bath'` branch
  beside the flooded branch, `finalizeResult` with `TfluidRef = Tbath`).
- **α.2 [O] outputs + warnings**: boil-off (kg/s, L/h), quasi-static time-to-dry, CHF margin (reuse
  `zuberCHF`), film-boiling caution, open-atmosphere + slurry caveats; `BathResult` decoration
  (present IFF bath). `bath/warnings.ts` message factories (byte-pinned for the native mirror, the
  `flooded/warnings.ts` pattern).
- **α.3 [O] props prep + native port**: `prepareBathRun` (Nitrogen `SatTable` twin of
  `prepareFloodedRun`; IPA `ipaProps.ts` provenance-cited liquid table + `LiquidPropTable`-style
  interp); 1:1 transliteration into `native/libs/plate/src/bath.cpp` (+ `correlations.cpp`,
  `warnings.cpp`); every new source appended to the plate determinism guard
  (`DeterminismGuard.cmake` — no `chrono`/`rand`).
- **α.4 [S] goldens**: TWO bath cases — `plate-bath-ln2-pot` (Nitrogen, poured mass, a CHF-margin
  case) and `plate-bath-dryice` (IPA, natural convection) — authored `PlateSimInput`, byte-gated on
  win32/node24, tolerance-gated off-platform; ownership-ledger entries (delegated to
  `bath_golden_test`); count-guard bump; `system_test.cpp` `buildInput` extension.
- **Gate α**: full web battery (vitest, `tsc -b`, lint, `goldens:check`, `goldens:modules:check`) +
  native battery (ninja, `ctest -E gpu`); ALL 15 pre-existing goldens byte-untouched (absent `bath`
  ⇒ old behavior exactly); the two flooded goldens specifically byte-frozen (D-E7-1); a determinism
  double-solve on each bath case; the LN2 CHF case emits `BATH_CHF_MARGIN` and the dry-ice case
  `BATH_SLURRY_UNCERTAINTY`; boil-off × hfg = pool duty checked by a hand computation; native-vs-web
  parity within `NATIVE_GATES`; adversarial review before the gate closes.

### E7β — Single-phase channel mode (waterblock) (~4–5 agent-days)

- **β.0 [F] contracts**: `ChannelFlowSpec.phase?: 'twoPhase' | 'singlePhase'` (absent ⇒ twoPhase),
  `ChannelFlowSpec.inletTemperature?`; `PlateChannelsResult`/`ChannelResult` gain `phase?` +
  `mixedExitTemperature?`; `E7_SP_ENGINE_VERSION`; new codes `SP_PROPS_RANGE`, `SP_BOILING_ONSET`,
  `SP_HIGH_EXIT_DT`. Absent ⇒ the two E1 goldens byte-identical.
- **β.1 [F] engine**: `channels/singlePhase/` — `march.ts` (sensible: `dT = q/(ṁ·cp)`, `h_out =
  h_in + Q_bin/ṁ`, no quality), `hField.ts` (`h = singlePhaseNu(Re,Pr)·k_liq/Dh`); orchestrator
  reusing `splitFlow` + `geodesic` + the outer wall loop, never calling the boiling closure
  (D-E7-8). `SP_BOILING_ONSET` when any local `T_w > Tsat(P)`.
- **β.2 [O] props prep**: `prepareSinglePhaseRun` — `LiquidPropTable` over `[T_in, T_in + ΔT_max]`
  at operating P via CoolProp Water, Fritsch-Carlson interp in T (reuse `satTable.ts` interpolator);
  build failure ⇒ `SP_PROPS_RANGE` + uniform-h fallback. R718 default; fixed inlet T + ṁ.
- **β.3 [O] native port**: 1:1 into `native/libs/plate/src/channels/singlePhase/*`; determinism
  guard; `warnings_registry.cpp`.
- **β.4 [S] golden**: `plate-sp-waterblock` (Water, fixed inlet T + ṁ, an internal-channel mesh);
  ownership entry (delegated to `singlephase_golden_test`); count-guard bump; `buildInput` extension.
- **Gate β**: full web + native batteries; ALL pre-existing goldens byte-untouched (absent `phase`
  ⇒ two-phase exactly); a `SP_BOILING_ONSET` case (hot block) asserts the warning fires and the
  single-phase h is reported honestly; energy check `Σ Q_bin = ṁ·cp·ΔT_exit` within tolerance; the
  boiling closure is never reached (a unit assertion / coverage note); native parity; adversarial
  review.

### E7γ — TEC (Peltier) stage (~5–6 agent-days)

- **γ.0 [F] contracts**: `HeatSourceRect.tec?: TecStageSpec` (after `contactResistance`);
  `PlateSimResult.tecStages?: TecStageResult[]` (present IFF any rect carries `tec`);
  `E7_TEC_ENGINE_VERSION`; codes `TEC_OVERCURRENT`, `TEC_DELTA_T_EXCEEDED`, `TEC_NO_COOLING`,
  `TEC_NOT_CONVERGED`. Absent ⇒ byte-identical.
- **γ.1 [F] engine**: `plate/tec.ts` — datasheet → (α, R, K) derivation (D-E7-12), the affine
  cold-side solve, and the coupled damped-Picard fixed point on TEC-rect base temps around the
  existing plate conduction solve (D-E7-13); composes with E0/E1/E4/bath (only changes the applied
  load + reads `TbaseAvg`-under-rect). Composition with `contactResistance` above `Tc`.
- **γ.2 [O] outputs + warnings + native port**: `TecStageResult` decoration (present IFF any `tec`);
  over-current/ΔTmax/no-cooling/non-convergence warnings; 1:1 into `native/libs/plate/src/tec.cpp`;
  registry + determinism guard.
- **γ.3 [S] goldens**: `plate-tec-e0` (TEC over a uniform-h plate — the near-closed-form path) and
  `plate-tec-flooded` (TEC composed with an E4 or E7-bath cold sink — the coupled path); ownership
  entries (delegated to `tec_golden_test`); count-guard bumps; `buildInput` extensions.
- **Gate γ**: full web + native batteries; ALL pre-existing goldens byte-untouched (absent `tec` ⇒
  old behavior exactly); energy balance `Qh = Qc + I²·R` and `P_elec = Qh − Qc` checked by hand on
  the E0 case; a round-trip property (raise current → `Tc` drops then rises past the ΔTmax knee,
  `TEC_NO_COOLING`/`TEC_DELTA_T_EXCEEDED` fire); the fixed point converges deterministically on the
  coupled case; composition-with-`contactResistance` case pins `T_junction`; native parity;
  adversarial review.

### E7δ — Plate Lab UI (web + native) + preset designs + demos (~6–7 agent-days)

- **δ.0 [F] store + persistence**: `PlateInputState`/`plateInput.ts` selectors assemble `bath`,
  single-phase `channels`, and per-rect `tec` from persisted UI keys (post-assigned, absence real —
  the `derivePlateInput` discipline); new plate UI controls persist in the design file
  (`designFile.ts` + native `design_file.cpp`/`loadMapToOjson` learn the new optional keys, the
  Store ownership rule); `units.ts` append-only formatters (boil-off L/h, K, COP, current A).
- **δ.1 [O] web UI** (`src/ui/platelab/`): bath-family cooling-mode selector beside flooded (LN2 pot
  / dry-ice bath, with poured-amount + fluid/pressure or bath-T fields and the boil-off/time-to-dry/
  CHF readouts); single-phase toggle as a channels variant (inlet T + ṁ + fluid); a TEC optional
  stage panel per heat source (datasheet maxima + drive current + Tc/Th/COP readout). Solver
  knowledge stays out of UI (correlations/derivations live in the engine).
- **δ.2 [O] native UI** (`native/apps/cryostudio/ui/platelab/`): byte-verbatim string + field-for-
  field mirror of δ.1.
- **δ.3 [O] preset designs + assets**: `PlateDesignPreset` mechanism (D-E7-16) + `loadPlateDesignPreset`
  store action + native mirror; three parametric generators — LN2 pot, dry-ice pot, waterblock
  (internal channel + ports); wire a "Load design preset" affordance into the Plate Lab.
- **δ.4 [S] demos + docs**: optional cycle+plate pairings surfaced (e.g. a chiller-fed waterblock);
  status doc `docs/design/e7-noncycle-status.md` with command-verified evidence rows.
- **Gate δ**: full web + native batteries; UI strings byte-verbatim web↔native (the mirror rule);
  each preset loads → solves → produces a sane result (LN2 pot boils off, waterblock carries
  sensible ΔT, dry-ice bath convects); design-file round-trip of every new UI control (save →
  load → byte-identical input); no solver constant in any UI file (grep gate); native panel renders
  the web panel's field set; adversarial review before the epic closes.

## Out of scope (explicitly)

- **Film / transition boiling** (Bromley, the full LN2 boiling curve past CHF) — E7 warns
  (`BATH_FILM_BOILING_RISK`) and reports the best nucleate estimate; modeling the vapor-film regime
  is new forward physics, its own epic if ever (task scope: "NO new boiling-curve physics").
- **Transient / depletion simulation** — time-to-dry is a quasi-static snapshot (poured ÷ initial
  boil-off), not a stepped level-depletion integration or a pull-down transient (F2 territory).
- **Boiling-void swell of the bath level at fill** — the fill level is liquid-displacement only
  (D-E7-3); the vigorous-boiling column swell is a second-order level correction, not modeled.
- **Multi-stage (cascaded / stacked) TEC** — single-stage only for v1 (D-E7-11); a 2-stage stacked
  Peltier adds a second coupled fixed point, reopenable with a concrete datasheet set.
- **A dedicated TIM2 (TEC-hot-face → plate) resistance** — folded into the plate-side base reading
  for v1 (D-E7-13); a separate TIM2 field composes later like E5's stack calculator.
- **A general bath-fluid database** — v1 ships IPA (dry-ice) and Nitrogen (LN2) only; a
  multi-fluid bath library (ethanol/acetone/methanol) is the E5-materials-table expansion pattern,
  not v1 (see Open questions).
- **Bundled binary STL preset assets** — geometry is parametric/procedural (D-E7-16); an imported
  STL, if ever wanted, ships under `assets/` with CC0/self-modeled provenance.
- **Sub-cooled-boiling forced convection in the waterblock** — the single-phase model warns
  (`SP_BOILING_ONSET`) when the wall would boil; modeling incipient subcooled boiling is the E1
  two-phase path, not the single-phase one.

## Open questions for sign-off

These are genuine user-facing scope choices the plan does NOT silently decide:

- **Q-E7-1 Sub-atmospheric LN2 (pumped pot).** The LN2 pot defaults to 101325 Pa but allows a
  user-set pressure (D-E7-4); a pressure *below* ambient means a sealed, pumped pot (a real XOC
  technique to push LN2 below 77 K) — which contradicts the "open to atmosphere, boil-off escapes"
  model. Should E7 (a) allow sub-atmospheric pressure and drop the open-atmosphere caveat when
  P < ambient, (b) clamp pressure ≥ ambient (open-only) and warn, or (c) ship open-only for v1 and
  defer pumped pots? The physics supports (a); the honesty story is cleanest with (b) or (c).
- **Q-E7-2 Dry-ice bath fluid library.** v1 ships isopropanol only. Common dry-ice baths also use
  ethanol, acetone, and methanol (different properties, lower freezing points reaching colder bath
  temps). Ship IPA-only for v1, or a small provenance-cited multi-fluid bath table from the start?
- **Q-E7-3 Waterblock preset geometry fidelity.** The shipped waterblock generator can produce
  either a single straight through-channel (the simplest valid `internalChannels` cavity) or a
  serpentine multi-pass block (more realistic, exercises the flow-split, but a materially harder
  watertight generator). Which does v1 ship?
- **Q-E7-4 TEC datasheet-parameter entry.** D-E7-12 derives (α, R, K) from the four maxima
  (Qmax/ΔTmax/Imax/Vmax at Th_ref). Some users have measured (α, R, K) directly, or want to enter a
  specific module (e.g. TEC1-12706) from a shipped library. Ship maxima-only entry for v1, a
  direct-(α,R,K) alternative, and/or a small TEC module library (with provenance)?
- **Q-E7-5 Bath UI persistence.** The bath/single-phase/TEC controls are proposed to persist in the
  design file (δ.0) so preset designs round-trip. Confirm these belong in the persisted plate
  section (vs runtime-only, re-derived each session) — it affects the design-file schema version
  bump and the native `design_file.cpp` surface.

## Risks (mitigations of record)

| Risk | Mitigation |
|---|---|
| Refactoring the flooded solver to share the outer loop drifts the two byte-frozen flooded goldens | D-E7-2: the bath outer loop is a controlled DUPLICATE (new file pair), flooded files untouched; Gate α byte-freezes `plate-flooded-*` explicitly |
| A new `wettedMode` value silently mis-maps in the native exhaustive switch | the switch (`simulate.cpp:224`) is exhaustive-by-design (fails to compile on an unhandled enum); `'bath'` → `AllExceptBase` for the wetted set, tested |
| Sat-liquid props used for cold single-phase water → wrong Re/Pr/h | D-E7-9: dedicated T-keyed `LiquidPropTable` (CoolProp Water at local T); sat-liquid side explicitly rejected + rationale recorded |
| Natural-convection characteristic length is unphysical at voxel-face `dx` | D-E7-6: shared plate-scale `L_c` = submerged height, not per-face `dx`; badged `correlation30`; flagged as the low-confidence engineering call (not user scope) |
| An over-driven TEC reported as cooling when it heats the die | `TEC_NO_COOLING` (Qc ≤ 0) + `TEC_DELTA_T_EXCEEDED` warnings (D-E7-14); Gate γ round-trip forces the ΔTmax knee |
| Boil-off/time-to-dry read as a real burn-time countdown | quasi-static snapshot badged (`AccuracyClass` + doc caveat); `BATH_OPEN_ATMOSPHERE` pinned; out-of-scope transient stated |
| IPA property numbers treated as authoritative | mandatory `provenance` per value (D-E7-5, the E5 materials-table discipline); `BATH_SLURRY_UNCERTAINTY` + `BATH_IPA_PROPS_RANGE` pinned; no fabricated numbers in the plan |
| A new opt-in field perturbs an existing golden | absent ⇒ byte-identical is gated on every milestone (all 15 goldens byte-untouched); optional fields post-assigned (presence rule, verified fact #7); new enum value/`phase` default never selected by existing cases |
| Native parity debt accumulates (E6's deferred-δ failure mode) | D-E7-17 keeps ENGINE parity PER milestone (α/β/γ each ship the native twin + goldens); only the shared UI is batched to δ, with the no-edit-to-mirrored-files compensating control |
| New golden prefixes not wired into the native parity ledger | D-E7-17: `native-ownership.json` entries (delegated) + new ctest owners; cryoparity is fail-closed on any unowned case (verified fact #9), so a missing owner fails the gate loudly |
| The waterblock generator can't produce a watertight enclosed channel with ports | δ.3 flags it as the highest-effort asset; Q-E7-3 lets the user pick straight-channel (simplest valid geometry) for v1; voxelizer needs only a boundary-sealed cavity + `PortRegion`s |
