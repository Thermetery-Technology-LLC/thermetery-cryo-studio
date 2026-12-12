// The solve monitor contract (E19 run window). Step P0: the types, the defaulted virtual and
// the forwarding of DefaultThreadsBackend. Step P1, the CPU engine (tests d to j of the plan):
// a monitored solve gives the same bytes as an unmonitored one at widths 1, 8 and 16; the
// report sequence is one set-up poll, then iterations 0..N with the residuals of
// residualHistory; a SolveCancelled thrown at any report leaves solve() and nothing reports
// after it; the same backend, NOT released, then solves byte-identically to a fresh one (same
// problem and another size); clearing stops the reports; every report is on the caller's thread.
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <exception>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "cryo/conduction.hpp"
#include "default_threads_backend.hpp"
#include "faces.hpp"  // classifyVoids (E19 run window, P9)
#include "golden.hpp"

using namespace cryo::conduction;
using cryo::testing::check;
using cryo::testing::exitCode;
using cryo::testing::fail;

namespace {

// Records every setSolveMonitor call: whether a function was installed, and keeps the last one.
class RecordingBackend final : public ConductionBackend {
 public:
  ConductionSolution solve(const ConductionProblem&, int) override { return {}; }
  const char* kind() const override { return "recording"; }
  const std::string& fallbackReason() const override { return reason_; }
  void setSolveMonitor(SolveMonitor monitor) override {
    installed.push_back(static_cast<bool>(monitor));
    last = std::move(monitor);
  }
  std::vector<bool> installed;
  SolveMonitor last;

 private:
  std::string reason_;
};

// Does not override setSolveMonitor: the default ignores it.
class PlainBackend final : public ConductionBackend {
 public:
  ConductionSolution solve(const ConductionProblem& problem, int) override {
    ConductionSolution s;
    s.ok = true;
    s.iterations = 3;
    s.T.assign(static_cast<size_t>(problem.nx * problem.ny * problem.nz), 300.0);
    return s;
  }
  const char* kind() const override { return "plain"; }
  const std::string& fallbackReason() const override { return reason_; }

 private:
  std::string reason_;
};

void wrapperForwardsSetAndClear() {
  auto inner = std::make_unique<RecordingBackend>();
  RecordingBackend* raw = inner.get();
  const std::unique_ptr<ConductionBackend> wrapped = wrapWithDefaultThreads(std::move(inner), 3);

  int calls = 0;
  std::int64_t lastIteration = -1;
  wrapped->setSolveMonitor([&](const SolveIteration& report) {
    ++calls;
    lastIteration = report.iteration;
  });
  check(raw->installed.size() == 1 && raw->installed[0], "the wrapper forwards an installed monitor");
  SolveIteration report;
  report.iteration = 7;
  raw->last(report);
  check(calls == 1 && lastIteration == 7, "the forwarded monitor is the caller's function");

  wrapped->setSolveMonitor({});
  check(raw->installed.size() == 2 && !raw->installed[1], "the wrapper forwards a clear");
  check(!raw->last, "the inner backend holds no monitor after a clear");
}

void defaultVirtualIsIgnored() {
  PlainBackend plain;
  bool called = false;
  plain.setSolveMonitor([&](const SolveIteration&) { called = true; });
  ConductionProblem problem;
  problem.nx = 2;
  problem.ny = 2;
  problem.nz = 2;
  const ConductionSolution s = plain.solve(problem, 1);
  check(s.ok && s.iterations == 3 && s.T.size() == 8, "a backend with no override still solves");
  check(!called, "the default setSolveMonitor never calls the monitor");
  plain.setSolveMonitor({});
}

void solveIterationDefaults() {
  const SolveIteration it;
  check(it.iteration == 0 && it.maxIterations == 0 && it.tolerance == 0.0,
        "SolveIteration integers and tolerance start at zero");
  check(it.initialResidual != it.initialResidual && it.residual != it.residual,
        "SolveIteration residuals start as NaN (a set-up poll)");
}

void cancelIsNotAStdException() {
  bool outer = false;
  bool inner = false;
  try {
    try {
      throw SolveCancelled{};
    } catch (const std::exception&) {
      inner = true;
    }
  } catch (const SolveCancelled&) {
    outer = true;
  }
  check(outer && !inner, "SolveCancelled is not caught by catch (const std::exception&)");
}

// ---- P1: the CPU engine --------------------------------------------------------------------

// A copper slab, all solid, heated on its bottom face and cooled on its top face (so b != 0 and
// the first report exists). perFace adds a two-material cellK field (the per-face operator).
ConductionProblem slab(std::int64_t nx, std::int64_t ny, std::int64_t nz, bool perFace,
                       std::int64_t maxIterations = 2000) {
  ConductionProblem problem;
  problem.nx = nx;
  problem.ny = ny;
  problem.nz = nz;
  problem.dx = 1e-3;
  problem.k = 390.0;
  const std::int64_t total = nx * ny * nz;
  problem.solid = freezeMask(std::vector<std::uint8_t>(static_cast<std::size_t>(total), 1));
  const double power = 200.0 / static_cast<double>(nx * ny);
  for (std::int64_t j = 0; j < ny; ++j) {
    for (std::int64_t i = 0; i < nx; ++i) {
      problem.robin.push_back({i + nx * j + nx * ny * (nz - 1), 5000.0, 250.0});
      problem.neumann.push_back({i + nx * j, power});
    }
  }
  if (perFace) {
    std::vector<double> conductivity(static_cast<std::size_t>(total), problem.k);
    for (std::int64_t i = 0; i < total / 2; ++i) conductivity[static_cast<std::size_t>(i)] = 130.0;
    problem.cellK = freezeField(std::move(conductivity));
  }
  problem.tolerance = 1e-10;
  problem.maxIterations = maxIterations;
  return problem;
}

bool bytesEqual(const std::vector<double>& a, const std::vector<double>& b) {
  return a.size() == b.size() &&
         (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(double)) == 0);
}

