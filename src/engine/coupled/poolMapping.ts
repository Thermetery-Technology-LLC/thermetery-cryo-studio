import type {
  FloodedJetSpec,
  FloodedPoolSpec,
  LoopResult,
  PlateSimInput,
  PlateSimResult,
  SatTable,
  SimWarning,
  StatePoint,
} from '../types';
import type { ForwardPlateDiagnostics } from '../plate/burnout';
import { makeSatInterp } from '../plate/channels/satTable';
import { formatG } from '../format';

/**
 * Map a solved cold loop to the flooded-pool input used by coupled execution.
 *
 * This is deliberately dependency-light: no solver and no properties backend. That keeps the
 * optional-field contract directly testable without constructing a CoolProp-backed engine. (E12γ
 * added ONE import beyond that: `makeSatInterp`, the pure Fritsch–Carlson interpolator over an
 * ALREADY-BUILT SatTable — no CoolProp call, no table construction, and nothing this module can
 * fail on. `buildSatTable`, the part that does need properties, stays where it was.)
 */
export function floodedFromLoop(loop: LoopResult, commandedChargeKg: number | undefined): FloodedPoolSpec {
  const flooded: FloodedPoolSpec = { refrigerant: loop.refrigerant, pressure: loop.Pe };
  if (commandedChargeKg !== undefined && commandedChargeKg > 0 && loop.charge) {
    const externalInventoryKg = loop.charge.items
      .filter((item) => item.segment !== 'evaporator')
      .reduce((sum, item) => sum + item.mass, 0);
    flooded.chargeInverse = {
      commandedKg: commandedChargeKg,
      externalInventoryKg,
      mdotTotal: loop.massFlow,
    };
  }
  return flooded;
}

/**
 * E12γ (R2): the resolution disclosure's warning code. The native registry row
 * (`warnings_registry.cpp`) pins it {Info} and names `coupled/index.ts` as this side's home — it
 * is emitted here, inside that module, and re-exported from `index.ts` so the module's public
 * face carries it exactly as the registry says.
 */
export const JET_FLOW_FROM_CYCLE = 'JET_FLOW_FROM_CYCLE';

/**
 * E12γ (R1): the evaporator-inlet (post-expansion) vapour quality of a solved loop lives on state
 * point `'4'` of loopModel's decorated points. `null` ⇒ the flash could not be classified: see
 * `resolveJetFromCycle` for why that is a REFUSAL to resolve and not an assumption of x = 0.
 */
function evaporatorInletPoint(loop: LoopResult): StatePoint | undefined {
  return loop.statePoints.find((p) => p.id === '4');
}

/**
 * E12γ (R1/R2) THE RESOLUTION. Rewrite a `fromCycle` jet drive into the concrete array-total
 * volumetric flow the solved cold loop implies:
 *
 *     Q = mdot_cycle · (1 − x_in) · circulationRatio / ρf(P_pool)
 *
 * and return the R2 disclosure warning carrying the realized numbers. Returns undefined when there
 * was nothing to resolve OR when resolution is refused — in the refusal case the drive is LEFT AS
 * AUTHORED, which is not a silent failure: the plate engine's 'fromCycleUnresolved' backstop then
 * drops the credit and says so (JET_CHF_DROPPED). That is the whole reason the backstop exists.
 *
 * WHERE THE THREE INPUTS COME FROM, exactly:
 *   mdot  = `LoopResult.massFlow` — the cycle's own solved mass flow (the compressor mass balance).
 *   x_in  = `LoopResult.statePoints['4'].quality` — the EVAPORATOR-INLET quality, i.e. after the
 *           expansion device. NOT the outlet, and not a saturation assumption.
 *   ρf    = the SatTable's saturated-liquid density at the pool pressure, read through the SAME
 *           Fritsch–Carlson interpolator the flooded seam builds its Zuber ceiling from
 *           (`makeSatInterp(...).at(P)`), off the table this run already built and cached at that
 *           pressure. No new property plumbing and no new CoolProp call: resolving the drive must
 *           not be able to disagree with the solve that consumes it.
 *
 * LIQUID-ONLY CREDIT is the recorded modeling choice (R1). Flash gas does not pass through liquid
 * nozzles, so only the (1 − x_in) liquid fraction of the circulated mass is credited as jet flow.
 * It is conservative in the ceiling's direction — a larger x_in buys a SMALLER credit — which is
 * the direction an unvalidated choice should err in.
 *
 * AN ABSENT QUALITY IS A REFUSAL, NOT A ZERO. `quality` is null for three different reasons —
 * subcooled liquid, superheated vapour, or a property failure — and this function cannot tell them
 * apart. Reading it as x = 0 would credit the FULL mass flow as liquid, the largest flow and so the
 * largest ceiling credit, on precisely the case that is least understood. At a real evaporator
 * inlet the flash is always classifiable, so refusing costs nothing in normal operation and is
 * honest when something is wrong.
 *
 * Native twin: `cryo::coupled::resolveJetFromCycle` (coupled.cpp). It takes the spec by reference
 * because its candidate is an lvalue copy; here the caller hands over a spec it has already
 * CLONED off the user's input, so mutating it is the same operation — and cloning is load-bearing
 * on this side, because a shared object rewritten in place would freeze every later probe at the
 * first probe's operating point.
 */
