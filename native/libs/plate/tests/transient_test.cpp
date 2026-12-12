// ============================================================================================
// transient_test — E9/α native transient orchestrator gates (D-E9-13 analytic ctests).
//
//  UNIT: left-continuous PWL evaluation (jump semantics), presets, CSV compile (determinism,
//        clamping, refusals), schedule construction (forced nodes, equal substeps, geometric
//        refinement via ldexp, caps), refusal paths (channels / TEC / material / bad spec).
//  (a) lumped-capacitance exponential decay τ = ρcpV/(hA) vs the closed form;
//  (b) 1-D semi-infinite constant-flux slab vs the erfc-family closed form;
//  (c) per-step energy ledger — ∫qin − ∫qout = Σ ρcpV·ΔT within relError tolerance;
//  (d) steady-limit tie-back — a step profile marched to large t converges to the EXISTING
//      steady solver's field for the same rig; a constant profile HOLDS the steady seed;
//  (e) byte-replay — identical TransientResult across runs AND thread counts (D-N5);
//  (f) keyframe re-march byte-equality — remarchFieldAtStep from a sparse ring reproduces the
//      dense march's field bit-for-bit;
//  (g) cancel-at-step-k returns a well-formed partial result.
//
// COOLPROP-FREE: E0 uniform-h rigs only (the pool seeds are exercised by their own suites; the
// transient march is BC-agnostic once the Robin set is frozen).
// ============================================================================================
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <vector>

#include "cryo/conduction.hpp"      // SolveMonitor, SolveCancelled (E19 run window, P8)
#include "cryo/plate/sample.hpp"    // makeBoxMesh, generateSamplePlate
#include "cryo/plate/simulate.hpp"  // the steady oracle for the tie-back
#include "cryo/plate/transient.hpp"
#include "golden.hpp"
#include "transient_step.hpp"       // solveWaterStep (E19 run window, P8: the args restorer)

namespace ct = cryo::testing;
namespace cp = cryo::plate;