bool sameBits(double a, double b) { return std::memcmp(&a, &b, sizeof(double)) == 0; }

// T bytes, residualHistory bytes, iterations, final residual bytes, ok and error all equal.
void checkSame(const ConductionSolution& expected, const ConductionSolution& actual,
               const std::string& label) {
  check(bytesEqual(expected.T, actual.T), label + ": T bytes match");
  check(bytesEqual(expected.residualHistory, actual.residualHistory),
        label + ": residualHistory bytes match");
  check(expected.iterations == actual.iterations && sameBits(expected.residual, actual.residual) &&
            expected.ok == actual.ok && expected.error == actual.error,
        label + ": iterations, final residual, ok and error match",
        std::to_string(expected.iterations) + " vs " + std::to_string(actual.iterations));
}

std::unique_ptr<ConductionBackend> cpu() { return makeConductionBackend(BackendPreference::Cpu); }

ConductionSolution freshSolve(const ConductionProblem& problem, int width) {
  return cpu()->solve(problem, width);
}

// Records every report and the thread it came from.
struct Recorder {
  std::vector<SolveIteration> reports;
  std::vector<std::thread::id> threads;
  SolveMonitor monitor() {
    return [this](const SolveIteration& report) {
      reports.push_back(report);
      threads.push_back(std::this_thread::get_id());
    };
  }
};

// Throws SolveCancelled at report number `throwAt` (0-based, the set-up poll is report 0) and
// counts any report that arrives after the throw.
struct Thrower {
  std::size_t throwAt{0};
  std::size_t seen{0};
  std::size_t afterThrow{0};
  bool thrown{false};
  SolveMonitor monitor() {
    return [this](const SolveIteration&) {
      if (thrown) {
        ++afterThrow;
        return;
      }
      if (seen++ == throwAt) {
        thrown = true;
        throw SolveCancelled{};
      }
    };
  }
};

// The number of reports an uncancelled monitored solve of `problem` makes (set-up + N + 1).
std::size_t reportCount(const ConductionProblem& problem, int width) {
  Recorder recorder;
  const std::unique_ptr<ConductionBackend> backend = cpu();
  backend->setSolveMonitor(recorder.monitor());
  (void)backend->solve(problem, width);
  return recorder.reports.size();
}

