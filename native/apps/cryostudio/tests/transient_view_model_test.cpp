// ============================================================================================
// tests/transient_view_model_test.cpp — ctest for the native-only transient UI view-model
// (D-E9-13 "view-model ctests where the pattern exists"): PWL table invariants, preset compile
// parameters, spec clamp + run gate + step estimate, scrubber step→keyframe resolution.
// ============================================================================================
#include "ui/transient/transient_view_model.hpp"

#include <cmath>
#include <iostream>
#include <string>

#include "cryo/app/plate_material.hpp"  // E9 (D-E9-6): the run gate's capability predicate
#include "cryo/app/app_state.hpp"       // E18 2A.7: transientSubmitInput
#include "cryo/plate/cold_plate_generator.hpp"
#include "cryo/plate/stl.hpp"  // meshBounds (E19: the 1.5e9-cell plate)
#include "../../../libs/plate/tests/address_space_limit.hpp"  // E19: refusal before allocation

namespace {
int failures = 0;
void check(bool cond, const std::string& msg) {
  if (!cond) {
    std::cerr << "FAIL: " << msg << '\n';
    ++failures;
  }
}
bool approx(double a, double b, double tol = 1e-9) { return std::fabs(a - b) <= tol; }
}  // namespace

int main() {
  using namespace cryostudio::ui;

  // ---- PWL table invariants ---------------------------------------------------------------
  {
    TransientProfile p;
    p = addProfileBreakpoint(p, 5.0, 100.0);
    p = addProfileBreakpoint(p, 1.0, 200.0);
    p = addProfileBreakpoint(p, 3.0, -50.0);  // negative power clamps to 0
    check(p.size() == 3, "add: three rows");
    check(profileSortedNonNegative(p), "add: sorted + non-negative invariant");
    check(approx(p[0].t, 1.0) && approx(p[1].t, 3.0) && approx(p[2].t, 5.0), "add: sorted by t");
    check(approx(p[1].powerW, 0.0), "add: negative power clamped to 0");

    p = setBreakpointTime(p, 0, 9.0);  // move first to the end → re-sorts
    check(profileSortedNonNegative(p), "setTime: still sorted");
    check(approx(p.back().t, 9.0), "setTime: moved to end");

    p = setBreakpointPower(p, 0, -3.0);  // clamps
    check(approx(p[0].powerW, 0.0), "setPower: clamp negative");

    const std::size_t before = p.size();
    p = removeProfileBreakpoint(p, 1);
    check(p.size() == before - 1, "remove: one fewer row");
    p = removeProfileBreakpoint(p, 99);  // out of range → unchanged
    check(p.size() == before - 1, "remove: out-of-range no-op");

    // Non-finite / duplicate-t handling.
    TransientProfile q = {{2.0, 10.0}, {2.0, 20.0}, {std::nan(""), 5.0}, {1.0, 30.0}};
    q = normalizeProfile(q);
    check(q.size() == 3, "normalize: drops non-finite row");
    check(profileSortedNonNegative(q), "normalize: sorted");
    check(approx(q[0].t, 1.0) && approx(q[1].t, 2.0) && approx(q[2].t, 2.0),
          "normalize: duplicate-t (step jump) preserved + ordered");
    check(approx(q[1].powerW, 10.0) && approx(q[2].powerW, 20.0),
          "normalize: stable order for equal t");
  }

  // ---- preset field mask ------------------------------------------------------------------
  {
    const TransientPresetFieldMask cm = transientPresetFieldMask(TransientPresetKind::Constant);
    check(cm.constantW && !cm.step0W && !cm.tauS, "mask: constant uses only constantW");
    const TransientPresetFieldMask sm = transientPresetFieldMask(TransientPresetKind::Step);
    check(sm.step0W && sm.step1W && sm.stepTimeS && !sm.constantW, "mask: step fields");
    const TransientPresetFieldMask pm = transientPresetFieldMask(TransientPresetKind::Pl1Pl2);
    check(pm.pl1W && pm.pl2W && pm.tauS, "mask: PL1/PL2 fields");
    const TransientPresetFieldMask um = transientPresetFieldMask(TransientPresetKind::PulseTrain);
    check(um.pulseHighW && um.pulseLowW && um.pulsePeriodS && um.pulseDuty, "mask: pulse fields");
    // [QW-2] single pulse uses exactly its two fields.
    const TransientPresetFieldMask gm = transientPresetFieldMask(TransientPresetKind::SinglePulse);
    check(gm.singleW && gm.singleWidthS && !gm.constantW && !gm.pulseDuty && !gm.stepTimeS,
          "mask: single-pulse fields");
    check(std::string(transientPresetLabel(TransientPresetKind::SinglePulse)) == "Single pulse",
          "label: single pulse");
  }

  // ---- preset validation ------------------------------------------------------------------
  {
    TransientPresetParams p;
    p.constantW = -5.0;
    check(!validatePresetParams(TransientPresetKind::Constant, p, 60.0).ok,
          "validate: negative constant power rejected");
    p.constantW = 400.0;
    check(validatePresetParams(TransientPresetKind::Constant, p, 60.0).ok, "validate: constant ok");

    p.stepTimeS = 100.0;  // >= duration
    check(!validatePresetParams(TransientPresetKind::Step, p, 60.0).ok,
          "validate: step time outside (0,dur) rejected");
    p.stepTimeS = 10.0;
    check(validatePresetParams(TransientPresetKind::Step, p, 60.0).ok, "validate: step ok");

    p.pulseDuty = 1.5;  // out of [0,1]
    check(!validatePresetParams(TransientPresetKind::PulseTrain, p, 60.0).ok,
          "validate: duty out of range rejected");
    p.pulseDuty = 0.4;
    p.pulsePeriodS = 0.0;  // non-positive
    check(!validatePresetParams(TransientPresetKind::PulseTrain, p, 60.0).ok,
          "validate: non-positive period rejected");

    // [QW-2] single pulse: width must sit inside (0, duration); negative power rejected.
    TransientPresetParams sp;
    sp.singleW = 800.0;
    sp.singleWidthS = 10.0;
    check(validatePresetParams(TransientPresetKind::SinglePulse, sp, 60.0).ok,
          "validate: single pulse ok");
    sp.singleWidthS = 60.0;  // >= duration
    check(!validatePresetParams(TransientPresetKind::SinglePulse, sp, 60.0).ok,
          "validate: single-pulse width outside (0,dur) rejected");
    sp.singleWidthS = 10.0;
    sp.singleW = -1.0;
    check(!validatePresetParams(TransientPresetKind::SinglePulse, sp, 60.0).ok,
          "validate: negative single-pulse power rejected");
  }

  // ---- preset compile parameters ----------------------------------------------------------
  {
    TransientPresetParams p;
    p.step0W = -10.0;
    p.step1W = 800.0;
    p.stepTimeS = 200.0;  // out of range → clamped interior
    const TransientPresetParams n = normalizePresetParams(TransientPresetKind::Step, p, 60.0);
    check(approx(n.step0W, 0.0), "normalizeParams: negative power → 0");
    check(n.stepTimeS > 0.0 && n.stepTimeS < 60.0, "normalizeParams: step time clamped into (0,dur)");

    // Fallback compile produces a valid, sorted profile with the step's before/after powers.
    const TransientProfile prof = compilePresetProfileFallback(TransientPresetKind::Step, n, 60.0);
    check(profileSortedNonNegative(prof), "compile: step profile sorted + non-negative");
    check(approx(prof.front().powerW, n.step0W), "compile: starts at step0");
    check(approx(prof.back().powerW, n.step1W), "compile: ends at step1");

    // Constant spans [0, dur].
    TransientPresetParams c;
    c.constantW = 400.0;
    const TransientProfile cprof =
        compilePresetProfileFallback(TransientPresetKind::Constant, c, 30.0);
    check(cprof.size() == 2 && approx(cprof.front().t, 0.0) && approx(cprof.back().t, 30.0),
          "compile: constant spans the duration");

    // Pulse train is bounded + sorted.
    TransientPresetParams u;
    u.pulsePeriodS = 5.0;
    u.pulseDuty = 0.5;
    u.pulseHighW = 900.0;
    u.pulseLowW = 100.0;
    const TransientProfile uprof =
        compilePresetProfileFallback(TransientPresetKind::PulseTrain, u, 20.0);
    check(!uprof.empty() && profileSortedNonNegative(uprof), "compile: pulse train sorted");

    // [QW-2] single pulse compiles to W-for-width then 0-to-end (the step-down shape).
    TransientPresetParams sp;
    sp.singleW = 750.0;
    sp.singleWidthS = 12.0;
    const TransientPresetParams sn =
        normalizePresetParams(TransientPresetKind::SinglePulse, sp, 60.0);
    const TransientProfile sprof =
        compilePresetProfileFallback(TransientPresetKind::SinglePulse, sn, 60.0);
    check(profileSortedNonNegative(sprof), "compile: single pulse sorted + non-negative");
    check(sprof.size() == 4 && approx(sprof.front().t, 0.0) &&
              approx(sprof.front().powerW, 750.0),
          "compile: single pulse starts at W");
    check(approx(sprof[1].t, 12.0) && approx(sprof[1].powerW, 750.0) &&
              approx(sprof[2].t, 12.0) && approx(sprof[2].powerW, 0.0),
          "compile: single pulse steps down to 0 at the width");
    check(approx(sprof.back().t, 60.0) && approx(sprof.back().powerW, 0.0),
          "compile: single pulse holds 0 to the end");
    // Out-of-range width normalizes into the interior — never a degenerate all-high profile.
    TransientPresetParams sw;
    sw.singleWidthS = 500.0;
    const TransientPresetParams swn =
        normalizePresetParams(TransientPresetKind::SinglePulse, sw, 60.0);
    check(swn.singleWidthS > 0.0 && swn.singleWidthS < 60.0,
          "normalizeParams: single-pulse width clamped into (0,dur)");
  }

  // ---- spec clamp -------------------------------------------------------------------------
  {
    TransientSpecDraft d;
    d.durationS = -1.0;
    d.dtMaxS = 0.0;
    d.maxSteps = 0;
    d.keyframeStride = -3;
    d.refineCount = 40;
    d.frameBudgetBytes = 1.0;
    d = normalizeSpecDraft(d);
    check(d.durationS > 0.0, "spec: duration clamped positive");
    check(d.dtMaxS > 0.0, "spec: dtMax clamped positive");
    check(d.maxSteps >= 1, "spec: maxSteps >= 1");
    check(d.keyframeStride == 0, "spec: negative stride clamps to 0 (auto — F-5 elide)");
    // NEW-3: an out-of-range refine count is NOT clamped — it must reach the engine and refuse
    // loudly (TRANSIENT_BAD_SPEC), matching CLI lowering of the same design file.
    check(d.refineCount == 40, "spec: out-of-range refine count carried faithfully (NEW-3)");
    check(d.frameBudgetBytes >= 8.0 * 1024.0 * 1024.0, "spec: budget floored");
    d.keyframeStride = 4;
    d = normalizeSpecDraft(d);
    check(d.keyframeStride == 4, "spec: an explicit stride is preserved");
  }

  // ---- F-5 persisted-config ⇄ draft round-trip (review MINOR — no silent spec rewrite) -----
  {
    // A hand/CLI-authored design: refine COUNT 2 (not the UI's default 4), NO stride key
    // (budget-derived), a structural cap override, a junction limit.
    cryo::app::PlateTransientConfig cfg;
    cfg.durationS = 120.0;
    cfg.dtMaxS = 0.25;
    cfg.refineAfterBreakpoint = 2;
    cfg.maxStepCellProduct = 123456789;
    cfg.junctionLimitK = 223.15;
    cfg.keepPeak = false;

    TransientSpecDraft d;
    seedDraftFromConfig(d, cfg);
    check(d.refineAfterBreakpoint && d.refineCount == 2,
          "roundtrip: the persisted refine COUNT seeds the draft (not the constant 4)");
    check(d.keyframeStride == 0, "roundtrip: absent stride seeds AUTO (0), not a pinned 8");
    check(d.maxStepCellProduct.has_value() && *d.maxStepCellProduct == 123456789,
          "roundtrip: maxStepCellProduct carried into the draft");

    const cryo::app::PlateTransientConfig out = transientConfigFromDraft(d);
    check(out.refineAfterBreakpoint.has_value() && *out.refineAfterBreakpoint == 2,
          "roundtrip: Run emits the PERSISTED refine count — never a silent rewrite to 4");
    check(!out.keyframeStride.has_value(),
          "roundtrip: auto stride stays ABSENT (engine derives from the budget)");
    check(out.maxStepCellProduct.has_value() && *out.maxStepCellProduct == 123456789,
          "roundtrip: Run does not DROP the persisted structural cap");
    check(out.junctionLimitK.has_value() && *out.junctionLimitK == 223.15 && !out.keepPeak,
          "roundtrip: junction limit + keepPeak value-exact");
    check(out.durationS == 120.0 && out.dtMaxS == 0.25, "roundtrip: duration/dtMax value-exact");

    // Toggle OFF ⇒ the key is elided; a fresh toggle-ON emits the default count 4.
    TransientSpecDraft d2 = d;
    d2.refineAfterBreakpoint = false;
    check(!transientConfigFromDraft(d2).refineAfterBreakpoint.has_value(),
          "roundtrip: refine toggle off elides the key");
    TransientSpecDraft d3;  // fresh draft, never seeded
    d3.refineAfterBreakpoint = true;
    const cryo::app::PlateTransientConfig out3 = transientConfigFromDraft(d3);
    check(out3.refineAfterBreakpoint.has_value() && *out3.refineAfterBreakpoint == 4,
          "roundtrip: a freshly toggled-on draft emits the default count 4");
    check(!out3.maxStepCellProduct.has_value() && !out3.keyframeStride.has_value(),
          "roundtrip: a fresh draft emits neither stride nor cap (absent ⇔ engine default)");

    // E9/β (D-E9β-1): pool posture round-trip — frozen by default (NO pool block emitted);
    // a dynamic config seeds + re-emits posture and K value-exact; a dynamic block without K
    // seeds the engine default 8; loading a FROZEN config over a dynamic draft clears it
    // (load-authoritative both ways).
    check(!transientConfigFromDraft(d).poolDynamic,
          "pool roundtrip: default draft emits FROZEN (no pool block)");
    cryo::app::PlateTransientConfig cfgDyn = cfg;
    cfgDyn.poolDynamic = true;
    cfgDyn.poolMacroStepK = 5;
    TransientSpecDraft dDyn;
    seedDraftFromConfig(dDyn, cfgDyn);
    check(dDyn.poolDynamic && dDyn.poolMacroStepK == 5,
          "pool roundtrip: dynamic posture + K seed the draft value-exact");
    const cryo::app::PlateTransientConfig outDyn = transientConfigFromDraft(dDyn);
    check(outDyn.poolDynamic && outDyn.poolMacroStepK.has_value() && *outDyn.poolMacroStepK == 5,
          "pool roundtrip: Run re-emits the dynamic posture + K");
    cryo::app::PlateTransientConfig cfgDynNoK = cfg;
    cfgDynNoK.poolDynamic = true;
    TransientSpecDraft dNoK;
    seedDraftFromConfig(dNoK, cfgDynNoK);
    check(dNoK.poolDynamic && dNoK.poolMacroStepK == 8,
          "pool roundtrip: a dynamic block without K seeds the engine default 8");
    seedDraftFromConfig(dNoK, cfg);  // reload a FROZEN config over the dynamic draft
    check(!dNoK.poolDynamic, "pool roundtrip: a frozen config CLEARS the dynamic posture");

    // NEW-3: an INVALID persisted refine count (outside the engine's [0, 32]) survives the
    // seed → emit round-trip unclamped, so Run submits it and the ENGINE refuses loudly —
    // identical outcome to CLI --run-transient on the same file (no UI-vs-CLI divergence).
    cryo::app::PlateTransientConfig cfgBad = cfg;
    cfgBad.refineAfterBreakpoint = 40;
    TransientSpecDraft dBad;
    seedDraftFromConfig(dBad, cfgBad);
    check(dBad.refineAfterBreakpoint && dBad.refineCount == 40,
          "roundtrip: an out-of-range persisted refine count seeds UNCLAMPED (NEW-3)");
    const cryo::app::PlateTransientConfig outBad = transientConfigFromDraft(dBad);
    check(outBad.refineAfterBreakpoint.has_value() && *outBad.refineAfterBreakpoint == 40,
          "roundtrip: Run re-emits the invalid count for the engine to refuse (NEW-3)");

    // E9/γ (D-E9γ-7): the γ flag + design-file-only knobs round-trip FAITHFULLY (the F-5
    // discipline — Run never drops or rewrites them); off by default (no gamma block emitted);
    // load-authoritative both ways.
    check(!transientConfigFromDraft(d).gammaEnabled,
          "gamma roundtrip: default draft emits no gamma block");
    cryo::app::PlateTransientConfig cfgG = cfg;
    cfgG.poolDynamic = true;
    cfgG.gammaEnabled = true;
    cfgG.gammaTauPulldownS = 6.5;
    cfgG.gammaEvapWallJK = 120.0;  // tauCondenser/loopVol/rewet deliberately absent
    TransientSpecDraft dG;
    seedDraftFromConfig(dG, cfgG);
    check(dG.gammaEnabled && dG.gammaTauPulldownS == std::optional<double>(6.5) &&
              dG.gammaEvapWallJK == std::optional<double>(120.0) &&
              !dG.gammaTauCondenserS.has_value() && !dG.gammaLoopVaporVolM3.has_value() &&
              !dG.gammaRewetFraction.has_value(),
          "gamma roundtrip: flag + present knobs seed the draft; absent knobs stay absent");
    const cryo::app::PlateTransientConfig outG = transientConfigFromDraft(dG);
    check(outG.gammaEnabled && outG.gammaTauPulldownS == std::optional<double>(6.5) &&
              outG.gammaEvapWallJK == std::optional<double>(120.0) &&
              !outG.gammaTauCondenserS.has_value() && !outG.gammaRewetFraction.has_value(),
          "gamma roundtrip: Run re-emits the flag + knobs value-exact, absent stays absent");
    seedDraftFromConfig(dG, cfg);  // reload a γ-less config over the γ draft
    check(!dG.gammaEnabled && !dG.gammaTauPulldownS.has_value(),
          "gamma roundtrip: a gamma-less config CLEARS the flag AND the knobs");

    // A design with a stride key round-trips it explicitly (load-authoritative both ways).
    cryo::app::PlateTransientConfig cfgStride = cfg;
    cfgStride.keyframeStride = 6;
    seedDraftFromConfig(d, cfgStride);
    check(d.keyframeStride == 6, "roundtrip: explicit stride seeds the draft");
    check(transientConfigFromDraft(d).keyframeStride == std::optional<std::int64_t>(6),
          "roundtrip: explicit stride re-emits value-exact");
    seedDraftFromConfig(d, cfg);  // re-seed from the strideless config
    check(d.keyframeStride == 0,
          "roundtrip: re-seed clears a previous design's stride (assign-both-ways)");
  }

  // ---- [QW-7] junction-limit seeding from solve-for ----------------------------------------
  {
    TransientSpecDraft d;  // hasJunctionLimit defaults false
    check(seedJunctionLimitFromSolveFor(d, true, 340.0), "jl seed: seeds when absent + enabled");
    check(d.hasJunctionLimit && approx(d.junctionLimitK, 340.0), "jl seed: value taken");
    check(!seedJunctionLimitFromSolveFor(d, true, 999.0),
          "jl seed: an existing limit is never overwritten");
    check(approx(d.junctionLimitK, 340.0), "jl seed: value untouched on refusal");
    TransientSpecDraft d2;
    check(!seedJunctionLimitFromSolveFor(d2, false, 340.0), "jl seed: solve-for off → no seed");
    check(!d2.hasJunctionLimit, "jl seed: draft untouched when solve-for off");
    check(!seedJunctionLimitFromSolveFor(d2, true, 0.0), "jl seed: non-positive limit refused");
    check(!seedJunctionLimitFromSolveFor(d2, true, std::nan("")),
          "jl seed: non-finite limit refused");
  }

  // ---- step estimate ----------------------------------------------------------------------
  {
    TransientSpecDraft d;
    d.durationS = 10.0;
    d.dtMaxS = 1.0;
    d.maxSteps = 100000;
    check(estimateTransientSteps(d, {}) == 10, "estimate: 10s / 1s = 10 steps");
    check(estimateTransientSteps(d, {5.0}) == 10, "estimate: breakpoint splits evenly, still 10");
    d.dtMaxS = 3.0;
    // segments [0,4],[4,10] with a breakpoint at 4 → ceil(4/3)+ceil(6/3) = 2+2 = 4
    check(estimateTransientSteps(d, {4.0}) == 4, "estimate: ceil per segment");
    d.maxSteps = 3;
    check(estimateTransientSteps(d, {4.0}) == 3, "estimate: capped at maxSteps");
  }

  // ---- run gate ---------------------------------------------------------------------------
  {
    TransientSpecDraft d;  // defaults are valid
    check(transientRunGate(d, true, true, true, false).canRun, "gate: all satisfied → canRun");
    check(!transientRunGate(d, false, true, true, false).canRun, "gate: no mesh blocks");
    check(!transientRunGate(d, true, false, true, false).canRun, "gate: no load blocks");
    check(!transientRunGate(d, true, true, false, false).canRun, "gate: no density/cp blocks");
    check(!transientRunGate(d, true, true, true, true).canRun, "gate: running blocks");
    d.durationS = 0.0;
    check(!transientRunGate(d, true, true, true, false).canRun, "gate: zero duration blocks");
    d.durationS = 60.0;

    // [QW-6] deep-linked reasons: the no-mesh reason names the design's saved mesh when the
    // store holds it, and every location-fixable reason names its Plate Lab surface.
    const TransientRunGate named =
        transientRunGate(d, false, true, true, false, std::optional<std::string>("cold-plate.stl"));
    check(named.reasons.size() == 1 &&
              named.reasons[0].find("cold-plate.stl") != std::string::npos &&
              named.reasons[0].find("Geometry") != std::string::npos,
          "gate: no-mesh reason names the expected mesh + the Geometry surface");
    const TransientRunGate unnamed = transientRunGate(d, false, true, true, false);
    check(unnamed.reasons.size() == 1 &&
              unnamed.reasons[0].find("Geometry") != std::string::npos &&
              unnamed.reasons[0].find("cold-plate.stl") == std::string::npos,
          "gate: no-mesh reason without a saved name still deep-links Geometry");
    const TransientRunGate noload = transientRunGate(d, true, false, true, false);
    check(noload.reasons.size() == 1 &&
              noload.reasons[0].find("Heat load map") != std::string::npos,
          "gate: no-load reason deep-links the Heat load map");
    // E14 (D-E14-18): an import that left no plate geometry names WHY instead of asking for a mesh
    // the user has already loaded, with or without a saved mesh name; a mesh that exists never
    // reads the reason.
    const std::string emptyImport = "Every visible imported component is hidden or tagged.";
    for (const auto& savedName :
         {std::optional<std::string>(), std::optional<std::string>("cold-plate.stl")}) {
      const TransientRunGate emptied =
          transientRunGate(d, false, true, true, false, savedName, emptyImport);
      check(emptied.reasons.size() == 1 &&
                emptied.reasons[0].find(emptyImport) == 0 &&
                emptied.reasons[0].find("Geometry") != std::string::npos &&
                emptied.reasons[0].find("No mesh loaded") == std::string::npos &&
                !emptied.canRun,
            "gate: an empty import shows its reason (deep-linked), not 'No mesh loaded'");
    }
    check(transientRunGate(d, true, true, true, false, std::nullopt, emptyImport).canRun,
          "gate: a plate mesh that exists ignores the empty-import reason");
    const TransientRunGate nomat = transientRunGate(d, true, true, false, false);
    check(nomat.reasons.size() == 1 &&
              nomat.reasons[0].find("Plate sim") != std::string::npos,
          "gate: material reason deep-links Plate sim");

    // E9/α (D-E9-6) catalog resolution — the reported MAJOR: the panel used to feed this gate a
    // RAW `density.has_value() && cp.has_value()` check, so a preset established anywhere except
    // the material combo (app start, design load, design presets) read as incapable and the only
    // workaround was a Custom… → Copper round-trip. The panel now feeds
    // cryo::app::materialTransientCapable, which resolves the preset reference; these pin the
    // exact bools the panel computes, with NO combo interaction anywhere.
    check(transientRunGate(d, true, true, cryo::app::materialTransientCapable({"Copper", 390}),
                           false)
              .canRun,
          "gate: a bare {Copper,390} store material runs — no combo round-trip needed");
    check(transientRunGate(d, true, true,
                           cryo::app::materialTransientCapable({"Aluminum 6061", 167}), false)
              .canRun,
          "gate: a bare {Aluminum 6061,167} store material runs");
    const TransientRunGate customGate = transientRunGate(
        d, true, true, cryo::app::materialTransientCapable({"Weirdium", 390}), false);
    check(!customGate.canRun && customGate.reasons.size() == 1 &&
              customGate.reasons[0].find("density/cp") != std::string::npos,
          "gate: a k-only custom material still blocks with the density/cp message");
    check(transientRunGate(
              d, true, true,
              cryo::app::materialTransientCapable(cryo::PlateMaterial{"Weirdium", 390, 1.0, 2.0}),
              false)
              .canRun,
          "gate: a custom material carrying BOTH fields runs");
  }

  // ---- scrubber resolution ----------------------------------------------------------------
  {
    const std::vector<int> kf = {0, 4, 8};
    ScrubResolution r = resolveScrubStep(4, kf, 10);
    check(r.kind == ScrubResolutionKind::Keyframe && r.keyframeStep == 4, "scrub: keyframe hit");
    r = resolveScrubStep(5, kf, 10);
    check(r.kind == ScrubResolutionKind::NeedsRemarch && r.keyframeStep == 4,
          "scrub: non-keyframe → nearest earlier keyframe");
    r = resolveScrubStep(9, kf, 10);
    check(r.kind == ScrubResolutionKind::NeedsRemarch && r.keyframeStep == 8, "scrub: after last kf");
    r = resolveScrubStep(-1, kf, 10);
    check(r.kind == ScrubResolutionKind::OutOfRange, "scrub: negative out of range");
    r = resolveScrubStep(10, kf, 10);
    check(r.kind == ScrubResolutionKind::OutOfRange, "scrub: past end out of range");
    // A step before the first keyframe → march from initial (-1).
    r = resolveScrubStep(2, {4, 8}, 10);
    check(r.kind == ScrubResolutionKind::NeedsRemarch && r.keyframeStep == -1,
          "scrub: before first keyframe → march from initial");

    const std::vector<double> fr = scrubberTickFractions({0, 5, 9, 99}, 10);
    check(fr.size() == 3, "ticks: out-of-range dropped");
    check(approx(fr[0], 0.0) && approx(fr[2], 1.0), "ticks: endpoints at 0 and 1");
    check(scrubberTickFractions({0, 1}, 1).empty(), "ticks: totalSteps<=1 yields none");
  }

  // ---- scrubber coalescing request --------------------------------------------------------
  {
    TransientScrubberState s;
    requestScrubStep(s, 3);
    requestScrubStep(s, 7);  // newest wins
    std::optional<int> req = takeScrubRequest(s);
    check(req.has_value() && *req == 7, "coalesce: latest request wins");
    check(!takeScrubRequest(s).has_value(), "coalesce: cleared after take");
    check(s.selectedStep == 7, "coalesce: selectedStep tracks the request");
  }

  // ---- profile store accessors + breakpoint-time union ------------------------------------
  // LABEL-keyed onto the persisted cryo::app::PlateSourcePowerProfile store (the E9α
  // integration repoint — Lane B's SourceProfile label binding; Lane C's design-file truth).
  {
    TransientProfileStore store;
    check(!hasTransientProfile(store, "die"), "store: empty");
    setTransientProfile(store, "die", {{0.0, 100.0}, {5.0, 200.0}});
    setTransientProfile(store, "hbm", {{2.0, 50.0}});
    check(hasTransientProfile(store, "die") && hasTransientProfile(store, "hbm"),
          "store: set two labels");
    std::optional<TransientProfile> got = transientProfileFor(store, "die");
    check(got.has_value() && got->size() == 2, "store: fetch");
    check(approx((*got)[1].t, 5.0) && approx((*got)[1].powerW, 200.0),
          "store: fetch round-trips rows");

    // Unlabeled sources cannot bind — set/has/fetch are all inert on the empty label.
    setTransientProfile(store, "", {{0.0, 5.0}});
    check(!hasTransientProfile(store, ""), "store: empty label cannot bind");
    check(!transientProfileFor(store, "").has_value(), "store: empty label fetch is empty");
    check(store.size() == 2, "store: empty-label set did not add an entry");

    // Setter normalizes (sorted-by-t, negative power clamped) before persisting.
    setTransientProfile(store, "die", {{5.0, -1.0}, {1.0, 300.0}});
    got = transientProfileFor(store, "die");
    check(got.has_value() && approx((*got)[0].t, 1.0) && approx((*got)[1].powerW, 0.0),
          "store: setter normalizes rows");

    setTransientProfile(store, "die", {});  // empty clears
    check(!hasTransientProfile(store, "die"), "store: empty profile clears");
    clearTransientProfile(store, "hbm");
    check(!hasTransientProfile(store, "hbm"), "store: clear");
    check(store.empty(), "store: cleared entries removed");

    setTransientProfile(store, "die", {{0.0, 1.0}, {3.0, 2.0}, {7.0, 3.0}});
    setTransientProfile(store, "hbm", {{3.0, 4.0}, {12.0, 5.0}});  // 12 outside dur=10; 3 dedup
    const std::vector<double> bk = transientBreakpointTimes(store, 10.0);
    check(bk.size() == 2, "breakpointTimes: interior (0,dur), deduped");
    check(approx(bk[0], 3.0) && approx(bk[1], 7.0), "breakpointTimes: sorted union");
  }

  // ---- F-6 rename-carry (review MINOR — label edits must not orphan keyed profiles) --------
  {
    TransientProfileStore store;
    setTransientProfile(store, "die", {{0.0, 100.0}, {5.0, 600.0}});
    setTransientProfile(store, "hbm", {{0.0, 10.0}});

    // The plain rename carries the entry (the design-file writer can persist it again).
    check(renameTransientProfileLabel(store, "die", "gpu die", false),
          "rename: carries the keyed entry");
    check(!hasTransientProfile(store, "die") && hasTransientProfile(store, "gpu die"),
          "rename: old key gone, new key holds the rows");
    const std::optional<TransientProfile> moved = transientProfileFor(store, "gpu die");
    check(moved.has_value() && moved->size() == 2 && approx((*moved)[1].powerW, 600.0),
          "rename: rows ride the rename untouched");

    // Refusals: shared old label (never steal), existing target key (never clobber),
    // empty labels, no-op rename, missing entry.
    check(!renameTransientProfileLabel(store, "gpu die", "vrm", true),
          "rename: refused while another source still carries the old label");
    check(!renameTransientProfileLabel(store, "gpu die", "hbm", false),
          "rename: refused when the target key already holds an entry");
    check(hasTransientProfile(store, "gpu die") && hasTransientProfile(store, "hbm"),
          "rename: refusals leave the store untouched");
    check(!renameTransientProfileLabel(store, "", "x", false), "rename: empty old refused");
    check(!renameTransientProfileLabel(store, "gpu die", "", false),
          "rename: empty new refused (entry stays put; the writer warns on save)");
    check(!renameTransientProfileLabel(store, "nosuch", "y", false),
          "rename: no entry under the old label is a no-op");
  }

  // ---- [QW-4] spec echo --------------------------------------------------------------------
  {
    TransientSpecDraft d;  // defaults: 60 s, dt 1 s, no limit, frozen pool, no gamma
    const std::string frozen = transientSpecEcho(d);
    check(frozen.find("dur ") != std::string::npos && frozen.find(" s") != std::string::npos,
          "echo: duration present");
    check(frozen.find("frozen t=0 boundary (unlimited)") != std::string::npos,
          "echo: frozen posture names the unlimited t=0 boundary");
    check(frozen.find("\xC2\xB7  limit ") == std::string::npos,
          "echo: no junction-limit clause when absent");
    check(frozen.find("EXPERIMENTAL") == std::string::npos, "echo: no gamma badge when off");
    d.hasJunctionLimit = true;
    d.poolDynamic = true;
    d.poolMacroStepK = 8;
    d.gammaEnabled = true;
    const std::string full = transientSpecEcho(d);
    check(full.find("limit ") != std::string::npos, "echo: limit clause present-IFF set");
    check(full.find("dynamic pool (K=8)") != std::string::npos, "echo: dynamic posture + K");
    check(full.find("\xCE\xB3 (EXPERIMENTAL)") != std::string::npos,
          "echo: the gamma badge rides the echo (never shed)");
  }

  // ---- transient explanatory copy ---------------------------------------------------------
  {
    const std::string scope = transientScopeNote();
    check(scope.find("selected posture") != std::string::npos &&
              scope.find("boil-off + loop dynamics are staged") == std::string::npos,
          "copy: the window scope is posture-neutral rather than stale alpha-only copy");
    const std::string frozen = transientPoolPostureNote(false);
    check(frozen.find("t = 0") != std::string::npos &&
              frozen.find("unlimited thermal reservoir") != std::string::npos &&
              frozen.find("loop-capacity limits are not modeled") != std::string::npos,
          "copy: frozen posture states the unlimited t=0 boundary and omitted limits");
    const std::string dynamic = transientPoolPostureNote(true);
    check(dynamic.find("advance every dt") != std::string::npos &&
              dynamic.find("only its operating point") != std::string::npos &&
              dynamic.find("every K steps") != std::string::npos &&
              dynamic.find("capacity") != std::string::npos &&
              dynamic.find("turndown") != std::string::npos,
          "copy: dynamic posture separates per-dt pool physics from K-cadence cycle refresh");
    const std::string pwl = transientPwlInterpolationNote();
    check(pwl.find("linearly interpolated") != std::string::npos &&
              pwl.find("Equal-time") != std::string::npos &&
              pwl.find("endpoint power is held") != std::string::npos,
          "copy: PWL behavior states interpolation, jumps, and endpoint holds");
  }

  // ---- [QW-3] staleness value-equivalence --------------------------------------------------
  {
    // Config equivalence: exact over every submitted field, optionals included.
    TransientSpecDraft d;
    const cryo::app::PlateTransientConfig base = transientConfigFromDraft(d);
    check(transientConfigsEquivalent(base, transientConfigFromDraft(d)),
          "stale: identical drafts emit equivalent configs");
    TransientSpecDraft dDur = d;
    dDur.durationS = 61.0;
    check(!transientConfigsEquivalent(base, transientConfigFromDraft(dDur)),
          "stale: a duration edit reads as drift");
    TransientSpecDraft dJl = d;
    dJl.hasJunctionLimit = true;
    check(!transientConfigsEquivalent(base, transientConfigFromDraft(dJl)),
          "stale: toggling the junction limit reads as drift (present vs absent optional)");
    TransientSpecDraft dPool = d;
    dPool.poolDynamic = true;
    check(!transientConfigsEquivalent(base, transientConfigFromDraft(dPool)),
          "stale: a posture flip reads as drift");
    TransientSpecDraft dGamma = d;
    dGamma.poolDynamic = true;
    dGamma.gammaEnabled = true;
    dGamma.gammaRewetFraction = 0.8;
    check(!transientConfigsEquivalent(transientConfigFromDraft(dPool),
                                      transientConfigFromDraft(dGamma)),
          "stale: a gamma knob reads as drift");

    // Profile-store equivalence: label + rows, exact.
    TransientProfileStore a;
    setTransientProfile(a, "die", {{0.0, 100.0}, {5.0, 600.0}});
    TransientProfileStore b = a;
    check(transientProfileStoresEquivalent(a, b), "stale: copied stores equivalent");
    setTransientProfile(b, "die", {{0.0, 100.0}, {5.0, 601.0}});
    check(!transientProfileStoresEquivalent(a, b), "stale: a breakpoint edit reads as drift");
    TransientProfileStore c = a;
    setTransientProfile(c, "hbm", {{0.0, 10.0}});
    check(!transientProfileStoresEquivalent(a, c), "stale: an added profile reads as drift");
    TransientProfileStore e = a;
    clearTransientProfile(e, "die");
    check(!transientProfileStoresEquivalent(a, e), "stale: a cleared profile reads as drift");
  }

  // ---- F-3 run-generation tokens (review MAJOR — stale-result attribution) -----------------
  {
    const cryo::app::EngineJobToken t1 = transientJobToken(1);
    const cryo::app::EngineJobToken t2 = transientJobToken(2);
    check((t1.generation & kTransientTokenGenerationBit) != 0,
          "token: minted in the disjoint (top-bit) generation space");
    check(!(t1 == t2), "token: distinct generations mint distinct tokens");
    // The coordinator's generations are small monotonic integers — a coordinator token can
    // never equal a transient stamp, so a leaked snapshot can never satisfy ownsEngineJob.
    const cryo::app::EngineJobToken coordinatorish{cryo::app::EngineJobKind::Plate, 1};
    check(!(t1 == coordinatorish), "token: never collides with a coordinator-issued token");

    check(transientTokenCurrent(t1, 1), "tokenCurrent: matching generation adopts");
    check(!transientTokenCurrent(t1, 2), "tokenCurrent: a stale generation is dropped");
    check(!transientTokenCurrent(std::nullopt, 1), "tokenCurrent: a token-less completion drops");
    check(!transientTokenCurrent(t1, 0),
          "tokenCurrent: generation 0 (nothing expected — e.g. right after a design load) "
          "adopts NOTHING");
    check(!transientTokenCurrent(coordinatorish, 1),
          "tokenCurrent: a foreign (coordinator-space) token is never adopted");
  }

  // ---- E18 2A.7 (F1-gui-transient-bypasses-void): the window's transient Run refuses what the
  // steady Run refuses, with the same text. The reviewer's rig: a generated Parallel plate,
  // InternalChannels with channels disabled (the uniform-h solve the march accepts), Uniform.
  {
    cryo::app::AppState app;
    app.engineReady({});
    app.createColdPlate(cryo::plate::ColdPlatePattern::Parallel);
    app.plate.wettedMode = cryo::WettedMode::InternalChannels;
    app.plate.channels.enabled = false;
    app.plate.discretization =
        cryo::DiscretizationSpec{1, cryo::DiscretizationMode::Uniform, std::nullopt};
    app.plate.voxelSize = 0.0025;  // too coarse for the 2 mm fins: the 8 bores merge
    app.markPlateInputChanged();
    const std::optional<std::string> status = app.coldPlateGeneratorStatus().voidRefusal;
    check(status.has_value() && app.plateInput().has_value(),
          "transient void: the coarse plate fails the invariant, and plateInput() does not refuse");
    const TransientSubmitInput coarse = transientSubmitInput(app);
    check(coarse.refusal.has_value() && !coarse.input.has_value(),
          "transient void: the window's transient Run refuses the coarse generated plate");
    check(!app.beginRunPlate() && app.plate.result && !app.plate.result->ok &&
              app.plate.result->error == coarse.refusal && coarse.refusal == status,
          "transient void: the refusal is the steady Run's text, word for word");
    app.plate.voxelSize = 0.0005;
    app.markPlateInputChanged();
    const TransientSubmitInput fine = transientSubmitInput(app);
    check(!fine.refusal.has_value() && fine.input.has_value() && fine.input->voxelSize == 0.0005,
          "transient void: at 0.5 mm the invariant holds and the plate input is submitted");
    cryo::app::AppState plain;  // no generator block: plateInput() exactly, nothing generated
    const TransientSubmitInput none = transientSubmitInput(plain);
    check(!none.refusal.has_value() &&
              none.input.has_value() == plain.plateInput().has_value(),
          "transient void: without a generator block the submit input is plateInput()");
  }

  // E19 no-cap: the window's transient Run takes Run's stage A before its Run-time cavity check,
  // so a 1.5e9-cell generated plate this machine cannot hold is refused before the check
  // voxelizes it on the UI thread (address-space limit of the current size + 1 GiB; Linux only).
  {
    cryo::app::AppState big;
    big.engineReady({});
    big.createColdPlate(cryo::plate::ColdPlatePattern::Parallel);
    big.plate.discretization =
        cryo::DiscretizationSpec{1, cryo::DiscretizationMode::Uniform, std::nullopt};
    const cryo::plate::MeshBounds bb = cryo::plate::meshBounds(*big.plate.mesh);
    const double volume =
        (bb.max[0] - bb.min[0]) * (bb.max[1] - bb.min[1]) * (bb.max[2] - bb.min[2]);
    big.plate.voxelSize = std::cbrt(volume / 1.5e9);
    big.markPlateInputChanged();
    big.hostMemoryBudget = 1;
    bool threw = false;
    TransientSubmitInput submitted;
    if (cryo::testing::runUnderAddressSpaceLimit(1ull << 30, [&] { submitted = transientSubmitInput(big); },
                                                 &threw)) {
      check(!threw && !submitted.input &&
                submitted.refusal == std::optional<std::string>("Not enough memory for this run"),
            "E19: the window's transient Run refuses for memory before the cavity check voxelizes");
    }
  }

  {
    cryo::app::AppState app;
    app.loadPlateDesignPreset("waterblock");
    app.plate.channels.outlet.reset();
    app.plate.load.sources.front().tec = cryo::TecStageSpec{57, 66, 6.4, 14.4, 300, 3, std::nullopt};
    const auto transient = transientSubmitInput(app);
    check(!app.plateRunInputs() && !transient.input && transient.refusal &&
              transient.refusal->find("outlet") != std::string::npos,
          "a missing water port blocks both TEC runs before lowering can substitute uniform convection");
  }

  if (failures != 0) {
    std::cerr << failures << " failure(s)\n";
    return 1;
  }
  std::cout << "transient_view_model_test: ok\n";
  return 0;
}