namespace {

constexpr double kPi = 3.14159265358979323846;

bool hasCode(const std::vector<cryo::SimWarning>& ws, const char* code) {
  for (const auto& w : ws)
    if (w.code == code) return true;
  return false;
}

bool sameDoubles(const std::vector<double>& a, const std::vector<double>& b) {
  if (a.size() != b.size()) return false;
  if (a.empty()) return true;
  return std::memcmp(a.data(), b.data(), a.size() * sizeof(double)) == 0;
}

// Copper cube 10×10×10 mm, 2 mm voxels (5×5×5 solid), allExceptBase h = 200 (Bi ≈ 0.005 —
// lumped-valid), Tcoolant 300 K. One full-base source, transient-capable copper.
cp::TransientInput lumpedRig() {
  cp::TransientInput in;
  in.plate.mesh = cp::makeBoxMesh({0, 0, 0}, {0.01, 0.01, 0.01});
  in.plate.voxelSize = 0.002;
  in.plate.material = {"copper", 390, 8960.0, 385.0};
  in.plate.hCoolant = 200;
  in.plate.Tcoolant = 300;
  in.plate.wettedMode = cryo::WettedMode::AllExceptBase;
  cryo::HeatSourceRect r;
  r.x = 0;
  r.y = 0;
  r.w = 0.01;
  r.d = 0.01;
  r.power = 0;
  r.label = "block";
  in.plate.load.sources.push_back(r);
  // Seed HOT at 5 W (steady), then drop to 0 at t = 0⁺ — the pure decay.
  in.profiles.push_back({"block", cp::PowerProfile{{{0.0, 5.0}, {0.0, 0.0}}}});
  return in;
}

cp::TransientSpec lumpedSpec(double durationS = 30.0, double dtMaxS = 0.25) {
  cp::TransientSpec spec;
  spec.durationS = durationS;
  spec.step.dtMaxS = dtMaxS;
  return spec;
}

// --------------------------------------------------------------------------------------------
// UNIT: PWL evaluation + presets
// --------------------------------------------------------------------------------------------

void testProfileEval() {
  // Left continuity across a duplicated-abscissa jump.
  cp::PowerProfile jump{{{0.0, 5.0}, {0.0, 0.0}}};
  ct::check(cp::evalProfileLeft(jump, 0.0) == 5.0, "evalLeft: t=0 reads the pre-jump value");
  ct::check(cp::evalProfileLeft(jump, 0.1) == 0.0, "evalLeft: t>0 reads the post-jump value");
  cp::PowerProfile ramp{{{0.0, 1.0}, {2.0, 3.0}}};
  ct::check(cp::evalProfileLeft(ramp, 1.0) == 2.0, "evalLeft: linear interpolation");
  ct::check(cp::evalProfileLeft(ramp, 2.0) == 3.0, "evalLeft: exact right endpoint");
  ct::check(cp::evalProfileLeft(ramp, 5.0) == 3.0, "evalLeft: hold beyond the last breakpoint");
  ct::check(cp::evalProfileLeft(ramp, -1.0) == 1.0, "evalLeft: hold before the first breakpoint");
  cp::PowerProfile step{{{0.0, 0.0}, {1.0, 0.0}, {1.0, 10.0}, {2.0, 10.0}}};
  ct::check(cp::evalProfileLeft(step, 1.0) == 0.0, "evalLeft: left limit at an interior jump");
  ct::check(cp::evalProfileLeft(step, 1.5) == 10.0, "evalLeft: post-jump plateau");
  ct::check(cp::evalProfileLeft(cp::PowerProfile{}, 1.0) == 0.0, "evalLeft: empty profile = 0");

  const cp::PowerProfile c = cp::constantProfile(42.0);
  ct::check(c.breakpoints.size() == 1 && cp::evalProfileLeft(c, 9.0) == 42.0,
            "constantProfile holds everywhere");
  const cp::PowerProfile pl = cp::pl1Pl2Profile(250.0, 125.0, 10.0);
  ct::check(cp::evalProfileLeft(pl, 10.0) == 250.0 && cp::evalProfileLeft(pl, 10.5) == 125.0,
            "pl1Pl2: PL2 through tau, PL1 after");
  const cp::PowerProfile tr = cp::pulseTrainProfile(10.0, 100.0, 1.0, 0.25, 3.0);
  ct::check(cp::evalProfileLeft(tr, 0.1) == 100.0, "pulseTrain: high at the head");
  ct::check(cp::evalProfileLeft(tr, 0.5) == 10.0, "pulseTrain: low after the duty window");
  ct::check(cp::evalProfileLeft(tr, 1.2) == 100.0, "pulseTrain: high again next period");
  ct::check(cp::evalProfileLeft(tr, 0.25) == 100.0, "pulseTrain: falling edge is left-continuous");
}

// --------------------------------------------------------------------------------------------
// UNIT: schedule
// --------------------------------------------------------------------------------------------

void testSchedule() {
  cp::TransientInput in = lumpedRig();
  in.profiles.clear();
  in.profiles.push_back({"block", cp::PowerProfile{{{0.0, 1.0}, {0.5, 1.0}, {0.5, 2.0}}}});
  cp::TransientSpec spec;
  spec.durationS = 1.0;
  spec.step.dtMaxS = 0.4;
  cp::TransientSchedule s = cp::buildTransientSchedule(in, spec);
  ct::check(s.ok, "schedule: ok");
  // Segments [0, 0.5] and [0.5, 1.0], each ceil(0.5/0.4) = 2 equal substeps.
  ct::check(s.totalSteps == 4, "schedule: 2+2 equal substeps",
            "got " + std::to_string(s.totalSteps));
  if (s.totalSteps == 4) {
    ct::check(s.timeS[0] == 0.25 && s.timeS[1] == 0.5 && s.timeS[2] == 0.75 && s.timeS[3] == 1.0,
              "schedule: exact node times");
    ct::check(!s.forcedNode[0] && s.forcedNode[1] && !s.forcedNode[2] && s.forcedNode[3],
              "schedule: forced-node flags at breakpoints");
  }
  // Geometric refinement r = 2: two extra nodes at segStart + segDt/4, segDt/2 per segment.
  spec.step.refineAfterBreakpoint = 2;
  s = cp::buildTransientSchedule(in, spec);
  ct::check(s.ok && s.totalSteps == 8, "schedule: refinement adds r nodes per segment",
            "got " + std::to_string(s.totalSteps));
  if (s.totalSteps == 8) {
    ct::check(s.timeS[0] == 0.0625 && s.timeS[1] == 0.125 && s.timeS[2] == 0.25,
              "schedule: ldexp-exact refined nodes (first segment)");
    ct::check(s.timeS[4] == 0.5625 && s.timeS[5] == 0.625,
              "schedule: refined nodes restart after the breakpoint");
  }
  // maxSteps cap refuses (never truncates).
  spec.step.refineAfterBreakpoint = std::nullopt;
  spec.step.maxSteps = 3;
  s = cp::buildTransientSchedule(in, spec);
  ct::check(!s.ok && hasCode(s.warnings, "TRANSIENT_STEP_LIMIT"), "schedule: maxSteps refusal");
  // Bad spec refuses.
  cp::TransientSpec bad;
  bad.durationS = -1;
  bad.step.dtMaxS = 0.1;
  s = cp::buildTransientSchedule(in, bad);
  ct::check(!s.ok && hasCode(s.warnings, "TRANSIENT_BAD_SPEC"), "schedule: bad duration refusal");
  // Malformed profile refuses (fail closed).
  cp::TransientInput badProf = lumpedRig();
  badProf.profiles.clear();
  badProf.profiles.push_back({"block", cp::PowerProfile{{{1.0, 1.0}, {0.5, 2.0}}}});
  s = cp::buildTransientSchedule(badProf, lumpedSpec());
  ct::check(!s.ok && hasCode(s.warnings, "TRANSIENT_BAD_PROFILE"),
            "schedule: decreasing breakpoint times refuse");
  // Unmatched label warns but does not refuse.
  cp::TransientInput unmatched = lumpedRig();
  unmatched.profiles.push_back({"nosuch", cp::constantProfile(1.0)});
  s = cp::buildTransientSchedule(unmatched, lumpedSpec());
  ct::check(s.ok && hasCode(s.warnings, "TRANSIENT_PROFILE_UNMATCHED"),
            "schedule: unmatched profile label warns, binding ignored");

  // dt = 0 refinement collapse refuses (review F-2, strict-ascent invariant). Refinement
  // inserts t = a + ldexp(segDt, -e); with a = 1000 s and segDt = 1e-4 s (a breakpoint GAP —
  // legal per profileValid, exactly the fine-grained measured-CSV shape), ldexp(segDt, -32)
  // AND -31 are below ulp(a)/2, so t rounds back to EXACTLY a: a byte-duplicate of the
  // previous segment-end node whose step would march with dt = 0 and silently degrade to a
  // steady solve. Reachable at fully DEFAULT caps (maxSteps untouched; refine = 32 is a legal
  // knob at any dtMaxS). The schedule must refuse TRANSIENT_BAD_SPEC, never emit the node.
  cp::TransientInput sliver = lumpedRig();
  sliver.profiles.clear();
  sliver.profiles.push_back(
      {"block", cp::PowerProfile{{{0.0, 1.0}, {1000.0, 1.0}, {1000.0, 2.0}, {1000.0001, 3.0}}}});
  cp::TransientSpec sliverSpec;
  sliverSpec.durationS = 1001.0;
  sliverSpec.step.dtMaxS = 0.25;               // any dtMax — segDt is the breakpoint gap (n = 1)
  sliverSpec.step.refineAfterBreakpoint = 32;  // legal; maxSteps stays the DEFAULT
  s = cp::buildTransientSchedule(sliver, sliverSpec);
  ct::check(!s.ok && hasCode(s.warnings, "TRANSIENT_BAD_SPEC"),
            "schedule: dt = 0 refinement collapse refuses (strict ascent)", s.error);
  // The same rig WITHOUT refinement ascends strictly and must still build (the invariant does
  // not over-refuse the legal sliver segment itself).
  sliverSpec.step.refineAfterBreakpoint = std::nullopt;
  s = cp::buildTransientSchedule(sliver, sliverSpec);
  ct::check(s.ok, "schedule: the sliver segment without refinement still builds", s.error);

  // An out-of-range substep count must REFUSE, never emit an empty schedule reported ok. The
  // count is ceil(len / dtMaxS); durationS and dtMaxS are each validated finite and > 0, but
  // their RATIO was not, and both maxSteps refusals live inside the emit loops — so a segment
  // that emits zero iterations slipped past every guard.
  //
  // (i) Overflow: the ratio exceeds INT64_MAX, so the cast is UB (INT64_MIN on x86-64) and
  //     `for (i = 1; i <= n; ++i)` runs zero times.
  cp::TransientSpec huge;
  huge.durationS = 1e19;  // just over 2^63 substeps at dtMaxS = 1
  huge.step.dtMaxS = 1.0;
  s = cp::buildTransientSchedule(lumpedRig(), huge);
  ct::check(!s.ok, "schedule: an over-2^63 substep count refuses (no empty ok schedule)", s.error);
  ct::check(s.timeS.empty() && s.totalSteps == 0,
            "schedule: the refused over-2^63 spec emits no steps");
  // Monotonicity: just UNDER the cast limit already refused loudly via maxSteps; just over must
  // not report success. Both directions now refuse, so the boundary is no longer a cliff.
  cp::TransientSpec nearlyHuge;
  nearlyHuge.durationS = 9.0e18;
  nearlyHuge.step.dtMaxS = 1.0;
  s = cp::buildTransientSchedule(lumpedRig(), nearlyHuge);
  ct::check(!s.ok && hasCode(s.warnings, "TRANSIENT_STEP_LIMIT"),
            "schedule: just under the cast limit still refuses via maxSteps", s.error);

  // (ii) Underflow: the ratio rounds to +0.0 by IEEE-754, so ceil gives 0 and n == 0.
  cp::TransientSpec tiny;
  tiny.durationS = 1e-300;
  tiny.step.dtMaxS = 1e300;
  s = cp::buildTransientSchedule(lumpedRig(), tiny);
  ct::check(!s.ok && hasCode(s.warnings, "TRANSIENT_BAD_SPEC"),
            "schedule: an underflowing substep ratio refuses TRANSIENT_BAD_SPEC", s.error);

  // (iii) The worse-in-kind variant: with an interior breakpoint, the early segments emit
  //       normally and only the over-long FINAL segment emits nothing — so the old code returned
  //       ok with a schedule that silently stopped at the last breakpoint instead of durationS.
  cp::TransientInput stops = lumpedRig();
  stops.profiles.clear();
  stops.profiles.push_back({"block", cp::PowerProfile{{{0.0, 1.0}, {1.0, 2.0}}}});
  cp::TransientSpec stopsSpec;
  stopsSpec.durationS = 1e19;
  stopsSpec.step.dtMaxS = 1.0;
  s = cp::buildTransientSchedule(stops, stopsSpec);
  ct::check(!s.ok && hasCode(s.warnings, "TRANSIENT_STEP_LIMIT"),
            "schedule: a truncating final segment refuses instead of stopping short", s.error);
  // NOTE the partial nodes from the first segment are still in `s.timeS` — refuse() does not
  // unwind them, and ok = false is the contract. What matters is that this no longer returns
  // ok = true with a schedule whose last node is the breakpoint at 1.0 rather than durationS.
  ct::check(!s.ok, "schedule: the truncating spec is never reported ok");

  // The CSV resample shares the unguarded-cast shape: the ratio feeds a `reserve`, so before the
  // guard the failure was a throw from inside the allocator rather than a refusal.
  ct::check(!cp::compileCsvProfile("0,1\n1,2\n", 1e300, 1e-300).ok,
            "csv: an unrepresentable resample count refuses");
  ct::check(cp::compileCsvProfile("0,1\n1,2\n", 2.0, 0.5).ok,
            "csv: an ordinary resample count still compiles");
}

// --------------------------------------------------------------------------------------------
// UNIT: CSV compile
// --------------------------------------------------------------------------------------------

void testCsv() {
  const std::string csv = "t,power\n0,100\n1,200\n";
  cp::CsvProfileOutcome a = cp::compileCsvProfile(csv, 2.0, 0.5);
  ct::check(a.ok, "csv: compiles", a.error);
  if (a.ok) {
    ct::check(a.profile.breakpoints.size() == 5, "csv: canonical grid nodes",
              "got " + std::to_string(a.profile.breakpoints.size()));
    ct::check(a.profile.breakpoints[0].powerW == 100.0 && a.profile.breakpoints[1].powerW == 150.0 &&
                  a.profile.breakpoints[2].powerW == 200.0 && a.profile.breakpoints[4].powerW == 200.0,
              "csv: resampled values (interp + hold)");
    ct::check(a.profile.breakpoints[4].tS == 2.0, "csv: exact duration endpoint");
  }
  // Determinism: same text twice ⇒ identical breakpoints.
  cp::CsvProfileOutcome b = cp::compileCsvProfile(csv, 2.0, 0.5);
  bool same = b.ok && b.profile.breakpoints.size() == a.profile.breakpoints.size();
  if (same)
    same = std::memcmp(a.profile.breakpoints.data(), b.profile.breakpoints.data(),
                       a.profile.breakpoints.size() * sizeof(cp::ProfileBreakpoint)) == 0;
  ct::check(same, "csv: byte-deterministic recompile");
  // Whitespace delimiters + comments + negative clamp.
  cp::CsvProfileOutcome c =
      cp::compileCsvProfile("# comment\n0 50\n0.5\t-25\n1 75\n", 1.0, 0.25);
  ct::check(c.ok && hasCode(c.warnings, "TRANSIENT_CSV_CLAMPED"), "csv: negative power clamps");
  // Refusals.
  ct::check(!cp::compileCsvProfile("t,power\nx,y\nz,w\n", 1.0, 0.5).ok, "csv: non-numeric refuses");
  ct::check(!cp::compileCsvProfile("0,1\n2,1\n1,1\n", 3.0, 0.5).ok, "csv: decreasing t refuses");
  ct::check(!cp::compileCsvProfile("", 1.0, 0.5).ok, "csv: empty refuses");
  // Locale independence witness: '.' decimal always parses; a comma-decimal row tokenizes into
  // extra fields whose tail is non-numeric junk for that row shape ("3,5" → t=3, p=5) — the
  // grammar is fixed by construction, not by the C locale.
  cp::CsvProfileOutcome d = cp::compileCsvProfile("0,0.5\n1,1.5\n", 1.0, 0.5);
  ct::check(d.ok && d.profile.breakpoints[0].powerW == 0.5, "csv: dot-decimal parse (from_chars)");
}

// --------------------------------------------------------------------------------------------
// UNIT: refusal paths
// --------------------------------------------------------------------------------------------

void testRefusals() {
  // Material without density/cp (D-E9-6: never silently defaulted).
  cp::TransientInput in = lumpedRig();
  in.plate.material = {"copper", 390};
  cp::TransientResult r = cp::runTransient(in, lumpedSpec());
  ct::check(!r.ok && hasCode(r.warnings, "TRANSIENT_MATERIAL_INCAPABLE"),
            "refusal: steady-only material");
  // Two-phase channel transients are unsupported.
  in = lumpedRig();
  cryo::ChannelFlowSpec ch;
  ch.refrigerant = "R134a";
  ch.mdotTotal = 0.01;
  ch.inletPressure = 2e5;
  ch.inletEnthalpy = 2e5;
  in.plate.channels = ch;
  r = cp::runTransient(in, lumpedSpec());
  ct::check(!r.ok && hasCode(r.warnings, "TRANSIENT_UNSUPPORTED_MODE"), "refusal: channel modes");
  // TEC transients require the detailed single-phase boundary.
  in = lumpedRig();
  cryo::TecStageSpec tec;
  tec.qMax = 60;
  tec.dtMax = 68;
  tec.iMax = 6;
  tec.vMax = 15;
  tec.thRef = 300;
  tec.current = 3;
  in.plate.load.sources[0].tec = tec;
  r = cp::runTransient(in, lumpedSpec());
  ct::check(!r.ok && hasCode(r.warnings, "TRANSIENT_UNSUPPORTED_MODE"), "refusal: TEC rig");
  // solveFor is ignored with an info warning (march proceeds).
  in = lumpedRig();
  in.plate.solveFor = cryo::SolveForSpec{"block", 400.0};
  r = cp::runTransient(in, lumpedSpec(1.0, 0.5));
  ct::check(r.ok && hasCode(r.warnings, "TRANSIENT_SOLVEFOR_IGNORED"),
            "refusal: solveFor ignored, march proceeds");
  // Structural steps × cells ceiling.
  in = lumpedRig();
  cp::TransientSpec spec = lumpedSpec();
  spec.maxStepCellProduct = 1;
  r = cp::runTransient(in, spec);
  ct::check(!r.ok && hasCode(r.warnings, "TRANSIENT_STEP_LIMIT"),
            "refusal: maxStepCellProduct ceiling");
}

// A small, fully enclosed single-bore waterblock with a prescribed inlet and synthetic
// constant-cp liquid. Its size keeps the time-refinement and full-field replay tests cheap.
cp::TransientInput waterRig(bool tec) {
  cp::TransientInput in;
  auto& plate = in.plate;
  plate.mesh = cp::generateWaterblockMesh(.020, .012, .006, .004, .002, .018, .002, .004);
  plate.voxelSize = .001;
  plate.material = {"copper", 390, 8960.0, 385.0};
  plate.hCoolant = 1;
  plate.Tcoolant = 300;
  plate.wettedMode = cryo::WettedMode::InternalChannels;
  plate.tolerance = 1e-10;
  cryo::HeatSourceRect source;
  source.label = "die";
  source.x = .004; source.y = .002; source.w = .012; source.d = .008;
  source.power = 8;
  source.contactResistance = 12;
  if (tec) source.tec = cryo::TecStageSpec{57, 66, 6.4, 14.4, 300, 3, {}};
  plate.load.sources.push_back(source);
  auto& ch = plate.channels.emplace();
  ch.refrigerant = "Water";
  ch.phase = cryo::ChannelPhase::SinglePhase;
  ch.mdotTotal = .008;
  ch.inletPressure = 200000;
  ch.inletTemperature = 300;
  ch.inletEnthalpy = 41800;
  ch.inlet = cryo::PortBox{{.0015, 0, 0}, {.004, .012, .006}};
  ch.outlet = cryo::PortBox{{.016, 0, 0}, {.0185, .012, .006}};
  auto& liquid = in.liquidTable.emplace();
  liquid.fluid = "Water"; liquid.pressure = ch.inletPressure; liquid.Tsat = 393;
  for (int t = 290; t <= 380; t += 10) {
    liquid.T.push_back(t); liquid.h.push_back(4180.0 * (t - 290));
    liquid.rho.push_back(1000); liquid.mu.push_back(.001);
    liquid.k.push_back(.6); liquid.cp.push_back(4180);
  }
  return in;
}

void testWaterTransient() {
  for (const bool tec : {false, true}) {
    const std::string tag = tec ? "water + TEC" : "water";
    auto in = waterRig(tec);
    in.plate.hAmbient = 20;
    in.plate.Tambient = 295;
    const auto steady = cp::simulatePlate(in.plate, {}, nullptr, {}, in.liquidTable);
    auto spec = lumpedSpec(2, .5);
    spec.frames.keyframeStride = 1;
    const auto hold = cp::runTransient(in, spec);
    ct::check(steady.ok && hold.ok && hold.lastStep.channels && hold.timeS.size() == 5,
              tag + ": detailed steady seed and constant-load march", hold.error.value_or(""));
    if (!steady.ok || !hold.ok || !hold.lastStep.channels || hold.timeS.size() != 5) continue;
    const auto& seed = hold.energyLedger.front();
    ct::check(seed.waterEnthalpyGainW && seed.qOutW > *seed.waterEnthalpyGainW &&
                  seed.dStoredJ == 0 && std::abs(seed.qOutW - seed.qInW) < .05 &&
                  seed.relError == std::abs(seed.qInW - seed.qOutW) / std::max(seed.qInW, seed.qOutW),
              tag + ": steady seed reports nonzero water and ambient rejection, zero storage and measured imbalance");
    ct::check(hasCode(hold.warnings, "TRANSIENT_WATER_QUASISTEADY") &&
                  hold.provenance && hold.provenance->engineVersion == cp::E9_WATER_ENGINE_VERSION,
              tag + ": quasi-steady boundary is identified");
    ct::check(std::abs(hold.TmaxK.front() - steady.Tmax) < .01 &&
                  std::abs(hold.TmaxK.front() - hold.TmaxK.back()) < .01,
              tag + ": constant loads hold the steady solution");
    in.profiles.push_back({"die", cp::stepProfile(8, 16, .5)});
    const auto pulse = cp::runTransient(in, spec);
    ct::check(pulse.ok && pulse.timeS.size() == 5 && pulse.lastStep.channels &&
                  pulse.lastStep.tecStages.has_value() == tec,
              tag + ": load step runs and reports the physical endpoint", pulse.error.value_or(""));
    if (!pulse.ok || !pulse.lastStep.channels || pulse.timeS.size() != 5) continue;
    ct::check(pulse.energyLedger[2].dStoredJ > 0, tag + ": copper stores energy after load increase");
    for (std::size_t i = 1; i < pulse.energyLedger.size(); ++i) {
      const auto& led = pulse.energyLedger[i];
      const double coldW = cp::evalProfileLeft(in.profiles.front().profile, pulse.timeS[i]);
      ct::check(led.waterEnthalpyGainW && led.tecElectricalW.has_value() == tec &&
                    std::abs(led.qInW - coldW - led.tecElectricalW.value_or(0)) < .005 &&
                    led.relError < .01,
                tag + ": endpoint electrical + payload heat balances water enthalpy and storage");
    }
    const auto& ch = *pulse.lastStep.channels;
    ct::check(ch.mixedExitTemperature &&
                 std::abs(*pulse.energyLedger.back().waterEnthalpyGainW -
                    .008 * 4180 * (*ch.mixedExitTemperature - 300)) < 1e-6,
              tag + ": mixed outlet temperature agrees with independent water calorimetry");
    if (tec && pulse.lastStep.tecStages && !pulse.lastStep.tecStages->empty()) {
      const double tj = pulse.lastStep.tecStages->front().Tc + 16 * 12e-6 / (.012 * .008);
      ct::check(pulse.lastStep.contactSources &&
                    std::abs(tj - pulse.TjBySource.front().TjK.back()) < 1e-8 &&
                    std::abs(tj - pulse.lastStep.contactSources->front().junctionTemp) < 1e-8,
                tag + ": both junction readouts use the scheduled cold load and cold-face temperature");
    }
    cp::TransientResult sparse = pulse;
    sparse.keyframes.resize(1);
    const auto replay = cp::remarchFieldAtStep(in, spec, sparse, 3);
    ct::check(sameDoubles(replay, pulse.keyframes[3].T), tag + ": exact replay from an earlier field");
    auto refined = spec;
    refined.step.dtMaxS = .25;
    const auto half = cp::runTransient(in, refined);
    refined.step.dtMaxS = .125;
    const auto quarter = cp::runTransient(in, refined);
    ct::check(half.ok && quarter.ok &&
                  std::abs(quarter.TmaxK.back() - half.TmaxK.back()) <
                      std::abs(half.TmaxK.back() - pulse.TmaxK.back()),
              tag + ": endpoint temperature converges upon time-step halving");
    in.plate.load.sources.front().power = 16;
    const auto target = cp::simulatePlate(in.plate, {}, nullptr, {}, in.liquidTable);
    auto longTime = lumpedSpec(300, 15);
    const auto limit = cp::runTransient(in, longTime);
    ct::check(target.ok && limit.ok && !limit.TmaxK.empty() &&
                  std::abs(limit.TmaxK.back() - target.Tmax) < .02,
              tag + ": long-time limit reaches coupled steady result", limit.error.value_or(""));
    if (tec) {
      bool stop = false;
      const auto cancelled = cp::runTransient(in, spec,
          [&](int64_t step, int64_t, double, const cp::TransientStepScalars&) {
            stop = step == 1;
            return true;
          }, {}, nullptr, 0, nullptr, [&] { return stop; });
      ct::check(cancelled.ok && cancelled.cancelled && cancelled.timeS.size() == 2 &&
                    cancelled.lastStep.channels && cancelled.lastStep.tecStages &&
                    cancelled.lastStep.tecStages->front().Qc == 8,
                tag + ": cancellation preserves the last completed coupled state");
      in.profiles[0].profile = cp::stepProfile(8, 10000, .5);
      const auto refused = cp::runTransient(in, spec);
      ct::check(!refused.ok && refused.timeS.size() == 2 && refused.lastStep.channels &&
                    refused.lastStep.tecStages && refused.lastStep.tecStages->front().Qc == 8 &&
                    hasCode(refused.warnings, "TRANSIENT_STEP_FAILED"),
                tag + ": invalid operating point retains the previous complete water/TEC state",
                refused.error.value_or(""));
      if (refused.timeS.size() == 2 && cancelled.timeS.size() == 2 &&
          refused.lastStep.channels && cancelled.lastStep.channels &&
          refused.lastStep.tecStages && cancelled.lastStep.tecStages) {
        ct::check(refused.energyLedger.size() == refused.timeS.size() &&
                      refused.energyLedger.back().relError == cancelled.energyLedger.back().relError &&
                      refused.lastStep.Tmax == cancelled.lastStep.Tmax &&
                      refused.lastStep.totalPower == cancelled.lastStep.totalPower &&
                      refused.lastStep.channels->mixedExitEnthalpy == cancelled.lastStep.channels->mixedExitEnthalpy &&
                      refused.lastStep.tecStages->front().Th == cancelled.lastStep.tecStages->front().Th,
                  tag + ": failure adds no ledger row and finalizes the same accepted state as cancellation");
      }
    }
  }
}

// --------------------------------------------------------------------------------------------
// (a) Lumped-capacitance exponential decay
// --------------------------------------------------------------------------------------------

void testLumpedDecay() {
  const cp::TransientInput in = lumpedRig();
  const cp::TransientSpec spec = lumpedSpec();
  const cp::TransientResult r = cp::runTransient(in, spec);
  ct::check(r.ok, "lumped: march ok", r.error.value_or(""));
  if (!r.ok) return;
  ct::check(r.timeS.size() == 121, "lumped: 120 steps + seed",
            "got " + std::to_string(r.timeS.size()));
  // Review F-4: the 300 K constant-cp honesty badge rides EVERY march (Info, machine-readable —
  // the dominant α model bias must not live in manifest prose only).
  ct::check(hasCode(r.warnings, "TRANSIENT_CP_CONSTANT"),
            "lumped: TRANSIENT_CP_CONSTANT badge rides the march");

  // τ = ρcpV/(hA): V = 125·(2 mm)³, A = 125 wetted faces·(2 mm)² (5 exposed faces of the 5³
  // cube), h = 200 ⇒ τ = 3.4496e6·1e-6 / (200·5e-4) = 34.496 s.
  const double rhoCp = 8960.0 * 385.0;
  const double V = 125.0 * 8e-9;
  const double A = 125.0 * 4e-6;
  const double tau = rhoCp * V / (200.0 * A);
  const double Tf = 300.0;
  const double theta0 = r.TmaxK[0] - Tf;
  ct::check(theta0 > 20.0, "lumped: hot seed (steady at 5 W)",
            "theta0 = " + std::to_string(theta0));
  double worstRel = 0;
  for (std::size_t i = 1; i < r.timeS.size(); ++i) {
    const double expect = theta0 * std::exp(-r.timeS[i] / tau);
    const double got = r.TmaxK[i] - Tf;
    const double rel = std::abs(got - expect) / std::max(expect, 1e-9);
    if (rel > worstRel) worstRel = rel;
  }
  // Backward-Euler first-order error at dt/τ ≈ 0.0072 plus the Bi ≈ 0.005 lumped-model error:
  // measured worst-of-series ≈ sub-percent; pinned at 2% (regression gate, not an accuracy claim).
  ct::check(worstRel < 0.02, "lumped: exp decay vs closed form (2%)",
            "worst rel = " + std::to_string(worstRel));
  ct::check(r.TmaxK.back() - Tf < 0.45 * theta0 && r.TmaxK.back() - Tf > 0.38 * theta0,
            "lumped: ~e^{-0.87} remains at t = 30 s");
}

// --------------------------------------------------------------------------------------------
// (b) 1-D semi-infinite constant-flux slab + (c) energy ledger
// --------------------------------------------------------------------------------------------

void testSemiInfiniteSlab() {
  cp::TransientInput in;
  in.plate.mesh = cp::makeBoxMesh({0, 0, 0}, {0.04, 0.04, 0.02});
  in.plate.voxelSize = 0.001;
  in.plate.material = {"copper", 390, 8960.0, 385.0};
  in.plate.hCoolant = 1e-3;  // near-adiabatic far boundary (semi-infinite posture)
  in.plate.Tcoolant = 300;
  in.plate.wettedMode = cryo::WettedMode::AllExceptBase;
  // The ledger gate (c) measures the BE ACCOUNTING identity, which holds exactly up to the CG
  // residual — tighten the solver so the check is not floored by the default 1e-6 CG stop
  // (measured: worst relError 2.7e-3 at tol 1e-6, driven by ‖b‖'s huge mass terms).
  in.plate.tolerance = 1e-10;
  cryo::HeatSourceRect r;
  r.x = 0;
  r.y = 0;
  r.w = 0.04;
  r.d = 0.04;
  r.power = 0;
  r.label = "flux";
  in.plate.load.sources.push_back(r);
  const double P = 800.0;  // q″ = 5e5 W/m² over the full 40×40 mm base
  in.profiles.push_back({"flux", cp::stepProfile(0.0, P, 0.0)});

  cp::TransientSpec spec;
  spec.durationS = 0.5;
  spec.step.dtMaxS = 0.0025;  // 200 steps
  spec.frames.keyframeStride = 1;
  const cp::TransientResult res = cp::runTransient(in, spec);
  ct::check(res.ok, "slab: march ok", res.error.value_or(""));
  if (!res.ok) return;

  const auto& g = res.lastStep.grid;
  ct::check(g.nx == 40 && g.ny == 40 && g.nz == 20, "slab: expected grid",
            std::to_string(g.nx) + "x" + std::to_string(g.ny) + "x" + std::to_string(g.nz));
  const double k = 390.0;
  const double rhoCp = 8960.0 * 385.0;
  const double alpha = k / rhoCp;
  const double qpp = P / (0.04 * 0.04);
  const double dx = 0.001;

  // ΔT(x, t) = (q″/k)·[2√(αt/π)·e^{−x²/4αt} − x·erfc(x/(2√(αt)))], probed on the center
  // column at cell centers x = (j + 0.5)·dx above the loaded base. Discretization (1 mm
  // voxels, volumetric first-cell load) + BE dt error measured ≈ small %, pinned at 5% of the
  // surface ΔT scale (6% for the loaded cell itself).
  const auto probe = [&](const std::vector<float>& T, double t, const char* tag) {
    const double scale = (qpp / k) * 2.0 * std::sqrt(alpha * t / kPi);  // surface ΔT
    const int ci = g.nx / 2, cj = g.ny / 2;
    for (int layer : {0, 2, 5, 10}) {
      const std::size_t idx = static_cast<std::size_t>(ci) +
                              static_cast<std::size_t>(g.nx) *
                                  (static_cast<std::size_t>(cj) +
                                   static_cast<std::size_t>(g.ny) * static_cast<std::size_t>(layer));
      const double x = (static_cast<double>(layer) + 0.5) * dx;
      const double s = 2.0 * std::sqrt(alpha * t);
      const double expect =
          (qpp / k) * (2.0 * std::sqrt(alpha * t / kPi) * std::exp(-(x * x) / (s * s)) -
                       x * std::erfc(x / s));
      const double got = static_cast<double>(T[idx]) - 300.0;
      const double tol = (layer == 0 ? 0.06 : 0.05) * scale;
      ct::check(std::abs(got - expect) < tol,
                std::string(tag) + ": erfc profile at layer " + std::to_string(layer),
                "got dT=" + std::to_string(got) + " expect=" + std::to_string(expect) +
                    " tol=" + std::to_string(tol));
    }
  };
  probe(res.lastStep.T, 0.5, "slab t=0.5");
  // Mid-march field via the dense keyframe ring (stride 1): step 100 = t 0.25.
  const cp::TransientKeyframe* mid = nullptr;
  for (const auto& kf : res.keyframes)
    if (kf.stepIndex == 100) mid = &kf;
  ct::check(mid != nullptr, "slab: dense ring holds the mid keyframe");
  if (mid != nullptr) {
    std::vector<float> midT(mid->T.size());
    for (std::size_t i = 0; i < mid->T.size(); ++i) midT[i] = static_cast<float>(mid->T[i]);
    probe(midT, 0.25, "slab t=0.25");
  }

  // (c) per-step energy ledger: the discrete BE identity holds to CG accuracy every step.
  double worst = 0;
  for (std::size_t i = 1; i < res.energyLedger.size(); ++i)
    worst = std::max(worst, res.energyLedger[i].relError);
  ct::check(worst < 1e-5, "ledger: per-step BE energy identity (1e-5)",
            "worst relError = " + std::to_string(worst));
  // The ledger terms are physically sensible: net in ≈ stored (near-adiabatic boundary).
  const auto& led = res.energyLedger.back();
  ct::check(led.qInW > 799.0 && std::abs(led.qOutW) < 1.0, "ledger: qIn/qOut magnitudes");
}

// --------------------------------------------------------------------------------------------
// (d) steady-limit tie-back
// --------------------------------------------------------------------------------------------

void testSteadyTieBack() {
  // The E0 sample-plate rig (solvefor fixture shape) with a 100 → 340 W step at t = 0.
  cryo::PlateSimInput pin;
  pin.mesh = cp::generateSamplePlate();
  pin.voxelSize = 0.002;
  pin.material = {"copper", 390, 8960.0, 385.0};
  pin.hCoolant = 5000;
  pin.Tcoolant = 250;
  pin.wettedMode = cryo::WettedMode::InternalChannels;
  cryo::HeatSourceRect r;
  r.x = 0.015;
  r.y = 0.01;
  r.w = 0.026;
  r.d = 0.033;
  r.power = 340;
  r.label = "die";
  r.contactResistance = 20;
  pin.load.sources.push_back(r);

  cp::TransientInput in;
  in.plate = pin;
  in.profiles.push_back({"die", cp::stepProfile(100.0, 340.0, 0.0)});
  cp::TransientSpec spec;
  spec.durationS = 600.0;
  spec.step.dtMaxS = 2.0;
  const cp::TransientResult res = cp::runTransient(in, spec);
  ct::check(res.ok, "tieback: march ok", res.error.value_or(""));
  if (!res.ok) return;

  const cryo::PlateSimResult steady = cp::simulatePlate(pin, std::nullopt);
  ct::check(steady.ok, "tieback: steady oracle ok");
  ct::check(res.lastStep.T.size() == steady.T.size(), "tieback: field sizes match");
  double worst = 0;
  for (std::size_t i = 0; i < steady.T.size(); ++i) {
    const double a = static_cast<double>(res.lastStep.T[i]);
    const double b = static_cast<double>(steady.T[i]);
    if (std::isfinite(a) && std::isfinite(b)) worst = std::max(worst, std::abs(a - b));
    else
      ct::check(std::isfinite(a) == std::isfinite(b), "tieback: NaN mask matches");
  }
  // exp(−600/τ) is negligible for this rig; the residual floor is the CG tolerance. Pinned at
  // 5e-3 K on |ΔT|∞ (measured well below).
  ct::check(worst < 5e-3, "tieback: |T − steady|inf at t = 600 s",
            "worst = " + std::to_string(worst) + " K");
  ct::check(std::abs(res.lastStep.Tmax - steady.Tmax) < 5e-3, "tieback: Tmax matches steady");

  // A CONSTANT profile holds the steady seed exactly (the BE fixed point IS the steady field).
  // Tight CG stop so the hold check is not floored by the default tolerance (measured drift
  // 1.5e-5 K over 10 steps at tol 1e-6 — pure solver noise, not physics).
  cp::TransientInput hold;
  hold.plate = pin;
  hold.plate.tolerance = 1e-9;
  hold.profiles.push_back({"die", cp::constantProfile(340.0)});
  cp::TransientSpec holdSpec;
  holdSpec.durationS = 5.0;
  holdSpec.step.dtMaxS = 0.5;
  holdSpec.frames.keyframeStride = 1;  // final-step field in f64 (lastStep.T is f32 BY CONTRACT)
  const cp::TransientResult hres = cp::runTransient(hold, holdSpec);
  ct::check(hres.ok, "tieback: constant-profile march ok");
  if (hres.ok) {
    const auto& first = hres.keyframes.front().T;
    const auto& final_ = hres.keyframes.back().T;
    ct::check(hres.keyframes.back().stepIndex == 10, "tieback: dense ring reaches the final step");
    double drift = 0;
    for (std::size_t i = 0; i < final_.size(); ++i) {
      const double a = final_[i];
      const double b = first[i];
      if (std::isfinite(a) && std::isfinite(b)) drift = std::max(drift, std::abs(a - b));
    }
    ct::check(drift < 1e-6, "tieback: constant profile holds the steady seed (1e-6 K, f64)",
              "drift = " + std::to_string(drift) + " K");
  }
}

// --------------------------------------------------------------------------------------------
// (e) byte-replay across runs and thread counts (D-N5)
// --------------------------------------------------------------------------------------------

void compareResults(const cp::TransientResult& a, const cp::TransientResult& b,
                    const std::string& tag, bool compareFrames = true) {
  ct::check(a.ok == b.ok && a.cancelled == b.cancelled, tag + ": flags equal");
  ct::check(sameDoubles(a.timeS, b.timeS), tag + ": timeS byte-equal");
  ct::check(sameDoubles(a.TmaxK, b.TmaxK), tag + ": TmaxK byte-equal");
  ct::check(sameDoubles(a.TbaseAvgK, b.TbaseAvgK), tag + ": TbaseAvgK byte-equal");
  ct::check(sameDoubles(a.residual, b.residual), tag + ": residual byte-equal");
  bool ledger = a.energyLedger.size() == b.energyLedger.size();
  if (ledger && !a.energyLedger.empty())
    ledger = std::memcmp(a.energyLedger.data(), b.energyLedger.data(),
                         a.energyLedger.size() * sizeof(cp::TransientLedgerStep)) == 0;
  ct::check(ledger, tag + ": energy ledger byte-equal");
  bool tj = a.TjBySource.size() == b.TjBySource.size();
  for (std::size_t j = 0; tj && j < a.TjBySource.size(); ++j)
    tj = a.TjBySource[j].label == b.TjBySource[j].label &&
         sameDoubles(a.TjBySource[j].TjK, b.TjBySource[j].TjK);
  ct::check(tj, tag + ": TjBySource byte-equal");
  if (compareFrames) {
    bool frames = a.keyframes.size() == b.keyframes.size();
    for (std::size_t j = 0; frames && j < a.keyframes.size(); ++j)
      frames = a.keyframes[j].stepIndex == b.keyframes[j].stepIndex &&
               a.keyframes[j].tS == b.keyframes[j].tS &&
               sameDoubles(a.keyframes[j].T, b.keyframes[j].T);
    ct::check(frames, tag + ": keyframes byte-equal");
  }
  bool lastT = a.lastStep.T.size() == b.lastStep.T.size();
  if (lastT && !a.lastStep.T.empty())
    lastT = std::memcmp(a.lastStep.T.data(), b.lastStep.T.data(),
                        a.lastStep.T.size() * sizeof(float)) == 0;
  ct::check(lastT, tag + ": lastStep field byte-equal");
}

void testByteReplay() {
  const cp::TransientInput in = lumpedRig();
  const cp::TransientSpec spec = lumpedSpec();
  const cp::TransientResult r1 = cp::runTransient(in, spec, {}, std::nullopt, nullptr, 1);
  const cp::TransientResult r2 = cp::runTransient(in, spec, {}, std::nullopt, nullptr, 1);
  compareResults(r1, r2, "replay same-thread");
  const cp::TransientResult r4 = cp::runTransient(in, spec, {}, std::nullopt, nullptr, 4);
  compareResults(r1, r4, "replay thread-count 1 vs 4 (D-N5)");
}

// --------------------------------------------------------------------------------------------
// (f) keyframe re-march byte-equality
// --------------------------------------------------------------------------------------------

void testRemarch() {
  const cp::TransientInput in = lumpedRig();
  // Dense reference: every step is a keyframe.
  cp::TransientSpec dense = lumpedSpec();
  dense.frames.keyframeStride = 1;
  const cp::TransientResult ref = cp::runTransient(in, dense);
  ct::check(ref.ok && ref.keyframes.size() == 121, "remarch: dense ring complete",
            "frames = " + std::to_string(ref.keyframes.size()));
  // Sparse ring: a tiny byte budget (~4 frames of 125-cell fields).
  cp::TransientSpec sparse = lumpedSpec();
  sparse.frames.budgetBytes = 4400;
  const cp::TransientResult got = cp::runTransient(in, sparse);
  ct::check(got.ok, "remarch: sparse march ok");
  ct::check(got.keyframes.size() < 10, "remarch: ring actually decimated",
            "frames = " + std::to_string(got.keyframes.size()));
  // Series byte-equality (frames excluded — the rings differ BY DESIGN) witnesses that the
  // ring budget cannot change the march itself.
  compareResults(ref, got, "remarch dense-vs-sparse series", /*compareFrames=*/false);
  for (int64_t k : {int64_t{57}, int64_t{99}, int64_t{120}, int64_t{0}}) {
    const std::vector<double> field = cp::remarchFieldAtStep(in, sparse, got, k);
    ct::check(!field.empty(), "remarch: field produced at k=" + std::to_string(k));
    if (field.empty()) continue;
    const auto& refT = ref.keyframes[static_cast<std::size_t>(k)].T;
    ct::check(sameDoubles(field, refT),
              "remarch: byte-equal field at k=" + std::to_string(k));
  }
}

// --------------------------------------------------------------------------------------------
// (g) cancel-at-step-k partial result
// --------------------------------------------------------------------------------------------

void testCancel() {
  const cp::TransientInput in = lumpedRig();
  const cp::TransientSpec spec = lumpedSpec();
  int64_t calls = 0;
  const cp::TransientResult r = cp::runTransient(
      in, spec,
      [&](int64_t stepIndex, int64_t totalSteps, double, const cp::TransientStepScalars&) {
        calls++;
        ct::check(totalSteps == 120, "cancel: totalSteps reported");
        return stepIndex < 7;  // cancel AT step 7
      });
  ct::check(r.cancelled && r.ok, "cancel: cancelled flag, ok partial");
  ct::check(calls == 7, "cancel: callback stops the march", "calls = " + std::to_string(calls));
  ct::check(r.timeS.size() == 8, "cancel: series = seed + 7 completed steps",
            "got " + std::to_string(r.timeS.size()));
  ct::check(r.lastStep.ok, "cancel: lastStep finalized");
  ct::check(!r.keyframes.empty() && r.keyframes.front().stepIndex == 0,
            "cancel: seed keyframe retained");
  for (const auto& kf : r.keyframes)
    ct::check(kf.stepIndex <= 7, "cancel: no keyframe past the cancel step");
  // The partial result still re-marches.
  const std::vector<double> f = cp::remarchFieldAtStep(in, spec, r, 5);
  ct::check(!f.empty(), "cancel: partial result re-marches");
}

// --------------------------------------------------------------------------------------------
// E19 run window (P8): a SolveCancelled thrown by the backend's solve monitor inside a step or
// inside the seed. The monitor is armed from perStep (after step `armAfterStep` completed; 0 arms
// it before the seed) and throws at the `throwAtReport`-th finite report after that, so the
// throw lands inside a solve (report 1 is an iteration-0 report, report 3 is CG iteration 2 when
// that solve reaches it). Set-up polls (residual NaN) are not counted.
// --------------------------------------------------------------------------------------------

struct ArmedCancel {
  int64_t armAfterStep{0};
  int throwAtReport{3};
  bool armed{false};
  int reportsSinceArm{0};
  bool outOfMemory{false};  // throw std::bad_alloc instead: not a cancel, it must propagate
  int throws{0};
  int64_t throwIteration{-1};
  bool throwSolveStartedAfterArm{false};  // an iteration-0 report came after the arm, before it
  void onReport(const cryo::conduction::SolveIteration& r) {
    if (!armed || !std::isfinite(r.residual)) return;
    if (r.iteration == 0) throwSolveStartedAfterArm = true;
    if (++reportsSinceArm < throwAtReport) return;
    armed = false;
    ++throws;
    throwIteration = r.iteration;
    if (outOfMemory) throw std::bad_alloc();
    throw cryo::conduction::SolveCancelled{};
  }
};

std::unique_ptr<cryo::conduction::ConductionBackend> cpuBackend(int threads = 1) {
  return cryo::conduction::makeConductionBackend(cryo::conduction::BackendPreference::Cpu, threads);
}

// The scalar fields compareResults does not cover.
void compareSummary(const cp::TransientResult& a, const cp::TransientResult& b,
                    const std::string& tag) {
  ct::check(a.error == b.error, tag + ": error equal");
  ct::check(std::memcmp(&a.peakTjK, &b.peakTjK, sizeof(double)) == 0 &&
                a.peakTjStepIndex == b.peakTjStepIndex,
            tag + ": peak Tj and its step equal");
  bool codes = a.warnings.size() == b.warnings.size();
  for (std::size_t i = 0; codes && i < a.warnings.size(); ++i)
    codes = a.warnings[i].code == b.warnings[i].code && a.warnings[i].message == b.warnings[i].message;
  ct::check(codes, tag + ": warnings equal");
  ct::check(a.lastStep.ok == b.lastStep.ok &&
                std::memcmp(&a.lastStep.Tmax, &b.lastStep.Tmax, sizeof(double)) == 0 &&
                a.lastStep.iterations == b.lastStep.iterations,
            tag + ": lastStep summary equal");
}

// (a): the march stops inside step `armAfterStep + 1`; the result is the completed prefix, equal
// to a march whose perStep stops after step `armAfterStep`; then the SAME backend re-marches the
// last completed step from the seed and runs a full march, both equal to a fresh backend's.
void checkMidStepCancel(const cp::TransientInput& in, const cp::TransientSpec& spec,
                        int64_t armAfterStep, const std::string& tag) {
  const auto be = cpuBackend();
  ArmedCancel cancel;
  cancel.armAfterStep = armAfterStep;
  be->setSolveMonitor([&cancel](const cryo::conduction::SolveIteration& r) { cancel.onReport(r); });
  bool escaped = false;
  cp::TransientResult r;
  try {
    r = cp::runTransient(
        in, spec,
        [&cancel](int64_t step, int64_t, double, const cp::TransientStepScalars&) {
          if (step == cancel.armAfterStep) cancel.armed = true;
          return true;
        },
        {}, be.get());
  } catch (const cryo::conduction::SolveCancelled&) {
    escaped = true;
  }
  be->setSolveMonitor({});
  ct::check(!escaped, tag + ": the SolveCancelled does not escape runTransient");
  ct::check(cancel.throws == 1 && cancel.throwSolveStartedAfterArm && cancel.throwIteration >= 1,
            tag + ": the monitor threw once, inside a solve of the next step",
            "throws=" + std::to_string(cancel.throws) +
                " iteration=" + std::to_string(cancel.throwIteration));
  const auto expectedRows = static_cast<std::size_t>(armAfterStep + 1);
  ct::check(r.ok && r.cancelled && r.timeS.size() == expectedRows,
            tag + ": ok, cancelled, the seed and the completed steps only",
            "rows=" + std::to_string(r.timeS.size()));
  for (const auto& kf : r.keyframes)
    ct::check(kf.stepIndex <= armAfterStep, tag + ": no keyframe of the cancelled step");
  const cp::TransientResult byPerStep = cp::runTransient(
      in, spec,
      [armAfterStep](int64_t step, int64_t, double, const cp::TransientStepScalars&) {
        return step < armAfterStep;
      },
      {}, cpuBackend().get());
  compareResults(r, byPerStep, tag + " vs a perStep cancel after step " +
                                   std::to_string(armAfterStep));
  compareSummary(r, byPerStep, tag + " vs a perStep cancel");
  // The same backend after the cancel, with no release: a re-march of the last completed step
  // from the seed (its solves run on this backend), then a whole uncancelled march.
  cp::TransientResult seedOnly = r;
  seedOnly.keyframes.resize(1);
  const std::vector<double> again = cp::remarchFieldAtStep(in, spec, seedOnly, armAfterStep, {}, be.get());
  const std::vector<double> fresh = cp::remarchFieldAtStep(in, spec, seedOnly, armAfterStep, {}, cpuBackend().get());
  ct::check(!again.empty() && sameDoubles(again, fresh),
            tag + ": the same backend re-marches the last completed step byte-equal to a fresh one");
  if (!r.keyframes.empty() && r.keyframes.back().stepIndex == armAfterStep)
    ct::check(sameDoubles(again, r.keyframes.back().T),
              tag + ": the re-march equals the partial's own keyframe");
  const cp::TransientResult full = cp::runTransient(in, spec, {}, {}, be.get());
  const cp::TransientResult fullFresh = cp::runTransient(in, spec, {}, {}, cpuBackend().get());
  ct::check(full.ok && !full.cancelled, tag + ": the same backend then marches to the end");
  compareResults(full, fullFresh, tag + ": a march on the same backend vs a fresh backend");
  compareSummary(full, fullFresh, tag + ": a march on the same backend vs a fresh backend");
}

void testMidStepCancel() {
  // E0 lumped rig, tight tolerance so every step solve runs several CG iterations.
  cp::TransientInput lumped = lumpedRig();
  lumped.plate.tolerance = 1e-10;
  cp::TransientSpec spec = lumpedSpec(2.0, 0.25);
  spec.frames.keyframeStride = 1;
  checkMidStepCancel(lumped, spec, 2, "mid-step cancel (E0)");
  // Detailed water with a TEC: the throw unwinds out of runSinglePhaseChannels.
  cp::TransientSpec waterSpec = lumpedSpec(2, .5);
  waterSpec.frames.keyframeStride = 1;
  checkMidStepCancel(waterRig(true), waterSpec, 1, "mid-step cancel (water + TEC)");
}

// (b): a throw inside the seed gives the set-up cancel's shape; the backend then marches.
void testSeedCancel() {
  for (const bool water : {false, true}) {
    const std::string tag = water ? "seed cancel (water + TEC)" : "seed cancel (E0)";
    const cp::TransientInput in = water ? waterRig(true) : lumpedRig();
    const cp::TransientSpec spec = water ? lumpedSpec(2, .5) : lumpedSpec(2.0, 0.25);
    const auto be = cpuBackend();
    ArmedCancel cancel;
    cancel.armed = true;
    cancel.throwAtReport = 2;  // CG iteration 1 of the seed's first solve
    be->setSolveMonitor([&cancel](const cryo::conduction::SolveIteration& r) { cancel.onReport(r); });
    bool escaped = false;
    bool perStepCalled = false;
    cp::TransientResult r;
    try {
      r = cp::runTransient(in, spec,
                           [&perStepCalled](int64_t, int64_t, double, const cp::TransientStepScalars&) {
                             perStepCalled = true;
                             return true;
                           },
                           {}, be.get());
    } catch (const cryo::conduction::SolveCancelled&) {
      escaped = true;
    }
    be->setSolveMonitor({});
    ct::check(!escaped && cancel.throws == 1 && !perStepCalled,
              tag + ": the throw stays inside runTransient and no step ran");
    cp::TransientResult setup;
    setup.ok = true;
    setup.cancelled = true;
    setup.peakTjK = std::numeric_limits<double>::quiet_NaN();
    ct::check(r.ok && r.cancelled && r.timeS.empty() && r.keyframes.empty() && r.warnings.empty() &&
                  !r.error.has_value() && r.TjBySource.empty() && r.lastStep.T.empty(),
              tag + ": ok, cancelled, an empty series");
    compareResults(r, setup, tag + " vs the set-up cancel shape");
    compareSummary(r, setup, tag + " vs the set-up cancel shape");
    const cp::TransientResult full = cp::runTransient(in, spec, {}, {}, be.get());
    const cp::TransientResult fullFresh = cp::runTransient(in, spec, {}, {}, cpuBackend().get());
    ct::check(full.ok && !full.cancelled && !full.timeS.empty(), tag + ": the same backend then marches");
    compareResults(full, fullFresh, tag + ": the same backend vs a fresh backend");
  }
}

// Only a SolveCancelled is a cancel: a std::bad_alloc thrown inside the seed or a step still
// leaves runTransient (the worker's lane turns it into its out-of-memory result).
void testOutOfMemoryIsNotACancel() {
  for (const int64_t armAfterStep : {int64_t{-1}, int64_t{2}}) {
    const std::string tag = armAfterStep < 0 ? "bad_alloc in the seed" : "bad_alloc in a step";
    const auto be = cpuBackend();
    ArmedCancel oom;
    oom.outOfMemory = true;
    oom.armed = armAfterStep < 0;
    oom.armAfterStep = armAfterStep;
    be->setSolveMonitor([&oom](const cryo::conduction::SolveIteration& r) { oom.onReport(r); });
    bool propagated = false;
    try {
      (void)cp::runTransient(
          lumpedRig(), lumpedSpec(2.0, 0.25),
          [&oom](int64_t step, int64_t, double, const cp::TransientStepScalars&) {
            if (step == oom.armAfterStep) oom.armed = true;
            return true;
          },
          {}, be.get());
    } catch (const std::bad_alloc&) {
      propagated = true;
    }
    be->setSolveMonitor({});
    ct::check(oom.throws == 1 && propagated, tag + ": propagates out of runTransient");
  }
  // Inside the loop only the step's solves are a cancel point: perStep is not, so a
  // SolveCancelled it throws (a contract breach; the worker's onStep never throws) is not taken
  // for a cancel of the step.
  bool propagated = false;
  try {
    (void)cp::runTransient(lumpedRig(), lumpedSpec(2.0, 0.25),
                           [](int64_t step, int64_t, double, const cp::TransientStepScalars&) -> bool {
                             if (step == 2) throw cryo::conduction::SolveCancelled{};
                             return true;
                           });
  } catch (const cryo::conduction::SolveCancelled&) {
    propagated = true;
  }
  ct::check(propagated, "a SolveCancelled thrown by perStep is not caught as a step cancel");
}

// remarchFieldAtStep: a throw inside the re-march's steps answers with the empty shape.
void testRemarchCancel() {
  const cp::TransientInput in = lumpedRig();
  const cp::TransientSpec spec = lumpedSpec(2.0, 0.25);
  const cp::TransientResult r = cp::runTransient(in, spec);
  cp::TransientResult seedOnly = r;
  seedOnly.keyframes.resize(1);
  const auto be = cpuBackend();
  ArmedCancel cancel;
  cancel.armed = true;
  cancel.throwAtReport = 4;  // after the re-march's seed (its first solve)
  be->setSolveMonitor([&cancel](const cryo::conduction::SolveIteration& rep) { cancel.onReport(rep); });
  bool escaped = false;
  bool returned = false;
  std::vector<double> field{1.0};
  try {
    field = cp::remarchFieldAtStep(in, spec, seedOnly, 5, {}, be.get());
    returned = true;
  } catch (const cryo::conduction::SolveCancelled&) {
    escaped = true;
  }
  be->setSolveMonitor({});
  ct::check(returned && !escaped && cancel.throws == 1 && field.empty(),
            "remarch cancel: a SolveCancelled inside the re-march returns the empty field");
  const std::vector<double> after = cp::remarchFieldAtStep(in, spec, seedOnly, 5, {}, be.get());
  const std::vector<double> fresh = cp::remarchFieldAtStep(in, spec, seedOnly, 5);
  ct::check(!after.empty() && sameDoubles(after, fresh),
            "remarch cancel: the same backend then re-marches byte-equal to a fresh one");
}

// E19 run window (P9): the cancel predicate inside the march's plate preparation. runTransient
// polls `cancelled` first inside voxelize; a true answer there is a set-up cancel (ok,
// cancelled, empty series), nothing escapes. remarchFieldAtStep polls it once on entry, then
// inside the preparation; a true answer there returns the empty field. Never true: the march and
// the re-march are byte-identical to the runs without a predicate.
struct PrepCancel {
  int64_t calls{0};
  int64_t trueAt{0};  // 0: never
  std::function<bool()> predicate() {
    return [this] { return trueAt > 0 && ++calls >= trueAt; };
  }
  std::function<bool()> counting() {
    return [this] { ++calls; return false; };
  }
};

void testPrepCancel() {
  const cp::TransientInput in = lumpedRig();
  const cp::TransientSpec spec = lumpedSpec(2.0, 0.25);
  const cp::TransientResult plain = cp::runTransient(in, spec);

  PrepCancel never;
  const cp::TransientResult polled =
      cp::runTransient(in, spec, {}, std::nullopt, nullptr, 0, nullptr, never.counting());
  compareResults(plain, polled, "prep cancel: a never-true predicate (runTransient)");
  ct::check(never.calls > 0, "prep cancel: runTransient polls the predicate");

  PrepCancel first;
  first.trueAt = 1;
  int64_t steps = 0;
  bool escaped = false;
  cp::TransientResult stopped;
  try {
    stopped = cp::runTransient(
        in, spec,
        [&steps](int64_t, int64_t, double, const cp::TransientStepScalars&) {
          ++steps;
          return true;
        },
        std::nullopt, nullptr, 0, nullptr, first.predicate());
  } catch (const cryo::conduction::SolveCancelled&) {
    escaped = true;
  }
  ct::check(!escaped && stopped.ok && stopped.cancelled && stopped.timeS.empty() && steps == 0 &&
                first.calls == 1,
            "prep cancel: a true answer at the first poll (inside voxelize) is a set-up cancel",
            "calls=" + std::to_string(first.calls) + " rows=" + std::to_string(stopped.timeS.size()));

  // Only the seed keyframe kept, so step 3 is re-marched (with all keyframes it is a lookup).
  cp::TransientResult seedOnly = plain;
  seedOnly.keyframes.resize(1);
  PrepCancel neverRemarch;
  const std::vector<double> field = cp::remarchFieldAtStep(in, spec, seedOnly, 3);
  const std::vector<double> fieldPolled =
      cp::remarchFieldAtStep(in, spec, seedOnly, 3, {}, nullptr, 0, neverRemarch.counting());
  ct::check(!field.empty() && sameDoubles(field, fieldPolled) && neverRemarch.calls > 1,
            "prep cancel: a never-true predicate leaves the re-marched field byte-identical");

  // (f) The scrub lane's predicate turning true during the re-march's preparation: poll 1 is
  // remarchFieldAtStep's entry check, poll 2 the first one inside voxelize.
  PrepCancel second;
  second.trueAt = 2;
  bool remarchEscaped = false;
  std::vector<double> stoppedField{1.0};
  try {
    stoppedField = cp::remarchFieldAtStep(in, spec, seedOnly, 3, {}, nullptr, 0, second.predicate());
  } catch (const cryo::conduction::SolveCancelled&) {
    remarchEscaped = true;
  }
  ct::check(!remarchEscaped && stoppedField.empty() && second.calls == 2,
            "prep cancel: (f) a true answer inside the re-march's preparation returns the empty "
            "field and nothing escapes",
            "calls=" + std::to_string(second.calls));
}

// solveWaterStep's args restorer: after a SolveCancelled unwinds out of the step's water solve,
// the march-owned args no longer point at the step's TecFold or hold its Tⁿ.
void testWaterArgsRestoredOnCancel() {
  namespace td = cryo::plate::transient_detail;
  const cp::TransientInput in = waterRig(true);
  const std::function<void(double, const std::string&)> noProgress = [](double, const std::string&) {};
  const cryo::plate::simprep::PreparedPlate prep =
      cryo::plate::simprep::preparePlate(in.plate, std::nullopt, noProgress);
  ct::check(!prep.refusal.has_value() && !prep.tecTracks.empty(),
            "water args: the water + TEC rig prepares with a TEC track");
  if (prep.refusal.has_value() || prep.tecTracks.empty()) return;
  const auto be = cpuBackend();
  cryo::plate::SinglePhaseCoupleArgs args;
  args.input = in.plate;
  args.grid = prep.grid();
  args.table = *in.liquidTable;
  args.backend = be.get();
  args.threadCount = 1;
  args.solidMask = cryo::conduction::freezeMask(std::vector<std::uint8_t>(prep.grid().solid));
  args.requireConvergence = true;
  const std::vector<const cp::PowerProfile*> profiles(prep.loadTracks.size(), nullptr);
  td::StepOutcome seed = td::solveWaterStep(args, prep, profiles, 0, 0, nullptr);
  ct::check(seed.sol.ok && args.tecFold == nullptr && !args.prevT,
            "water args: a completed water solve leaves no TecFold pointer and no Tⁿ");
  if (!seed.sol.ok) return;
  args.rhoCp = 8960.0 * 385.0;
  const auto prevT = cryo::conduction::freezeField(std::move(seed.sol.T));
  ArmedCancel cancel;
  cancel.armed = true;
  be->setSolveMonitor([&cancel](const cryo::conduction::SolveIteration& r) { cancel.onReport(r); });
  bool threw = false;
  try {
    (void)td::solveWaterStep(args, prep, profiles, 0.5, 0.5, prevT);
  } catch (const cryo::conduction::SolveCancelled&) {
    threw = true;
  }
  be->setSolveMonitor({});
  ct::check(threw, "water args: the monitor's SolveCancelled leaves solveWaterStep");
  ct::check(args.tecFold == nullptr,
            "water args: after the cancel args.tecFold does not point at the destroyed TecFold");
  ct::check(!args.prevT && prevT.use_count() == 1,
            "water args: after the cancel args.prevT no longer holds the step's Tⁿ");
}

// --------------------------------------------------------------------------------------------
// Readouts: junction limit crossing on the heat-up rig
// --------------------------------------------------------------------------------------------

void testLimitReadouts() {
  // Heat-up: seed cold (0 W), step to 5 W; the lumped block rises toward Tf + 50 K.
  cp::TransientInput in = lumpedRig();
  in.profiles.clear();
  in.profiles.push_back({"block", cp::stepProfile(0.0, 5.0, 0.0)});
  cp::TransientSpec spec = lumpedSpec(60.0, 0.25);
  spec.junctionLimitK = 325.0;  // half the 50 K rise ⇒ crossed near t = τ·ln 2
  const cp::TransientResult r = cp::runTransient(in, spec);
  ct::check(r.ok, "limit: march ok");
  if (!r.ok) return;
  ct::check(r.timeToLimitS.has_value(), "limit: timeToLimitS present");
  if (r.timeToLimitS.has_value()) {
    const double tau = 34.496;
    const double expect = tau * std::log(2.0);  // continuous lumped estimate ≈ 23.9 s
    // The PEAK-anchored Tj crosses slightly before the lumped-mean estimate (the loaded base
    // runs ~Bi·ΔT hotter); 10% brackets that plus the BE dt error.
    ct::check(std::abs(*r.timeToLimitS - expect) < 0.10 * expect,
              "limit: crossing near τ·ln2 (10%)",
              "got " + std::to_string(*r.timeToLimitS) + " expect " + std::to_string(expect));
  }
  ct::check(r.timeAboveLimitS.has_value(), "limit: timeAboveLimitS present");
  if (r.timeAboveLimitS.has_value() && r.timeToLimitS.has_value())
    ct::check(std::abs((60.0 - *r.timeToLimitS) - *r.timeAboveLimitS) < 0.3,
              "limit: timeAbove ≈ duration − timeToLimit (monotone rise)");
  ct::check(std::isfinite(r.peakTjK) && r.peakTjK > 325.0, "limit: peakTjK above the limit");
  ct::check(!r.timeToCHFS.has_value(), "limit: no CHF readout on a non-pool rig");
  // The seed of a 0 W profile is the cold plate — timeToLimit 0 sanity on a low limit.
  cp::TransientSpec low = spec;
  low.junctionLimitK = 299.0;
  const cp::TransientResult r2 = cp::runTransient(in, low);
  ct::check(r2.ok && r2.timeToLimitS.has_value() && *r2.timeToLimitS == 0.0,
            "limit: seed already above ⇒ timeToLimitS = 0");
}

// ============================================================================================
// E9/β — dynamic pool (D-E9β-1..10). COOLPROP-FREE: the flooded rig runs on a hand-built
// synthetic (but physically plausible, monotone) SatTable, exactly as the module goldens
// inject fake interpolators; the cycle hook is a deterministic stub. The REAL CoolProp cycle
// path is gated by cryostudio::transient_cli + the coupled quasi-static consistency ctest.
// ============================================================================================

// Pseudo-R134a saturation table over [100, 800] kPa (33 knots): monotone Tsat(ln P), ideal-gas
// vapor density, gently falling hfg — every column the pool model reads is plausible.
cryo::SatTable synthTable(double pLo = 1.0e5, double pHi = 8.0e5, int knots = 33) {
  cryo::SatTable t;
  t.fluid = "SYNTH";
  t.Pcrit = 4.06e6;
  t.Tcrit = 374.2;
  t.molarMass = 0.102;  // kg/mol
  for (int i = 0; i < knots; ++i) {
    const double P = pLo + (pHi - pLo) * static_cast<double>(i) / (knots - 1);
    const double Tsat = 247.0 + 26.0 * std::log(P / 2.0e5);
    t.P.push_back(P);
    t.Tbubble.push_back(Tsat);
    t.Tdew.push_back(Tsat);
    const double hF = 200000.0 + 1300.0 * (Tsat - 247.0);
    t.hF.push_back(hF);
    t.hG.push_back(hF + (198000.0 - 40.0 * (Tsat - 247.0)));
    t.rhoF.push_back(1350.0 - 3.0 * (Tsat - 247.0));
    t.rhoG.push_back(P * 0.102 / (8.314 * Tsat));
    t.muF.push_back(3.0e-4);
    t.muG.push_back(1.1e-5);
    t.kF.push_back(0.095);
    t.kG.push_back(0.011);
    t.cpF.push_back(1350.0);
    t.cpG.push_back(900.0);
    t.sigma.push_back(0.012);
  }
  return t;
}

// The sample-plate flooded rig (the plate-flooded golden's shape at a coarser voxel), with a
// constant profile at `powerW` unless the caller replaces it.
cp::TransientInput pooledRig(double powerW) {
  cp::TransientInput in;
  in.plate.mesh = cp::generateSamplePlate();
  in.plate.voxelSize = 0.002;
  in.plate.material = {"copper", 390, 8960.0, 385.0};
  in.plate.hCoolant = 5000;   // unused in flooded mode
  in.plate.Tcoolant = 250;    // unused in flooded mode
  in.plate.wettedMode = cryo::WettedMode::FloodedPool;
  in.plate.floodLevel = 0.5;
  in.plate.floodVaporH = 40;
  cryo::FloodedPoolSpec pool;
  pool.refrigerant = "SYNTH";
  pool.pressure = 350000.0;
  in.plate.flooded = pool;
  cryo::HeatSourceRect r;
  r.x = 0.01;
  r.y = 0.01;
  r.w = 0.04;
  r.d = 0.04;
  r.power = powerW;
  r.label = "die";
  in.plate.load.sources.push_back(r);
  in.profiles.push_back({"die", cp::constantProfile(powerW)});
  return in;
}

cp::TransientSpec dynSpec(double durationS, double dtMaxS, int64_t macroK) {
  cp::TransientSpec spec;
  spec.durationS = durationS;
  spec.step.dtMaxS = dtMaxS;
  spec.pool.posture = cp::PoolPosture::Dynamic;
  spec.pool.macroStepK = macroK;
  return spec;
}

bool poolSeriesWellFormed(const cp::TransientResult& r) {
  const std::size_t n = r.timeS.size();
  return r.poolPressurePa.size() == n && r.poolTsatK.size() == n &&
         r.poolLiquidMassKg.size() == n && r.poolLevelFraction.size() == n &&
         r.poolQpoolW.size() == n && r.poolQevapPumpedW.size() == n;
}

void testPoolRefusals() {
  // Dynamic posture on a non-pool rig refuses loudly (D-E9β-1).
  cp::TransientInput e0 = lumpedRig();
  cp::TransientSpec spec = lumpedSpec(2.0, 0.5);
  spec.pool.posture = cp::PoolPosture::Dynamic;
  const cp::TransientResult r = cp::runTransient(e0, spec);
  ct::check(!r.ok && hasCode(r.warnings, "TRANSIENT_BAD_SPEC"),
            "pool: dynamic + E0 rig refuses TRANSIENT_BAD_SPEC");
  // macroStepK < 1 refuses.
  cp::TransientInput pl = pooledRig(60.0);
  cp::TransientSpec bad = dynSpec(2.0, 0.5, 0);
  const cp::TransientResult r2 = cp::runTransient(pl, bad, {}, synthTable());
  ct::check(!r2.ok && hasCode(r2.warnings, "TRANSIENT_BAD_SPEC"),
            "pool: macroStepK 0 refuses TRANSIENT_BAD_SPEC");
  // FROZEN posture on the same pool rig carries NO pool series (present-IFF).
  cp::TransientSpec frozen;
  frozen.durationS = 2.0;
  frozen.step.dtMaxS = 0.5;
  const cp::TransientResult rf = cp::runTransient(pl, frozen, {}, synthTable());
  ct::check(rf.ok, "pool: frozen posture on the pool rig marches");
  ct::check(rf.poolPressurePa.empty() && !rf.poolBoilOffKg.has_value(),
            "pool: frozen posture carries NO pool series/readouts (present-IFF)");
}

void testPoolSealedDynamics() {
  // Sealed vessel (no hook): plate heat pressurizes the pool and boils inventory off. The
  // mass ledger closes exactly by construction (m tracked as m0 − Σ ṁ·Δτ); externally we pin
  // the physical direction + the latent-share bound. The sample-plate pool is a few mL, so a
  // sealed 10 W drive pressurizes on the ~100 kPa/s scale — the horizon stays inside the table.
  const cp::TransientInput in = pooledRig(10.0);
  const cp::TransientSpec spec = dynSpec(1.0, 0.1, 4);  // 10 steps, boundaries 4/8/10
  const cp::TransientResult r = cp::runTransient(in, spec, {}, synthTable());
  ct::check(r.ok, "pool sealed: march ok", r.error.value_or(""));
  if (!r.ok) return;
  ct::check(poolSeriesWellFormed(r), "pool sealed: series 1:1 with timeS");
  ct::check(hasCode(r.warnings, "TRANSIENT_POOL_NO_CYCLE"),
            "pool sealed: TRANSIENT_POOL_NO_CYCLE badged");
  // Pressure/Tsat climb monotonically and pressure advances at every dt-bounded schedule step;
  // K=4 must not hold state for four rows and release it as a sawtooth jump.
  bool pMono = true, pEveryStep = true, mMono = true;
  for (std::size_t i = 1; i < r.poolPressurePa.size(); ++i) {
    pMono = pMono && r.poolPressurePa[i] >= r.poolPressurePa[i - 1];
    pEveryStep = pEveryStep && r.poolPressurePa[i] > r.poolPressurePa[i - 1];
    mMono = mMono && r.poolLiquidMassKg[i] <= r.poolLiquidMassKg[i - 1];
  }
  ct::check(pMono && r.poolPressurePa.back() > r.poolPressurePa.front(),
            "pool sealed: pressure climbs under net heating");
  ct::check(r.poolTsatK.back() > r.poolTsatK.front(), "pool sealed: Tsat climbs with pressure");
  ct::check(pEveryStep, "pool sealed: K does not hold pressure between cycle refreshes");
  ct::check(mMono, "pool sealed: liquid inventory never rises (sealed, heating)");
  ct::check(r.poolBoilOffKg.has_value() && *r.poolBoilOffKg > 0,
            "pool sealed: net boil-off positive");
  ct::check(r.poolPeakPressurePa.has_value() &&
                *r.poolPeakPressurePa >= r.poolPressurePa.back(),
            "pool sealed: peak pressure covers the final schedule-step update");
  // Latent-share sanity (gate a): 0 < boilOff < ∫Q_net dt / min(hfg) — the latent share
  // cannot exceed the whole net energy (the rest warms the inventory along the sat line).
  double eNetJ = 0;
  for (std::size_t i = 1; i < r.timeS.size(); ++i)
    eNetJ += r.poolQpoolW[i] * (r.timeS[i] - r.timeS[i - 1]);
  const double hfgFloor = 150000.0;  // synthetic hfg stays well above this
  ct::check(*r.poolBoilOffKg < eNetJ / hfgFloor,
            "pool sealed: boil-off bounded by the net latent budget");
  // Endpoint rows include the final update, so visible inventory loss closes to total boil-off.
  ct::check(std::abs((r.poolLiquidMassKg.front() - r.poolLiquidMassKg.back()) -
                     *r.poolBoilOffKg) <= 1e-15,
            "pool sealed: endpoint inventory drop closes to the boil-off ledger");
  ct::check(!r.loopCapacityW.has_value() && !r.poolCapacityExceededDurationS.has_value(),
            "pool sealed: no capacity readouts without a cycle");
}

void testPoolEnergyLedgerUnconditional() {
  // F-1 (β+γ review, MAJOR): the pool energy books are computed and surfaced on EVERY
  // dynamic march — β included (they were γ-gated, leaving flagship β numbers with open
  // books and no readout). Frozen marches stay absent (present-IFF).
  const std::optional<cryo::SatTable> table = synthTable();
  cp::TransientInput in = pooledRig(10.0);
  const cp::TransientResult r = cp::runTransient(in, dynSpec(1.0, 0.1, 4), {}, table);
  ct::check(r.ok, "pool ledger: beta march ok", r.error.value_or(""));
  if (!r.ok) return;
  ct::check(r.poolLatentJ.has_value() && r.poolSensibleJ.has_value() &&
                r.poolWallSensibleJ.has_value() && r.poolEnergyDefectJ.has_value() &&
                r.poolAbsNetJ.has_value(),
            "pool ledger: books present on a beta march (unconditional)");
  ct::check(*r.poolWallSensibleJ == 0.0,
            "pool ledger: wall share identically 0 off-gamma (mirrors the march's C_eff)");
  ct::check(*r.poolAbsNetJ > 0.0, "pool ledger: |Q_net| integral positive under net heating");
  // Reservoir identity re-derived from the series (the gamma gate-b construction, now beta):
  // latent + sensible + wall + defect == Σ (q_pool − Q_pump)·dt, summation tolerance only.
  double eNet = 0.0, eAbs = 0.0;
  for (std::size_t i = 1; i < r.timeS.size(); ++i) {
    const double dt = r.timeS[i] - r.timeS[i - 1];
    eNet += (r.poolQpoolW[i] - r.poolQevapPumpedW[i]) * dt;
    eAbs += std::abs(r.poolQpoolW[i] - r.poolQevapPumpedW[i]) * dt;
  }
  const double sum = *r.poolLatentJ + *r.poolSensibleJ + *r.poolWallSensibleJ +
                     *r.poolEnergyDefectJ;
  ct::check(std::abs(sum - eNet) <= 1e-6 * std::max(std::abs(eNet), 1.0),
            "pool ledger: reservoir identity closes against the series",
            "sum=" + std::to_string(sum) + " eNet=" + std::to_string(eNet));
  ct::check(std::abs(*r.poolAbsNetJ - eAbs) <= 1e-6 * std::max(eAbs, 1.0),
            "pool ledger: absNet matches the series reconstruction",
            "absNet=" + std::to_string(*r.poolAbsNetJ) + " eAbs=" + std::to_string(eAbs));
  // Badge coherence: TRANSIENT_POOL_STABILIZED present IFF the accumulated defect fraction
  // crosses the stated 25% threshold (the message is the readout — dumps carry no warnings).
  const bool overThreshold = std::abs(*r.poolEnergyDefectJ) > 0.25 * *r.poolAbsNetJ;
  ct::check(hasCode(r.warnings, "TRANSIENT_POOL_STABILIZED") == overThreshold,
            "pool ledger: STABILIZED badge tracks the 25% threshold",
            "defect=" + std::to_string(*r.poolEnergyDefectJ) +
                " absNet=" + std::to_string(*r.poolAbsNetJ));
  // Frozen marches carry NONE of it (present-IFF discipline).
  cp::TransientSpec frozen;
  frozen.durationS = 1.0;
  frozen.step.dtMaxS = 0.25;
  const cp::TransientResult rf = cp::runTransient(in, frozen, {}, table);
  ct::check(rf.ok && !rf.poolLatentJ.has_value() && !rf.poolSensibleJ.has_value() &&
                !rf.poolEnergyDefectJ.has_value() && !rf.poolAbsNetJ.has_value() &&
                !hasCode(rf.warnings, "TRANSIENT_POOL_STABILIZED") &&
                !hasCode(rf.warnings, "TRANSIENT_POOL_SLEW_LIMITED"),
            "pool ledger: frozen march carries no books, no badges (present-IFF)");
  // On a gamma march the gamma* ledger mirrors the pool* ledger BITWISE (one accumulator).
  cp::TransientSpec gs = dynSpec(1.0, 0.1, 4);  // gammaSpec() is declared further down
  gs.gamma.enabled = true;
  const cp::TransientResult g = cp::runTransient(in, gs, {}, table);
  ct::check(g.ok, "pool ledger: gamma march ok", g.error.value_or(""));
  if (g.ok) {
    ct::check(g.poolLatentJ == g.gammaLatentJ && g.poolSensibleJ == g.gammaPoolSensibleJ &&
                  g.poolWallSensibleJ == g.gammaWallSensibleJ &&
                  g.poolEnergyDefectJ == g.gammaDefectJ,
              "pool ledger: gamma mirrors the unconditional books bitwise");
  }
}

void testPoolEquilibriumStub() {
  // A stub loop that pumps EXACTLY the plate duty at any suction: Q_net ≈ 0 (CG-floor level),
  // so the pool holds its seed state — the engine-level quasi-static consistency check (the
  // CoolProp-backed v0.6 anchor rides the coupled ctest).
  const double A = 60.0;
  const cp::TransientInput in = pooledRig(A);
  const cp::TransientSpec spec = dynSpec(2.0, 0.25, 4);
  cp::PoolDynamics dyn;
  dyn.cycleEval = [A](double, double) {
    cp::PoolCycleEval ev;
    ev.ok = true;
    ev.QevapW = A;
    ev.mdotKgS = 0.005;
    return ev;
  };
  const cp::TransientResult r = cp::runTransient(in, spec, {}, synthTable(), nullptr, 0, &dyn);
  ct::check(r.ok, "pool equilibrium: march ok", r.error.value_or(""));
  if (!r.ok) return;
  ct::check(!hasCode(r.warnings, "TRANSIENT_POOL_NO_CYCLE"),
            "pool equilibrium: no sealed-vessel badge with a hook");
  const double P0 = r.poolPressurePa.front();
  const double Pend = r.poolPressurePa.back();
  ct::check(std::abs(Pend - P0) < 0.01 * P0,
            "pool equilibrium: Q_pump == Q_pool holds the pool state (<1% drift)",
            "P0 = " + std::to_string(P0) + " Pend = " + std::to_string(Pend));
  ct::check(std::abs(*r.poolBoilOffKg) < 0.02 * r.poolLiquidMassKg.front(),
            "pool equilibrium: negligible net boil-off at balance");
}

void testPoolCycleCadenceAndKConvergence() {
  const std::optional<cryo::SatTable> table = synthTable();
  const cp::TransientInput in = pooledRig(10.0);

  // A state-independent hook makes K a pure performance knob. K=1 and K=4 must therefore
  // produce identical physical trajectories while invoking the expensive hook at different
  // cadences. The terminal schedule node is not evaluated because it has no future interval.
  const auto runConstant = [&](int64_t K, int& calls) {
    cp::PoolDynamics dyn;
    dyn.cycleEval = [&calls](double, double) {
      calls++;
      cp::PoolCycleEval ev;
      ev.ok = true;
      ev.QevapW = 3.0;
      ev.mdotKgS = 0.002;
      return ev;
    };
    return cp::runTransient(in, dynSpec(1.0, 0.1, K), {}, table, nullptr, 0, &dyn);
  };
  int callsK1 = 0, callsK4 = 0;
  const cp::TransientResult k1 = runConstant(1, callsK1);
  const cp::TransientResult k4 = runConstant(4, callsK4);
  ct::check(k1.ok && k4.ok, "pool cadence: K=1/K=4 marches ok",
            k1.error.value_or("") + " / " + k4.error.value_or(""));
  if (!k1.ok || !k4.ok) return;
  const int nSteps = static_cast<int>(k1.timeS.size()) - 1;
  ct::check(callsK1 == nSteps && callsK4 == 1 + (nSteps - 1) / 4,
            "pool cadence: hook calls are seed plus nonterminal K boundaries",
            "K1=" + std::to_string(callsK1) + " K4=" + std::to_string(callsK4));
  ct::check(sameDoubles(k1.poolPressurePa, k4.poolPressurePa) &&
                sameDoubles(k1.poolLiquidMassKg, k4.poolLiquidMassKg) &&
                sameDoubles(k1.poolLevelFraction, k4.poolLevelFraction),
            "pool cadence: a constant cycle sample makes K trajectories bitwise equal");

  // Forced profile nodes refresh even when K is larger than the whole schedule.
  cp::TransientInput forced = pooledRig(10.0);
  forced.profiles.clear();
  forced.profiles.push_back({"die", cp::stepProfile(10.0, 20.0, 0.35)});
  int forcedCalls = 0;
  cp::PoolDynamics forcedDyn;
  forcedDyn.cycleEval = [&forcedCalls](double, double) {
    forcedCalls++;
    return cp::PoolCycleEval{true, 3.0, 0.002};
  };
  const cp::TransientResult forcedResult =
      cp::runTransient(forced, dynSpec(0.9, 0.1, 100), {}, table, nullptr, 0, &forcedDyn);
  ct::check(forcedResult.ok && forcedCalls == 2,
            "pool cadence: seed plus one nonterminal forced node refreshes the cycle",
            "calls=" + std::to_string(forcedCalls));

  // With a pressure-dependent hook, cadence legitimately changes the held cycle sample. Compare
  // trajectories numerically: K=2 should converge toward the K=1 reference and K=5 must remain
  // close, rather than demanding byte equality between different sampling schemes.
  const auto runSloped = [&](int64_t K) {
    cp::PoolDynamics dyn;
    dyn.cycleEval = [](double P, double) {
      cp::PoolCycleEval ev;
      ev.ok = true;
      ev.QevapW = 3.0 + (P - 350000.0) * 2e-5;
      ev.mdotKgS = 0.002 + (P - 350000.0) * 1e-10;
      return ev;
    };
    return cp::runTransient(in, dynSpec(1.0, 0.05, K), {}, table, nullptr, 0, &dyn);
  };
  const cp::TransientResult ref = runSloped(1);
  const cp::TransientResult k2 = runSloped(2);
  const cp::TransientResult k5 = runSloped(5);
  ct::check(ref.ok && k2.ok && k5.ok, "pool cadence convergence: marches ok");
  if (ref.ok && k2.ok && k5.ok) {
    const auto maxRel = [](const std::vector<double>& a, const std::vector<double>& b) {
      double worst = 0.0;
      for (std::size_t i = 0; i < a.size() && i < b.size(); ++i) {
        const double scale = std::max({std::abs(a[i]), std::abs(b[i]), 1.0});
        worst = std::max(worst, std::abs(a[i] - b[i]) / scale);
      }
      return worst;
    };
    const double d2 = maxRel(ref.poolPressurePa, k2.poolPressurePa);
    const double d5 = maxRel(ref.poolPressurePa, k5.poolPressurePa);
    ct::check(d2 <= d5 + 1e-12 && d5 < 0.02,
              "pool cadence convergence: finer cycle sampling approaches K=1 without jumps",
              "K2 rel=" + std::to_string(d2) + " K5 rel=" + std::to_string(d5));
  }

  // Gamma's lag state also advances between cycle refreshes. After the step-4 target change,
  // delivered duty must continue moving on ordinary steps 6 and 7 even though K=4.
  int gammaCalls = 0;
  cp::PoolDynamics gammaDyn;
  gammaDyn.cycleEval = [&gammaCalls](double, double) {
    gammaCalls++;
    return cp::PoolCycleEval{true, gammaCalls == 1 ? 2.0 : 8.0, 0.002};
  };
  cp::TransientSpec gammaCadence = dynSpec(0.8, 0.1, 4);
  gammaCadence.gamma.enabled = true;
  gammaCadence.gamma.tauPulldownS = 0.4;
  const cp::TransientResult gamma =
      cp::runTransient(in, gammaCadence, {}, table, nullptr, 0, &gammaDyn);
  ct::check(gamma.ok && gammaCalls == 2, "gamma cadence: hook remains macro-throttled");
  if (gamma.ok && gamma.poolQevapPumpedW.size() > 7) {
    ct::check(gamma.poolQevapPumpedW[6] > gamma.poolQevapPumpedW[5] &&
                  gamma.poolQevapPumpedW[7] > gamma.poolQevapPumpedW[6],
              "gamma cadence: lag advances on non-refresh schedule steps");
  }
}

void testPoolCapacityBadge() {
  // Capacity BELOW the duty: overloaded intervals badge the honesty anchor + the
  // capacity-exceeded readout, and the pool climbs. (As the pool pressurizes, T_sat chases
  // the wall and the plate→pool duty FALLS — physical throttling — so later intervals may drop
  // under x; the readout must reflect exactly the overloaded span.)
  const double A = 10.0;
  const cp::TransientInput in = pooledRig(A);
  const cp::TransientSpec spec = dynSpec(1.0, 0.1, 4);
  cp::PoolDynamics dyn;
  dyn.cycleEval = [](double, double) {
    cp::PoolCycleEval ev;
    ev.ok = true;
    ev.QevapW = 3.0;  // the loop pumps under a third of the duty
    ev.mdotKgS = 0.002;
    return ev;
  };
  dyn.capacityW = 5.0;  // stage-1 x below the ~10 W duty
  const cp::TransientResult r = cp::runTransient(in, spec, {}, synthTable(), nullptr, 0, &dyn);
  ct::check(r.ok, "pool capacity: march ok", r.error.value_or(""));
  if (!r.ok) return;
  ct::check(hasCode(r.warnings, "TRANSIENT_POOL_RISING"),
            "pool capacity: TRANSIENT_POOL_RISING badged when duty > x");
  ct::check(r.loopCapacityW.has_value() && *r.loopCapacityW == 5.0,
            "pool capacity: stage-1 x readout present");
  ct::check(r.poolCapacityExceededEnterS.has_value() && *r.poolCapacityExceededEnterS == 0.0,
            "pool capacity: exceeded from the first interval");
  ct::check(r.poolCapacityExceededDurationS.has_value() &&
                *r.poolCapacityExceededDurationS > 0.0 &&
                *r.poolCapacityExceededDurationS <= 1.0 + 1e-12,
            "pool capacity: exceeded duration covers the overloaded span");
  ct::check(r.poolPressurePa.back() > r.poolPressurePa.front(),
            "pool capacity: the pool climbs while overloaded");
}

void testPoolByteReplay() {
  // (c) dynamic-pool byte-replay across runs and thread counts, hook included.
  const cp::TransientInput in = pooledRig(10.0);
  const cp::TransientSpec spec = dynSpec(1.0, 0.1, 4);
  cp::PoolDynamics dyn;
  dyn.cycleEval = [](double P, double) {
    cp::PoolCycleEval ev;
    ev.ok = true;
    ev.QevapW = 8.0 + (P - 350000.0) * 1e-5;  // pumps more at higher suction (monotone stub)
    ev.mdotKgS = 0.003;
    return ev;
  };
  const cp::TransientResult a = cp::runTransient(in, spec, {}, synthTable(), nullptr, 1, &dyn);
  const cp::TransientResult b = cp::runTransient(in, spec, {}, synthTable(), nullptr, 4, &dyn);
  ct::check(a.ok && b.ok, "pool replay: both marches ok");
  compareResults(a, b, "pool replay threads 1-vs-4");
  ct::check(sameDoubles(a.poolPressurePa, b.poolPressurePa) &&
                sameDoubles(a.poolTsatK, b.poolTsatK) &&
                sameDoubles(a.poolLiquidMassKg, b.poolLiquidMassKg) &&
                sameDoubles(a.poolLevelFraction, b.poolLevelFraction) &&
                sameDoubles(a.poolQpoolW, b.poolQpoolW) &&
                sameDoubles(a.poolQevapPumpedW, b.poolQevapPumpedW),
            "pool replay: pool series byte-equal across thread counts");
  const cp::TransientResult c = cp::runTransient(in, spec, {}, synthTable(), nullptr, 1, &dyn);
  compareResults(a, c, "pool replay run-vs-run");
  ct::check(sameDoubles(a.poolPressurePa, c.poolPressurePa),
            "pool replay: pool trajectory byte-equal across runs");
}

void testPoolRemarch() {
  // (f) dynamic re-march: the stored ring frames AND a full seed-based replay must reproduce
  // the march bit-for-bit; a stripped-to-seed result forces whole-trajectory step replay.
  cp::TransientInput in = pooledRig(10.0);
  // A pulse edge at t = 0.35 s forces an off-K cycle refresh.
  in.profiles.clear();
  in.profiles.push_back({"die", cp::stepProfile(10.0, 25.0, 0.35)});
  const cp::TransientSpec spec = dynSpec(0.9, 0.1, 3);
  const std::optional<cryo::SatTable> table = synthTable();
  const cp::TransientResult r = cp::runTransient(in, spec, {}, table);
  ct::check(r.ok, "pool remarch: march ok", r.error.value_or(""));
  if (!r.ok) return;
  ct::check(r.keyframes.size() > 2, "pool remarch: ring has interior frames");
  // Every retained frame reproduces from the ring (exact hits) and from the SEED (full stepwise
  // replay via the stored pool trajectory) — byte-equal both ways.
  cp::TransientResult seedOnly = r;
  seedOnly.keyframes.assign(1, r.keyframes.front());  // strip to the seed frame
  for (const cp::TransientKeyframe& kf : r.keyframes) {
    const std::vector<double> viaRing = cp::remarchFieldAtStep(in, spec, r, kf.stepIndex, table);
    const std::vector<double> viaSeed =
        cp::remarchFieldAtStep(in, spec, seedOnly, kf.stepIndex, table);
    ct::check(sameDoubles(viaRing, kf.T),
              "pool remarch: ring frame reproduced at k=" + std::to_string(kf.stepIndex));
    ct::check(sameDoubles(viaSeed, kf.T),
              "pool remarch: seed replay byte-equal at k=" + std::to_string(kf.stepIndex));
  }
  // Non-boundary steps: nearest-boundary base and full seed replay agree bitwise.
  for (int64_t k : {int64_t{1}, int64_t{5}, int64_t{7}}) {
    const std::vector<double> nearBase = cp::remarchFieldAtStep(in, spec, r, k, table);
    const std::vector<double> fromSeed = cp::remarchFieldAtStep(in, spec, seedOnly, k, table);
    ct::check(!nearBase.empty() && sameDoubles(nearBase, fromSeed),
              "pool remarch: base-invariant field at k=" + std::to_string(k));
  }
  // Step 5 is neither a K=3 refresh nor the forced step 4. Make it the ONLY available base:
  // endpoint-state replay must accept this arbitrary/peak-shaped keyframe and reach step 7.
  const std::vector<double> field5 = cp::remarchFieldAtStep(in, spec, seedOnly, 5, table);
  cp::TransientResult arbitraryBase = r;
  arbitraryBase.keyframes = {{5, r.timeS[5], field5}};
  const std::vector<double> fromArbitrary =
      cp::remarchFieldAtStep(in, spec, arbitraryBase, 7, table);
  const std::vector<double> expected7 = cp::remarchFieldAtStep(in, spec, seedOnly, 7, table);
  ct::check(!fromArbitrary.empty() && sameDoubles(fromArbitrary, expected7),
            "pool remarch: an off-cadence keyframe is a valid replay start");
}

void testPoolCancelPartial() {
  // (e) cancel mid-dynamic-march: series + pool series truncate coherently.
  const cp::TransientInput in = pooledRig(10.0);
  const cp::TransientSpec spec = dynSpec(1.0, 0.1, 4);
  const cp::TransientResult r = cp::runTransient(
      in, spec,
      [](int64_t stepIndex, int64_t, double, const cp::TransientStepScalars&) {
        return stepIndex < 6;  // cancel AT step 6 (one boundary crossed at step 4)
      },
      synthTable());
  ct::check(r.ok && r.cancelled, "pool cancel: ok partial, cancelled flag");
  ct::check(r.timeS.size() == 7, "pool cancel: series = seed + 6 steps",
            "got " + std::to_string(r.timeS.size()));
  ct::check(poolSeriesWellFormed(r), "pool cancel: pool series truncated 1:1 with timeS");
  ct::check(r.poolBoilOffKg.has_value(), "pool cancel: ledger readout present on a partial");
}

void testPoolRangeAbort() {
  // Fail-closed table-range guard: a long sealed march must ABORT (partial, loud) when the
  // climbing pool pressure reaches the table edge — never extrapolate.
  const cp::TransientInput in = pooledRig(120.0);
  const cp::TransientSpec spec = dynSpec(60.0, 0.5, 4);
  const cp::TransientResult r = cp::runTransient(in, spec, {}, synthTable());
  ct::check(!r.ok, "pool range: march aborts instead of extrapolating");
  ct::check(hasCode(r.warnings, "TRANSIENT_POOL_RANGE") ||
                hasCode(r.warnings, "TRANSIENT_POOL_DRYOUT"),
            "pool range: abort is badged POOL_RANGE/POOL_DRYOUT");
  ct::check(!r.timeS.empty() && poolSeriesWellFormed(r),
            "pool range: partial series well-formed at the abort");
  ct::check(r.error.has_value(), "pool range: error recorded");
}

// ============================================================================================
// E9/γ — EXPERIMENTAL film-boiling regime switch + reduced-order loop dynamics (D-E9γ-8).
// COOLPROP-FREE like the β groups: the synthetic SatTable + deterministic stub hooks. The
// CHF-crossing powers are found IN-TEST by bisection on the SEED chfRatio (the seed is the
// steady solve at the profile's t = 0 power, so its ratio is the settled value) — the tests
// self-tune to the synthetic table instead of hard-coding fragile powers.
// ============================================================================================

cp::TransientSpec gammaSpec(double durationS, double dtMaxS, int64_t macroK,
                            cp::TransientGammaSpec g = {}) {
  cp::TransientSpec spec = dynSpec(durationS, dtMaxS, macroK);
  g.enabled = true;
  spec.gamma = g;
  return spec;
}

/// Seed chfRatio of the pooled rig at constant `powerW` (β posture, 2 cheap steps).
double seedChfRatioAt(double powerW, const std::optional<cryo::SatTable>& table) {
  const cp::TransientInput in = pooledRig(powerW);
  const cp::TransientResult r = cp::runTransient(in, dynSpec(0.2, 0.1, 2), {}, table);
  if (!r.ok || r.chfRatio.empty() || !std::isfinite(r.chfRatio[0])) return -1.0;
  return r.chfRatio[0];
}

/// Bisect the constant power whose SEED chfRatio hits `target` (deterministic; the ratio is
/// monotone in power on this rig). Cached — the γ groups share targets.
double powerAtSeedRatio(double target, const std::optional<cryo::SatTable>& table) {
  static std::map<double, double> cache;
  const auto it = cache.find(target);
  if (it != cache.end()) return it->second;
  double lo = 1.0, hi = 4000.0;
  for (int i = 0; i < 26; ++i) {
    const double mid = 0.5 * (lo + hi);
    const double ratio = seedChfRatioAt(mid, table);
    if (ratio < 0) {
      hi = mid;  // seed refused at this power — stay below
      continue;
    }
    if (ratio < target) lo = mid;
    else hi = mid;
  }
  const double p = 0.5 * (lo + hi);
  cache[target] = p;
  return p;
}

bool sameRegimeRecords(const std::vector<cp::TransientResult::GammaRegimeRecord>& a,
                       const std::vector<cp::TransientResult::GammaRegimeRecord>& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (a[i].stepIndex != b[i].stepIndex) return false;
    if (a[i].faceRegime.size() != b[i].faceRegime.size()) return false;
    if (!a[i].faceRegime.empty() &&
        std::memcmp(a[i].faceRegime.data(), b[i].faceRegime.data(),
                    a[i].faceRegime.size()) != 0)
      return false;
  }
  return true;
}