function resolveJetFromCycle(
  jet: FloodedJetSpec,
  poolPressure: number,
  cold: LoopResult | undefined,
  table: SatTable | null,
): SimWarning | undefined {
  if (jet.fromCycle !== true) return undefined; // an authored drive: nothing to resolve
  // E12ε FINDING 8 — EXCLUSIVITY IS CHECKED BEFORE RESOLUTION, NOT AFTER.
  //
  // `fromCycle` alongside an authored `nozzleVelocity` or `volumetricFlow` is TWO SUPPLIED DRIVES:
  // the D-E12-5 spec error, which every design-file reader rejects outright and which the plate
  // engine already classifies as 'specInvalid' (jetChf.ts's resolveDrive refuses `fromCycle`
  // FIRST, and its `fromCycleAlone` test is false in exactly this state). This resolver used to
  // branch on `jet.fromCycle` alone, so on that input it RESOLVED a flow, wrote it over the
  // authored `volumetricFlow`, and cleared the flag — and what reached the seam was an ordinary,
  // perfectly well-formed flow-driven spec that EARNED A CREDIT. A spec error was laundered into a
  // valid spec, and the number the user actually wrote was silently discarded on the way. Measured
  // on the coupled R290 rig, the laundered spec landed a 1.64× jet-informed ceiling and moved the
  // reported allowable power (coupled.test.ts, E12ε F8).
  //
  // LEAVING THE DRIVE AS AUTHORED is the honest refusal, and it is the same shape as every other
  // refusal in this function: the spec goes on to the plate engine unchanged, and the plate engine
  // — the sole authority on whether a spec earns credit — hard-drops it and SAYS SO. Rewriting it
  // here, or dropping one of the two drives to "fix" it, would be this layer inventing a verdict.
  //
  // WHY BEFORE and not after: after resolution the evidence is gone. `fromCycle` has been cleared
  // and `volumetricFlow` holds the resolved number, so the spec is indistinguishable from one the
  // user authored — there is nothing left downstream to detect. The same reason the readers key
  // their XOR on presence rather than positivity (E12ε F6): the check has to happen while the
  // ambiguity is still visible.
  //
  // EVERY CARRY SITE: all three (the coupled-forward site, `forwardAt`, and the solve-for probe)
  // funnel through this function, so one guard here covers all three. That is a code-structure
  // argument, so it is not left as one — the pins run the ambiguous spec through a forward site
  // AND the solve-for probe site, per engine. Native twin: coupled.cpp, same placement.
  if (jet.nozzleVelocity !== undefined || jet.volumetricFlow !== undefined) return undefined;
  // THE LABELED ESCAPE HATCH SUPPRESSES RESOLUTION. When `chfMultiplier` is in force the
  // correlation is never evaluated and the drive is never read (jetChf.ts's precedence rule), so
  // a flow resolved here would determine NOTHING — and disclosing a number that determined nothing
  // is a report the product cannot stand behind. Skipping also makes a STRUCTURALLY VALID
  // `fromCycle` + override behave identically coupled and plate-local: the override wins in both,
  // and neither invents a flow. The plate classifier still rejects drive ambiguity or an invalid
  // from-cycle CR before applying the override; the guards above deliberately preserve ambiguity.
  if (jet.chfMultiplier !== undefined) return undefined;
  // No solved loop (the seed-pool fallback) or no table ⇒ refuse; the backstop reports it.
  if (cold === undefined || table === null) return undefined;
  const inlet = evaporatorInletPoint(cold);
  if (inlet === undefined || inlet.quality === null) return undefined;
  const mdot = cold.massFlow;
  const xIn = inlet.quality;
  const cr = jet.circulationRatio ?? 1.0;
  // The design readers fail fast on this closed range, but this resolver is also reached through
  // the public engine API. Refuse here too: leaving the drive authored routes it to the plate-side
  // hard drop, while resolving would grant an out-of-contract flow. E12δ (#60 AC-3): that drop now
  // names 'circulationRatioOutOfRange' rather than the generic 'fromCycleUnresolved', decided from
  // the spec's own CR — this refusal stays exactly as it was, only its reported cause got
  // specific. The range is named once, as FLOODED_JET_CIRCULATION_RATIO_MIN / _MAX.
  if (
    !Number.isFinite(mdot) ||
    mdot <= 0 ||
    !Number.isFinite(xIn) ||
    xIn < 0 ||
    xIn >= 1 ||
    !Number.isFinite(cr) ||
    cr < 1 ||
    cr > 10
  ) {
    return undefined;
  }
  const rhoF = makeSatInterp(table).at(poolPressure).rhoF;
  if (!Number.isFinite(rhoF) || rhoF <= 0) return undefined;
  const flow = (mdot * (1.0 - xIn) * cr) / rhoF;
  if (!Number.isFinite(flow) || flow <= 0) return undefined;

  // THE REWRITE (R3). What remains is an ORDINARY flow-driven spec — indistinguishable from one the
  // user authored, which is exactly the point: the A-2 predicates, the velocity floor and ceiling,
  // the standoff derate, the cap and the floor all apply UNCHANGED, with no new envelope constant.
  // circulationRatio is CLEARED because it has been consumed: the resolved flow already contains
  // it, and leaving it would put the runtime spec in the state every design-file reader calls
  // malformed (a CR riding a non-from-cycle drive). Its realized value is surfaced by the warning
  // below, which is the designated surface for it (R2 — no result-schema change).
  delete jet.fromCycle;
  delete jet.circulationRatio;
  jet.volumetricFlow = flow;

  // R2: the numbers must be USER-VISIBLE, and the only surface that costs no schema change is a
  // warning. Info severity — nothing went wrong; this is a disclosure of a derived quantity, the
  // COOPER_RANGE/JET_CHF_TRANSFER precedent for "here is what was actually used". Un is quoted
  // because it, not Q, is what the correlation is written in, and it is the number a reader can
  // sanity-check against the fitted 0.125–10.08 m/s band. Plain ASCII and byte-identical to the
  // native factory (coupled.cpp's snprintf) — `formatG` is `%g`, which is why it exists.
  const nozzleArea = 0.25 * Math.PI * jet.nozzleDiameter * jet.nozzleDiameter;
  const un = jet.jets > 0 && nozzleArea > 0 ? flow / (jet.jets * nozzleArea) : Number.NaN;
  return {
    code: JET_FLOW_FROM_CYCLE,
    severity: 'info',
    // x_in carries six decimals, not the two or three a reader needs: it is the one input a reader
    // can CHECK the printed flow against (Q = mdot·(1−x)·CR/ρf), and at coarser precision that
    // arithmetic stops closing.
    message:
      `jet flow from cycle: ${formatG(flow, 6)} m3/s array total (mdot ${formatG(mdot, 6)} kg/s, ` +
      `x_in ${xIn.toFixed(6)}, CR ${cr.toFixed(2)}, rhoF ${formatG(rhoF, 6)} kg/m3) - ` +
      `nozzle velocity ${formatG(un, 4)} m/s.`,
  };
}

