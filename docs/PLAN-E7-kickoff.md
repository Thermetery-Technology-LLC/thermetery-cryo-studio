# Cryo Studio — E7 Kickoff: Non-Cycle Cooling Modes in the Plate Lab (α–δ)

> **Historical scope note.** Exclusions and deferrals below describe this plan at adoption,
> not the current roadmap. See [Scope status](SCOPE-STATUS.md) for their present disposition.
> **Repealed 2026-08-04.** Cross-engine mirror and parity decisions below — web-first
> physics, 1:1 transliteration into `native/libs/`, byte-verbatim UI twins, twin commits, and
> any requirement that one engine or one machine reproduce another's bytes — were
> permanently REPEALED and survive here only as the record of what was decided at adoption
> time; see `CLAUDE.md` § "Open core / closed native" and `docs/PLAN-v2.md` Amendment
> 2026-08-04.

> **Current status: CLOSED.** E7 was adopted 2026-07-15 and completed across phases α–ζ;
> see [`docs/design/e7-noncycle-status.md`](design/e7-noncycle-status.md) for the implementation record.

**Historical kickoff status: DRAFT** (rev. 2026-07-15 post-review) — proposed 2026-07-15, revised the same day after the
pre-α-gate adversarial review (physics / contracts / process lenses; 36 findings, full disposition
in the "Review disposition" appendix). Engine-first, Plate-Lab-only epic:
depends on the E4 flooded-pool machinery (`src/engine/plate/flooded/`), the E1 channel hydraulics
(`src/engine/plate/channels/`), and the E5 per-source decoration pattern (`HeatSourceRect`), NOT on
the cycle solver or on E6 (independent — E6 is inverse HVAC identification, this is forward
non-cycle plate cooling). Phase tags are Greek per the E5 naming note (α–δ; ASCII `e7/alpha` … in
branch/commit names). Companion status record to be created at adoption
(`docs/design/e7-noncycle-status.md`, per the E4 pattern). The user-approved *scope* (bath family,
single-phase channels, TEC stage, Plate-Lab UI + presets) is **settled** — the decisions below
record it. The review corrected two BLOCKER-level *mechanism* errors inside that scope (the pot
wetted set / fill volume, D-E7-18; the golden version-stamp path, D-E7-15 rev.) without changing
what the user gets. The "Open questions for sign-off" section lists only what genuinely remains for
the user to settle.

## What E7 is

Every cooling mode the Plate Lab ships today assumes a refrigerant that is part of a *vapor-
compression cycle*: E0 uniform-h and E1 coupled channels take their coolant state from the cycle
solve (or a manual override that stands in for one), and E4 flooded pool takes its pool pressure
and charge from the loop. But three of the most important bench-cooling techniques in this tool's
target domain — extreme-overclocking and thermal validation — are **not cycles at all**:

1. **LN2 overclocking pot** — a copper pot bolted to the die, liquid nitrogen poured in, boiling
   off to the open room. "The atmosphere is the suction line." No compressor, no condenser.
2. **Dry-ice / IPA bath** — a slurry of crushed dry ice in isopropanol held at ≈ −78.5 °C,
   poured into a copper pot bolted to the die (the same vessel framing as the LN2 pot — the die
   sits on the exterior base, the slurry fills the interior cavity), heat carried away by natural
   convection. No refrigerant loop. (The alternative "plate fully submerged in an open tub" geometry
   is a different boundary problem — see Q-E7-6; v1 ships the pot framing consistent with the LN2
   machinery.)
3. **Direct waterblock (single-phase watercooling)** — a coolant loop that never boils; water
   is pumped through internal channels and carries heat away as sensible temperature rise. The
   loop's chiller *is* a cycle, but the plate sees only a fixed inlet temperature and mass flow.

A fourth, orthogonal capability rides alongside all of them:

4. **TEC (thermoelectric / Peltier) stage** — a solid-state heat pump inserted between the die and
   the plate, driven by a user-set current, that actively pumps heat *up a temperature gradient*
   so the die can sit below the plate temperature. It composes with any of the plate cooling modes
   above (or with the existing E0/E1/E4 modes).

A 2026-07-16 scope extension (user-directed, mid-epic) adds two more non-cycle families:

5. **Two-phase immersion baths (E7ε)** — dielectric pool boiling (Novec 649, FC-72) and two-phase
   water, still latent-heat cooling but in a **closed loop**: a condenser above the pool returns
   condensate, so nothing is consumed. With sub-ambient pressure allowed (resolving Q-E7-1), a
   vacuum water bath boils at practical die temperatures (Tsat ≈ 33 °C at 5 kPa) and a pumped LN2
   pot becomes expressible. Physics-wise this is the α bath family verbatim — same Cooper/Zuber
   closures, same fill/level machinery — plus a loop discriminant, a wider fluid set, and a
   pressure-semantics warning matrix (D-E7-22..24).
6. **Supercritical channels (E7ζ, EXPERIMENTAL)** — sCO2 forced convection above the critical
   point: no phase change, but violent property variation across the pseudo-critical line. Rides
   the β enthalpy-state march (which is exactly the right state variable through a cp spike) with
   a dense deterministic property table and a Jackson property-ratio Nusselt correction
   (D-E7-25..29). Ships loudly EXPERIMENTAL-tagged.

E7 adds all six to the Plate Lab, engine-first with goldens and native parity per milestone, then
a shared UI pass with loadable preset designs. The unifying engineering observation is that the E4
flooded-pool solver already contains most of the substrate: a **damped-Picard outer loop on the
wall-temperature field over submerged faces**, a **pure fill-level-from-quantity inverse over the
bbox-minus-solid free-volume profile**, a **submerged-face classifier**, and the Cooper/Zuber
closures. The bath family reuses that substrate directly; single-phase channels reuse the E1 flow
split + geodesic + outer loop with a sensible march swapped in; TEC is a small affine fixed point
around the (linear-in-loads) plate solve.

## Decisions of record (proposed — need your sign-off)

### Bath family (LN2 pot + dry-ice bath)

