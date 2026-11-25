// ============================================================================================
// coolant_preview_test.cpp — E18 2F.5 (spec 2F, "Custom editor and property preview"; acceptance
// test 8 "Preview equals the prep table"), ctest cryostudio::coolant_preview (CRYO_BUILD_COOLPROP).
//
//   1. previewCoolant against preparePlateLoopRun on ONE PropsAPI: a 1x1 setpoint loop of INCOMP
//      MEG 30 % at 2e5 Pa and 263.15 K — rho, cp, mu, k and freezeT equal the prep's
//      tables.liquid knot 0 and freezeT, bit for bit. At 255 K the prep refuses
//      COOLANT_BELOW_FREEZE and the preview shows the setpoint below freezeT; at fraction 0.9
//      both carry COOLANT_FRACTION_OUT_OF_RANGE. Replay: prep, preview MPG 40 %, prep again on
//      the same PropsAPI give equal table hashes (the preview does not disturb CoolProp state).
//      The UI-thread route (library and custom fluids) equals the worker route and the prep.
//   2. The mailbox, through a real SolverThread: a preview completion carries its ticket and
//      equals the direct preview; a preview never sets busy(); a newer request replaces a waiting
//      one (one queued behind a run is never computed once replaced); while a run holds the worker
//      the card says the preview updates after the run; a worker preference change does not
//      disturb it; and destroying the SolverThread with a preview waiting returns.
//   3. A preview is not a run and not an edit: the window's poll sequence over an AppState with
//      a chiller loop leaves documentKey, documentDirty, plateInputRevision, the undo history and
//      the engine coordinator untouched.
// ============================================================================================
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/coolant_table.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/props.hpp"
#include "solver_thread.hpp"
#include "ui/platelab/loop_panel_model.hpp"
#include "ui/platelab/plate_lab_view_model.hpp"