/** What a carry site got back: the spec to hand the plate solve, and the R2 disclosure (if the
 *  drive was resolved) to append to THAT SOLVE'S result. */
export interface CarriedJetSpec<T extends FloodedPoolSpec | undefined> {
  flooded: T;
  disclosure: SimWarning | undefined;
}

/**
 * E12 (D-E12-3): re-attach the user's jet block to a cycle-derived pool spec.
 *
 * The jet block is USER configuration, not cycle-derived. `floodedFromLoop` REBUILDS the pool
 * source from the solved cold loop (refrigerant + Pe + charge inverse), so a coupled run would
 * otherwise silently DROP a jet the user asked for — while the plate-local controller kept it.
 * Applied at every point a cycle-derived spec becomes a candidate's spec, so the two controllers
 * see the same feature set and the composition invariant holds on both.
 *
 * Returns the spec to use: `flooded` untouched when there is nothing to carry, so a jet-less
 * coupled run is byte-identical to the pre-E12 path. Native twin: cryo::coupled::carryJetSpec
 * (coupled.cpp), which mutates in place because its candidate spec is an lvalue; here the
 * candidate is built by spread, so returning a new object is the same operation.
 *
 * E12γ (R1): this is ALSO the resolution seam for the from-cycle drive — the same three sites, for
 * the same reason. `cold` is the solved cold loop the candidate's pool was rebuilt from, or
 * undefined when the pool came from the seed cache instead (no solved loop ⇒ nothing to resolve
 * from). The returned `disclosure` is appended by the caller to THAT SOLVE'S result — exactly once
 * per returned result, since every returned result is produced by exactly one of these sites.
 */