// Runs a solve whose monitor throws at report `throwAt`; true when solve() threw SolveCancelled.
// Any other outcome (a return, another exception) is a failure recorded under `label`.
bool cancelAt(ConductionBackend& backend, const ConductionProblem& problem, int width,
              std::size_t throwAt, const std::string& label) {
  Thrower thrower;
  thrower.throwAt = throwAt;
  backend.setSolveMonitor(thrower.monitor());
  bool cancelled = false;
  try {
    (void)backend.solve(problem, width);
  } catch (const SolveCancelled&) {
    cancelled = true;
  } catch (const std::exception& error) {
    fail(label + ": solve() threw a std::exception", error.what());
  }
  backend.setSolveMonitor({});
  check(cancelled, label + ": solve() throws SolveCancelled");
  check(thrower.thrown && thrower.seen == throwAt + 1,
        label + ": the throw came at the chosen report",
        "seen=" + std::to_string(thrower.seen) + " throwAt=" + std::to_string(throwAt));
  check(thrower.afterThrow == 0, label + ": no report follows the throw",
        std::to_string(thrower.afterThrow) + " reports after the throw");
  return cancelled;
}

// (d) Byte neutrality: a recording monitor changes no byte at widths 1, 8 and 16, for the
// scalar-G and the per-face operator, converged and at the iteration cap.
void cpuByteNeutrality() {
  for (const bool perFace : {false, true}) {
    for (const std::int64_t maxIt : {std::int64_t{2000}, std::int64_t{17}}) {
      const ConductionProblem problem = slab(20, 20, 10, perFace, maxIt);
      const std::string mode = std::string(perFace ? "per-face" : "scalar") +
                               (maxIt == 2000 ? " converged" : " capped");
      const ConductionSolution width1 = freshSolve(problem, 1);
      check(width1.ok == (maxIt == 2000) && width1.iterations > 5,
            "(d) " + mode + ": the fixture behaves as intended", width1.error);
      for (const int width : {1, 8, 16}) {
        const std::string label = "(d) " + mode + " width " + std::to_string(width);
        const ConductionSolution plain = freshSolve(problem, width);
        Recorder recorder;
        const std::unique_ptr<ConductionBackend> backend = cpu();
        backend->setSolveMonitor(recorder.monitor());
        const ConductionSolution monitored = backend->solve(problem, width);
        check(recorder.reports.size() ==
                  static_cast<std::size_t>(monitored.iterations) + 2,
              label + ": the monitor saw every report");
        checkSame(plain, monitored, label + " monitored vs none");
        checkSame(width1, monitored, label + " monitored vs width 1");
      }
    }
  }
}

// (e) Report sequence: one set-up poll, then iterations 0..N with N == iterations, residuals
// bitwise residualHistory[k], initialResidual bitwise residualHistory[0] on every report.
void cpuReportSequence() {
  for (const std::int64_t maxIt : {std::int64_t{2000}, std::int64_t{12}}) {
    const ConductionProblem problem = slab(20, 20, 10, false, maxIt);
    const std::string mode = maxIt == 2000 ? "(e) converged" : "(e) capped";
    Recorder recorder;
    const std::unique_ptr<ConductionBackend> backend = cpu();
    backend->setSolveMonitor(recorder.monitor());
    const ConductionSolution s = backend->solve(problem, 8);
    const std::size_t n = static_cast<std::size_t>(s.iterations);
    check(s.residualHistory.size() == n + 1, mode + ": residualHistory has N + 1 entries");
    check(recorder.reports.size() == n + 2, mode + ": one set-up poll and N + 1 reports",
          "reports=" + std::to_string(recorder.reports.size()) + " N=" + std::to_string(n));
    if (maxIt != 2000) check(n == 12 && !s.ok, mode + ": the solve stopped at the cap");
    if (recorder.reports.empty() || s.residualHistory.empty()) continue;
    const SolveIteration& setup = recorder.reports[0];
    check(setup.iteration == 0 && std::isnan(setup.residual) && std::isnan(setup.initialResidual),
          mode + ": the set-up poll is iteration 0 with NaN residuals");
    check(setup.maxIterations == maxIt && setup.tolerance == problem.tolerance,
          mode + ": the set-up poll carries maxIterations and tolerance");
    bool iterations = true, residuals = true, initial = true, bounds = true;
    for (std::size_t k = 0; k + 1 < recorder.reports.size() && k < s.residualHistory.size(); ++k) {
      const SolveIteration& r = recorder.reports[k + 1];
      iterations = iterations && r.iteration == static_cast<std::int64_t>(k);
      residuals = residuals && sameBits(r.residual, s.residualHistory[k]);
      initial = initial && sameBits(r.initialResidual, s.residualHistory[0]);
      bounds = bounds && r.maxIterations == maxIt && r.tolerance == problem.tolerance;
    }
    check(iterations, mode + ": report k carries iteration k");
    check(residuals, mode + ": report k's residual is residualHistory[k], bitwise");
    check(initial, mode + ": every report's initialResidual is residualHistory[0], bitwise");
    check(bounds, mode + ": every report carries maxIterations and tolerance");
    check(std::isfinite(recorder.reports[1].residual) && recorder.reports[1].residual > 0.0,
          mode + ": the iteration-0 report has a finite positive residual");
  }
}

