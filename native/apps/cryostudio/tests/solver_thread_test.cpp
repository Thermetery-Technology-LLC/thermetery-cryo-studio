#include <algorithm>
#include <array>
#include <atomic>
#include <new>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <memory>
#include <cstdio>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "cryo/app/app_state.hpp"  // E18 2B.5: the Waterblock preset with an explicit Adaptive policy (CoolProp-free)
#include "cryo/app/engine_coordinator.hpp"
#include "cryo/plate/adaptive_channels.hpp"  // E18 2B.5: solveAdaptiveChannels' refusal code
#include "cryo/plate/adaptive_plate.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/thin_features.hpp"  // kThinFeatureLostCode (spec 2C acceptance test 5)
#include "solver_thread.hpp"

#ifdef CRYO_HAVE_COOLPROP
#include <cmath>
#include <iomanip>
#include <memory>
#include <sstream>
#include "cryo/app/app_state.hpp"  // AppState (the waterblock preset app-path assembly)
#include "cryo/app/loadmap.hpp"    // applyPreset / PresetApplication (E8β meshed-preset app path)
#include "cryo/plate/channels/singlePhase/liquidTable.hpp"
#include "cryo/plate/channels/singlePhase/warnings.hpp"  // spBoilingOnset / spHighExitDt (E15/M0 remap case)
#include "cryo/plate/channels/supercritical/scTable.hpp"
#include "cryo/plate/simulate.hpp"
#include "cryo/plate/stl.hpp"      // meshBounds (E8β plate footprint)
#include "cryo/props.hpp"
#include "cryo/coupled/coupled.hpp"     // E19 P7: the direct runCoupledPlate the coupled lane equals
#include "cryo/coupled/plate_loop.hpp"  // E19 P7: the direct runPlateLoop the loop lane equals
#include "plate_cli_json.hpp"           // E19 P7: canonical plate and loop dumps
#include "transient_pool_context.hpp"
#endif

namespace {
int failures = 0;

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  failures++;
}

// Spec 2C acceptance test 5: a 4 x 4 x 3 mm base with a 0.4 mm fin (x 1.8-2.2 mm, z 3-5 mm),
// one watertight extruded shell; at minCellSize = maxCellSize = 1 mm the fin straddles a leaf face.
cryo::TriangleMesh straddlingFinMesh() {
  const double a = .0018, b = .0022, w = .004, h = .003, top = .005;
  const std::vector<std::array<double, 2>> profile{{0, 0}, {a, 0}, {b, 0}, {w, 0}, {w, h},
                                                   {b, h}, {b, top}, {a, top}, {a, h}, {0, h}};
  const std::vector<std::array<double, 4>> caps{{0, 0, a, h}, {a, 0, b, h}, {b, 0, w, h}, {a, h, b, top}};
  std::vector<std::array<double, 3>> v;
  const auto quad = [&](const std::array<double, 3>& p0, const std::array<double, 3>& p1,
                        const std::array<double, 3>& p2, const std::array<double, 3>& p3) {
    for (const auto* q : {&p0, &p1, &p2, &p0, &p2, &p3}) v.push_back(*q);
  };
  for (size_t i = 0; i < profile.size(); ++i) {
    const auto& p = profile[i];
    const auto& q = profile[(i + 1) % profile.size()];
    quad({p[0], 0, p[1]}, {p[0], w, p[1]}, {q[0], w, q[1]}, {q[0], 0, q[1]});
  }
  for (const auto& r : caps) {
    quad({r[0], 0, r[1]}, {r[2], 0, r[1]}, {r[2], 0, r[3]}, {r[0], 0, r[3]});
    quad({r[0], w, r[1]}, {r[0], w, r[3]}, {r[2], w, r[3]}, {r[2], w, r[1]});
  }
  cryo::TriangleMesh m;
  for (const auto& p : v)
    for (double x : p) m.positions.push_back(static_cast<float>(x));
  return m;
}

/// The report's diagnostic with `code`, found by code: 2B's port verdict may also be appended.
const cryo::app::PlatePreparationDiagnostic* reportDiagnostic(const cryo::app::PlatePreparationReport& report,
                                                              const std::string& code) {
  for (const auto& d : report.diagnostics)
    if (d.code == code) return &d;
  return nullptr;
}

bool anyThinDiagnostic(const cryo::app::PlatePreparationReport& report) {
  for (const auto& d : report.diagnostics)
    if (d.code.rfind("THIN_FEATURE_", 0) == 0) return true;
  return false;
}

// E18 2B.5, spec 2B acceptance test 8 (Adaptive prepare verdict): Prepare / check Adaptive on the
// Waterblock preset with an Adaptive policy completes with its preset ports and no channel diagnostic; with the
// inlet moved to y 0-2 mm it fails with one Critical diagnostic carrying the engine's refusal text
// and the code the Adaptive run refuses with. Geometry only: no property table is needed.
void checkAdaptivePortVerdict() {
  const char* const kNotFed =
      "An internal cavity is not fed by both physical ports; no uniform-h substitution is "
      "permitted.";
  // E17 1D.9 ([F] ruling 52): the Waterblock template is created Uniform, so the Adaptive verdict
  // runs on the Waterblock with its former template policy (minimum cell 0.5 mm) set explicitly.
  cryo::app::AppState st;
  st.loadPlateDesignPreset("waterblock", cryo::app::PlateCreationPolicy::NativeQualifiedDefaults);
  cryo::AdaptiveDiscretizationPolicy formerTemplatePolicy;
  formerTemplatePolicy.minCellSize = 0.0005;
  st.plate.discretization =
      cryo::DiscretizationSpec{1, cryo::DiscretizationMode::Adaptive, formerTemplatePolicy};
  const auto input = st.plateInput();
  check(input && input->discretization &&
            input->discretization->mode == cryo::DiscretizationMode::Adaptive &&
            input->channels.has_value(),
        "2B.5: the Waterblock with an explicit Adaptive policy assembles an Adaptive input with channels");
  if (!input || !input->discretization || !input->channels) return;

  auto noChannels = *input;
  noChannels.channels.reset();
  const auto geometryOnly = cryostudio::preparePlateReport(noChannels, "ports-none");
  const auto preset = cryostudio::preparePlateReport(*input, "ports-preset");
  check(preset.completion == cryo::app::PlateSolveCompletion::Completed && preset.mesh &&
            preset.geometryPreview,
        "2B.5: Prepare completes on the preset ports");
  bool presetChannelDiagnostic = preset.diagnostics.size() != geometryOnly.diagnostics.size();
  for (const auto& d : preset.diagnostics)
    presetChannelDiagnostic = presetChannelDiagnostic || d.severity == cryo::WarningSeverity::Critical ||
                              d.code.rfind("E16_", 0) == 0;
  check(!presetChannelDiagnostic,
        "2B.5: the preset ports add no channel diagnostic (the same diagnostics as without channels)");

  auto moved = *input;
  moved.channels->inlet = cryo::PortBox{{0.0015, 0, 0}, {0.004, 0.002, 0.008}};
  const auto refused = cryostudio::preparePlateReport(moved, "ports-moved");
  std::vector<const cryo::app::PlatePreparationDiagnostic*> critical;
  for (const auto& d : refused.diagnostics)
    if (d.severity == cryo::WarningSeverity::Critical) critical.push_back(&d);
  check(refused.completion == cryo::app::PlateSolveCompletion::Failed,
        "2B.5: the moved inlet fails the Prepare report");
  check(critical.size() == 1 && critical[0]->message == kNotFed &&
            critical[0]->physicalRevision == "ports-moved",
        "2B.5: one Critical diagnostic carries the engine's not-fed-by-both-ports text");
  check(!refused.diagnostics.empty() && critical.size() == 1 &&
            &refused.diagnostics.back() == critical[0] &&
            refused.diagnostics.size() == geometryOnly.diagnostics.size() + 1,
        "2B.5: the verdict is appended after the preparation diagnostics");
  check(refused.mesh && refused.geometryPreview,
        "2B.5: the prepared geometry stays in the failed report");

  // The code is the one the Adaptive run refuses with: solveAdaptiveChannels on the same input
  // refuses at its own prepareAdaptiveChannels step, before any property table is read.
  const auto prepared =
      cryo::plate::prepareAdaptivePlate(moved, *moved.discretization->adaptive);
  check(prepared.ok(), "2B.5: the moved-inlet geometry prepares");
  if (prepared.ok() && critical.size() == 1) {
    const auto run = cryo::plate::solveAdaptiveChannels(prepared, std::nullopt);
    check(!run.ok && run.warnings.size() == 1 && run.warnings[0].code == critical[0]->code &&
              run.warnings[0].message == critical[0]->message &&
              run.warnings[0].severity == cryo::WarningSeverity::Critical,
          "2B.5: the verdict's code and text equal the Adaptive run's refusal");
    check(critical[0]->code == "E16_ADAPTIVE_UNAVAILABLE",
          "2B.5: an unfed cavity is UnsupportedTopology, E16_ADAPTIVE_UNAVAILABLE");
  }

  // A cancelled Prepare is Cancelled, not a verdict.
  const auto cancelled = cryostudio::preparePlateReport(moved, "ports-cancel", [] { return true; });
  check(cancelled.completion != cryo::app::PlateSolveCompletion::Completed &&
            std::none_of(cancelled.diagnostics.begin(), cancelled.diagnostics.end(),
                         [&](const auto& d) { return d.message == kNotFed; }),
        "2B.5: a cancelled Prepare carries no port verdict");
}

#ifdef CRYO_HAVE_COOLPROP
// Unsupported methods must be rejected without even asking a property backend a question.
struct CountingDiscretizationProps final : cryo::PropsAPI {
  int calls{0};
  double props(const std::string&, const std::string&, double, const std::string&, double,
               const std::string&) override { ++calls; return 0; }
  double TdewAtP(const std::string&, double) override { ++calls; return 0; }
  double TbubbleAtP(const std::string&, double) override { ++calls; return 0; }
  double PdewAtT(const std::string&, double) override { ++calls; return 0; }
  double PbubbleAtT(const std::string&, double) override { ++calls; return 0; }
  double Tcrit(const std::string&) override { ++calls; return 0; }
  double Pcrit(const std::string&) override { ++calls; return 0; }
  double Tmin(const std::string&) override { ++calls; return 0; }
  double Pmin(const std::string&) override { ++calls; return 0; }
  cryo::SaturationDome saturationDome(const std::string&, int) override { ++calls; return {}; }
  std::vector<cryo::FluidInfo> fluids() override { ++calls; return {}; }
};
void checkDiscretizationBeforeProperties() {
  CountingDiscretizationProps props;
  cryo::PlateSimInput input;
  cryo::DiscretizationSpec method;
  method.mode=cryo::DiscretizationMode::Adaptive;
  method.adaptive=cryo::AdaptiveDiscretizationPolicy{};
  method.version=2;input.discretization=method;
  input.channels=cryo::ChannelFlowSpec{};
  for(const auto phase:{cryo::ChannelPhase::TwoPhase,cryo::ChannelPhase::SinglePhase,
                       cryo::ChannelPhase::Supercritical}) {
    input.channels->phase=phase;
    const auto prep=cryostudio::preparePlateRun(props,input);
    check(props.calls==0 && prep.warnings.size()==1 &&
          prep.warnings[0].code=="E16_DISCRETIZATION_INVALID",
          "E16 malformed policy refuses every channel prep before querying properties");
  }
  input.channels.reset();method.version=1;input.discretization=method;
  const auto supported=cryostudio::preparePlateRun(props,input);
  check(props.calls==0 && supported.warnings.empty() && supported.input.discretization &&
        supported.input.discretization->mode==cryo::DiscretizationMode::Adaptive,
        "E16 valid prescribed-cooling Adaptive request survives preparation without uniform substitution");
  input.discretization->adaptive->maxCells=0;
  cryo::PlateLoopSpec loop;cryo::PlateLoopBranchSpec branch;branch.id="branch";
  branch.stations.push_back({"station",input});loop.branches.push_back(branch);
  const auto invalidLoop=cryostudio::preparePlateLoopRun(props,loop);
  check(!invalidLoop.ok && props.calls==0 && invalidLoop.warnings.size()==1 &&
        invalidLoop.warnings[0].code=="E16_DISCRETIZATION_INVALID",
        "E16 invalid loop station policy refuses before loop property preparation");
}

// The E7ζ supercritical (sCO2) sample input the golden case uses (R744 @ 8 MPa, 305 K, 0.015 kg/s,
// 900 W), parameterized by the operating pressure so the refusal path can pass a sub-Pcrit value.
cryo::PlateSimInput supercriticalSampleInput(double inletPressure) {
  cryo::PlateSimInput input;
  input.mesh = cryo::plate::generateSamplePlate();
  input.voxelSize = 0.001;
  input.material = cryo::PlateMaterial{"copper", 390};
  input.hCoolant = 5000;
  input.Tcoolant = 305;
  input.wettedMode = cryo::WettedMode::InternalChannels;
  input.load.sources.push_back(cryo::HeatSourceRect{0.01, 0.01, 0.04, 0.04, 900, "die"});
  cryo::ChannelFlowSpec spec;
  spec.refrigerant = "R744";
  spec.mdotTotal = 0.015;
  spec.inletPressure = inletPressure;
  spec.inletEnthalpy = 0;  // resolved off the built table's low knot by the prep
  spec.phase = cryo::ChannelPhase::Supercritical;
  spec.inletTemperature = 305;
  cryo::PortBox inletBox;
  inletBox.min = {0.0015, 0, 0};
  inletBox.max = {0.004, 0.06, 0.008};
  cryo::PortBox outletBox;
  outletBox.min = {0.056, 0, 0};
  outletBox.max = {0.0585, 0.06, 0.008};
  spec.inlet = inletBox;
  spec.outlet = outletBox;
  spec.maxOuterIterations = 30;
  input.channels = spec;
  return input;
}

bool hasCode(const std::vector<cryo::SimWarning>& warnings, const std::string& code) {
  for (const cryo::SimWarning& w : warnings)
    if (w.code == code) return true;
  return false;
}

// review contracts#1: the native APP layer must dispatch on channels.phase, not silently E0 a
// supercritical spec. (1) A supercritical spec through the app prep (preparePlateRun) solves the
// Jackson closure — byte-identical to the direct engine-path invocation (build the sc table, then
// simulatePlate). (2) A sub-Pcrit spec surfaces the SC_SUBCRITICAL_PRESSURE refusal via the app
// prep and falls through to the bare E0 result (no channels, no SC_EXPERIMENTAL).
void checkSupercriticalAppPath() {
  std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();

  // --- (1) APP PATH: preparePlateRun dispatches phase==supercritical → builds the sc table -------
  const cryo::PlateSimInput input = supercriticalSampleInput(8000000.0);
  cryostudio::PlatePrepResult prep = cryostudio::preparePlateRun(*props, input);
  check(prep.scTable.has_value(), "app prep builds a supercritical table (not a silent E0)");
  check(!prep.table.has_value(), "app prep leaves the two-phase table slot empty for supercritical");
  cryo::PlateSimResult appResult =
      cryo::plate::simulatePlate(prep.input, prep.table, nullptr, {}, std::nullopt, prep.scTable);
  for (const cryo::SimWarning& w : prep.warnings) appResult.warnings.push_back(w);
  check(appResult.channels.has_value(), "app-path supercritical solve carries channels (solved sc)");
  check(appResult.channels.has_value() && appResult.channels->phase.has_value() &&
            *appResult.channels->phase == cryo::ChannelPhase::Supercritical,
        "app-path channels.phase == supercritical");
  check(hasCode(appResult.warnings, "SC_EXPERIMENTAL"),
        "app-path supercritical result is loudly EXPERIMENTAL (SC_EXPERIMENTAL emitted)");
  check(appResult.provenance.has_value() && appResult.provenance->engineVersion == std::string(cryo::E7_SC_ENGINE_VERSION),
        "app-path supercritical result stamps the e7-sc provenance");

  // --- ENGINE PATH: build the table directly (the golden-test invocation) + simulatePlate --------
  // Replicate the worker RANGE band the prep uses, then build via the same ScPropsSource adapter.
  const std::string fluid = "R744";
  const double P = 8000000.0;
  const double Tin = 305;
  double totalPower = 0;
  for (const cryo::HeatSourceRect& s : input.load.sources)
    if (s.power > 0) totalPower += s.power;
  const double hIn = props->props("H", "T", Tin, "P", P, fluid);
  const double hAdb = hIn + (1.5 * totalPower) / 0.015;
  const double tExit = props->props("T", "H", hAdb, "P", P, fluid);
  const double tHi = std::max(Tin + 60.0, tExit + 100.0);
  cryo::plate::ScPropsSource src;
  src.Pcrit = props->Pcrit(fluid);
  cryo::PropsAPI* papi = props.get();
  src.at = [papi, P, fluid](char output, double T) -> double {
    try {
      switch (output) {
        case 'C': return papi->props("C", "T", T, "P", P, fluid);
        case 'H': return papi->props("H", "T", T, "P", P, fluid);
        case 'D': return papi->props("D", "T", T, "P", P, fluid);
        case 'V': return papi->props("V", "T", T, "P", P, fluid);
        case 'L': return papi->props("L", "T", T, "P", P, fluid);
        default: return std::nan("");
      }
    } catch (...) {
      return std::nan("");
    }
  };
  cryo::plate::ScBuildResult built = cryo::plate::buildSupercriticalPropTable(src, fluid, Tin, tHi, P);
  check(built.ok, "engine-path sc table builds");
  if (built.ok) {
    cryo::PlateSimInput engineInput = input;
    engineInput.channels->inletEnthalpy = built.table.h.front();
    cryo::PlateSimResult engineResult = cryo::plate::simulatePlate(
        engineInput, std::nullopt, nullptr, {}, std::nullopt, built.table);
    // The app path and the engine path build the SAME table over the SAME band ⇒ byte-identical.
    check(appResult.Tmax == engineResult.Tmax,
          "app-path Tmax is byte-identical to the direct engine-path solve");
    check(appResult.channels.has_value() && engineResult.channels.has_value() &&
              appResult.channels->mixedExitTemperature == engineResult.channels->mixedExitTemperature,
          "app-path mixedExitTemperature is byte-identical to the engine path");
  }

  // --- (2) REFUSAL: a sub-Pcrit spec surfaces SC_SUBCRITICAL_PRESSURE via the app prep -----------
  const cryo::PlateSimInput sub = supercriticalSampleInput(6000000.0);  // 6 MPa < Pcrit(R744)
  cryostudio::PlatePrepResult refusal = cryostudio::preparePlateRun(*props, sub);
  check(!refusal.scTable.has_value(), "app prep refuses a sub-Pcrit supercritical spec (no table)");
  check(hasCode(refusal.warnings, "SC_SUBCRITICAL_PRESSURE"),
        "app prep emits the critical SC_SUBCRITICAL_PRESSURE refusal");
  cryo::PlateSimResult refusalResult = cryo::plate::simulatePlate(
      refusal.input, refusal.table, nullptr, {}, std::nullopt, refusal.scTable);
  check(!refusalResult.channels.has_value(),
        "the refused supercritical spec falls through to the bare E0 result (no channels)");
  check(!hasCode(refusalResult.warnings, "SC_EXPERIMENTAL"),
        "the refusal carries no SC_EXPERIMENTAL (no supercritical solve produced a result)");
}

// The δ-final deferred BLOCKER (persist F1 / regress#1), resolved at integration: the native APP
// path must genuinely solve a single-phase spec instead of silently degrading to E0 with
// SP_PROPS_RANGE. (1) The WATERBLOCK PRESET, assembled through the REAL app path (AppState::
// loadPlateDesignPreset → plateInput → preparePlateRun → simulatePlate with the prep's
// LiquidPropTable), solves single-phase and matches the engine-path golden physics: mixed exit
// T = 300 + 200/(ṁ·cp) ≈ 302.4 K (the plate-sp-waterblock headline — geometry-independent at
// energy closure). (2) The refusal/fallback semantics are unchanged for absent tables: an
// unreadable fluid returns a null table and the solve degrades to E0 with exactly one critical
// SP_PROPS_RANGE (the β dedup discipline).
// E15/M0 (D-E15-3/4): the prep-owned coolant warning remap and the authored-fluid prep path.
//   * remapCoolantWarnings on a dome-less prep: SP_BOILING_ONSET becomes COOLANT_TABLE_CEILING
//     with the peak parsed out of the closure's text; SP_HIGH_EXIT_DT is dropped; every other
//     warning rides through in order. On a Water (non-dome-less) prep the vector is a byte no-op.
//   * prepareSinglePhaseRun with an authored MEG-30 % spec at 263.15 K builds the INCOMP table
//     (64 knots, freezeT present, inlet anchored at h.front()); at 258 K — below the realized
//     258.574 K freeze point — it refuses with COOLANT_BELOW_FREEZE and no table; the library IPA
//     spec at 250 K builds a dome-less table whose Tsat is the 300 K band top.
void checkCoolantPrepAndRemap() {
  cryo::LiquidPropTable meg;
  meg.fluid = "INCOMP::MEG-30%";
  meg.Tsat = 373.15;
  cryostudio::PlatePrepResult prep;
  prep.liquidTable = meg;
  prep.coolantDomeless = true;
  std::vector<cryo::SimWarning> ws = {
      {"ENERGY_IMBALANCE", cryo::WarningSeverity::Warning, "x"},
      cryo::plate::spBoilingOnset(541.24, 373.15),
      cryo::plate::spHighExitDt(40.0, 110.0),
      {"SP_PROPS_RANGE", cryo::WarningSeverity::Info, "clamp"},
  };
  cryostudio::remapCoolantWarnings(prep, ws);
  check(ws.size() == 3, "remap: SP_HIGH_EXIT_DT dropped, the rest kept");
  check(ws.size() == 3 && ws[0].code == "ENERGY_IMBALANCE" && ws[2].code == "SP_PROPS_RANGE",
        "remap: order preserved around the remapped row");
  check(ws.size() == 3 && ws[1].code == "COOLANT_TABLE_CEILING" &&
            ws[1].severity == cryo::WarningSeverity::Warning,
        "remap: SP_BOILING_ONSET → COOLANT_TABLE_CEILING (warning)");
  check(ws.size() == 3 &&
            ws[1].message ==
                "Single-phase coolant INCOMP::MEG-30%: peak wall temperature 541.24 K crossed the "
                "fluid's property-validity ceiling T = 373.15 K — this fluid has no boiling model; "
                "the property fit is extrapolated past its range above the ceiling and h near the "
                "hottest bins is unqualified.",
        "remap: byte-pinned ceiling message with the parsed peak");
  // Water prep: byte no-op.
  cryostudio::PlatePrepResult water;
  water.liquidTable = meg;
  water.coolantDomeless = false;
  std::vector<cryo::SimWarning> ws2 = {cryo::plate::spBoilingOnset(400.0, 393.36),
                                       cryo::plate::spHighExitDt(40.0, 93.0)};
  const std::vector<cryo::SimWarning> before = ws2;
  cryostudio::remapCoolantWarnings(water, ws2);
  bool same = ws2.size() == before.size();
  for (std::size_t i = 0; same && i < ws2.size(); ++i)
    same = ws2[i].code == before[i].code && ws2[i].severity == before[i].severity &&
           ws2[i].message == before[i].message;
  check(same, "remap: a Water prep is a byte no-op");

  // The authored-fluid prep path through the waterblock preset's input.
  std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
  cryo::app::AppState app;
  app.loadPlateDesignPreset("waterblock");
  cryo::CoolantFluidSpec spec;
  spec.kind = cryo::CoolantFluidKind::Incomp;
  spec.name = "MEG";
  spec.massFraction = 0.3;
  app.plate.channels.inletTemperature = 263.15;
  app.plate.channels.fluid = spec;
  std::optional<cryo::PlateSimInput> input = app.plateInput();
  check(input.has_value() && input->channels.has_value() &&
            input->channels->refrigerant == "INCOMP::MEG-30%",
        "coolant prep: the effective spec names INCOMP::MEG-30%");
  if (!input) return;
  cryostudio::SinglePhasePrepResult sp = cryostudio::prepareSinglePhaseRun(*props, *input, &spec);
  check(sp.liquidTable.has_value() && sp.liquidTable->T.size() == 64 &&
            sp.liquidTable->freezeT.has_value() && sp.coolantDomeless,
        "coolant prep: MEG-30% at 263.15 K builds a 64-knot dome-less table with freezeT");
  check(sp.liquidTable.has_value() && sp.liquidTable->T.front() == 263.15 &&
            sp.input.channels->inletEnthalpy == sp.liquidTable->h.front(),
        "coolant prep: the inlet is anchored at the low knot (h.front())");
  check(sp.warnings.empty(), "coolant prep: an in-range authored MEG run emits no prep warning");
  // Below the freeze point: refuse.
  app.plate.channels.inletTemperature = 258.0;
  input = app.plateInput();
  cryostudio::SinglePhasePrepResult frozen =
      cryostudio::prepareSinglePhaseRun(*props, *input, &spec);
  check(!frozen.liquidTable.has_value() && hasCode(frozen.warnings, "COOLANT_BELOW_FREEZE"),
        "coolant prep: an inlet below freezeT refuses with COOLANT_BELOW_FREEZE");
  // Library IPA at 250 K: dome-less, Tsat = the band top.
  cryo::CoolantFluidSpec ipa;
  ipa.kind = cryo::CoolantFluidKind::Library;
  ipa.name = "IPA";
  app.plate.channels.inletTemperature = 250.0;
  app.plate.channels.fluid = ipa;
  input = app.plateInput();
  cryostudio::SinglePhasePrepResult lib = cryostudio::prepareSinglePhaseRun(*props, *input, &ipa);
  check(lib.liquidTable.has_value() && lib.coolantDomeless && lib.liquidTable->Tsat == 300.0 &&
            lib.liquidTable->T.front() == 250.0 && lib.liquidTable->freezeT == 184.0,
        "coolant prep: library IPA at 250 K builds a dome-less table with Tsat = 300 K");
  // Absent spec on the same input (refrigerant "Water" from the preset path) stays the HEOS arm.
  app.plate.channels.inletTemperature = 300.0;
  app.plate.channels.fluid.reset();
  input = app.plateInput();
  cryostudio::SinglePhasePrepResult water2 = cryostudio::prepareSinglePhaseRun(*props, *input);
  check(water2.liquidTable.has_value() && !water2.coolantDomeless &&
            !water2.liquidTable->freezeT.has_value() && water2.warnings.empty(),
        "coolant prep: the absent path is the HEOS Water arm (no freezeT, no warning)");
}