/// Per-face regime flip count across the record sequence (the chatter metric).
int64_t maxFlipsPerFace(const std::vector<cp::TransientResult::GammaRegimeRecord>& recs) {
  if (recs.size() < 2) return 0;
  int64_t worst = 0;
  const std::size_t nFaces = recs[0].faceRegime.size();
  for (std::size_t f = 0; f < nFaces; ++f) {
    int64_t flips = 0;
    for (std::size_t i = 1; i < recs.size(); ++i)
      if (recs[i].faceRegime[f] != recs[i - 1].faceRegime[f]) flips++;
    if (flips > worst) worst = flips;
  }
  return worst;
}

void testGammaRefusalsAndBadge() {
  const std::optional<cryo::SatTable> table = synthTable();
  // γ + frozen posture refuses (D-E9γ-1) and carries NO experimental badge (E7ζ precedent:
  // absent on refusals).
  cp::TransientInput pl = pooledRig(10.0);
  cp::TransientSpec frozen;
  frozen.durationS = 1.0;
  frozen.step.dtMaxS = 0.25;
  frozen.gamma.enabled = true;
  const cp::TransientResult r0 = cp::runTransient(pl, frozen, {}, table);
  ct::check(!r0.ok && hasCode(r0.warnings, "TRANSIENT_BAD_SPEC"),
            "gamma refusal: enabled + frozen posture refuses TRANSIENT_BAD_SPEC");
  ct::check(!hasCode(r0.warnings, "TRANSIENT_GAMMA_EXPERIMENTAL"),
            "gamma refusal: EXPERIMENTAL badge absent on a spec refusal");
  cp::TransientSpec badKnob = gammaSpec(1.0, 0.25, 4);
  badKnob.gamma.tauPulldownS = -1.0;
  const cp::TransientResult r1 = cp::runTransient(pl, badKnob, {}, table);
  ct::check(!r1.ok && hasCode(r1.warnings, "TRANSIENT_BAD_SPEC"),
            "gamma refusal: negative knob refuses");
  cp::TransientSpec badRewet = gammaSpec(1.0, 0.25, 4);
  badRewet.gamma.rewetFraction = 1.0;
  const cp::TransientResult r2 = cp::runTransient(pl, badRewet, {}, table);
  ct::check(!r2.ok && hasCode(r2.warnings, "TRANSIENT_BAD_SPEC"),
            "gamma refusal: rewetFraction 1.0 refuses (the deadband must be non-empty)");
  // A well-formed γ march badges EXPERIMENTAL + carries the γ series/readouts (present-IFF).
  const cp::TransientResult r3 = cp::runTransient(pl, gammaSpec(0.5, 0.1, 4), {}, table);
  ct::check(r3.ok, "gamma badge: march ok", r3.error.value_or(""));
  if (r3.ok) {
    ct::check(hasCode(r3.warnings, "TRANSIENT_GAMMA_EXPERIMENTAL"),
              "gamma badge: EXPERIMENTAL rides the march");
    ct::check(r3.gammaFilmAreaFrac.size() == r3.timeS.size() &&
                  r3.gammaQevapQsW.size() == r3.timeS.size(),
              "gamma badge: γ series 1:1 with timeS");
    bool everyStepRecorded = r3.gammaRegime.size() + 1 == r3.timeS.size();
    for (std::size_t i = 0; i < r3.gammaRegime.size(); ++i)
      everyStepRecorded = everyStepRecorded &&
                          r3.gammaRegime[i].stepIndex == static_cast<int64_t>(i) + 1;
    ct::check(everyStepRecorded, "gamma badge: regime state recorded after every schedule step");
    ct::check(r3.gammaPeakFilmAreaFrac.has_value() && r3.gammaLatentJ.has_value() &&
                  r3.gammaDefectJ.has_value(),
              "gamma badge: γ readouts present");
  }
  // A β march (γ off) carries NO γ series, readouts, or badge (present-IFF — flag-off dumps
  // stay byte-identical).
  const cp::TransientResult rb = cp::runTransient(pl, dynSpec(0.5, 0.1, 4), {}, table);
  ct::check(rb.ok && rb.gammaFilmAreaFrac.empty() && rb.gammaQevapQsW.empty() &&
                !rb.gammaLatentJ.has_value() && !rb.gammaPeakFilmAreaFrac.has_value() &&
                rb.gammaRegime.empty() && !hasCode(rb.warnings, "TRANSIENT_GAMMA_EXPERIMENTAL"),
            "gamma off: β march carries no γ series/readouts/badge");
}