// (f) Cancel, (g) reuse WITHOUT release, (h) a throw at the set-up poll. The points: the set-up
// poll, iteration 0, iteration 1, iteration 5 and the last report. After each throw, the same
// backend (monitor cleared, nothing released) solves the same problem and a problem of another
// size and operator byte-identically to fresh backends; then the same in the other order.
void cpuCancelAndReuse() {
  const int width = 8;
  const ConductionProblem p = slab(20, 20, 10, false);
  const ConductionProblem q = slab(16, 12, 7, true);
  const ConductionSolution freshP = freshSolve(p, width);
  const ConductionSolution freshQ = freshSolve(q, width);
  const std::size_t lastP = reportCount(p, width) - 1;
  const std::size_t lastQ = reportCount(q, width) - 1;
  check(lastP > 6 && lastQ > 6, "(f) fixtures run more than five iterations");

  struct Point {
    const char* name;
    std::size_t p, q;
  };
  const Point points[] = {{"set-up poll", 0, 0}, {"iteration 0", 1, 1}, {"iteration 1", 2, 2},
                          {"iteration 5", 6, 6}, {"last report", lastP, lastQ}};
  for (const Point& point : points) {
    const std::string at = std::string(" at the ") + point.name;
    const std::unique_ptr<ConductionBackend> backend = cpu();
    // (f)/(h): throw on p; then (g) p again, no release.
    cancelAt(*backend, p, width, point.p, "(f) p" + at);
    checkSame(freshP, backend->solve(p, width), "(g) p after a throw" + at + ", no release");
    // Throw on p again, then q (another size): the capacity swap after a throw.
    cancelAt(*backend, p, width, point.p, "(f) p again" + at);
    checkSame(freshQ, backend->solve(q, width), "(g) q after a throw on p" + at + ", no release");
    // The other order: throw on q, then q, then throw on q and solve p.
    cancelAt(*backend, q, width, point.q, "(f) q" + at);
    checkSame(freshQ, backend->solve(q, width), "(g) q after a throw" + at + ", no release");
    cancelAt(*backend, q, width, point.q, "(f) q again" + at);
    checkSame(freshP, backend->solve(p, width), "(g) p after a throw on q" + at + ", no release");
    // Then a throw, a release, and a solve.
    cancelAt(*backend, p, width, point.p, "(f) p before release" + at);
    backend->releaseRetained();
    check(backend->retainedHostBytes() == 0, "(g) releaseRetained leaves 0 bytes" + at);
    checkSame(freshP, backend->solve(p, width), "(g) p after a throw" + at + " and a release");
  }

  // (h) A throw at the set-up poll comes before iteration 0 is reported or computed.
  {
    Recorder recorder;
    bool cancelled = false;
    const std::unique_ptr<ConductionBackend> backend = cpu();
    backend->setSolveMonitor([&recorder](const SolveIteration& report) {
      recorder.reports.push_back(report);
      if (std::isnan(report.residual)) throw SolveCancelled{};
    });
    try {
      (void)backend->solve(p, width);
    } catch (const SolveCancelled&) {
      cancelled = true;
    }
    check(cancelled && recorder.reports.size() == 1 && std::isnan(recorder.reports[0].residual),
          "(h) a throw at the set-up poll leaves before any iteration is reported");
  }
}

