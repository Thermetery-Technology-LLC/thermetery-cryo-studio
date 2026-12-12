# Run window (real progress and Cancel): the judge's plan (workflow wf_e6abcc90-671)

## Scores

Scored 1 to 5 (5 is best) on correctness against the code / honesty of progress / cancel latency / determinism safety / size of change (5 = smallest) / testability.

D1, "one monitor on the backend": 5 / 3 / 4 / 5 / 5 / 5.
- Correctness: every claim I checked held at e2646b15.
  - cg_gpu.cpp has no try/catch.
  - CgContext::submitAndWait destroys its fence before it returns, so a throw after it leaks nothing.
  - GpuBackend::solve's `return false` path re-solves on the CPU and clears lastField_.
  - Each lane catches only bad_alloc around the solve call.
  - The engine's catch-alls are around props only, or rethrow through exception_ptr (coupled.cpp runStage1). adaptive_pool's `catch (const std::exception&)` cannot catch a type that is not a std::exception.
  - The transient's existing check right after the step has the same effect as catching around the step.
- Honesty: the bar refills once per solve on multi-solve runs, which goes against R2. I do not take that part.
- Other faults:
  - It calls resetBackendAfterOutOfMemory on cancel, which destroys the Vulkan backend. Calling releaseRetained() alone is enough.
  - It plans a docs/ edit (the S17 row), which the plan rules forbid.
- Taken: the defaulted ConductionBackend::setSolveMonitor hook (precedent: setHostHeadroom), the SolveCancelled type that does not derive from std::exception, the onProgress callback throwing on cancel (stage marks become cancel points with no engine edit), plateJobLive, the destructor cancelling everything, the solve fraction max(k/maxIt, log-residual on the running minimum), the house modal, reusing undoNotice, and the model/draw split with its tests and mutants.

D2, "one run monitor for every kind": 4 / 4 / 4 / 4 / 1 / 4.
- It has the most complete progress tree, and its equal-weight phase fractions are provably monotone.
- Against it:
  - It touches about 20 engine files.
  - It uses a hidden thread_local ambient pointer.
  - It needs lock-free atomic<double> (not checked on Windows).
  - The equal weight per phase is a structural choice, not a measurement, so it bends R2.
  - It edits the [F] header chrome_state.hpp.
- Taken: block 0 of a parallel pass runs inline on the calling thread (I checked thread_pool.hpp), so the calling thread can poll there. Also the checkpoints inside voxelize and classifyVoids, the sweep fraction from settled points, and "Hide" as an owner question.

D3, "the user's view first": 4 / 4 / 5 / 5 / 2 / 4.
- The best account of what the person sees: which prompts it must make way for, a short delay before opening, keyboard shortcuts blocked during a run, cancel inside a phase for huge grids, and catching the cancel around the transient seed and steps.
- Against it:
  - It puts a protected data member into the contract interface ConductionBackend.
  - It shows an elapsed-time clock in the window, which R2 forbids.
  - It holds the claim until the worker confirms the stop. That changes when AppState is told and adds a state the window can hang in.
  - A per-kind plan of segments is more machinery than round 1 needs.
- Taken: the 0.5 s opening delay, no Escape, blocking Ctrl+N/O/Z/Y, the run window stepping aside for the house prompts, the catch in runTransient around buildMarchContext, and polls every 4096 triangles, every column batch (block 0) and every k-layer / 65,536 pops. The poll in buildTopology is deferred.

My own choices beyond the three designs:
- The bar is drawn only when its fraction is measured and cannot go backwards: a single-solve Uniform run, transient step k of N, sweep point k of N. A multi-solve run shows counts and the live iteration line instead.
- Whether a run is single-solve is declared by libs/plate through a named progress-note constant, and a test pins it per path.
- The plate cancel stays as today: release the claim at the click, then wait for plateJobLive.

# Run window: real progress and real cancel (build plan)

Base: worktree /home/jiachengliu/cryo-wt/e19, branch agent/e19/cap-default-voxel-caps, HEAD e2646b15 at the time of reading. Another agent still had staged edits in apps/cryostudio/CMakeLists.txt and tests/solver_thread_test.cpp. Builders start from the commit that lands the no-cap review fixes, in a new branch agent/e19/run-window.

## Requirements

- **R1.** A modal pop-up appears while a run is in progress. It has a progress bar and a Cancel button.
- **R2.** Everything the window shows is measured. The bar never moves backwards, and it reaches the end only when the run is done. Where no fraction is known, the window says what is known and draws no bar.
- **R3.** Cancel stops the work within a bounded time:
  - one CG iteration on the CPU;
  - one GPU chunk;
  - inside voxelization and cavity classification (round 2).

  It frees what the run held, leaves the design and the previous result untouched, and says that the run was cancelled.
- **R4.**
  - Round 1: the window covers every run kind, and mid-solve cancel works on the plate-auto lane (steady Uniform CPU/GPU, closures, solve-for, sweep plate points).
  - Round 2: mid-solve cancel for coupled, loop and transient, plus cancel inside voxelize and classify.
  - Later: an Adaptive bar, Run cycle, and progress fractions inside a phase.
- **R5.** A run that is not cancelled gives today's bytes at every thread width. No golden, fixture, pin or .sha256 edit and no engine-version bump.
- **R6.** Solver knowledge stays out of UI files. Contract headers change only as named here. The grep guards stay green and unedited. A change under src/vk makes the GPU gates mandatory. Code builds clean under GCC 13 and GCC 16.1 with -Werror. Texts are short.
- **R7.** The CLI runs keep their behaviour and their output bytes.

## Design

### 1. One hook in the conduction contract

`ConductionBackend` gets a defaulted virtual `setSolveMonitor(SolveMonitor)`, a no-op by default, forwarded by `DefaultThreadsBackend` (solve.cpp). The existing precedent is `setHostHeadroom` / `releaseRetained`.

CpuBackend and GpuBackend store the monitor and call it on the thread that called `solve()`, never inside a parallel pass:
- **Set-up polls** (iteration 0, both residuals NaN):
  - CPU: after `asmCache_.assemble` and the early-out return (CpuBackend::solve).
  - GPU: after the same point in GpuBackend::solve, and after `ensureArena` succeeds in solveOnDevice.
- **The first report**, `{0, maxIt, rel0, rel0, tol}`. It comes right after the initial residual is pushed to residualHistory and before the `relRes <= tolerance` early exit:
  - cg_cpu.cpp solveAssembled, just after `sol.residualHistory.push_back(relRes)` following `const double rel0`;
  - GPU solveOnDevice, after the init readRr push_back.
- **One report per iteration (CPU) or per chunk boundary (GPU)**, `{it, maxIt, rel0, relRes, tol}`. It comes right after `sol.residualHistory.push_back(relRes)` and before the non-finite and convergence tests:
  - CPU: solveAssembled loop;
  - GPU: solveOnDevice chunk loop, after `it += k` and readRr.

The monitor only reads copies of scalars that already exist. It stops a solve by throwing `SolveCancelled`, an empty struct that does not derive from std::exception. The exception leaves `solve()` with:
- no CPU fallback (it never goes through `return false`);
- no `publishField`;
- `fallbackReason_` empty;
- `lastField_` unchanged.

The GPU's internal-failure CPU fallback passes the monitor into `solveAssembled`. No chunk size, recorded command buffer, shader, buffer or iteration bound changes.

### 2. One cancel signal, thrown only by the app's own callbacks (round 1)

