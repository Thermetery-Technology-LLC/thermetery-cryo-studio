// ============================================================================================
// solver_thread.hpp — N3.3: run the CHT solve OFF the UI thread; N5.1: run the CYCLE solve
// off it too ("the worker owns props").
//
// A single dedicated worker thread services two INDEPENDENT coalescing mailboxes:
//
//   PLATE (N3.3): pulls the latest submitted PlateSimInput (newest job wins — rapid param
//   edits don't pile up N solves), runs simulatePlate, and publishes the result as
//   shared_ptr<const PlateSimResult>. Progress (pct + note) is published atomically.
//
//   CYCLE (N5.1): pulls the latest submitted SystemSpec (+ the refrigerants whose saturation
//   domes the caller wants for P-h diagrams), lazily creates the CoolProp props backend ONCE
//   (thread-confined to the worker — mirrors "the worker owns props"), runs solveSystem, then
//   fetches any not-yet-cached domes (per-dome failure is non-fatal, mirroring the web
//   runCycle), and publishes a CycleDone. A boot job publishes props->fluids() (N5.2 chrome).
//
// The two kinds have SEPARATE pending/done slots and coalesce independently: a plate and a
// cycle job may be pending at once. The single worker processes ONE job at a time; when both
// are pending it drains cycle first then plate (order does not matter — each is idempotent).
// The UI thread polls takeResult()/takeCycleResult()/takeFluids() once per frame; it NEVER
// touches Vulkan from the worker (the only cross-thread payloads are CPU-side results).
//
// The worker runs single-threaded (default backend), so results stay deterministic (no
// thread-count variance) and byte-match the synchronous solve. Mid-solve cancellation is not
// offered — coalescing keeps each queue bounded to one pending job. The plate members and code
// path are UNTOUCHED by N5.1 (the cycle path is added strictly beside them).
//
// COOLPROP: the cycle/boot paths need the props backend, guarded on CRYO_HAVE_COOLPROP. Built
// WITHOUT CoolProp, submitCycle still publishes an error-shaped SystemResult ("rebuild with
// CRYO_BUILD_COOLPROP=ON") and submitBoot fails the engine — the app compiles either way.
// cryo/props.hpp is a pure contract header (no CoolProp linkage) so the types are always
// available; only makeCoolPropBackend/solveSystem/saturationDome calls are guarded.
// ============================================================================================
#pragma once

#include <atomic>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "cryo/plate/simulate.hpp"
#include "cryo/props.hpp"  // PropsAPI, SaturationDome, FluidInfo (contract types — no CoolProp linkage)

namespace cryostudio {

#ifdef CRYO_HAVE_COOLPROP
// N7: worker-side channels prep — 1:1 port of engine.worker/channelsPrep.ts prepareChannelsRun.
// NEVER throws (all PropsAPI failures caught). When input.channels is present it builds the E1
// saturation table over [0.4·P, 1.6·P] via buildSatTable (default n = 128 knots, the DEFAULT_N
// channelsPrep.ts relies on) and, when channels.inletQuality is set, resolves inletEnthalpy =
// hF + x·hfg on a COPY of the input (the original is never mutated). A failed build returns
// table = nullopt (the caller solves E0) plus buildSatTable's own warnings; a thrown non-Props
// failure yields a critical CHANNEL_TABLE_MISSING warning ("prepareChannelsRun('{fluid}'):
// {message}"). Shared by the worker (submitPlateAuto) AND the headless --run-plate sync path.
struct ChannelsPrepResult {
  cryo::PlateSimInput input;             ///< the (possibly copied) input to hand simulatePlate.
  std::optional<cryo::SatTable> table;   ///< nullopt ⇒ E0 (absent channels or a failed build).
  std::vector<cryo::SimWarning> warnings;
};
ChannelsPrepResult prepareChannelsRun(cryo::PropsAPI& props, const cryo::PlateSimInput& input);
// E4/P2: worker-side flooded prep — 1:1 port of channelsPrep.ts prepareFloodedRun. Builds the
// pool saturation table over the same [0.4·P, 1.6·P]/128-knot policy when the input is a
// floodedPool with a resolved pool spec; otherwise verbatim pass-through (no table, no
// warnings). Shared by the worker (submitPlateAuto) AND the headless --run-plate sync path
// (Gate-P2 review fix — the sync path previously prepped channels only, leaving flooded
// designs unable to run --run-plate/--plate-async/--check-input-vs-lower).
ChannelsPrepResult prepareFloodedRun(cryo::PropsAPI& props, const cryo::PlateSimInput& input);
#endif  // CRYO_HAVE_COOLPROP

class SolverThread {
 public:
  SolverThread();
  ~SolverThread();
  SolverThread(const SolverThread&) = delete;
  SolverThread& operator=(const SolverThread&) = delete;

  // -- plate mailbox (N3.3) — UNCHANGED ------------------------------------------------------
  // Submit a plate job (UI thread). Coalescing: replaces any not-yet-started pending plate job.
  // `table` is the E1 saturation table (nullopt ⇒ E0). `label` is a status prefix echoed back.
  void submit(cryo::PlateSimInput input, std::optional<cryo::SatTable> table, std::string label);

  struct Done {
    std::shared_ptr<const cryo::PlateSimResult> result;
    std::string label;
  };
  // Poll (UI thread): the most recently finished plate solve since the last call, or nullopt.
  // Clears the ready flag so each finished solve is returned exactly once.
  std::optional<Done> takeResult();