export function carryJetSpec(
  flooded: FloodedPoolSpec,
  input: PlateSimInput,
  cold: LoopResult | undefined,
  table: SatTable | null,
): CarriedJetSpec<FloodedPoolSpec>;
export function carryJetSpec(
  flooded: FloodedPoolSpec | undefined,
  input: PlateSimInput,
  cold: LoopResult | undefined,
  table: SatTable | null,
): CarriedJetSpec<FloodedPoolSpec | undefined>;
export function carryJetSpec(
  flooded: FloodedPoolSpec | undefined,
  input: PlateSimInput,
  cold: LoopResult | undefined,
  table: SatTable | null,
): CarriedJetSpec<FloodedPoolSpec | undefined> {
  if (flooded === undefined || input.flooded?.jet === undefined) {
    return { flooded, disclosure: undefined };
  }
  // The CLONE is not a style choice. The candidate spread below shares structure with the user's
  // input, and resolution REWRITES the drive; mutating the shared block would rewrite the input
  // itself, so the second probe would find `fromCycle` already cleared and silently reuse the
  // first probe's flow at its own operating point. Native gets this free from value semantics.
  const jet: FloodedJetSpec = { ...input.flooded.jet };
  const disclosure = resolveJetFromCycle(jet, flooded.pressure, cold, table);
  return { flooded: { ...flooded, jet }, disclosure };
}

/**
 * E12δ (#57's coupled half, V2 item 6) THE DISCLOSURE IS NOT A GRANT.
 *
 * `resolveJetFromCycle` runs BEFORE the plate solve, so all it can honestly report is the drive it
 * OFFERED to the seam. Whether the seam GRANTS the credit is decided afterwards, by eligibility
 * rules the plate engine owns and the coupled layer deliberately knows nothing about: a target
 * rect that overlaps no eligible face ('targetNoOverlap'), a footprint whose canonical +z faces
 * are all above the liquid line (the partially-flooded case), a spec the plate refuses outright.
 * On any of those the ceiling stays plain Zuber everywhere — and JET_FLOW_FROM_CYCLE was still
 * being published verbatim, as a flat statement of a resolved array flow and nozzle velocity, on a
 * run where nothing received them. That is #57's own defect ("diagnostics claim an applied ceiling
 * even though no face receives it") reproduced one layer up, and the owner had already recorded
 * the behavior in the from-cycle artifact as an observation rather than an open item.
 *
 * THE MECHANISM IS THE LANDING'S OWN VERDICT, not a re-derivation. `floodedChf.jetApplied` is the
 * plate engine's HARD-DROP-class flag, stashed on every solved flooded result next to the
 * `chfRatio` the solve-for exit consumes; false means no jet credit was granted and the ratio is
 * against the plain Zuber ceiling. Reading it costs no schema change, no message parsing, and
 * cannot disagree with the seam, because it IS the seam's answer.
 *
 * CONSERVATIVE BY CONSTRUCTION: the confident form is published only when the landing POSITIVELY
 * confirms an applied credit. A run whose diagnostics carry no flooded-CHF stash at all (a solve
 * that never reached the CHF check) therefore gets the annotated form too — which is correct,
 * since nothing was credited there either. The annotation never suppresses the realized numbers: a
 * reader still needs them to see what was offered and why it was refused.
 *
 * Native twin: `jetCreditLanded` / `appendJetFromCycleDisclosure` (coupled.cpp), reading
 * `PlateSimResult::solveForFloodedChf` — the same stash under its native name.
 */
export function jetCreditLanded(diagnostics: ForwardPlateDiagnostics | undefined): boolean {
  return diagnostics?.floodedChf?.jetApplied === true;
}

/** The annotation, byte-identical to the native twin (coupled.cpp) like every other jet message. */
export const JET_FROM_CYCLE_NOT_APPLIED =
  ' NOT APPLIED: the plate landing granted no jet credit, so these are the drive numbers that ' +
  'were offered, not a ceiling this result used - JET_CHF_DROPPED names the reason.';