namespace {

int failures = 0;

void check(bool condition, const std::string& message) {
  if (condition) {
    std::printf("ok   %s\n", message.c_str());
    return;
  }
  std::fprintf(stderr, "FAIL %s\n", message.c_str());
  ++failures;
}

using cryostudio::ui::CoolantPreview;
using cryostudio::ui::CoolantPreviewRequest;

cryo::CoolantFluidSpec incomp(const char* name, double fraction) {
  cryo::CoolantFluidSpec f;
  f.kind = cryo::CoolantFluidKind::Incomp;
  f.name = name;
  f.massFraction = fraction;
  return f;
}

cryo::PlateSimInput stationInput() {
  cryo::PlateSimInput input;
  input.mesh = cryo::plate::generateSamplePlate();
  input.voxelSize = 0.001;
  input.material = cryo::PlateMaterial{"copper", 390};
  input.hCoolant = 5000;
  input.Tcoolant = 263.15;
  input.wettedMode = cryo::WettedMode::InternalChannels;
  input.load.sources.push_back(cryo::HeatSourceRect{0.01, 0.01, 0.04, 0.04, 200, "test"});
  return input;
}

// A 1x1 setpoint loop as AppState::effectiveLoopInlet derives it (solver_thread_test pattern):
// the inlet carries the loop fluid's name, single phase, the setpoint as the anchor temperature.
cryo::PlateLoopSpec setpointLoop(const cryo::CoolantFluidSpec& fluid, double pressure,
                                 double setpointK) {
  cryo::PlateLoopSpec spec;
  spec.inlet.fluid = cryo::coolantFluidName(fluid);
  spec.inlet.phase = cryo::LoopPhase::SinglePhase;
  spec.inlet.mdotTotal = 0.05;
  spec.inlet.pressure = pressure;
  spec.inlet.temperature = setpointK;
  cryo::PlateLoopBranchSpec branch;
  branch.id = "b1";
  branch.stations.push_back({"b1s1", stationInput()});
  spec.branches.push_back(branch);
  cryo::SecondaryLoopSpec secondary;
  secondary.fluid = fluid;
  secondary.sink.kind = cryo::SinkKind::Setpoint;
  secondary.sink.supplyT = setpointK;
  spec.secondary = secondary;
  return spec;
}

bool hasCode(const std::vector<cryo::SimWarning>& rows, const char* code) {
  for (const cryo::SimWarning& w : rows) {
    if (w.code == code) return true;
  }
  return false;
}

// Knot 0 and freezeT of the preview equal the prep's table, bit for bit.
bool previewEqualsPrep(const CoolantPreview& p, const cryostudio::PlateLoopPrepResult& prep) {
  if (!prep.tables.liquid.has_value() || !p.knot.has_value()) return false;
  const cryo::LiquidPropTable& t = *prep.tables.liquid;
  return p.knot->T == t.T.front() && p.knot->rho == t.rho.front() && p.knot->cp == t.cp.front() &&
         p.knot->mu == t.mu.front() && p.knot->k == t.k.front() && p.freezeT == t.freezeT;
}

bool samePreview(const CoolantPreview& a, const CoolantPreview& b) {
  if (!(a.fluid == b.fluid && a.pressure == b.pressure && a.anchorK == b.anchorK &&
        a.fluidName == b.fluidName && a.knot == b.knot && a.freezeT == b.freezeT &&
        a.ceilingT == b.ceilingT && a.unavailable == b.unavailable &&
        a.rows.size() == b.rows.size())) {
    return false;
  }
  for (std::size_t i = 0; i < a.rows.size(); ++i) {
    if (a.rows[i].code != b.rows[i].code || a.rows[i].message != b.rows[i].message) return false;
  }
  return true;
}

// Poll a SolverThread mailbox the way the window does (never blocking on the worker), up to 120 s.
template <typename Take>
auto pollUntil(Take take) -> decltype(take()) {
  for (int i = 0; i < 120000; ++i) {
    if (auto done = take()) return done;
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return std::nullopt;
}

// ---- 1. previewCoolant against preparePlateLoopRun ------------------------------------------
void previewEqualsPrepTable() {
  std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
  const cryo::CoolantFluidSpec meg = incomp("MEG", 0.3);
  const double P = 2e5;

  const cryostudio::PlateLoopPrepResult prep =
      cryostudio::preparePlateLoopRun(*props, setpointLoop(meg, P, 263.15));
  check(prep.ok && prep.tables.liquid.has_value(), "test 8: the MEG 30 % prep at 263.15 K builds");
  const CoolantPreview pv = cryostudio::previewCoolant(*props, meg, P, 263.15);
  check(previewEqualsPrep(pv, prep),
        "test 8: preview rho, cp, mu, k and freezeT == tables.liquid knot 0 and freezeT");
  check(pv.knot.has_value() && pv.knot->T == 263.15 && pv.freezeT.has_value() &&
            pv.ceilingT.has_value() && !pv.unavailable.has_value(),
        "test 8: the preview's knot 0 is the setpoint; freeze point and ceiling are known");
  if (pv.knot && pv.freezeT) {
    std::printf("     MEG 30%% @ 263.15 K: rho=%.17g cp=%.17g mu=%.17g k=%.17g freezeT=%.17g\n",
                pv.knot->rho, pv.knot->cp, pv.knot->mu, pv.knot->k, *pv.freezeT);
  }

  // 255 K: below MEG 30 %'s freezing point.
  const cryostudio::PlateLoopPrepResult cold =
      cryostudio::preparePlateLoopRun(*props, setpointLoop(meg, P, 255.0));
  check(!cold.ok && !cold.warnings.empty() &&
            cold.warnings.front().code == std::string(cryo::COOLANT_BELOW_FREEZE),
        "test 8: at 255 K the prep refuses COOLANT_BELOW_FREEZE");
  const CoolantPreview pvCold = cryostudio::previewCoolant(*props, meg, P, 255.0);
  check(pvCold.freezeT.has_value() && 255.0 < *pvCold.freezeT,
        "test 8: at 255 K the preview carries a freezeT above the setpoint");
  CoolantPreviewRequest coldRequest;
  coldRequest.fluid = meg;
  coldRequest.pressure = P;
  coldRequest.anchorK = 255.0;
  cryostudio::ui::CoolantPreviewState coldState;
  coldState.wanted = coldRequest;
  coldState.shown = pvCold;
  const cryostudio::ui::LoopCoolantPreviewView coldView =
      cryostudio::ui::presentLoopCoolantPreview(coldRequest, coldState);
  check(coldView.advisory.has_value() && coldView.advisoryCritical &&
            coldView.advisory->find("COOLANT_BELOW_FREEZE") != std::string::npos,
        "test 8: at 255 K the preview shows the setpoint below freezeT (Run refuses it)");

  // Fraction 0.9: outside CoolProp's fitted range.
  const cryo::CoolantFluidSpec meg90 = incomp("MEG", 0.9);
  const cryostudio::PlateLoopPrepResult rich =
      cryostudio::preparePlateLoopRun(*props, setpointLoop(meg90, P, 263.15));
  const CoolantPreview pvRich = cryostudio::previewCoolant(*props, meg90, P, 263.15);
  check(!rich.ok && hasCode(rich.warnings, cryo::COOLANT_FRACTION_OUT_OF_RANGE),
        "test 8: at fraction 0.9 the prep refuses COOLANT_FRACTION_OUT_OF_RANGE");
  check(!pvRich.knot.has_value() && hasCode(pvRich.rows, cryo::COOLANT_FRACTION_OUT_OF_RANGE),
        "test 8: at fraction 0.9 the preview shows COOLANT_FRACTION_OUT_OF_RANGE and no numbers");

  // Replay: prep, preview MPG 40 %, prep again on the SAME PropsAPI.
  const std::uint64_t hashBefore = cryo::liquidTableKnotHash(*prep.tables.liquid);
  const CoolantPreview mpg = cryostudio::previewCoolant(*props, incomp("MPG", 0.4), P, 263.15);
  check(mpg.knot.has_value(), "test 8 replay: the MPG 40 % preview reads properties");
  const cryostudio::PlateLoopPrepResult again =
      cryostudio::preparePlateLoopRun(*props, setpointLoop(meg, P, 263.15));
  check(again.ok && again.tables.liquid.has_value() &&
            cryo::liquidTableKnotHash(*again.tables.liquid) == hashBefore,
        "test 8 replay: the two prep tableHash values are equal across a preview");

  // The UI-thread route (CoolProp-free builders) equals the worker route and the prep.
  cryo::CoolantFluidSpec custom;
  custom.kind = cryo::CoolantFluidKind::Custom;
  custom.name = "custom";
  custom.T0 = 300.0;
  custom.rho0 = 1000.0;
  custom.rhoSlope = -0.3;
  custom.cp0 = 4000.0;
  custom.k0 = 0.6;
  custom.mu0 = 1e-3;
  custom.muLogSlope = -0.02;
  custom.freezeT = 270.0;
  cryo::CoolantFluidSpec ipa;
  ipa.kind = cryo::CoolantFluidKind::Library;
  ipa.name = "IPA";
  for (const auto& [fluid, anchor, what] :
       {std::tuple{custom, 290.0, "custom"}, std::tuple{ipa, 250.0, "library IPA"}}) {
    const std::optional<CoolantPreview> local =
        cryostudio::previewCoolantWithoutProps(fluid, P, anchor);
    const CoolantPreview worker = cryostudio::previewCoolant(*props, fluid, P, anchor);
    const cryostudio::PlateLoopPrepResult fluidPrep =
        cryostudio::preparePlateLoopRun(*props, setpointLoop(fluid, P, anchor));
    check(local.has_value() && samePreview(*local, worker),
          std::string("2F.5: the UI-thread route equals the worker route (") + what + ")");
    check(fluidPrep.ok && local.has_value() && previewEqualsPrep(*local, fluidPrep),
          std::string("2F.5: the UI-thread preview equals the prep's knot 0 (") + what + ")");
  }
  check(!cryostudio::previewCoolantWithoutProps(meg, P, 263.15).has_value() &&
            !cryostudio::previewCoolantWithoutProps(cryo::CoolantFluidSpec{}, P, 300.0).has_value(),
        "2F.5: CoolProp and INCOMP fluids are never previewed off the worker");
  const CoolantPreview nonFinite = cryostudio::previewCoolant(*props, meg, P, std::nan(""));
  check(nonFinite.unavailable.has_value() && !nonFinite.knot.has_value(),
        "2F.5: a non-finite anchor gives an error preview, not a throw");
}

// ---- 2. The mailbox through a real SolverThread ---------------------------------------------
void mailbox() {
  std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
  const cryo::CoolantFluidSpec meg = incomp("MEG", 0.3);
  const double P = 2e5;
  const CoolantPreview direct = cryostudio::previewCoolant(*props, meg, P, 263.15);

  {
    cryostudio::SolverThread worker;
    const std::uint64_t ticket = worker.submitCoolantPreview(meg, P, 263.15);
    bool everBusy = worker.busy();
    std::optional<cryostudio::SolverThread::CoolantPreviewDone> done;
    for (int i = 0; i < 120000 && !done; ++i) {
      done = worker.takeCoolantPreview();
      everBusy = everBusy || worker.busy();
      if (!done) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    check(done.has_value() && done->ticket == ticket,
          "2F.5 mailbox: the completion carries its request's ticket");
    check(done.has_value() && samePreview(done->preview, direct),
          "2F.5 mailbox: the worker's preview equals previewCoolant on its own PropsAPI");
    check(!everBusy && !worker.busy(), "2F.5 mailbox: a preview never sets busy() (not a run)");
    check(!worker.takeCoolantPreview().has_value(), "2F.5 mailbox: a completion is taken once");

    // A worker preference change between submit and take does not disturb a preview (a preview
    // never touches the conduction backend).
    const std::uint64_t t2 = worker.submitCoolantPreview(meg, P, 263.15);
    worker.setBackendPreference(cryo::conduction::BackendPreference::Gpu);
    worker.setCpuThreadCount(2);
    const auto afterPref = pollUntil([&] { return worker.takeCoolantPreview(); });
    check(afterPref.has_value() && afterPref->ticket == t2 && t2 > ticket &&
              samePreview(afterPref->preview, direct),
          "2F.5 mailbox: a worker preference change leaves the preview intact; tickets increase");
    worker.setBackendPreference(cryo::conduction::BackendPreference::Cpu);
    worker.setCpuThreadCount(0);

    // Coalescing behind a run: a plate solve holds the worker while three previews are submitted.
    // A preview captured with the plate (at most the first) may run; the second waits and is
    // replaced by the third, so it is never computed. The card meanwhile says the preview updates
    // after the run.
    // Determinism: the second request is submitted only after the worker has demonstrably taken
    // the plate run out of the mailbox (the worker publishes the job's token with a phase when it
    // admits the job, which a queued submit does not), so the run is in flight and the second
    // request can only be replaced, never swept into the same batch. No sleep as synchronisation.
    const cryo::app::EngineJobToken plateToken{cryo::app::EngineJobKind::Plate, 4242};
    worker.submitPlateAuto(stationInput(), plateToken);
    const CoolantPreviewRequest r1{meg, P, 263.15, cryostudio::ui::CoolantPreviewAnchor::Setpoint};
    CoolantPreviewRequest r2 = r1;
    r2.anchorK = 264.15;
    CoolantPreviewRequest r3 = r1;
    r3.anchorK = 265.15;
    cryostudio::ui::CoolantPreviewState card;
    std::uint64_t tickets[3] = {0, 0, 0};
    const CoolantPreviewRequest* requests[3] = {&r1, &r2, &r3};
    bool runStarted = false;
    for (int i = 0; i < 3; ++i) {
      if (i == 1) {
        // r1 went in with the plate run (it may run in the same batch); the worker must have
        // started the run before r2 goes in.
        runStarted = pollUntil([&]() -> std::optional<bool> {
                       const auto snap = worker.progressSnapshot();
                       if (snap.token == plateToken && snap.phase.has_value()) return true;
                       return std::nullopt;
                     }).has_value();
      }
      (void)cryostudio::ui::stepCoolantPreview(card, *requests[i]);
      tickets[i] = worker.submitCoolantPreview(requests[i]->fluid, requests[i]->pressure,
                                               requests[i]->anchorK);
      cryostudio::ui::coolantPreviewSubmitted(card, tickets[i]);
    }
    card.workerBusy = worker.busy();
    const bool runHeldWorker = card.workerBusy;
    check(runStarted, "2F.5 mailbox: the worker started the plate run before the second request");
    check(runHeldWorker, "2F.5 mailbox: the plate run still holds the worker after the submits");
    const cryostudio::ui::LoopCoolantPreviewView waiting =
        cryostudio::ui::presentLoopCoolantPreview(r3, card);
    check(waiting.rows.empty() && waiting.pendingNote.has_value() &&
              waiting.pendingNote->find("updates after the current run") != std::string::npos,
          "2F.5 mailbox: while a run holds the worker the card shows the pending note, no numbers");
    std::vector<std::uint64_t> seen;
    bool plateDone = false;
    for (int i = 0; i < 240000 && !(plateDone && card.shown.has_value()); ++i) {
      if (auto d = worker.takeCoolantPreview()) {
        seen.push_back(d->ticket);
        (void)cryostudio::ui::acceptCoolantPreview(card, d->ticket, std::move(d->preview));
      }
      if (worker.takePlateAutoResult().has_value()) plateDone = true;
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    bool secondComputed = false;
    for (std::uint64_t t : seen) secondComputed = secondComputed || t == tickets[1];
    check(plateDone && !seen.empty() && seen.back() == tickets[2] && !secondComputed,
          "2F.5 mailbox: a newer request replaces a waiting one (the replaced request is never "
          "computed; the newest is)");
    check(card.shown.has_value() && card.shown->anchorK == 265.15 &&
              !card.pendingTicket.has_value(),
          "2F.5 mailbox: the card shows only the newest request's preview");
  }

  // Shutdown with a preview waiting (and one more submitted at once): the destructor returns and
  // nothing outlives the SolverThread.
  const auto start = std::chrono::steady_clock::now();
  {
    cryostudio::SolverThread worker;
    (void)worker.submitCoolantPreview(meg, P, 263.15);
    (void)worker.submitCoolantPreview(incomp("MPG", 0.4), P, 263.15);
    worker.discardCoolantPreview();
    (void)worker.submitCoolantPreview(meg, P, 270.0);
  }
  const double seconds =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  check(seconds < 60.0, "2F.5 mailbox: destroying the SolverThread with a preview waiting returns");

  // discardCoolantPreview drops an untaken completion (the document-replace hook calls it).
  {
    cryostudio::SolverThread worker;
    const std::uint64_t first = worker.submitCoolantPreview(meg, P, 263.15);
    const auto firstDone = pollUntil([&] { return worker.takeCoolantPreview(); });
    check(firstDone.has_value() && firstDone->ticket == first,
          "2F.5 mailbox: a fresh worker answers its first preview");
    (void)worker.submitCoolantPreview(meg, P, 264.15);
    // One INCOMP preview on a warm backend takes milliseconds; wait for it to be published.
    std::this_thread::sleep_for(std::chrono::milliseconds(1000));
    worker.discardCoolantPreview();
    check(!worker.takeCoolantPreview().has_value(),
          "2F.5 mailbox: discardCoolantPreview drops an untaken completion");
  }
}

// ---- 3. A preview is not a run and not an edit ----------------------------------------------
void notARun() {
  cryo::app::AppState app;
  cryo::app::PlateLoopUI loop;
  loop.source = cryo::app::LoopInletSource::Manual;
  loop.phaseManual = cryo::LoopPhase::SinglePhase;
  loop.pressureManual = 2e5;
  loop.fluid = incomp("MEG", 0.3);
  loop.sink = cryo::SinkSpec{cryo::SinkKind::Setpoint, 263.15, {}, {}};
  app.plate.loop = loop;
  app.markDocumentSaved();
  app.view = cryo::app::AppView::Platelab;
  const std::string keyBefore = app.documentKey();
  const std::string bytesBefore = app.serializeDesign();
  const std::uint64_t plateRevision = app.plateInputRevision;
  const std::uint64_t cycleRevision = app.cycleInputRevision;
  const bool undoBefore = app.canUndo();

  cryostudio::SolverThread worker;
  cryostudio::ui::PlateLabUiState ui;
  // The window's per-frame poll (window_app.cpp pollCoolantPreview), frame by frame.
  for (int frame = 0; frame < 120000 && !ui.coolantPreview.shown.has_value(); ++frame) {
    if (auto done = worker.takeCoolantPreview()) {
      (void)cryostudio::ui::acceptCoolantPreview(ui.coolantPreview, done->ticket,
                                                 std::move(done->preview));
    }
    ui.coolantPreview.workerBusy = worker.busy();
    const std::optional<CoolantPreviewRequest> request = cryostudio::ui::coolantPreviewRequest(app);
    switch (cryostudio::ui::stepCoolantPreview(ui.coolantPreview, request)) {
      case cryostudio::ui::CoolantPreviewStep::SubmitToWorker:
        cryostudio::ui::coolantPreviewSubmitted(
            ui.coolantPreview,
            worker.submitCoolantPreview(request->fluid, request->pressure, request->anchorK));
        break;
      case cryostudio::ui::CoolantPreviewStep::ComputeHere:
        if (auto local = cryostudio::previewCoolantWithoutProps(request->fluid, request->pressure,
                                                                 request->anchorK)) {
          (void)cryostudio::ui::acceptLocalCoolantPreview(ui.coolantPreview, std::move(*local));
        }
        break;
      case cryostudio::ui::CoolantPreviewStep::None:
        break;
    }
    if (!ui.coolantPreview.shown.has_value()) {
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  }
  const cryostudio::ui::LoopCoolantPreviewView view = cryostudio::ui::presentLoopCoolantPreview(
      cryostudio::ui::coolantPreviewRequest(app), ui.coolantPreview);
  check(view.show && view.rows.size() >= 5 && !view.pendingNote.has_value(),
        "2F.5 not a run: the window's poll sequence shows the MEG preview");
  check(app.documentKey() == keyBefore && app.serializeDesign() == bytesBefore &&
            !app.documentDirty(),
        "2F.5 not a run: the preview never makes the document dirty");
  check(app.plateInputRevision == plateRevision && app.cycleInputRevision == cycleRevision,
        "2F.5 not a run: no revision advances");
  check(app.canUndo() == undoBefore && !app.canUndo(), "2F.5 not a run: no undo step");
  check(!app.engineCoordinator.active.has_value() && !app.plate.running && !app.plate.result,
        "2F.5 not a run: no engine claim and no run result");
}

}  // namespace

int main() {
  previewEqualsPrepTable();
  mailbox();
  notARun();
  if (failures == 0) std::printf("coolant_preview_test: all checks passed\n");
  return failures == 0 ? 0 : 1;
}
