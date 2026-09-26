// ============================================================================================
// plate_loop_stub.cpp — TEMPORARY WP-B LINK STUB, DELETED AT THE WP-A MERGE.
//
// The E13/P2 engine (cryo::coupled::runPlateLoop / runPlateLoopWith, libs/coupled/src/
// plate_loop.cpp) is authored in a parallel work package. In THIS worktree the entry point is
// DECLARED (cryo/coupled/plate_loop.hpp) but has no definition, so every target that links the
// app seam (the cryostudio exe, plate_e2e_cli, the solver-thread test binary) would fail at LINK
// time. These two plain definitions let the app lane build, run and be tested now; they return
// the ok=false / error="stub" shape so no gate can ever mistake them for a real solve.
//
// INTEGRATOR: delete THIS FILE at the WP-A merge. Nothing else needs editing — both CMake
// registrations are EXISTS-guarded on this exact file name.
// ============================================================================================
#include "cryo/coupled/plate_loop.hpp"

namespace cryo::coupled {

PlateLoopResult runPlateLoop(const PlateLoopSpec& spec, const PlateLoopTables& tables,
                             cryo::conduction::ConductionBackend* backend,
                             const PlateLoopProgressFn& onProgress,
                             const PlateLoopCancelFn& shouldCancel) {
  (void)spec;
  (void)tables;
  (void)backend;
  (void)onProgress;
  (void)shouldCancel;
  PlateLoopResult r;
  r.ok = false;
  r.error = "stub";
  return r;
}

PlateLoopResult runPlateLoopWith(const PlateLoopSpec& spec, const PlateLoopTables& tables,
                                 const PlateLoopStationEvaluator& evaluate,
                                 const PlateLoopProgressFn& onProgress,
                                 const PlateLoopCancelFn& shouldCancel) {
  (void)spec;
  (void)tables;
  (void)evaluate;
  (void)onProgress;
  (void)shouldCancel;
  PlateLoopResult r;
  r.ok = false;
  r.error = "stub";
  return r;
}

}  // namespace cryo::coupled
