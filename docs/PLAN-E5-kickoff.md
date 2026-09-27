# Cryo Studio — E5 Kickoff: Contact Resistance — IHS + TIM (α–β–γ)

> **Historical scope note.** Exclusions and deferrals below describe this plan at adoption,
> not the current roadmap. See [Scope status](SCOPE-STATUS.md) for their present disposition.
> **Repealed 2026-08-04.** Cross-engine mirror and parity decisions below — web-first
> physics, 1:1 transliteration into `native/libs/`, byte-verbatim UI twins, twin commits, and
> any requirement that one engine or one machine reproduce another's bytes — were
> permanently REPEALED and survive here only as the record of what was decided at adoption
> time; see `CLAUDE.md` § "Open core / closed native" and `docs/PLAN-v2.md` Amendment
> 2026-08-04.

Status: CLOSED — adopted 2026-07-10; phases α–γ are complete (decisions below remain of record).
Engine-only addition; no dependency on E1–E4 (all closed) beyond building on the existing plate/coldplate
contracts. A fourth milestone briefly drafted here (δ — inverse HVAC system identification)
moved to its own epic before adoption: see `PLAN-E6-kickoff.md`.

**Naming note.** Phase tags use Greek letters — **α, β, γ** (ASCII `alpha`/`beta`/`gamma` in
branch/commit names, e.g. `e5/alpha`) — instead of another Latin letter. A survey of this repo's
docs (2026-07-10) found every Latin letter A–W already claimed by an existing scheme: `D-*`
decisions, `M`/`N` milestones, `P` phases (E4), `C` gate audits, `R` risks, `Q` open questions,
`S` scenarios, `T`/`V`/`W` lane/wave labels. Only X/Y/Z were untouched, and minting yet another
single Latin letter just moves the same collision risk to E6/E7. Greek sidesteps it cleanly (24
fresh symbols) and fits the domain — not to be confused with the **F0–F3** fidelity ladder or the
**E1–E4** execution epics (see `PLAN-v2.md`'s "North Star" naming note, added 2026-07-10 for
exactly this reason).

## What E5 is

