#include <chrono>
#include <cstdio>
#include <optional>
#include <thread>

#include "cryo/app/engine_coordinator.hpp"
#include "cryo/plate/sample.hpp"
#include "solver_thread.hpp"

#ifdef CRYO_HAVE_COOLPROP
#include <cmath>
#include <string>
#include "cryo/app/app_state.hpp"  // AppState (the waterblock preset app-path assembly)
#include "cryo/plate/channels/supercritical/scTable.hpp"
#include "cryo/plate/simulate.hpp"
#include "cryo/props.hpp"
#endif

namespace {
int failures = 0;

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  failures++;
}

#ifdef CRYO_HAVE_COOLPROP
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
  check(appResult.provenance.has_value() && appResult.provenance->engineVersion == "e7-sc-0.1.0",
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
}  // namespace

int main() {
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

#ifdef CRYO_HAVE_COOLPROP
  checkSupercriticalAppPath();  // review contracts#1 — the native app phase-dispatch gap
  checkSinglePhaseAppPath();    // the δ-final deferred BLOCKER — native sp app-path wiring
#endif
  return failures == 0 ? 0 : 1;
}
