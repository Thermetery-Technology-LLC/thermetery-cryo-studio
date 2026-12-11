// The solve monitor contract (E19 run window, step P0): the types, the defaulted virtual and
// the forwarding of DefaultThreadsBackend. Nothing in the engines calls a monitor yet; later
// steps add the report cases to this file.
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "cryo/conduction.hpp"
#include "default_threads_backend.hpp"
#include "golden.hpp"

using namespace cryo::conduction;
using cryo::testing::check;
using cryo::testing::exitCode;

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

}  // namespace

int main() {
  wrapperForwardsSetAndClear();
  defaultVirtualIsIgnored();
  solveIterationDefaults();
  cancelIsNotAStdException();
  return exitCode();
}