// (e2) A solve that converges at its initial guess (a probe of zero power does in a solve-for)
// still makes its iteration-0 report: the report comes BEFORE the initial-guess early exit, so
// the app's tracker starts a solve for it. Then a throw at that report, and the same backend
// with no release solves byte-identically to a fresh one.
void cpuInitialGuessConverged() {
  ConductionProblem p = slab(12, 12, 6, false);
  p.tolerance = 1e3;
  Recorder recorder;
  const std::unique_ptr<ConductionBackend> backend = cpu();
  backend->setSolveMonitor(recorder.monitor());
  const ConductionSolution s = backend->solve(p, 4);
  backend->setSolveMonitor({});
  check(s.ok && s.iterations == 0, "(e2) the fixture converges at its initial guess",
        "iterations=" + std::to_string(s.iterations));
  check(recorder.reports.size() == 2, "(e2) one set-up poll and the iteration-0 report",
        "reports=" + std::to_string(recorder.reports.size()));
  if (recorder.reports.size() == 2 && !s.residualHistory.empty()) {
    const SolveIteration& r = recorder.reports[1];
    check(r.iteration == 0 && std::isfinite(r.residual) && r.residual <= p.tolerance &&
              sameBits(r.residual, s.residualHistory[0]) &&
              sameBits(r.initialResidual, s.residualHistory[0]),
          "(e2) the iteration-0 report carries residualHistory[0], finite and within tolerance");
  }
  const ConductionSolution fresh = freshSolve(p, 4);
  cancelAt(*backend, p, 4, 1, "(e2) a throw at the iteration-0 report of a converged guess");
  checkSame(fresh, backend->solve(p, 4), "(e2) the same backend after that throw, no release");
}

// (i) Clearing with {} stops the reports; the default-width wrapper delivers them too.
void cpuClearStopsReports() {
  const ConductionProblem p = slab(12, 12, 6, false);
  Recorder recorder;
  const std::unique_ptr<ConductionBackend> backend = wrapWithDefaultThreads(cpu(), 4);
  backend->setSolveMonitor(recorder.monitor());
  const ConductionSolution first = backend->solve(p);
  const std::size_t afterFirst = recorder.reports.size();
  check(afterFirst == static_cast<std::size_t>(first.iterations) + 2,
        "(i) the wrapped CPU backend reports every iteration");
  backend->setSolveMonitor({});
  const ConductionSolution second = backend->solve(p);
  check(recorder.reports.size() == afterFirst, "(i) after a clear no report arrives");
  checkSame(first, second, "(i) the cleared solve");
}

// (j) Every report comes from the thread that called solve(), on the main thread and on another.
void cpuCallingThread() {
  const ConductionProblem p = slab(20, 20, 10, false);
  for (const bool other : {false, true}) {
    Recorder recorder;
    std::thread::id caller;
    const std::unique_ptr<ConductionBackend> backend = cpu();
    backend->setSolveMonitor(recorder.monitor());
    auto run = [&] {
      caller = std::this_thread::get_id();
      (void)backend->solve(p, 8);
    };
    if (other) {
      std::thread t(run);
      t.join();
    } else {
      run();
    }
    bool same = !recorder.threads.empty();
    for (const std::thread::id& id : recorder.threads) same = same && id == caller;
    check(same, std::string("(j) every report is on the calling thread") +
                    (other ? " (a std::thread)" : " (main)"),
          std::to_string(recorder.threads.size()) + " reports");
  }
}