void testGammaBoilingCurve() {
  // D-E9γ-2 curve sanity at the synthetic 350 kPa state: anchors ordered, C⁰ at both
  // junctions, transition falls / film rises, and the post-CHF flux collapses far below the
  // nucleate extrapolation (the h collapse the regime switch exists to model).
  const cryo::SatTable t = synthTable();
  cp::SatInterp interp(t);
  const cp::SatSample sat = interp.at(350000.0);
  const cp::GammaBoilingCurve c =
      cp::gammaBoilingCurveAt(350000.0, t.Pcrit, t.molarMass * 1000.0, sat);
  ct::check(std::isfinite(c.qCHF) && c.qCHF > 0 && std::isfinite(c.qMin) && c.qMin > 0,
            "curve: qCHF and qMin finite positive");
  ct::check(c.qMin < c.qCHF, "curve: q_min below q_CHF",
            "qMin=" + std::to_string(c.qMin) + " qCHF=" + std::to_string(c.qCHF));
  ct::check(c.dTmfb > c.dTchf, "curve: dT_MFB above dT_CHF",
            "dTchf=" + std::to_string(c.dTchf) + " dTmfb=" + std::to_string(c.dTmfb));
  const double qAtChf = cp::gammaPostChfFlux(c, c.dTchf);
  const double qAtMfb = cp::gammaPostChfFlux(c, c.dTmfb);
  ct::check(std::abs(qAtChf - c.qCHF) <= 1e-9 * c.qCHF, "curve: C0 at the CHF junction");
  ct::check(std::abs(qAtMfb - c.qMin) <= 1e-9 * c.qMin, "curve: C0 at the MFB junction");
  const double mid = std::sqrt(c.dTchf * c.dTmfb);
  const double qMid = cp::gammaPostChfFlux(c, mid);
  ct::check(qMid < c.qCHF && qMid > c.qMin, "curve: transition branch between the anchors");
  ct::check(cp::gammaPostChfFlux(c, 2.0 * c.dTmfb) > c.qMin, "curve: film branch rises");
  const double dT = 1.2 * c.dTchf;
  const double qCooper = std::pow(c.cooperK * dT, 1 / 0.33);
  ct::check(cp::gammaPostChfFlux(c, dT) < 0.8 * qCooper,
            "curve: post-CHF flux collapses below the nucleate extrapolation");
}