/**
 * E12ε FINDING 9 — THE NO-CHECK ARM. The sentence above ends by pointing the reader at
 * JET_CHF_DROPPED, which is true of a landing that REFUSED the credit and false of one that never
 * evaluated it. The VAPOR-ONLY solve (no submerged face — an authored level of 0 %, or a
 * from-cycle charge too small to make one) returns before the jet warnings are merged into the
 * outcome (flooded/index.ts, "the vapor-only path runs NO CHF check at all, so it stays silent
 * about the jet too"), so it publishes NO JET_CHF_* code whatsoever. Resolution still happens,
 * because it reads the CYCLE and not the pool, so the disclosure is still published — and it was
 * promising a warning that does not exist on that run, sending a reader hunting for a reason
 * nothing ever stated.
 *
 * THE COPY IS NOT NEW. The plate arm of the results readout (resultsPanelModel.ts
 * jetChfPresentation, and its native twin results_panel_model.cpp) already faced exactly this
 * split and already has the honest clause for it — it keys on the SAME predicate, JET_CHF_DROPPED
 * present or not, and its no-check tooltip says "this solve ran no CHF check at all (no submerged
 * face — an empty or vapor-only pool), so the engine states no jet reason either". That clause is
 * reused verbatim here, transliterated to the plain ASCII every jet ENGINE message is written in
 * (the em dash becomes ' - ', exactly as the confident arm already spells 'used - JET_CHF_DROPPED').
 * Reusing it rather than writing a second wording keeps the two surfaces — the warning list and
 * the readout row — saying the same thing about the same run.
 *
 * WHAT DOES NOT CHANGE: severity stays 'info' in all forms, the realized numbers are never
 * suppressed, and a GRANTED landing still gets the bare sentence with no annotation at all.
 */
export const JET_FROM_CYCLE_NOT_APPLIED_NO_CHECK =
  ' NOT APPLIED: the plate landing granted no jet credit, and this solve ran no CHF check at ' +
  'all (no submerged face - an empty or vapor-only pool), so these are the drive numbers that ' +
  'were offered, not a ceiling this result used, and the engine states no jet reason either.';

/**
 * The from-cycle drive was resolved, but an earlier plate refusal prevented any jet-CHF landing.
 * This arm must not misdiagnose every pre-landing failure as an empty or vapor-only pool.
 */
export const JET_FROM_CYCLE_NOT_APPLIED_EARLY_EXIT =
  ' NOT APPLIED: the plate run ended before a jet-CHF landing was reported, so these are the ' +
  'drive numbers that were offered, not a ceiling this result used; the plate warnings state ' +
  'the earlier failure.';

/**
 * True ⇒ this result carries the plate engine's hard-drop warning, so naming it is honest. The
 * predicate is the WARNING'S PRESENCE, not a re-derivation of the drop: the same thing the plate
 * readout keys on, and so it cannot disagree with what the user is actually looking at.
 */
function jetDropReasonWasStated(result: PlateSimResult): boolean {
  return result.warnings.some((w) => w.code === 'JET_CHF_DROPPED');
}

/** True only for the established vapor-only/no-submerged no-check path. */
function noSubmergedWasStated(result: PlateSimResult): boolean {
  return result.warnings.some((w) => w.code === 'FLOODED_NO_SUBMERGED');
}

/**
 * Append the R2 disclosure to the result it belongs to, in the form the landing earns.
 *
 * Severity stays 'info' in every form: the plate result reports the governing condition through
 * its own warning, while this row only discloses a derived drive that did not land. Keeping the
 * code and severity fixed also keeps the native registry row ({Info}) and the (code, severity)
 * parity multiset untouched — only the human text moves.
 */
export function appendJetFromCycleDisclosure(
  result: PlateSimResult,
  disclosure: SimWarning | undefined,
  diagnostics: ForwardPlateDiagnostics | undefined,
): void {
  if (disclosure === undefined) return;
  if (jetCreditLanded(diagnostics)) {
    result.warnings.push(disclosure);
    return;
  }
  const suffix = jetDropReasonWasStated(result)
    ? JET_FROM_CYCLE_NOT_APPLIED
    : noSubmergedWasStated(result)
      ? JET_FROM_CYCLE_NOT_APPLIED_NO_CHECK
      : JET_FROM_CYCLE_NOT_APPLIED_EARLY_EXIT;
  result.warnings.push({ ...disclosure, message: disclosure.message + suffix });
}