// E19 run window (P9), test (d): the cancel predicate of classifyVoids. An 80 x 80 x 40 grid
// with a solid 40 x 40 x 20 block holding a closed 20 x 20 x 10 cavity: 224,000 outside voids,
// so the flood fill pops 224,000 cells and polls before pops 1, 65,537, 131,073 and 196,609.
struct CountingPredicate {
  std::thread::id owner{std::this_thread::get_id()};
  std::int64_t calls{0};
  std::int64_t foreign{0};
  std::int64_t trueAt{0};  // 0: never
  std::function<bool()> predicate() {
    return [this] {
      ++calls;
      if (std::this_thread::get_id() != owner) ++foreign;
      return trueAt > 0 && calls >= trueAt;
    };
  }
};

void classifyVoidsCancel() {
  constexpr std::int64_t nx = 80, ny = 80, nz = 40;
  std::vector<std::uint8_t> solid(static_cast<std::size_t>(nx * ny * nz), 0);
  for (std::int64_t k = 10; k < 30; k++)
    for (std::int64_t j = 20; j < 60; j++)
      for (std::int64_t i = 20; i < 60; i++) {
        const bool cavity = i >= 30 && i < 50 && j >= 30 && j < 50 && k >= 15 && k < 25;
        solid[static_cast<std::size_t>(i + nx * (j + ny * k))] = cavity ? 0 : 1;
      }
  const GridView grid{nx, ny, nz, 1e-3, &solid};
  const std::vector<std::uint8_t> plain = classifyVoids(grid);
  std::int64_t outside = 0, internal = 0;
  for (const std::uint8_t c : plain) {
    outside += c == VOID_OUTSIDE ? 1 : 0;
    internal += c == VOID_INTERNAL ? 1 : 0;
  }
  check(outside == 224'000 && internal == 4'000,
        "(d) the rig has 224,000 outside voids and a 4,000-cell cavity",
        std::to_string(outside) + " outside, " + std::to_string(internal) + " internal");
  const std::int64_t expected = nz + (outside + 65'535) / 65'536;

  CountingPredicate never;
  const std::vector<std::uint8_t> polled = classifyVoids(grid, never.predicate());
  check(polled == plain, "(d) classifyVoids with a never-true predicate gives the same classes");
  std::printf("[p9] classifyVoids: %lld polls (expected %lld: %lld k-layers + %lld in the fill)\n",
              static_cast<long long>(never.calls), static_cast<long long>(expected),
              static_cast<long long>(nz), static_cast<long long>(expected - nz));
  check(never.calls == expected,
        "(d) classifyVoids polls once per k-layer and once per 65,536 pops of the fill",
        "polls=" + std::to_string(never.calls) + " expected=" + std::to_string(expected));
  check(never.foreign == 0, "(d) every classifyVoids poll is on the calling thread");

  // A true answer at poll j throws SolveCancelled and is the last poll: in the seed loop (3),
  // the fill's first and second poll (nz + 1, nz + 2) and the last poll.
  for (const std::int64_t j : {std::int64_t{3}, nz + 1, nz + 2, expected}) {
    CountingPredicate stopAt;
    stopAt.trueAt = j;
    bool thrown = false;
    try {
      (void)classifyVoids(grid, stopAt.predicate());
    } catch (const SolveCancelled&) {
      thrown = true;
    }
    check(thrown && stopAt.calls == j,
          "(d) a true answer at poll " + std::to_string(j) +
              (j > nz ? " (flood fill)" : " (seed loop)") + " throws SolveCancelled and polls no more",
          "thrown=" + std::to_string(thrown) + " polls=" + std::to_string(stopAt.calls));
  }
}

}  // namespace

int main() {
  wrapperForwardsSetAndClear();
  defaultVirtualIsIgnored();
  solveIterationDefaults();
  cancelIsNotAStdException();
  try {
    // (j) runs before any monitor throws: a report from a pool body would throw on a worker
    // thread in the cancel cases and end the process before this check could name it.
    cpuCallingThread();
    cpuByteNeutrality();
    cpuReportSequence();
    cpuInitialGuessConverged();
    cpuCancelAndReuse();
    cpuClearStopsReports();
    classifyVoidsCancel();
  } catch (const std::exception& error) {
    fail("conduction_monitor_test threw", error.what());
  } catch (const SolveCancelled&) {
    fail("conduction_monitor_test: an unexpected SolveCancelled escaped", "");
  }
  return exitCode();
}