void testGammaTieBackBitwise() {
  // (a) γ ON with all-zero knobs on a sub-CHF rig is BITWISE the β march — temperature, pool,
  // ledger, keyframes, chfRatio: every series byte-equal (the strengthened tie-back).
  cp::TransientInput in = pooledRig(10.0);
  in.profiles.clear();
  in.profiles.push_back({"die", cp::stepProfile(10.0, 25.0, 0.35)});
  cp::PoolDynamics dyn;
  dyn.cycleEval = [](double P, double) {
    cp::PoolCycleEval ev;
    ev.ok = true;
    ev.QevapW = 8.0 + (P - 350000.0) * 1e-5;
    ev.mdotKgS = 0.003;
    return ev;
  };
  const std::optional<cryo::SatTable> table = synthTable();
  const cp::TransientResult beta =
      cp::runTransient(in, dynSpec(0.9, 0.1, 3), {}, table, nullptr, 0, &dyn);
  const cp::TransientResult gamma =
      cp::runTransient(in, gammaSpec(0.9, 0.1, 3), {}, table, nullptr, 0, &dyn);
  ct::check(beta.ok && gamma.ok, "gamma tieback: both marches ok",
            beta.error.value_or("") + " / " + gamma.error.value_or(""));
  if (!beta.ok || !gamma.ok) return;
  compareResults(beta, gamma, "gamma tieback beta-vs-gamma");
  ct::check(sameDoubles(beta.chfRatio, gamma.chfRatio), "gamma tieback: chfRatio byte-equal");
  ct::check(sameDoubles(beta.poolPressurePa, gamma.poolPressurePa) &&
                sameDoubles(beta.poolTsatK, gamma.poolTsatK) &&
                sameDoubles(beta.poolLiquidMassKg, gamma.poolLiquidMassKg) &&
                sameDoubles(beta.poolLevelFraction, gamma.poolLevelFraction) &&
                sameDoubles(beta.poolQpoolW, gamma.poolQpoolW) &&
                sameDoubles(beta.poolQevapPumpedW, gamma.poolQevapPumpedW),
            "gamma tieback: pool series bitwise equal");
  bool film0 = true;
  for (double f : gamma.gammaFilmAreaFrac) film0 = film0 && f == 0.0;
  ct::check(film0, "gamma tieback: no face ever leaves nucleate on the sub-CHF rig");
  ct::check(sameDoubles(gamma.gammaQevapQsW, gamma.poolQevapPumpedW),
            "gamma tieback: zero lags keep quasi-static == delivered duty");
}