  // -- plate-auto mailbox (N7) — added BESIDE the plate mailbox -------------------------------
  // Submit a plate job whose E1 saturation table is built ON THE WORKER ("the worker owns
  // props"): when input.channels is present the worker runs prepareChannelsRun via its
  // thread-confined props backend, then simulatePlate with the prep result (prep warnings
  // appended AFTER the solve's own — result.warnings.push(...prep.warnings)). Channels absent ⇒
  // a plain E0 solve (no props needed). COOLPROP-off + channels present ⇒ an error-shaped result
  // (rebuild-with-CoolProp message). Coalescing: replaces any not-yet-started auto job. The
  // legacy submit()/takeResult() mailbox above is UNTOUCHED (the --solve-async byte gate is the
  // tripwire). `label` is echoed back with the result.
  void submitPlateAuto(cryo::PlateSimInput input, std::string label);
  // Poll (UI thread): the most recently finished plate-auto solve since the last call. Reuses
  // the Done shape (result + label).
  std::optional<Done> takePlateAutoResult();

  // -- cycle mailbox (N5.1) — added BESIDE the plate mailbox ----------------------------------
  // Submit a cycle job (UI thread). Coalescing: replaces any not-yet-started pending cycle job.
  // `domesWanted` = refrigerants whose saturation dome the caller wants for P-h diagrams (the
  // worker fetches each not already cached this run; per-dome failure is skipped). `label` is a
  // status prefix echoed back with the result.
  void submitCycle(cryo::SystemSpec spec, std::vector<std::string> domesWanted, std::string label);

  struct CycleDone {
    std::shared_ptr<const cryo::SystemResult> result;
    std::map<std::string, cryo::SaturationDome> domes;
    std::string label;
  };
  // Poll (UI thread): the most recently finished cycle solve since the last call, or nullopt.
  std::optional<CycleDone> takeCycleResult();

  // -- boot / fluids (N5.1) -------------------------------------------------------------------
  // Request the curated fluid list (props->fluids()). Publishes it once via takeFluids(); the
  // N5.2 chrome consumes it. Lazily creates the same thread-confined backend as the cycle path.
  // Without CoolProp this publishes an empty list flagged not-ok (see takeFluids()).
  void submitBoot();

  struct BootDone {
    bool ok{false};                     ///< false ⇒ engine unavailable (no CoolProp / props threw)
    std::vector<cryo::FluidInfo> fluids;
    std::string error;                  ///< set when !ok
  };
  // Poll (UI thread): the fluid list published by a boot job since the last call, or nullopt.
  std::optional<BootDone> takeFluids();

  bool busy() const { return busy_.load(std::memory_order_relaxed); }
  // Last reported progress fraction in [0,1], or -1 when unknown/indeterminate.
  double progress() const { return progress_.load(std::memory_order_relaxed); }
  std::string note() const;  // last progress note (copied under lock)

 private:
  void run();
  // Lazily create the thread-confined props backend on the worker thread (mirrors buildE1Table
  // in main.cpp). Returns nullptr when built without CoolProp. Called ONLY from run().
  cryo::PropsAPI* props();

  std::thread worker_;
  mutable std::mutex m_;  // guards BOTH mailboxes + BOTH done slots + the boot flags
  std::condition_variable cv_;
  bool stop_{false};

  // plate mailbox (N3.3) — untouched
  bool hasJob_{false};
  cryo::PlateSimInput pendingInput_;
  std::optional<cryo::SatTable> pendingTable_;
  std::string pendingLabel_;
  bool hasResult_{false};
  std::shared_ptr<const cryo::PlateSimResult> doneResult_;
  std::string doneLabel_;

  // plate-auto mailbox (N7) — sat table built on the worker; added beside the plate mailbox
  bool hasAutoJob_{false};
  cryo::PlateSimInput pendingAutoInput_;
  std::string pendingAutoLabel_;
  bool hasAutoResult_{false};
  std::shared_ptr<const cryo::PlateSimResult> doneAutoResult_;
  std::string doneAutoLabel_;

  // cycle mailbox (N5.1)
  bool hasCycleJob_{false};
  cryo::SystemSpec pendingSpec_;
  std::vector<std::string> pendingDomes_;
  std::string pendingCycleLabel_;
  bool hasCycleResult_{false};
  std::shared_ptr<const cryo::SystemResult> doneCycleResult_;
  std::map<std::string, cryo::SaturationDome> doneCycleDomes_;
  std::string doneCycleLabel_;

  // boot / fluids (N5.1)
  bool hasBootJob_{false};
  bool hasFluids_{false};
  BootDone doneFluids_;

  // Dome cache — keyed by refrigerant; owned by the worker thread, so no lock needed inside
  // run(). Lets repeated cycle runs skip re-fetching a dome already built this session.
  std::map<std::string, cryo::SaturationDome> domeCache_;
  // Thread-confined props backend, created lazily on the worker thread (nullptr w/o CoolProp
  // or if creation threw). Worker-thread-only after construction — never touched from the UI.
  std::unique_ptr<cryo::PropsAPI> props_;
  bool propsTried_{false};  // guards a single creation attempt (a throw is not retried)

  std::atomic<bool> busy_{false};
  std::atomic<double> progress_{-1.0};
  mutable std::mutex noteM_;  // guards note_ (updated from the worker, read from UI)
  std::string note_;
};

}  // namespace cryostudio