- **D-E7-1 (rev. 2026-07-15 post-review) One new `wettedMode: 'bath'`, discriminated by a
  runtime-only `bath?: BathSpec` — NOT a new wetted mode per fluid, NOT folded into `floodedPool`.**
  The LN2 pot and dry-ice bath are the "bath family": they share fill-from-poured-amount,
  submerged-face classification, and the outer damped-Picard structure, but differ in the per-face
  closure (nucleate pool boiling vs natural convection). Representing them as ONE new `WettedMode`
  value (`'bath'`) carrying a discriminated `BathSpec { family: 'nucleatePool' | 'naturalConvection';
  … }` keeps the enum from proliferating and matches the task's "bath family beside flooded" framing.
  `floodedPool` (E4) is left **byte-frozen** — its two goldens (`plate-flooded-r134a`,
  `plate-flooded-charge`) must not move. The discriminant is the PHYSICS closure, not the fluid, so
  LN2-pot ≡ `nucleatePool` + Nitrogen + open-atmosphere and dry-ice-bath ≡ `naturalConvection` + IPA
  + fixed bath-T are *configurations* of the family, documented as the two shipped presets.
  **Wetted-set correction (BLOCKER, review physics#1 / process F1):** a pot is NOT `allExceptBase`.
  E4 flooded wets *every* exterior-reachable face (`voxelize.ts:442-446`: `isExterior = !inGrid ||
  cls[nIdx] === VOID_OUTSIDE`) because an E4 plate is *immersed in* a pool — all its outer faces
  touch liquid. A *pot* holds liquid only *inside*; its outer walls face the room. Since an
  open-top pot's interior floods to `VOID_OUTSIDE` (same class as the room — `classifyVoids`,
  `voxelize.ts:327-365) and `classifySubmerged` keys only on cell-center z with no interior/exterior
  test (`robin.ts:63-79`), `allExceptBase` would wet the OUTER walls too — inflating submerged area
  ~2×, depressing the wall-superheat field, under-predicting die temperature and CHF. The bath
  wetted set + fill volume are therefore keyed to the **enclosed interior void**, per D-E7-18.
  Native: `cryo::WettedMode` gains `Bath`; the exhaustive switch in `simulate.cpp:225-235` gains a
  `case Bath: mode = InternalChannels` (interior-cavity face collection, NOT `AllExceptBase`) — see
  D-E7-18 and the corrected verified fact #8. Absent `bath` on any existing case ⇒ byte-identical
  (the new enum value is never selected by the 15 goldens). The five other native `== FloodedPool`
  predicates and the six web `=== 'floodedPool'` predicates that are NOT the switch must each learn
  `Bath` explicitly — enumerated in α.0 (see the corrected risk row and F5).

- **D-E7-2 The bath outer loop is a controlled duplicate of the flooded loop, closure-pluggable —
  the E4 flooded solver is NOT refactored.** A new `src/engine/plate/bath/` module owns the family,
  structured like `flooded/index.ts` but with the per-face `h(\Delta T)` closure injected: LN2 uses the
  EXACT Cooper closure the flooded solver uses (`cooperPoolH` reused at `q=1` for K, then
  `q = (K \cdot \Delta T)^{1/0.33}`, `h = q/\Delta T` — `flooded/index.ts:304-324`), dry-ice uses the new
  Churchill-Chu natural-convection closure (D-E7-6). Rationale: the flooded solver is a
  byte-frozen golden reference; extracting a shared outer loop would risk drift on the two flooded
  goldens and complicate the 1:1 native mirror. Deliberate local duplication of a small,
  well-specified loop (the `ziviVoidFraction`/cryoparity-duplication precedent, CLAUDE.md
  "Grep-guarded determinism" + `level.ts:80-92`) is cheaper and safer than a refactor. **Per-family
  relaxation, pinned:** LN2 (Cooper-dominated, Picard gain ≈ −2) uses ω = 0.4 with the two-growth
  safeguard → 0.25 step, exactly as flooded (`flooded/index.ts:87-89`); dry-ice (natural
  convection, `h \propto \Delta T^{1/4}`, self-contractive map) uses ω = 1.0 with the same growth safeguard,
  exactly as the E1 wall loop (`couple.ts:80-82`). Fixed evaluation cap, best-iterate fallback +
  `BATH_OUTER_NOT_CONVERGED`, final polish solve at 1e-6 — all mirrored from flooded. Determinism
  rulebook §8 "outer CHT" row applies verbatim (nothing finite-differences through it; tol-exit is
  data-deterministic). **Shared-file containment (rev., review contracts#12):** the bath module
  reuses `flooded/level.ts`, `flooded/robin.ts` and `channels/correlations.ts` READ-ONLY except for
  additive exports (the new closures, D-E7-6). All bath Robin/level/fill logic lives in the new
  `bath/` module — `flooded/robin.ts` is never edited (if bath ever needs a different Robin build it
  goes in `bath/`). Because those are already-mirrored files, an α-milestone grep/CI guard pins the
  `correlations.ts` export set and `flooded/*.ts` as unchanged-except-additive across α–γ, beyond the
  golden byte-freeze (which catches web numerics but not native-mirror signature drift).

- **D-E7-3 (rev. 2026-07-15 post-review) Fill level from the poured amount reuses the E4 level
  numerics but on the INTERIOR-cavity free-volume profile.** The user specifies the amount of
  coolant poured, modeled as a discriminated choice `BathSpec.poured: { volumeM3: number } |
  { massKg: number }` (D-E7-3a below pins the input contract). The engine finds the level L with
  `freeVolumeBelow(profile, L) = V_pour` (`level.ts:123-132`) by the same monotone bisection
  `solveLevelFromCharge` uses. **Correction (BLOCKER, verified against `level.ts:52-72`):**
  `buildFreeVolumeProfile` counts *all* bbox-minus-solid void per layer
  (`(nxny − solidCount)·cellVolume`, `level.ts:67`). For an *immersed E4 plate* that IS the pool
  free volume, but for a *pot* it also counts the room around the vessel, so the poured liquid would
  be spread across the room and the level under-solved. The bath therefore builds a
  **cavity-restricted** profile that counts only the enclosed interior void (`VOID_INTERNAL`) cells
  per layer — the same interior component D-E7-18 wets — living in `bath/fill.ts` (NOT an edit to
  `flooded/level.ts`). `V_pour` for a mass input is `V_{pour} = massKg / \rho_{liq}` at the bath liquid
  density; the volume→mass conversion `m_{poured} = V_{pour} \cdot \rho_{liq}` (used by the boil-off outputs,
  D-E7-7) is pinned here so both input forms resolve to a mass and a volume before the solve. This
  is SIMPLER than the E4 `chargeInverse` (no external inventory, no vapor-inventory constraint — the
  pot is OPEN, vapor escapes) so no cycle result is consumed. Boiling void-swell of the below-level
  column is **not** modeled at fill (quasi-static liquid-displacement level; a bath is not a swelled
  evaporator column) — recorded as a fidelity limitation, out of scope (below). Over-pour
  (V_pour > interior free volume) pins L = 1 with `BATH_OVERFILLED` and continues; a zero/negative
  pour pins L = 0 with `BATH_EMPTY` (critical — nothing to solve).

- **D-E7-3a `BathSpec.poured` is a discriminated choice, not two optionals (rev., review
  contracts#9).** `{ volumeM3?: number; massKg?: number }` admits both/neither and has no
  deterministic tie-break. Model it as `{ volumeM3: number } | { massKg: number }`. If the
  native mirror keeps two optionals for brace-init simplicity, pin the rule: `volumeM3` wins when
  both are present (with a `BATH_POURED_AMBIGUOUS` info warning); neither present ⇒ `BATH_EMPTY`.
  Frozen at α.0.

- **D-E7-4 LN2 pot props = CoolProp Nitrogen (R728), same worker table path as flooded; open to
  atmosphere.** Nitrogen IS in CoolProp; at the default 101325 Pa, Tsat ≈ 77.4 K, reduced pressure
  pr ≈ 0.03 and M = 28 g/mol both sit **inside** the Cooper fitted envelope (pr ∈ [0.001, 0.9],
  M ∈ [2, 200] g/mol, `flooded/index.ts:105-109`) — the LN2 pool reuses the Cooper closure with no
  extrapolation and no new correlation (verified fact #3). The worker builds a `SatTable` over
  `[0.4, 1.6] \cdot pressure` via a `prepareBathRun` twin of `prepareFloodedRun`
  (`channelsPrep.ts:102-127`). Open-atmosphere semantics: the vapor space above the level is
  adiabatic (`floodVaporH = 0` equivalent — no Robin entry above the level, `robin.ts:94`), the
  pressure is fixed at the user's ambient value (no cycle back-pressure), and boil-off leaves the
  system. `BATH_OPEN_ATMOSPHERE` (info) pins the caveat on every LN2 result.

- **D-E7-5 (rev. 2026-07-15 post-review) Dry-ice bath props = a hardcoded, provenance-cited IPA
  (isopropanol) liquid-property table keyed on FILM temperature — CoolProp has NO isopropanol.** The
  bath is a *fixed-temperature single-phase liquid* (default 194.7 K, user-adjustable), so there is
  no saturation dome and no `SatTable`: what the natural-convection closure needs is subcooled-liquid
  ρ, μ, k, cp, and the volumetric thermal-expansion coefficient β. **Property reference temperature
  (rev., review physics#4):** external natural convection evaluates these at the **film temperature**
  `T_f = (T_w + T_bath)/2`, NOT at the bath temperature — the buoyant layer spans wall→bulk, and the
  μ error (`Ra \propto 1/\nu^2`) grows with ΔT exactly when convection matters. A die-heated submerged wall
  running 40 K above a 194.7 K bath already needs `T_f ≈ 215 K`, so a 190–200 K table is too narrow.
  Ship a `bath/ipaProps.ts` table spanning **[~184 K (the IPA freezing floor) up to ~300 K]** (a
  handful of points across that band, denser near the operating range) with a mandatory `provenance`
  field per the E5 materials-table discipline (D-E5-3): each value cites its source — **NIST
  Chemistry WebBook** (density, cp), **Yaws' Handbook of Thermophysical Properties** (μ, k, β), and
  **DIPPR 801** where those disagree (the plan does NOT ship fabricated numbers; the [F]/[O] agent
  populates from cited literature at α, and the exact range/point-count is [F]-reviewed against the
  sources). `BATH_IPA_PROPS_RANGE` (info) fires when the **film** temperature (not the bath
  temperature) falls outside the tabulated band; `BATH_SLURRY_UNCERTAINTY` (info) pins the slurry
  caveat (the 194.7 K figure is the CO₂ sublimation temperature at 1 atm; a real crushed-dry-ice/IPA
  slurry sits slightly warmer and is spatially non-uniform — the tabulated properties carry that
  uncertainty). Note the freezing check: IPA freezes ≈ 184 K, so 194.7 K is a valid liquid bath; a
  user bath-T below the tabulated floor warns rather than extrapolating into the solid.

- **D-E7-6 (rev. 2026-07-15 post-review) Natural-convection closure = Churchill-Chu / McAdams by
  submerged-face orientation, with ORIENTATION-SPECIFIC characteristic lengths.** The plate wall is
  *warmer* than the bath (the die heats it; the bath is the cold sink), so each submerged face
  rejects heat by natural convection with `h = Nu \cdot k_{liq}/L_c`, `Ra = g \cdot \beta \cdot (T_w - T_{bath}) \cdot L_c^3 \cdot Pr / \nu^2`,
  properties evaluated at the film temperature `T_f` (D-E7-5), orientation-dependent Nu:
  - **Vertical faces** (±x, ±y normals): Churchill-Chu 1975 vertical plate,
    `Nu = \left\{0.825 + \frac{0.387 \cdot Ra^{1/6}}{[1 + (0.492/Pr)^{9/16}]^{8/27}}\right\}^2` (all-Ra form).
    Characteristic length `L_c = submerged solid z-extent (zLevel − zBottom)`.
    **(rev. 2026-07-16 post-α-review, physics#1) `zBottom` origins at the CAVITY FLOOR — the
    interior void's lowest wetted z (`kFloorCavity·dx`, the lowest layer holding a `VOID_INTERNAL`
    cell), NOT the pot's exterior base (`kminSolid·dx`).** The earlier `zBottom = kminSolid·dx` was
    correct for a flooded *immersed* plate (whose bottom IS `kminSolid`) but wrong for the inverted
    pot, where solid sits below the cavity floor and that solid is not a wetted vertical plate;
    seating L there overstated `L_vertical` (~67% on `plate-bath-dryice`) and biased `Rjc` high.
    The horizontal `L_c = A_s/P` is unaffected. Fixed both engines in the `E7_BATH_ENGINE_VERSION`
    0.1.0→0.2.0 bump; `plate-bath-dryice` regenerated.
  - **Horizontal hot-face-up** (+z normal, facing up into the liquid — e.g. the pot interior
    floor): `Nu = 0.54 \cdot Ra^{1/4}` (10⁴ < Ra < 10⁷), `0.15 \cdot Ra^{1/3}` (10⁷ < Ra < 10¹¹)
    (McAdams / Lloyd-Moran). Characteristic length `L_c = A_s/P` (submerged-footprint area ÷
    perimeter), NOT the z-height.
  - **Horizontal hot-face-down** (−z normal): `Nu = 0.27 \cdot Ra^{1/4}` (10⁵ < Ra < 10¹⁰). Same
    `L_c = A_s/P`.

  **Characteristic-length correction (MAJOR, review physics#3):** the earlier draft used one shared
  `L_c = submerged z-height` for every face. That is correct for the *vertical* correlation (whose
  L IS the vertical height) but a dimensional category error for the *horizontal* correlations, whose
  McAdams/Lloyd-Moran definition uses `A_s/P` of the horizontal footprint — substituting a z-height
  scales Ra by `(z_height/(A/P))^3`, arbitrarily large for a wide-shallow "dry-ice pot" whose interior
  floor (hot-face-up) is the *dominant* convecting surface. So the closure uses a **typed
  per-orientation** `L_c`: the submerged height for vertical faces, the submerged-footprint `A/P` for
  horizontal faces (both computable from the wetted-face set at plate scale, not per-voxel `dx` — a
  single dx² face is not a physical plate). Still a lumped plate-scale choice with a documented
  ±class caveat (`AccuracyClass 'correlation30'`) and still the lower-confidence decision in this
  milestone (see the α abort/descope criterion), but no longer dimensionally wrong.

  **Face orientation (rev., review physics#11 / process F2 — "no voxelizer change" was FALSE):** the
  orientation cannot be recovered from `faces.wettedVoid[f] − faces.wetted[f]`, because
  `wettedVoid[f] = −1` for any face on the domain boundary (`voxelize.ts:449`), making the delta
  undefined — and the E1 code already special-cases `vc < 0` (`couple.ts:217-224`). The face normal
  IS known: the `dir` index 0–5 is computed inside `collectBoundaryFaces` (`voxelize.ts:412-440`) but
  **not stored** in `BoundaryFaces`. D-E7-19 adds a per-face `dir` array to `BoundaryFaces` (web +
  native, its own byte-parity) and orientation derives from it directly (dir 0–3 ⇒ vertical, dir 4 ⇒
  hot-face-down, dir 5 ⇒ hot-face-up), resolving the `−1` case too. The correlation constants live in
  `channels/correlations.ts` (the pure `[O]-with-[F]-review` module that already holds
  `singlePhaseNu`/`cooperPoolH`/`zuberCHF`), `churchillChuVerticalNu` / `horizontalPlateNu` added
  beside them (additive export only — D-E7-2 containment).

- **D-E7-7 (rev. 2026-07-15 post-review) New bath outputs + `bath?: BathResult` result contract
  (present IFF a bath solve produced a result, post-assigned — the channels/flooded presence rule) +
  new warnings.** After the accepted bath solve, decorate:
  - **boil-off rate** (LN2 only): `\dot{m}_{boil} = Q_{liq} / h_{fg}` (kg/s), where `Q_liq` is the **polished**
    pool duty `QFinal` recomputed from the converged field with `accepted.h`
    (`flooded/index.ts:404-421`), NOT the intermediate lagged-h `Q` at `:337-340` (rev., review
    physics#10). Since the bath module is a controlled duplicate (D-E7-2), its M1 outcome must expose
    its own `poolDuty` field (`runFloodedPool`'s user-set-level return surfaces no `Q`, `:531`).
    `h_{fg} = h_G - h_F` at pot pressure; volumetric `L/h = (\dot{m}_{boil} / \rho_{liq}) \cdot 1000 \cdot 3600`.
  - **quasi-static time-to-dry** (LN2 only): `t_{dry} = m_{poured} / \dot{m}_{boil}` (s) = `m_{poured} \cdot h_{fg}/Q_{liq}`,
    where `m_poured` is the poured mass (or `V_{pour} \cdot \rho_{liq}` for a volume input, D-E7-3). **Caveat
    corrected (MAJOR, review physics#5):** with the adiabatic open-pot model D-E7-4 mandates
    (`floodVaporH = 0`, no exterior ambient Robin path — `robin.ts:82-99`), steady-state conduction
    forces `Q_liq = Q_die` at *every* level, so `\dot{m}_{boil} = Q_{die}/h_{fg}` is level-**independent** and
    `t_dry` is near-**exact**, not a lower bound. The earlier "dry-out is LONGER because duty falls
    with level" rationale was the fluid-inventory-transient story the same adiabatic model rules out;
    it was backwards. The residual error is only the end-of-life regime where the shrinking pool can
    no longer reject `Q_die` (which *shortens* usable time). Still badged quasi-static (no stepped
    depletion — out-of-scope), but the physics justification is now correct.
  - **CHF margin** (LN2): reuse `zuberCHF` (`correlations.ts:380`); `BATH_CHF_MARGIN` at `ratio \geq 0.7`
    (warning) / `\geq 1.0` (critical) — the flooded threshold model (D-E4 `FLOODED_CHF_MARGIN`) with a
    bath-namespaced code so the message is honest ("LN2 pot", not "flooded pool").
  - **film-boiling caution** (LN2): `BATH_FILM_BOILING_RISK` (warning) when the peak wall superheat
    `max(T_w − Tsat)` exceeds a pinned nucleate-validity threshold — the nucleate correlation is
    out of validity there and E7 explicitly does NOT model film/transition boiling (no
    Bromley/transition; the plan warns and reports the best nucleate estimate, matching the task
    scope). The threshold value is pinned at the α.0 contract from the LN2 boiling curve
    (order ~10 K superheat; exact value [F]-reviewed against literature). Note the realistic-XOC
    consequence (review physics#7): a real LN2 pot wall runs 100+ K above the 77 K bath, past this
    threshold, so `BATH_FILM_BOILING_RISK` and a critical `BATH_CHF_MARGIN` will fire *together* on
    the primary use case and the reported Cooper `h` is then a large over-extrapolation — which is
    exactly what the two warnings exist to tell the user. This shapes the α goldens (see Gate α).
  - **Non-finite guard (MAJOR, review contracts#3 — see D-E7-21):** `chfRatio` and `timeToDryS` can
    go non-finite on valid degenerate inputs (zero die load ⇒ `Q_liq → 0 ⇒ timeToDryS → ∞`;
    degenerate submerged/peak-flux ⇒ `chfRatio` NaN), and `canonicalize` **throws** on any non-finite
    scalar (`goldens.ts:62-64`). Both are therefore optional and post-assigned only when finite
    (omit-when-undefined), per D-E7-21.
  - `BathResult` fields (declared field order — for readability + the native mirror only; the golden
    canonicalizer sorts keys alphabetically, `goldens.ts:88`, so struct order does not affect golden
    bytes, rev. review contracts#11): `family`, `levelFraction`, `levelHeightM`, `submergedArea`,
    `poolDuty`, `boiloffKgS?`, `boiloffLh?`, `timeToDryS?`, `chfRatio?`, `Tbath?` (dry-ice),
    `peakWallSuperheat?` (LN2). LN2-only, dry-ice-only, and non-finite-guarded fields are
    post-assigned so absence is real. New codes: `BATH_CHF_MARGIN`, `BATH_FILM_BOILING_RISK`,
    `BATH_OPEN_ATMOSPHERE`, `BATH_SLURRY_UNCERTAINTY`, `BATH_IPA_PROPS_RANGE`, `BATH_OVERFILLED`,
    `BATH_EMPTY`, `BATH_NO_SUBMERGED`, `BATH_NO_INTERIOR_VOID` (D-E7-18), `BATH_POURED_AMBIGUOUS`
    (D-E7-3a), `BATH_OUTER_NOT_CONVERGED`, `BATH_TABLE_MISSING`, `BATH_SOURCE_MISSING` — all
    registered in `warnings_registry.cpp` (D-E7-15). The final code list is frozen at α.0.

- **D-E7-18 (new, 2026-07-15 post-review — resolves the pot-exterior-wetting BLOCKER) The bath
  wetted set AND fill-volume profile are keyed to the enclosed interior void (`VOID_INTERNAL`), NOT
  `allExceptBase` / NOT bbox-minus-solid.** Verified against code: `classifyVoids` floods void cells
  6-connected to the domain boundary as `VOID_OUTSIDE` and labels only *enclosed cavities*
  `VOID_INTERNAL` (`voxelize.ts:319-365`). An open-top pot's interior is boundary-reachable through
  the open top, so **it classifies `VOID_OUTSIDE` — the same class as the room** — which is exactly
  why `allExceptBase` (which wets every `VOID_OUTSIDE`/boundary face except the base,
  `voxelize.ts:442-446`) cannot separate the interior pool from the outer walls, and why
  `classifySubmerged` (z-only, `robin.ts:63-79`) can't either. The fix makes the pot interior an
  *enclosed* cavity so it classifies `VOID_INTERNAL`:
  - **Wetting:** `case Bath` collects faces `internalChannels`-style (faces adjacent to
    `VOID_INTERNAL`), so it wets the interior floor + interior walls and automatically excludes the
    outer walls (adjacent to `VOID_OUTSIDE`) and the exterior base / die face (adjacent to the
    `VOID_OUTSIDE` room). `classifySubmerged` then applies the poured-level cutoff within that
    interior set — the frozen "poured amount → fill level → submerged faces" pipeline, now on the
    correct faces.
  - **Fill volume:** `bath/fill.ts` builds a cavity-restricted free-volume profile counting only
    `VOID_INTERNAL` cells per layer (D-E7-3), not `flooded/level.ts`'s bbox-minus-solid.
  - **How the interior becomes enclosed:** the bath carries a logical top-seal `BathSpec.seal:
    PortRegion` (box over the pot's open rim). `PortRegion` already "doubles as a flood-fill seal:
    void cells inside a port region are never traversed by the outside flood fill"
    (`types.ts:608-616`) — the exact mechanism channels use, so no new voxelizer primitive. The seal
    is a classification device, not a physical lid: open-atmosphere vapor semantics (D-E7-4,
    `floodVaporH = 0`, no Robin above the level) are unchanged.
  - **No-interior-void rule:** if `classifyVoids` finds no `VOID_INTERNAL` cavity for a bath geometry
    (missing/ineffective seal, or a genuinely open wide vessel), emit `BATH_NO_INTERIOR_VOID`
    (critical) and return the bare grid result — **no bath solve, no silent immersion fallback** (a
    fallback to `allExceptBase` would reintroduce the exterior-wetting bug quietly). The plate-in-tub
    fully-immersed variant (which legitimately wants all-exterior wetting) is a separate opt-in
    deferred to Q-E7-6.
  - **Exterior is adiabatic** in the model (no ambient Robin path — consistent with `robin.ts`
    emitting no exterior ambient faces); ambient/frost heat loss from the pot's outside is
    out-of-scope. Native: `case Bath → InternalChannels` in the exhaustive switch (`simulate.cpp:225`)
    and the same cavity-restricted fill in `bath.cpp`.

- **D-E7-19 (new, 2026-07-15 post-review) `BoundaryFaces` gains a per-face `dir` (0–5 normal) array,
  web + native — the natural-convection orientation cannot be derived from the wetted-face data
  otherwise.** D-E7-6 needs each submerged face's normal to pick vertical vs horizontal-up vs
  horizontal-down Nu. The `dir` index is computed inside `collectBoundaryFaces` (`voxelize.ts:412-440`)
  but discarded; and `faces.wettedVoid[f] − faces.wetted[f]` cannot recover it because
  `wettedVoid[f] = −1` for any domain-boundary face (`voxelize.ts:449`, already special-cased in E1 at
  `couple.ts:217-224`). So "no voxelizer change is needed" (earlier draft) was FALSE. Add a `dir:
  number[]` parallel to `wetted`/`wettedVoid` in `BoundaryFaces` (both engines, its own byte-parity),
  populated at push time; orientation reads it directly (dir 0–3 ⇒ vertical, 4 ⇒ hot-face-down, 5 ⇒
  hot-face-up), robust to the `−1` case. This is additive to the struct (absent consumers ignore it),
  but it IS an already-mirrored voxelizer edit → same-commit native twin (D-E7-17). Add a bath golden
  whose pot has boundary-adjacent submerged faces so the gate exercises the path.

### Single-phase channel mode (watercooling / waterblock)

- **D-E7-8 Single-phase is a discriminant on `ChannelFlowSpec`, not a new wetted mode; it reuses
  the E1 hydraulics and never calls the boiling closure.** Add `ChannelFlowSpec.phase?:
  'twoPhase' | 'singlePhase'` (absent ⇒ `'twoPhase'`, so the two `plate-e1-*` goldens stay
  byte-identical). `'singlePhase'` reuses: the sealed-port classification + labelling
  (`label.ts`), geodesic binning (`geodesic.ts`), the parallel-channel flow split
  (`flowSplit.ts` — `splitFlow` takes a per-channel march callback, `couple.ts:289-307`), the
  conduction solve, and the outer damped-Picard wall loop. It swaps: a NEW **sensible march**
  (`channels/singlePhase/march.ts`) that evolves enthalpy by `h_out = h_in + Q_bin/ṁ` and
  temperature by `dT = q/(\dot{m} \cdot cp)` with NO quality/void, and a NEW **single-phase h-field**
  (`channels/singlePhase/hField.ts`) that sets `h = singlePhaseNu(Re, Pr) \cdot k_{liq}/Dh`
  (`correlations.ts:100` — already shipped) at the local liquid state. `gungorWinterton`,
  `kandlikar`, `cooperPoolH`, `zuberCHF`, `wallFlux.ts` are NEVER reached. Fluid is R718 (Water),
  fixed inlet temperature + mass flow; `ChannelFlowSpec.inletTemperature?: number` (K) is the
  single-phase drive input, but **`inletEnthalpy` stays REQUIRED** (`types.ts:632`) — single-phase
  goldens author `inletEnthalpy: 0` alongside `inletTemperature`, the worker resolving T→props (the
  `inletQuality` precedent, `types.ts:634-639`). Do NOT loosen `inletEnthalpy` to optional (that
  would let malformed two-phase specs typecheck) — rev., review contracts#10, pinned at β.0.
  **Authoritative local-T rule (rev., review physics#8):** the march must resolve the local fluid
  temperature from ENTHALPY via the `LiquidPropTable` (`T = T(h_local)`) and evaluate props there —
  `h_out = h_in + Q_bin/ṁ` is the state update, and `dT = q/(\dot{m} \cdot cp)` is a diagnostic that diverges
  from it when cp varies with T; pinning T off enthalpy removes that determinism ambiguity.
  **Entrance-region fidelity (rev., review physics#8 — recorded, NOT changed):** `singlePhaseNu`
  returns the fully-developed laminar `Nu = 4.36` (`correlations.ts:100`), which under-predicts h in
  short (mm-scale) waterblock channels where the thermal entrance length is a large fraction — a
  conservative (die-temp-over-predicting) but real limitation. Recorded as a named single-phase
  fidelity limitation (out-of-scope). An entrance-length (Hausen) Nu is NOT added: the user-frozen
  scope pins the waterblock closure to the shipped `singlePhaseNu`; changing the correlation is
  out of scope for v1. A parallel orchestrator `channels/singlePhase/couple.ts` (or a `phase` branch
  inside `runCoupledChannels`) drives the reuse — [F] decides the exact seam at β.0; the constraint
  is that already-mirrored two-phase files are not edited without a same-commit native twin.

  **Annotation, 2026-11-24 (E18 2D, D-E18-6): superseded in the native engine only.** The native
  single-phase march no longer uses the fully developed `Nu = 4.36` or the round-pipe
  `singlePhaseDP`: it takes friction from the duct shape with developing flow and plenum port
  losses, and laminar h from the duct shape and the thermal entrance, under engine
  `e7-sp-native-1.0.0` (see the 2026-11-24 PLAN-v2 amendment "E18 2D" and
  [design/sp-duct-model.md](design/sp-duct-model.md)). The rest of this decision stands natively.
  The web engine keeps this decision in full (`e7-sp-0.3.0`), so one design gives different
  single-phase h and pressure drop in the two apps. The text above is left as decided.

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
  `SP_HIGH_EXIT_DT` (info) — registered at β.0. The E1 split warnings `FLOW_MALDISTRIBUTION`,
  `CHANNEL_SPLIT_NOT_CONVERGED`, `CHANNEL_OUTER_NOT_CONVERGED` are reused as-is (they remain
  meaningful for parallel single-phase channels), **but `LEDINEGG_RISK` is DROPPED from the
  single-phase path (rev., review physics#9):** the Ledinegg flow-excursion instability requires a
  non-monotone internal ΔP-vs-ṁ characteristic, which only two-phase boiling produces; single-phase
  ΔP(ṁ) is monotone, so the warning is either dead or a spurious fire — the single-phase orchestrator
  never emits it.

### TEC (thermoelectric / Peltier) stage

- **D-E7-11 (rev. 2026-07-15 post-review) TEC input lives per-`HeatSourceRect` as
  `tec?: TecStageSpec`, mirroring E5's per-rect `contactResistance`; it therefore PERSISTS by
  placement.** A TEC is a stage on a specific heat source (a plate can carry TEC-staged and direct
  sources side by side; users compare configurations on one plate — the D-E5-4 rationale).
  `TecStageSpec = { qMax, dtMax, iMax, vMax, thRef, current, modules? }` (datasheet maxima at the
  reference hot-side temperature `thRef`, plus the user-set drive `current` and optional
  series/parallel `modules` count, default 1). Absent ⇒ byte-identical (the E5 fast-path discipline).
  Declared AFTER `contactResistance` on both sides so native brace-init literals stay arity-stable
  (the E5 field-order rule, `types.ts:426`). **Persistence is SETTLED, not open (rev., review
  process F4 / contracts#6):** because `tec` sits on `HeatSourceRect`, it rides the persisted `load`
  section — on web the `load` key rides raw (round-trips without store changes, CLAUDE.md Store), and
  natively `loadMapToOjson` (`app_state.cpp:73-89`) serializes each rect field explicitly, so `tec`
  needs a full nested sub-object writer there AND an ADL reader in `design_file.cpp` (the E5
  `contactResistance` precedent, but a nested struct — materially more than "one optional key"). This
  is the opposite track from bath/single-phase, which are runtime-only (D-E7-16, δ.0). Q-E7-5 is
  narrowed accordingly (it no longer relitigates TEC persistence).

- **D-E7-12 Datasheet → (α, R, K) by the standard maximum-parameter derivation; the governing
  equations are pinned.** From `Q_{max}, \Delta T_{max}, I_{max}, V_{max}` at hot-side ref `T_{h,ref}` (per module):
  `\alpha = V_{max} / T_{h,ref}`, `R = (T_{h,ref} - \Delta T_{max}) \cdot V_{max} / (T_{h,ref} \cdot I_{max})`,
  `K = (T_{h,ref} - \Delta T_{max}) \cdot V_{max} \cdot I_{max} / (2 \cdot T_{h,ref} \cdot \Delta T_{max})` (the textbook closed-form inversion of the
  ideal single-stage TEC equations from datasheet maxima; the exact constants are [F]-reviewed
  against the source at γ, the correlation-constant discipline). `modules` scale α, R, K by the
  series/parallel arrangement. Governing equations at drive current I:
  `Q_c = \alpha \cdot I \cdot T_c - \frac{1}{2} I^2 R - K \cdot (T_h - T_c)`, `Q_h = \alpha \cdot I \cdot T_h + \frac{1}{2} I^2 R - K \cdot (T_h - T_c)`,
  `V = \alpha \cdot (T_h - T_c) + I \cdot R`, `P_{elec} = V \cdot I = Q_h - Q_c`, `COP = Q_c / P_{elec}`. The derivation and
  constants live in the engine (`plate/tec.ts`), NEVER in UI (the solver-knowledge rule).
  **`qMax` is used as a datasheet-consistency cross-check, not dropped (rev., review process F11):**
  the derivation above uses only `\Delta T_{max}, I_{max}, V_{max}, T_{h,ref}`, leaving `q_{max}` unused. Rather than
  drop the field, use it: the ideal model predicts a max cooling `Q_{c,max}(\Delta T=0) = \alpha \cdot I_{max} \cdot T_{h,ref} -
  \frac{1}{2} I_{max}^2 R` from the derived (α, R); if that disagrees with the datasheet `qMax` beyond a pinned
  tolerance, emit `TEC_DATASHEET_INCONSISTENT` (info) — a cheap guard that catches mistyped maxima.

- **D-E7-13 (rev. 2026-07-15 post-review) TEC couples to the plate by a DIRECT affine solve on the
  TEC-rect base temperatures (see D-E7-20), with a thermal-runaway detector; it composes with any
  cooling mode.** The die dissipates `Q_die` at the TEC cold face; the cold load `Qc = Q_die` is
  fixed. With the plate-side base temperature `Th` known under a rect, `Tc` falls out linearly:
  `T_c = (Q_{die} + \frac{1}{2} I^2 R + K \cdot T_h) / (\alpha \cdot I + K)`, and the heat delivered INTO the plate is
  `Q_h = Q_{die} + \alpha \cdot I \cdot (T_h - T_c) + I^2 R` (die power + electrical power). The plate solve then applies
  `Qh` (not `Q_die`) as the Neumann load at that rect and returns a new `Th`. **Convergence claim
  corrected (MAJOR, review physics#2 / process F9):** the earlier draft asserted "affine ⇒ converges
  in a few damped-Picard steps." That is a non-sequitur. The composed map `T_h = A \cdot Q_h + b` (plate,
  A > 0 K/W) with `Q_h = C \cdot T_h + d` (TEC, `C = dQ_h/dT_h = (\alpha I)^2/(\alpha I + K) > 0`) is **positive feedback**
  (hotter base → TEC dumps more Qh → hotter base); its Picard gain is `1 - \omega(1 - A \cdot C)`, which exceeds
  1 for *every* `\omega \in (0,1]` when `A \cdot C > 1` — damping only rescues oscillatory (negative-gain) maps like
  the Cooper `\Delta T^2` pool loop, not a divergent positive-gain one. Affine-ness gives no contraction.
  D-E7-20 therefore **solves it directly** (`T_h = (A \cdot d + b)/(1 - A \cdot C)` scalar, or the small
  n_rect×n_rect linear system) and treats `1 - A \cdot C \leq 0` as a *physical* thermal-runaway state
  (`TEC_THERMAL_RUNAWAY`), not an iteration cap. It **composes with any plate cooling mode** because
  it only changes the applied load and reads back the base temp — E0, E1, E4 flooded, and E7 bath /
  single-phase all present the same `TbaseAvg`-under-rect interface. On the **linear E0** path the A
  coefficient is exact (E5 verified fact #5: superposition holds, `Tj(P)` affine), so the direct
  solve is closed-form. On the **nonlinear** base modes (E1/flooded/bath, where h is evaluated at the
  wall temperature) the affine coefficient is the frozen-Robin slope *of the current outer iterate*;
  the TEC load update therefore **folds into the base-mode outer Picard at its cadence (one loop, not
  a nested loop)** — each base-mode iterate re-solves the affine `Tc`/`Qh` from the latest `Th`, and
  convergence is guarded by the base mode's existing outer loop (best-iterate fallback +
  `TEC_NOT_CONVERGED` only if the base loop caps out; determinism §8). The γ estimate is flagged as
  dependent on this folded composition being well-behaved (F9).
  **Composition with E5 `contactResistance` on the same rect — the decoration must be made TEC-aware
  (MAJOR, review contracts#5):** the die → TIM → TEC-cold-face stack means `contactResistance`
  applies ABOVE `Tc`: `T_junction = Tc + (Q_die/(w·d))·R″·1e-6`. But the shipped E5 `contactSources`
  decoration computes `junctionTemp = TbaseSrc + (rect.power/(w·d))·R″·1e-6` where `TbaseSrc` is the
  mean solved plate-base temp under the rect (≈ `Th`, the HOT side, since the cells carry `Qh`) and
  `appliedPower` echoes `rect.power = Q_die` (`index.ts:204-228`, line 219) — so with a TEC present it
  would add the contact rise above the wrong (hot) node and mix `Q_die` against the `Qh` Neumann load.
  γ therefore modifies the (otherwise byte-frozen E5) `contactSources` decoration to anchor on `Tc`
  and `Q_die` when the same rect carries `tec`, and defines the presence interaction: a rect with
  both emits both a `tecStages` entry and a `contactSources` entry, the latter reading `Tc`. Gate γ
  pins `T_junction` for a rect carrying BOTH. (The TIM between TEC hot face and plate is folded into
  the plate-side base reading for v1; a separate TIM2 is out of scope — see Open questions.)

- **D-E7-14 (rev. 2026-07-15 post-review; rev. 2026-07-16 post-γ-review) TEC outputs =
  `tecStages?: TecStageResult[]` (present IFF a TEC solve produced valid stages) + warnings.** Per
  stage (declared field order — canonicalizer sorts, so order is mirror/readability only, rev. review
  contracts#11): `label?`, `current`, `alpha`, `R`, `K`, `Tc`, `Th`, `Qc`, `Qh`, `powerElec`, `COP?`.
  **`COP` is optional + finite-guarded (MAJOR, review contracts#3 — D-E7-21):** `COP = Q_c/P_{elec}` goes
  non-finite at `I = 0` (`P_elec = 0`), a valid "compare on/off" configuration, and `canonicalize`
  throws on non-finite; so `COP` is post-assigned only when `P_elec > 0` (omit-when-undefined), never
  a sentinel 0. New codes: `TEC_OVERCURRENT` (I > Imax, warning), `TEC_DELTA_T_EXCEEDED`
  (`T_h - T_c \geq \Delta T_{max}` → no net pumping, warning/critical by margin), `TEC_NO_COOLING` (the cooling lift
  `T_h - T_c \leq 0`: the stage heats the die at this current/ΔT — the classic over-driven Peltier failure,
  warning; **the message reports the lift, not `Q_c = Q_{die} \geq 0` — rev. post-γ-review math#F4**),
  `TEC_THERMAL_RUNAWAY` (`1 - A \cdot C \leq 0` scalar or a non-positive Gaussian pivot ⇔ `\rho(A \cdot \text{diag}(C)) \geq 1` for
  n ≥ 2 — the physical divergence of D-E7-13/D-E7-20 — the stage cannot reach steady state, critical;
  **the n ≥ 2 message reports the failing pivot + rect index, not the max diagonal gain — rev.
  post-γ-review math#F2/parity#5/contracts#4**), `TEC_DATASHEET_INCONSISTENT` (D-E7-12, info),
  `TEC_NOT_CONVERGED` (base-mode outer cap hit on a folded composition, warning). Registered at γ.0.
  **(rev. 2026-07-16 post-γ-review — BLOCKER 1, review contracts#1 / math#F3 / parity#3)** The frozen
  set gains a **7th** code, **`TEC_UNSUPPORTED_MODE` (critical)**: a usable `tec` rect on a base mode
  the TEC solve does not yet compose with (E1 coupled channels / E4 flooded pool) is applied as its
  plain die load and emits this critical honesty warning **naming the mode** (no `tecStages` — the
  present-IFF-a-solve-ran rule; the E5 contactSources decoration for that rect is NOT tec-anchored, so
  its `junctionTemp` uses the plain-load anchor, and the warning tells the user the TEC was ignored),
  so a configured cooler cannot vanish silently. Set-extension-with-recorded-acceptance follows the
  `BATH_OVERFILLED` precedent; registered web + native, emitting tests on both engines (E1 and E4).
  E0 and the E7 bath compose fully and emit no such warning. `tecStages` is thus "present IFF a TEC
  solve produced valid stages" (absent on runaway, on an unusable datasheet, and on E1/E4).

- **D-E7-20 (new, 2026-07-15 post-review — replaces the Picard fixed point of the original D-E7-13)
  TEC coupling is a DIRECT affine solve with an explicit divergence guard.** The composed map is
  provably affine (`T_h = A \cdot Q_h + b`, `Q_h = C \cdot T_h + d`; A, C > 0 — see D-E7-13), so it is solved in
  closed form, not iterated:
  - **Single TEC rect:** `T_h = (A \cdot d + b) / (1 - A \cdot C)`, then back-substitute `Qh`, `Tc`, `Qc`, `COP`.
  - **Multiple TEC rects:** the small `n_rect × n_rect` linear system `(I - A \cdot \text{diag}(C)) \cdot T_h = A \cdot d + b`
    (A the rect-to-rect thermal-response matrix), solved directly.
  - **Divergence guard:** `1 - A \cdot C \leq 0` (scalar) or `\rho(A \cdot \text{diag}(C)) \geq 1` (matrix) is a *physical*
    thermal-runaway state — the TEC genuinely cannot reach steady state — reported as
    `TEC_THERMAL_RUNAWAY` (critical), NOT mislabeled `TEC_NOT_CONVERGED`. Typical TEC1-12706 on
    copper has `A \cdot C \ll 1`; `modules > 1` (`\alpha, R, K` scale up `\Rightarrow C` up), a low-h bath sink, or a thin/poor
    plate can push it toward 1, so the guard is load-bearing.
  - **Coefficient extraction:** on E0 the A coefficient is exact (superposition, E5 fact #5) — one
    linearized plate solve gives it. On E1/flooded/bath the affine slope is the frozen-Robin response
    of the current base-mode outer iterate, and the direct solve runs once per base-mode iterate
    (folded, D-E7-13), so the composition adds no nested loop. Gate γ includes an `A \cdot C \geq 1` runaway
    case (not only the ΔTmax knee) to exercise the guard.

### Two-phase immersion baths (E7ε — added 2026-07-16)

Dielectric immersion (Novec 649, FC-72) and two-phase water are the α bath family with different
fluids: nucleate pool boiling at a fixed pressure on the submerged faces of an interior cavity.
The pool solve itself (fill → classify → Cooper Picard → Zuber CHF) is REUSED UNCHANGED — ε is a
fluid/loop/pressure-semantics extension, not new solver physics.

- **D-E7-22 Loop discriminant + closed semantics.** `BathSpec.loop?: 'open' | 'closed'`; absent ⇒
  `'open'` (all pre-ε bath goldens byte-frozen — they don't author the key). `'closed'` is valid
  ONLY with `family: 'nucleatePool'` (`BATH_LOOP_INVALID`, critical, for closed natural-convection:
  a slurry bath has no vapor loop to close). At steady state the pool solve is IDENTICAL — a closed
  loop changes only interpretation and decoration: `timeToDry` is ABSENT (post-assign rule); the
  boil-off-rate outputs are kept and REINTERPRETED as vapor-generation rate (same number, same
  fields — the UI relabels); `BATH_OPEN_ATMOSPHERE` is suppressed and `BATH_CONDENSER_ASSUMED`
  (info) is emitted: ideal condenser, condensate returns saturated at pool pressure, condenser duty
  ≡ pool duty (definitional — NO redundant result field; the UI derives the readout).
- **D-E7-23 (rev. 2026-07-16 post-amendment-review) Bath fluid registry + property sourcing.** The
  nucleatePool fluid set widens from {Nitrogen} to {Nitrogen, Water, Novec649, FC72}. CoolProp-first
  with a TWO-PART ε.0 audit: (a) **availability** in BOTH engines' CoolProp builds (the WASM package
  and the vendored native submodule can differ by version), AND (b) **cross-engine value agreement**
  per candidate fluid — saturation/transport properties sampled at ≥3 pressures over the operating
  band must agree between the two builds within the bath native-parity tolerances (review
  contracts#3: presence ≠ agreement; a fluid added in a newer CoolProp release is the highest-risk
  case). A fluid failing EITHER part ships via an embedded provenance-cited `BathSatTable` (the α
  `ipaProps` pattern lifted to saturation properties: Tsat(P), ρf, ρg, hfg, σ, cpf, kf, μf over the
  band + molar mass for Cooper) — byte-identical in both engines, the embedded-IPA parity-test
  precedent. Expected: Nitrogen/Water present in both; Novec 649 present (CoolProp lists it, Pcrit
  1.869 MPa, M 316 — value-agreement still to verify); FC-72 ABSENT from CoolProp → table path.
  **FC-72 is a perfluorohexane-isomer MIXTURE (3M Fluorinert), not pure n-C6F14** — the table cites
  3M FC-72 product data, and the mixture-vs-pure caveat is recorded so a later reviewer doesn't
  "correct" it toward a single-species EOS (review physics#7). **Descope rule (mirrors α's IPA
  rule):** a fluid whose data cannot be provenance-cited (or whose CoolProp values disagree
  cross-engine with no table fallback sourced) ships later, not with invented values — ε ships
  whatever subset survives, minimum {Novec 649 or Water} + the loop/pressure machinery. Recorded
  `correlation30`-class limitations for the dielectrics: (i) boiling-incipience hysteresis of
  highly-wetting fluids is NOT modeled; (ii) **Cooper's molar-mass fit ceiling (~200 g/mol) is
  exceeded ~1.6× by Novec 649 (316) / FC-72 (~338)** — standard practice in electronics-cooling
  literature but an extrapolation, named as α named every other correlation limit (review
  physics#4); ε.1 sanity-bands the dielectric Cooper h against a published Novec-649/FC-72
  pool-boiling datapoint, not just the table properties.
- **D-E7-24 (rev. 2026-07-16 post-amendment-review) Pressure semantics (RESOLVES Q-E7-1 as (a);
  user, 2026-07-16).** `pressure` on nucleatePool is user-set above a **per-fluid registry floor**:
  each fluid records its triple-point pressure (N2 12.52 kPa, Water 0.611 kPa; table fluids per
  their cited band) — below the floor the solve REFUSES with `BATH_BELOW_FLUID_FLOOR` (critical;
  the liquid would freeze / the data ends), and within a named margin above it emits
  `BATH_NEAR_FLUID_FLOOR` (info) so a pumped LN2 pot approaching N2 solidification gets an honest
  signal instead of a generic props error (review physics#6). Warning matrix (thresholds are named
  constants; exact values [F]-reviewed at Gate ε): open + P ∈ [95, 110] kPa ⇒
  `BATH_OPEN_ATMOSPHERE` (unchanged α behavior); open + P < 95 kPa ⇒ `BATH_SUBAMBIENT_PUMPED`
  (info: sealed pumped pot; boil-off leaves via the vacuum pump; pump capacity NOT modeled — the
  pressure is a quasi-static boundary); open + P > 110 kPa ⇒ `BATH_PRESSURIZED` (info); closed ⇒
  `BATH_CONDENSER_ASSUMED` at any P. **Correlation envelope:** the nucleatePool path additionally
  emits `BATH_LOWPR_COOPER` (warning) when reduced pressure sits below a named floor
  (`COOPER_PR_FLOOR = 1e-3` — Cooper's fitted database bottoms out there), recorded as a
  `correlation30` limitation beside the film-boiling caveat: the 5 kPa water bath (pr ≈ 2.3e-4,
  Tsat ≈ 306 K) and deep-pumped pots stay EXPRESSIBLE but their boiling coefficient is an
  extrapolation and says so (review physics#1 — the showcase must not present an uncaveated
  out-of-envelope headline number).
- **Versioning (rev. 2026-07-16 — review contracts#1/#4):** the DEFAULT is no
  `E7_BATH_ENGINE_VERSION` bump: the loop discriminant and new fluids add paths, and the
  warning-matrix restructuring of `bath/outputs.ts` preserves existing-path RESULTS (the two LN2
  goldens are authored at 101325 Pa, inside the [95,110] kPa band ⇒ `BATH_OPEN_ATMOSPHERE`
  unchanged — Gate ε asserts the authored pressures sit in that band so a later band-constant
  change is caught, not shipped). The version is SHARED with α's three fixtures via
  `currentProvenanceVersions()`, so: if ε needs a genuine shared-path numeric fix, the sanctioned
  move is a bump + regeneration of ALL bath fixtures with documented deltas (the α-remediation
  precedent, bb39841) — and Gate ε's "pre-ε goldens byte-frozen" then applies MODULO that single
  documented, version-bumped regeneration. `--force` remains forbidden. Note ε's new fixtures are
  provenance-indistinguishable from α's (same key by design); caseIds + the ownership ledger
  distinguish them.

### Supercritical channels (E7ζ — added 2026-07-16, EXPERIMENTAL)

sCO2 forced convection above the critical point (Pcrit = 7.377 MPa, Tpc(8 MPa) ≈ 307.8 K): single
phase thermodynamically, but ρ/μ/cp vary violently across the pseudo-critical line. The β
enthalpy-state march is the RIGHT substrate: h(T) is strictly increasing at supercritical P, so
`h_out = h_in + Q_bin/ṁ` with `T = T(h)` stays well-conditioned exactly where cp(T) spikes — the
march structure is reused unchanged; only the property table and the wall closure differ.

- **D-E7-25 Phase discriminant.** `ChannelFlowSpec.phase` widens to
  `'twoPhase' | 'singlePhase' | 'supercritical'` (absent ⇒ twoPhase; the β sp golden and both E1
  goldens byte-frozen). Requires operating P > Pcrit: `SC_SUBCRITICAL_PRESSURE` (critical, REFUSES
  — two-phase CO2 belongs to the E1 path, not here).
- **D-E7-26 SupercriticalPropTable.** T-keyed over [T_in − margin, T_max] at operating P via
  CoolProp CO2, storing ρ, μ, k, cp, h(T) (+ T(h) inverse via the β Fritsch-Carlson pattern).
  **Deterministic node placement (rev. 2026-07-16 — review physics#3):** a stated uniform base
  grid + ACCURACY-BASED deterministic refinement: bisect the interval containing argmax(cp) until
  its tabulated cp agrees with `PropsSI` cp at the interval midpoint within a named tolerance (or a
  fixed max depth is hit — depth budget > 2), and a TABLE-BUILD ASSERTION that the tabulated cp
  maximum captures ≥ 90% of the CoolProp cp maximum over the band (the 8 MPa spike is 8–15× and
  only a few K wide — a midpoint-trigger 2-level rule can miss it, corrupting the local `cp_b`
  denominator in the Jackson ratio). All refinement inputs are (P, band) only — never solver
  state — so the table stays byte-deterministic. ρ_w at wall temperature is a table
  lookup at the outer wall loop's current iterate (the wall field is already iterated — no new
  loop).
- **D-E7-27 Jackson closure + ΔP.** Turbulent (`Re \geq 4000`):
  `Nu = 0.0183 \cdot Re_b^{0.82} \cdot \bar{Pr}_b^{0.5} \cdot (\rho_w/\rho_b)^{0.3} \cdot (\bar{c}_p/c_{p,b})^n` with `\bar{c}_p = (h_w - h_b)/(T_w - T_b)`
  (exact with the h-state) and the standard three-branch Jackson n-rule keyed on (T_b, T_w) vs
  Tpc — constants cited (Jackson 2002; Krasnoshchekov–Protopopov). Re < 4000 falls back to the β
  `singlePhaseNu` WITHOUT property-ratio factors + `SC_LOW_RE` (info). Pressure drop adds the
  acceleration term `G^2 \cdot \Delta(1/\rho)` per bin (large for sCO2 — density can halve along the channel);
  ζ.0 verifies whether the E1 two-phase march's acceleration form is reusable and pins the form
  with its citation. Friction at local properties via the β friction path.
- **D-E7-28 (rev. 2026-07-16 — review physics#5) EXPERIMENTAL tagging + deterioration.**
  `SC_EXPERIMENTAL` (info) is ALWAYS emitted whenever a supercritical solve produces a result — no
  schema flag; the UI badges off the warning code. `SC_DETERIORATION_RISK` (warning) fires on a
  **CO2-specific, correctly-dimensioned onset criterion pinned at ζ.0 with its citation** — e.g.
  the supercritical boiling number `SBO = q''_w/(G \cdot i_{pc})` with its published onset value, or a
  CO2-fitted `q''_{onset} = m \cdot G^n`. (The familiar "0.2" coefficient is the supercritical-WATER form
  `q_{onset}[\text{kW/m}^2] = 0.2 \cdot G^{1.2}` — linearizing it to `0.2 \cdot G` changes the units and is NOT a standard
  sCO2 criterion; the amendment's earlier wording is superseded.) Heat-transfer deterioration is
  WARNED, never modeled. `SC_PSEUDOCRITICAL_CROSSED` (info) when bulk T crosses Tpc along any
  channel; `SC_PROPS_RANGE` on table exit.
- **D-E7-29 (rev. 2026-07-16 — review contracts#5) Versioning + validation wiring.**
  `E7_SC_ENGINE_VERSION = 'e7-sc-0.1.0'` in `result.provenance`, present **IFF a supercritical
  solve produced a result** (the verified-fact-#7 discipline, matching bath — NOT
  "IFF phase==='supercritical'"): the `SC_SUBCRITICAL_PRESSURE` refusal returns a bare result
  carrying neither `e7-sc` provenance nor `SC_EXPERIMENTAL` (the `BATH_NO_INTERIOR_VOID`
  precedent). ζ.0 must also add `E7_SC_ENGINE_VERSION` to `currentProvenanceVersions()`
  (caseRunner.ts) or its own fixtures read perpetually "bumped". EngineBlock frozen. New golden
  kind `plate-sc-*`
  delegated to `plate::supercritical_golden_test` (registered ctest + `golden.cpp`
  kKnownNativeGates/kDelegatedGatesByKind entries — the fail-closed cryoparity owner gate from the
  α remediation applies).

### Cross-cutting

- **D-E7-15 (rev. 2026-07-15 post-review) Engine versioning: bump NOTHING that already exists; every
  new path stamps its own semver IN `result.provenance` ONLY — never in the shared golden `engine`
  block.** No E7 change touches a numeric output on an existing path (all four features are opt-in,
  absent ⇒ byte-identical), so `CYCLE_ENGINE_VERSION` and `E1_ENGINE_VERSION` are NOT bumped (the
  convention: bump only when numeric outputs change on existing paths, CLAUDE.md Validation). Each
  new solver path stamps a NEW `ResultProvenance.engineVersion`:
  `E7_BATH_ENGINE_VERSION = 'e7-bath-0.1.0'`, `E7_SP_ENGINE_VERSION = 'e7-sp-0.1.0'`,
  `E7_TEC_ENGINE_VERSION = 'e7-tec-0.1.0'`, **post-assigned onto `result.provenance` only when that
  path is active** (the mirror of the presence rule — bath result carries it IFF bath solved, sp IFF
  single-phase, tec IFF any rect carries `tec`).
  **BLOCKER (review contracts#1): the golden `engine` block must NOT learn these keys.** The earlier
  draft said the `engine` block "learns the new keys" — but that block is GLOBAL, not per-case:
  `currentEngineBlock()` returns a fixed `{cycle, e1}` (`caseRunner.ts:51-54, 154-156`) and
  `buildExpected` stamps it into *every* expected file (`caseRunner.ts:292`); all 15 fixtures already
  carry `"engine":{"cycle":…,"e1":…}` and the byte-gate compares the whole text. Adding
  `bath/sp/tec` there and regenerating rewrites the top-level `engine` object bytes in ALL 15 files
  (the two flooded fixtures included) — violating the byte-freeze the moment an executor follows it.
  So the `engine` block / `EngineBlock` interface / `currentEngineBlock()` are **frozen at
  `{cycle, e1}`**; drift/bump detection for E7 routes off `result.provenance.engineVersion` instead.
  Because the 15 existing goldens are on paths that stamp no E7 provenance, they keep no E7 key and
  stay byte-identical.
  **BLOCKER-adjacent (review contracts#2): teach the goldens:gen refuse-gate the new field — a
  scheduled [F] work item at α.0/β.0/γ.0.** The load-bearing refuse-to-overwrite gate reads ONLY
  `cycle`/`e1` today (`scripts/generate-goldens.mjs:432-436` `--write`, `:412-413` `--check`; plus
  the vitest reason-classifier `goldens.test.ts:129`). So after bumping `E7_BATH_ENGINE_VERSION`
  0.1.0→0.1.1, `versionDiffers` is FALSE and the existing bath fixture is *refused* regeneration,
  forcing `--force` (which the message itself documents as "NOT for numeric changes", destroying the
  audit trail). Both the `--write` gate and the `--check`/vitest classifiers must additionally detect
  a change on the per-case `result.provenance.engineVersion` (bath/sp/tec). This is invisible until
  the first mid-milestone numeric fix — it is added explicitly to each engine milestone's `[F]`
  contract item, not left to discovery.
  **TEC provenance for E0/flooded base modes (review contracts#7):** `provenance` is stamped today
  only on the E1 branch (`index.ts:515`); E0/flooded carry none (`types.ts:600`). A TEC-composed
  result therefore CREATES a `provenance` block (present-IFF-tec) carrying
  `engineVersion = E7_TEC_ENGINE_VERSION`; when an E1 provenance already exists, the TEC version rides
  a separate `tecEngineVersion` field rather than overwriting `engineVersion`. `plate-tec-e0` is thus
  the first E0-path result to carry a `provenance` block — acceptable, gated present-IFF-tec. Decided
  here (not "[F] decides") at γ.0.
  New warning codes are registered in `native/libs/core/src/warnings_registry.cpp` (each anchored
  to its TS emission site, the existing pattern) — a native ctest already asserts every emitted
  code is registered.

- **D-E7-21 Non-finite derived scalars are optional + post-assigned only when finite
  (omit-when-undefined) — the golden canonicalizer THROWS on non-finite.** `canonicalize` rejects a
  non-finite scalar with a throw, not a `null` (`goldens.ts:60-66`), so any golden case that drives a
  derived output non-finite makes generation and the double-solve byte-gate throw and the app result
  un-serializable. The new derived scalars that can go non-finite on *valid* inputs — TEC `COP`
  (I = 0 ⇒ P_elec = 0), bath `timeToDryS` (zero die load ⇒ ṁ_boil → 0), bath `chfRatio` (degenerate
  submerged/peak-flux) — are therefore all OPTIONAL and post-assigned only when `Number.isFinite`,
  never as a sentinel. This is the presence rule applied to derived scalars, pinned in the D-E7-7 /
  D-E7-14 contracts (not left to `[O]`).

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
  procedural" asset posture. Three presets ship in δ, each with a PINNED void-classification
  invariant the δ.3 gate asserts *before* it solves (rev., review process F10 — the presets ride
  opposite void contracts and a generator error otherwise fails silently as a wrong wetted set that
  still "solves"):
  - an **LN2 pot** (base slab + walls, die on the exterior base) and a **dry-ice pot** (same family,
    wider/shallower): each generator emits a logical top-seal `PortRegion` over the open rim so the
    interior classifies `VOID_INTERNAL` (D-E7-18). Invariant: exactly one enclosed interior cavity;
    outer walls stay `VOID_OUTSIDE`; base excluded. (Under the D-E7-18 fix a pot is sealed-internal —
    the earlier "interior flood-fills as boundary-reachable void ⇒ allExceptBase wets the interior"
    framing was the wetting bug; corrected verified fact #8.)
  - a **waterblock** (a slab with an internal channel + inlet/outlet `PortRegion`s for
    `internalChannels` + the single-phase spec — the highest-effort generator, since it must produce
    an enclosed cavity with two ports). Invariant: the ported channel classifies `VOID_INTERNAL`; the
    pot generators must NOT emit a channel port and the waterblock MUST.

  If a realistic imported STL is ever wanted it goes under `assets/` with an `assets/CREDITS.md`
  provenance entry (CC0/self-modeled), but v1 is parametric.

- **D-E7-17 (rev. 2026-07-15 post-review) Per-milestone web+native ENGINE twins and goldens; UI
  panels batched into δ. Delegation tiers as D-E5-5/D-E6-8.** Physics lands web-first with
  tests/goldens, then transliterated 1:1 into `native/libs/plate/` in the SAME milestone (NOT the E6
  deferred-δ deviation — E7 keeps the E4/E5 per-milestone native-parity discipline for the *engine*,
  which is the risky, drift-prone part). What IS batched into δ is the *presentation* surface: the
  three features share one Plate Lab UI (`src/ui/platelab/` ↔ `native/apps/cryostudio/ui/platelab/`,
  byte-verbatim strings), the store selectors that assemble the runtime specs (`plateInput.ts` +
  `PlateInputState` — a `[F]` contracts file), design-file persistence of the new UI controls
  (`designFile.ts` + native `design_file.cpp`/`loadMapToOjson`), and units-boundary formatters
  (`units.ts`, append-only) — porting one shared UI once at δ beats porting it three times.
  **Same-commit twin — defined for NEW file pairs (rev., review process F6):** CLAUDE.md's rule binds
  *already-mirrored* files; a brand-new module (`bath/couple.ts`) is not "mirrored" until its native
  twin (`bath.cpp`) exists. Rule of record: **a new module's native twin lands in the SAME milestone
  as the web original; once it lands, both are subject to the same-commit rule; until it lands, no
  second lane may edit the web original.** Consequently the α outputs/decoration lane (α.2) is
  SERIALIZED before the α native port (α.3) — or α.3's scope explicitly includes the α.2 decoration's
  native twin — so α.3 never transliterates a target α.2 is still mutating (the exact gap that
  produced E6's deferred-parity debt). Same for β/γ.
  **Dispatch-site guard corrected (rev., review process F5):** the "exhaustive switch fails to compile
  on a mis-mapped enum" safety net covers ONE native site (`simulate.cpp:225`) and ZERO web sites.
  The `Bath` value must be handled explicitly at the five other native `== FloodedPool` predicates
  (`simulate.cpp:195, 247, 252, 261, 322` — e.g. `:261` builds the E0 uniform-h Robin for
  `!= FloodedPool`, so `Bath` falls through unless changed to `&& != Bath`) and the six web
  `=== 'floodedPool'` predicates (`index.ts:250, 288, 298, 303, 310, 396` — a string union with no
  `never`-exhaustiveness). α.0 carries an explicit checklist of all twelve, and adds a web
  `assertNever` helper so TS flags an unhandled mode thereafter.
  New golden prefixes `plate-bath-*`, `plate-sp-*`, `plate-tec-*` are added additively (`validation/`
  additive-only within the epic), each wired through `validation/golden/native-ownership.json` as
  **delegated** to a new specialized ctest owner, using the ledger's namespaced form
  `plate::bath_golden_test`, `plate::singlephase_golden_test`, `plate::tec_golden_test` (NOT the bare
  names — every existing `nativeGate` is `namespace::name`, `native-ownership.json:7-77`). The
  cryoparity aggregate runner executes only `run-cycle`/`run-plate-e0` and records everything else as
  delegated (verified fact #9), so no aggregate-runner code change is needed — but **a new gate must
  verify each `delegated` `nativeGate` string resolves to a CMake-registered ctest (rev., review
  contracts#4):** cryoparity today records `delegated → skip` *without* checking the named owner
  exists (`main.cpp:619-627`), so an ownership entry with a forgotten/misnamed ctest ships
  parity-green and never natively verified. Add a ctest (or fail cryoparity) asserting every
  `delegated` owner is a registered test; the corrected verified fact #9 records this.
  **Native golden verification is field-by-field, not byte-compare (rev., review process F8):**
  `system_test.cpp` checks results with explicit per-field `ct::check` blocks (channels `:134-155`,
  contactSources `:156-178`), so each new RESULT block (`bath`, `tecStages`, single-phase
  `phase`/`mixedExitTemperature`) needs its own result-check code, and the embedded IPA table +
  single-phase `LiquidPropTable` need new parsers (native can't call CoolProp for IPA — fact #3).
  α.4/β.4/γ.3 scope includes "extend the result-check half of `system_test.cpp` + author embedded
  prop-table parsers," beyond the input-side `buildInput` extension. Each new case bumps the
  `goldens.test.ts` count guard (`.toBe(15)` → 16, 17, …, verified fact #11). [S]/[O]/[F] tiers,
  stuck-report rule, and adversarial review before every [F] gate as D-E3-6/D-E4-6/D-E5-5.

## Corrections of record / verified facts (executor briefs must not re-derive these wrong)

1. **The E4 flooded solver already IS an LN2 pool-boiling solver at a fixed level — for the IMMERSED
   geometry.** `runFloodedPool`'s M1 user-set-level path (`flooded/index.ts:517-531`) does exactly:
   classify submerged faces (`classifySubmerged`), evaluate the exact Cooper closure at the lagged
   wall field (`evalG`, `:304-351`), damped-Picard on the wall field (ω = 0.4, growth safeguard),
   final polish solve at 1e-6, and Zuber-CHF diagnostic (`:403-419`). The bath reuses this
   outer-loop + closure structure (D-E7-2) and does not reinvent boiling physics. **But E4 models a
   plate IMMERSED IN a pool (all exterior faces wetted); an LN2 pot holds liquid INSIDE a vessel —
   the geometric inverse.** So the bath reuses the *numerics and closures* but NOT E4's wetted-set /
   fill-volume collection, which are re-keyed to the interior cavity (D-E7-18 / D-E7-3, corrected
   fact #8).
2. **The level NUMERICS are PURE and reusable; the free-volume PROFILE is NOT reusable as-is for a
   pot.** `freeVolumeBelow`, `solveLevelFromCharge`, `classifySubmerged`, `floodedZLevel` (`level.ts`,
   `robin.ts`) take plain numbers, no props/solver calls, and bath fill uses the same monotone
   bisection `freeVolumeBelow(profile, L) = V_pour` (D-E7-3). **However `buildFreeVolumeProfile`
   counts bbox-minus-solid void per layer (`level.ts:67`), which for a pot includes the room around
   the vessel** — so the bath builds a cavity-restricted profile (interior `VOID_INTERNAL` cells only)
   in `bath/fill.ts` rather than reusing `flooded/level.ts`'s profile (D-E7-3, corrected).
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
6. **The plate solve is linear in loads (affine `Tj(P)`), so the TEC coupling has a DIRECT solve —
   but affine-ness does NOT imply Picard convergence.** E5 verified fact #5: on the uniform-h path
   superposition holds and `Tj(P)` is affine; the E1/bath paths are a frozen-Robin linear solve per
   outer iterate. TEC's `Qh` is affine in `Th` at fixed I (D-E7-13), so the composed map is affine —
   which means it is **solved directly** (D-E7-20), not by a damped-Picard fixed point. The earlier
   "converges in a few Picard steps" claim was wrong: the composed gain `A \cdot C > 0` is positive
   feedback and diverges for `A \cdot C > 1` at every ω (review physics#2). Direct solve + a
   `1 - A \cdot C \leq 0` runaway guard replace it.
7. **Presence-rule discipline is load-bearing and already mirrored.** Optional result fields
   (`channels`, `flooded`, `contactSources`) are POST-ASSIGNED, never in the result literal, so an
   absent input yields an absent key (not `undefined`) and byte-identical output (`index.ts:204-228`,
   `simulate.cpp:148-174`; canonical JSON `writeOpt`/`readOpt`). `bath`, `tecStages`, the single-phase
   `phase` marker follow it exactly — including the "present IFF a solve produced a result" form for
   `bath` (early-error bath paths return a bare grid result, so the rule is not "IFF wettedMode ===
   'bath'", D-E7-7, review contracts#8), and the non-finite-guarded optional scalars (D-E7-21).
8. **(CORRECTED post-review) `wettedMode` is 3-value (web) mirrored by a 2-value `cc::WettedMode` +
   an EXHAUSTIVE switch that must fail to compile on a mis-mapped new value** (`simulate.cpp:225-235`).
   `collectBoundaryFaces` lands `floodedPool` in the `allExceptBase` branch because a submerged plate
   wets all exterior faces. **A `'bath'` pot does NOT map the same way.** An open-top pot's interior is
   `VOID_OUTSIDE` — the domain-boundary flood-fill reaches it through the open top (`classifyVoids`,
   `voxelize.ts:327-365`), the SAME class as the room — so `allExceptBase` would wet the OUTER walls
   too (`isExterior`, `voxelize.ts:442-446`), and `classifySubmerged` (z-only, `robin.ts:63-79`) has no
   interior/exterior test. The bath instead seals the interior to `VOID_INTERNAL` and collects it
   `internalChannels`-style (D-E7-18), so `case Bath → InternalChannels`; the wetted set is the
   interior floor + interior walls, and the exterior base (die face) + outer walls are excluded
   because they border `VOID_OUTSIDE`. (This corrects the earlier fact #8, which claimed
   `allExceptBase` wets "the interior … exactly the bath geometry" — it does not.)
9. **(CORRECTED post-review) cryoparity dispatches by the ownership ledger, but does NOT verify a
   `delegated` case's ctest owner exists.** `main.cpp:600-635` iterates
   `validation/golden/native-ownership.json`; `ledgerMode ∈ {run-cycle, run-plate-e0, delegated}`, and
   the loader is fail-closed on an *unowned* case (id mismatch ⇒ throw, `:596-599`). But for a
   `delegated` case it records `skip` **without checking the named `nativeGate` resolves to a
   registered ctest** (`:619-627`) — so an ownership entry with a forgotten/misnamed owner ships
   parity-green and is never natively verified (review contracts#4). New
   `plate-bath-*`/`plate-sp-*`/`plate-tec-*` need ownership entries (delegated, namespaced owner
   names) + new ctest owners + a gate asserting every delegated owner is a registered ctest (D-E7-17);
   no aggregate-runner code change.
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

Estimate honesty (rev. 2026-07-15 post-review — up from ~23–27; the review re-baselined δ against
the E6-δ actual and added the interior-void/`BoundaryFaces.dir`/direct-TEC-solve work): **~27–34
agent-days** (α 9–11 + β 4–5 + γ 6–7 + δ 8–11), which now correctly EXCEEDS E6 (25–30) given E7 does
per-milestone native parity across three engine milestones — the risky part E6 deferred (review
process F3). α is a large closure +
fill + geometry-classification milestone, γ is novel coupled-stage work, δ is the largest (a broad
UI × 2 sides + three parametric generators × 2 sides + the preset mechanism + persistence).
**2026-07-16 scope extension:** ε (~5–7) + ζ (~4–5) raise the epic total to **~36–46 agent-days**;
both ride machinery α/β built, so their estimates are dominated by property sourcing (ε) and
closure validation (ζ), not solver work.
Per-milestone abort/descope criteria for the two low-confidence dependencies are recorded under each
milestone (review process F12).

### E7α — Bath family: LN2 pot + dry-ice bath (~9–11 agent-days)

Interior-cavity fill/level + submerged classification + the closure-pluggable outer loop +
`BoundaryFaces.dir`, web + native + goldens. α.0→α.1 serial (the schema + closure seam + wetted-set
gate the family); **α.2 (outputs/warnings) is SERIALIZED BEFORE α.3 (native port)** so the native
twin never transliterates a still-mutating web module (D-E7-17 same-commit-twin rule / review F6) —
the earlier "α.2 and α.3 as parallel lanes" is withdrawn.

**Abort/descope criterion (review F12):** if the natural-convection lumped-`L_c` closure cannot be
bounded to its `correlation30` class against a reference (analytic or literature) at α.1, ship
dry-ice as a fixed-`h` manual-override mode only and defer the Churchill-Chu/McAdams closure to a
follow-up; α still ships LN2. If IPA provenance (ρ/μ/k/cp/β over the film-temperature band, D-E7-5)
cannot be sourced, dry-ice slips to a follow-up and α ships LN2-only.

- **α.0 [F] contracts — FIRST**: `WettedMode` gains `'bath'`; `BathSpec` (`family:
  'nucleatePool' | 'naturalConvection'`; `fluid`; `pressure?` (nucleatePool) | `bathTemp?`
  (naturalConvection); `poured: { volumeM3: number } | { massKg: number }` discriminated, D-E7-3a;
  `seal: PortRegion` interior top-seal, D-E7-18); `BathResult` (D-E7-7); the full new warning-code
  set incl. `BATH_NO_INTERIOR_VOID`/`BATH_POURED_AMBIGUOUS` (D-E7-7); `E7_BATH_ENGINE_VERSION`
  (stamped into `result.provenance` only, D-E7-15). `BoundaryFaces.dir` per-face array (D-E7-19),
  web + native struct + voxelizer same-commit. **Dispatch checklist:** handle `Bath` at all twelve
  `FloodedPool` predicate sites (native `simulate.cpp:195,225,247,252,261,322`; web
  `index.ts:250,288,298,303,310,396`) + add a web `assertNever` (D-E7-17 / review F5). **goldens:gen
  provenance-gate work item:** teach the `--write`/`--check`/vitest classifiers to detect a change on
  `result.provenance.engineVersion` (D-E7-15 / review contracts#2). Runtime-only `bath` key
  (assembled by the store at δ; goldens author it directly). Absent ⇒ byte-identical everything.
  Native `cryo::WettedMode::Bath` + `case Bath → InternalChannels`; `warnings_registry.cpp` entries.
- **α.1 [F] engine**: `src/engine/plate/bath/` — `fill.ts` (poured → level on the **cavity-restricted**
  free-volume profile counting only interior `VOID_INTERNAL` cells, D-E7-3/D-E7-18; NOT
  `flooded/level.ts`'s bbox-minus-solid), `couple.ts` (closure-pluggable damped-Picard outer loop, ω
  per family, D-E7-2), the two closures (`nucleatePool` reusing `cooperPoolH`; `naturalConvection` via
  new `churchillChuVerticalNu`/`horizontalPlateNu` in `correlations.ts`, orientation from the new
  `faces.dir` array with the typed per-orientation `L_c`, D-E7-6/D-E7-19; properties at film-T,
  D-E7-5). Interior-cavity wetting via `internalChannels`-style face collection on the sealed cavity;
  `BATH_NO_INTERIOR_VOID` (critical, bare grid) when no `VOID_INTERNAL` cavity is found (D-E7-18).
  Dispatch in `plate/index.ts` (a `wettedMode === 'bath'` branch beside the flooded branch,
  `finalizeResult` with `TfluidRef = Tbath`).
- **α.2 [O] outputs + warnings**: boil-off (kg/s, L/h) anchored to the polished `poolDuty`/`QFinal`
  (D-E7-7/review physics#10), near-exact quasi-static time-to-dry (corrected caveat, D-E7-7), CHF
  margin (reuse `zuberCHF`), film-boiling caution, open-atmosphere + slurry caveats;
  finite-guarded/post-assigned `BathResult` decoration (present IFF a bath solve produced a result,
  D-E7-7/D-E7-21). `bath/warnings.ts` message factories (byte-pinned for the native mirror, the
  `flooded/warnings.ts` pattern). **Serialized before α.3.**
- **α.3 [O] props prep + native port**: `prepareBathRun` (Nitrogen `SatTable` twin of
  `prepareFloodedRun`; IPA `ipaProps.ts` provenance-cited film-T-band liquid table +
  `LiquidPropTable`-style interp); 1:1 transliteration into `native/libs/plate/src/bath.cpp` (+
  `correlations.cpp`, `warnings.cpp`, the `BoundaryFaces.dir` voxelizer change, AND the α.2
  decoration's native twin — D-E7-17 F6); every new source appended to the plate determinism guard
  (`DeterminismGuard.cmake` — no `chrono`/`rand`).
- **α.4 [S] goldens**: THREE bath cases — `plate-bath-ln2-pot` (Nitrogen, poured mass, authored at a
  nucleate-VALID superheat ΔT ≲ 10 K so the byte-pinned Cooper h is physically defensible, review
  physics#7), `plate-bath-ln2-overdriven` (a past-CHF case whose sole purpose is to assert
  `BATH_FILM_BOILING_RISK` + critical `BATH_CHF_MARGIN` both fire — documented as such), and
  `plate-bath-dryice` (IPA, natural convection, with boundary-adjacent submerged faces to exercise
  the `dir`/`−1` path, review F2). **(reconciled 2026-07-16 post-α-review, contracts#6) The
  `dir`/`−1` requirement is STRUCTURALLY UNSATISFIABLE for a bath: `internalChannels`-style
  collection wets a face only when its neighbour is an in-grid `VOID_INTERNAL` cell, so a
  bath-wetted face's `wettedVoid` is never `−1` (`voxelize.ts:455-460`). D-E7-19's `dir` array is
  still justified (orientation cannot be derived otherwise), but the `−1` motivation is moot for
  bath; the dryice golden exercises dir 0-3 + dir 5, and dir-4 (hot-face-down) is covered by the
  correlation unit tests (both engines, `correlations_test.cpp` / `engine.test.ts`). Recorded in
  `docs/design/e7-noncycle-status.md`.** Authored `PlateSimInput`, byte-gated on win32/node24,
  tolerance-gated off-platform; ownership-ledger entries (delegated to `plate::bath_golden_test`);
  count-guard bump (15→18); `system_test.cpp` **`buildInput` extension AND a `bath` result-check
  block + an embedded IPA-table parser** (review F8).
- **Gate α**: full web battery (vitest, `tsc -b`, lint, `goldens:check`, `goldens:modules:check`) +
  native battery (ninja, `ctest -E gpu`); ALL 15 pre-existing goldens byte-untouched (absent `bath`
  ⇒ old behavior exactly); the two flooded goldens specifically byte-frozen (D-E7-1); a determinism
  double-solve on each bath case; the LN2-overdriven case emits both `BATH_FILM_BOILING_RISK` and
  `BATH_CHF_MARGIN` and the dry-ice case `BATH_SLURRY_UNCERTAINTY`. **Non-tautological energy check
  (review physics#6/F7):** assert (a) `poolDuty \approx \Sigma(\text{die Neumann load})` within tol (energy closure —
  `\dot{m}_{boil} \cdot h_{fg} \equiv Q_{liq}` is circular by definition and is NOT the gate), and (b) an INDEPENDENT
  submerged-**area** / peak-wall-superheat assertion against a hand-computed interior-only expectation
  (so a wetted-set regression — the D-E7-18 blocker — is caught at α, not δ). Native-vs-web parity
  within `NATIVE_GATES`; adversarial review before the gate closes.

### E7β — Single-phase channel mode (waterblock) (~4–5 agent-days)

- **β.0 [F] contracts**: `ChannelFlowSpec.phase?: 'twoPhase' | 'singlePhase'` (absent ⇒ twoPhase),
  `ChannelFlowSpec.inletTemperature?` (with `inletEnthalpy` staying REQUIRED — single-phase authors
  `inletEnthalpy: 0`, D-E7-8/review contracts#10); `PlateChannelsResult`/`ChannelResult` gain `phase?`
  + `mixedExitTemperature?`; `E7_SP_ENGINE_VERSION` (into `result.provenance` only); new codes
  `SP_PROPS_RANGE`, `SP_BOILING_ONSET`, `SP_HIGH_EXIT_DT`. goldens:gen provenance-gate work item
  (D-E7-15). Absent ⇒ the two E1 goldens byte-identical.
- **β.1 [F] engine**: `channels/singlePhase/` — `march.ts` (sensible: `h_out = h_in + Q_bin/ṁ` the
  state update, local `T = T(h_local)` resolved from the `LiquidPropTable` so props/`h` are
  unambiguous, `dT = q/(\dot{m} \cdot cp)` a diagnostic only — D-E7-8/review physics#8; no quality), `hField.ts`
  (`h = singlePhaseNu(Re,Pr) \cdot k_{liq}/Dh`); orchestrator reusing `splitFlow` + `geodesic` + the outer
  wall loop, never calling the boiling closure (D-E7-8). `SP_BOILING_ONSET` when any local
  `T_w > Tsat(P)`. `LEDINEGG_RISK` is NOT emitted on this path (D-E7-10/review physics#9). Entrance-
  region under-prediction recorded as a fidelity limitation, closure unchanged (D-E7-8).
- **β.2 [O] props prep**: `prepareSinglePhaseRun` — `LiquidPropTable` over `[T_in, T_in + ΔT_max]`
  at operating P via CoolProp Water, Fritsch-Carlson interp in T (reuse `satTable.ts` interpolator);
  build failure ⇒ `SP_PROPS_RANGE` + uniform-h fallback. R718 default; fixed inlet T + ṁ.
- **β.3 [O] native port**: 1:1 into `native/libs/plate/src/channels/singlePhase/*`; determinism
  guard; `warnings_registry.cpp`; `system_test.cpp` single-phase result-check block + `LiquidPropTable`
  parser (review F8).
- **β.4 [S] golden**: `plate-sp-waterblock` (Water, fixed inlet T + ṁ, an internal-channel mesh);
  ownership entry (delegated to `plate::singlephase_golden_test`); count-guard bump (18→19);
  `buildInput` extension.
- **Gate β**: full web + native batteries; ALL pre-existing goldens byte-untouched (absent `phase`
  ⇒ two-phase exactly); a `SP_BOILING_ONSET` case (hot block) asserts the warning fires and the
  single-phase h is reported honestly; **exit-T checked against an INDEPENDENT analytic single-channel
  NTU result, NOT against the march's own `\Sigma Q_{bin} = \dot{m} \cdot cp \cdot \Delta T` accumulation (which telescopes from the
  march definition and catches only a summation bug — review F7)**; the boiling closure is never
  reached (a unit assertion / coverage note); native parity; adversarial review.

### E7γ — TEC (Peltier) stage (~6–7 agent-days)

Flagged dependent on the folded TEC×base-mode composition being well-behaved (D-E7-13/review F9).

- **γ.0 [F] contracts**: `HeatSourceRect.tec?: TecStageSpec` (after `contactResistance`, persists via
  placement — D-E7-11); `PlateSimResult.tecStages?: TecStageResult[]` (present IFF any rect carries
  `tec`; `COP` optional/finite-guarded — D-E7-21); `E7_TEC_ENGINE_VERSION` (creates a
  `result.provenance` block present-IFF-tec, or `tecEngineVersion` alongside an E1 provenance —
  D-E7-15/review contracts#7); codes `TEC_OVERCURRENT`, `TEC_DELTA_T_EXCEEDED`, `TEC_NO_COOLING`,
  `TEC_THERMAL_RUNAWAY`, `TEC_DATASHEET_INCONSISTENT`, `TEC_NOT_CONVERGED`. goldens:gen provenance-gate
  work item. Absent ⇒ byte-identical.
- **γ.1 [F] engine**: `plate/tec.ts` — datasheet → (α, R, K) derivation + `qMax` consistency check
  (D-E7-12), the affine cold-side solve, and the **DIRECT** affine base-temp solve with the
  `1 - A \cdot C \leq 0` thermal-runaway guard (D-E7-20 — NOT a damped-Picard fixed point); composes with
  E0/E1/E4/bath, the load update FOLDED into the base-mode outer iterate for nonlinear modes
  (D-E7-13/review F9). **TEC-aware `contactSources` decoration:** when a rect carries both `tec` and
  `contactResistance`, anchor `T_junction` on `Tc` + `Q_die`, not `TbaseSrc`(≈`Th`) + `rect.power`
  (D-E7-13/review contracts#5).
- **γ.2 [O] outputs + warnings + native port**: `TecStageResult` decoration (present IFF any `tec`);
  over-current/ΔTmax/no-cooling/runaway/datasheet-inconsistent/non-convergence warnings; 1:1 into
  `native/libs/plate/src/tec.cpp` + the `contactSources` TEC-aware change; registry + determinism
  guard; `system_test.cpp` `tecStages` result-check block (review F8).
- **γ.3 [S] goldens**: `plate-tec-e0` (TEC over a uniform-h plate — the closed-form direct solve),
  `plate-tec-flooded` (TEC composed with an E4 or E7-bath cold sink — the folded nonlinear path), and
  `plate-tec-runaway` (an `A \cdot C \geq 1` case asserting `TEC_THERMAL_RUNAWAY`, review physics#2); plus a
  rect carrying BOTH `tec` and `contactResistance` pinning `T_junction`. Ownership entries (delegated
  to `plate::tec_golden_test`); count-guard bumps; `buildInput` extensions.
- **Gate γ**: full web + native batteries; ALL pre-existing goldens byte-untouched (absent `tec` ⇒
  old behavior exactly); energy balance `Q_h = Q_c + I^2 R` and `P_{elec} = Q_h - Q_c` checked by hand on
  the E0 case; a round-trip property (raise current → `Tc` drops then rises past the ΔTmax knee,
  `TEC_NO_COOLING`/`TEC_DELTA_T_EXCEEDED` fire); the `A \cdot C \geq 1` case fires `TEC_THERMAL_RUNAWAY` (not
  `TEC_NOT_CONVERGED`); the direct solve is deterministic on the coupled case; the
  both-`tec`-and-`contactResistance` case pins `T_junction` off `Tc`; native parity; adversarial
  review.

### E7δ — Plate Lab UI (web + native) + preset designs + demos (~8–11 agent-days)

Re-estimated up from ~6–7 against the E6-δ actual (review F3): three feature panels × 2 sides + three
parametric generators × 2 sides + the `PlateDesignPreset` mechanism × 2 sides + persistence is
strictly larger than E6-δ (native parity + one panel, 5–6 days). This is the epic's
highest-variance milestone.

- **δ.0 [F] store + persistence** (scope pinned per review process F4 / contracts#6 — persistence is
  no longer "open"):
  - **TEC** rides `HeatSourceRect` (D-E7-11), so it persists by placement: web `load` key rides raw
    both directions (verify `sanitizePersistedPlate` does not reconstruct `sources` and drop it);
    native needs a full nested `tec` sub-object writer in `loadMapToOjson` (`app_state.cpp:73-89`) +
    an ADL reader in `design_file.cpp` (the `contactResistance` precedent, but a nested struct).
  - **Bath** and **single-phase** follow the `FloodedPoolSpec` runtime-only pattern (`types.ts:447`):
    the runtime specs are re-derived each session from persisted plate UI keys, NOT a persisted
    `bath`/`channels` spec section. The persisted UI keys (bath: family/fluid/pressure-or-bathTemp/
    poured/seal-params; single-phase: `phase`/`inletTemperature`) must be added to the web
    allowlists (`sanitizeChannelsUI` `designFile.ts:254-289` reconstructs a FIXED field set and drops
    unknown keys — new keys are lost unless added; and `sanitizePersistedPlate`) AND the native
    writer/reader (`channelsToOjson` + the plate-UI reader). PLATE_FILE_KEYS (CLAUDE.md Store) adopts
    the new plate-section keys.
  - **Design-file version:** the new persisted keys are additive optionals with defaults, so they stay
    within design **v5** (old files lack them → defaults; no `MIN_DESIGN_VERSION`/`CURRENT_DESIGN_VERSION`
    bump, `designFile.ts:307-311`) unless the schema review at δ.0 decides a bump is warranted — the
    decision is pinned here, not left open.
  - `PlateInputState`/`plateInput.ts` selectors assemble the runtime specs (post-assigned, absence
    real — the `derivePlateInput` discipline); `units.ts` append-only formatters (boil-off L/h, K,
    COP, current A). A design-file round-trip gate for every new UI control (δ Gate).
- **δ.1 [O] web UI** (`src/ui/platelab/`): bath-family cooling-mode selector beside flooded (LN2 pot
  / dry-ice bath, with poured-amount + fluid/pressure or bath-T fields and the boil-off/time-to-dry/
  CHF readouts); single-phase toggle as a channels variant (inlet T + ṁ + fluid); a TEC optional
  stage panel per heat source (datasheet maxima + drive current + Tc/Th/COP readout). Solver
  knowledge stays out of UI (correlations/derivations live in the engine).
- **δ.2 [O] native UI** (`native/apps/cryostudio/ui/platelab/`): byte-verbatim string + field-for-
  field mirror of δ.1.
- **δ.3 [O] preset designs + assets**: `PlateDesignPreset` mechanism (D-E7-16) + `loadPlateDesignPreset`
  store action + native mirror; three parametric generators — LN2 pot + dry-ice pot (each emitting a
  top-seal `PortRegion` so the interior classifies `VOID_INTERNAL`, D-E7-18) and waterblock (internal
  channel + ports, straight through-channel for v1 per Q-E7-3); wire a "Load design preset" affordance
  into the Plate Lab. **Per-preset void-classification invariant asserted before solve (review F10):**
  a δ.3 gate assertion checks each preset's classified void set matches expectation (pots: exactly one
  enclosed interior cavity, outer walls `VOID_OUTSIDE`; waterblock: ported channel `VOID_INTERNAL`) so
  a generator that emits the wrong seal fails loudly rather than silently solving a wrong wetted set.
- **δ.4 [S] demos + docs**: optional cycle+plate pairings surfaced (e.g. a chiller-fed waterblock);
  status doc `docs/design/e7-noncycle-status.md` with command-verified evidence rows.
- **Gate δ**: full web + native batteries; UI strings byte-verbatim web↔native (the mirror rule);
  each preset loads → solves → produces a sane result (LN2 pot boils off through its interior, the
  outer walls carry NO boiling load — the D-E7-18 fix verified end-to-end; waterblock carries sensible
  ΔT; dry-ice bath convects) AND passes the δ.3 void-classification assertion; design-file round-trip
  of every new UI control incl. the nested `tec` (save → load → byte-identical input); no solver
  constant in any UI file (grep gate); native panel renders the web panel's field set; adversarial
  review before the epic closes.

### E7ε — Two-phase immersion baths: dielectrics + water, closed loop, sub-ambient P (~5–7 agent-days)

Added 2026-07-16 (user). Engine work (ε.0–ε.3) may start from the α-closed base. Cross-lane
coupling (rev. post-amendment-review): ε MODIFIES two mirrored α files — `bath/outputs.ts`
(unconditional open-atmosphere emission → the D-E7-24 matrix) and `prepareBathRun` (Nitrogen-only →
multi-fluid) — each subject to the same-commit-native-twin rule (review contracts#8), plus the
append-only seams (warning registry, ownership ledger). **Two single-line merge seams are
reconciled at merge, not authored against this base: the golden count guard
(`goldens.test.ts`) and `currentProvenanceVersions()` (caseRunner.ts) — β/γ/ε/ζ all touch them**
(review contracts#7). **ε.4 (UI/persistence) REQUIRES the δ-bath lane merged first** (it extends
the bath panel + persisted-key set δ.0-bath defines). The ~5–7 agent-day estimate assumes AT MOST
ONE sourced-table fluid; keeping FC-72's full saturation-band table in scope pushes the upper
bound or triggers the D-E7-23 descope (review contracts#9).

- **ε.0 [F] scout + contracts**: the TWO-PART CoolProp audit for Novec649/FC72 (+ Water/Nitrogen
  sanity) — (a) availability AND (b) cross-engine value agreement within bath parity tolerances at
  ≥3 band pressures — in BOTH the WASM package and the vendored native submodule; record versions +
  per-fluid verdict (CoolProp-first vs embedded-table vs descoped) in the status doc (D-E7-23 rev;
  this is the milestone's descope pivot). Contracts: `BathSpec.loop` (D-E7-22), fluid-set widening
  + per-fluid source tag + per-fluid triple-point floor (D-E7-24 rev), codes
  `BATH_CONDENSER_ASSUMED` / `BATH_SUBAMBIENT_PUMPED` / `BATH_PRESSURIZED` / `BATH_LOOP_INVALID` /
  `BATH_LOWPR_COOPER` / `BATH_BELOW_FLUID_FLOOR` / `BATH_NEAR_FLUID_FLOOR` web + native registry,
  pressure-floor validation, NO version bump by default (record it; the sanctioned-bump rule per
  D-E7-24 rev). Absent `loop` ⇒ byte-identical on all pre-ε goldens.
- **ε.1 [F] engine**: loop semantics in `bath/outputs.ts` (timeToDry absent when closed; the
  D-E7-24 rev warning matrix incl. the Cooper-envelope and fluid-floor emissions) and per-fluid
  property plumbing — CoolProp fluids ride `prepareBathRun` parameterized by fluid; table fluids
  ride a `BathSatTable` module (cited; descope rule). **Both files are mirrored α code — every
  edit lands with its same-commit native twin** (review contracts#8). Unit tests: the FULL warning
  matrix (open-atm / open-vac / pressurized / closed / closed+naturalConv refusal / below-floor
  refusal / near-floor caveat / low-pr envelope), water-vac Tsat hand-checked against a published
  steam-table point, dielectric table nodes sanity-banded against 3M product data AND the
  dielectric Cooper h sanity-banded against a published Novec-649/FC-72 pool-boiling datapoint
  (review physics#4).
- **ε.2 [O] native port**: table twins + loop discriminant adapters + `plate_cli_json` blocks +
  byte-pinned messages; determinism guard.
- **ε.3 [S] goldens**: `plate-bath-novec-closed` (Novec 649, closed @ 101.325 kPa — exercises the
  closed decoration + a dielectric fluid) and `plate-bath-water-vac` (Water, open @ 5 kPa —
  exercises BATH_SUBAMBIENT_PUMPED + Tsat ≈ 306 K); `plate-bath-fc72` IFF its table survives
  sourcing (descope rule — record either way). Same `plate-bath` kind → already-delegated
  `plate::bath_golden_test`; count-guard bump; `bath_golden_test` buildInput/result-check
  extension for `loop` + the new fluids.
- **ε.4 [O] UI/persistence extension (AFTER δ-bath merges)**: `loop` is the ONLY new persisted key
  (added to the δ.0-bath allowlists + native writer/reader); `fluid` is ALREADY persisted by
  δ.0-bath as a free string — the ε.4 fluid work is widening the PICKER's offered values + the
  pressure input bounds, NOT a new key or a value allowlist (which would drop δ-bath's persisted
  Nitrogen/IPA — review contracts#6); vapor-generation/condenser-duty readout relabeling for
  closed loops (condenser duty derived ≡ poolDuty in the UI, not the engine); byte-verbatim native
  mirror.
- **Gate ε**: full web + native batteries; ALL pre-ε goldens byte-frozen (modulo only a
  D-E7-24-rev sanctioned version-bumped regeneration, if one occurred — documented, never
  `--force`); the two LN2 goldens' authored `pressure` asserted ∈ [95, 110] kPa (review
  contracts#4 — a band-constant change that would flip their warning is caught here);
  non-tautological checks: water-vac Tsat vs the published value (independent of the engine),
  table/CoolProp hfg at the case pressure vs the cited source datum (`\dot{m}_{vap} \cdot h_{fg} \equiv Q` is
  definitional and is NOT the gate); the warning matrix asserted case-by-case incl.
  `BATH_LOWPR_COOPER` on the water-vac golden; native parity; adversarial review (Opus, max
  effort).

### E7ζ — Supercritical channels: sCO2 + Jackson (EXPERIMENTAL) (~4–5 agent-days)

Added 2026-07-16 (user). **REQUIRES the β lane merged** (rides the β march, LiquidPropTable
pattern, and sp golden-test scaffolding).

- **ζ.0 [F] scout + contracts**: verify the E1 march's acceleration-ΔP form for reuse and pin the
  CO2-specific deterioration criterion + citation (D-E7-27/28 rev — SBO or a fitted q″=m·G^n, NOT
  the linearized water form); **the phase-dispatch checklist (review contracts#2, the α.0/F5
  discipline): enumerate EVERY web + native `phase` branch that must learn `'supercritical'`
  against β's AS-MERGED seam (β's dispatch is [F]-decided in flight — this checklist is authored
  at ζ.0 execution time, post-β-merge, never against the α base), add/extend a web
  `assertNever(phase)`, and confirm the native dispatch is an exhaustive switch, not a defaulting
  if/else** (a miss silently routes supercritical into the E1 boiling march); contracts:
  `phase: 'supercritical'`, `SupercriticalPropTable` type + the deterministic accuracy-based
  refinement rule (D-E7-26 rev), codes `SC_EXPERIMENTAL` / `SC_SUBCRITICAL_PRESSURE` /
  `SC_DETERIORATION_RISK` / `SC_PSEUDOCRITICAL_CROSSED` / `SC_PROPS_RANGE` / `SC_LOW_RE` web +
  native registry, `E7_SC_ENGINE_VERSION` provenance (present-IFF-solve-produced-result, D-E7-29
  rev) + `currentProvenanceVersions()` entry + goldens:gen wiring. Absent ⇒ byte-identical (incl.
  the β sp golden and both E1 goldens).
- **ζ.1 [F] engine**: Jackson closure (three-branch n, c̄p from the h-state, ρ_w at the wall
  iterate), the march branch with the acceleration ΔP term, pseudo-critical crossing detection,
  the warning set. Unit tests: Jackson Nu against a published sCO2 datapoint (cited), the n-branch
  selection table, table-refinement determinism (same input ⇒ identical nodes), crossing
  detection, the Re < 4000 fallback.
- **ζ.2 [O] props prep + native port**: `prepareSupercriticalRun` (CoolProp CO2 at P > Pcrit,
  dense table per D-E7-26); 1:1 native port; determinism guard; byte-pinned messages.
- **ζ.3 [S] golden**: `plate-sc-sco2` (8 MPa, T_in 305 K crossing Tpc ≈ 307.8 K, waterblock-style
  channel mesh — exercises the cp spike, Jackson, and SC_PSEUDOCRITICAL_CROSSED) + a
  deterioration-risk unit fixture asserting SC_DETERIORATION_RISK; ownership `plate-sc` →
  `plate::supercritical_golden_test` (registered + golden.cpp lists); count-guard bump.
- **Gate ζ (rev. 2026-07-16 — review physics#2)**: full web + native batteries; ALL pre-ζ goldens
  byte-frozen; **closure-SENSITIVE independent check: the engine's local Jackson Nu at ≥2 stations
  (one straddling Tpc) matches a hand-evaluation whose ρ_w, ρ_b, cp_b, c̄p come DIRECTLY from
  CoolProp (not the engine's table) plus the n-branch rule — validating the closure arithmetic AND
  the table lookups** (the exit mixed enthalpy is fixed by global energy conservation regardless
  of the Nu closure, so an exit-state reference integration would validate only bookkeeping — the
  sCO2 analogue of β's independent-NTU requirement); Tpc(8 MPa) cross-checked against CoolProp
  directly; the D-E7-26 rev cp-capture assertion (≥90% of the CoolProp cp max); SC_EXPERIMENTAL
  asserted present on every result a supercritical solve produced (and ABSENT on the
  SC_SUBCRITICAL_PRESSURE refusal); native parity; adversarial review (Opus, max effort).

## Historical E7 scope boundary

> **Superseded in part by E9.** E9 later shipped dynamic flooded-pool inventory / boil-off and an
> EXPERIMENTAL transition/film-boiling regime. That work does not extend to E7 bath-pot dynamics;
> the remaining bullets record E7's adoption boundary and possible future model work.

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
- **(ε) Condenser modeling** — the closed loop assumes an ideal condenser: condensate returns
  saturated at pool pressure, condenser duty ≡ pool duty. Condenser sizing/limits (fouling, vapor
  space, approach ΔT) are their own component, not v1.
- **(ε) Pump / vacuum-system dynamics** — sub-ambient pressure is a quasi-static boundary
  condition (`BATH_SUBAMBIENT_PUMPED` says so); pump capacity curves and pressure transients are
  not modeled.
- **(ε) Tank-scale immersion geometry** — whole-board immersion tanks; the pot/cavity framing
  stands in for v1 (the Q-E7-6 plate-in-tub family).
- **(ε) Boiling-incipience hysteresis of highly-wetting dielectrics** — documented
  `correlation30`-class fidelity limitation of the Cooper closure (D-E7-23); no incipience model.
- **(ζ) Deterioration-regime heat-transfer modeling** — `SC_DETERIORATION_RISK` WARNS at the
  cited q″/G onset; no deteriorated-Nu correction, no buoyancy/mixed-convection terms.
- **(ζ) Supercritical fluids beyond CO2** — R744 is the one with validation data; sH2O/others are
  not v1.

## Open questions for sign-off

These are genuine user-facing scope choices the plan does NOT silently decide:

- **Q-E7-1 — RESOLVED (a), 2026-07-16 (user, ε scope decision).** Sub-atmospheric pressure is
  allowed; the open-atmosphere caveat is replaced below the ambient band by
  `BATH_SUBAMBIENT_PUMPED` per the D-E7-24 warning matrix (pumped pot honesty via warning; pump
  capacity not modeled). Original question kept for the record:
  ~~Sub-atmospheric LN2 (pumped pot).~~ The LN2 pot defaults to 101325 Pa but allows a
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
- **Q-E7-5 (rev. 2026-07-15 post-review — narrowed) Bath/single-phase UI persistence granularity.**
  Persistence *scope* is now decided, not open (review process F4): TEC persists via `HeatSourceRect`
  by placement, and bath/single-phase follow the `FloodedPoolSpec` runtime-only pattern (the store
  re-derives the spec from persisted plate UI keys) — see D-E7-11 and δ.0, which enumerate exactly
  what each needs on the web allowlist + native writer/reader and pin the design stays at v5. The only
  residual user-facing choice: should a chosen bath fluid / bath-T / poured amount be saved *per
  design* (round-trips with a preset) or treated as a per-session runtime setting? δ.0 assumes
  per-design (persisted UI keys); confirm that is what users want.
- **Q-E7-6 (new, 2026-07-15 post-review) Dry-ice geometry — pot vs plate-in-tub.** v1 ships both LN2
  and dry-ice as *pots* (liquid inside a vessel, interior-only wetting — D-E7-18), consistent with the
  LN2 machinery. A real dry-ice/IPA workflow sometimes fully *submerges* a plate in an open tub (all
  exterior faces wetted — the original E4-immersion geometry, which `allExceptBase` handles
  correctly). This is a user-visible geometry choice the pot fix deliberately does NOT silently
  decide. Ship pot-only for v1, or also offer a submerged-plate ("tub") bath variant (which would opt
  into all-exterior wetting and skip the interior-void seal)?

## Risks (mitigations of record)

| Risk | Mitigation |
|---|---|
| **Pot wets its exterior walls (the BLOCKER)** — `allExceptBase` + z-only `classifySubmerged` inflate submerged area ~2× and under-predict die-T/CHF | D-E7-18: bath wets the ENCLOSED interior void (`VOID_INTERNAL` via a top-seal `PortRegion`) `internalChannels`-style; fill volume cavity-restricted (D-E7-3); `BATH_NO_INTERIOR_VOID` refuses rather than falling back to immersion; Gate α asserts submerged AREA against an interior-only hand computation |
| **A bath/sp/tec version stamp perturbs the 15 goldens (the golden BLOCKER)** — the global `engine` block is stamped into every fixture | D-E7-15: E7 versions stamp `result.provenance.engineVersion` ONLY (present-IFF-path-active), `engine`/`EngineBlock`/`currentEngineBlock()` frozen at `{cycle,e1}`; goldens:gen `--write`/`--check` learn the provenance field (scheduled α.0/β.0/γ.0) so a bump can regenerate without `--force` |
| Refactoring the flooded solver to share the outer loop drifts the two byte-frozen flooded goldens | D-E7-2: the bath outer loop is a controlled DUPLICATE (new file pair), flooded files untouched (read-only + additive-only guard); Gate α byte-freezes `plate-flooded-*` explicitly |
| A new `wettedMode` value silently takes the wrong path | the exhaustive switch (`simulate.cpp:225`) fails to compile on an unhandled enum — but it guards only ONE of ~6 native predicate sites and ZERO web sites (review F5); α.0 carries a 12-site `FloodedPool`-predicate checklist + a web `assertNever`; `Bath` → `InternalChannels` |
| Sat-liquid props used for cold single-phase water → wrong Re/Pr/h | D-E7-9: dedicated T-keyed `LiquidPropTable` (CoolProp Water at local T); sat-liquid side explicitly rejected + rationale recorded |
| Natural-convection characteristic length wrong (unphysical at voxel `dx`; dimensionally wrong if one height is shared across orientations) | D-E7-6: typed per-orientation plate-scale `L_c` (submerged height for vertical, `A/P` for horizontal — NOT per-face `dx`, NOT one shared height); properties at film-T; orientation from the new `BoundaryFaces.dir` array (D-E7-19); badged `correlation30`; α abort criterion if it can't be bounded to class |
| TEC coupled solve diverges (positive-feedback affine map) but is reported as non-convergence | D-E7-20: DIRECT affine solve (not damped-Picard) with a `1 - A \cdot C \leq 0` physical `TEC_THERMAL_RUNAWAY` guard; Gate γ includes an `A \cdot C \geq 1` runaway case |
| TEC × `contactResistance` adds the contact rise above the wrong (hot-side) node | D-E7-13: the E5 `contactSources` decoration is made TEC-aware (anchors `T_junction` on `Tc` + `Q_die`); Gate γ pins a both-`tec`-and-`contactResistance` case |
| A required derived scalar (COP/timeToDry/chfRatio) goes non-finite on a valid input and `canonicalize` throws | D-E7-21: all three optional + post-assigned only when `Number.isFinite` (omit-when-undefined), never a sentinel |
| An over-driven TEC reported as cooling when it heats the die | `TEC_NO_COOLING` (`Q_c \leq 0`) + `TEC_DELTA_T_EXCEEDED` warnings (D-E7-14); Gate γ round-trip forces the ΔTmax knee |
| Boil-off/time-to-dry read as a real burn-time countdown | quasi-static snapshot badged (`AccuracyClass` + doc caveat), with the CORRECTED near-exact justification (D-E7-7 — level-independent ṁ under the adiabatic model); `BATH_OPEN_ATMOSPHERE` pinned; out-of-scope transient stated |
| IPA property numbers treated as authoritative / wrong reference temperature | mandatory `provenance` per value over the film-T band (D-E7-5, NIST/Yaws/DIPPR); `BATH_SLURRY_UNCERTAINTY` + `BATH_IPA_PROPS_RANGE` (fires on FILM-T); no fabricated numbers; α abort criterion if provenance can't be sourced |
| A new opt-in field perturbs an existing golden | absent ⇒ byte-identical is gated on every milestone (all 15 goldens byte-untouched); optional fields post-assigned (presence rule, verified fact #7); new enum value/`phase` default never selected by existing cases |
| Native parity debt accumulates (E6's deferred-δ failure mode); same-commit twin undefined for new file pairs | D-E7-17 keeps ENGINE parity PER milestone; the same-commit-twin rule is defined for NEW modules (twin lands same milestone; α.2 serialized before α.3); shared UI batched to δ with the no-edit-to-mirrored-files control |
| A delegated golden ships parity-green with no native check (forgotten/misnamed ctest owner) | D-E7-17: cryoparity does NOT verify the owner exists (corrected fact #9) — add a gate asserting every `delegated` `nativeGate` resolves to a registered ctest; use namespaced owner names (`plate::bath_golden_test`, …) |
| Two presets built on opposite void contracts silently mix up (sealed waterblock vs sealed pot) | D-E7-16/δ.3: per-preset void-classification invariant asserted before solve (pots: one interior cavity; waterblock: ported channel) |
| The waterblock generator can't produce a watertight enclosed channel with ports | δ.3 flags it as the highest-effort asset; Q-E7-3 lets the user pick straight-channel (simplest valid geometry) for v1; voxelizer needs only a boundary-sealed cavity + `PortRegion`s |

## Review disposition (2026-07-15 pre-α-gate adversarial review — all 36 findings)

Three lenses (physics 12, contracts 12, process 12). Every anchor below was re-opened and verified
against the tree before the fix was encoded. FOLDED = fixed in the doc (with location); REJECTED =
declined (with reason); DEFERRED = moved to a milestone/open-question. The two BLOCKERs and the
duplicate findings across lenses are cross-referenced (P1≡F1, P6≡F7, P11≈F2, C6≡F4).

### Physics lens

- **P1 BLOCKER pot-exterior wetting — FOLDED.** Verified `voxelize.ts:442-446` / `classifyVoids:327-365`
  / `robin.ts:63-79`: an open-top pot's interior is `VOID_OUTSIDE`, so `allExceptBase` over-wets the
  outer walls. Fixed in D-E7-1 (rev), new D-E7-18 (interior `VOID_INTERNAL` wetting via top-seal +
  `BATH_NO_INTERIOR_VOID`), corrected verified facts #1/#2/#8, cavity-restricted fill in D-E7-3 (rev),
  and Gate α's independent submerged-area assertion. (≡ process F1.)
- **P2 MAJOR TEC positive-feedback map — FOLDED.** Verified the affine composition; damping can't
  stabilize `A \cdot C > 1`. D-E7-13 (rev) + new D-E7-20 (direct solve + `TEC_THERMAL_RUNAWAY`), corrected
  fact #6, Gate γ runaway case.
- **P3 MAJOR horizontal `L_c` = A/P — FOLDED.** D-E7-6 (rev): typed per-orientation `L_c` (height for
  vertical, `A/P` for horizontal).
- **P4 MAJOR IPA film-temperature + table range — FOLDED.** D-E7-5 (rev): properties at
  `T_f = (T_w+T_bath)/2`, table `[~184 K, ~300 K]`, NIST/Yaws/DIPPR sources, `BATH_IPA_PROPS_RANGE`
  fires on film-T. D-E7-6 Ra at film-T.
- **P5 MAJOR time-to-dry caveat direction — FOLDED.** D-E7-7 (rev): under the adiabatic model
  `\dot{m}_{boil} = Q_{die}/h_{fg}` is level-independent, so `t_dry` is near-EXACT, not a lower bound; volume→mass
  conversion stated.
- **P6 MAJOR Gate-α tautology — FOLDED.** Gate α now checks energy closure `poolDuty \approx \Sigma(\text{die load})` +
  an independent area/superheat assertion (not the circular `\dot{m} \cdot h_{fg} \equiv Q_{liq}`). (≡ process F7.)
- **P7 NOTE LN2 nucleate out of validity — FOLDED.** D-E7-7 + Gate α: the `plate-bath-ln2-pot` golden
  is authored at a nucleate-valid ΔT ≲ 10 K; a separate `plate-bath-ln2-overdriven` case only asserts
  `BATH_FILM_BOILING_RISK` + `BATH_CHF_MARGIN` fire (consistent with the frozen nucleate-only scope).
- **P8 MINOR single-phase entrance-region + T-update — FOLDED in part / REJECTED in part.** FOLDED:
  D-E7-8 (rev) pins local `T = T(h_local)` from the `LiquidPropTable` (removes the `h_out` vs `dT`
  ambiguity). REJECTED: adding a Hausen/entrance-length Nu — the user-frozen scope pins the waterblock
  closure to the shipped `singlePhaseNu`; entrance-region under-prediction is recorded as a named
  fidelity limitation instead of changing the correlation.
- **P9 MINOR `LEDINEGG_RISK` inapplicable — FOLDED.** D-E7-10 (rev) / β.1: dropped from the
  single-phase path (Ledinegg needs non-monotone two-phase ΔP(ṁ)); `FLOW_MALDISTRIBUTION` + split
  codes kept.
- **P10 MINOR boil-off cites the intermediate duty — FOLDED.** D-E7-7 (rev): anchor to the polished
  `QFinal`/`poolDuty` (`flooded/index.ts:404-421`), and the bath outcome exposes its own `poolDuty`.
- **P11 MINOR orientation undefined at `wettedVoid=-1` — FOLDED.** New D-E7-19: `BoundaryFaces.dir`
  per-face normal array (web+native). (≈ process F2.)
- **P12 NOTE dry-ice geometry contradiction — FOLDED + DEFERRED.** FOLDED: What-E7-is §2 + D-E7-16
  pick the pot framing. DEFERRED: the plate-in-tub immersion variant → Q-E7-6. (≈ process F10.)

### Contracts lens

- **C1 BLOCKER golden `engine` block perturbs 15 fixtures — FOLDED.** Verified `caseRunner.ts:51-54,
  154-156, 292` (global block) + `goldens.ts:62` (canonicalize throws). D-E7-15 (rev): E7 versions in
  `result.provenance.engineVersion` only; `engine`/`EngineBlock`/`currentEngineBlock()` frozen.
- **C2 MAJOR goldens:gen refuse-gate reads only cycle/e1 — FOLDED.** Verified
  `generate-goldens.mjs:412-413, 432-436`. D-E7-15 (rev) schedules teaching the `--write`/`--check`/
  vitest classifiers the provenance field as an explicit α.0/β.0/γ.0 work item.
- **C3 MAJOR non-finite COP/timeToDry/chfRatio — FOLDED.** New D-E7-21 + D-E7-7/D-E7-14: optional +
  finite-post-assigned (omit-when-undefined); `COP` omitted when `P_elec ≤ 0`.
- **C4 MAJOR cryoparity doesn't verify delegated owner — FOLDED.** Verified `main.cpp:619-627` +
  ownership naming `native-ownership.json:7-77`. D-E7-17 (rev) + corrected fact #9: add a gate that
  every delegated `nativeGate` resolves to a registered ctest; namespaced owner names.
- **C5 MAJOR TEC × `contactResistance` junctionTemp — FOLDED.** Verified `index.ts:219`
  (`TbaseSrc`+`rect.power`). D-E7-13 (rev) + γ.1/Gate γ: TEC-aware `contactSources` anchored on
  `Tc`+`Q_die`; both-fields golden.
- **C6 MAJOR design-file persistence contradiction — FOLDED.** Verified `app_state.cpp:73-89`,
  `designFile.ts:254-311`, `types.ts:447`. D-E7-11 (rev) + δ.0 (rev) + Q-E7-5 (rev). (≡ process F4.)
- **C7 MINOR TEC provenance for E0/flooded base — FOLDED.** Verified `index.ts:515`, `types.ts:600`.
  D-E7-15 (rev): TEC creates a provenance block present-IFF-tec, or `tecEngineVersion` alongside E1.
- **C8 MINOR BathResult present-rule too strong — FOLDED.** D-E7-7 (rev) + fact #7: "present IFF a
  bath solve produced a result" (post-assigned; early-error paths return a bare grid).
- **C9 MINOR `poured` exactly-one unexpressible — FOLDED.** New D-E7-3a: discriminated union +
  precedence/`BATH_POURED_AMBIGUOUS` fallback.
- **C10 MINOR `inletEnthalpy` required — FOLDED.** Verified `types.ts:632`. D-E7-8 (rev)/β.0:
  `inletEnthalpy` stays required, single-phase authors `0`; not loosened.
- **C11 NOTE "pinned serialization order" misnomer — FOLDED.** Verified `goldens.ts:88` (sorts keys).
  D-E7-7/D-E7-14 reworded to "declared field order (mirror/readability only)"; byte-order reserved for
  the input `HeatSourceRect.tec` path.
- **C12 NOTE flooded-freeze leaks through shared mirrored files — FOLDED.** D-E7-2 (rev) shared-file
  containment: `flooded/*.ts` + `correlations.ts` additive-only grep/CI guard; all bath logic in
  `bath/`; `flooded/robin.ts` never edited.

### Process lens

- **F1 BLOCKER pot-exterior wetting — FOLDED.** Same resolution as P1 (D-E7-18); adds the "logical
  top-seal, not a physical lid" framing and the enclosed-cavity route.
- **F2 MAJOR `BoundaryFaces` needs a face-normal; "no voxelizer change" false — FOLDED.** Verified
  `voxelize.ts:412-440, 449` + `couple.ts:217-224`. New D-E7-19.
- **F3 MAJOR δ under-scoped + epic total below E6 — FOLDED.** δ re-estimated to ~8–11 days; epic total
  ~27–34 (now above E6's 25–30). The reviewer's descope-to-one-generator option was considered and not
  taken (each preset demos one shipped feature); generators simplified instead (Q-E7-3 straight
  channel).
- **F4 MAJOR Q-E7-5 vs D-E7-11/δ.0 persistence — FOLDED.** Same as C6.
- **F5 MAJOR exhaustive-switch guards one native / zero web sites — FOLDED.** Verified
  `simulate.cpp:195,225,247,252,261,322` + `index.ts:250,288,298,303,310,396`. D-E7-1/D-E7-17 (rev) +
  α.0 12-site checklist + web `assertNever`; risk row corrected.
- **F6 MAJOR same-commit twin undefined for new file pairs — FOLDED.** D-E7-17 (rev): twin lands same
  milestone; α.2 serialized before α.3 (parallel-lane structure withdrawn).
- **F7 MINOR Gate α/β identity checks — FOLDED.** Gate α energy-closure/area; Gate β analytic NTU
  exit-T (not the telescoping march sum). (≡ P6.)
- **F8 MINOR native golden field-by-field result checks + table parsers — FOLDED.** Verified
  `system_test.cpp:134-178`. D-E7-17 (rev) + α.4/β.3/γ.2: result-check blocks + embedded IPA/
  `LiquidPropTable` parsers scheduled.
- **F9 MINOR linearity holds only on E0; composed loop unspecified — FOLDED.** D-E7-13 (rev)/D-E7-20:
  TEC update folds into the base-mode outer iterate (one loop); γ estimate flagged dependent.
- **F10 MINOR δ.3 opposite void contracts — FOLDED.** D-E7-16 (rev)/δ.3: per-preset void-classification
  invariant asserted before solve.
- **F11 NOTE `TecStageSpec.qMax` collected-but-unused — FOLDED.** D-E7-12 (rev): `qMax` drives a
  `TEC_DATASHEET_INCONSISTENT` cross-check (kept, not dropped).
- **F12 NOTE no abort/rollback criteria — FOLDED.** Per-milestone abort/descope criteria added (α:
  fixed-`h` dry-ice fallback / LN2-only if IPA provenance fails); milestones intro references them.

**Tally:** FOLDED 36 (P8 folded in part); REJECTED 1 (P8 entrance-length/Hausen Nu — frozen scope
pins `singlePhaseNu`); DEFERRED-to-open-question 1 (P12/F10 plate-in-tub variant → Q-E7-6). No BLOCKER
or MAJOR rejected.

### ε/ζ amendment review (2026-07-16, two Opus max-effort lenses — 16 findings)

All 16 FOLDED, 0 rejected. Physics: #1 water-vac Cooper envelope → `BATH_LOWPR_COOPER` +
`COOPER_PR_FLOOR` (D-E7-24 rev, Gate ε); #2 Gate ζ closure-insensitive → local-Nu-vs-CoolProp
hand-check (Gate ζ rev); #3 refinement rule → accuracy-based + cp-capture assertion (D-E7-26 rev);
#4 Cooper molar-mass extrapolation → named caveat + boiling-h sanity band (D-E7-23 rev, ε.1);
#5 deterioration criterion mislabeled → CO2-specific cited form pinned at ζ.0 (D-E7-28 rev);
#6 triple-point floors → per-fluid registry floors + BELOW/NEAR codes (D-E7-24 rev); #7 FC-72
mixture provenance (D-E7-23 rev). Contracts: #1 shared-version coupling → sanctioned-bump rule
(D-E7-24 rev versioning); #2 third `phase` value → ζ.0 dispatch checklist post-β-merge; #3
value-agreement audit (D-E7-23 rev, ε.0); #4 LN2-freeze band dependency → Gate-ε pressure-band
assertion; #5 provenance IFF-solve-produced-result (D-E7-29 rev); #6 ε.4 `loop`-only persisted key;
#7 count-guard/`currentProvenanceVersions()` merge seams named (ε preamble, ζ.0); #8 mirrored-file
modifications named (ε preamble, ε.1); #9 estimate caveat (ε preamble).