void checkSinglePhaseAppPath() {
  std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();

  // --- (1) APP PATH: the waterblock preset through the real assembly + prep + solve --------------
  cryo::app::AppState st;
  st.loadPlateDesignPreset("waterblock");
  const std::optional<cryo::PlateSimInput> input = st.plateInput();
  check(input.has_value(), "the loaded waterblock preset assembles a plate input");
  if (!input.has_value()) return;
  check(input->channels.has_value() && input->channels->phase.has_value() &&
            *input->channels->phase == cryo::ChannelPhase::SinglePhase,
        "the assembled waterblock input carries a single-phase channel spec");

  cryostudio::PlatePrepResult prep = cryostudio::preparePlateRun(*props, *input);
  check(prep.liquidTable.has_value(),
        "app prep builds the Water LiquidPropTable (the BLOCKER wiring — not a silent E0)");
  check(!prep.table.has_value() && !prep.scTable.has_value(),
        "app prep leaves the two-phase/supercritical slots empty for single-phase");
  cryo::PlateSimResult r = cryo::plate::simulatePlate(prep.input, prep.table, nullptr, {},
                                                      prep.liquidTable, prep.scTable);
  for (const cryo::SimWarning& w : prep.warnings) r.warnings.push_back(w);
  check(r.ok, "app-path waterblock single-phase solve succeeds");
  check(r.channels.has_value() && r.channels->phase.has_value() &&
            *r.channels->phase == cryo::ChannelPhase::SinglePhase,
        "app-path channels.phase == singlePhase (the sp march ran, not the E0 fall-through)");
  check(!hasCode(r.warnings, "SP_PROPS_RANGE"),
        "app-path waterblock solve carries no SP_PROPS_RANGE (the table was built)");
  check(r.provenance.has_value() &&
            r.provenance->engineVersion == std::string(cryo::E7_SP_ENGINE_VERSION),
        "app-path single-phase result stamps the e7-sp provenance");
  // Mixed exit T tracks the sp-golden physics: inlet + Q/(ṁ·cp(Tin)) with REAL Water cp — the
  // analytic reference is self-consistent with the same props backend (≈ 302.4 K).
  double totalPower = 0;
  for (const cryo::HeatSourceRect& s : input->load.sources)
    if (s.power > 0) totalPower += s.power;
  const double cpIn = props->props("C", "T", *input->channels->inletTemperature, "P",
                                   input->channels->inletPressure, "Water");
  const double analytic =
      *input->channels->inletTemperature + totalPower / (input->channels->mdotTotal * cpIn);
  check(r.channels.has_value() && r.channels->mixedExitTemperature.has_value() &&
            std::abs(*r.channels->mixedExitTemperature - analytic) < 0.1 &&
            std::abs(*r.channels->mixedExitTemperature - 302.4) < 0.5,
        "app-path waterblock mixed exit T matches the engine-path golden physics (~302.4 K)");

  // --- (2) FALLBACK: an unreadable fluid still degrades to E0 with ONE critical SP_PROPS_RANGE ---
  cryo::PlateSimInput bad = *input;
  bad.channels->refrigerant = "NOTAFLUID";
  cryostudio::PlatePrepResult badPrep = cryostudio::preparePlateRun(*props, bad);
  check(!badPrep.liquidTable.has_value(), "app prep returns no table for an unreadable fluid");
  check(badPrep.warnings.empty(),
        "the prep emits NO warning itself (dedup — the dispatch is the sole SP_PROPS_RANGE emitter)");
  cryo::PlateSimResult fb = cryo::plate::simulatePlate(badPrep.input, badPrep.table, nullptr, {},
                                                       badPrep.liquidTable, badPrep.scTable);
  int spPropsRangeCount = 0;
  for (const cryo::SimWarning& w : fb.warnings)
    if (w.code == "SP_PROPS_RANGE") ++spPropsRangeCount;
  check(spPropsRangeCount == 1,
        "the failed-table solve degrades to E0 with exactly one critical SP_PROPS_RANGE");
  check(!fb.channels.has_value(), "the degraded solve carries no channels result (E0)");

  // --- (3) COLUMN-WISE PIN (cap-review MINOR 2): the plate-sp-waterblock golden INPUT through
  // the app prep + solve, pinned field-by-field against the committed expected fixture within the
  // case's own toleranceGates (dTmaxK 0.001, rjcRelTol/mdotRelTol 5e-4). A transport-column
  // corruption in buildAppLiquidPropTable (a μ/k off-by-one) leaves the energy-balance exit T
  // untouched but wrecks hMean/dP/Rjc — these pins close that hole. Values copied from the
  // native self-golden validation/golden/expected/native-sp/plate-sp-waterblock.json (E18 2D.5,
  // re-minted by E18 2D.8 at engine e7-sp-native-1.1.0, which moved Tmax 325.1648 to 324.7666 K,
  // Rjc 0.11013 to 0.10766 K/W, dP 63.46 to 64.29 Pa and hMean 2277.6 to 2405.7: the section
  // between the ports, one leg's shape and the channel flux, [F] ruling 44; re-minted again by the
  // 2D.8 amendment inside the same engine version, which moved Tmax 324.7666 to 326.4179 K, Rjc
  // 0.10766 to 0.11817 K/W, dP 64.29 to 64.34 Pa and hMean 2405.7 to 1982.2: the walls of the
  // inlet port region take the developed h, [F] amendments of 2026-11-24;
  // plate::singlephase_golden_test byte-gates it). Since spec 2D the
  // native single-phase model departs from the web oracle (expected/wasm-cpu/), which pinned
  // Tmax 367.2005589477206 K, Rjc 0.32401749076924147 K/W, dP 29.11 Pa and hMean 628.5 here.
  // Re-copy these literals whenever that golden is regenerated.
  {
    cryo::PlateSimInput gin;
    gin.mesh = cryo::plate::generateSamplePlate();
    gin.voxelSize = 0.001;
    gin.material = cryo::PlateMaterial{"copper", 390};
    gin.hCoolant = 5000;
    gin.Tcoolant = 300;
    gin.wettedMode = cryo::WettedMode::InternalChannels;
    gin.load.sources.push_back(cryo::HeatSourceRect{0.01, 0.01, 0.04, 0.04, 200, std::nullopt});
    cryo::ChannelFlowSpec spec;
    spec.refrigerant = "Water";
    spec.mdotTotal = 0.02;
    spec.inletPressure = 200000.0;
    spec.inletEnthalpy = 0;
    spec.phase = cryo::ChannelPhase::SinglePhase;
    spec.inletTemperature = 300;
    cryo::PortBox gInlet;
    gInlet.min = {0.0015, 0, 0};
    gInlet.max = {0.004, 0.06, 0.008};
    cryo::PortBox gOutlet;
    gOutlet.min = {0.056, 0, 0};
    gOutlet.max = {0.0585, 0.06, 0.008};
    spec.inlet = gInlet;
    spec.outlet = gOutlet;
    spec.maxOuterIterations = 30;
    gin.channels = spec;

    cryostudio::PlatePrepResult gp = cryostudio::preparePlateRun(*props, gin);
    check(gp.liquidTable.has_value(), "sp golden pin: app prep builds the table");
    cryo::PlateSimResult gr = cryo::plate::simulatePlate(gp.input, gp.table, nullptr, {},
                                                         gp.liquidTable, gp.scTable);
    check(gr.ok && gr.channels.has_value(), "sp golden pin: app-path solve ok with channels");
    if (gr.ok && gr.channels.has_value()) {
      const auto relOk = [](double a, double e, double tol) {
        return std::abs(a - e) <= tol * std::max(1.0, std::abs(e));
      };
      // Case gates: dTmaxK 0.001, rjcRelTol 0.0005, mdotRelTol 0.0005.
      check(std::abs(gr.Tmax - 326.4179045398034) <= 0.001, "sp golden pin: Tmax");
      check(std::abs(gr.TbaseAvg - 323.6345355282324) <= 0.001, "sp golden pin: TbaseAvg");
      check(relOk(gr.Rjc, 0.11817267764116196, 0.0005), "sp golden pin: Rjc");
      check(gr.channels->mixedExitTemperature.has_value() &&
                std::abs(*gr.channels->mixedExitTemperature - 302.39233629901804) <= 0.001,
            "sp golden pin: mixedExitTemperature");
      check(relOk(gr.channels->totalDP, 64.32334652746684, 0.0005), "sp golden pin: totalDP");
      check(gr.channels->channels.size() == 5, "sp golden pin: 5 channels");
      if (gr.channels->channels.size() == 5) {
        const double expDP[5] = {64.34054729764466, 64.31057201290969, 64.30030434389482,
                                 64.31581787619507, 64.3494937857322};
        const double expH[5] = {1982.2163344459693, 1982.4952105147818, 1982.5908561974109,
                                1982.4467090467815, 1982.1341799220068};
        for (int i = 0; i < 5; ++i) {
          const cryo::ChannelResult& ch = gr.channels->channels[static_cast<std::size_t>(i)];
          check(relOk(ch.mdot, 0.004, 0.0005), "sp golden pin: per-channel mdot");
          check(relOk(ch.dP, expDP[i], 0.0005), "sp golden pin: per-channel dP");
          // hMean is THE transport-column-sensitive value (h = Nu·k/Dh via μ through Re).
          check(relOk(ch.hMean, expH[i], 0.0005), "sp golden pin: per-channel hMean");
        }
      }
    }
  }
}