void testGammaDynamicsLedger() {
  // (b) nonzero knobs: the cascaded lags visibly separate the delivered duty from the
  // quasi-static evaluation, and the γ energy-conservation ledger's reservoir identity —
  // re-derived from the SERIES — closes against the accumulated scalars.
  cp::TransientInput in = pooledRig(10.0);
  in.profiles.clear();
  in.profiles.push_back({"die", cp::stepProfile(10.0, 30.0, 0.3)});
  cp::PoolDynamics dyn;
  dyn.cycleEval = [](double P, double) {
    cp::PoolCycleEval ev;
    ev.ok = true;
    ev.QevapW = 8.0 + (P - 350000.0) * 1e-5;
    ev.mdotKgS = 0.003;
    return ev;
  };
  cp::TransientGammaSpec g;
  g.tauPulldownS = 0.5;
  g.tauCondenserS = 0.3;
  g.evapWallJK = 20.0;
  g.loopVaporVolM3 = 1e-6;
  const cp::TransientResult r =
      cp::runTransient(in, gammaSpec(1.2, 0.1, 3, g), {}, synthTable(), nullptr, 0, &dyn);
  ct::check(r.ok, "gamma dyn: march ok", r.error.value_or(""));
  if (!r.ok) return;
  bool lagged = false;
  for (std::size_t i = 1; i < r.poolQevapPumpedW.size(); ++i)
    lagged = lagged || r.poolQevapPumpedW[i] != r.gammaQevapQsW[i];
  ct::check(lagged, "gamma dyn: delivered duty lags the quasi-static evaluation");
  // Reservoir identity: latent + pool sensible + wall sensible + defect == Σ (q_pool −
  // Q_pump)·dt over every marched step (the exact accumulation the update consumed, re-derived
  // from the series; FP summation-order tolerance only).
  double eNet = 0.0, eAbs = 0.0;
  for (std::size_t i = 1; i < r.timeS.size(); ++i) {
    const double dt = r.timeS[i] - r.timeS[i - 1];
    eNet += (r.poolQpoolW[i] - r.poolQevapPumpedW[i]) * dt;
    eAbs += std::abs(r.poolQpoolW[i] - r.poolQevapPumpedW[i]) * dt;
  }
  const double sum = *r.gammaLatentJ + *r.gammaPoolSensibleJ + *r.gammaWallSensibleJ +
                     *r.gammaDefectJ;
  ct::check(std::abs(sum - eNet) <= 1e-6 * std::max(std::abs(eNet), 1.0),
            "gamma dyn: reservoir identity closes against the series",
            "sum=" + std::to_string(sum) + " eNet=" + std::to_string(eNet));
  ct::check(std::abs(*r.gammaDefectJ) <= 0.25 * std::max(eAbs, 1e-9),
            "gamma dyn: the stabilization defect is a bounded residue",
            "defect=" + std::to_string(*r.gammaDefectJ) + " eAbs=" + std::to_string(eAbs));
}