Every load the plate solver applies today (`HeatSourceRect.power`, a Neumann flux spread over a
rectangle on the plate's bottom face) is injected as if the die were soldered directly to the
coldplate. Real hardware never is: an integrated heat spreader (IHS — usually nickel-plated
copper) and one or two thermal interface materials (TIM — paste, pad, liquid metal, or solder)
sit between the die and whatever the coldplate actually sees, and each adds real thermal
resistance. That resistance doesn't change how much heat flows (power is the fixed/known
quantity in every validation scenario this tool targets), but it changes what temperature the
actual die reaches for a given coldplate performance — exactly the number a real thermal
validation cares about. The two existing realistic load presets, `buildThreadripper` and
`buildA100` (`src/engine/plate/presets.ts`, native `native/libs/plate/src/presets.cpp`), both model real
parts with a real die→coldplate contact stack — a soldered IHS+TIM stack for Threadripper,
bare-die TIM for the A100 (see correction #6) — so this closes a genuine accuracy gap in the
tool's own flagship scenarios, not a hypothetical one.

## Decisions of record (adopted 2026-07-10)

- **D-E5-1 Decoration-time-only for v1, no solver changes.** Since load power is fixed/Neumann,
  the coldplate's own solved temperature field doesn't depend on anything upstream of it — contact
  resistance only determines what temperature exists *above* the flux boundary. So α/β ship as a
  pure reporting addition: given the already-solved per-source base temperature and the known
  heat flux, compute an implied junction/case temperature. Zero changes to the FDM assembly,
  voxelizer, or Robin-BC machinery. This is the biggest scope-reduction in this plan — flag if you
  want it re-examined. The solve-for-power inverse is γ — a committed milestone, kept cheap by
  the solve's linearity in source powers (verified fact #5).
- **D-E5-2 One R'' number is the contract, not four.** Rather than requiring TIM1 (k, bond-line
  thickness) + IHS (thickness, k) + TIM2 (k, bond-line thickness) as separate inputs, the
  persisted/solver-facing field is a single `contactResistance` (R″, K·mm²/W per source) —
  exactly what TIM vendors and cooler reviewers already publish and compare. A "stack calculator"
  UI widget (β) computes and writes that single number from a materials pick + geometry, as a
  convenience layer, not a new persisted contract.
- **D-E5-3 Small, provenanced materials table — not a general TIM database.** Ship ~6–10 common
  TIM entries (generic paste, high-k paste, liquid metal, phase-change pad, solder-TIM for
  reference) each carrying a `provenance` field (source/datasheet/confidence — same shape as the
  Parts-DB schema, `PLAN-v2.md` §M5). No fabricated numbers; expand later from real bench data.
- **D-E5-4 Per-source, not global.** Each `HeatSourceRect` gets its own optional
  `contactResistance` (a CPU's IO die and CCDs can genuinely carry different TIM; users may want
  to compare products on the same plate). This is the real engineering work in α: it requires a
  NEW per-rectangle base-temperature computation — today only the aggregate `TbaseAvg` exists
  (see verified fact #2).
- **D-E5-5 Delegation tiers**: as D-E3-6/D-E4-6 ([S]/[O]/[F], stuck-report rule, adversarial
  review before every [F] gate).

## Corrections of record / verified facts

1. `HeatSourceRect` (`src/engine/types.ts:412-419`, native `cryo::HeatSourceRect`) is Neumann-only
   — power spread uniformly over the rectangle, no existing temperature/resistance concept.
   `PlateMaterial` (`types.ts:425-428`) is a single material for the WHOLE plate — there is no
   multi-material/zoned-k support anywhere in the FDM path today. This confirms a spatially
   meshed IHS block is real scope (out of scope here, see below), while D-E5-1's decoration-only
   approach needs none of that.
2. `TbaseAvg`/`Rjc` (`types.ts:536,545-548`; computed `src/engine/plate/index.ts:125-137`, native
   `simulate.cpp:97-106`) are GLOBAL, aggregated over ALL heated base cells via a deduped
   `loadedCellPower: Map<cell, power>`. No existing per-`HeatSourceRect` breakdown exists — that's
   the net-new computation D-E5-4 needs. Today's "Rjc" name is honest but incomplete (it measures
   plate-base-to-coolant resistance only); E5 is what finally lets a per-source metric include
   what's *above* the plate too.
3. `hAmbient`/`Tambient` (`types.ts:491-493`) is the closest existing precedent for "a coefficient
   relates a flux to a temperature difference" already living in this exact struct — an R″-like
   field is an idiomatic addition here, not a new architectural pattern.
4. UI touch points: `src/ui/platelab/LoadMapEditor.tsx` — its own file header says the side list
   "edits label + power" today; that's where a per-rectangle R″ field slots in. Native mirror:
   `apps/cryostudio/ui/platelab/loadmap_editor.cpp`.
5. The plate FDM solve is LINEAR in source powers on the uniform-h path: `solveConduction`
   (`src/engine/plate/fdm.ts:87`) assembles an SPD system where Robin faces contribute fixed
   `h \cdot A` / `h \cdot A \cdot T_f` terms and Neumann sources land purely on the RHS — so for fixed coolant
   conditions, superposition holds and `T_j(P)` is affine. Only the coupled-channel path is
   nonlinear (boiling closures evaluate h at the wall temperature, and the per-channel march
   heats the coolant downstream — `src/engine/plate/channels/couple.ts`, `march.ts`), and even
   there each outer Picard iteration is a linear solve at a frozen Robin set. This is what
   makes γ small (see below).
6. (correction of record, 2026-07-16 — Gate-β adversarial review, data MINOR-1) The original
   §"What E5 is" claimed both flagship presets model parts that "ship with a real IHS+TIM
   stack". True for Threadripper (sTRX4/TR4 is a soldered-IHS package); **false for the A100**
   — the real GA100 package (SXM4 and PCIe) is **bare-die**: the cold plate contacts the
   exposed die and HBM stacks directly through TIM, with no lid. The sentence is corrected
   above, and the β preset default for `buildA100` models bare-die TIM contact (a phase-change
   pad; the die/HBM bond-line difference carries the D-E5-4 per-source distinction). A lidded
   variant, should one ever be wanted, is a two-literal addition to the preset's layer lists.

## Milestones

### α — Effective contact resistance, decoration-only (~4–5 agent-days)

- **[F] contracts**: `HeatSourceRect.contactResistance?: number` (K·mm²/W; absent ⇒
  byte-identical to today — the standard fast-path discipline this codebase uses everywhere).
  New per-rectangle base-temperature tracking alongside (not instead of) the existing
  `loadedCellPower` dedup, both sides. New result field on `PlateSimResult`:
  `contactSources?: { label, TbaseAvg, appliedPower, contactResistance, junctionTemp }[]`
  (present iff any source specifies `contactResistance` — the `channels`/`flooded` presence rule).
- **[O] engine + tests**: `junctionTemp = TbaseAvg_{source} + (power/area) \cdot R'' \cdot 1e-6` (R″ in K·mm²/W;
  the `1e-6` is the mm²→m² conversion, same unit-conversion-at-the-boundary discipline as
  `src/ui/units.ts`). Byte-identical regression when `contactResistance` is absent; multi-source
  plate with mixed resistance/no-resistance rectangles.
- **[S] web UI**: `LoadMapEditor.tsx` side-list gets an optional "R″ contact" field per rectangle
  (mm²·K/W, vendor-datasheet units) + a read-only implied junction/case ΔT readout once solved.
- **[O] native port**: `simulate.cpp` mirror; `loadmap_editor.cpp` panel field.
- **Gate α**: web vitest + native ctest parity within NATIVE_GATES; all pre-existing goldens
  byte-untouched (absent `contactResistance` ⇒ old behavior exactly); a new golden case on the
  A100 preset with a plausible R″ pins the new per-source fields.

### β — TIM/IHS materials table + stack calculator (~4–5 agent-days)

- **[F] schema**: small `ContactMaterial[]` table (TIM entries: `{name, kWmK, provenance}`,
  mirroring the Parts-DB provenance shape) + `IhsSpec {thicknessMm, kWmK}` for the analytic slab
  term `R''_{IHS} = thickness/k` (per unit area).
- **[O] stack calculator UI** (both sides): TIM pick + bond-line thickness + optional IHS
  thickness/material → computes and writes the single `contactResistance` field (D-E5-2) — a
  helper, not a new persisted contract.
- **[S] realistic defaults** wired onto `buildThreadripper`/`buildA100` (solder-TIM1 + IHS +
  paste-TIM2 stacks), clearly labeled approximate/public-datasheet-derived — matching the presets
  file's existing "geometry is approximate" disclaimer.
- **Gate β**: every materials-table entry cites a source (D-E5-3); calculator's written R″
  round-trips through α's solve; preset defaults produce plausible junction temperatures against
  known TDPs (sanity, not a validation claim).

### γ — Solve-for-power under a Tj limit (~2–3 agent-days)

The inverse of α on the plate side: specify a max junction temperature and solve for allowable
power (or equivalently, what power keeps Tj under a limit given coolant conditions), feeding
contact resistance back into the solve rather than decorating after it. Cheaper than "real
outer iteration" suggests — see verified fact #5.

- **[F] contract**: the real design question is multi-source semantics — solve for ONE
  designated source's power with the others held fixed, or scale all sources by a common
  factor? Proposal: designated-source, `solveFor?: {label, maxJunctionTemp}` on the sim input
  (scale-all can be emulated by running it per source). Decide before [O] starts.
- **[O] engine**: on the uniform-h path `T_j(P)` is affine (fact #5), so allowable power falls out
  of two forward solves in closed form — no iteration at all. On the coupled-channel path it's
  a scalar 1-D root-find (secant/bisection over power, ~5–10 outer solves) wrapped around the
  existing solve — no new solver architecture either way.
- **[S] web UI + [O] native mirror**: same touch points as α.
- **Gate γ**: round-trip property — solve for allowable power, re-run forward at that power,
  recover Tj = limit within tolerance, on BOTH the linear and coupled-channel paths; goldens
  untouched when `solveFor` is absent.

## Addendum (2026-07-16) — D-E5-6: γ solve-for-power contract (adopted by coordinator during γ execution)

**D-E5-6 Designated-source solve-for-power.** Adopting the γ milestone's [F] proposal as the
decision of record, with the coordinator's mode-scope extension. Recorded before [O] work began.

- **Input contract**: `solveFor?: { label: string; maxJunctionTemp: number }` on `PlateSimInput`
  (web `types.ts` / native `cryo::PlateSimInput`) — designated-source semantics; scale-all is
  emulated by running per source (the plan's rationale). RUNTIME-ONLY, like `bath`/`flooded`
  — never a design-file section; the UI slice ships in a follow-up lane.
- **Label matching**: `solveFor.label` must match EXACTLY ONE `HeatSourceRect.label`. Zero or
  multiple matches — or a non-finite `maxJunctionTemp` (γ-review NOTE-5: the clause is
  tightened to match the code) — ⇒ a registered critical warning `SOLVEFOR_BAD_SOURCE`, NO
  `solveForResult` field, and the solve proceeds as a normal forward solve at the input
  powers. The presence rule is therefore: `solveForResult` exists IFF `solveFor` was present
  AND its label matched exactly one rect AND `maxJunctionTemp` is finite.
- **Contact resistance**: a designated source with absent `contactResistance` solves with
  R″ = 0 — the limit is then effectively a base-temperature limit. Documented, not warned.
- **Junction objective** (both engines, same arithmetic): `T_j(P) = \text{anchor}(P) +
  (P / (w \cdot d)) \cdot R'' \cdot 1e-6` with anchor = the designated rect's mean base temperature over its
  loaded cells (finite T only — the E5/α per-source rule), EXCEPT a rect carrying a usable
  `tec` on a TEC-composed path anchors on the solved cold-side Tc from the label-matched
  `tecStages` entry (the D-E7-13 rule the α decoration already follows via `tecColdByRect`).
- **Mode scope** (coordinator extension beyond the plan text): the PURE E0 uniform-h path —
  statically classified as: wettedMode `internalChannels`/`allExceptBase`, no `channels`, and
  no rect carrying a usable `tec` — uses the AFFINE CLOSED FORM (verified fact #5): probe
  forward solves at `P_0 = 0` and `P_1` = (the authored power when positive, else 100 W), `slope =
  (T_{j1} - T_{j0})/(P_1 - P_0)`, `P^* = (T_{limit} - T_{j0})/slope`, then ONE verification forward solve at
  `P^*` which IS the returned result. A closed-form `P^*` above the 1e6 W cap is CLAMPED to the
  cap with the same lower-bound semantics as the bisection bracket cap
  (`SOLVEFOR_NOT_CONVERGED`, converged false — γ-review NOTE-2 fix: cross-mode consistency,
  never "converged" at a physically absurd power). ALL other paths (E1 coupled channels, E4
  flooded, the E7 bath family, single-phase
  channels, supercritical, TEC-composed E0/bath, and any `channels`-present input regardless of
  its runtime fallback) use ONE generic deterministic scalar root-find over the designated
  source's power wrapped around the existing forward solve.
- **Root-find policy** (fixed, both engines identical, no wall-clock/randomness — grep-guarded
  determinism applies): probe P = 0 first; a FINITE `T_j(0) > T_{limit}` ⇒ allowable power 0 +
  registered warning `SOLVEFOR_LIMIT_UNREACHABLE` (severity warning; converged true — 0 is a
  definite answer). A NON-finite `T_j(0)` does NOT fail the bisection path (amended during [O]
  execution, verified on the bath: a closure-driven mode whose h scales with q″ — the
  nucleate-pool bath — has no Robin anchor at exactly 0 W and legitimately refuses there with
  ISOLATED_SOLID/NO_CONVERGENCE); feasibility at 0 is then UNKNOWN and unreachability is
  instead detected after bisection as "no probe above 0 W was ever feasible" (same warning,
  allowable power 0, converged true; the returned 0 W solve may itself refuse — the
  finite-guarded achievedJunctionTemp is then absent). The AFFINE path still requires a finite
  zero probe (the pure-E0 Robin set always anchors; a non-finite probe there is a genuine
  degeneracy ⇒ `SOLVEFOR_NOT_CONVERGED`). Otherwise bracket upward from hi = (the authored
  power when positive, else 100 W) CLAMPED to the 1e6 W cap (γ-review NOTE-3 fix: the cap
  invariant holds for a > 1 MW authored power and the cap-reached message reports the cap,
  never the authored power), doubling while `T_j(hi) < T_{limit}` up to the hard cap 1e6 W (cap
  reached without a bracket ⇒ `SOLVEFOR_NOT_CONVERGED`, converged false, allowablePower = the
  cap as a lower bound). Then pure interval bisection — lo/hi assignment by `T_j(mid) \leq T_{limit}`,
  termination
  SOLELY on the interval width `(hi - lo) \leq \max(1e-4 \cdot hi, 1e-4 \text{ W})`, hard cap 40 iterations — and
  `P^* = lo` (the FEASIBLE side, so the returned solve satisfies the limit). One final
  verification forward solve at `P^*` is the returned result. A non-finite probe Tj anywhere
  else (designated rect dropped by LOAD_OUTSIDE_PLATE, fully ISOLATED_SOLID-excluded, or a
  failed forward solve at a positive power) ⇒ `SOLVEFOR_NOT_CONVERGED`, converged false, and
  the returned result is the forward solve at the ORIGINAL input powers. Recorded, accepted
  (γ-review NOTE-4): for a q″-driven bath whose limit sits below the coldest SOLVABLE
  junction temperature, the downward walk eventually probes a power below the pool's minimum
  solvable q″ and hits a non-finite probe — the caller sees `SOLVEFOR_NOT_CONVERGED`, not
  `SOLVEFOR_LIMIT_UNREACHABLE` (which requires every probe to be finite-but-infeasible); the
  two outcomes are not distinguishable for the genuinely-no-feasible-power bath case, and the
  coarser NOT_CONVERGED is what ships (bounded, spec-compliant, no garbage). The junction
  objective reads the α decoration's own label-matched `contactSources.junctionTemp` (f64,
  bit-equal to the returned readout, D-E7-13 TEC anchoring included); an R″-absent designated
  source measures its mean base temperature from the PUBLISHED f32 field (≤ 1e-5 K rounding,
  identical in both engines) or the label-matched tecStages Tc.
- **Returned-result semantics**: the returned `PlateSimResult` IS the forward solve at the
  found allowable power (the plan's "feeding contact resistance back into the solve"), with a
  presence-gated `solveForResult` metadata field — `{ label, method: 'affine'|'bisection',
  solves, converged, allowablePower?, achievedJunctionTemp? }` — post-assigned (never in the
  result literal), present IFF `solveFor` was present AND the label matched exactly one rect.
  `allowablePower`/`achievedJunctionTemp` are finite-guarded optionals (the D-E7-21 rule: the
  golden canonicalizer throws on non-finite scalars); both are present on every non-degenerate
  path. `solves` counts total forward solves consumed (probes + bracketing + bisection +
  verification). `solves` is DIAGNOSTIC METADATA (γ-review MINOR-1): its bisection inputs are
  only tolerance-matched cross-engine (the f64 objective carries libm ulps), so a decision
  flip near the crossover can legitimately change the count by ~1 on a numerically-fine case
  — cross-engine equality of `solves` is an empirical per-case property, NOT a structural
  guarantee, and the `plate::system` cross-engine gate holds it to abs ≤ 2 (label/method/
  converged stay exact; the web byte-golden still pins the web count exactly). Warnings from
  the final forward solve (CHF ratio, film-boiling risk, LOWPR, etc.) ride through untouched
  — at the found power they are exactly what the user needs to see; solveFor's own warnings
  are appended AFTER them.
- **Absent ⇒ byte-identical**: `solveFor` absent takes the untouched forward path (the
  standard fast-path discipline); no engine-version bump — no existing numeric path changes.
- **Seam** (post-E7 dispatcher reconciliation): when the plan was written the "existing solve"
  was the three-branch E0/E1/E4 body; post-E7 `runPlateSim` (web `plate/index.ts`) is a single
  dispatcher over bath/flooded/single-phase/supercritical/E1/E0+TEC. The orchestrator therefore
  wraps the WHOLE dispatcher: the existing body becomes the internal forward entry
  (`runPlateSimForward` / native `simulatePlateForward`), and the public `runPlateSim` /
  `simulatePlate` signature is unchanged — absent `solveFor` delegates directly (byte-identical),
  present orchestrates probe/bisection forward solves that differ from the input only in the
  designated rect's `power`. The objective is measured from each probe's RESULT (grid + solid +
  T reconstruct the loaded-cell set via `findLoadedCells`; same mean expression as the α
  decoration, so `achievedJunctionTemp` is bit-equal to the final result's `contactSources`
  entry when the designated rect carries R″).
- **Warnings registered** (`warnings_registry.cpp`): `SOLVEFOR_BAD_SOURCE` (critical),
  `SOLVEFOR_LIMIT_UNREACHABLE` (warning), `SOLVEFOR_NOT_CONVERGED` (warning).
- **Validation**: mandatory round-trip gates (solve for power → forward re-solve at that power
  → Tj within tolerance of the limit) on E0, E1, and one LN2-pot bath case; spot-checks on the
  rest; label-ambiguity warning paths; absent-`solveFor` byte-identity; affine-path exactness
  on E0 (closed form vs bisection cross-check). Two new goldens (`plate-e0-solvefor-a100`,
  `plate-e1-solvefor-synthetic`), both DELEGATED to `plate::system` in `native-ownership.json`
  — cryoparity's inline `run-plate-e0` runner re-solves at authored powers and cannot represent
  an inverse solve, so the e0 solveFor case extends the delegated kind→gate routing
  (`plate-e0` → `plate::system`) instead. If a specific mode proves ill-behaved (non-monotone
  `T_j(P)`, closure divergence), THAT mode is descoped to a registered warning + recorded
  rationale rather than shipping flaky convergence. REGEN CAVEAT (γ-review contract NOTE-1):
  `plate-e1-solvefor-synthetic` intentionally pins a capped/NON-converged channel-outer
  iterate as its warning-ride-through witness (`CHANNEL_OUTER_NOT_CONVERGED` at `P^*`) —
  regenerating it after a channel-closure change is NOT mechanical: re-verify the regenerated
  fixture still witnesses `CHANNEL_OUTER_NOT_CONVERGED` at the new `P^*` (and re-validate the
  warning set + `solves`), or re-author the input to one that does.

## Historical E5 scope boundary

> **Superseded in part by E8.** E8 later shipped the same-material, spreading-resolved meshed-IHS
> path. The microscopic contact behavior and multi-material conduction described below remain
> outside the current solver.

Spatially-resolved, meshed IHS/TIM geometry — asperity/void-level contact modeling,
pressure-dependent bond-line thickness, TIM pump-out over thermal cycling. This would need
multi-material FDM support that doesn't exist anywhere in the plate solver today (verified fact
#1) and is research-grade scope for a tool whose value here is the lumped R″ number TIM vendors
already publish and validate against.

One bounded question IS worth answering without building any of it: at what precision does
spatially-resolved contact modeling start to matter, and how far off is the lumped-R″ + voxel
approach for a representative case? Frame it as a time-boxed [S] spike (an error-bound memo
comparing α's decoration against a reference meshed solution — external tool or hand analysis,
NOT new engine code), scheduled after Gate β so it can use α's shipped numbers. The memo's
answer decides whether this section ever reopens; the implementation stays out of scope
regardless.

## Risks (mitigations of record)

| Risk | Mitigation |
|---|---|
| Per-source base-temp tracking doubles cell-walk cost on large plates | second map is O(loaded cells), same order as the existing dedup map it walks alongside — not O(grid) |
| Users conflate R″ (area-specific, K·mm²/W) with a bare thermal resistance (K/W) | field label + units always "K·mm²/W" in both UIs; stack calculator shows the per-area math explicitly |
| Materials-table numbers get treated as authoritative without real bench validation | `provenance` field mandatory (D-E5-3); no entry ships without a cited source, matching Parts-DB discipline |
| Scope creep into first-principles contact physics | explicitly out of scope (above); the post-β precision spike is a time-boxed memo, not engine work, and gates any reopening |