In a lane with a token, the SolverThread worker:
- installs a monitor (RAII `MonitorScope`, declared inside the lane's existing `try`);
- turns its `onProgress` from "skip when cancelled" into "throw SolveCancelled when cancelled".

Both read the lane's existing predicate (`plateCancellationRequested(token)`). The result:
- every engine stage mark becomes a cancel point (2 voxelizing, 15 classifying, 22 wetted, 26 loads, 30 solve, outer-evaluation marks, 99 post-processing);
- every CPU iteration and every GPU chunk becomes a cancel point;
- the engine itself throws nothing in round 1.

Each lane catches `SolveCancelled` beside its `bad_alloc` catch, then:
1. calls `releaseAfterCancel()`, which is `backend_->releaseRetained()` plus the injected backend's. It frees the CPU workspace and topology cache, or the GPU arena, MG cache and topology cache. It does NOT destroy the backend object, so the Vulkan context survives;
2. builds a placeholder error result;
3. lets `finishPlateTokenLocked` drop it, as today.

In round 2 (P9) the engine also throws `SolveCancelled` from inside voxelize and classifyVoids when its existing `cancelled` predicate turns true. It throws on the calling thread after the parallel pass has joined.

I checked the catch sites in libs/plate/src, libs/coupled/src and libs/conduction/src. Only `bad_alloc`, `length_error`, local types (Abort, Refusal, BudgetSpent, CoupledCancelled) and `std::exception` are caught. The `catch (...)` blocks either wrap props calls (coupled.cpp warm-up, SeedPoolCache::resolve) or rethrow through `exception_ptr` after the join (coupled.cpp runStage1). So `SolveCancelled` reaches the worker untouched.

### 3. What the worker publishes

`ProgressSnapshot` (solver_thread.hpp) gains `std::optional<SolveProgress> solve`:
- `publishSolve(token, SolveProgress)` writes it under `progressM_`. If `progress_.token != token`, it first resets the snapshot to `{nullopt, "", token, nullopt}`.
- `publishProgress` keeps `solve` when the token is unchanged (as it keeps `phase`) and clears it for a new token.
- No breadcrumb is written per iteration.

The fraction lives in a new pure app module, `apps/cryostudio/run_progress.{hpp,cpp}` (not a UI file).

`SolveTracker::onReport`:
- A report whose residual is not finite is only a poll and publishes nothing.
- An iteration-0 report with a finite residual starts a new solve: `solveIndex++` and `r0 = best = residual`.
- Any other finite report sets `best = min(best, residual)`.
- The fraction is `solveFraction(it, maxIt, r0, best, tol)`:
  - 1 if r0 ≤ tol;
  - 0 if r0 is not finite or not positive;
  - else `clamp(max(it/maxIt, ln(r0/best)/ln(r0/tol)), 0, 1)`.

Properties:
- **Monotone within a solve.** `it` grows and `best` is a running minimum. The running minimum is needed because the recursive PCG residual is not monotone: about 25% of steps raised it on the engine reader's toy copy.
- **Reaches 1 only at the end.** It reaches 1 only on the report where the engine exits by convergence (best ≤ tol is exactly the test that follows the report) or at the iteration cap.

`singleSolve` is true only when both hold:
- this is solve 1 of the job;
- the last engine note at its first report equals `cryo::plate::kSingleSolveProgressNote` (`"solving conduction (CG)"`).

libs/plate declares that constant in simulate.hpp and uses it at the plain Uniform E0 branch of simulatePlateForward (the `progress(30, ...)` call before `sol = be->solve(problem)`). It documents that no other path reports that note before its first solve. A plate test pins this (P3). A second iteration-0 report clears `singleSolve`.

### 4. Stop acknowledgement

`bool SolverThread::plateJobLive(const EngineJobToken&) const` is true while the token is in `knownPlateTokens_` (under `m_`). A job leaves that list:
- in `finishPlateTokenLocked`, at the end of every plate-family lane block;
- in `admitPlateToken`, when it is dropped at capture;
- in `trackPlateTokenLocked`, when it is coalesced away.

By then the lane has already released its memory.

### 5. Destructor

Before setting `stop_`, `~SolverThread` does:
1. under `m_`, `cancelledPlateTokens_ = knownPlateTokens_`;
2. `requestPlateLoopCancel()` (stores `loopSubmitSeq_` into `loopCancelSeq_`);
3. `requestTransientCancel()`, as today.

The running job stops at its next poll, so the join waits for one cancel latency instead of the rest of the run. Its comment and the banner of solver_thread.hpp (line 32, "Mid-solve cancellation is not offered") and the `requestPlateCancel` doc (line ~284) are rewritten.

### 6. The window (one house modal)

**Where it lives.**
- `ui/run_window_model.{hpp,cpp}`: ImGui-free. It holds every text and the frame-to-frame tracker.
- `ui/run_window.{hpp,cpp}`: the ImGui adapter.
- It is drawn at the tail of buildUi (window_app.cpp), just before `drawRecoveryPrompt(st); drawSavePrompt(st);`.

**Popup handling.**
- ID `<title>###RunWindow`.
- `if (!IsPopupOpen(id)) OpenPopup(id)`.
- Centred with `ImGuiCond_Appearing`.
- `BeginPopupModal(id, nullptr, AlwaysAutoResize | NoSavedSettings)`.
- No title-bar X, no Escape binding.
- Bar and text width `420 * uiScale()`; text wraps at that width.

**Kinds.** The first match wins:

| Condition | Kind |
|---|---|
| `plate.running && plate.preparing` | Prepare |
| `plate.running` and the active token equals the loop token the shell records in startPlateLoopRun | Loop |
| `plate.running` | Plate (steady, Adaptive, solve-for, coupled) |
| `asyncController.sweep()` active | Sweep |
| `transientRun.running` | Transient |

A kind stays shown as "Cancelling…" while a cancelled job has not stopped:
- plate kinds and sweep plate points: `stopping` token with `solver.plateJobLive(token)` true;
- transient: `transientRun.running` still true after the click.

**When it is visible.**
- **Opening delay.** Visible once the run has been tracked for 0.5 s (ImGui::GetTime in the shell; this is not progress), or immediately while cancelling. Owner question 4.
- **Hidden** (not opened, so a document prompt owns popup level 0) while `st.session.busy()` or `recoveryPromptPending(st)`. `recoveryPromptPending` is a predicate extracted from drawRecoveryPrompt. When the prompt is gone, the window reopens on the next frame.

**Snapshot matching.** The shell reads `st.solver.progressSnapshot()` itself every frame, filtered by token:
- plate kinds: `app.engineCoordinator.active`, or `stopping`;
- sweep: `sweep->runningToken()`;
- transient: `transientJobToken(transientRun.submittedGeneration)`.

A snapshot that does not match shows "Starting" and no bar or detail.

**Bar** (drawn only when the model returns a fraction):

| Kind | Bar | Overlay |
|---|---|---|
| Plate, Loop, Prepare | Only when `solve && solve->singleSolve`. Shown value `min(fraction, 0.99)` | `floor(100*shown)%` |
| Transient | When the snapshot has pct (the existing 100*k/N, measured). Value `min(pct/100, 0.99)` | `NN%` |
| Sweep | settled / N, where settled = points Done, Failed or Cancelled | `k of N` |

The 0.99 cap means the bar is full only on the frame the completion is taken, which is also the frame the window closes.

**Lines and button.**
- **Stage line:** the snapshot note with its first letter upper-cased ("Voxelizing mesh", "Solving conduction (CG)", "Outer evaluation 3/12", "Station A (2/5)", "T = 0.25 s"). Empty gives "Starting". Sweep shows SweepRunner::progressText.
- **Detail line:** present only while the snapshot has `solve` with a finite residual. Format `Iteration %lld · residual %.1e · target %.0e`.
- **Button:** "Cancel plate" (Plate, Prepare), "Cancel loop", "Cancel march", or for a sweep the label of `sweepCancelText(...)` ("Cancel sweep", ruling 36 unchanged). After the click it shows "Cancelling…", disabled.

**Cancel dispatch.**
- **Plate kinds.** The new `cancelPlateRun(st)` holds today's onCancelPlate body. It calls `requestPlateCancel(token)` and then `app.cancelRunPlate(token)`, exactly as today: the claim is released at the click, and plate.result and lastCompletedResult stay. If `requestPlateCancel` returned true, it sets `stopping = token`; else the notice appears at once. The top bar's onCancelPlate calls the same function.
- **Transient.** `controller.cancel` (`requestTransientCancel`), plus setting the transient UI's `cancelRequested` latch.
- **Sweep.** It reads the running token, then `cancelSweepFromWindow`, which now returns whether `requestPlateCancel` accepted a plate point. If it did, it sets `stopping`. A cycle point closes the window at once and finishes in the background, as today.

**After a stop is confirmed.** The window closes, and `chrome.undoNotice` (the existing timed notice, no header change) shows "Run cancelled." or "Sweep cancelled." for 4 s.

**Other exits.** Done, failed, refused inside the engine and out of memory all close the window on the frame the running flag drops. The result shows as today.

**Shortcuts.** While a run is tracked, buildUi ignores Ctrl+N, Ctrl+O, Ctrl+Z and Ctrl+Y (owner question 7). Ctrl+S still works. Closing the window goes through the save prompt, the run window hides, and after approval `~SolverThread` cancels everything.

**Removed.**
- The `-ImGui::GetTime()` ProgressBar in drawPlateLabView. The failed-run button becomes `if (!plate.running && plate.result && !plate.result->ok && page != Results)`.
- The Loop card's bar and hint line in drawLoopPanel. The "Solving…" label stays.
- The percentage in drawStatusBar, which keeps "Solving plate  <note>" / "Preparing plate  <note>".

**Kept.**
- The top bar "Cancel plate" (pinned by window_view_transition_test and quoted by getting-started.md:14).
- The transient window's own CANCEL and its measured bar.
- The sweep window texts.

### 7. Threading

| Thread | What it does |
|---|---|
| UI | cancel calls (existing); `plateJobLive` (`m_`); `progressSnapshot` (`progressM_`), once per frame |
| Worker | monitor and onProgress run here; per call they lock `m_` (predicate) and `progressM_` (publish) once each, never nested |
| Pool workers | never see the monitor |
| Coupled stage-1 thread | runs cycle solves only (read: coupled.cpp runStage1 `turndownFloorOf(auxFeasibleAt)`), never a conduction solve or onProgress |

`MonitorScope` is destroyed during unwinding, before any catch runs, so a backend that a `bad_alloc` catch resets is never touched afterwards.

Order of operations: CpuBackend::setSolveMonitor takes `solveMutex_`. The monitor runs while `solveMutex_` is held and must never call setSolveMonitor.

### 8. Determinism

**A run that is not cancelled:**
- The monitor branch `if (monitor && *monitor)` (CPU) or `if (monitor_)` (GPU) reads values after the iteration's reductions have joined and calls a function that writes only `progress_`.
- The throwing onProgress throws only when the token is cancelled; otherwise it publishes exactly as today.
- No reduction, partition, chunk choice, iteration count or FP expression in solver code changes. The fraction is computed in app code.
- The transient try/catch (round 2) is inert on the non-throwing path.

**Where it is proved:**
- the existing `--plate-async` gates (plate_e2e_ui, plate_e2e_flooded, plate_e2e_cycle_power, gpu::plate_async_gpu), which byte-compare a worker run with the monitor installed (untokened, so it never throws) against a sync run with no monitor;
- the new conduction tests at widths 1/8/16;
- the new GPU test;
- the existing solver_thread width memcmp;
- plate_repeat_large, the goldens, the .sha256 pins and transient_cli byte-replay, none of them edited.

## Decisions (each with its reason)

- **D-1. Carry the hook on the backend (setSolveMonitor), not a thread_local (D2) and not a protected data member in the interface (D3).**
  - It reaches every Uniform solve nested in a job (probes, closures, stations, transient steps) with no engine signature change.
  - The precedent is setHostHeadroom.
  - The interface keeps no data.
- **D-2. The cancel is an exception the app's own callbacks throw.** Unwinding frees every local of the job with no engine edit at each loop. The engine already has the same pattern in CoupledCancelled. A type that is not a std::exception cannot be absorbed by `catch (const std::exception&)`.
- **D-3. On cancel, call releaseRetained(); do not reset the backend.** It frees the memory of the cancelled grid, R3 "frees what the run held". It keeps the GPU device and context, so there is no "[solver] plate conduction engine" stderr line again and no rebuild cost. It also removes any reliance on the arena or workspace being consistent after a solve that was left mid-loop. It is not done after a transient cancel, whose partial result keeps its scrub context.
- **D-4. The bar is drawn only from measured fractions that cannot go backwards.** The lead's R2 rules out D1's bar that refills once per solve. D2's equal weight per phase is a weighting nobody measured. Multi-solve runs show the engine's count note and the live iteration line instead (owner question 2).
- **D-5. Whether a run is single-solve is declared by libs/plate (kSingleSolveProgressNote) and pinned by a test.** The worker must not mirror the engine's dispatch: TEC tracks come from preparePlate, so an input-only predicate would copy solver knowledge.
- **D-6. Keep today's AppState cancel (release the claim at the click) and track the stop with plateJobLive.** app_state.hpp and its tests stay unchanged, and the top-bar test pins stay. A cancel that arrives after the run finished discards the result, exactly as today.
- **D-7. No clock in the window except the opening delay.** R2. No elapsed time (owner question 3).
- **D-8. Escape does not cancel, and there is no confirmation dialog.** A stray key must not end a 90-minute run, and Cancel is a single deliberate click.
- **D-9. The legacy submit() lane (the --solve-async tripwire), cycle, scrub, boot and preview are unchanged.** They get no monitor.
- **D-10. Install the monitor also on untokened jobs (CLI --plate-async).** It never throws there (the predicate is false for a null token), and it makes the existing async-versus-sync byte gates prove that the monitored path is byte-identical.
- **D-11. Reuse ChromeState::undoNotice for the cancel notice.** No change to the [F] header chrome_state.hpp.

## Contract headers (code)

### native/libs/conduction/include/cryo/conduction.hpp (named contract header)

Add `#include <functional>` and `#include <limits>`.

```cpp
/// Measured state of a running Uniform PCG solve, reported by the backend to its monitor:
/// set-up polls (iteration 0, both residuals NaN) after assembly (CPU, GPU) and after the
/// device arena is ready (GPU); then iteration 0 with residual == initialResidual; then one
/// report per CPU iteration or per GPU chunk boundary (iteration chunk-quantized), each right
/// after the residual is appended to residualHistory and before the convergence test.
/// residual/initialResidual are the recursive relative residual the convergence test reads.
struct SolveIteration {
  std::int64_t iteration{0};
  std::int64_t maxIterations{0};
  double initialResidual{std::numeric_limits<double>::quiet_NaN()};
  double residual{std::numeric_limits<double>::quiet_NaN()};
  double tolerance{0.0};
};
/// Report-and-poll hook. Called on the thread that called solve(), never inside a parallel
/// pass; it must not alter solver state. It may stop the solve by throwing SolveCancelled,
/// which solve() propagates with no CPU fallback, no published field and fallbackReason()
/// empty. Absent => never called and nothing changes.
using SolveMonitor = std::function<void(const SolveIteration&)>;
/// Thrown to stop a run (by a SolveMonitor or a progress callback; from round 2 also by an
/// engine pass whose cancel predicate is true). Deliberately NOT a std::exception.
struct SolveCancelled {};
```

In `class ConductionBackend`:

```cpp
  /// Install (empty function: clear) the monitor every later solve() on this instance reports
  /// to. Set only between solves, by the thread that runs them. Default: ignored.
  virtual void setSolveMonitor(SolveMonitor /*monitor*/) {}
```

### native/libs/plate/include/cryo/plate/simulate.hpp (public plate header, not one of the three named)

```cpp
/// simulatePlate reports this note immediately before the ONLY conduction solve of a plain
/// Uniform forward run; no other path reports it before its first conduction solve.
inline constexpr const char* kSingleSolveProgressNote = "solving conduction (CG)";
```

Plus a doc line on simulatePlate: a SolveCancelled thrown by onProgress or by the backend's monitor propagates out of simulatePlate. Round 2 adds: "and, when `cancelled` turns true during preparation of a Uniform run, simulatePlate throws SolveCancelled."

### Round 2, P9: public signature with a default argument (not a named contract header)

```cpp
VoxelizeOutcome voxelize(const cryo::TriangleMesh& mesh, double voxelSize,
                         std::optional<int64_t> maxTotalCells, std::optional<int64_t> maxSolidCells,
                         const std::function<bool()>& cancelled = {});
```

Internal headers: `classifyVoids(const GridView&, const std::function<bool()>& cancelled = {})` in conduction src/faces.hpp, and `classifyVoidsSealed(..., cancelled = {})`.

### native/apps/cryostudio/run_progress.hpp (new, pure, namespace cryostudio)

```cpp
struct SolveProgress {
  std::int64_t solveIndex{0};   // 1-based count of conduction solves this job started PCG on
  std::int64_t iteration{0};
  double residual{std::numeric_limits<double>::quiet_NaN()};
  double tolerance{0.0};
  double fraction{0.0};         // monotone within solveIndex; 1 only on that solve's last report
  bool singleSolve{false};      // solve 1 started right after kSingleSolveProgressNote
};
double solveFraction(std::int64_t iteration, std::int64_t maxIterations, double initialResidual,
                     double bestResidual, double tolerance) noexcept;
class SolveTracker {
 public:
  std::optional<SolveProgress> onReport(const cryo::conduction::SolveIteration& report,
                                        bool startsAsSingleSolve);
 private:
  std::int64_t solveIndex_{0}; double r0_{0}, best_{0}; bool single_{false};
};
```

### native/apps/cryostudio/solver_thread.hpp (app header, not one of the three named)

```cpp
// ProgressSnapshot gains:
  std::optional<SolveProgress> solve{};
/// True while `token` is queued or running on the worker. A cancelled job turns false exactly
/// when the worker has dropped it (after it released what it held).
bool plateJobLive(const cryo::app::EngineJobToken& token) const;
// private: void publishSolve(std::optional<cryo::app::EngineJobToken> token, const SolveProgress& s);
//          void releaseAfterCancel();
```

The banner at line 32, the requestPlateCancel doc at ~284 and the ~SolverThread comment are rewritten (P4).

### native/apps/cryostudio/ui/run_window_model.hpp (new, ImGui-free)

```cpp
enum class RunWindowKind : std::uint8_t { None, Plate, Prepare, Loop, Transient, Sweep };
struct RunWindowFacts {
  RunWindowKind kind{RunWindowKind::None};
  bool cancelling{false};
  std::string note;                       // matching snapshot note
  std::optional<double> pct;              // transient step pct 0..100 from the matching snapshot
  std::optional<SolveProgress> solve;     // matching snapshot
  std::size_t settled{0}, total{0};       // sweep
  std::string sweepHeadline, sweepCancelLabel;
};
struct RunWindowView {
  std::string title, stage, overlay, detail, cancelLabel;
  std::optional<float> fraction;
  bool cancelEnabled{true};
};
RunWindowView runWindowView(const RunWindowFacts& facts);
std::string runCancelledNotice(RunWindowKind kind);   // "Run cancelled." / "Sweep cancelled."
struct RunTrackInput { RunWindowKind live{RunWindowKind::None}; bool stoppingLive{false}; double now{0.0}; };
struct RunTrackOutput { RunWindowKind kind{RunWindowKind::None}; bool visible{false}; bool cancelling{false};
                        std::optional<std::string> notice; };
class RunWindowTracker {   // opening delay, cancelling latch, stop confirmation, notice
 public:
  RunTrackOutput step(const RunTrackInput& in);
  void cancelDispatched(RunWindowKind kind, bool waitForStop);
};
```

### native/apps/cryostudio/ui/run_window.hpp (new ImGui adapter)

```cpp
/// Draws the modal; returns true on the frame Cancel was clicked. hidden: do not open
/// (a document prompt owns popup level 0).
bool drawRunWindow(const RunWindowView& view, bool hidden);
```

### Not changed

- types.hpp
- app_state.hpp
- engine_coordinator.hpp
- plate_backend_contract.hpp
- chrome_state.hpp
- transient.hpp, plate_loop.hpp and coupled.hpp: no signature change; doc lines only in round 2

plate_panels.hpp ([F]) changes as a COMMENT ONLY. Deviation (2) becomes: "(2) no indeterminate progress animation: runs show measured progress in the run window". See "Rule conflicts".

## Steps

Round 1 is P0 to P6 plus G1. Round 2 is P7 to P9 plus G2. Each step leaves the whole battery green.

### P0: contract plumbing, no behaviour change (Sonnet)

**Files:**
- conduction.hpp
- conduction/src/solve.cpp (DefaultThreadsBackend: `void setSolveMonitor(SolveMonitor m) override { backend_->setSolveMonitor(std::move(m)); }`)
- new conduction/tests/conduction_monitor_test.cpp (first cases)
- conduction/CMakeLists.txt (register cpu::conduction_monitor, labels cpu;determinism)

**Change.** The types and the virtual of Design §1. Nothing calls the monitor yet.

**Tests:**
- (a) A fake inner backend that records setSolveMonitor calls, wrapped with wrapWithDefaultThreads: the wrapper forwards both a set and a clear.
- (b) A backend that does not override setSolveMonitor still compiles and solves.
- (c) `SolveCancelled` is not caught by `catch (const std::exception&)`: throw it inside such a try within an outer `catch (SolveCancelled)`.

**Mutants:**
- Wrapper missing the override → (a).
- SolveCancelled derived from std::exception → (c).

**Gate.** gates.sh green, and cpu::conduction_grep_guard green: no `time(` or `rand(` substring anywhere in new conduction text, comments included.

### P1: CPU PCG reports and cancel (Opus)

**Files:**
- conduction/src/cg_cpu.hpp (every solveAssembled overload gains a trailing `const SolveMonitor* monitor = nullptr`)
- conduction/src/cg_cpu.cpp: solveAssembled(pool, workspace): the first report after the rel0 push_back and before the line-349 early exit; the per-iteration report after the line-389 push_back and before the line-390 test. The `(void)rel0` line may go. The other overloads forward the pointer.
- conduction/src/solve.cpp: CpuBackend gains `SolveMonitor monitor_`. Its setter takes `solveMutex_`. A set-up poll goes after the earlyOut return. It passes `monitor_ ? &monitor_ : nullptr`.
- conduction_monitor_test.cpp

**Tests (cpu::conduction_monitor):**
- (d) Byte neutrality. A scalar-G problem and a per-face (cellK) problem at widths 1, 8 and 16, with a recording monitor and with none: memcmp on T and residualHistory, equal iterations.
- (e) Report sequence. One NaN set-up report, then iterations 0..N with N == sol.iterations. `reports[k].residual` equals `residualHistory[k]` bitwise, and `initialResidual` equals `residualHistory[0]` on every report.
- (f) Cancel. A monitor throwing on report j for j in {1, 5, last}: solve() throws SolveCancelled, and no report follows the throw.
- (g) Reuse. After (f), a solve on the same backend without a monitor is byte-identical to a fresh backend's. After releaseRetained(), retainedHostBytes() == 0, and the next solve is still byte-identical.
- (h) A throw at the set-up poll throws before iteration 1.
- (i) Clearing with `{}` stops the reports.
- (j) Every report comes from the calling thread (std::this_thread::get_id).

**Mutants:**
- Report before the push_back, carrying the previous relRes → (e).
- Report only on the 50-iteration tripwire cadence → (e) count.
- Report after the convergence test → (e) gives N reports instead of N+1.
- Catch SolveCancelled inside and return `finish(false, …)` → (f).
- The monitor fed a float-rounded relRes that flows back into the loop → (d).
- Report from inside a parallelFor body → (j).

### P2: GPU chunk reports and cancel (Opus; GPU gates mandatory)

**Files:**
- conduction/src/vk/cg_gpu.hpp: `void setSolveMonitor(SolveMonitor m) override { monitor_ = std::move(m); }` and `SolveMonitor monitor_;`
- conduction/src/vk/cg_gpu.cpp:
  - GpuBackend::solve: a set-up poll after the earlyOut return; the fallback `solveAssembled(A, problem, threadCount, monitor_ ? &monitor_ : nullptr)`.
  - solveOnDevice: a set-up poll after the ensureArena success at line ~712; `const double rel0 = relRes;` with the first report after the init push_back and before the init convergence check; the chunk report after `sol.residualHistory.push_back(relRes)` and before the `isfinite` test.
- new conduction/tests/gpu_cg_monitor_test.cpp (label gpu, SKIP_RETURN_CODE 125)
- conduction/CMakeLists.txt

**Change.** Never `return false` on cancel. No change to the chunk schedule, recording, shaders or buffers.

**Tests (gpu::cg_monitor):**
- (a) The same problem with and without a recording monitor on fresh backends: T bytes, iterations and lastStats().chunkIters identical.
- (b) Report iterations are 0 followed by the prefix sums of chunkIters {10, 20, 30, 40, 50, 100, …}. Residuals equal residualHistory bitwise.
- (c) Solve once, then solve again with a monitor that throws at chunk report 3: SolveCancelled propagates, fallbackReason() is empty, lastField() is pointer-equal to the first solve's field, and lastStats().chunks == 3.
- (d) After (c), and after (c) followed by releaseRetained(), a monitor-free solve is byte-identical to a fresh backend's.
- (e) A throw at the post-ensureArena set-up poll propagates with fallbackReason() empty.
- (f) With setHostHeadroom(0), forcing the CPU fallback (per the conduction.hpp setHostHeadroom doc), reports still arrive.

Existing gpu::cg_determinism, cg_chunk, cg_mg, plate_couple_parity, plate_couple_cheb_parity and shader::fp_contract stay green, unedited.

**Mutants:**
- Cancel as `reason = "cancelled"; return false;` → (c), with fallbackReason non-empty and lastField null.
- Report before `it += k` → (b).
- Report before readRr → (b).
- Monitor not passed to the fallback → (f).
- publishField before the rethrow → (c).

**Gate.**
- ctest -L gpu on the GB10.
- On Windows, scripts/native/run-gpu-gates.ps1 -BuildDir build\dev-w64devkit-full. The default BuildDir is not -full.

### P3: pure fraction and the single-solve declaration (Sonnet)

**Files:**
- new apps/cryostudio/run_progress.{hpp,cpp} (Design §3)
- new apps/cryostudio/tests/run_progress_test.cpp (cryostudio::run_progress, labels cpu;app)
- apps/cryostudio/CMakeLists.txt
- plate/include/cryo/plate/simulate.hpp: kSingleSolveProgressNote and doc line
- plate/src/simulate.cpp: simulatePlateForward plain branch `progress(30, kSingleSolveProgressNote)`. Same characters, so result bytes do not change; notes are not in results.
- new plate/tests/single_solve_note_test.cpp (plate::single_solve_note)
- plate/CMakeLists.txt

**Tests:**
- run_progress:
  - (a) Formula pins: r0=1, tol=1e-6, best=1e-3, it=10, maxIt=5000 gives 0.5; r0 ≤ tol gives 1; non-finite r0 gives 0; it == maxIt gives 1.
  - (b) Feed the tracker the reports of a real CPU solve (cryo::conduction on a small problem, using its residualHistory). The fraction is non-decreasing and < 1 on every report except the last of a converged solve, where it is exactly 1.
  - (c) NaN reports return nullopt.
  - (d) A second iteration-0 report gives solveIndex 2 and clears singleSolve.
- single_solve_note. A counting backend (it delegates to a CPU backend, counts solve() calls and records the last onProgress note at each solve() entry) on the E0 sample, a bath naturalConvection, a flooded pool (CoolProp-gated), a TEC E0 and a solve-for (affine and bisection) fixture:
  - On E0, the note at the first solve's entry equals the constant, and there is exactly one solve.
  - On every other fixture, the note at the first solve's entry is NOT the constant.

**Mutants:**
- The tracker uses the current residual instead of the running minimum → (b).
- `(it+1)/maxIt` → (b) reaches 1 early.
- A closure that reports the constant before its bootstrap → single_solve_note.
- singleSolve not cleared on a second solve → (d).

### P4: worker, plate-auto lane (Opus)

**Files:**
- apps/cryostudio/solver_thread.{hpp,cpp}
- tests/solver_thread_test.cpp

**Change (only the plate-auto lane, both its branches; the legacy, cycle, coupled, loop, transient, scrub, boot and preview lanes untouched):**
1. A local `MonitorScope {be->setSolveMonitor(m)} / dtor setSolveMonitor({})`, declared inside the existing `try`, after `auto* be = conductionBackend(engines.autoPlate);`. The backend pointer is hoisted out of the call but stays inside the `try`, after preparePlateRun, so the order of stderr lines is unchanged.
2. Lane locals `SolveTracker tracker; std::string lastNote;`.
3. `onProgress`: `if (plateCancellationRequested(autoToken)) throw SolveCancelled{}; lastNote = msg; publishProgress(pct, msg, autoToken);`
4. Monitor: `if (plateCancellationRequested(autoToken)) throw SolveCancelled{}; if (auto sp = tracker.onReport(r, lastNote == cryo::plate::kSingleSolveProgressNote)) publishSolve(autoToken, *sp);`
5. `catch (const cryo::conduction::SolveCancelled&) { releaseAfterCancel(); res = errorPlateResult("cancelled"); }`, placed before the bad_alloc catch.
6. `releaseAfterCancel()`: `if (backend_) backend_->releaseRetained(); if (auto* inj = injectedBackend_.load()) inj->releaseRetained();`
7. publishSolve, plateJobLive, and keeping `solve` in publishProgress.
8. The destructor of Design §5.
9. Comment rewrites.

**Tests (clock-free gates; time used only as generous wait_for bounds, the house idiom):**
- (a) checkPlateMidSolveCancel. A MonitorGateBackend wraps a real CPU backend, forwards setSolveMonitor through a gate that blocks at report 5 of solve 1, counts monitor calls, and counts releaseRetained. Submit an E0 design with > 20 iterations and cancel it. After the release, exactly one more monitor call is made (the one that throws). Then:
  - no Done is ever taken (poll until `!busy()`);
  - `plateJobLive` is false;
  - releaseRetained was called once;
  - a fresh token publishes ok with T bytes equal to a direct simulatePlate.
- (b) checkCancelBetweenStages. A bath naturalConvection design (props-free, several solves) gated in solve() after inner solve 1 returns. Cancel, release: solve() is entered 0 more times (the onProgress throw at the outer-evaluation mark).
- (c) checkAutoMatchesSync. Worker results (monitor installed, tokened, not cancelled) are byte-identical (T memcmp, iterations, residual) to a direct simulatePlate at widths 1 and 4.
- (d) checkDestructorStopsSolve. Gate at report 3; destroy the SolverThread on a helper thread; release. The destructor returns (wait_for 60 s) after exactly one more monitor call.
- (e) checkSolveSnapshot. While gated, progressSnapshot().solve has solveIndex 1, iteration 4 (the gate is at the 5th report: set-up poll excluded, iteration 0..), singleSolve true, and token == autoToken. On the bath design singleSolve is false.
- (f) An untokened submitPlateAuto completes and publishes while an unrelated token is cancelled.
- (g) Existing checkPlatePublicationCancellation, the transient mailbox pins, checkOutOfMemoryRecovery and the width memcmp stay green, unedited.

**Mutants:**
- onProgress keeps the skip-only form → (b).
- No releaseAfterCancel → (a).
- Scope declared outside the try → (a) or the OOM test sees a monitor call on a reset backend (crash under -fsanitize=address in a local build).
- The destructor does not cancel tokens → (d) times out.
- plateJobLive reads cancelledPlateTokens_ → (a).
- publishSolve sets the breadcrumb → not caught by ctest (Windows only); review item.

### P5: run window model and adapter (Sonnet)

**Files:**
- new ui/run_window_model.{hpp,cpp}
- new ui/run_window.{hpp,cpp}
- new tests/run_window_model_test.cpp (cryostudio::run_window_model)
- new tests/run_window_test.cpp (cryostudio::run_window, headless ImGui as in window_view_transition_test: links imgui, DisplaySize 1280x800, RendererHasTextures)
- CMakeLists.txt

**Change.** Every text in "Texts" is produced by the model. The tracker rules:
- visible after 0.5 s of the same live kind, or at once when cancelling;
- the cancelling latch is set by cancelDispatched;
- when waitForStop is set, the latch holds until `stoppingLive` turns false, then emits the notice;
- a transient cancel holds until live is no longer Transient, then emits the notice;
- live None with nothing stopping gives an invisible window and no notice.

**Tests:**
- model:
  - every title, stage, overlay, detail and label verbatim for the 5 kinds;
  - Plate without solve, or with `singleSolve == false`, gives no fraction;
  - Plate singleSolve at 0.634 gives 0.634 and "63%"; at 1.0 gives 0.99 and "99%";
  - Transient pct 25 gives 0.25 and "25%";
  - Sweep 2 of 5 gives 0.4 and "2 of 5";
  - an empty note gives "Starting";
  - cancelling gives "Cancelling…", disabled;
  - the detail line format.
- tracker:
  - not visible at 0.4 s and visible at 0.5 s;
  - a cancel with waitForStop stays cancelling while stoppingLive, then one notice "Run cancelled.";
  - Sweep gives "Sweep cancelled.";
  - no notice on a normal end.
- adapter:
  - the popup is opened at OpenPopupStack level 0 with the ###RunWindow id;
  - a click on "Cancel plate" returns true exactly once;
  - a disabled button returns false;
  - with another modal ("Save changes?") open and hidden=true, that modal stays open across 10 frames and ours is absent;
  - Escape returns false;
  - at 380 px and FontScaleMain 1.5 the button lies inside the display.

**Mutants:**
- Fraction 0 instead of nullopt for multi-solve → model.
- No 0.99 cap → model.
- "Cancel" label → model.
- The adapter ignores `hidden` → adapter (prompt displaced).
- Escape cancels → adapter.
- The tracker shows at once → tracker.

### P6: shell wiring and placebo removal (Opus)

**Files:**
- window_app.cpp:
  - ShellState gains `RunWindowTracker runWindow; std::optional<EngineJobToken> stopping, loopToken;`;
  - `cancelPlateRun(st)` factored from makeChromeActions onCancelPlate;
  - cancelSweepFromWindow returns the accepted token;
  - startPlateLoopRun records loopToken;
  - `recoveryPromptPending`;
  - the buildUi tail draws the run window before drawRecoveryPrompt;
  - the buildUi shortcut gating;
  - drawPlateLabView bar removed.
- ui/platelab/loop_panel.cpp (drawLoopPanel bar and hint removed)
- ui/status_bar.cpp (drawStatusBar drops the pct term)
- ui/platelab/plate_panels.hpp (comment only)

**Tests:**
- Existing, unedited and green:
  - cryostudio::window_view_transition (top bar: Cancel plate dispatch, sweep token not cancellable from Plate Lab, Builder cannot cancel);
  - cryostudio::help_docs (the literals "Run plate" and "Cancel plate"; no doc edit);
  - sweep_panel_model cancelWording;
  - controls_panel_wiring, loop_panel_model, window_async_controller;
  - gpu::window_lifecycle (stdout markers unchanged);
  - cryostudio::determinism_guard over ui/platelab.
- New run_window_model cases for the shell's pure helper `liveRunKind(plateRunning, preparing, activeIsLoop, sweepActive, transientRunning)`:
  - preparing wins over loop;
  - loop wins over plate;
  - plate wins over sweep;
  - sweep wins over transient.

**Mutants:**
- Kind order swapped → model.
- stopping checked with solver.busy() → not caught by ctest; G1 manual check and review.
- Run window drawn while session.busy() → the P5 adapter test pins the adapter, and the shell passes `hidden` (review).

### G1: round-1 gates and evidence (Sonnet)

**Gates of record:**
- gates.sh (ctest -j 6);
- ctest -L gpu on the GB10;
- the check-mingw-cross build;
- the Windows battery (GCC 16.1, dev-w64devkit-full, -Werror) and run-gpu-gates.ps1 -BuildDir;
- `git diff --stat <base>..HEAD -- native/tests/fixtures native/apps/cryostudio/goldens '*.sha256' validation docs src .github` is empty;
- types.hpp, app_state.hpp and every grep-guard script are absent from the diff.

**Evidence** (scratch harness under /home/jiachengliu/e19-scratch/runwin/<name>/, wall time in the harness only):
- s12 designs c20/c40 (CPU) and g20/g40 (GB10);
- per-phase durations (voxelize, classify, wetted, loads, assembly-to-set-up-poll, ensureArena), from a timestamping onProgress and monitor;
- GpuSolveStats::chunkMs;
- click-to-stop through SolverThread at 10%, 50% and 90% of the run, CPU and GPU;
- closing the app during a 40M run.

On Windows: one interactive check of start, Cancel and close during a run. The phase durations decide owner question 8.

### P7: coupled and loop lanes (round 2; Opus)

**Files:**
- solver_thread.cpp (coupled lane and loop lane, same pattern as P4: MonitorScope, throwing onProgress, catch SolveCancelled → releaseAfterCancel and a placeholder that is dropped)
- solver_thread_test.cpp
- run_window_model (Loop detail line now populated)

**Predicates.**
- Coupled: `plateCancellationRequested(coupledToken)`.
- Loop: the existing `loopCancelSeq_ >= loopSeq || plateCancellationRequested(loopToken)`.
- runPlateLoop, runSecondaryLoop and runCoupledPlate let SolveCancelled through (no catch-all in coupled/src except those listed in Design §2).

**Tests:**
- (a) A coupled job (CoolProp-labelled) gated mid-solve, then cancelled: no Done, plateJobLive false.
- (b) A Uniform loop station gated mid-solve, then cancelled through requestPlateCancel(loopToken): no Done, plateJobLive false, releaseRetained called.
- (c) A worker loop result (not cancelled) equals a direct runPlateLoop canonical dump.
- (d) The EXPECT_ITER and plateSolves == 40 e2e pins stay green.

**Mutants:**
- Loop monitor using only plateCancellationRequested (the sequence dropped) → a sequence-cancel case.
- Coupled catch converting to E16_CANCELLED and publishing → (a).

### P8: transient in-step cancel (round 2; Opus)

**Files:**
- plate/src/transient.cpp:
  - runTransient: `try { ctx = buildMarchContext(...); } catch (const SolveCancelled&) { R.ok = true; R.cancelled = true; return R; }`, the same shape as the existing refused+cancelled path; restructure ctx construction as needed;
  - `try { o = solver.step(...); } catch (const SolveCancelled&) { R.cancelled = true; break; }`, the same as today's post-step cancel at lines ~773-776;
  - remarchFieldAtStep: catch SolveCancelled and return {}.
- solver_thread.cpp transient lane: MonitorScope with predicate `transientCancelSeq_ >= transientSeq`; publishSolve under transientToken; no release on cancel.
- transient.hpp (doc line)
- transient_test.cpp
- solver_thread_test.cpp

**Tests:**
- (a) testMidStepCancel. A CPU backend whose monitor throws on the 3rd report of the 4th solve (seed = solve 1, so step 3): ok, cancelled, timeS.size() == 3, and the canonical partial equals the result of perStep returning `stepIndex < 2` with no monitor.
- (b) A throw during the seed gives ok, cancelled and an empty series, equal to the existing setup-cancel shape.
- (c) testByteReplay and testPoolByteReplay unchanged.
- (d) Worker: gate on step 2's monitor, requestTransientCancel, release → Done cancelled with 1 completed step. The A/B/C sequence pins stay green.
- (e) transient_cli `byte-replay(threads 1 vs 4)=MATCH` and the native-transient goldens unchanged.

**Mutants:**
- Catch around the whole loop → (a).
- `catch (...)` → the checkOutOfMemoryRecovery transient case becomes cancelled.
- R.cancelled left false → (a).
- No catch around the seed → (b) escapes.

### P9: cancel inside voxelize and cavity classification (round 2; Opus)

Depends on P7 and P8 (coupled probes and transient preparation now throw).

**Files:**
- plate/include/cryo/plate/voxelize.hpp and plate/src/voxelize.cpp (rasterizeMeshInto): the serial bucket loop polls every 4096 triangles. In the column pass only the calling thread (block 0, which ThreadPool::parallelFor runs inline: thread_pool.hpp:119) polls every 1024 columns and sets a local std::atomic<bool>; every block reads it and breaks. After `columns.run` the calling thread throws SolveCancelled. Per-block sums and their ascending combine are unchanged.
- conduction/src/faces.{hpp,cpp} classifyVoids: a poll per k-layer of the seed loop and every 65,536 DFS pops.
- plate/src/channels/label.{hpp,cpp} classifyVoidsSealed: the same.
- plate/src/simulate_prep.hpp preparePlate: takes `cancelled`, passes it on, and polls between its phases.
- simulate.cpp: passes simulatePlateForward's `cancelled`.
- transient.cpp buildMarchContext: passes its `cancelled`.
- tests: voxelize_test, conduction_monitor_test, a plate test.

**Before starting.** grep every libs and apps test that passes a cancel predicate to a Uniform simulatePlate or runTransient preparation, and confirm none expects completion with a true predicate. Files to inspect: heat_region_test.cpp, cold_plate_state_test.cpp, adaptive_pool_test.cpp, transient_test.cpp.

**Tests:**
- (a) Voxelize mask and counts identical with a counting predicate that is never true, at CRYO_HOST_THREADS 1 vs 4 (the child-process pattern).
- (b) Poll count ≥ ceil(triangles/4096) + nz.
- (c) A true predicate on poll j throws SolveCancelled.
- (d) classifyVoids output identical with and without a predicate; a cancel during the DFS throws.
- (e) simulatePlate with a predicate never true: canonical dumps identical on E0, bath, flooded, channels and solve-for.
- (f) A scrub (remarchFieldAtStep) with stop_ true returns {} and does not terminate.
- (g) app_state and region-editor voxelize callers unchanged (default argument).

**Mutants:**
- Throw inside the column body (std::terminate) → (c) crashes.
- A worker thread calls the predicate → a thread-id assertion in (b).
- The DFS poll removed → (b).
- No catch in remarchFieldAtStep → (f).

### G2: round-2 gates and evidence

As G1, plus:
- the per-phase click-to-stop at 40M and about 200M;
- run-gpu-gates.ps1 again only if src/vk changed in round 2 (it should not).

## Behaviour table

End of round 1 (round 2 changes in brackets).

| Run kind | What the window shows | Where the fraction comes from | Cancel latency (click to stop) | What remains after cancel |
|---|---|---|---|---|
| Steady Uniform CPU, plain E0 | "Solving plate", the stage note, and the bar once CG starts; detail "Iteration k · residual · target" | `max(k/maxIt, ln(r0/min r)/ln(r0/tol))` of the one solve, shown ≤ 99% | In PCG: one iteration (22.9-28.2 ms at 13.6M solid, 46-54 ms at 27.3M solid; bounds derived from the s12 walls). In preparation: the rest of the current phase (voxelize, classify, wetted, loads, assembly), unmeasured; [round 2: 4096 triangles, 1024 columns, one k-layer or 65,536 pops]. After convergence: the mark-99 throw skips post-processing | The design, plate.result and lastCompletedResult are untouched; retained CPU workspace and topology cache freed; notice "Run cancelled." |
| Steady Uniform GPU | Same, the detail iteration moving in chunk steps (10, 20, 30, 40, 50, 100, …) | Same, read at chunk boundaries | One pre-recorded chunk (≤ 10 iterations in the first 50, then ≤ 50). Time unmeasured; loose bound ≤ 3.8 s at 20M and ≤ 7.8 s at 40M (whole-run walls × 50/150). Before the first chunk: assembly, then ensureArena (MG build), each polled at its end | As CPU; GPU arena, MG cache and topology cache freed; Vulkan context kept; lastField_ unchanged |
| Closures (bath, flooded, E1, single-phase, supercritical, TEC) | Note ("Outer evaluation 3/12"); detail of the current solve; no bar | None (number of solves not known in advance) | One iteration or chunk of the running solve; between solves at the outer-evaluation mark | As steady |
| Solve-for (plate only) | "Solving plate", note "Solving plate"; detail of the current probe solve; no bar | None | One iteration or chunk of the probe in progress | As steady |
| Coupled | Note; no bar; [round 2: detail line] | None | Round 1: today's checkpoints (between probes, cycle solves, table builds); a Uniform probe solve runs to its end, then the result is dropped; "Cancelling…" until then. [Round 2: one iteration or chunk; cycle Newton and SatTable build stay atomic] | As steady |
| Loop | "Solving loop", station note; no bar; [round 2: detail] | None (split sweeps restart the station count) | Round 1: between stations. [Round 2: one iteration or chunk inside a Uniform station] | As steady |
| Adaptive steady | Note (pass marks); no bar; no detail | None (pass marks can go backwards above 16 passes) | Existing cooperative polls (per PCG iteration, per CSR chunk of 10, per pass); the throwing onProgress adds the pass marks | Last completed result untouched; retained memory freed |
| Prepare (Adaptive check) | "Preparing plate", "Preparing geometry and assignments"; no bar | None | Existing predicate in prepareAdaptivePlate and prepareAdaptiveChannels (granularity not read) | The report is not published; the previous one stays |
| Transient | "Transient march", note "T = 0.25 s"; bar = step k of N; [round 2: detail of the step's CG] | 100·k/N from onStep (existing, measured), ≤ 99% | Round 1: one step (as today). [Round 2: one iteration or chunk inside the seed or a step]. Setup CoolProp tables atomic | The partial series (or "Cancelled during setup") as today; scrub context kept; nothing freed |
| Sweep | "Sweep", "Sweeping <field>: point k of N"; bar settled/N, overlay "k of N"; detail of a plate point's solve | Settled points / N | Plate point: as steady (plate-auto lane). Cycle point: not stoppable; the window closes at once and the point finishes in the background | Settled points kept; notice "Sweep cancelled." |
| Run cycle | No window (as today) | none | none | none |
| App close during a run | The run window hides behind "Save changes?"; then the destructor cancels everything | none | Join bounded by the latency of the running kind (rows above), not by the rest of the run; a captured cycle job still runs | Process exits |

## Texts (verbatim)

| Element | Text |
|---|---|
| Titles | "Solving plate", "Preparing plate", "Solving loop", "Transient march", "Sweep" |
| Stage line | the engine note with its first letter upper-cased; "Starting" when empty; sweep: SweepRunner::progressText ("Sweeping <field>: point k of N") |
| Overlay | "NN%"; sweep "k of N" |
| Detail | "Iteration 812 · residual 3.2e-04 · target 1e-06" (format `Iteration %lld · residual %.1e · target %.0e`) |
| Buttons | "Cancel plate", "Cancel loop", "Cancel march", the sweepCancelText label ("Cancel sweep"); after the click "Cancelling…" (`\xE2\x80\xA6`) |
| Notices (status bar, 4 s) | "Run cancelled.", "Sweep cancelled." |
| Status bar while running | "Solving plate  <note>" / "Preparing plate  <note>" (the percentage removed) |

## Gates

**Linux (DGX Spark, GCC 13), every step:**
- /home/jiachengliu/cryo-baseline/gates.sh <worktree> native (configure, ninja -j 8, ctest -j 6, one serial rerun of a failure);
- the check-mingw-cross build;
- `ctest -L gpu` from P2 on.

**Named tests that must stay green unedited:**
- cpu::conduction_determinism and cpu::conduction_grep_guard;
- plate::determinism_guard, coupled::determinism_guard, cryostudio::determinism_guard;
- plate_repeat_large;
- plate_e2e_ui, plate_e2e_flooded and plate_e2e_cycle_power (`matches sync=1`);
- legacy_plate_cli (`matches sync=1`);
- sweep_e2e (exact `sweep: point` counts);
- transient_cli (`byte-replay(threads 1 vs 4)=MATCH`);
- the singlephase and transient goldens;
- the generator .sha256 pins;
- help_docs, window_view_transition, sweep_panel_model cancelWording;
- gpu::window_lifecycle.

**Diff checks:**
- the diff-stat of fixtures, goldens, .sha256, validation, docs, src and .github is empty;
- types.hpp and app_state.hpp are not in the diff.

**Windows (i9-10900K):**
- w64devkit GCC 16.1, `cmake --preset dev-w64devkit-full`, ninja, full ctest, with -Wall -Wextra -Werror;
- because P2 touches src/vk: `scripts/native/run-gpu-gates.ps1 -BuildDir build\dev-w64devkit-full` (mandatory);
- one interactive check of the modal.

GCC 16.1 precautions:
- assign `std::optional<SolveProgress>` with `.emplace` (the b363fd4e maybe-uninitialized precedent);
- leave the parameters of defaulted virtuals unnamed;
- switches over RunWindowKind exhaustive with no default.

## Owner questions (default the builders take)

1. **Modal or floating?** Default: modal, with no Hide button. It steps aside for "Save changes?" and "Recover unsaved work?".
2. **Runs whose number of solves is unknown** (closures, solve-for, coupled, loop). Default: no bar; the note and the live iteration line only. Alternative: a bar per solve labelled "Solve 3 · 63%" that refills at each solve.
3. **Elapsed time in the window?** Default: not shown (R2).
4. **Open only after 0.5 s,** so sub-second sample runs do not flash a modal? Default: yes.
5. **Escape cancels?** Default: no.
6. **Free the engine's retained memory after a cancelled plate run?** Default: yes. The next run of the same grid then starts cold.
7. **Block Ctrl+N/O/Z/Y while a run is shown?** Default: yes (Ctrl+S stays).
8. **Polls inside a phase beyond voxelize and classify** (assembly numbering, componentKeep, ensureArena MG build). Default: add them later only if G1 measures a phase above 1 s at 40M.
9. **Status bar loses its stage percentage.** Default: yes.
10. **Run cycle gets no window.** Default: unchanged this round.
11. **A cancel that arrives just after the run finished discards the result** (today's behaviour). Default: keep.
12. **Removing the cycling bar contradicts the recorded web-parity deviation (2) in plate_panels.hpp.** Default: accept, with the comment reworded.

## Rule conflicts

- **plate_panels.hpp is [F]-owned.** handoff S17 requires a row in docs/design/e17-e18-windows-handoff.md for any edit, but this plan may not edit docs/. The builders edit the comment only and record the row as owed in the PR text.
- **getting-started.md:14 ("Watch the status bar or choose **Cancel plate**").** It stays true: the label is kept in the top bar and on the modal, and the status bar keeps its note. It is not edited.
- **The solver_thread.hpp banner ("Mid-solve cancellation is not offered") and requestPlateCancel's doc ("Running atomic solver work may finish")** become false. They are rewritten in P4 (code comments, allowed).
- **conduction.hpp is a named contract header.** It changes only as shown above.
- **cg_gpu.cpp is under src/vk**, so the Windows GPU gates become mandatory.
- **E18 ruling 36.** No new text says a solve stopped. The sweep button reuses sweepCancelText.
- **Stale documents to list, not edit:**
  - docs/user/getting-started.md (no word about the window);
  - docs/design E19 status tables;
  - docs/design/e17-e18-windows-handoff.md (S17 row);
  - native/apps/cryostudio/README.md (~271 and ~334-338: progress and cancel descriptions);
  - the plate_panels.hpp deviation record in docs, if mirrored.

## Risks

- **A throw now unwinds through engine code at points only bad_alloc could reach before:** stage marks, closure outer loops, solve-for and coupled probes, loop stations, GPU solveOnDevice between chunks. A half-updated cache on those paths would poison the next run. Mitigations:
  - releaseRetained after every plate cancel;
  - the P1(g), P2(d) and P4(a) "cancelled, then normal equals fresh" tests.

  Not every closure path has a cancel test.
- **GPU latency is one chunk.** Per-chunk time on the GB10 and on the Windows cards is unmeasured; the bound ≤ 7.8 s at 40M is loose. A smaller chunk would change iteration counts (R5).
- **Unmeasured phases.** Phases with no inner poll in round 1 (voxelize, classify, wetted, loads, assembly, ensureArena) and in round 2 (assembly, componentKeep, assembleValues, augmentations, finalizeResult, CoolProp tables, cycle Newton) may exceed 1 s at 40M-400M.
- **A rare GPU device failure after rel0** makes the CPU fallback report a second iteration-0 report. The bar then disappears mid-run: singleSolve is cleared, which is honest but surprising.
- **The single-solve note is a string contract.** A future engine path that reports the same note before its first solve would wrongly show a bar. Pinned by plate::single_solve_note on the paths with fixtures only.
- **Two mutex locks per iteration** (`m_` for the predicate, `progressM_` for the publish). Negligible at ≥ 23 ms per iteration; measurable on micro grids. It changes time, not bytes.
- **Keyboard and file-drop paths.** ImGui does not block io-level shortcuts under a modal; the shell gating covers N/O/Z/Y only. A GLFW file drop (not read) could still open a document during a run.
- **Popup displacement.** If an ImGui popup (menu or combo) is open at level 0 when the run window first opens, OpenPopupEx closes it. Opening comes 0.5 s after a click on Run, so this is unlikely.
- **PNG capture.** It may capture the modal if taken during a run (the capture code was not read).
- **Windows-only paths cannot be shown from Linux:** exceptions through std::function on mingw/posix threads, and GCC 16.1-only -Werror diagnostics.
- **Concurrent no-cap work.** The other agent's work overlaps solver_thread_test.cpp, simulate_prep.hpp (P9) and CMakeLists. Start after their commit.
- **sweep_cli idle timeout.** Its requestPlateCancel now actually stops the point's solve. Output on normal runs is unchanged; the timeout path finishes sooner.

## Not verified

See the not_verified list.