void testGammaHoverNoChatter() {
  // (c) a CHF-hover rig — constant power tuned so the seed sits JUST above the crossing, the
  // pool pinned by an equilibrium stub — must NOT flip regimes every step: the deadband
  // hysteresis bounds per-face flips at the one honest entry (+ at most one re-wet).
  const std::optional<cryo::SatTable> table = synthTable();
  const double pHover = powerAtSeedRatio(1.02, table);
  cp::TransientInput in = pooledRig(pHover);
  cp::PoolDynamics dyn;
  const double A = pHover;
  dyn.cycleEval = [A](double, double) {
    cp::PoolCycleEval ev;
    ev.ok = true;
    ev.QevapW = A;
    ev.mdotKgS = 0.005;
    return ev;
  };
  const cp::TransientResult r =
      cp::runTransient(in, gammaSpec(2.0, 0.1, 2), {}, table, nullptr, 0, &dyn);
  ct::check(r.ok, "gamma hover: march ok", r.error.value_or(""));
  if (!r.ok) return;
  ct::check(!r.gammaRegime.empty(), "gamma hover: regime records present");
  bool anyFilm = false;
  for (const auto& rec : r.gammaRegime)
    for (uint8_t v : rec.faceRegime) anyFilm = anyFilm || v == 1;
  ct::check(anyFilm, "gamma hover: the hover genuinely enters POST_CHF (seed sits above CHF)");
  const int64_t flips = maxFlipsPerFace(r.gammaRegime);
  ct::check(flips <= 2,
            "gamma hover: no chatter — per-face flips bounded (entry + at most one re-wet)",
            "maxFlipsPerFace=" + std::to_string(flips) + " over " +
                std::to_string(r.gammaRegime.size()) + " boundaries");
}