void checkTransientWaterTecAppPath() {
  cryo::app::AppState st;
  st.loadPlateDesignPreset("waterblock");
  st.plate.voxelSize = 0.001;
  st.plate.material = cryo::PlateMaterial{"copper", 390, 8960.0, 385.0};
  auto& die = st.plate.load.sources.front();
  die.power = 20;
  die.tec = cryo::TecStageSpec{57, 66, 6.4, 14.4, 300, 3, std::nullopt};
  auto rig = st.plateInput();
  check(rig && rig->channels && rig->channels->inletTemperature && rig->load.sources.front().tec,
        "water TEC: preset assembles the authored module and water inlet");
  if (!rig || !rig->channels || !rig->channels->inletTemperature) return;
  cryo::plate::TransientInput input;
  input.plate = *rig;
  input.profiles = {{"die", cryo::plate::stepProfile(20, 25, 1.0)}};

  // At low flow the heat load determines the table span. Compare the same 60 W pulse with
  // the module switched on and removed, then ensure the sizing probe did not change the input.
  auto sizing = input;
  sizing.plate.channels->mdotTotal = 0.001;
  sizing.plate.hAmbient = 50;
  sizing.plate.Tambient = 295;
  sizing.profiles.front().profile = cryo::plate::stepProfile(20, 60, 1.0);
  auto props = cryo::makeCoolPropBackend();
  auto prep = cryostudio::prepareTransientPlateRun(*props, sizing, nullptr);
  sizing.plate.load.sources.front().tec.reset();
  auto passive = cryostudio::prepareTransientPlateRun(*props, sizing, nullptr);
  check(prep.liquidTable && passive.liquidTable &&
            prep.liquidTable->T.back() > passive.liquidTable->T.back() + 1.0 &&
            passive.liquidTable->T.back() > *rig->channels->inletTemperature + 20.0 &&
            prep.liquidTable->T.front() <= *sizing.plate.Tambient && !prep.liquidTable->saturationByPressure.empty() &&
            std::abs(cryo::plate::LiquidInterp(*prep.liquidTable).TfromH(prep.input.channels->inletEnthalpy) -
                     *rig->channels->inletTemperature) < 0.05 &&
            prep.input.load.sources.front().power == 20 && prep.input.load.sources.front().tec,
        "water TEC prep sizes liquid properties for the pulse plus electrical input and preserves the seed");

  // Send the original preset inlet and untouched program through the UI's worker mailbox. The
  // worker owns the actual CoolProp table and must retain it with the job for subsequent steps.
  cryostudio::SolverThread solver;
  const cryo::app::EngineJobToken token{cryo::app::EngineJobKind::Plate, 184};
  cryo::plate::TransientSpec spec;
  spec.durationS = 2;
  spec.step.dtMaxS = 1;
  solver.submitTransient(input, spec, token);
  std::optional<cryostudio::SolverThread::TransientDone> done;
  for (int i = 0; i < 20000 && !done; ++i) {
    done = solver.takeTransientResult();
    if (!done) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  check(done && done->token == token && done->result && done->result->ok,
        "water TEC: worker completed the prescribed-inlet transient on the generated waterblock");
  if (!done || !done->result || !done->result->ok) {
    if (done && done->result) std::fprintf(stderr, "water TEC worker: %s\n", done->result->error.value_or("").c_str());
    return;
  }
  const auto& run = *done->result;
  check(run.timeS.size() == 3 && run.timeS.back() == 2 && run.lastStep.channels &&
            run.lastStep.channels->converged && run.lastStep.tecStages && run.lastStep.tecStages->size() == 1 &&
            run.lastStep.tecStages->front().Qc == 25 && run.energyLedger.size() == run.timeS.size(),
        "water TEC: worker result contains final water, scheduled die and active module quantities");
  if (run.energyLedger.size() == 3) {
    const auto& end = run.energyLedger.back();
    check(end.tecElectricalW && end.waterEnthalpyGainW && *end.waterEnthalpyGainW > 0 &&
              std::abs(end.qInW - (25 + *end.tecElectricalW)) < 0.01 && end.relError < 0.01,
          "water TEC: worker's last interval balances payload and electrical input with water and storage");
  }
}

// E14/M4 (native-only): the single-phase and supercritical preps size their property tables from
// the plate's TOTAL power when a body is a mesh-backed COMPONENT — a tagged component die carries
// all of its watts as body power. The same watts authored as a component body or as a rect must
// build the SAME table. Before the fix a component-only single-phase design got the 10 K minimum
// span while its bulk rise here is ~12 K (200 W / (0.004 kg/s * cp)), so the coolant left the
// table and clamped; a component-only supercritical design got the flat Tin + 100 K band whatever
// its power. An UNTAGGED analytic box body (region-bearing or not) shipped at v0.10.0 with the
// rect-only span, so it must keep that span byte-for-byte (absent => byte-identical, no engine
// bump): the box-only pins below fail if the `component` gate is dropped or widened to `regions`.
void checkBodyPowerTableSpan() {
  std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
  cryo::app::AppState st;
  st.loadPlateDesignPreset("waterblock");
  const std::optional<cryo::PlateSimInput> base = st.plateInput();
  check(base.has_value() && base->channels.has_value(),
        "body table span: the waterblock preset assembles a single-phase input");
  if (!base.has_value() || !base->channels.has_value()) return;
  cryo::SourceBodySpec die;
  die.id = "die";
  die.x = 0.02;
  die.y = 0.02;
  die.w = 0.02;
  die.d = 0.02;
  die.h = 0.002;
  die.power = 200;
  cryo::SourceBodySpec box = die;  // the same footprint and watts, an untagged analytic box
  die.component = 1;               // preparePlateRun reads only the watts, so no mesh is needed
  cryo::PlateSimInput asRect = *base;
  asRect.channels->mdotTotal = 0.004;
  asRect.load.sources = {cryo::HeatSourceRect{0.02, 0.02, 0.02, 0.02, 200, std::string("die")}};
  asRect.sourceBodies.clear();
  cryo::PlateSimInput asBody = asRect;
  asBody.load.sources.clear();
  asBody.sourceBodies = {die};
  const cryostudio::PlatePrepResult rectPrep = cryostudio::preparePlateRun(*props, asRect);
  const cryostudio::PlatePrepResult bodyPrep = cryostudio::preparePlateRun(*props, asBody);
  check(rectPrep.liquidTable.has_value() && bodyPrep.liquidTable.has_value(),
        "body table span: both single-phase preps build a liquid table");
  if (rectPrep.liquidTable.has_value() && bodyPrep.liquidTable.has_value()) {
    const double Tin = *asBody.channels->inletTemperature;
    const double cpIn =
        props->props("C", "T", Tin, "P", asBody.channels->inletPressure, "Water");
    const double span = 1.5 * 200.0 / (asBody.channels->mdotTotal * cpIn);
    check(span > 10.0 && bodyPrep.liquidTable->T.back() >= Tin + span - 1e-9,
          "body table span: body watts widen the single-phase span past the 10 K floor");
    check(bodyPrep.liquidTable->T == rectPrep.liquidTable->T,
          "body table span: 200 W as a component body builds the 200 W rect's single-phase table");

    // The box-only pins: an untagged box body (with or without regions) keeps the rect-only span,
    // i.e. the table of the same design with no power at all (the 10 K floor), not the 200 W one.
    cryo::PlateSimInput noPower = asRect;
    noPower.load.sources.clear();
    cryo::PlateSimInput asBox = noPower;
    asBox.sourceBodies = {box};
    cryo::PlateSimInput asRegionBox = asBox;
    asRegionBox.sourceBodies[0].regions = {
        cryo::HeatRegionSpec{"hot", 0.0, 0.0, 0.0, 0.01, 0.01, 0.001, 100.0}};
    const cryostudio::PlatePrepResult zeroPrep = cryostudio::preparePlateRun(*props, noPower);
    const cryostudio::PlatePrepResult boxPrep = cryostudio::preparePlateRun(*props, asBox);
    const cryostudio::PlatePrepResult regionPrep =
        cryostudio::preparePlateRun(*props, asRegionBox);
    check(zeroPrep.liquidTable.has_value() && boxPrep.liquidTable.has_value() &&
              regionPrep.liquidTable.has_value(),
          "body table span: the box-only single-phase preps build a liquid table");
    if (zeroPrep.liquidTable.has_value() && boxPrep.liquidTable.has_value() &&
        regionPrep.liquidTable.has_value()) {
      check(std::abs(boxPrep.liquidTable->T.back() - (Tin + 10.0)) < 1e-9 &&
                boxPrep.liquidTable->T == zeroPrep.liquidTable->T &&
                boxPrep.liquidTable->T != bodyPrep.liquidTable->T,
            "body table span: an untagged box body keeps the rect-only 10 K single-phase span");
      check(regionPrep.liquidTable->T == zeroPrep.liquidTable->T,
            "body table span: a region-bearing box body keeps the rect-only single-phase span");
    }
  }

  cryo::PlateSimInput scRect = supercriticalSampleInput(8e6);
  cryo::PlateSimInput scBody = scRect;
  die.power = 900;
  scBody.load.sources.clear();
  scBody.sourceBodies = {die};
  const cryostudio::PlatePrepResult scRectPrep = cryostudio::preparePlateRun(*props, scRect);
  const cryostudio::PlatePrepResult scBodyPrep = cryostudio::preparePlateRun(*props, scBody);
  check(scRectPrep.scTable.has_value() && scBodyPrep.scTable.has_value() &&
            scBodyPrep.scTable->T == scRectPrep.scTable->T,
        "body table span: 900 W as a component body builds the 900 W rect's supercritical band");

  // Box-only: the same 900 W as an untagged box body (and a region-bearing one) keeps the
  // rect-only band, which is the zero-power band, and not the 900 W component band.
  cryo::PlateSimInput scNoPower = scRect;
  scNoPower.load.sources.clear();
  cryo::PlateSimInput scBox = scNoPower;
  box.power = 900;
  scBox.sourceBodies = {box};
  cryo::PlateSimInput scRegionBox = scBox;
  scRegionBox.sourceBodies[0].regions = {
      cryo::HeatRegionSpec{"hot", 0.0, 0.0, 0.0, 0.01, 0.01, 0.001, 400.0}};
  const cryostudio::PlatePrepResult scZeroPrep = cryostudio::preparePlateRun(*props, scNoPower);
  const cryostudio::PlatePrepResult scBoxPrep = cryostudio::preparePlateRun(*props, scBox);
  const cryostudio::PlatePrepResult scRegionPrep = cryostudio::preparePlateRun(*props, scRegionBox);
  check(scZeroPrep.scTable.has_value() && scBoxPrep.scTable.has_value() &&
            scRegionPrep.scTable.has_value() && scBoxPrep.scTable->T == scZeroPrep.scTable->T &&
            scRegionPrep.scTable->T == scZeroPrep.scTable->T &&
            scBoxPrep.scTable->T != scBodyPrep.scTable->T,
        "body table span: an untagged (or region-bearing) box body keeps the rect-only "
        "supercritical band");
}

// Cap-review MAJOR 1 (pre-existing, adjacent to the faa2356 sp fix): the native APP path never
// built the nucleatePool bath SatTable — web routes wettedMode==='bath' → prepareBathRun
// (engine.worker.ts:75-79), but the native preparePlateRun had NO bath branch, so the shipped
// "LN2 pot" preset (Nitrogen, CoolProp-sourced) hit runBath's critical BATH_TABLE_MISSING and
// returned a bare grid via every app/CLI seam, while the web app solves it fine. Dry-ice
// (naturalConvection/IPA) and Novec 649 (embedded table) were unaffected. This drives the REAL
// assembly (loadPlateDesignPreset("ln2-pot") → plateInput → preparePlateRun → simulatePlate) and
// pins the headline + bath readouts column-wise against the α plate-bath-ln2-pot golden expected
// (the web oracle) within the case's own gates.
void checkBathAppPath() {
  std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();

  cryo::app::AppState st;
  st.loadPlateDesignPreset("ln2-pot");
  st.plate.voxelSize = 0.002;  // the golden case's voxel (the preset seeds mesh/config, not voxel)
  const std::optional<cryo::PlateSimInput> input = st.plateInput();
  check(input.has_value(), "the loaded LN2 pot preset assembles a plate input");
  if (!input.has_value()) return;
  check(input->wettedMode == cryo::WettedMode::Bath && input->bath.has_value() &&
            input->bath->family == cryo::BathFamily::NucleatePool &&
            input->bath->fluid == "Nitrogen",
        "the assembled LN2 pot input carries a Nitrogen nucleatePool bath spec");

  cryostudio::PlatePrepResult prep = cryostudio::preparePlateRun(*props, *input);
  check(prep.table.has_value(),
        "app prep builds the Nitrogen pool SatTable (not a silent BATH_TABLE_MISSING)");
  check(!prep.liquidTable.has_value() && !prep.scTable.has_value(),
        "app prep leaves the liquid/supercritical slots empty for bath");
  cryo::PlateSimResult r = cryo::plate::simulatePlate(prep.input, prep.table, nullptr, {},
                                                      prep.liquidTable, prep.scTable);
  for (const cryo::SimWarning& w : prep.warnings) r.warnings.push_back(w);
  check(r.ok, "app-path LN2 pot bath solve succeeds");
  check(!hasCode(r.warnings, "BATH_TABLE_MISSING"),
        "app-path LN2 pot carries no BATH_TABLE_MISSING (the table was built)");
  check(hasCode(r.warnings, "BATH_OPEN_ATMOSPHERE"),
        "app-path LN2 pot carries the golden's BATH_OPEN_ATMOSPHERE caveat");
  check(r.bath.has_value(), "app-path LN2 pot carries bath readouts (the bath solve ran)");

  // Column-wise pin vs validation/golden/expected/wasm-cpu/plate-bath-ln2-pot.json within the
  // case gates (dTmaxK 0.001, rjcRelTol 5e-4) + the bath_golden_test readout tolerances.
  const auto relOk = [](double a, double e, double tol) {
    return std::abs(a - e) <= tol * std::max(1.0, std::abs(e));
  };
  check(std::abs(r.Tmax - 85.66786175251585) <= 0.001, "bath golden pin: Tmax");
  check(std::abs(r.TbaseAvg - 85.03317605536036) <= 0.001, "bath golden pin: TbaseAvg");
  check(relOk(r.Rjc, 0.19195455363549813, 0.0005), "bath golden pin: Rjc");
  if (r.bath.has_value()) {
    check(relOk(r.bath->poolDuty, 40.00001373589148, 1e-3), "bath golden pin: poolDuty");
    check(relOk(r.bath->levelFraction, 0.6455883979797363, 1e-3), "bath golden pin: levelFraction");
    check(r.bath->boiloffLh.has_value() &&
              relOk(*r.bath->boiloffLh, 0.8969018725107866, 5e-3),
          "bath golden pin: boiloffLh");
    check(r.bath->chfRatio.has_value() && relOk(*r.bath->chfRatio, 0.34173615272921853, 5e-3),
          "bath golden pin: chfRatio");
    check(r.bath->timeToDryS.has_value() && relOk(*r.bath->timeToDryS, 29.87639765485573, 5e-3),
          "bath golden pin: timeToDryS");
  }

  // FAILURE LEG: an unreadable nucleatePool fluid ⇒ no table from the prep (its warnings are the
  // builder's own, web-mirrored) and the solve surfaces EXACTLY one critical BATH_TABLE_MISSING
  // with no bath readouts (runBath owns the terminal code — mirror of the web discipline).
  cryo::PlateSimInput bad = *input;
  bad.bath->fluid = "NOTAFLUID";
  cryostudio::PlatePrepResult badPrep = cryostudio::preparePlateRun(*props, bad);
  check(!badPrep.table.has_value(), "bath fallback: no table for an unreadable fluid");
  cryo::PlateSimResult fb = cryo::plate::simulatePlate(badPrep.input, badPrep.table, nullptr, {},
                                                       badPrep.liquidTable, badPrep.scTable);
  for (const cryo::SimWarning& w : badPrep.warnings) fb.warnings.push_back(w);
  int bathTableMissing = 0;
  for (const cryo::SimWarning& w : fb.warnings)
    if (w.code == "BATH_TABLE_MISSING") ++bathTableMissing;
  check(bathTableMissing == 1,
        "bath fallback: exactly one critical BATH_TABLE_MISSING from the solve core");
  check(!fb.bath.has_value(), "bath fallback: no bath readouts on the refused solve");
}

// The plate-e0-solvefor-a100 golden input (E0 uniform-h, the α A100 rects at 400 W total with
// mixed R″: GPU die 20, HBM1 35, HBM2-6 absent). Exact literals from
// validation/golden/cases/plate-e0-solvefor-a100.json so the app-path solve pins the golden's
// allowablePower (216.173095703125 W, D-V4-1 bisection — the scenario is multi-source, so the peak
// objective routes it to bisection). solveFor is NOT set here — the app-path test threads it
// through the SESSION state (AppState::plate.solveFor → plateInput).
cryo::PlateSimInput a100SolveForBase() {
  cryo::PlateSimInput input;
  input.mesh = cryo::plate::generateSamplePlate();
  input.voxelSize = 0.001;
  input.material = cryo::PlateMaterial{"copper", 390};
  input.hCoolant = 5000;
  input.Tcoolant = 250;
  input.wettedMode = cryo::WettedMode::InternalChannels;
  input.load.sources = {
      {0.0145, 0.005999999999999998, 0.026, 0.033, 340, std::string("GPU die"),
       std::optional<double>(20)},
      {0.005750000000000002, 0.0049999999999999975, 0.00775, 0.011, 10.000000000000002,
       std::string("HBM1"), std::optional<double>(35)},
      {0.005750000000000002, 0.016999999999999998, 0.00775, 0.011, 10.000000000000002,
       std::string("HBM2")},
      {0.005750000000000002, 0.028999999999999998, 0.00775, 0.011, 10.000000000000002,
       std::string("HBM3")},
      {0.0415, 0.0049999999999999975, 0.00775, 0.011, 10.000000000000002, std::string("HBM4")},
      {0.0415, 0.016999999999999998, 0.00775, 0.011, 10.000000000000002, std::string("HBM5")},
      {0.0415, 0.028999999999999998, 0.00775, 0.011, 10.000000000000002, std::string("HBM6")},
  };
  return input;
}

// E5γ (D-E5-6): the SESSION solve-for-power state must thread through the REAL app path
// (AppState::plate.solveFor → plateInput → preparePlateRun → simulatePlate) and yield the same
// solveForResult the direct engine path produces — pinning the plate-e0-solvefor-a100 golden's
// bisection allowablePower (D-V4-1). The disabled toggle drops solveFor entirely (absent ⇒
// byte-identical to the plain forward solve at the input powers).
void checkSolveForAppPath() {
  std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
  const auto relOk = [](double a, double e, double tol) {
    return std::abs(a - e) <= tol * std::max(1.0, std::abs(e));
  };
  const cryo::PlateSimInput base = a100SolveForBase();

  cryo::app::AppState st;
  st.plate.mesh = std::make_shared<const cryo::TriangleMesh>(base.mesh);
  st.plate.voxelSize = base.voxelSize;
  st.plate.material = base.material;
  st.plate.hCoolant = base.hCoolant;
  st.plate.tcoolantMode = cryo::app::TcoolantMode::Manual;
  st.plate.tcoolantManual = base.Tcoolant;  // effectiveTcoolant() ⇒ 250 K
  st.plate.wettedMode = base.wettedMode;
  st.plate.load = base.load;
  st.plate.solveFor = cryo::app::SolveForUiState{true, "GPU die", 275.0};

  // --- ENABLED: session solveFor threads into the assembled input, then the app path solves it ---
  const std::optional<cryo::PlateSimInput> input = st.plateInput();
  check(input.has_value(), "solveFor app path: the session assembles a plate input");
  if (!input.has_value()) return;
  check(input->solveFor.has_value() && input->solveFor->label == "GPU die" &&
            input->solveFor->maxJunctionTemp == 275.0,
        "solveFor app path: session solveFor threads verbatim into plateInput");

  cryostudio::PlatePrepResult prep = cryostudio::preparePlateRun(*props, *input);
  check(!prep.table.has_value() && !prep.liquidTable.has_value() && !prep.scTable.has_value(),
        "solveFor app path: pure E0 prep is a table-free pass-through");
  cryo::PlateSimResult rApp = cryo::plate::simulatePlate(prep.input, prep.table, nullptr, {},
                                                         prep.liquidTable, prep.scTable);
  for (const cryo::SimWarning& w : prep.warnings) rApp.warnings.push_back(w);
  check(rApp.ok && rApp.solveForResult.has_value(),
        "solveFor app path: the E0 solve carries a solveForResult");
  if (rApp.solveForResult.has_value()) {
    const cryo::SolveForResult& sfr = *rApp.solveForResult;
    // D-V4-1: this A100 scenario is MULTI-SOURCE (GPU die + HBM1-6), so the peak objective routes it
    // to the EXACT bisection (the affine closed form is exact only for a single powered source).
    check(sfr.label == "GPU die" && sfr.method == "bisection" && sfr.converged,
          "solveFor app path: bisection method, converged, matched label");
    check(sfr.allowablePower.has_value() &&
              relOk(*sfr.allowablePower, 216.173095703125, 5e-4),
          "solveFor app path: allowablePower pins the plate-e0-solvefor-a100 golden 216.173 W");
    check(sfr.achievedJunctionTemp.has_value() &&
              std::abs(*sfr.achievedJunctionTemp - 275.0) < 0.01,
          "solveFor app path: achieved PEAK junction recovers the 275 K limit");
  }

  // --- the app-path result is bit-identical to the DIRECT engine path for the same input ---
  cryo::PlateSimInput ref = base;
  ref.solveFor = cryo::SolveForSpec{"GPU die", 275.0};
  cryo::PlateSimResult rRef = cryo::plate::simulatePlate(ref, std::nullopt);
  check(rRef.solveForResult.has_value() && rApp.solveForResult.has_value() &&
            rApp.solveForResult->allowablePower == rRef.solveForResult->allowablePower &&
            rApp.solveForResult->solves == rRef.solveForResult->solves,
        "solveFor app path: allowablePower + solves are bit-identical to the direct engine path");

  // --- DISABLED: the toggle off drops solveFor; the solve is byte-identical to the forward solve ---
  st.plate.solveFor.enabled = false;
  const std::optional<cryo::PlateSimInput> inputOff = st.plateInput();
  check(inputOff.has_value() && !inputOff->solveFor.has_value(),
        "solveFor app path: disabling the toggle drops solveFor from the assembled input");
  cryostudio::PlatePrepResult prepOff = cryostudio::preparePlateRun(*props, *inputOff);
  cryo::PlateSimResult rOff = cryo::plate::simulatePlate(prepOff.input, prepOff.table, nullptr, {},
                                                         prepOff.liquidTable, prepOff.scTable);
  check(!rOff.solveForResult.has_value(),
        "solveFor app path: no solveForResult when the toggle is off");
  cryo::PlateSimResult rFwd = cryo::plate::simulatePlate(base, std::nullopt);
  check(rOff.Tmax == rFwd.Tmax && rOff.TbaseAvg == rFwd.TbaseAvg && rOff.Rjc == rFwd.Rjc &&
            !rFwd.solveForResult.has_value(),
        "solveFor app path: toggle-off is byte-identical to the forward solve (absent ⇒ identical)");
}

bool noCritical(const std::vector<cryo::SimWarning>& warnings) {
  for (const cryo::SimWarning& w : warnings)
    if (w.severity == cryo::WarningSeverity::Critical) return false;
  return true;
}

// This lane — the four E7 mode-showcase presets through the REAL native app path
// (loadPlateDesignPreset → plateInput → preparePlateRun → simulatePlate), the seam the SolverThread
// drives. Each must SOLVE with its expected caveat and NO critical warning. Physics are sourced
// from the validated golden inputs (novec-closed / water-vac / tec-flooded / sc-sco2-mild); the web
// twin is designPresets.test.ts "E7 mode-showcase presets — app-path solve".
cryo::PlateSimResult runPresetAppPath(cryo::PropsAPI& props, const std::string& id, double voxel,
                                      std::optional<cryo::PlateSimInput>& inputOut) {
  cryo::app::AppState st;
  st.loadPlateDesignPreset(id);
  st.plate.voxelSize = voxel;
  inputOut = st.plateInput();
  if (!inputOut.has_value()) {
    check(false, "preset assembles a plate input");
    return {};
  }
  cryostudio::PlatePrepResult prep = cryostudio::preparePlateRun(props, *inputOut);
  cryo::PlateSimResult r = cryo::plate::simulatePlate(prep.input, prep.table, nullptr, {},
                                                      prep.liquidTable, prep.scTable);
  for (const cryo::SimWarning& w : prep.warnings) r.warnings.push_back(w);
  return r;
}

void checkShowcasePresetAppPaths() {
  std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
  std::optional<cryo::PlateSimInput> in;

  // novec-immersion — closed-loop nucleatePool Novec 649 (BATH_CONDENSER_ASSUMED).
  cryo::PlateSimResult novec = runPresetAppPath(*props, "novec-immersion", 0.002, in);
  check(in.has_value() && in->bath.has_value() && in->bath->fluid == "Novec649" &&
            in->bath->loop.has_value() && *in->bath->loop == cryo::BathLoop::Closed,
        "novec-immersion assembles a closed-loop Novec 649 nucleatePool bath");
  check(novec.ok, "app-path novec-immersion solves");
  check(hasCode(novec.warnings, "BATH_CONDENSER_ASSUMED"),
        "app-path novec-immersion carries BATH_CONDENSER_ASSUMED (closed loop)");
  check(novec.bath.has_value(), "app-path novec-immersion carries bath readouts");
  check(noCritical(novec.warnings), "app-path novec-immersion: no critical warning");

  // water-vacuum-bath — sub-atmospheric water pool (BATH_LOWPR_COOPER; open loop).
  cryo::PlateSimResult wv = runPresetAppPath(*props, "water-vacuum-bath", 0.002, in);
  check(in.has_value() && in->bath.has_value() && in->bath->fluid == "Water" &&
            !in->bath->loop.has_value(),
        "water-vacuum-bath assembles an open-loop Water nucleatePool bath");
  check(wv.ok, "app-path water-vacuum-bath solves");
  check(hasCode(wv.warnings, "BATH_LOWPR_COOPER"),
        "app-path water-vacuum-bath carries the accepted BATH_LOWPR_COOPER caveat");
  check(!hasCode(wv.warnings, "BATH_CONDENSER_ASSUMED"),
        "app-path water-vacuum-bath is open loop (no BATH_CONDENSER_ASSUMED)");
  check(noCritical(wv.warnings), "app-path water-vacuum-bath: no critical warning");

  // tec-cold-plate — TEC over a naturalConvection IPA bath (no TEC_UNSUPPORTED_MODE).
  cryo::PlateSimResult tec = runPresetAppPath(*props, "tec-cold-plate", 0.002, in);
  check(tec.ok, "app-path tec-cold-plate solves");
  check(!hasCode(tec.warnings, "TEC_UNSUPPORTED_MODE"),
        "app-path tec-cold-plate: TEC composes with the bath");
  check(tec.tecStages.has_value() && tec.tecStages->size() == 1,
        "app-path tec-cold-plate lands one TEC stage");
  check(noCritical(tec.warnings), "app-path tec-cold-plate: no critical warning");

  // sco2-block — supercritical R744 through the waterblock channel (EXPERIMENTAL).
  cryo::PlateSimResult sco2 = runPresetAppPath(*props, "sco2-block", 0.001, in);
  check(in.has_value() && in->channels.has_value() && in->channels->phase.has_value() &&
            *in->channels->phase == cryo::ChannelPhase::Supercritical &&
            in->channels->refrigerant == "R744",
        "sco2-block assembles a supercritical R744 channel spec");
  check(sco2.ok, "app-path sco2-block solves");
  check(sco2.channels.has_value() && sco2.channels->phase.has_value() &&
            *sco2.channels->phase == cryo::ChannelPhase::Supercritical,
        "app-path sco2-block result is supercritical");
  check(hasCode(sco2.warnings, "SC_EXPERIMENTAL"), "app-path sco2-block is loudly EXPERIMENTAL");
  check(noCritical(sco2.warnings), "app-path sco2-block: no critical warning");
}

// E12β — the flooded-pool PAIR through the REAL native app path, and the arc's realized-value
// pins. The two presets are the same fully flooded rig modulo the jet array, so every number below
// is stated as a COUNTERFACTUAL between them rather than as a lone constant: that is what makes
// the pins fail when the credit stops firing rather than merely when it drifts (the #52 lesson).
//
// WHICH ENGINE MEASURED WHICH NUMBER (E12δ / F8, re-measured 2026-08-28 on THIS engine).
// The pins below were previously the WEB engine's 17-digit constants, carried into this native
// suite verbatim; three of the five held only because they are engine-independent, and the two
// `ratio` pairs failed deterministically here from the day they landed. The distinction the file
// now makes explicitly:
//
//   * `jetMultiplier` is closed-form correlation arithmetic on the pool state — no solve, no mesh.
//     It is NOT pure arithmetic: jetChfRawMultiplier (libs/plate/src/channels/jetChf.cpp:221-233)
//     is std::sqrt(2.0) and FOUR std::pow calls over zuberCHF, so its last digits belong to the
//     libm build. Held to the battery's libm tier (kLibmRel), not to `==`.
//   * the `ratio` scalars come out of the conduction solve and the peak-flux walk. They are pinned
//     to what THIS engine realizes, at kAppPathRealizedRel — see that constant for why a bitwise
//     pin against one machine's 17 digits was retired on 2026-09-27.
//
// This file makes NO cross-engine claim. Cross-engine parity was retired on 2026-08-04 (CLAUDE.md
// § Open core / closed native): the engines are allowed to differ, and on this rig they do — web
// realizes 1.0572662907569492 where native realizes 1.0572663089928529, an 8th-digit separation
// nothing in either tree gates any more.
//
// Realized on the native app path at voxel 2 mm (deterministic — three consecutive runs of
// cryostudio_solver_thread_test.exe printed identical 17-digit values):
//   jet-less : ratio 1.0572663089928529 = 105.73 % of Zuber CHF → FLOODED_CHF_MARGIN, CRITICAL
//   jet      : ratio 0.5447266755870519 =  54.47 % of the ceiling → below the margin threshold
//   applied M = 1.9409115734114488 (uncapped, unfloored, f_arr = 1) ⇒ the ceiling is 1.94 × Zuber
// and at voxel 1 mm: 1.0343136572192182 / 0.53290096848732471 at the identical M (the multiplier
// is mesh-independent).
// The correlation value is independently reproducible from Eq. (9) at this pool state
// (ρf 1295.176, ρg 6.4316, hfg 198534.1, σ 1.3531e-2, Zuber 238540.07 W/m²) — see u1b-progress.md.
//
// E12δ note: this preset pair is fully flooded (floodLevel 1) on the procedural sample plate,
// whose five coolant channels are ENCLOSED internal voids (sample.hpp) and therefore never wetted
// under allExceptBase. So both new eligibility predicates — submerged, and one credited +z face
// per column skyline — are identities on this rig, and the values above are unmoved by them.

// The separation the NATIVE engine's own `ratio` family is allowed against the reference values
// recorded above. Retired 2026-09-27: these two scalars used to be pinned with `==`, i.e. bitwise,
// against 17 digits minted on ONE machine (the original Windows/AMD dev box). That is the
// "every machine must reproduce the reference box" rule the owner abandoned along with the
// two-engine mirror, and it is not what the 2026-08-04 policy keeps: per-engine determinism means
// this engine reproducing ITSELF on a given machine and backend, which is gated elsewhere and
// separately (byte-identical reruns, thread-count replay, the determinism grep-guards). `ratio`
// reaches these lines through CoolProp property evaluation, so its last two digits are a property
// of the libm/CoolProp build, not of the solver: this box realizes the 2 mm pair 2.1e-14 relative
// away from the minted values, which failed a bitwise pin on every machine except the mint.
// 1e-9 is five decades above that noise and five decades below the ~50 % move a real regression
// (a credit that stopped firing, or landed on the wrong face family) produces. What stays BITWISE
// is only what is genuinely machine-independent: every boolean, the ratio/M identity and the
// threshold predicates. `jetMultiplier` does NOT qualify — an earlier revision of this comment
// called it pure arithmetic, which was wrong: jetChfRawMultiplier (jetChf.cpp:221-233) is
// std::sqrt(2.0) and FOUR std::pow calls over zuberCHF, i.e. libm output. It is held to the
// battery's libm tier below.
constexpr double kAppPathRealizedRel = 1e-9;

// The libm tier the battery already uses for correlation outputs (correlations_test.cpp:65):
// libm-derived values within 2e-13 REL, pure +-*/sqrt intermediates bit-exact.
constexpr double kLibmRel = 2e-13;

// |a − ref| ≤ rel·|ref|, reported with the realized 17-digit value so a drift is diagnosable and
// a deliberate re-mint never needs a debugger.
bool withinRel(double a, double ref, double rel) { return std::abs(a - ref) <= rel * std::abs(ref); }
std::string realized(const char* what, double a, double ref) {
  std::ostringstream os;
  os << what << " realized " << std::setprecision(17) << a << " vs reference " << ref
     << " (rel " << std::setprecision(3) << std::abs(a - ref) / std::abs(ref) << ")";
  return os.str();
}
void checkPoolPresetAppPath() {
  std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
  std::optional<cryo::PlateSimInput> plainIn;
  std::optional<cryo::PlateSimInput> jetIn;
  const cryo::PlateSimResult plain =
      runPresetAppPath(*props, "thermetery-2hp-404a-14900k", 0.002, plainIn);
  const cryo::PlateSimResult jet =
      runPresetAppPath(*props, "thermetery-2hp-404a-14900k-jet", 0.002, jetIn);

  check(plainIn.has_value() && plainIn->flooded.has_value() &&
            plainIn->flooded->refrigerant == "R404A" && plainIn->flooded->pressure == 1.2e5 &&
            plainIn->floodLevel == 1.0 && !plainIn->flooded->jet.has_value(),
        "2hp/404A pool preset assembles a fully flooded R404A pool with NO jet");
  check(jetIn.has_value() && jetIn->flooded.has_value() && jetIn->floodLevel == 1.0 &&
            jetIn->flooded->jet.has_value() && jetIn->flooded->jet->jets == 36 &&
            jetIn->flooded->jet->nozzleVelocity.has_value(),
        "the jet variant assembles the SAME fully flooded pool carrying the 36-nozzle array");
  check(plain.ok && jet.ok, "app-path: both pool presets solve");
  check(noCritical(jet.warnings), "app-path jet preset: no critical warning");

  // THE JET MOVES THE CEILING, NOT THE CLOSURE (D-E12-2). What is MEASURED here is the three
  // closure SCALARS — Tmax, TbaseAvg and Rjc — bit-identical between the two solves. The field
  // arrays themselves are not compared (review UB-5: this box's DRAM record is reason enough not
  // to claim a byte-identity nobody ran), but a jet that touched the Robin build or the Cooper
  // closure could not leave all three of these unmoved, so this is the pin that catches it.
  check(plain.Tmax == jet.Tmax && plain.TbaseAvg == jet.TbaseAvg && plain.Rjc == jet.Rjc,
        "app-path: the jet leaves Tmax/TbaseAvg/Rjc BIT-identical (ceiling, not closure)");

  check(plain.solveForFloodedChf.has_value() && jet.solveForFloodedChf.has_value(),
        "app-path: both pool solves stash the flooded-CHF readout");
  if (!plain.solveForFloodedChf.has_value() || !jet.solveForFloodedChf.has_value()) return;
  const auto& plainChf = *plain.solveForFloodedChf;
  const auto& jetChf = *jet.solveForFloodedChf;

  check(plainChf.evaluable && !plainChf.jetApplied && plainChf.jetMultiplier == 1.0,
        "app-path jet-less: the ceiling is plain Zuber (no credit)");
  check(jetChf.evaluable && jetChf.jetApplied && !jetChf.jetCapped && !jetChf.jetFloored,
        "app-path jet: the credit is APPLIED, and is the correlation's own value (not the cap, "
        "not the floor)");
  const std::string mMsg = "app-path jet: realized M 1.9409115734114488 to the libm tier — " +
                           realized("M", jetChf.jetMultiplier, 1.9409115734114488);
  check(withinRel(jetChf.jetMultiplier, 1.9409115734114488, kLibmRel), mMsg.c_str());

  // The realized margins, and the ARITHMETIC that ties them: the fully flooded, full-footprint
  // array covers the governing +z family, so the credited ratio is exactly the plain ratio divided
  // by M. A no-op credit or a credit stamped on a side/bottom face breaks this identity.
  const std::string chfMsg2mm =
      "app-path: NATIVE CHF ratios 105.73 % (jet-less) -> 54.47 % (jet), to 1e-9 relative — " +
      realized("plain", plainChf.ratio, 1.0572663089928529) + "; " +
      realized("jet", jetChf.ratio, 0.5447266755870519);
  check(withinRel(plainChf.ratio, 1.0572663089928529, kAppPathRealizedRel) &&
            withinRel(jetChf.ratio, 0.5447266755870519, kAppPathRealizedRel),
        chfMsg2mm.c_str());
  check(std::abs(plainChf.ratio / jetChf.jetMultiplier - jetChf.ratio) < 1e-12,
        "app-path: the jet ratio IS the jet-less ratio over the applied multiplier");
  check(plainChf.ratio > 1.0 && jetChf.ratio < 0.7,
        "app-path: the same 253 W die moves from over plain Zuber CHF to below the "
        "jet-margin warning threshold");

  // The 1 mm rerun independently pins the same +z eligibility and mesh-independent multiplier.
  std::optional<cryo::PlateSimInput> plainFineIn;
  std::optional<cryo::PlateSimInput> jetFineIn;
  const cryo::PlateSimResult plainFine =
      runPresetAppPath(*props, "thermetery-2hp-404a-14900k", 0.001, plainFineIn);
  const cryo::PlateSimResult jetFine =
      runPresetAppPath(*props, "thermetery-2hp-404a-14900k-jet", 0.001, jetFineIn);
  check(plainFine.ok && jetFine.ok && plainFine.solveForFloodedChf.has_value() &&
            jetFine.solveForFloodedChf.has_value(),
        "app-path 1 mm: both pool presets solve and stash CHF diagnostics");
  if (plainFine.solveForFloodedChf.has_value() && jetFine.solveForFloodedChf.has_value()) {
    const auto& plainFineChf = *plainFine.solveForFloodedChf;
    const auto& jetFineChf = *jetFine.solveForFloodedChf;
    const std::string chfMsg1mm =
        "app-path 1 mm: NATIVE CHF ratios 103.43 % (jet-less) -> 53.29 % (jet), to 1e-9 "
        "relative — " +
        realized("plain 1 mm", plainFineChf.ratio, 1.0343136572192182) + "; " +
        realized("jet 1 mm", jetFineChf.ratio, 0.53290096848732471);
    check(withinRel(plainFineChf.ratio, 1.0343136572192182, kAppPathRealizedRel) &&
              withinRel(jetFineChf.ratio, 0.53290096848732471, kAppPathRealizedRel),
          chfMsg1mm.c_str());
    check(std::abs(plainFineChf.ratio / jetFineChf.jetMultiplier - jetFineChf.ratio) < 1e-12,
          "app-path 1 mm: the jet ratio IS the jet-less ratio over the applied multiplier");
    check(jetFineChf.jetApplied &&
              withinRel(jetFineChf.jetMultiplier, 1.9409115734114488, kLibmRel),
          "app-path 1 mm: the same jet credit is applied — the multiplier is mesh-independent");
  }

  // The disclosure surface. The two standing transfers (confined→unconfined configuration, and
  // ρf/ρg ≈ 201 vs the fitted 28.7–96) fire on this preset BY DESIGN; the clamp warnings do not,
  // because this geometry is inside every band the clamps guard.
  check(hasCode(jet.warnings, "JET_CHF_TRANSFER") && !hasCode(plain.warnings, "JET_CHF_TRANSFER"),
        "app-path: the jet preset discloses its correlation transfer; the jet-less one has "
        "nothing to disclose");
  check(!hasCode(jet.warnings, "JET_CHF_CAPPED") && !hasCode(jet.warnings, "JET_CHF_FLOORED") &&
            !hasCode(jet.warnings, "JET_CHF_DROPPED"),
        "app-path jet: no cap, no floor, no drop");
  check(hasCode(plain.warnings, "FLOODED_CHF_MARGIN") &&
            !hasCode(jet.warnings, "FLOODED_CHF_MARGIN"),
        "app-path: plain is over CHF; the credited run is below the margin-warning threshold");
  bool plainMarginCritical = false;
  for (const cryo::SimWarning& w : plain.warnings)
    if (w.code == "FLOODED_CHF_MARGIN" && w.severity == cryo::WarningSeverity::Critical)
      plainMarginCritical = true;
  check(plainMarginCritical,
        "app-path: the plain margin row is CRITICAL while the credited run needs no margin row");
}

// E8β — the meshed Threadripper LOAD preset through the REAL native app path (applyPreset →
// plate state (sources + ihsBlock) → plateInput → preparePlateRun → simulatePlate), the seam the
// loadmap editor drives. The slab must reach the engine input, decorate the solve with the meshed
// extras (onIhs / spreadRatio / split TIMs / e8-ihs provenance), and be BIT-IDENTICAL to a direct
// engine call (no self-generated constants — the checkSolveForAppPath idiom); a solveFor
// designation on a meshed source round-trips (D-E8-7). Web twin: src/store/ihsAppPath.test.ts.
void checkIhsAppPath() {
  std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
  const cryo::TriangleMesh mesh = cryo::plate::generateThreadripperPlate();
  const cryo::plate::MeshBounds mb = cryo::plate::meshBounds(mesh);
  const double plateW = mb.max[0] - mb.min[0];
  const double plateD = mb.max[1] - mb.min[1];

  const std::optional<cryo::app::PresetApplication> app =
      cryo::app::applyPreset("threadripper", 1400.0, plateW, plateD);
  check(app.has_value() && app->ihsBlock.has_value(),
        "ihs app path: the meshed Threadripper preset centers a slab onto the plate");
  if (!app.has_value() || !app->ihsBlock.has_value()) return;

  cryo::app::AppState st;
  st.plate.mesh = std::make_shared<const cryo::TriangleMesh>(mesh);
  st.plate.voxelSize = 0.001;
  st.plate.material = cryo::PlateMaterial{"Copper", 390};
  st.plate.hCoolant = 10000;
  st.plate.tcoolantMode = cryo::app::TcoolantMode::Manual;
  st.plate.tcoolantManual = 300;
  st.plate.wettedMode = cryo::WettedMode::InternalChannels;  // a D-E8-2 supported mode
  st.plate.load.sources = app->sources;
  st.plate.ihsBlock = app->ihsBlock;

  const std::optional<cryo::PlateSimInput> input = st.plateInput();
  check(input.has_value(), "ihs app path: the session assembles a plate input");
  if (!input.has_value()) return;
  check(input->ihsBlock.has_value() &&
            input->ihsBlock->thicknessMm == app->ihsBlock->thicknessMm &&
            input->ihsBlock->w == app->ihsBlock->w && input->ihsBlock->x == app->ihsBlock->x,
        "ihs app path: the slab threads verbatim into plateInput");

  cryostudio::PlatePrepResult prep = cryostudio::preparePlateRun(*props, *input);
  cryo::PlateSimResult rApp = cryo::plate::simulatePlate(prep.input, prep.table, nullptr, {},
                                                         prep.liquidTable, prep.scTable);
  for (const cryo::SimWarning& w : prep.warnings) rApp.warnings.push_back(w);
  check(rApp.ok, "ihs app path: the meshed E0 solve succeeds");
  check(rApp.provenance.has_value() &&
            rApp.provenance->engineVersion == std::string(cryo::E8_IHS_ENGINE_VERSION),
        "ihs app path: the solve stamps e8-ihs provenance (slab active)");
  check(rApp.contactSources.has_value() && rApp.contactSources->size() == 9,
        "ihs app path: nine on-slab contact sources");
  if (rApp.contactSources.has_value()) {
    for (const cryo::ContactSourceResult& c : *rApp.contactSources) {
      check(c.onIhs.has_value() && *c.onIhs && c.spreadRatio.has_value() && *c.spreadRatio > 1.0 &&
                c.tim1R.has_value() && *c.tim1R > 0.0 && c.tim2R.has_value() && *c.tim2R > 0.0 &&
                c.contactResistance == 0.0,
            "ihs app path: every source carries the meshed split-TIM decoration");
    }
  }

  // Bit-identical to a DIRECT engine call on the same input (no self-generated constant — the
  // app-path threading is proven by equality with the engine, per the checkSolveForAppPath idiom).
  cryo::PlateSimResult rDirect = cryo::plate::simulatePlate(*input, std::nullopt);
  check(rDirect.contactSources.has_value() && rApp.contactSources.has_value() &&
            rDirect.contactSources->size() == rApp.contactSources->size(),
        "ihs app path: direct engine call agrees on the contact-source count");
  if (rDirect.contactSources.has_value() && rApp.contactSources.has_value() &&
      rDirect.contactSources->size() == rApp.contactSources->size()) {
    bool identical = true;
    for (size_t i = 0; i < rApp.contactSources->size(); ++i) {
      const cryo::ContactSourceResult& a = (*rApp.contactSources)[i];
      const cryo::ContactSourceResult& d = (*rDirect.contactSources)[i];
      identical = identical && a.junctionTemp == d.junctionTemp &&
                  a.junctionTempPeak == d.junctionTempPeak && a.spreadRatio == d.spreadRatio &&
                  a.tim1R == d.tim1R && a.tim2R == d.tim2R && a.onIhs == d.onIhs;
    }
    check(identical,
          "ihs app path: app-path decoration is bit-identical to the direct engine call");
  }

  // solveFor on a meshed on-slab source round-trips: the objective reads the split-TIM junction
  // (D-E8-7), so the found power puts the IO die's meshed junction at the limit.
  st.plate.solveFor = cryo::app::SolveForUiState{true, "IO die", 360.0};
  const std::optional<cryo::PlateSimInput> sfInput = st.plateInput();
  check(sfInput.has_value() && sfInput->solveFor.has_value() &&
            sfInput->solveFor->label == "IO die",
        "ihs app path: session solveFor threads into the meshed plateInput");
  if (sfInput.has_value()) {
    cryostudio::PlatePrepResult sfPrep = cryostudio::preparePlateRun(*props, *sfInput);
    cryo::PlateSimResult rSf = cryo::plate::simulatePlate(sfPrep.input, sfPrep.table, nullptr, {},
                                                          sfPrep.liquidTable, sfPrep.scTable);
    check(rSf.ok && rSf.solveForResult.has_value(),
          "ihs app path: the meshed solveFor produces a result");
    if (rSf.solveForResult.has_value() && rSf.contactSources.has_value()) {
      const cryo::SolveForResult& sfr = *rSf.solveForResult;
      check(sfr.label == "IO die", "ihs app path: solveFor matched the designated meshed source");
      const cryo::ContactSourceResult* io = nullptr;
      for (const cryo::ContactSourceResult& c : *rSf.contactSources)
        if (c.label.has_value() && *c.label == "IO die") io = &c;
      check(io != nullptr && io->onIhs.has_value() && *io->onIhs,
            "ihs app path: the designated IO die solved on-slab");
      // UNCONDITIONAL presence (β review presets NOTE-4): a future change leaving the field
      // absent must fail here, never silently no-op the D-E8-7 regression check.
      check(sfr.achievedJunctionTemp.has_value(),
            "ihs app path: the meshed solveFor carries achievedJunctionTemp");
      if (sfr.achievedJunctionTemp.has_value() && io != nullptr) {
        // D-V4-1: the objective is now the PEAK meshed junction (junctionTempPeak), not the mean.
        check(std::abs(io->junctionTempPeak - *sfr.achievedJunctionTemp) < 1e-6,
              "ihs app path: solveFor objective read the meshed PEAK junction (D-E8-7 / D-V4-1)");
        check(std::abs(*sfr.achievedJunctionTemp - 360.0) < 0.1,
              "ihs app path: the found power puts the meshed peak junction at the 360 K limit");
      }
    }
  }
}

// v0.5 (D-V5-1/D-V5-6): the coupled solve-for-power MAILBOX — submitPlateCoupled → the worker runs
// cryo::coupled::runCoupledPlate (per-candidate cycle re-solve + EOS SatTable + forward E4) with the
// worker's own props/conduction backend → takeCoupledResult. Driven by a 1hp/1hp R404A/R1150 cascade
// (the rig topology): a cascade caps Q_total regardless of plate resolution, so this is the
// deterministic loop-limited outcome the rig proof shows. This is the MAILBOX transport + end-to-end
// wiring gate (submit/coalesce/token/busy + a real coupled result through the worker); the
// bracket/bisection physics is the coupled unit test's (libs/coupled/tests). A coarse sample plate +
// sibling sources keep sumOthers > 0 (so the leading evaluate(0) probe is a non-degenerate load).
cryo::PlateSimInput coupledSampleInput() {
  cryo::PlateSimInput input;
  input.mesh = cryo::plate::generateSamplePlate();
  input.voxelSize = 0.003;  // coarse: keep the ~10-15 candidate plate solves cheap for a unit test
  input.material = cryo::PlateMaterial{"copper", 390};
  input.hCoolant = 6000;
  input.Tcoolant = 203.35;  // flooded uses the pool sat temp; carried for shape parity
  input.wettedMode = cryo::WettedMode::FloodedPool;
  input.floodLevel = 0.8;
  input.floodVaporH = 40;
  // Designated 'die' + two small siblings (sumOthers = 20 W ⇒ the leading probe is non-degenerate).
  input.load.sources.push_back(cryo::HeatSourceRect{0.02, 0.02, 0.02, 0.02, 300, "die"});
  input.load.sources.push_back(cryo::HeatSourceRect{0.005, 0.005, 0.006, 0.006, 10, "hbm1"});
  input.load.sources.push_back(cryo::HeatSourceRect{0.045, 0.045, 0.006, 0.006, 10, "hbm2"});
  input.flooded = cryo::FloodedPoolSpec{"R1150", 300000, std::nullopt};  // seed — overridden per candidate
  input.solveFor = cryo::SolveForSpec{"die", 358.15};
  return input;
}

// The R404A/R1150 cascade (rig topology): loops[0] = LOW stage (R1150, flooded evaporator, no
// condenser), loops[1] = HIGH stage (R404A, condenser, no evaporator) — the SystemSpec shape compile
// emits for a cascade (types.hpp). The low stage caps Q_total near ~0.95·Pcrit(R1150), so the
// allowable is loop-limited regardless of the plate mesh.
cryo::SystemSpec cascadeSpec() {
  cryo::SystemSpec spec;
  spec.kind = cryo::SystemKind::Cascade;
  cryo::LoopSpec low;
  low.id = "comp-lo";
  low.refrigerant = "R1150";
  low.compressor = cryo::CompressorParams{1.68e-5, 48.33, 0.234, 0.01, 0.55, 0.1};
  low.evaporator = cryo::EvaporatorImposedLoad{300, true};  // flooded; overridden per candidate
  low.expansion = cryo::ExpansionTxv{6};
  cryo::LoopSpec high;
  high.id = "comp-hi";
  high.refrigerant = "R404A";
  high.compressor = cryo::CompressorParams{1.571e-5, 48.33, 0.958, 0.0225, 0.65, 0.1};
  high.condenser = cryo::CondenserParams{300, 303.15, 1200, 3};
  high.expansion = cryo::ExpansionTxv{5};
  spec.loops.push_back(low);
  spec.loops.push_back(high);
  spec.cascadeHX = cryo::CascadeHXSpec{19};
  return spec;
}

void checkCoupledMailbox() {
  cryostudio::SolverThread solver;
  const cryo::app::EngineJobToken token{cryo::app::EngineJobKind::Plate, 77};
  solver.submitPlateCoupled(coupledSampleInput(), cascadeSpec(), std::nullopt, token);
  check(solver.busy(), "coupled submit marks queued ownership busy before returning");
  const cryostudio::SolverThread::ProgressSnapshot queued = solver.progressSnapshot();
  check(queued.token == std::optional(token),
        "the queued coupled progress snapshot carries the submitted generation token");

  std::optional<cryostudio::SolverThread::Done> done;
  for (int i = 0; i < 60000 && !done; ++i) {
    done = solver.takeCoupledResult();
    if (!done) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  // Mailbox transport: the worker publishes exactly one coupled result and preserves the token.
  check(done.has_value() && done->result != nullptr, "the coupled mailbox publishes a result");
  check(done.has_value() && done->token == std::optional(token),
        "the coupled completion preserves its generation token");
  if (done.has_value() && done->result) {
    const cryo::PlateSimResult& r = *done->result;
    // runCoupledPlate ran end-to-end on the worker (a valid designation always post-assigns a
    // solveForResult with a bindingConstraint + the loop readout for the resolved cold loop).
    check(r.solveForResult.has_value(),
          "the coupled mailbox result carries a solveForResult (runCoupledPlate ran end-to-end)");
    if (r.solveForResult.has_value()) {
      const cryo::SolveForResult& sfr = *r.solveForResult;
      check(sfr.bindingConstraint.has_value(),
            "the coupled solveForResult carries a bindingConstraint");
      // The rig cascade is loop-limited: the low stage caps Q_total before the die/plate binds.
      check(sfr.bindingConstraint.has_value() && *sfr.bindingConstraint == "loop",
            "the R404A/R1150 cascade is loop-limited (bindingConstraint == 'loop')");
      check(sfr.loop.has_value(), "the coupled loop readout is present (the cycle was re-solved)");
    }
    bool loopLimited = false;
    for (const cryo::SimWarning& w : r.warnings)
      if (w.code == "SOLVEFOR_LOOP_LIMITED") loopLimited = true;
    check(loopLimited, "a loop-limited coupled run emits SOLVEFOR_LOOP_LIMITED (D-V5-4)");
    // Coupled provenance stamp (present-IFF-coupled, D-V5-4).
    check(r.provenance.has_value() && r.provenance->coupledEngineVersion.has_value(),
          "the coupled result stamps coupledEngineVersion (D-V5-4)");
  }
  for (int i = 0; i < 2000 && solver.busy(); ++i)
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  check(!solver.busy(), "busy clears after the coupled batch drains");
}

void checkTransientPoolSetupCancellation() {
  std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
  cryo::PlateSimInput plate;
  plate.wettedMode = cryo::WettedMode::FloodedPool;
  plate.flooded = cryo::FloodedPoolSpec{"R134a", 250000.0, std::nullopt};

  int cancelPolls = 0;
  std::vector<std::string> phases;
  const cryostudio::TransientPoolRunContext context =
      cryostudio::buildTransientPoolRunContext(
          *props, plate, std::nullopt, [&]() { return ++cancelPolls >= 2; },
          [&](const char* phase) { phases.emplace_back(phase); });
  check(context.cancelled && !context.failed && context.error.empty(),
        "transient pool setup cancellation is distinct from failure");
  check(phases.size() == 1 && phases.front() == "building dynamic-pool property table...",
        "transient pool setup publishes its property-table phase before cancellation");
  check(!context.table.has_value() && !context.haveDynamics,
        "cancelled transient pool setup publishes no partial run context");
}
#endif  // CRYO_HAVE_COOLPROP

cryo::PlateSimInput sampleInput() {
  cryo::PlateSimInput input;
  input.mesh = cryo::plate::generateSamplePlate();
  input.voxelSize = 0.001;
  input.material = cryo::PlateMaterial{"copper", 390};
  input.hCoolant = 5000;
  input.Tcoolant = 250;
  input.wettedMode = cryo::WettedMode::InternalChannels;
  input.load.sources.push_back(cryo::HeatSourceRect{0.01, 0.01, 0.04, 0.04, 200, "test"});
  return input;
}

// E9/α: the transient run + scrub mailboxes (submitTransient / takeTransientResult /
// requestTransientCancel / submitScrub / takeScrubResult). This gate proves the MAILBOX transport
// + token + busy plumbing end-to-end (the march physics itself is Lane B's engine test), plus
// the F-3 stale-context guard: a scrub is served only when its token matches the retained
// march's; a mismatched (cross-run-generation) scrub is refused with an EMPTY field.
// COOLPROP-FREE: an E0 (internalChannels, no channels) rig needs no pool seed table.
// Synchronize the cancel/resubmit race on real conduction calls, rather than assuming
// an equilibrium 480-step march remains in flight for a particular wall-clock interval.
class TransientRaceGateBackend final : public cryo::conduction::ConductionBackend {
 public:
  std::unique_ptr<cryo::conduction::ConductionBackend> cpu=
      cryo::conduction::makeConductionBackend(cryo::conduction::BackendPreference::Cpu,1);
  std::mutex mutex;std::condition_variable cv;
  bool armed=false,blockedA=false,blockedB=false,releaseA=false,releaseB=false;
  void arm(){std::lock_guard<std::mutex> lock(mutex);armed=true;blockedA=blockedB=releaseA=releaseB=false;}
  bool waitForA(){std::unique_lock<std::mutex> lock(mutex);return cv.wait_for(lock,std::chrono::seconds(5),[&]{return blockedA;});}
  void release(bool second){std::lock_guard<std::mutex> lock(mutex);if(second)releaseB=true;else releaseA=true;cv.notify_all();}
  cryo::conduction::ConductionSolution solve(const cryo::conduction::ConductionProblem& problem,int threads) override {
    {
      std::unique_lock<std::mutex> lock(mutex);
      if(armed && problem.prevT && !blockedA) {
        blockedA=true;cv.notify_all();cv.wait(lock,[&]{return releaseA;});
      } else if(armed && !problem.prevT && blockedA && !blockedB) {
        blockedB=true;cv.notify_all();cv.wait(lock,[&]{return releaseB;});armed=false;
      }
    }
    return cpu->solve(problem,threads);
  }
  const char* kind() const override{return "cpu";}
  const std::string& fallbackReason() const override{return cpu->fallbackReason();}
};
void checkTransientMailbox() {
  TransientRaceGateBackend raceBackend;
  cryostudio::SolverThread solver;
  solver.setInjectedBackend(&raceBackend);
  cryo::plate::TransientInput tin;
  tin.plate = sampleInput();
  tin.plate.material = cryo::PlateMaterial{"copper", 390, 8960.0, 385.0};  // transient-capable
  cryo::plate::TransientSpec spec;
  spec.durationS = 5;
  spec.step.dtMaxS = 1;

  const cryo::app::EngineJobToken token{cryo::app::EngineJobKind::Plate, 91};
  solver.submitTransient(tin, spec, token);
  check(solver.busy(), "transient submit marks queued ownership busy before returning");
  const cryostudio::SolverThread::ProgressSnapshot queued = solver.progressSnapshot();
  check(queued.token == std::optional(token),
        "the queued transient progress snapshot carries the submitted generation token");

  std::optional<cryostudio::SolverThread::TransientDone> done;
  for (int i = 0; i < 20000 && !done; ++i) {
    done = solver.takeTransientResult();
    if (!done) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  check(done.has_value() && done->result != nullptr, "the transient mailbox publishes a result");
  check(done.has_value() && done->token == std::optional(token),
        "the transient completion preserves its generation token");

  // Scrub mailbox: a re-march request for the seed step publishes a ScrubDone carrying the index
  // and a (possibly empty while remarch is a stub) shared field.
  solver.submitScrub(0, token);
  std::optional<cryostudio::SolverThread::ScrubDone> scrub;
  for (int i = 0; i < 20000 && !scrub; ++i) {
    scrub = solver.takeScrubResult();
    if (!scrub) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  check(scrub.has_value() && scrub->stepIndex == 0 && scrub->field != nullptr,
        "the scrub mailbox publishes a ScrubDone with the requested index and a field handle");
  check(scrub.has_value() && scrub->field != nullptr && !scrub->field->empty(),
        "a scrub presenting the retained march's token is SERVED (non-empty field)");

  // F-3 stale-context guard (review MAJOR): a scrub minted for a DIFFERENT run generation —
  // the shape of a scrub crossing a design load — must be answered with the EMPTY refusal
  // shape, never the retained march's physics.
  const cryo::app::EngineJobToken staleToken{cryo::app::EngineJobKind::Plate, 92};
  solver.submitScrub(0, staleToken);
  std::optional<cryostudio::SolverThread::ScrubDone> staleScrub;
  for (int i = 0; i < 20000 && !staleScrub; ++i) {
    staleScrub = solver.takeScrubResult();
    if (!staleScrub) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  check(staleScrub.has_value() && staleScrub->field != nullptr && staleScrub->field->empty(),
        "a scrub whose token mismatches the retained march's run generation is refused EMPTY");
  check(staleScrub.has_value() && staleScrub->token == std::optional(staleToken),
        "the refused scrub still echoes its own token (the drain drops it by generation)");

  // Sequence-scoped cancel (β-start N-2 discharge): a cancel issued BEFORE a submit carries an
  // older sequence, so the fresh march runs to completion — and, unlike the old submit-time
  // flag clear, nothing about the fresh submit can resurrect an already-cancelled march.
  solver.requestTransientCancel();
  solver.submitTransient(tin, spec, token);
  std::optional<cryostudio::SolverThread::TransientDone> done2;
  for (int i = 0; i < 20000 && !done2; ++i) {
    done2 = solver.takeTransientResult();
    if (!done2) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  check(done2.has_value() && done2->result != nullptr,
        "a transient job submitted after a stale requestTransientCancel still publishes");
  check(done2.has_value() && done2->result != nullptr && !done2->result->cancelled,
        "a cancel issued BEFORE the submit does not touch the fresh march (older sequence)");

  // NEW-1/N-2 race pin — cancel(A) -> submit(B) with A mid-march: A must land CANCELLED (the
  // old submit-time clear would resurrect it) and B must run to completion untouched. A long
  // schedule keeps A reliably in flight while the cancel + resubmit land.
  cryo::plate::TransientSpec longSpec;
  longSpec.durationS = 240;
  longSpec.step.dtMaxS = 0.5;  // 480 steps — seconds of march, ample overlap
  const cryo::app::EngineJobToken tokenA{cryo::app::EngineJobKind::Plate, 93};
  const cryo::app::EngineJobToken tokenB{cryo::app::EngineJobKind::Plate, 94};
  raceBackend.arm();
  solver.submitTransient(tin, longSpec, tokenA);
  check(raceBackend.waitForA(), "race pin setup: A is inside its first real backward-Euler solve");
  solver.requestTransientCancel();       // aimed at A (records A's sequence)
  solver.submitTransient(tin, spec, tokenB);  // B queues behind A with a NEWER sequence
  raceBackend.release(false); // A finishes its atomic step, then acknowledges its own cancel
  std::optional<cryostudio::SolverThread::TransientDone> doneA;
  for (int i = 0; i < 5000 && !doneA; ++i) {
    doneA = solver.takeTransientResult();
    if (!doneA) std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  check(doneA.has_value() && doneA->token == std::optional(tokenA),
        "race pin: the first completion is march A's");
  check(doneA.has_value() && doneA->cancelled,
        "cancel(A) -> submit(B) leaves A CANCELLED — the submit cannot un-cancel it (N-2)");
  raceBackend.release(true); // B cannot overwrite the one-slot completion before A was observed
  std::optional<cryostudio::SolverThread::TransientDone> doneB;
  for (int i = 0; i < 5000 && !doneB; ++i) {
    doneB = solver.takeTransientResult();
    if (!doneB) std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  check(doneB.has_value() && doneB->token == std::optional(tokenB) && !doneB->cancelled,
        "race pin: march B (newer sequence) completes un-cancelled");

  // Lost-cancel pin: a cancel issued right after a submit — even before the worker captures the
  // job — must still cancel it (the cancel records THIS submit's sequence; deterministic here,
  // where a capture-time flag clear would be a timing lottery).
  const cryo::app::EngineJobToken tokenC{cryo::app::EngineJobKind::Plate, 95};
  solver.submitTransient(tin, longSpec, tokenC);
  solver.requestTransientCancel();  // no wait: may land before OR after job capture
  std::optional<cryostudio::SolverThread::TransientDone> doneC;
  for (int i = 0; i < 5000 && !doneC; ++i) {
    doneC = solver.takeTransientResult();
    if (!doneC) std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  check(doneC.has_value() && doneC->token == std::optional(tokenC) && doneC->cancelled,
        "a cancel issued immediately after submit cancels that march (no capture-time window)");
  check(doneC.has_value() && doneC->result != nullptr && doneC->result->ok &&
            doneC->result->cancelled && !doneC->result->error.has_value(),
        "worker cancellation publishes a successful cancelled completion, not a failure");

  for (int i = 0; i < 2000 && solver.busy(); ++i)
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  check(!solver.busy(), "busy clears after the transient/scrub batch drains");
}
class PublicationGateBackend final : public cryo::conduction::ConductionBackend {
 public:
  std::unique_ptr<cryo::conduction::ConductionBackend> cpu =
      cryo::conduction::makeConductionBackend(cryo::conduction::BackendPreference::Cpu,1);
  std::mutex mutex;std::condition_variable cv;bool entered=false,released=false,blocked=false;
  cryo::conduction::ConductionSolution solve(const cryo::conduction::ConductionProblem& problem,int threads) override {
    {
      std::unique_lock<std::mutex> lock(mutex);
      if(!blocked) {blocked=true;entered=true;cv.notify_all();cv.wait(lock,[&]{return released;});}
    }
    return cpu->solve(problem,threads);
  }
  const char* kind() const override{return "cpu";}
  const std::string& fallbackReason() const override{return cpu->fallbackReason();}
};
void checkPlatePublicationCancellation() {
  PublicationGateBackend backend;cryostudio::SolverThread worker;
  worker.setInjectedBackend(&backend);
  const cryo::app::EngineJobToken old{cryo::app::EngineJobKind::Plate,201};
  const cryo::app::EngineJobToken next{cryo::app::EngineJobKind::Plate,202};
  worker.submitPlateAuto(sampleInput(),old);
  {
    std::unique_lock<std::mutex> lock(backend.mutex);
    check(backend.cv.wait_for(lock,std::chrono::seconds(5),[&]{return backend.entered;}),
          "E16 cancellation test reaches a real in-flight atomic solve");
  }
  check(worker.requestPlateCancel(old),"E16 captured generation accepts scoped cancellation");
  worker.submitPlateAuto(sampleInput(),next);
  check(worker.requestPlateCancel(old),"E16 old cancellation still targets only its original solve");
  check(!worker.requestPlateCancel({cryo::app::EngineJobKind::Plate,203}),
        "E16 unknown/future token cannot pre-cancel a future job");
  {std::lock_guard<std::mutex> lock(backend.mutex);backend.released=true;}backend.cv.notify_all();
  std::optional<cryostudio::SolverThread::Done> done;
  for(int i=0;i<4000 && !done;++i) {
    done=worker.takePlateAutoResult();if(!done)std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  check(done && done->token==std::optional(next) && done->result && done->result->ok,
        "E16 cancelled completion is suppressed while the newer generation publishes normally");
  check(!worker.requestPlateCancel(old),"E16 retired cancellation token cannot touch a later generation");
}

// E19 no-cap (S5): a std::bad_alloc that escapes an admitted run is published as a failed run
// with HOST_MEMORY_EXCEEDED, the worker survives, and the next job builds a new backend (the
// factory counts the backends the worker builds; every odd-numbered one throws from solve()).
class OutOfMemoryBackend final : public cryo::conduction::ConductionBackend {
 public:
  explicit OutOfMemoryBackend(bool throws) : throws_(throws) {}
  std::unique_ptr<cryo::conduction::ConductionBackend> cpu =
      cryo::conduction::makeConductionBackend(cryo::conduction::BackendPreference::Cpu, 1);
  cryo::conduction::ConductionSolution solve(const cryo::conduction::ConductionProblem& problem,
                                             int threads) override {
    if (throws_) throw std::bad_alloc();
    return cpu->solve(problem, threads);
  }
  const char* kind() const override { return "cpu"; }
  const std::string& fallbackReason() const override { return cpu->fallbackReason(); }

 private:
  bool throws_;
};

// E19 run window (P9): the legacy plate lane passes its token's cancel predicate to
// simulatePlate, whose Uniform preparation now throws SolveCancelled on a true answer. The lane
// catches it: the process keeps running, nothing is published, the token is dropped, and the
// worker serves the next job. The cancel is landed deterministically from the backend factory,
// which the worker calls on its own thread right before simulatePlate prepares the job; the
// backend counts solve() calls, so 0 shows the job stopped inside the preparation.
class CountingSolveBackend final : public cryo::conduction::ConductionBackend {
 public:
  explicit CountingSolveBackend(std::atomic<int>& solves) : solves_(solves) {}
  std::unique_ptr<cryo::conduction::ConductionBackend> cpu =
      cryo::conduction::makeConductionBackend(cryo::conduction::BackendPreference::Cpu, 1);
  cryo::conduction::ConductionSolution solve(const cryo::conduction::ConductionProblem& problem,
                                             int threads) override {
    ++solves_;
    return cpu->solve(problem, threads);
  }
  const char* kind() const override { return "cpu"; }
  const std::string& fallbackReason() const override { return cpu->fallbackReason(); }

 private:
  std::atomic<int>& solves_;
};

void checkLegacyPrepCancel() {
  std::atomic<int> solves{0};
  std::atomic<bool> accepted{false};
  const cryo::app::EngineJobToken token{cryo::app::EngineJobKind::Plate, 960};
  cryostudio::SolverThread worker;
  worker.setBackendFactoryForTesting([&]() -> std::unique_ptr<cryo::conduction::ConductionBackend> {
    accepted = worker.requestPlateCancel(token);
    return std::make_unique<CountingSolveBackend>(solves);
  });
  worker.submit(sampleInput(), std::nullopt, token);
  for (int i = 0; i < 4000 && (!accepted.load() || worker.plateJobLive(token)); ++i)
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  check(accepted.load() && !worker.plateJobLive(token),
        "P9: a legacy plate job cancelled before its preparation is dropped (plateJobLive false)");
  check(solves.load() == 0,
        "P9: the cancelled legacy job stopped inside its preparation (no conduction solve ran)");
  check(!worker.takeResult().has_value(), "P9: the cancelled legacy job publishes nothing");
  // The worker survived the throw and serves an untokened legacy job.
  worker.submit(sampleInput(), std::nullopt);
  std::optional<cryostudio::SolverThread::Done> done;
  for (int i = 0; i < 4000 && !done; ++i) {
    done = worker.takeResult();
    if (!done) std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  check(done && done->result && done->result->ok && solves.load() == 1,
        "P9: after the cancelled legacy job the worker solves the next one");
}

bool outOfMemoryShape(const cryo::PlateSimResult& r) {
  return !r.ok && r.error == std::optional<std::string>("Out of memory during the run") &&
         r.warnings.size() == 1 && r.warnings[0].code == "HOST_MEMORY_EXCEEDED" &&
         r.warnings[0].severity == cryo::WarningSeverity::Critical &&
         r.warnings[0].message ==
             "The run ran out of memory after it was admitted. Use a coarser voxel size.";
}

void checkOutOfMemoryRecovery() {
  std::atomic<int> built{0};
  cryostudio::SolverThread worker;
  worker.setBackendFactoryForTesting([&built]() -> std::unique_ptr<cryo::conduction::ConductionBackend> {
    const int n = ++built;
    return std::make_unique<OutOfMemoryBackend>(n % 2 == 1);
  });
  // Backend 1 throws during the plate job.
  worker.submit(sampleInput(), std::nullopt);
  std::optional<cryostudio::SolverThread::Done> plate;
  for (int i = 0; i < 4000 && !plate; ++i) {
    plate = worker.takeResult();
    if (!plate) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  check(plate && plate->result && outOfMemoryShape(*plate->result),
        "E19: bad_alloc in a plate job publishes ok=false with HOST_MEMORY_EXCEEDED");
  // Backend 2 (built anew after the reset) does not throw: the plate-auto job solves.
  worker.submitPlateAuto(sampleInput());
  std::optional<cryostudio::SolverThread::Done> autoDone;
  for (int i = 0; i < 4000 && !autoDone; ++i) {
    autoDone = worker.takePlateAutoResult();
    if (!autoDone) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  check(autoDone && autoDone->result && autoDone->result->ok && built.load() == 2,
        "E19: after a bad_alloc the next job builds a new backend and solves");
  // The transient lane: a backend that throws is reset too (backend 3 after a forced rebuild).
  worker.setCpuThreadCount(2);  // new settings: the worker builds backend 3, which throws
  cryo::plate::TransientInput tin;
  tin.plate = sampleInput();
  tin.plate.material = cryo::PlateMaterial{"copper", 390, 8960.0, 385.0};
  cryo::plate::TransientSpec spec;
  spec.durationS = 5;
  spec.step.dtMaxS = 1;
  worker.submitTransient(tin, spec);
  std::optional<cryostudio::SolverThread::TransientDone> march;
  for (int i = 0; i < 4000 && !march; ++i) {
    march = worker.takeTransientResult();
    if (!march) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  check(march && march->result && !march->result->ok &&
            march->result->error == std::optional<std::string>("Out of memory during the run") &&
            march->result->warnings.size() == 1 &&
            march->result->warnings[0].code == "HOST_MEMORY_EXCEEDED" &&
            outOfMemoryShape(march->result->lastStep) && built.load() == 3,
        "E19: bad_alloc in a transient march publishes ok=false with HOST_MEMORY_EXCEEDED");
  worker.submitPlateAuto(sampleInput());
  autoDone.reset();
  for (int i = 0; i < 4000 && !autoDone; ++i) {
    autoDone = worker.takePlateAutoResult();
    if (!autoDone) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  check(autoDone && autoDone->result && autoDone->result->ok && built.load() == 4,
        "E19: after the transient's bad_alloc the next job builds backend 4 and solves");
  // The plate-auto lane (the window's Run): backend 5 throws during a plate-auto job.
  worker.setCpuThreadCount(3);  // new settings: the worker builds backend 5, which throws
  worker.submitPlateAuto(sampleInput());
  autoDone.reset();
  for (int i = 0; i < 4000 && !autoDone; ++i) {
    autoDone = worker.takePlateAutoResult();
    if (!autoDone) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  check(autoDone && autoDone->result && outOfMemoryShape(*autoDone->result) && built.load() == 5,
        "E19: bad_alloc in a plate-auto job publishes ok=false with HOST_MEMORY_EXCEEDED");
  worker.submitPlateAuto(sampleInput());
  autoDone.reset();
  for (int i = 0; i < 4000 && !autoDone; ++i) {
    autoDone = worker.takePlateAutoResult();
    if (!autoDone) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  check(autoDone && autoDone->result && autoDone->result->ok && built.load() == 6,
        "E19: after the plate-auto bad_alloc the next job builds backend 6 and solves");
}

// ============================================================================================
// E19 run window (P4): mid-solve cancel and the measured solve progress of the plate-auto lane.
// The gates below are clock-free: a backend wrapper parks the worker at a chosen report (or after
// a chosen solve) on a condition variable, the test cancels while it is parked, then releases it.
// Time appears only as a generous upper bound of a wait.
// ============================================================================================
void checkS(bool condition, const std::string& message) { check(condition, message.c_str()); }

template <class Pred>
bool within(int seconds, Pred pred) {
  for (int i = 0; i < seconds * 1000; ++i) {
    if (pred()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return pred();
}

std::optional<cryostudio::SolverThread::Done> takeAutoWithin(cryostudio::SolverThread& worker, int seconds) {
  std::optional<cryostudio::SolverThread::Done> done;
  (void)within(seconds, [&] {
    done = worker.takePlateAutoResult();
    return done.has_value();
  });
  return done;
}

bool sameField(const cryo::PlateSimResult& a, const cryo::PlateSimResult& b) {
  return a.ok == b.ok && a.iterations == b.iterations &&
         std::memcmp(&a.residual, &b.residual, sizeof(double)) == 0 &&
         std::memcmp(&a.Tmax, &b.Tmax, sizeof(double)) == 0 && a.T.size() == b.T.size() &&
         (a.T.empty() ||
          std::memcmp(a.T.data(), b.T.data(), a.T.size() * sizeof(a.T.front())) == 0);
}

// A real CPU backend behind a gate. The worker installs its monitor through setSolveMonitor; the
// gate forwards every engine report to it and then parks at report `gateReport` of solve
// `gateSolve` (report 0 is the set-up poll, report k is CG iteration k - 1), or, with
// gateAfterSolve, right after solve `gateSolve` returned. With pollWhileGated the parked gate keeps
// polling the worker's monitor with a set-up-shaped report (residuals NaN: never published) until
// one of those polls throws, or the test gives up.
class MonitorGateBackend final : public cryo::conduction::ConductionBackend {
 public:
  explicit MonitorGateBackend(int threads = 1)
      : cpu(cryo::conduction::makeConductionBackend(cryo::conduction::BackendPreference::Cpu, threads)) {}
  // Any engine behind the gate (the GPU case wraps makeConductionBackend(Gpu)).
  explicit MonitorGateBackend(std::unique_ptr<cryo::conduction::ConductionBackend> inner)
      : cpu(std::move(inner)) {}
  std::unique_ptr<cryo::conduction::ConductionBackend> cpu;  // the wrapped engine
  std::mutex mutex;
  std::condition_variable cv;
  int gateSolve{0};
  int gateReport{-1};
  bool gateAfterSolve{false};
  bool pollWhileGated{false};
  bool gated{false}, giveUp{false};
  int epoch{0};  // release() count; a parked gate waits for the next one
  int solves{0}, solvesAtGate{0};
  int reportsThisSolve{0};
  int engineReports{0}, engineReportsAtGate{0};  // reports the engine made (gate polls excluded)
  int monitorCalls{0}, monitorCallsAtGate{0};    // calls into the worker's monitor
  int cancelThrows{0};                           // of those, the calls that threw SolveCancelled
  int releases{0};
  bool monitorAtRelease{false};  // a monitor was installed when releaseRetained() ran
  bool fieldAtRelease{false};    // the wrapped engine held a published field when releaseRetained() ran
  int installs{0}, clears{0};
  bool installed{false};
  // With parkInRelease, releaseRetained() parks (releaseParked) until the test sets releaseGo.
  bool parkInRelease{false}, releaseParked{false}, releaseGo{false};

  void release() {
    std::lock_guard<std::mutex> lock(mutex);
    ++epoch;
    cv.notify_all();
  }
  bool waitGated(int seconds = 60) {
    std::unique_lock<std::mutex> lock(mutex);
    return cv.wait_for(lock, std::chrono::seconds(seconds), [&] { return gated; });
  }
  // The threads that called solve(), and the engine reports made on any other thread.
  std::vector<std::thread::id> solveThreads;
  int offThreadReports{0};

  void setSolveMonitor(cryo::conduction::SolveMonitor m) override {
    {
      std::lock_guard<std::mutex> lock(mutex);
      if (m) ++installs; else ++clears;
      installed = static_cast<bool>(m);
    }
    if (!m) {
      cpu->setSolveMonitor({});
      return;
    }
    cpu->setSolveMonitor([this, m = std::move(m)](const cryo::conduction::SolveIteration& r) { forward(m, r); });
  }
  cryo::conduction::ConductionSolution solve(const cryo::conduction::ConductionProblem& problem,
                                             int threadCount) override {
    {
      std::lock_guard<std::mutex> lock(mutex);
      ++solves;
      reportsThisSolve = 0;
      if (std::find(solveThreads.begin(), solveThreads.end(), std::this_thread::get_id()) ==
          solveThreads.end())
        solveThreads.push_back(std::this_thread::get_id());
    }
    cryo::conduction::ConductionSolution solution = cpu->solve(problem, threadCount);
    std::unique_lock<std::mutex> lock(mutex);
    if (gateAfterSolve && !gated && solves == gateSolve) {
      gated = true;
      solvesAtGate = solves;
      engineReportsAtGate = engineReports;
      monitorCallsAtGate = monitorCalls;
      cv.notify_all();
      const int at = epoch;
      cv.wait(lock, [&] { return epoch > at; });
    }
    return solution;
  }
  const char* kind() const override { return cpu->kind(); }
  std::string describe() const override { return cpu->describe(); }
  const std::string& fallbackReason() const override { return cpu->fallbackReason(); }
  std::shared_ptr<cryo::conduction::GpuFieldHandle> lastField() const override { return cpu->lastField(); }
  std::uint64_t retainedHostBytes() const override { return cpu->retainedHostBytes(); }
  void releaseRetained() override {
    {
      std::unique_lock<std::mutex> lock(mutex);
      ++releases;
      monitorAtRelease = monitorAtRelease || installed;
      // Read before the release, which clears a published field (GpuBackend::releaseRetained).
      fieldAtRelease = fieldAtRelease || cpu->lastField() != nullptr;
      if (parkInRelease) {
        releaseParked = true;
        cv.notify_all();
        cv.wait(lock, [&] { return releaseGo; });
      }
    }
    cpu->releaseRetained();
  }

 private:
  void call(const cryo::conduction::SolveMonitor& m, const cryo::conduction::SolveIteration& r) {
    {
      std::lock_guard<std::mutex> lock(mutex);
      ++monitorCalls;
    }
    try {
      m(r);
    } catch (const cryo::conduction::SolveCancelled&) {
      std::lock_guard<std::mutex> lock(mutex);
      ++cancelThrows;
      throw;
    }
  }
  void forward(const cryo::conduction::SolveMonitor& m, const cryo::conduction::SolveIteration& r) {
    int index = 0;
    {
      std::lock_guard<std::mutex> lock(mutex);
      ++engineReports;
      index = reportsThisSolve++;
      if (solveThreads.empty() || solveThreads.back() != std::this_thread::get_id()) ++offThreadReports;
    }
    call(m, r);
    std::unique_lock<std::mutex> lock(mutex);
    if (gated || gateAfterSolve || solves != gateSolve || index != gateReport) return;
    gated = true;
    solvesAtGate = solves;
    engineReportsAtGate = engineReports;
    monitorCallsAtGate = monitorCalls;
    cv.notify_all();
    if (!pollWhileGated) {
      const int at = epoch;
      cv.wait(lock, [&] { return epoch > at; });
      return;
    }
    cryo::conduction::SolveIteration poll;
    poll.iteration = r.iteration;
    poll.maxIterations = r.maxIterations;
    poll.tolerance = r.tolerance;
    while (!giveUp) {
      lock.unlock();
      std::this_thread::yield();
      call(m, poll);  // throws SolveCancelled once the job's token is cancelled
      lock.lock();
    }
  }
};

// Every snapshot a worker publishes, in publish order (setProgressObserverForTesting).
using Snapshot = cryostudio::SolverThread::ProgressSnapshot;
struct ProgressLog {
  std::mutex mutex;
  std::vector<Snapshot> entries;
  void attach(cryostudio::SolverThread& worker) {
    worker.setProgressObserverForTesting([this](const Snapshot& s) {
      std::lock_guard<std::mutex> lock(mutex);
      entries.push_back(s);
    });
  }
  std::vector<Snapshot> of(const cryo::app::EngineJobToken& token) {
    std::lock_guard<std::mutex> lock(mutex);
    std::vector<Snapshot> mine;
    for (const Snapshot& s : entries)
      if (s.token == std::optional(token)) mine.push_back(s);
    return mine;
  }
};

// Lead ruling 49, read from a job's published snapshots: at each note change, what became of the
// solve that was shown.
struct NoteChanges {
  int multiDropped{0};  // a solve of a multi-solve job, dropped by the next note (the rule)
  int multiKept{0};     // ... kept under the next note (what the ruling forbids)
  int singleKept{0};    // a single solve kept under the next note (the rule)
  int singleDropped{0};
  std::int64_t maxSolveIndex{0};
  int doneNotes{0};     // snapshots whose note is the engine's "done"
};
NoteChanges noteChanges(const std::vector<Snapshot>& log) {
  NoteChanges c;
  for (std::size_t i = 0; i < log.size(); ++i) {
    if (log[i].solve) c.maxSolveIndex = std::max(c.maxSolveIndex, log[i].solve->solveIndex);
    if (log[i].note == cryo::plate::kDoneProgressNote) ++c.doneNotes;
    if (i == 0 || !log[i - 1].solve || log[i].note == log[i - 1].note) continue;
    if (log[i - 1].solve->singleSolve) {
      if (log[i].solve) ++c.singleKept; else ++c.singleDropped;
    } else {
      if (log[i].solve) ++c.multiKept; else ++c.multiDropped;
    }
  }
  return c;
}
std::string noteChangesText(const NoteChanges& c) {
  return "multiDropped=" + std::to_string(c.multiDropped) + " multiKept=" + std::to_string(c.multiKept) +
         " singleKept=" + std::to_string(c.singleKept) + " singleDropped=" + std::to_string(c.singleDropped) +
         " maxSolve=" + std::to_string(c.maxSolveIndex) + " doneNotes=" + std::to_string(c.doneNotes);
}

// The dry-ice pot (naturalConvection bath, embedded IPA table): props-free, several solves.
cryo::PlateSimInput dryIceBathInput() {
  cryo::PlateSimInput in;
  in.mesh = cryo::plate::generateBathPot();
  in.voxelSize = 0.002;
  in.material.k = 390;
  in.material.name = "copper";
  in.hCoolant = 0;
  in.Tcoolant = 194.7;
  in.wettedMode = cryo::WettedMode::Bath;
  cryo::BathSpec b;
  b.family = cryo::BathFamily::NaturalConvection;
  b.fluid = "IPA";
  b.bathTemp = 194.7;
  b.poured.volumeM3 = 7e-6;
  cryo::PortBox seal;
  seal.min = {0.006, 0.006, 0.0225};
  seal.max = {0.034, 0.034, 0.05};
  b.seal = seal;
  in.bath = b;
  in.load.sources.push_back(cryo::HeatSourceRect{0.014, 0.014, 0.012, 0.012, 4, "die"});
  return in;
}

// The E0 sample with a contact resistance (junction temperatures exist: the solve-for fixture).
cryo::PlateSimInput contactE0Input() {
  cryo::PlateSimInput input;
  input.mesh = cryo::plate::generateSamplePlate();
  input.voxelSize = 0.002;
  input.material = cryo::PlateMaterial{"copper", 390};
  input.hCoolant = 5000;
  input.Tcoolant = 250;
  input.wettedMode = cryo::WettedMode::InternalChannels;
  cryo::HeatSourceRect r{0.015, 0.01, 0.026, 0.033, 340, "die"};
  r.contactResistance = 20;
  input.load.sources.push_back(r);
  return input;
}

cryo::PlateSimInput tecE0Input() {
  cryo::TecStageSpec tec;
  tec.qMax = 57;
  tec.dtMax = 66;
  tec.iMax = 6.4;
  tec.vMax = 14.4;
  tec.thRef = 300;
  tec.current = 3.0;
  cryo::PlateSimInput in;
  in.mesh = cryo::plate::makeBoxMesh({0, 0, 0}, {0.02, 0.02, 0.006});
  in.voxelSize = 0.002;
  in.material = cryo::PlateMaterial{"Cu", 400};
  in.hCoolant = 5000;
  in.Tcoolant = 300;
  in.wettedMode = cryo::WettedMode::AllExceptBase;
  cryo::HeatSourceRect die{0.005, 0.005, 0.01, 0.01, 10, "die"};
  die.tec = tec;
  in.load.sources = {die};
  return in;
}

// Two-phase channels on the sample plate; `fluid` is TESTFLUID (the synthetic table below) or a
// CoolProp fluid the worker's prep builds a table for.
cryo::PlateSimInput channelsInput(const std::string& fluid) {
  cryo::PlateSimInput input;
  input.mesh = cryo::plate::generateSamplePlate();
  input.voxelSize = 0.001;
  input.material = cryo::PlateMaterial{"copper", 390};
  input.hCoolant = 5000;
  input.Tcoolant = 250;
  input.wettedMode = cryo::WettedMode::InternalChannels;
  cryo::HeatSourceRect r{0.01, 0.01, 0.04, 0.04, 200, "die"};
  r.contactResistance = 25;
  input.load.sources.push_back(r);
  cryo::ChannelFlowSpec spec;
  spec.refrigerant = fluid;
  spec.mdotTotal = 0.005;
  spec.inletPressure = 3e5;
  spec.inletEnthalpy = 220000;
  cryo::PortBox inlet;
  inlet.min = {0.0015, 0, 0};
  inlet.max = {0.004, 0.06, 0.008};
  cryo::PortBox outlet;
  outlet.min = {0.056, 0, 0};
  outlet.max = {0.0585, 0.06, 0.008};
  spec.inlet = inlet;
  spec.outlet = outlet;
  input.channels = spec;
  return input;
}

cryo::SatTable syntheticSatTable() {
  const int n = 16;
  cryo::SatTable s;
  s.fluid = "TESTFLUID";
  s.Pcrit = 4e6;
  s.Tcrit = 374;
  s.molarMass = 0.102;
  s.P.resize(static_cast<std::size_t>(n));
  for (int i = 0; i < n; ++i)
    s.P[static_cast<std::size_t>(i)] =
        std::exp(std::log(5e4) + ((std::log(5e5) - std::log(5e4)) * i) / (n - 1));
  const auto c = [n](double v) { return std::vector<double>(static_cast<std::size_t>(n), v); };
  s.Tbubble = c(250);
  s.Tdew = c(250);
  s.hF = c(200000);
  s.hG = c(400000);
  s.rhoF = c(1200);
  s.rhoG = c(10);
  s.muF = c(2e-4);
  s.muG = c(1e-5);
  s.kF = c(0.09);
  s.kG = c(0.012);
  s.cpF = c(1400);
  s.cpG = c(900);
  s.sigma = c(0.01);
  return s;
}

// The Adaptive 8 mm box of main()'s Prepare checks (CPU executor, a few seconds at most).
cryo::PlateSimInput adaptiveBoxInput() {
  cryo::PlateSimInput box = sampleInput();
  box.mesh = cryo::plate::makeBoxMesh({0, 0, 0}, {.008, .008, .008});
  cryo::DiscretizationSpec policy;
  policy.mode = cryo::DiscretizationMode::Adaptive;
  policy.adaptive = cryo::AdaptiveDiscretizationPolicy{};
  policy.adaptive->maxCells = 50000;
  policy.adaptive->minCellSize = .002;
  policy.adaptive->maxCellSize = .004;
  box.discretization = policy;
  box.wettedMode = cryo::WettedMode::AllExceptBase;
  box.load.sources = {{0, 0, .008, .008, 1, "test"}};
  return box;
}

double junctionOf(const cryo::PlateSimResult& r, const std::string& label) {
  if (!r.contactSources.has_value()) return std::numeric_limits<double>::quiet_NaN();
  for (const cryo::ContactSourceResult& e : *r.contactSources)
    if (e.label.has_value() && *e.label == label) return e.junctionTempPeak;
  return std::numeric_limits<double>::quiet_NaN();
}

// (a) + (e): a plain E0 job parked at CG iteration 4 of its only solve, then cancelled.
void checkPlateMidSolveCancel() {
  const cryo::PlateSimResult direct = cryo::plate::simulatePlate(
      sampleInput(), std::nullopt,
      cryo::conduction::makeConductionBackend(cryo::conduction::BackendPreference::Cpu, 1).get());
  checkS(direct.ok && direct.iterations > 20,
         "P4 (a): the E0 sample needs more than 20 CG iterations (iterations=" +
             std::to_string(direct.iterations) + ")");
  MonitorGateBackend gate;
  gate.gateSolve = 1;
  gate.gateReport = 5;  // the set-up poll is report 0, so this is iteration 4
  cryostudio::SolverThread worker;
  worker.setInjectedBackend(&gate);
  ProgressLog log;
  log.attach(worker);
  const cryo::app::EngineJobToken token{cryo::app::EngineJobKind::Plate, 501};
  worker.submitPlateAuto(sampleInput(), token);
  check(gate.waitGated(), "P4 (a): the job reaches CG iteration 4 of its solve");
  const cryostudio::SolverThread::ProgressSnapshot parked = worker.progressSnapshot();
  check(parked.token == std::optional(token), "P4 (e): the snapshot carries the job's token");
  check(parked.solve.has_value() && parked.solve->solveIndex == 1 && parked.solve->iteration == 4,
        "P4 (e): the snapshot's solve is solve 1 at iteration 4");
  check(parked.solve.has_value() && parked.solve->singleSolve,
        "P4 (e): a plain E0 run is a single solve");
  check(parked.solve.has_value() && parked.solve->fraction > 0.0 && parked.solve->fraction < 1.0 &&
            std::isfinite(parked.solve->residual) && parked.solve->tolerance > 0.0,
        "P4 (e): the parked solve has a measured fraction in (0, 1) and a finite residual");
  check(parked.note == cryo::plate::kSingleSolveProgressNote,
        "P4 (e): the stage note is the single-solve note");
  check(worker.plateJobLive(token), "P4 (a): plateJobLive is true while the job runs");
  check(worker.requestPlateCancel(token), "P4 (a): the running job accepts the cancel");
  check(worker.plateJobLive(token), "P4 (a): a cancelled job stays live until the worker drops it");
  gate.release();
  check(within(60, [&] { return !worker.busy(); }), "P4 (a): the worker goes idle after the cancel");
  check(!worker.takePlateAutoResult().has_value(), "P4 (a): a cancelled job publishes nothing");
  check(!worker.plateJobLive(token), "P4 (a): plateJobLive is false once the job is dropped");
  {
    std::lock_guard<std::mutex> lock(gate.mutex);
    checkS(gate.monitorCalls - gate.monitorCallsAtGate == 1 && gate.cancelThrows == 1,
           "P4 (a): exactly one more monitor call after the release, and it threw (calls=" +
               std::to_string(gate.monitorCalls - gate.monitorCallsAtGate) +
               " throws=" + std::to_string(gate.cancelThrows) + ")");
    check(gate.solves == 1, "P4 (a): no solve starts after the cancel");
    checkS(gate.releases == 1, "P4 (a): the cancel released the backend's retained memory once (releases=" +
                                   std::to_string(gate.releases) + ")");
    check(!gate.monitorAtRelease, "P4 (a): the monitor is cleared before the release (scope inside the try)");
    check(gate.installs == 1 && gate.clears == 1, "P4 (a): the monitor is installed once and cleared once");
    gate.gateSolve = 0;
  }
  const cryo::app::EngineJobToken next{cryo::app::EngineJobKind::Plate, 502};
  worker.submitPlateAuto(sampleInput(), next);
  const auto done = takeAutoWithin(worker, 60);
  check(done && done->token == std::optional(next) && done->result && done->result->ok,
        "P4 (a): a fresh token after the cancel publishes ok");
  check(done && done->result && sameField(*done->result, direct),
        "P4 (a): its field and solve summary equal a direct simulatePlate, bytewise");
  const cryostudio::SolverThread::ProgressSnapshot after = worker.progressSnapshot();
  check(after.token == std::optional(next) && after.solve.has_value() && after.solve->solveIndex == 1 &&
            after.solve->iteration == direct.iterations && after.solve->fraction == 1.0,
        "P4 (e): after a completed single solve the snapshot holds its last report (fraction 1)");
  // Lead ruling 49: a single solve keeps its bar through post-processing and "done".
  checkS(after.note == cryo::plate::kDoneProgressNote, "ruling 49: the completed single solve's last note is done (note '" +
                                   after.note + "')");
  {
    const std::vector<Snapshot> mine = log.of(next);
    const NoteChanges c = noteChanges(mine);
    checkS(c.singleKept >= 2 && c.singleDropped == 0 && c.multiKept == 0 && c.multiDropped == 0,
           "ruling 49: the single solve is kept under post-processing and done (" + noteChangesText(c) + ")");
    const bool postProcessingWithSolve = std::any_of(mine.begin(), mine.end(), [](const Snapshot& s) {
      return s.note == "post-processing" && s.solve.has_value() && s.solve->singleSolve;
    });
    check(postProcessingWithSolve, "ruling 49: the post-processing snapshot still holds the single solve");
  }
  std::lock_guard<std::mutex> lock(gate.mutex);
  check(gate.releases == 1, "P4 (a): a run that is not cancelled releases nothing");
}

// (b) + (e): a bath closure parked right after its bootstrap solve returned, then cancelled: the
// throw at the next outer-evaluation mark ends the job before another solve starts.
void checkCancelBetweenStages() {
  MonitorGateBackend gate;
  gate.gateSolve = 1;
  gate.gateAfterSolve = true;
  cryostudio::SolverThread worker;
  worker.setInjectedBackend(&gate);
  const cryo::app::EngineJobToken token{cryo::app::EngineJobKind::Plate, 511};
  worker.submitPlateAuto(dryIceBathInput(), token);
  check(gate.waitGated(), "P4 (b): the bath job returns from its bootstrap solve");
  const cryostudio::SolverThread::ProgressSnapshot parked = worker.progressSnapshot();
  check(parked.token == std::optional(token) && parked.solve.has_value() && parked.solve->solveIndex == 1,
        "P4 (e): the bath snapshot holds solve 1");
  check(parked.solve.has_value() && !parked.solve->singleSolve,
        "P4 (e): a bath closure is not a single solve");
  check(worker.requestPlateCancel(token), "P4 (b): the bath job accepts the cancel");
  gate.release();
  check(within(60, [&] { return !worker.busy(); }), "P4 (b): the worker goes idle after the cancel");
  check(!worker.takePlateAutoResult().has_value(), "P4 (b): the cancelled bath job publishes nothing");
  check(!worker.plateJobLive(token), "P4 (b): plateJobLive is false once the bath job is dropped");
  std::lock_guard<std::mutex> lock(gate.mutex);
  checkS(gate.solves == 1, "P4 (b): solve() is entered 0 more times after the cancel (solves=" +
                               std::to_string(gate.solves) + ")");
  check(gate.monitorCalls == gate.monitorCallsAtGate && gate.cancelThrows == 0,
        "P4 (b): the stop came from the stage mark, not from a monitor report");
  check(gate.releases == 1, "P4 (b): the cancel released the backend's retained memory");
}

// Lead ruling 49, the rule itself (applyProgressNote, the rule publishProgress applies under its
// lock): a note that differs from the current one, under the same token, drops a solve that is not
// a single solve; the same note re-published keeps it; a single solve is kept; the fraction does
// not decide; a new token starts with no solve.
void checkProgressNoteRule() {
  using cryostudio::SolverThread;
  const cryo::app::EngineJobToken job{cryo::app::EngineJobKind::Plate, 571};
  const cryo::app::EngineJobToken other{cryo::app::EngineJobKind::Plate, 572};
  const auto progress = [](std::int64_t index, double fraction, bool single) {
    cryostudio::SolveProgress p;
    p.solveIndex = index;
    p.iteration = 40;
    p.residual = 1e-4;
    p.tolerance = 1e-6;
    p.fraction = fraction;
    p.singleSolve = single;
    return p;
  };
  Snapshot s;
  SolverThread::applyProgressNote(s, 30.0, "outer evaluation 1/12", job,
                                  cryo::app::PlateBackendJobPhase::Solving);
  s.solve.emplace(progress(2, 1.0, false));
  SolverThread::applyProgressNote(s, 31.0, "outer evaluation 1/12", job, std::nullopt);
  check(s.solve.has_value() && s.solve->solveIndex == 2,
        "ruling 49: the same note re-published keeps the solve of a multi-solve job");
  check(s.pct == std::optional(31.0) && s.phase == std::optional(cryo::app::PlateBackendJobPhase::Solving),
        "ruling 49: the re-published note still updates pct and keeps the phase");
  SolverThread::applyProgressNote(s, 35.0, "outer evaluation 2/12", job, std::nullopt);
  check(!s.solve.has_value(), "ruling 49: a new note drops the finished solve of a multi-solve job");
  check(s.note == "outer evaluation 2/12" && s.pct == std::optional(35.0) && s.token == std::optional(job) &&
            s.phase == std::optional(cryo::app::PlateBackendJobPhase::Solving),
        "ruling 49: the new note, pct, token and phase are published");
  s.solve.emplace(progress(3, 0.3, false));
  SolverThread::applyProgressNote(s, 40.0, "outer evaluation 3/12", job, std::nullopt);
  check(!s.solve.has_value(), "ruling 49: the note decides, not the fraction (a solve at 0.3 is dropped too)");
  // A single solve keeps its bar through post-processing and done.
  SolverThread::applyProgressNote(s, 30.0, "solving conduction (CG)", other, std::nullopt);
  s.solve.emplace(progress(1, 1.0, true));
  SolverThread::applyProgressNote(s, 99.0, "post-processing", other, std::nullopt);
  check(s.solve.has_value() && s.solve->singleSolve, "ruling 49: a single solve is kept under post-processing");
  SolverThread::applyProgressNote(s, 100.0, "done", other, std::nullopt);
  check(s.solve.has_value() && s.solve->singleSolve, "ruling 49: a single solve is kept under done");
  // A new token starts with no solve, single or not.
  SolverThread::applyProgressNote(s, std::nullopt, "done", job, std::nullopt);
  check(!s.solve.has_value() && !s.phase.has_value() && s.token == std::optional(job),
        "a note of another token starts with no solve and no phase");
}

// Lead ruling 49 on the plate-auto lane: a bath closure (several solves). Parked at the set-up poll
// of its second solve, the snapshot shows the outer-evaluation note and no solve (solve 1 ended);
// parked again two reports later it holds solve 2. Every note change of the job dropped the solve
// shown, and the job's last notes (post-processing, done) leave none.
void checkSolveDroppedOnNoteChange() {
  MonitorGateBackend gate;
  gate.gateSolve = 2;
  gate.gateReport = 0;
  cryostudio::SolverThread worker;
  worker.setInjectedBackend(&gate);
  ProgressLog log;
  log.attach(worker);
  const cryo::app::EngineJobToken token{cryo::app::EngineJobKind::Plate, 521};
  worker.submitPlateAuto(dryIceBathInput(), token);
  check(gate.waitGated(), "ruling 49: the bath job reaches the set-up poll of its second solve");
  const Snapshot parked = worker.progressSnapshot();
  check(parked.note.starts_with("bath outer evaluation"),
        "ruling 49: the note published after solve 1 is the outer-evaluation mark");
  check(parked.token == std::optional(token) && !parked.solve.has_value(),
        "ruling 49: under the next note the finished solve 1 is no longer shown");
  {
    std::lock_guard<std::mutex> lock(gate.mutex);
    gate.gated = false;
    gate.gateReport = 2;  // solve 2, iteration 1
  }
  gate.release();
  check(gate.waitGated(), "ruling 49: the bath job reaches iteration 1 of its second solve");
  const Snapshot second = worker.progressSnapshot();
  check(second.note == parked.note && second.solve.has_value() && second.solve->solveIndex == 2 &&
            second.solve->iteration == 1 && !second.solve->singleSolve,
        "ruling 49: the next measured report puts solve 2 in, under the same note");
  gate.release();
  const auto done = takeAutoWithin(worker, 120);
  check(done && done->token == std::optional(token) && done->result && done->result->ok,
        "ruling 49: the parked bath job, not cancelled, completes and publishes");
  const NoteChanges c = noteChanges(log.of(token));
  checkS(c.multiKept == 0 && c.multiDropped >= 2 && c.maxSolveIndex > 2 && c.singleKept == 0,
         "ruling 49: every note change of the bath job dropped the solve shown (" + noteChangesText(c) + ")");
  const Snapshot last = worker.progressSnapshot();
  check(last.note == cryo::plate::kDoneProgressNote && !last.solve.has_value(),
        "ruling 49: after the closure's post-processing and done no solve is shown");
  // A second Run (a new token): parked at its set-up poll, before any measured report.
  {
    std::lock_guard<std::mutex> lock(gate.mutex);
    gate.gated = false;
    gate.gateSolve = gate.solves + 1;
    gate.gateReport = 0;
  }
  const cryo::app::EngineJobToken next{cryo::app::EngineJobKind::Plate, 522};
  worker.submitPlateAuto(sampleInput(), next);
  check(gate.waitGated(), "P4 (e): the next job reaches the set-up poll of its solve");
  const Snapshot fresh = worker.progressSnapshot();
  check(fresh.token == std::optional(next) && !fresh.solve.has_value(),
        "P4 (e): a new token's snapshot starts with no solve");
  gate.release();
  const auto nextDone = takeAutoWithin(worker, 60);
  check(nextDone && nextDone->token == std::optional(next) && nextDone->result && nextDone->result->ok,
        "P4 (e): the next job completes");
}

// Ruling 13: the lane's placeholder for a cancelled job is never published, even when the
// cancelled token is retired while the lane is still unwinding. The job is parked inside the
// cancel's release; meanwhile the same token is queued again and coalesced away (which erases it
// from the token lists). The next job is parked at its set-up poll, so the one-slot mailbox can
// be read before it publishes.
void checkCancelledPlaceholderNeverPublished() {
  MonitorGateBackend gate;
  gate.gateSolve = 1;
  gate.gateReport = 5;
  gate.parkInRelease = true;
  cryostudio::SolverThread worker;
  worker.setInjectedBackend(&gate);
  const cryo::app::EngineJobToken token{cryo::app::EngineJobKind::Plate, 581};
  const cryo::app::EngineJobToken later{cryo::app::EngineJobKind::Plate, 582};
  worker.submitPlateAuto(sampleInput(), token);
  check(gate.waitGated(), "ruling 13: the job reaches CG iteration 4");
  check(worker.requestPlateCancel(token), "ruling 13: the job accepts the cancel");
  gate.release();
  {
    std::unique_lock<std::mutex> lock(gate.mutex);
    check(gate.cv.wait_for(lock, std::chrono::seconds(60), [&] { return gate.releaseParked; }),
          "ruling 13: the cancelled job reaches its release");
  }
  worker.submitPlateAuto(sampleInput(), token);  // the same token queued again ...
  worker.submitPlateAuto(sampleInput(), later);  // ... and coalesced away: it leaves both lists
  {
    std::lock_guard<std::mutex> lock(gate.mutex);
    gate.gated = false;
    gate.gateSolve = 2;  // the later job's solve
    gate.gateReport = 0;
    gate.parkInRelease = false;
    gate.releaseGo = true;
  }
  gate.cv.notify_all();
  check(gate.waitGated(), "ruling 13: the later job reaches its set-up poll");
  check(!worker.takePlateAutoResult().has_value(),
        "ruling 13: the cancelled job's placeholder is not published");
  gate.release();
  const auto done = takeAutoWithin(worker, 60);
  check(done && done->token == std::optional(later) && done->result && done->result->ok,
        "ruling 13: the later job publishes normally");
}

// (c): tokened, monitored, not cancelled: the worker's bytes equal a direct simulatePlate.
void checkAutoMatchesSync() {
  for (const int width : {1, 4}) {
    for (const bool bath : {false, true}) {
      const cryo::PlateSimInput input = bath ? dryIceBathInput() : sampleInput();
      const cryo::PlateSimResult direct = cryo::plate::simulatePlate(
          input, std::nullopt,
          cryo::conduction::makeConductionBackend(cryo::conduction::BackendPreference::Cpu, width).get());
      cryostudio::SolverThread worker;
      worker.setCpuThreadCount(width);
      const cryo::app::EngineJobToken token{cryo::app::EngineJobKind::Plate,
                                            static_cast<std::uint64_t>(530 + width * 2 + (bath ? 1 : 0))};
      worker.submitPlateAuto(input, token);
      const auto done = takeAutoWithin(worker, 120);
      const std::string tag = std::string(bath ? "bath" : "E0") + " width " + std::to_string(width);
      checkS(done && done->result && done->result->ok && direct.ok,
             "P4 (c): " + tag + ": the worker and the direct solve are ok");
      checkS(done && done->result && sameField(*done->result, direct),
             "P4 (c): " + tag + ": the monitored worker result equals a direct simulatePlate, bytewise");
      // Lead ruling 49: the plain E0 run keeps its single solve to the end; the bath's last
      // notes (post-processing, done) dropped its last solve.
      const cryostudio::SolverThread::ProgressSnapshot last = worker.progressSnapshot();
      checkS(last.token == std::optional(token) && last.note == cryo::plate::kDoneProgressNote &&
                 (bath ? !last.solve.has_value() : last.solve.has_value() && last.solve->singleSolve),
             "P4 (c): " + tag + ": the finished job shows its single solve (E0) or no solve (bath)");
    }
  }
}

// (d): closing the app during a run. The destructor cancels every token; the parked job's next
// poll throws and the join returns. The gate keeps polling the worker's monitor while parked, so
// a destructor that does not cancel never returns (the bound below fails, then the gate gives up).
void checkDestructorStopsSolve() {
  MonitorGateBackend gate;
  gate.gateSolve = 1;
  gate.gateReport = 3;
  gate.pollWhileGated = true;
  auto worker = std::make_unique<cryostudio::SolverThread>();
  worker->setInjectedBackend(&gate);
  const cryo::app::EngineJobToken token{cryo::app::EngineJobKind::Plate, 541};
  worker->submitPlateAuto(sampleInput(), token);
  check(gate.waitGated(), "P4 (d): the job reaches CG iteration 2 of its solve");
  std::mutex closeMutex;
  std::condition_variable closeCv;
  bool destroyed = false;
  std::thread closer([&] {
    worker.reset();
    std::lock_guard<std::mutex> lock(closeMutex);
    destroyed = true;
    closeCv.notify_all();
  });
  bool returned = false;
  {
    std::unique_lock<std::mutex> lock(closeMutex);
    returned = closeCv.wait_for(lock, std::chrono::seconds(60), [&] { return destroyed; });
  }
  check(returned, "P4 (d): the destructor returns while the job is mid-solve (it cancels the job)");
  if (!returned) {
    std::lock_guard<std::mutex> lock(gate.mutex);
    gate.giveUp = true;
  }
  closer.join();
  std::lock_guard<std::mutex> lock(gate.mutex);
  if (!returned) return;
  checkS(gate.engineReports == gate.engineReportsAtGate,
         "P4 (d): the engine makes no further report after the destructor's cancel (reports after=" +
             std::to_string(gate.engineReports - gate.engineReportsAtGate) + ")");
  check(gate.cancelThrows == 1, "P4 (d): exactly one monitor call threw SolveCancelled");
  check(gate.solves == 1 && gate.releases == 1 && gate.installs == gate.clears,
        "P4 (d): no other solve ran, the release ran and the monitor was cleared");
}

// (f): an untokened job (the CLI's --plate-async) is monitored but never cancelled, even while an
// unrelated token is cancelled.
void checkUntokenedIgnoresOtherCancels() {
  MonitorGateBackend gate;
  gate.gateSolve = 1;
  gate.gateReport = 5;
  cryostudio::SolverThread worker;
  worker.setInjectedBackend(&gate);
  worker.submitPlateAuto(sampleInput());
  check(gate.waitGated(), "P4 (f): the untokened job is monitored (it reaches the gate)");
  const cryo::app::EngineJobToken other{cryo::app::EngineJobKind::Plate, 551};
  worker.submitPlateCoupled(sampleInput(), cryo::SystemSpec{}, std::nullopt, other);
  check(worker.requestPlateCancel(other), "P4 (f): an unrelated queued token accepts a cancel");
  {
    std::lock_guard<std::mutex> lock(gate.mutex);  // park again at iteration 7 of the same solve
    gate.gated = false;
    gate.gateReport = 8;
  }
  gate.release();
  check(gate.waitGated(), "P4 (f): the untokened job runs on past the cancel of the other token");
  const cryostudio::SolverThread::ProgressSnapshot parked = worker.progressSnapshot();
  check(!parked.token.has_value() && parked.note.empty() && !parked.pct.has_value() &&
            parked.solve.has_value() && parked.solve->iteration == 7,
        "P4 (f): a solve report of another token takes the snapshot over, with no stale note");
  gate.release();
  const auto done = takeAutoWithin(worker, 60);
  check(done && !done->token.has_value() && done->result && done->result->ok,
        "P4 (f): the untokened job completes and publishes while another token is cancelled");
  check(within(60, [&] { return !worker.busy(); }), "P4 (f): the worker goes idle");
  check(!worker.takeCoupledResult().has_value() && !worker.plateJobLive(other),
        "P4 (f): the cancelled unrelated job is dropped");
  std::lock_guard<std::mutex> lock(gate.mutex);
  check(gate.cancelThrows == 0 && gate.releases == 0 && gate.monitorCalls > gate.monitorCallsAtGate,
        "P4 (f): the untokened solve ran on with no throw and no release");
}

// Ruling 19: an Adaptive job cancelled mid-run publishes nothing. The gate parks the job in
// adaptiveExecution(), which the Adaptive engine asks for before its pass loop; the pass loop's own
// cancel check then returns E16_CANCELLED before any stage mark throws, and the lane drops it.
class AdaptiveGateBackend final : public cryo::conduction::ConductionBackend {
 public:
  std::unique_ptr<cryo::conduction::ConductionBackend> cpu =
      cryo::conduction::makeConductionBackend(cryo::conduction::BackendPreference::Cpu, 1);
  std::mutex mutex;
  std::condition_variable cv;
  bool armed{true}, gated{false}, released{false};
  int releases{0};
  cryo::conduction::ConductionSolution solve(const cryo::conduction::ConductionProblem& problem,
                                             int threadCount) override {
    return cpu->solve(problem, threadCount);
  }
  std::shared_ptr<cryo::conduction::adaptive::DiffusionExecutionBackend> adaptiveExecution() override {
    std::unique_lock<std::mutex> lock(mutex);
    if (armed) {
      armed = false;
      gated = true;
      cv.notify_all();
      cv.wait(lock, [&] { return released; });
    }
    lock.unlock();
    return cpu->adaptiveExecution();
  }
  const char* kind() const override { return "cpu"; }
  const std::string& fallbackReason() const override { return cpu->fallbackReason(); }
  void releaseRetained() override {
    {
      std::lock_guard<std::mutex> lock(mutex);
      ++releases;
    }
    cpu->releaseRetained();
  }
};

void checkAdaptiveCancelPublishesNothing() {
  AdaptiveGateBackend gate;
  cryostudio::SolverThread worker;
  worker.setInjectedBackend(&gate);
  const cryo::app::EngineJobToken token{cryo::app::EngineJobKind::Plate, 561};
  worker.submitPlateAuto(adaptiveBoxInput(), token);
  {
    std::unique_lock<std::mutex> lock(gate.mutex);
    check(gate.cv.wait_for(lock, std::chrono::seconds(60), [&] { return gate.gated; }),
          "ruling 19: the Adaptive job reaches its executor request");
  }
  check(worker.requestPlateCancel(token), "ruling 19: the running Adaptive job accepts the cancel");
  {
    std::lock_guard<std::mutex> lock(gate.mutex);
    gate.released = true;
  }
  gate.cv.notify_all();
  check(within(60, [&] { return !worker.busy(); }), "ruling 19: the worker goes idle after the cancel");
  check(!worker.takePlateAutoResult().has_value(), "ruling 19: a cancelled Adaptive job publishes nothing");
  check(!worker.plateJobLive(token), "ruling 19: plateJobLive is false once the Adaptive job is dropped");
  {
    // The engine returned its own cancelled result (no throw); the lane still frees what the run
    // held before it drops the job (R3).
    std::lock_guard<std::mutex> lock(gate.mutex);
    checkS(gate.releases == 1, "ruling 19: the Adaptive cancel released the retained memory once (releases=" +
                                   std::to_string(gate.releases) + ")");
  }
  const cryo::app::EngineJobToken next{cryo::app::EngineJobKind::Plate, 562};
  worker.submitPlateAuto(adaptiveBoxInput(), next);
  const auto done = takeAutoWithin(worker, 120);
  check(done && done->token == std::optional(next) && done->result && done->result->ok &&
            done->result->adaptive != nullptr,
        "ruling 19: the next Adaptive job publishes its result");
  const cryostudio::SolverThread::ProgressSnapshot last = worker.progressSnapshot();
  check(!last.solve.has_value(), "ruling 19: an Adaptive job publishes no Uniform solve progress");
  std::lock_guard<std::mutex> lock(gate.mutex);
  check(gate.releases == 1, "ruling 19: the Adaptive run that is not cancelled releases nothing");
}

// The app's own setup: the worker builds and owns its backend (backend_, through the factory
// seam), nothing is injected. A job parked at CG iteration 4 and cancelled frees the owned
// backend's retained memory, with the monitor installed and cleared on it, and the backend
// object survives for the next job. `gpu` wraps makeConductionBackend(Gpu) instead of the CPU:
// the cancel stops at a chunk boundary with no CPU fallback. Returns false when the GPU case has
// no device.
bool checkOwnedBackendMidSolveCancel(bool gpu) {
  using cryo::conduction::BackendPreference;
  const std::string tag = gpu ? "owned GPU backend" : "owned CPU backend";
  const auto engine = [gpu] {
    return gpu ? cryo::conduction::makeConductionBackend(BackendPreference::Gpu)
               : cryo::conduction::makeConductionBackend(BackendPreference::Cpu, 1);
  };
  const std::unique_ptr<cryo::conduction::ConductionBackend> directBackend = engine();
  if (gpu && !directBackend->fallbackReason().empty()) {
    std::printf("[gpu] SKIP: %s\n", directBackend->fallbackReason().c_str());
    return false;
  }
  const cryo::PlateSimResult direct = cryo::plate::simulatePlate(sampleInput(), std::nullopt, directBackend.get());
  // GPU reports: 0 solve() poll, 1 post-ensureArena poll, 2 iteration 0, 3 the first chunk (10).
  const int gateReport = gpu ? 3 : 5;
  checkS(direct.ok && direct.iterations > 20,
         "P4 " + tag + ": the E0 sample runs past the gate (iterations=" + std::to_string(direct.iterations) + ")");
  std::atomic<MonitorGateBackend*> gatePtr{nullptr};
  std::atomic<int> built{0};
  cryostudio::SolverThread worker;
  worker.setBackendFactoryForTesting([&]() -> std::unique_ptr<cryo::conduction::ConductionBackend> {
    auto gate = std::make_unique<MonitorGateBackend>(engine());
    gate->gateSolve = 1;
    gate->gateReport = gateReport;
    gatePtr.store(gate.get());
    ++built;
    return gate;
  });
  const cryo::app::EngineJobToken token{cryo::app::EngineJobKind::Plate, gpu ? 593u : 591u};
  worker.submitPlateAuto(sampleInput(), token);
  checkS(within(60, [&] { return gatePtr.load() != nullptr; }), "P4 " + tag + ": the worker builds its backend");
  MonitorGateBackend* gate = gatePtr.load();
  if (gate == nullptr) return true;
  checkS(gate->waitGated(), "P4 " + tag + ": the job reaches its gate report");
  checkS(worker.requestPlateCancel(token), "P4 " + tag + ": the running job accepts the cancel");
  gate->release();
  checkS(within(60, [&] { return !worker.busy(); }), "P4 " + tag + ": the worker goes idle after the cancel");
  checkS(!worker.takePlateAutoResult().has_value(), "P4 " + tag + ": a cancelled job publishes nothing");
  checkS(!worker.plateJobLive(token), "P4 " + tag + ": plateJobLive is false once the job is dropped");
  {
    std::lock_guard<std::mutex> lock(gate->mutex);
    checkS(gate->monitorCalls - gate->monitorCallsAtGate == 1 && gate->cancelThrows == 1 && gate->solves == 1,
           "P4 " + tag + ": one more monitor call, which threw, and no other solve");
    checkS(gate->releases == 1 && !gate->monitorAtRelease,
           "P4 " + tag + ": the cancel released the owned backend's retained memory once, monitor cleared (releases=" +
               std::to_string(gate->releases) + ")");
    checkS(gate->installs == 1 && gate->clears == 1,
           "P4 " + tag + ": the monitor was installed once and cleared once on the owned backend");
    checkS(gate->cpu->retainedHostBytes() == 0, "P4 " + tag + ": nothing is retained after the cancel");
    checkS(gate->cpu->fallbackReason().empty(),
           "P4 " + tag + ": the cancel caused no CPU fallback (" + gate->cpu->fallbackReason() + ")");
    checkS(!gate->fieldAtRelease && gate->cpu->lastField() == nullptr,
           "P4 " + tag + ": the cancelled solve published no field (none held when the release ran)");
    gate->gateSolve = 0;
  }
  const cryo::app::EngineJobToken next{cryo::app::EngineJobKind::Plate, gpu ? 594u : 592u};
  worker.submitPlateAuto(sampleInput(), next);
  const auto done = takeAutoWithin(worker, 120);
  checkS(done && done->token == std::optional(next) && done->result && done->result->ok,
         "P4 " + tag + ": the next token publishes ok");
  checkS(done && done->result && sameField(*done->result, direct),
         "P4 " + tag + ": its field equals a direct simulatePlate on a fresh backend, bytewise");
  checkS(built.load() == 1, "P4 " + tag + ": the backend object survives the cancel (built=" +
                                std::to_string(built.load()) + ")");
  std::lock_guard<std::mutex> lock(gate->mutex);
  checkS(gate->releases == 1, "P4 " + tag + ": the run that is not cancelled releases nothing");
  return true;
}

// A cancel that lands after the job's solve, between the lane's unlocked cancel check and its
// lock: the lane sees it under the lock, goes back and releases the retained memory before it
// drops the job, so plateJobLive is still true while the release runs and nothing is published.
void checkLateCancelReleasesBeforeDrop() {
  std::atomic<MonitorGateBackend*> gatePtr{nullptr};
  cryostudio::SolverThread worker;
  worker.setBackendFactoryForTesting([&]() -> std::unique_ptr<cryo::conduction::ConductionBackend> {
    auto gate = std::make_unique<MonitorGateBackend>(1);
    gate->parkInRelease = true;
    gatePtr.store(gate.get());
    return gate;
  });
  const cryo::app::EngineJobToken token{cryo::app::EngineJobKind::Plate, 595};
  std::atomic<int> hookCalls{0};
  std::atomic<bool> cancelAccepted{false};
  worker.setPlateAutoDropHookForTesting([&] {
    if (hookCalls.fetch_add(1) == 0) cancelAccepted.store(worker.requestPlateCancel(token));
  });
  worker.submitPlateAuto(sampleInput(), token);
  // Parked in the release, or (a lane that drops without releasing) the job already gone.
  (void)within(60, [&] {
    MonitorGateBackend* gate = gatePtr.load();
    if (gate == nullptr) return false;
    {
      std::lock_guard<std::mutex> lock(gate->mutex);
      if (gate->releaseParked) return true;
    }
    return hookCalls.load() > 0 && !worker.plateJobLive(token);
  });
  bool parked = false;
  if (MonitorGateBackend* gate = gatePtr.load()) {
    std::lock_guard<std::mutex> lock(gate->mutex);
    parked = gate->releaseParked;
  }
  check(cancelAccepted.load(), "late cancel: the job accepts a cancel after its solve, before the drop");
  check(parked, "late cancel: the lane releases the retained memory for a cancel seen under its lock");
  check(!parked || worker.plateJobLive(token), "late cancel: plateJobLive is true while the release runs");
  if (MonitorGateBackend* gate = gatePtr.load()) {
    std::lock_guard<std::mutex> lock(gate->mutex);
    gate->releaseGo = true;
    gate->cv.notify_all();
  }
  check(within(60, [&] { return !worker.busy(); }), "late cancel: the worker goes idle");
  check(!worker.takePlateAutoResult().has_value(), "late cancel: the cancelled job publishes nothing");
  check(!worker.plateJobLive(token), "late cancel: the job is dropped after its release");
  check(hookCalls.load() >= 2, "late cancel: the lane went back after the cancel it saw under its lock");
  if (MonitorGateBackend* gate = gatePtr.load()) {
    std::lock_guard<std::mutex> lock(gate->mutex);
    checkS(gate->releases == 1 && gate->cancelThrows == 0,
          "late cancel: one release, and no monitor call threw (releases=" + std::to_string(gate->releases) + ")");
  }
}

// Ruling 12: every progress callback and every monitor report of a run reaches the thread that
// called simulatePlate (the worker, in the app), never a pool worker, on the fixtures E0, bath,
// TEC, solve-for, channels and Adaptive. A 4-wide CPU backend, so pool workers exist.
// ============================================================================================
// E19 run window, round 2 (P8): the transient lane stops inside the seed or a step's solve.
// ============================================================================================
cryo::plate::TransientInput transientSampleInput() {
  cryo::plate::TransientInput tin;
  tin.plate = sampleInput();
  tin.plate.material = cryo::PlateMaterial{"copper", 390, 8960.0, 385.0};  // transient-capable
  // Seeded at 100 W, then 200 W from t = 0+: every step's solve has work to do (a constant load
  // holds the steady seed, and its step solves converge at their first report).
  tin.profiles.push_back({"test", cryo::plate::stepProfile(100.0, 200.0, 0.0)});
  return tin;
}

cryo::plate::TransientSpec transientSampleSpec() {
  cryo::plate::TransientSpec spec;
  spec.durationS = 5;
  spec.step.dtMaxS = 1;
  spec.frames.keyframeStride = 1;
  return spec;
}

std::optional<cryostudio::SolverThread::TransientDone> takeTransientWithin(cryostudio::SolverThread& worker,
                                                                           int seconds) {
  std::optional<cryostudio::SolverThread::TransientDone> done;
  (void)within(seconds, [&] {
    done = worker.takeTransientResult();
    return done.has_value();
  });
  return done;
}

std::optional<cryostudio::SolverThread::ScrubDone> takeScrubWithin(cryostudio::SolverThread& worker,
                                                                   int seconds) {
  std::optional<cryostudio::SolverThread::ScrubDone> done;
  (void)within(seconds, [&] {
    done = worker.takeScrubResult();
    return done.has_value();
  });
  return done;
}

bool sameDoubles(const std::vector<double>& a, const std::vector<double>& b) {
  return a.size() == b.size() &&
         (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(double)) == 0);
}

// The series, the frames and the final field of two marches, bytewise.
bool sameMarch(const cryo::plate::TransientResult& a, const cryo::plate::TransientResult& b) {
  bool frames = a.keyframes.size() == b.keyframes.size();
  for (std::size_t i = 0; frames && i < a.keyframes.size(); ++i)
    frames = a.keyframes[i].stepIndex == b.keyframes[i].stepIndex &&
             sameDoubles(a.keyframes[i].T, b.keyframes[i].T);
  return a.ok == b.ok && a.cancelled == b.cancelled && a.error == b.error &&
         sameDoubles(a.timeS, b.timeS) && sameDoubles(a.TmaxK, b.TmaxK) &&
         sameDoubles(a.TbaseAvgK, b.TbaseAvgK) && sameDoubles(a.residual, b.residual) && frames &&
         sameField(a.lastStep, b.lastStep);
}

// (d): a march parked inside the solve of step 2 (solve 3: the seed is solve 1), then cancelled:
// the lane publishes ok and cancelled with the seed and step 1, retains it as the scrub context
// and releases nothing; the march equals a direct one stopped by perStep after step 1, and the
// SAME backend (no release) then marches byte-equal to a fresh backend. `gpu` runs it on the
// worker's own GPU backend (false when no usable device: the caller skips).
bool checkTransientMidStepCancel(bool gpu) {
  using cryo::conduction::BackendPreference;
  const std::string tag = gpu ? "P8 transient (GPU)" : "P8 transient";
  const auto engine = [gpu] {
    return gpu ? cryo::conduction::makeConductionBackend(BackendPreference::Gpu)
               : cryo::conduction::makeConductionBackend(BackendPreference::Cpu, 1);
  };
  const std::unique_ptr<cryo::conduction::ConductionBackend> probe = engine();
  if (gpu && !probe->fallbackReason().empty()) {
    std::printf("[gpu] SKIP: %s\n", probe->fallbackReason().c_str());
    return false;
  }
  const cryo::plate::TransientInput tin = transientSampleInput();
  const cryo::plate::TransientSpec spec = transientSampleSpec();
  const cryo::plate::TransientResult byPerStep = cryo::plate::runTransient(
      tin, spec, [](int64_t step, int64_t, double, const cryo::plate::TransientStepScalars&) { return step < 1; },
      std::nullopt, engine().get());
  const cryo::plate::TransientResult direct =
      cryo::plate::runTransient(tin, spec, {}, std::nullopt, engine().get());
  checkS(byPerStep.ok && byPerStep.cancelled && byPerStep.timeS.size() == 2 && direct.ok &&
             direct.timeS.size() == 6,
         tag + ": the direct marches (a perStep cancel after step 1; the whole march) ran");
  std::atomic<MonitorGateBackend*> gatePtr{nullptr};
  std::atomic<int> built{0};
  cryostudio::SolverThread worker;
  ProgressLog log;
  log.attach(worker);
  worker.setBackendFactoryForTesting([&]() -> std::unique_ptr<cryo::conduction::ConductionBackend> {
    auto gate = std::make_unique<MonitorGateBackend>(engine());
    gate->gateSolve = 3;
    // The iteration-0 report of step 2's solve (the GPU polls twice before it).
    gate->gateReport = gpu ? 2 : 1;
    gatePtr.store(gate.get());
    ++built;
    return gate;
  });
  const cryo::app::EngineJobToken token{cryo::app::EngineJobKind::Plate, gpu ? 663u : 661u};
  worker.submitTransient(tin, spec, token);
  checkS(within(60, [&] { return gatePtr.load() != nullptr; }), tag + ": the worker builds its backend");
  MonitorGateBackend* gate = gatePtr.load();
  if (gate == nullptr) return true;
  checkS(gate->waitGated(), tag + ": the march reaches the solve of step 2");
  const cryostudio::SolverThread::ProgressSnapshot parked = worker.progressSnapshot();
  checkS(parked.token == std::optional(token) && parked.solve.has_value() &&
             parked.solve->solveIndex == 3 && parked.solve->iteration == 0 && !parked.solve->singleSolve &&
             std::isfinite(parked.solve->residual),
         tag + ": the snapshot carries the march's solve in progress under its token (solve 3, iteration 0)");
  checkS(parked.note.rfind("t = 1", 0) == 0 && parked.pct.has_value() && *parked.pct == 20.0,
         tag + ": the step note and percent of step 1 stay beside the solve (note '" + parked.note + "')");
  worker.requestTransientCancel();
  gate->release();
  const auto done = takeTransientWithin(worker, 120);
  checkS(done && done->token == std::optional(token) && done->cancelled && done->result &&
             done->result->ok && done->result->cancelled && done->result->timeS.size() == 2,
         tag + ": the march publishes ok and cancelled with the seed and step 1 (rows=" +
             std::to_string(done && done->result ? done->result->timeS.size() : 0) + ")");
  checkS(done && done->result && sameMarch(*done->result, byPerStep),
         tag + ": the partial equals a direct march stopped by perStep after step 1, bytewise");
  {
    std::lock_guard<std::mutex> lock(gate->mutex);
    checkS(gate->monitorCalls - gate->monitorCallsAtGate == 1 && gate->cancelThrows == 1 && gate->solves == 3,
           tag + ": one more monitor call after the release, it threw, and no other solve started (calls=" +
               std::to_string(gate->monitorCalls - gate->monitorCallsAtGate) +
               " throws=" + std::to_string(gate->cancelThrows) + " solves=" + std::to_string(gate->solves) + ")");
    checkS(gate->releases == 0, tag + ": a cancelled march releases nothing (its partial keeps its scrub context)");
    checkS(gate->installs == 1 && gate->clears == 1, tag + ": the monitor is installed once and cleared once");
    checkS(gate->cpu->fallbackReason().empty(), tag + ": the cancel caused no CPU fallback");
    gate->gateSolve = 0;
  }
  // The partial is the retained scrub context: a scrub of step 1 with the march's token is served.
  worker.submitScrub(1, token);
  const auto scrub = takeScrubWithin(worker, 60);
  checkS(scrub && scrub->field && done && done->result && done->result->keyframes.size() == 2 &&
             sameDoubles(*scrub->field, done->result->keyframes[1].T),
         tag + ": a scrub of the partial's last step is served from the retained march");
  const cryo::app::EngineJobToken next{cryo::app::EngineJobKind::Plate, gpu ? 664u : 662u};
  worker.submitTransient(tin, spec, next);
  const auto again = takeTransientWithin(worker, 120);
  checkS(again && again->token == std::optional(next) && again->result && !again->cancelled &&
             sameMarch(*again->result, direct),
         tag + ": the next march on the same backend (no release) equals a direct march on a fresh one");
  checkS(built.load() == 1, tag + ": the backend object survives the cancel");
  // Lead ruling 49: each step note ("t = ... s") follows its step's solve and drops it; the next
  // step's first report puts the next solve in. The step percent, which is the march's bar and
  // does not come from the solve, is published with each note as before.
  const std::vector<Snapshot> mine = log.of(next);
  const NoteChanges c = noteChanges(mine);
  checkS(c.maxSolveIndex == 6 && c.multiKept == 0 && c.multiDropped == 5 && c.singleKept == 0,
         tag + ": the march counts six solves and each step note dropped its step's solve (" +
             noteChangesText(c) + ")");
  std::vector<double> stepPct;
  for (std::size_t i = 0; i < mine.size(); ++i)
    if (mine[i].note.rfind("t = ", 0) == 0 && (i == 0 || mine[i - 1].note != mine[i].note))
      stepPct.push_back(mine[i].pct.value_or(-1.0));
  checkS(stepPct == std::vector<double>{20.0, 40.0, 60.0, 80.0, 100.0},
         tag + ": the five step notes carry the step percents 20 to 100, untouched");
  const cryostudio::SolverThread::ProgressSnapshot after = worker.progressSnapshot();
  checkS(after.token == std::optional(next) && after.note.rfind("t = 5", 0) == 0 &&
             after.pct == std::optional(100.0) && !after.solve.has_value(),
         tag + ": the completed march ends on its last step note and percent, with no solve shown");
  return true;
}

// (b), lane side: a cancel parked inside the seed's solve gives ok, cancelled and an empty
// series; the lane keeps today's retention rule for that shape (lead ruling 25): it becomes the
// scrub context (a scrub of it is answered empty), replacing the previous march's.
void checkTransientSeedCancel() {
  const std::string tag = "P8 transient seed";
  MonitorGateBackend gate;
  cryostudio::SolverThread worker;
  worker.setInjectedBackend(&gate);
  const cryo::plate::TransientInput tin = transientSampleInput();
  const cryo::plate::TransientSpec spec = transientSampleSpec();
  const cryo::app::EngineJobToken first{cryo::app::EngineJobKind::Plate, 671};
  worker.submitTransient(tin, spec, first);
  const auto done1 = takeTransientWithin(worker, 120);
  checkS(done1 && done1->result && done1->result->ok && !done1->cancelled, tag + ": a first march completes");
  {
    std::lock_guard<std::mutex> lock(gate.mutex);
    gate.solves = 0;
    gate.gateSolve = 1;
    gate.gateReport = 2;  // CG iteration 1 of the seed
  }
  const cryo::app::EngineJobToken second{cryo::app::EngineJobKind::Plate, 672};
  worker.submitTransient(tin, spec, second);
  checkS(gate.waitGated(), tag + ": the second march reaches its seed solve");
  worker.requestTransientCancel();
  gate.release();
  const auto done2 = takeTransientWithin(worker, 120);
  checkS(done2 && done2->token == std::optional(second) && done2->cancelled && done2->result &&
             done2->result->ok && done2->result->cancelled && done2->result->timeS.empty() &&
             done2->result->keyframes.empty() && !done2->result->error.has_value(),
         tag + ": the march publishes ok, cancelled and an empty series");
  {
    std::lock_guard<std::mutex> lock(gate.mutex);
    checkS(gate.solves == 1 && gate.cancelThrows == 1 && gate.releases == 0,
           tag + ": no other solve ran after the throw and nothing was released");
  }
  worker.submitScrub(0, second);
  const auto scrub2 = takeScrubWithin(worker, 60);
  checkS(scrub2 && scrub2->field && scrub2->field->empty(),
         tag + ": the empty march is the scrub context: a scrub of it is answered empty");
  worker.submitScrub(0, first);
  const auto scrub1 = takeScrubWithin(worker, 60);
  checkS(scrub1 && scrub1->field && scrub1->field->empty(),
         tag + ": it replaced the previous march's context (a scrub with the first token is refused)");
}

// The lane's backstop: a SolveCancelled that reaches the lane (here thrown by the injected
// backend's adaptiveExecution(), which the Adaptive march calls after its preparation) gives the
// set-up cancel's result and retains nothing: the previous march's scrub context stays.
class AdaptiveExecutionThrows final : public cryo::conduction::ConductionBackend {
 public:
  std::unique_ptr<cryo::conduction::ConductionBackend> cpu =
      cryo::conduction::makeConductionBackend(cryo::conduction::BackendPreference::Cpu, 1);
  std::atomic<bool> throwNow{false};
  cryo::conduction::ConductionSolution solve(const cryo::conduction::ConductionProblem& problem,
                                             int threads) override {
    return cpu->solve(problem, threads);
  }
  std::shared_ptr<cryo::conduction::adaptive::DiffusionExecutionBackend> adaptiveExecution() override {
    if (throwNow.load()) throw cryo::conduction::SolveCancelled{};
    return cpu->adaptiveExecution();
  }
  const char* kind() const override { return "cpu"; }
  const std::string& fallbackReason() const override { return cpu->fallbackReason(); }
};

void checkTransientBackstop() {
  const std::string tag = "P8 transient backstop";
  AdaptiveExecutionThrows backend;
  cryostudio::SolverThread worker;
  worker.setInjectedBackend(&backend);
  const cryo::app::EngineJobToken first{cryo::app::EngineJobKind::Plate, 681};
  worker.submitTransient(transientSampleInput(), transientSampleSpec(), first);
  const auto done1 = takeTransientWithin(worker, 120);
  checkS(done1 && done1->result && done1->result->ok && !done1->cancelled, tag + ": a first march completes");
  backend.throwNow = true;
  cryo::plate::TransientInput adaptive;
  adaptive.plate = adaptiveBoxInput();
  adaptive.plate.material = cryo::PlateMaterial{"copper", 390, 8960.0, 385.0};
  const cryo::app::EngineJobToken second{cryo::app::EngineJobKind::Plate, 682};
  worker.submitTransient(adaptive, transientSampleSpec(), second);
  const auto done2 = takeTransientWithin(worker, 120);
  checkS(done2 && done2->token == std::optional(second) && done2->cancelled && done2->result &&
             done2->result->ok && done2->result->cancelled && done2->result->timeS.empty() &&
             !done2->result->error.has_value() && done2->result->warnings.empty(),
         tag + ": a SolveCancelled that reaches the lane publishes ok, cancelled and an empty series");
  worker.submitScrub(1, first);
  const auto scrub = takeScrubWithin(worker, 60);
  checkS(scrub && scrub->field && !scrub->field->empty() && done1 && done1->result &&
             done1->result->keyframes.size() > 1 && sameDoubles(*scrub->field, done1->result->keyframes[1].T),
         tag + ": nothing was retained: the first march's scrub context still serves its token");
}

// ~SolverThread during a march: the destructor's transient cancel stops the step's solve at its
// next report instead of waiting for the step to end.
void checkDestructorStopsTransient() {
  const std::string tag = "P8 transient destructor";
  MonitorGateBackend gate;
  gate.gateSolve = 3;
  gate.gateReport = 1;
  gate.pollWhileGated = true;
  auto worker = std::make_unique<cryostudio::SolverThread>();
  worker->setInjectedBackend(&gate);
  worker->submitTransient(transientSampleInput(), transientSampleSpec(),
                          cryo::app::EngineJobToken{cryo::app::EngineJobKind::Plate, 691});
  checkS(gate.waitGated(), tag + ": the march reaches the solve of step 2");
  std::mutex closeMutex;
  std::condition_variable closeCv;
  bool destroyed = false;
  std::thread closer([&] {
    worker.reset();
    std::lock_guard<std::mutex> lock(closeMutex);
    destroyed = true;
    closeCv.notify_all();
  });
  bool returned = false;
  {
    std::unique_lock<std::mutex> lock(closeMutex);
    returned = closeCv.wait_for(lock, std::chrono::seconds(60), [&] { return destroyed; });
  }
  checkS(returned, tag + ": the destructor returns while the march is mid-solve (it cancels it)");
  if (!returned) {
    std::lock_guard<std::mutex> lock(gate.mutex);
    gate.giveUp = true;
  }
  closer.join();
  std::lock_guard<std::mutex> lock(gate.mutex);
  if (!returned) return;
  checkS(gate.engineReports == gate.engineReportsAtGate && gate.cancelThrows == 1 && gate.solves == 3,
         tag + ": no further engine report or solve after the cancel, and one monitor call threw");
}

void checkProgressCallsOnCallingThread() {
  struct Fixture {
    std::string name;
    cryo::PlateSimInput input;
    std::optional<cryo::SatTable> table;
    bool uniform;
  };
  std::vector<Fixture> fixtures;
  fixtures.push_back({"E0", sampleInput(), std::nullopt, true});
  fixtures.push_back({"bath", dryIceBathInput(), std::nullopt, true});
  fixtures.push_back({"TEC", tecE0Input(), std::nullopt, true});
  {
    const cryo::PlateSimResult fwd = cryo::plate::simulatePlate(contactE0Input(), std::nullopt);
    cryo::PlateSimInput solveFor = contactE0Input();
    solveFor.solveFor = cryo::SolveForSpec{"die", junctionOf(fwd, "die") - 3};
    fixtures.push_back({"solve-for", solveFor, std::nullopt, true});
  }
  fixtures.push_back({"channels", channelsInput("TESTFLUID"), syntheticSatTable(), true});
  fixtures.push_back({"Adaptive", adaptiveBoxInput(), std::nullopt, false});
  const std::thread::id caller = std::this_thread::get_id();
  for (const Fixture& f : fixtures) {
    auto backend = cryo::conduction::makeConductionBackend(cryo::conduction::BackendPreference::Cpu, 4);
    std::mutex mutex;
    std::size_t progressCalls = 0, progressElsewhere = 0, reports = 0, reportsElsewhere = 0;
    backend->setSolveMonitor([&](const cryo::conduction::SolveIteration&) {
      std::lock_guard<std::mutex> lock(mutex);
      ++reports;
      if (std::this_thread::get_id() != caller) ++reportsElsewhere;
    });
    const auto onProgress = [&](std::optional<double>, const std::string&) {
      std::lock_guard<std::mutex> lock(mutex);
      ++progressCalls;
      if (std::this_thread::get_id() != caller) ++progressElsewhere;
    };
    const cryo::PlateSimResult r = cryo::plate::simulatePlate(f.input, f.table, backend.get(), onProgress);
    backend->setSolveMonitor({});
    checkS(r.ok, "ruling 12: " + f.name + ": the run is ok");
    checkS(progressCalls > 0 && progressElsewhere == 0,
           "ruling 12: " + f.name + ": every onProgress call is on the calling thread (" +
               std::to_string(progressElsewhere) + " of " + std::to_string(progressCalls) + " elsewhere)");
    if (f.uniform)
      checkS(reports > 0 && reportsElsewhere == 0,
             "ruling 12: " + f.name + ": every monitor report is on the calling thread (" +
                 std::to_string(reportsElsewhere) + " of " + std::to_string(reports) + " elsewhere)");
  }
}

#ifdef CRYO_HAVE_COOLPROP
// The prep branch of the lane (CoolProp builds a channels table on the worker): its try block has
// its own MonitorScope and SolveCancelled catch. Parked at CG iteration 4 of the bootstrap solve.
void checkPrepBranchMidSolveCancel() {
  MonitorGateBackend gate;
  gate.gateSolve = 1;
  gate.gateReport = 5;
  cryostudio::SolverThread worker;
  worker.setInjectedBackend(&gate);
  const cryo::app::EngineJobToken token{cryo::app::EngineJobKind::Plate, 571};
  worker.submitPlateAuto(channelsInput("R134a"), token);
  check(gate.waitGated(), "P4 prep branch: the channels job reaches CG iteration 4 of its first solve");
  const cryostudio::SolverThread::ProgressSnapshot parked = worker.progressSnapshot();
  check(parked.solve.has_value() && parked.solve->solveIndex == 1 && !parked.solve->singleSolve,
        "P4 prep branch: the snapshot holds solve 1, not a single solve");
  check(worker.requestPlateCancel(token), "P4 prep branch: the channels job accepts the cancel");
  gate.release();
  check(within(60, [&] { return !worker.busy(); }), "P4 prep branch: the worker goes idle after the cancel");
  check(!worker.takePlateAutoResult().has_value(), "P4 prep branch: the cancelled channels job publishes nothing");
  check(!worker.plateJobLive(token), "P4 prep branch: plateJobLive is false once the job is dropped");
  std::lock_guard<std::mutex> lock(gate.mutex);
  check(gate.monitorCalls - gate.monitorCallsAtGate == 1 && gate.cancelThrows == 1 && gate.solves == 1,
        "P4 prep branch: one more monitor call, which threw, and no other solve");
  check(gate.releases == 1 && !gate.monitorAtRelease && gate.installs == 1 && gate.clears == 1,
        "P4 prep branch: the monitor was cleared, then the retained memory released once");
}

// ---- E19 run window, round 2 (P7): the coupled and loop lanes ------------------------------

// A one-branch loop of two E0 sample stations on single-phase water (the series-e0 fixture's
// inlet); each station is one Uniform solve of more than 20 CG iterations.
cryo::PlateLoopSpec loopSpecE0() {
  cryo::PlateLoopSpec spec;
  spec.inlet.fluid = "Water";
  spec.inlet.phase = cryo::LoopPhase::SinglePhase;
  spec.inlet.mdotTotal = 0.02;
  spec.inlet.pressure = 200000;
  spec.inlet.temperature = 300;
  cryo::PlateLoopBranchSpec branch;
  branch.id = "b1";
  for (const char* id : {"b1s1", "b1s2"}) {
    cryo::PlateSimInput station = sampleInput();
    station.Tcoolant = 300;
    branch.stations.push_back({id, station});
  }
  spec.branches.push_back(branch);
  return spec;
}

// The coupled forward run: the coupled sample without its solve-for, so the cascade sets the pool
// and one flooded closure (several solves with outer-evaluation marks) runs with onProgress.
cryo::PlateSimInput coupledForwardInput() {
  cryo::PlateSimInput input = coupledSampleInput();
  input.solveFor.reset();
  return input;
}

std::string canonicalLoop(const cryo::PlateLoopResult& r) {
  return cryostudio::canonicalPlateLoopResultJson(r).dump();
}
std::string canonicalPlate(const cryo::PlateSimResult& r) {
  return cryostudio::canonicalPlateResultJson(r).dump();
}

// The direct library calls the worker lanes must equal (plan P7 (c)).
cryo::PlateLoopResult directLoop(const cryo::PlateLoopSpec& spec, int width) {
  const std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
  const cryostudio::PlateLoopPrepResult prep = cryostudio::preparePlateLoopRun(*props, spec);
  check(prep.ok, "P7 (c): the loop's tables build");
  const auto backend = cryo::conduction::makeConductionBackend(cryo::conduction::BackendPreference::Cpu, width);
  cryo::PlateLoopResult r = cryo::coupled::runPlateLoop(prep.spec, prep.tables, backend.get());
  cryostudio::remapLoopCoolantWarnings(prep, r);
  for (const cryo::SimWarning& w : prep.warnings) r.warnings.push_back(w);
  return r;
}
cryo::PlateSimResult directCoupled(const cryo::PlateSimInput& input) {
  const std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
  cryo::coupled::CoupledPlateArgs args;
  args.input = input;
  args.cycleSpec = cascadeSpec();
  const auto backend = cryo::conduction::makeConductionBackend(cryo::conduction::BackendPreference::Cpu, 1);
  return cryo::coupled::runCoupledPlate(args, *props, backend.get());
}

std::optional<cryostudio::SolverThread::LoopDone> takeLoopWithin(cryostudio::SolverThread& worker, int seconds) {
  std::optional<cryostudio::SolverThread::LoopDone> done;
  (void)within(seconds, [&] {
    done = worker.takePlateLoopResult();
    return done.has_value();
  });
  return done;
}
std::optional<cryostudio::SolverThread::Done> takeCoupledWithin(cryostudio::SolverThread& worker, int seconds) {
  std::optional<cryostudio::SolverThread::Done> done;
  (void)within(seconds, [&] {
    done = worker.takeCoupledResult();
    return done.has_value();
  });
  return done;
}

// P7 (b): a Uniform loop station parked at CG iteration 4 of the first station's solve, then
// cancelled by its token (the window's "Cancel loop") or by its sequence (requestPlateLoopCancel,
// which the destructor calls). The job stops at the next report, releases, publishes nothing,
// and the next loop on the same backend equals the direct runPlateLoop.
void checkLoopMidSolveCancel(bool bySequence) {
  const std::string tag = bySequence ? "P7 loop, sequence cancel" : "P7 loop, token cancel";
  const std::string expected = canonicalLoop(directLoop(loopSpecE0(), 1));
  MonitorGateBackend gate;
  gate.gateSolve = 1;
  gate.gateReport = 5;  // the set-up poll is report 0, so this is iteration 4
  cryostudio::SolverThread worker;
  worker.setInjectedBackend(&gate);
  const cryo::app::EngineJobToken token{cryo::app::EngineJobKind::Plate, bySequence ? 602u : 601u};
  worker.submitPlateLoop(loopSpecE0(), token);
  checkS(gate.waitGated(), tag + ": the first station reaches CG iteration 4 of its solve");
  const cryostudio::SolverThread::ProgressSnapshot parked = worker.progressSnapshot();
  checkS(parked.token == std::optional(token) && parked.solve.has_value() &&
             parked.solve->solveIndex == 1 && parked.solve->iteration == 4,
         tag + ": the snapshot holds the station's solve under the loop token, at iteration 4");
  checkS(parked.solve.has_value() && !parked.solve->singleSolve && parked.solve->fraction > 0.0 &&
             parked.solve->fraction < 1.0 && std::isfinite(parked.solve->residual),
         tag + ": a loop station is not a single solve; its fraction is measured, in (0, 1)");
  checkS(parked.note.find("station b1s1 (1/2)") != std::string::npos,
         tag + ": the stage note is the station mark (" + parked.note + ")");
  if (bySequence) {
    worker.requestPlateLoopCancel();
  } else {
    checkS(worker.requestPlateCancel(token), tag + ": the running loop accepts the cancel");
  }
  checkS(worker.plateJobLive(token), tag + ": the cancelled loop stays live until the worker drops it");
  gate.release();
  checkS(within(60, [&] { return !worker.busy(); }), tag + ": the worker goes idle after the cancel");
  checkS(!worker.takePlateLoopResult().has_value(), tag + ": the cancelled loop publishes nothing");
  checkS(!worker.plateJobLive(token), tag + ": plateJobLive is false once the loop is dropped");
  {
    std::lock_guard<std::mutex> lock(gate.mutex);
    checkS(gate.monitorCalls - gate.monitorCallsAtGate == 1 && gate.cancelThrows == 1,
           tag + ": exactly one more monitor call after the release, and it threw (calls=" +
               std::to_string(gate.monitorCalls - gate.monitorCallsAtGate) +
               " throws=" + std::to_string(gate.cancelThrows) + ")");
    checkS(gate.solves == 1, tag + ": no station solve starts after the cancel");
    checkS(gate.releases == 1 && !gate.monitorAtRelease,
           tag + ": the cancel released the retained memory once, with the monitor cleared (releases=" +
               std::to_string(gate.releases) + ")");
    checkS(gate.installs == 1 && gate.clears == 1, tag + ": the monitor is installed once and cleared once");
    gate.gateSolve = 0;
  }
  const cryo::app::EngineJobToken next{cryo::app::EngineJobKind::Plate, bySequence ? 604u : 603u};
  worker.submitPlateLoop(loopSpecE0(), next);
  const auto done = takeLoopWithin(worker, 120);
  checkS(done && done->token == std::optional(next) && done->result && done->result->ok,
         tag + ": a later loop on the same backend publishes ok");
  checkS(done && done->result && canonicalLoop(*done->result) == expected,
         tag + ": its canonical dump equals the direct runPlateLoop's");
  std::lock_guard<std::mutex> lock(gate.mutex);
  checkS(gate.releases == 1, tag + ": a loop that is not cancelled releases nothing");
}

// P7 (c), loop: tokened (width 1) and untokened (width 4) loops through the monitored lane, not
// cancelled, equal the direct runPlateLoop canonical dump; the snapshot counts one solve per
// station.
void checkLoopMatchesDirect() {
  for (const int width : {1, 4}) {
    const std::string tag = "P7 (c) loop width " + std::to_string(width);
    const std::string expected = canonicalLoop(directLoop(loopSpecE0(), width));
    cryostudio::SolverThread worker;
    worker.setCpuThreadCount(width);
    ProgressLog log;
    log.attach(worker);
    std::optional<cryo::app::EngineJobToken> token;
    if (width == 1) token = cryo::app::EngineJobToken{cryo::app::EngineJobKind::Plate, 611};
    worker.submitPlateLoop(loopSpecE0(), token);
    const auto done = takeLoopWithin(worker, 120);
    checkS(done && done->token == token && done->result && done->result->ok,
           tag + ": the worker's loop is ok");
    checkS(done && done->result && canonicalLoop(*done->result) == expected,
           tag + ": the monitored worker loop equals the direct runPlateLoop, canonical dump");
    const cryostudio::SolverThread::ProgressSnapshot last = worker.progressSnapshot();
    checkS(last.token == token && last.solve.has_value() && last.solve->solveIndex == 2 &&
               !last.solve->singleSolve && last.solve->fraction == 1.0,
           tag + ": the snapshot holds the second station's last report (solve 2, fraction 1)");
    if (token) {
      // Lead ruling 49: the second station's note dropped the first station's finished solve; no
      // note follows the last station, so its solve stays until the job ends.
      const NoteChanges c = noteChanges(log.of(*token));
      checkS(c.multiDropped >= 1 && c.multiKept == 0 && c.singleKept == 0 && c.maxSolveIndex == 2,
             tag + ": the station note dropped the previous station's solve (" + noteChangesText(c) + ")");
      checkS(c.doneNotes == 0, tag + ": ruling 50: no snapshot of the live loop says done");
    }
  }
}

// P7 (a): a coupled solve-for job parked at CG iteration 4 of its first probe solve, then
// cancelled. The probe solves report through the monitor (probes pass no progress callback);
// stage 1 has run on two threads before it, and no solve ran off the worker thread. The next
// coupled job on the same backend equals the direct runCoupledPlate (P7 (c), coupled).
void checkCoupledMidSolveCancel() {
  const std::string expected = canonicalPlate(directCoupled(coupledSampleInput()));
  MonitorGateBackend gate;
  gate.gateSolve = 1;
  gate.gateReport = 5;
  cryostudio::SolverThread worker;
  worker.setInjectedBackend(&gate);
  ProgressLog log;
  log.attach(worker);
  const cryo::app::EngineJobToken token{cryo::app::EngineJobKind::Plate, 621};
  worker.submitPlateCoupled(coupledSampleInput(), cascadeSpec(), std::nullopt, token);
  check(gate.waitGated(), "P7 coupled: the first probe reaches CG iteration 4 of its solve");
  const cryostudio::SolverThread::ProgressSnapshot parked = worker.progressSnapshot();
  check(parked.token == std::optional(token) && parked.solve.has_value() &&
            parked.solve->solveIndex == 1 && parked.solve->iteration == 4 && !parked.solve->singleSolve,
        "P7 coupled: the snapshot holds the probe's solve 1 at iteration 4, not a single solve");
  check(worker.requestPlateCancel(token), "P7 coupled: the running coupled job accepts the cancel");
  check(worker.plateJobLive(token), "P7 coupled: the cancelled job stays live until the worker drops it");
  gate.release();
  check(within(60, [&] { return !worker.busy(); }), "P7 coupled: the worker goes idle after the cancel");
  check(!worker.takeCoupledResult().has_value(), "P7 coupled: the cancelled coupled job publishes nothing");
  check(!worker.plateJobLive(token), "P7 coupled: plateJobLive is false once the job is dropped");
  {
    std::lock_guard<std::mutex> lock(gate.mutex);
    checkS(gate.monitorCalls - gate.monitorCallsAtGate == 1 && gate.cancelThrows == 1 && gate.solves == 1,
           "P7 coupled: one more monitor call, which threw, and no other solve (calls=" +
               std::to_string(gate.monitorCalls - gate.monitorCallsAtGate) + " solves=" +
               std::to_string(gate.solves) + ")");
    checkS(gate.releases == 1 && !gate.monitorAtRelease && gate.installs == 1 && gate.clears == 1,
           "P7 coupled: the monitor was cleared, then the retained memory released once (releases=" +
               std::to_string(gate.releases) + ")");
    gate.gateSolve = 0;
  }
  const cryo::app::EngineJobToken next{cryo::app::EngineJobKind::Plate, 622};
  worker.submitPlateCoupled(coupledSampleInput(), cascadeSpec(), std::nullopt, next);
  const auto done = takeCoupledWithin(worker, 300);
  check(done && done->token == std::optional(next) && done->result && done->result->solveForResult,
        "P7 coupled: a later coupled job on the same backend publishes its search");
  check(done && done->result && canonicalPlate(*done->result) == expected,
        "P7 (c) coupled: the monitored worker result equals the direct runCoupledPlate, canonical dump");
  // Every probe solve is counted. This flooded search's probes report no stage notes (the run
  // cache gives them no callback) and its replayed finish reports only done, which the lane does
  // not publish (lead ruling 50): no note follows the last solve, so it stays shown until the job
  // ends, which closes the window (the cycle-backed case below has notes between its probes).
  const NoteChanges c = noteChanges(log.of(next));
  checkS(c.maxSolveIndex > 1 && c.multiKept == 0 && c.singleKept == 0,
         "P7 coupled: every probe solve of the job is counted (" + noteChangesText(c) + ")");
  checkS(c.doneNotes == 0, "ruling 50: the coupled job's final done note is not published (" +
                               noteChangesText(c) + ")");
  const cryostudio::SolverThread::ProgressSnapshot last = worker.progressSnapshot();
  check(last.token == std::optional(next) && last.solve.has_value() &&
            last.solve->solveIndex == c.maxSolveIndex && !last.solve->singleSolve &&
            last.note != cryo::plate::kDoneProgressNote,
        "P7 coupled: the finished job's snapshot holds its last solve, under a note that is not done");
  std::lock_guard<std::mutex> lock(gate.mutex);
  checkS(gate.solveThreads.size() == 1 && gate.offThreadReports == 0,
         "ruling 12, coupled: every solve and every report ran on one thread, the worker (threads=" +
             std::to_string(gate.solveThreads.size()) + ")");
  check(gate.releases == 1, "P7 coupled: a coupled job that is not cancelled releases nothing");
}

// Lead ruling 50: the cycle-backed solve-for (channels, no flooded seed) passes the coupled lane's
// callback into every probe's simulatePlate, so each probe reports its stage notes and the engine's
// done note. The coupled lane does not publish that note: while the job is live the snapshot's
// note is never done (the job's end closes the window), each probe's notes still arrive, and the
// result, not cancelled, equals the direct runCoupledPlate.
cryo::PlateSimInput coupledCycleBackedInput() {
  cryo::PlateSimInput input = coupledSampleInput();
  input.wettedMode = cryo::WettedMode::InternalChannels;
  input.flooded.reset();
  input.hCoolant = 6000;
  for (cryo::HeatSourceRect& r : input.load.sources) r.contactResistance = 20;
  input.solveFor = cryo::SolveForSpec{"die", 253.15};
  return input;
}

void checkCoupledNeverSaysDone() {
  const cryo::PlateSimInput input = coupledCycleBackedInput();
  const cryo::PlateSimResult direct = directCoupled(input);
  check(direct.ok && direct.solveForResult.has_value(), "ruling 50: the direct cycle-backed search is ok");
  cryostudio::SolverThread worker;
  worker.setCpuThreadCount(1);
  ProgressLog log;
  log.attach(worker);
  const cryo::app::EngineJobToken token{cryo::app::EngineJobKind::Plate, 631};
  worker.submitPlateCoupled(input, cascadeSpec(), std::nullopt, token);
  const auto done = takeCoupledWithin(worker, 300);
  check(done && done->token == std::optional(token) && done->result && done->result->solveForResult,
        "ruling 50: the coupled job publishes its search");
  check(done && done->result && canonicalPlate(*done->result) == canonicalPlate(direct),
        "ruling 50: the result, not cancelled, equals the direct runCoupledPlate (canonical dump)");
  const std::vector<Snapshot> mine = log.of(token);
  const NoteChanges c = noteChanges(mine);
  const auto probeNotes = std::count_if(mine.begin(), mine.end(), [](const Snapshot& s) {
    return s.note == "post-processing";
  });
  checkS(c.doneNotes == 0, "ruling 50: no snapshot of the live coupled job says done (" + noteChangesText(c) + ")");
  checkS(c.maxSolveIndex >= 3 && probeNotes >= 3,
         "ruling 50: several probes ran and each reported its notes (" + noteChangesText(c) + ")");
  checkS(c.multiKept == 0, "ruling 49: each note change of the coupled job dropped the solve shown");
}

// P7, coupled forward: the flooded closure is parked right after its first solve returned, then
// cancelled. The throw at the next outer-evaluation mark (the coupled onProgress) ends the job
// before another solve starts.
void checkCoupledCancelBetweenStages() {
  MonitorGateBackend gate;
  gate.gateSolve = 1;
  gate.gateAfterSolve = true;
  cryostudio::SolverThread worker;
  worker.setInjectedBackend(&gate);
  const cryo::app::EngineJobToken token{cryo::app::EngineJobKind::Plate, 631};
  worker.submitPlateCoupled(coupledForwardInput(), cascadeSpec(), std::nullopt, token);
  check(gate.waitGated(), "P7 coupled forward: the flooded closure returns from its first solve");
  check(worker.requestPlateCancel(token), "P7 coupled forward: the job accepts the cancel");
  gate.release();
  check(within(60, [&] { return !worker.busy(); }), "P7 coupled forward: the worker goes idle after the cancel");
  check(!worker.takeCoupledResult().has_value(), "P7 coupled forward: the cancelled job publishes nothing");
  check(!worker.plateJobLive(token), "P7 coupled forward: plateJobLive is false once the job is dropped");
  std::lock_guard<std::mutex> lock(gate.mutex);
  checkS(gate.solves == 1, "P7 coupled forward: solve() is entered 0 more times after the cancel (solves=" +
                               std::to_string(gate.solves) + ")");
  check(gate.monitorCalls == gate.monitorCallsAtGate && gate.cancelThrows == 0,
        "P7 coupled forward: the stop came from the stage mark, not from a monitor report");
  check(gate.releases == 1, "P7 coupled forward: the cancel released the retained memory");
}

// The destructor during a parked loop station or coupled probe: it cancels every token and the
// loop sequence, the parked job's next poll throws and the join returns. The gate keeps polling
// the worker's monitor while parked (a destructor that did not stop the job would never return).
void checkDestructorStopsLane(bool loop) {
  const std::string tag = loop ? "P7 loop destructor" : "P7 coupled destructor";
  MonitorGateBackend gate;
  gate.gateSolve = 1;
  gate.gateReport = 3;
  gate.pollWhileGated = true;
  auto worker = std::make_unique<cryostudio::SolverThread>();
  worker->setInjectedBackend(&gate);
  const cryo::app::EngineJobToken token{cryo::app::EngineJobKind::Plate, loop ? 641u : 642u};
  if (loop) {
    worker->submitPlateLoop(loopSpecE0(), token);
  } else {
    worker->submitPlateCoupled(coupledSampleInput(), cascadeSpec(), std::nullopt, token);
  }
  checkS(gate.waitGated(), tag + ": the job reaches CG iteration 2 of its first solve");
  std::mutex closeMutex;
  std::condition_variable closeCv;
  bool destroyed = false;
  std::thread closer([&] {
    worker.reset();
    std::lock_guard<std::mutex> lock(closeMutex);
    destroyed = true;
    closeCv.notify_all();
  });
  bool returned = false;
  {
    std::unique_lock<std::mutex> lock(closeMutex);
    returned = closeCv.wait_for(lock, std::chrono::seconds(60), [&] { return destroyed; });
  }
  checkS(returned, tag + ": the destructor returns while the job is mid-solve (it cancels the job)");
  if (!returned) {
    std::lock_guard<std::mutex> lock(gate.mutex);
    gate.giveUp = true;
  }
  closer.join();
  std::lock_guard<std::mutex> lock(gate.mutex);
  if (!returned) return;
  checkS(gate.engineReports == gate.engineReportsAtGate && gate.cancelThrows == 1,
         tag + ": no further engine report after the cancel, and one monitor call threw");
  checkS(gate.solves == 1 && gate.releases == 1 && gate.installs == gate.clears,
         tag + ": no other solve ran, the release ran and the monitor was cleared");
}

// A cancel that lands after the job's last solve, between the lane's unlocked cancel check and
// its lock (the drop hook): the coupled and loop lanes release the retained memory before they
// drop the job, as plate-auto does, so plateJobLive is still true while the release runs and
// nothing is published.
void checkLateCancelReleasesBeforeDropLane(bool loop) {
  const std::string tag = loop ? "P7 loop late cancel" : "P7 coupled late cancel";
  std::atomic<MonitorGateBackend*> gatePtr{nullptr};
  cryostudio::SolverThread worker;
  worker.setBackendFactoryForTesting([&]() -> std::unique_ptr<cryo::conduction::ConductionBackend> {
    auto gate = std::make_unique<MonitorGateBackend>(1);
    gate->parkInRelease = true;
    gatePtr.store(gate.get());
    return gate;
  });
  const cryo::app::EngineJobToken token{cryo::app::EngineJobKind::Plate, loop ? 651u : 652u};
  std::atomic<int> hookCalls{0};
  std::atomic<bool> cancelAccepted{false};
  worker.setPlateAutoDropHookForTesting([&] {
    if (hookCalls.fetch_add(1) == 0) cancelAccepted.store(worker.requestPlateCancel(token));
  });
  if (loop) {
    worker.submitPlateLoop(loopSpecE0(), token);
  } else {
    worker.submitPlateCoupled(coupledSampleInput(), cascadeSpec(), std::nullopt, token);
  }
  (void)within(300, [&] {
    MonitorGateBackend* gate = gatePtr.load();
    if (gate == nullptr) return false;
    {
      std::lock_guard<std::mutex> lock(gate->mutex);
      if (gate->releaseParked) return true;
    }
    return hookCalls.load() > 0 && !worker.plateJobLive(token);
  });
  bool parked = false;
  if (MonitorGateBackend* gate = gatePtr.load()) {
    std::lock_guard<std::mutex> lock(gate->mutex);
    parked = gate->releaseParked;
  }
  checkS(cancelAccepted.load(), tag + ": the job accepts a cancel after its last solve, before the drop");
  checkS(parked, tag + ": the lane releases the retained memory for a cancel seen under its lock");
  checkS(!parked || worker.plateJobLive(token), tag + ": plateJobLive is true while the release runs");
  if (MonitorGateBackend* gate = gatePtr.load()) {
    std::lock_guard<std::mutex> lock(gate->mutex);
    gate->releaseGo = true;
    gate->cv.notify_all();
  }
  checkS(within(60, [&] { return !worker.busy(); }), tag + ": the worker goes idle");
  const bool published = loop ? worker.takePlateLoopResult().has_value() : worker.takeCoupledResult().has_value();
  checkS(!published, tag + ": the cancelled job publishes nothing");
  checkS(!worker.plateJobLive(token), tag + ": the job is dropped after its release");
  checkS(hookCalls.load() >= 2, tag + ": the lane went back after the cancel it saw under its lock");
  if (MonitorGateBackend* gate = gatePtr.load()) {
    std::lock_guard<std::mutex> lock(gate->mutex);
    checkS(gate->releases == 1 && gate->cancelThrows == 0,
           tag + ": one release, and no monitor call threw (releases=" + std::to_string(gate->releases) + ")");
  }
}

// Ruling 12 for the new lanes: every progress callback and every monitor report of a coupled
// solve-for (stage 1 on two threads: auxProps given) and of a loop reaches the calling thread.
void checkCoupledAndLoopCallsOnCallingThread() {
  const std::thread::id caller = std::this_thread::get_id();
  for (const bool loop : {false, true}) {
    const std::string tag = loop ? "ruling 12: loop" : "ruling 12: coupled";
    auto backend = cryo::conduction::makeConductionBackend(cryo::conduction::BackendPreference::Cpu, 4);
    std::mutex mutex;
    std::size_t progressCalls = 0, progressElsewhere = 0, reports = 0, reportsElsewhere = 0;
    backend->setSolveMonitor([&](const cryo::conduction::SolveIteration&) {
      std::lock_guard<std::mutex> lock(mutex);
      ++reports;
      if (std::this_thread::get_id() != caller) ++reportsElsewhere;
    });
    const auto onProgress = [&](std::optional<double>, const std::string&) {
      std::lock_guard<std::mutex> lock(mutex);
      ++progressCalls;
      if (std::this_thread::get_id() != caller) ++progressElsewhere;
    };
    const std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
    bool ok = false;
    if (loop) {
      const cryostudio::PlateLoopPrepResult prep = cryostudio::preparePlateLoopRun(*props, loopSpecE0());
      ok = prep.ok && cryo::coupled::runPlateLoop(prep.spec, prep.tables, backend.get(), onProgress).ok;
    } else {
      const std::unique_ptr<cryo::PropsAPI> aux = cryo::makeCoolPropBackend();
      cryo::coupled::CoupledPlateArgs args;
      args.input = coupledSampleInput();
      args.cycleSpec = cascadeSpec();
      ok = cryo::coupled::runCoupledPlate(args, *props, backend.get(), onProgress, aux.get())
               .solveForResult.has_value();
    }
    backend->setSolveMonitor({});
    checkS(ok, tag + ": the run completes");
    checkS(progressCalls > 0 && progressElsewhere == 0,
           tag + ": every onProgress call is on the calling thread (" + std::to_string(progressElsewhere) +
               " of " + std::to_string(progressCalls) + " elsewhere)");
    checkS(reports > 0 && reportsElsewhere == 0,
           tag + ": every monitor report is on the calling thread (" + std::to_string(reportsElsewhere) +
               " of " + std::to_string(reports) + " elsewhere)");
  }
}
#endif  // CRYO_HAVE_COOLPROP
}  // namespace

void checkWorkerDeviceSelection() {
  using cryo::conduction::BackendPreference;
  cryostudio::SolverThread worker;
  const std::string first(32, 'f');
  const std::string second(32, 'e');
  const auto take = [&] {
    for (int attempt = 0; attempt < 2000; ++attempt) {
      if (auto done = worker.takePlateAutoResult()) return done->result;
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return std::shared_ptr<const cryo::PlateSimResult>{};
  };

  worker.setBackendPreference(BackendPreference::Gpu, first);
  worker.submitPlateAuto(sampleInput());
  // Selecting B immediately after submitting A exercises the same race on a queued or active job.
  worker.setBackendPreference(BackendPreference::Gpu, second);
  const auto a = take();
  check(a && a->ok && worker.engineDescription().starts_with("cpu") &&
        worker.engineDescription().find(first) != std::string::npos,
        "a queued solve keeps its explicit GPU and reports that device's CPU fallback");
  worker.submitPlateAuto(sampleInput());
  worker.setBackendPreference(BackendPreference::Cpu);
  const auto b = take();
  check(b && b->ok && worker.engineDescription().find(second) != std::string::npos,
        "switching device while GPU mode stays on invalidates the worker's cached backend");
  worker.submitPlateAuto(sampleInput());
  const auto cpu = take();
  const auto desc = worker.engineDescription();
  check(cpu && cpu->ok && desc.starts_with("cpu") && desc.find("gpu unavailable") == std::string::npos,
        "selecting CPU clears the previous GPU fallback for the next solve");
}

int main(int argc, char** argv) {
  if (argc > 1 && std::string(argv[1]) == "--gpu-cancel") {
    // gpu::solver_thread_cancel: the worker's owned GPU backend cancelled mid-solve.
    if (!checkOwnedBackendMidSolveCancel(true)) return 125;
    (void)checkTransientMidStepCancel(true);  // E19 P8: the transient lane on the owned GPU
    return failures == 0 ? 0 : 1;
  }
  checkWorkerDeviceSelection();
  {
    auto input=sampleInput();
    cryo::DiscretizationSpec policy;policy.mode=cryo::DiscretizationMode::Adaptive;
    policy.adaptive=cryo::AdaptiveDiscretizationPolicy{};policy.adaptive->maxCells=0;
    input.discretization=policy;
    const auto invalid=cryostudio::preparePlateReport(input,"revision-A");
    check(invalid.completion==cryo::app::PlateSolveCompletion::Failed && !invalid.mesh &&
          invalid.diagnostics.size()==1 && invalid.diagnostics[0].physicalRevision=="revision-A" &&
          !invalid.diagnostics[0].actions.empty(),"Prepare refuses invalid schema with revision-scoped corrective diagnostic");
    auto box=input; box.mesh=cryo::plate::makeBoxMesh({0,0,0},{.008,.008,.008});
    box.discretization->adaptive->maxCells=50000;box.discretization->adaptive->minCellSize=.002;
    box.discretization->adaptive->maxCellSize=.004;box.wettedMode=cryo::WettedMode::AllExceptBase;
    box.load.sources={{0,0,.008,.008,1,"test"}};
    const auto geometry=cryostudio::preparePlateReport(box,"geometry-revision");
    check(geometry.completion==cryo::app::PlateSolveCompletion::Completed && geometry.mesh &&
          geometry.mesh->solidCells>0 && geometry.geometryPreview &&
          geometry.geometryPreview->cells.size()==geometry.mesh->solidCells && geometry.mesh->estimatedDofs &&
          *geometry.mesh->estimatedDofs>geometry.mesh->solidCells &&
          geometry.actualMethod==cryo::app::PlateFieldMethod::Adaptive &&
          geometry.resolution==cryo::app::PlateResolutionStatus::NotAssessed &&
          geometry.physics==cryo::app::PlatePhysicsApplicability::NotAssessed,
          "Prepare reports actual solid leaves and engine unknown estimate without claiming thermal resolution or physics qualification");
    check(!anyThinDiagnostic(geometry), "2C: the 8 mm box Prepare report has no THIN_FEATURE diagnostic");
    {
      auto fin = box;
      fin.mesh = straddlingFinMesh();
      fin.discretization->adaptive->minCellSize = fin.discretization->adaptive->maxCellSize = .001;
      fin.load.sources = {{0, 0, .004, .004, 1, "test"}};
      const auto thin = cryostudio::preparePlateReport(fin, "thin-revision");
      const auto* d = reportDiagnostic(thin, cryo::plate::kThinFeatureLostCode);
      check(thin.completion == cryo::app::PlateSolveCompletion::Completed && thin.mesh,
            "2C: the straddling-fin Prepare report completes");
      check(d && d->severity == cryo::WarningSeverity::Warning && d->physicalRevision == "thin-revision" &&
                d->worldLocation && (*d->worldLocation)[0] >= .0018 && (*d->worldLocation)[0] <= .0022,
            "2C: Prepare reports a Warning THIN_FEATURE_LOST diagnostic located on the fin");
      check(d && std::any_of(d->actions.begin(), d->actions.end(), [](const cryo::app::PlateCorrectiveAction& a) {
              return a.kind == cryo::app::PlateCorrectiveActionKind::RefineRegion;
            }),
            "2C: the THIN_FEATURE_LOST diagnostic carries the RefineRegion action");
    }
    box.load.sources[0].x=.007;
    const auto partial=cryostudio::preparePlateReport(box,"partial-revision");
    check(partial.completion==cryo::app::PlateSolveCompletion::Failed && !partial.diagnostics.empty() &&
          partial.diagnostics[0].entityId==std::optional<std::string>("source:0") &&
          partial.diagnostics[0].physicalRevision=="partial-revision" && !partial.diagnostics[0].actions.empty(),
          "Prepare retains engine source identity and typed corrective actions without parsing warning text");
    cryostudio::SolverThread prepareWorker;
    const cryo::app::EngineJobToken prepToken{cryo::app::EngineJobKind::Plate,901};
    prepareWorker.submitPlatePreparation(input,prepToken,"revision-B");
    std::optional<cryostudio::SolverThread::PreparationDone> prepared;
    for(int n=0;n<2000 && !prepared;++n) {
      prepared=prepareWorker.takePlatePreparationResult();
      if(!prepared) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    check(prepared && prepared->token==prepToken && prepared->report.physicalRevision=="revision-B" &&
          !prepareWorker.takePlateAutoResult() && !prepareWorker.takeResult(),
          "Prepare uses a separate token-preserving mailbox without fabricating a thermal result");
    box.load.sources[0].x=0;
    const cryo::app::EngineJobToken solveToken{cryo::app::EngineJobKind::Plate,902};
    prepareWorker.submitPlateAuto(box,solveToken);
    std::optional<cryostudio::SolverThread::Done> adaptiveDone;
    for(int n=0;n<2000&&!adaptiveDone;++n) {
      adaptiveDone=prepareWorker.takePlateAutoResult();
      if(!adaptiveDone)std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const auto adaptiveDescription=prepareWorker.engineDescription();
    check(adaptiveDone&&adaptiveDone->token==solveToken&&adaptiveDone->result&&adaptiveDone->result->adaptive&&
          adaptiveDescription.find("Adaptive HMM f64")!=std::string::npos&&
          adaptiveDescription.find("cpu")!=std::string::npos&&adaptiveDescription.find("threads")==std::string::npos,
          "completed Adaptive worker disclosure uses actual operator metadata while preserving generation token");
  }
  checkPlatePublicationCancellation();
  checkOutOfMemoryRecovery();  // E19 no-cap (S5)
  checkLegacyPrepCancel();     // E19 run window (P9)
  // E19 run window (P4): mid-solve cancel and the measured solve progress of the plate-auto lane.
  checkProgressCallsOnCallingThread();  // ruling 12
  checkPlateMidSolveCancel();           // (a), (e)
  checkCancelBetweenStages();           // (b), (e)
  checkProgressNoteRule();              // lead ruling 49
  checkSolveDroppedOnNoteChange();      // (e), lead ruling 49
  checkAutoMatchesSync();               // (c)
  checkCancelledPlaceholderNeverPublished();  // ruling 13
  checkDestructorStopsSolve();          // (d)
  checkUntokenedIgnoresOtherCancels();  // (f)
  checkAdaptiveCancelPublishesNothing();  // ruling 19
  (void)checkOwnedBackendMidSolveCancel(false);  // the worker's own backend (no injection)
  checkLateCancelReleasesBeforeDrop();
  // E19 run window, round 2 (P8): the transient lane.
  (void)checkTransientMidStepCancel(false);  // (d)
  checkTransientSeedCancel();                // (b), lane side; lead ruling 25
  checkTransientBackstop();                  // the lane's SolveCancelled catch
  checkDestructorStopsTransient();
#ifdef CRYO_HAVE_COOLPROP
  checkPrepBranchMidSolveCancel();      // the second try block of the lane
  // E19 run window, round 2 (P7): the coupled and loop lanes.
  checkCoupledAndLoopCallsOnCallingThread();  // ruling 12
  checkLoopMidSolveCancel(false);       // (b), token
  checkLoopMidSolveCancel(true);        // (b), sequence
  checkLoopMatchesDirect();             // (c), loop
  checkCoupledMidSolveCancel();         // (a), (c) coupled
  checkCoupledNeverSaysDone();          // lead ruling 50
  checkCoupledCancelBetweenStages();
  checkDestructorStopsLane(true);
  checkDestructorStopsLane(false);
  checkLateCancelReleasesBeforeDropLane(true);
  checkLateCancelReleasesBeforeDropLane(false);
#endif
  cryostudio::SolverThread solver;
  check(!solver.busy(), "a new solver is idle");

  const cryo::app::EngineJobToken token{cryo::app::EngineJobKind::Plate, 42};
  solver.submitPlateAuto(sampleInput(), token);
  check(solver.busy(), "submit marks queued ownership busy before returning");
  const cryostudio::SolverThread::ProgressSnapshot queuedProgress = solver.progressSnapshot();
  check(queuedProgress.token == std::optional(token),
        "the queued progress snapshot carries the submitted generation token");

  std::optional<cryostudio::SolverThread::Done> done;
  for (int i = 0; i < 20000 && !done; ++i) {
    done = solver.takePlateAutoResult();
    if (!done) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  check(done.has_value() && done->result != nullptr, "the queued plate job publishes a result");
  check(done.has_value() && done->token == std::optional(token),
        "the completion preserves its generation token");
  const cryostudio::SolverThread::ProgressSnapshot finalProgress = solver.progressSnapshot();
  check(finalProgress.token == std::optional(token),
        "worker progress callbacks retain their source generation token");

  for (int i = 0; i < 2000 && solver.busy(); ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  check(!solver.busy(), "busy clears after the batch only when no mailbox remains pending");

  // Session width changes take effect on the next job and keep the numerical result intact.
  for (const int width : {1, 2}) {
    solver.setCpuThreadCount(width);
    solver.submitPlateAuto(sampleInput(), token);
    std::optional<cryostudio::SolverThread::Done> resized;
    for (int i = 0; i < 20000 && !resized; ++i) {
      resized = solver.takePlateAutoResult();
      if (!resized) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    check(resized.has_value() && resized->result != nullptr,
          "a job after a CPU width change completes");
    check(solver.engineDescription().find("(" + std::to_string(width) + " threads)") !=
              std::string::npos,
          "the next job uses the requested CPU width");
    if (done && done->result && resized && resized->result) {
      const auto& before = *done->result;
      const auto& after = *resized->result;
      check(before.ok == after.ok && before.Tmax == after.Tmax && before.Rjc == after.Rjc &&
                before.iterations == after.iterations && before.T.size() == after.T.size() &&
                (before.T.empty() || std::memcmp(before.T.data(), after.T.data(),
                                                before.T.size() * sizeof(float)) == 0),
            "CPU width changes preserve the published field bytes and solve summary");
    }
  }

  checkTransientMailbox();  // E9/α — the transient run + scrub mailbox transport (COOLPROP-free)
  checkAdaptivePortVerdict();  // E18 2B.5 — Prepare's Adaptive port verdict (COOLPROP-free)

#ifdef CRYO_HAVE_COOLPROP
  checkDiscretizationBeforeProperties();
  checkSupercriticalAppPath();  // review contracts#1 — the native app phase-dispatch gap
  checkSinglePhaseAppPath();    // the δ-final deferred BLOCKER — native sp app-path wiring
  checkTransientWaterTecAppPath();
  checkCoolantPrepAndRemap();   // E15/M0 — the authored-fluid prep + the dome-less warning remap
  checkBodyPowerTableSpan();    // E14 — body (component die) watts size the sp/sc tables
  checkBathAppPath();           // cap-review MAJOR 1 — native bath app-path SatTable wiring
  checkSolveForAppPath();       // E5γ — session solveFor threads through the real app path
  checkShowcasePresetAppPaths(); // E7 — the four mode-showcase presets, app path
  checkPoolPresetAppPath();     // E12β — the flooded-pool pair + the arc's realized jet values
  checkIhsAppPath();            // E8β — the meshed Threadripper preset through the app path
  checkCoupledMailbox();        // v0.5 — the coupled solve-for-power mailbox (submitPlateCoupled)
  checkTransientPoolSetupCancellation();  // issue #62 — setup cancel + phase propagation
#endif
  return failures == 0 ? 0 : 1;
}