void testGammaFilmExcursion() {
  // The γ headline: a pulse WELL past CHF flips the hot faces into transition/film, the wall
  // shows the honest excursion (γ peak Tj ABOVE the β nucleate-forever fiction), and the
  // post-pulse recovery re-wets. Pool held by the equilibrium stub so the story is the WALL's.
  // The marched wall lags the settled seed ratio (the plate's own time constant), so the pulse
  // must be BOTH hot (settled ratio ≫ 1) and long enough for the crossing; the post-pulse power
  // is LOW so the wall genuinely cools back through the re-wet deadband (film is sticky —
  // a half-CHF hold could sustain the vapor blanket, which is the physics, not a bug).
  const std::optional<cryo::SatTable> table = synthTable();
  const double pLow = powerAtSeedRatio(0.15, table);
  const double pHigh = powerAtSeedRatio(8.0, table);
  cp::TransientInput in = pooledRig(pLow);
  in.profiles.clear();
  cp::PowerProfile pulse;
  pulse.breakpoints = {{0.0, pLow}, {0.3, pLow}, {0.3, pHigh},
                       {1.8, pHigh}, {1.8, pLow}, {3.5, pLow}};
  in.profiles.push_back({"die", pulse});
  // A steeply P-sloped pump stub PINS the pool near its seed state (without it the sealed-ish
  // pressurization walks T_sat up under the wall and eats the submerged-face superheat — the
  // probe's honest finding; here the story under test is the WALL's regime flip).
  cp::PoolDynamics dyn;
  const double A = pLow;
  dyn.cycleEval = [A](double P, double) {
    cp::PoolCycleEval ev;
    ev.ok = true;
    ev.QevapW = A + (P - 350000.0) * 5e-3;
    ev.mdotKgS = 0.005;
    return ev;
  };
  const cp::TransientSpec betaSpec = dynSpec(3.5, 0.05, 4);
  cp::TransientSpec gSpec = gammaSpec(3.5, 0.05, 4);
  const cp::TransientResult beta = cp::runTransient(in, betaSpec, {}, table, nullptr, 0, &dyn);
  const cp::TransientResult gamma = cp::runTransient(in, gSpec, {}, table, nullptr, 0, &dyn);
  ct::check(beta.ok && gamma.ok, "gamma film: both marches ok",
            beta.error.value_or("") + " / " + gamma.error.value_or(""));
  if (!beta.ok || !gamma.ok) return;
  ct::check(gamma.gammaFilmOnsetS.has_value(), "gamma film: film onset detected");
  ct::check(gamma.gammaPeakFilmAreaFrac.value_or(0.0) > 0.0,
            "gamma film: film area fraction positive at peak");
  if (gamma.gammaFilmOnsetS.has_value())
    ct::check(*gamma.gammaFilmOnsetS >= 0.3 && *gamma.gammaFilmOnsetS <= 1.8,
              "gamma film: onset inside the pulse window",
              "onset=" + std::to_string(*gamma.gammaFilmOnsetS));
  ct::check(gamma.gammaRewetS.has_value(),
            "gamma film: recovery re-wets after the pulse (deadband crossed downward)");
  if (gamma.gammaRewetS.has_value()) {
    // F-2 pin: the scalar is the end of the LAST film episode, recomputed from the series
    // (holds for ANY episode shape — first-gap semantics would fail this on multi-episode
    // marches).
    std::optional<std::size_t> lastFilm;
    for (std::size_t i = 0; i < gamma.gammaFilmAreaFrac.size(); ++i)
      if (gamma.gammaFilmAreaFrac[i] > 0) lastFilm = i;
    ct::check(lastFilm.has_value() && *lastFilm + 1 < gamma.timeS.size() &&
                  *gamma.gammaRewetS == gamma.timeS[*lastFilm + 1],
              "gamma film: rewetS == end of the LAST film episode (F-2 semantics)");
  }
  ct::check(std::isfinite(gamma.peakTjK) && std::isfinite(beta.peakTjK) &&
                gamma.peakTjK > beta.peakTjK + 0.5,
            "gamma film: the honest excursion exceeds the nucleate-forever fiction",
            "gammaPeak=" + std::to_string(gamma.peakTjK) +
                " betaPeak=" + std::to_string(beta.peakTjK));
  const int64_t flips = maxFlipsPerFace(gamma.gammaRegime);
  // Per-step records intentionally expose multiple genuine film episodes that the old
  // macro-only sampling hid. The pinned-hover test above owns the <=2 no-chatter invariant;
  // this excursion only requires transitions without an every-step flip train.
  ct::check(flips >= 1 && flips * 2 < static_cast<int64_t>(gamma.gammaRegime.size()),
            "gamma film: per-step records capture bounded transition episodes",
            "maxFlipsPerFace=" + std::to_string(flips));
}

void testGammaByteReplayAndRemarch() {
  // (d) byte-replay across runs + thread counts for a γ march WITH film flips (every series +
  // the regime records), and ring-vs-seed re-march byte-equality across flip boundaries.
  const std::optional<cryo::SatTable> table = synthTable();
  const double pLow = powerAtSeedRatio(0.15, table);
  const double pHigh = powerAtSeedRatio(8.0, table);
  cp::TransientInput in = pooledRig(pLow);
  in.profiles.clear();
  in.profiles.push_back({"die", cp::stepProfile(pLow, pHigh, 0.25)});
  cp::PoolDynamics dyn;
  const double A = pLow;
  dyn.cycleEval = [A](double P, double) {
    cp::PoolCycleEval ev;
    ev.ok = true;
    ev.QevapW = A + (P - 350000.0) * 5e-3;  // pool-pinning stub (the film test's rationale)
    ev.mdotKgS = 0.004;
    return ev;
  };
  cp::TransientGammaSpec g;
  g.tauPulldownS = 0.3;
  g.evapWallJK = 10.0;
  const cp::TransientSpec spec = gammaSpec(1.6, 0.1, 3, g);
  const cp::TransientResult a = cp::runTransient(in, spec, {}, table, nullptr, 1, &dyn);
  const cp::TransientResult b = cp::runTransient(in, spec, {}, table, nullptr, 4, &dyn);
  const cp::TransientResult c = cp::runTransient(in, spec, {}, table, nullptr, 1, &dyn);
  ct::check(a.ok && b.ok && c.ok, "gamma replay: marches ok", a.error.value_or(""));
  if (!a.ok || !b.ok || !c.ok) return;
  ct::check(a.gammaFilmOnsetS.has_value(), "gamma replay: the rig genuinely flips regimes");
  compareResults(a, b, "gamma replay threads 1-vs-4");
  compareResults(a, c, "gamma replay run-vs-run");
  ct::check(sameDoubles(a.gammaFilmAreaFrac, b.gammaFilmAreaFrac) &&
                sameDoubles(a.gammaQevapQsW, b.gammaQevapQsW) &&
                sameDoubles(a.gammaFilmAreaFrac, c.gammaFilmAreaFrac) &&
                sameDoubles(a.gammaQevapQsW, c.gammaQevapQsW),
            "gamma replay: γ series byte-equal across runs + threads");
  ct::check(sameRegimeRecords(a.gammaRegime, b.gammaRegime) &&
                sameRegimeRecords(a.gammaRegime, c.gammaRegime),
            "gamma replay: regime records byte-equal across runs + threads");
  // Re-march: every ring frame reproduced from the ring AND from the seed (whole-trajectory
  // replay through the STORED pool + regime records — flips included, hook never invoked).
  cp::TransientResult seedOnly = a;
  seedOnly.keyframes.assign(1, a.keyframes.front());
  for (const cp::TransientKeyframe& kf : a.keyframes) {
    const std::vector<double> viaRing = cp::remarchFieldAtStep(in, spec, a, kf.stepIndex, table);
    const std::vector<double> viaSeed =
        cp::remarchFieldAtStep(in, spec, seedOnly, kf.stepIndex, table);
    ct::check(sameDoubles(viaRing, kf.T),
              "gamma remarch: ring frame reproduced at k=" + std::to_string(kf.stepIndex));
    ct::check(sameDoubles(viaSeed, kf.T),
              "gamma remarch: seed replay byte-equal at k=" + std::to_string(kf.stepIndex));
  }
  for (int64_t k : {int64_t{1}, int64_t{5}, int64_t{7}}) {
    const std::vector<double> nearBase = cp::remarchFieldAtStep(in, spec, a, k, table);
    const std::vector<double> fromSeed = cp::remarchFieldAtStep(in, spec, seedOnly, k, table);
    ct::check(!nearBase.empty() && sameDoubles(nearBase, fromSeed),
              "gamma remarch: base-invariant field at k=" + std::to_string(k));
  }
  const std::vector<double> gammaField5 =
      cp::remarchFieldAtStep(in, spec, seedOnly, 5, table);
  cp::TransientResult gammaArbitraryBase = a;
  gammaArbitraryBase.keyframes = {{5, a.timeS[5], gammaField5}};
  const std::vector<double> gammaFromArbitrary =
      cp::remarchFieldAtStep(in, spec, gammaArbitraryBase, 7, table);
  const std::vector<double> gammaExpected7 =
      cp::remarchFieldAtStep(in, spec, seedOnly, 7, table);
  ct::check(!gammaFromArbitrary.empty() && sameDoubles(gammaFromArbitrary, gammaExpected7),
            "gamma remarch: off-cadence keyframe replays stored per-step regimes");
  // A result stripped of its regime records refuses the γ re-march (empty — never a guess).
  cp::TransientResult noRecords = a;
  noRecords.gammaRegime.clear();
  noRecords.keyframes.assign(1, a.keyframes.front());
  const std::vector<double> refused =
      cp::remarchFieldAtStep(in, spec, noRecords, a.keyframes.back().stepIndex, table);
  ct::check(refused.empty(), "gamma remarch: missing regime records refuse (empty)");
}

void testGammaCancelPartial() {
  // (e) cancel mid-γ-march: γ series truncate 1:1 with timeS; regime records cover only the
  // completed boundaries; readouts present on the partial.
  const std::optional<cryo::SatTable> table = synthTable();
  const cp::TransientInput in = pooledRig(10.0);
  const cp::TransientResult r = cp::runTransient(
      in, gammaSpec(1.0, 0.1, 4),
      [](int64_t stepIndex, int64_t, double, const cp::TransientStepScalars&) {
        return stepIndex < 6;  // cancel AT step 6 (one boundary crossed at step 4)
      },
      table);
  ct::check(r.ok && r.cancelled, "gamma cancel: ok partial, cancelled flag");
  ct::check(r.timeS.size() == 7, "gamma cancel: series = seed + 6 steps",
            "got " + std::to_string(r.timeS.size()));
  ct::check(r.gammaFilmAreaFrac.size() == r.timeS.size() &&
                r.gammaQevapQsW.size() == r.timeS.size(),
            "gamma cancel: γ series truncated 1:1 with timeS");
  for (const auto& rec : r.gammaRegime)
    ct::check(rec.stepIndex <= 6, "gamma cancel: no record beyond the cancel step");
  ct::check(r.gammaLatentJ.has_value() && r.gammaPeakFilmAreaFrac.has_value(),
            "gamma cancel: γ readouts present on the partial");
}

}  // namespace

int main() {
  testProfileEval();
  testSchedule();
  testCsv();
  testRefusals();
  testWaterTransient();
  testLumpedDecay();
  testSemiInfiniteSlab();
  testSteadyTieBack();
  testByteReplay();
  testRemarch();
  testCancel();
  // E19 run window (P8): a SolveCancelled from the backend's solve monitor.
  testMidStepCancel();
  testSeedCancel();
  testOutOfMemoryIsNotACancel();
  testRemarchCancel();
  testPrepCancel();
  testWaterArgsRestoredOnCancel();
  testLimitReadouts();
  // E9/β dynamic pool (D-E9β-10 a/c/e/f + refusal/badge coverage):
  testPoolRefusals();
  testPoolSealedDynamics();
  testPoolEnergyLedgerUnconditional();
  testPoolEquilibriumStub();
  testPoolCycleCadenceAndKConvergence();
  testPoolCapacityBadge();
  testPoolByteReplay();
  testPoolRemarch();
  testPoolCancelPartial();
  testPoolRangeAbort();
  // E9/γ EXPERIMENTAL (D-E9γ-8 a/b/c/d/e + curve/refusal/badge coverage):
  testGammaRefusalsAndBadge();
  testGammaBoilingCurve();
  testGammaTieBackBitwise();
  testGammaDynamicsLedger();
  testGammaHoverNoChatter();
  testGammaFilmExcursion();
  testGammaByteReplayAndRemarch();
  testGammaCancelPartial();
  return ct::exitCode();
}
