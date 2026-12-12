// ============================================================================================
// run_progress_test.cpp — E19 run window (step P3): the measured fraction of a conduction solve
// and the tracker that turns SolveMonitor reports into it. Pure: no window, no worker thread.
//
//  (a) the formula pinned at hand-computed points;
//  (b) the reports of a real CPU solve (from its residualHistory): never decreasing, below 1 on
//      every report but the last, exactly 1 on the last (converged, and capped at maxIterations);
//      plus a hand-made sequence whose residual rises, which only a running minimum survives;
//  (c) a report whose residual is not finite is a poll: no value, no new solve;
//  (d) a second iteration-0 report starts solve 2, clears singleSolve and restarts the fraction.
// ============================================================================================
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "cryo/conduction.hpp"
#include "golden.hpp"
#include "run_progress.hpp"

namespace ct = cryo::testing;
namespace cc = cryo::conduction;
using cryostudio::SolveProgress;
using cryostudio::SolveTracker;
using cryostudio::solveFraction;

namespace {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kInf = std::numeric_limits<double>::infinity();

bool closeTo(double a, double b, double eps = 1e-12) { return std::fabs(a - b) <= eps; }

cc::SolveIteration report(std::int64_t it, std::int64_t maxIt, double r0, double r, double tol) {
  cc::SolveIteration s;
  s.iteration = it;
  s.maxIterations = maxIt;
  s.initialResidual = r0;
  s.residual = r;
  s.tolerance = tol;
  return s;
}

void testFormula() {
  ct::check(closeTo(solveFraction(10, 5000, 1.0, 1e-3, 1e-6), 0.5),
            "formula: r0 1, best 1e-3, tol 1e-6 is half way in decades (0.5)");
  ct::check(solveFraction(0, 5000, 1e-7, 1e-7, 1e-6) == 1.0, "formula: r0 <= tol gives 1");
  ct::check(solveFraction(0, 5000, 1e-6, 1e-6, 1e-6) == 1.0, "formula: r0 == tol gives 1");
  ct::check(solveFraction(0, 5000, kNaN, kNaN, 1e-6) == 0.0, "formula: NaN r0 gives 0");
  ct::check(solveFraction(0, 5000, kInf, kInf, 1e-6) == 0.0, "formula: infinite r0 gives 0");
  ct::check(solveFraction(5000, 5000, 1.0, 0.5, 1e-6) == 1.0, "formula: it == maxIt gives 1");
  ct::check(closeTo(solveFraction(2500, 5000, 1.0, 1.0, 1e-6), 0.5),
            "formula: the iteration share wins when the residual has not moved");
  ct::check(solveFraction(40, 5000, 1.0, 1e-6, 1e-6) == 1.0, "formula: best == tol gives 1");
  ct::check(solveFraction(40, 5000, 1.0, 1e-9, 1e-6) == 1.0, "formula: best below tol gives 1");
  ct::check(solveFraction(0, 5000, 1.0, 1.0, 1e-6) == 0.0, "formula: iteration 0 above tol gives 0");
  const double rose = solveFraction(3, 5000, 1.0, 10.0, 1e-6);
  ct::check(rose >= 0.0 && rose < 1.0, "formula: a best above r0 stays inside [0, 1)");
  ct::check(solveFraction(7, 0, 1.0, 1e-3, 1e-6) < 1.0, "formula: maxIterations 0 does not divide");
  ct::check(closeTo(solveFraction(7, 0, 1.0, 1e-3, 1e-6), 0.5), "formula: maxIterations 0 keeps the residual term");
  ct::check(closeTo(solveFraction(2500, 5000, 1.0, 1e-3, 0.0), 0.5),
            "formula: tolerance 0 leaves only the iteration share");
}

// A layered slab: Jacobi-PCG residuals on it are not monotone (checked below).
cc::ConductionProblem slab(double tolerance, std::int64_t maxIterations) {
  cc::ConductionProblem problem;
  const std::int64_t nx = 12, ny = 12, nz = 10;
  problem.nx = nx;
  problem.ny = ny;
  problem.nz = nz;
  problem.dx = 1e-3;
  problem.k = 390.0;
  const std::int64_t total = nx * ny * nz;
  problem.solid = cc::freezeMask(std::vector<std::uint8_t>(static_cast<std::size_t>(total), 1));
  const double power = 200.0 / static_cast<double>(nx * ny);
  for (std::int64_t j = 0; j < ny; ++j) {
    for (std::int64_t i = 0; i < nx; ++i) {
      problem.robin.push_back({i + nx * j + nx * ny * (nz - 1), 5000.0, 250.0});
      problem.neumann.push_back({i + nx * j, power});
    }
  }
  std::vector<double> conductivity(static_cast<std::size_t>(total), problem.k);
  for (std::int64_t c = 0; c < total / 2; ++c) conductivity[static_cast<std::size_t>(c)] = 13.0;
  problem.cellK = cc::freezeField(std::move(conductivity));
  problem.tolerance = tolerance;
  problem.maxIterations = maxIterations;
  return problem;
}

// Feeds the tracker the reports a monitor would see: index j of residualHistory is iteration j.
std::vector<SolveProgress> feed(const cc::ConductionSolution& sol, std::int64_t maxIt, double tol) {
  SolveTracker tracker;
  std::vector<SolveProgress> out;
  const double r0 = sol.residualHistory.front();
  for (std::size_t j = 0; j < sol.residualHistory.size(); ++j) {
    const std::optional<SolveProgress> p = tracker.onReport(
        report(static_cast<std::int64_t>(j), maxIt, r0, sol.residualHistory[j], tol), true);
    if (p.has_value()) out.push_back(*p);
  }
  return out;
}

void checkMonotoneUntilLast(const std::vector<SolveProgress>& seq, const std::string& tag,
                            std::size_t expectedCount) {
  ct::check(seq.size() == expectedCount, tag + ": one value per report",
            "values=" + std::to_string(seq.size()));
  if (seq.empty()) return;
  bool nonDecreasing = true;
  bool belowOneBeforeLast = true;
  for (std::size_t j = 0; j < seq.size(); ++j) {
    if (j > 0 && seq[j].fraction < seq[j - 1].fraction) nonDecreasing = false;
    if (j + 1 < seq.size() && !(seq[j].fraction < 1.0)) belowOneBeforeLast = false;
  }
  ct::check(nonDecreasing, tag + ": the fraction never decreases");
  ct::check(belowOneBeforeLast, tag + ": the fraction is below 1 on every report but the last");
  ct::check(seq.back().fraction == 1.0, tag + ": the last report is exactly 1");
  ct::check(seq.front().fraction < 0.5, tag + ": the first report is early");
  bool oneSolve = true;
  for (const SolveProgress& p : seq) oneSolve = oneSolve && p.solveIndex == 1 && p.singleSolve;
  ct::check(oneSolve, tag + ": one solve, announced as single");
}

void testRealSolve() {
  // Converged.
  {
    const double tol = 1e-9;
    const cc::ConductionProblem problem = slab(tol, 2000);
    const cc::ConductionSolution sol = cc::makeConductionBackend(cc::BackendPreference::Cpu)->solve(problem, 1);
    ct::check(sol.ok, "real solve: converged", sol.error);
    ct::check(sol.residualHistory.size() == static_cast<std::size_t>(sol.iterations) + 1,
              "real solve: one residual per iteration plus the initial one",
              "history=" + std::to_string(sol.residualHistory.size()) +
                  " iterations=" + std::to_string(sol.iterations));
    ct::check(!sol.residualHistory.empty() && sol.residualHistory.back() <= tol,
              "real solve: the last residual is at the tolerance");
    bool rises = false;
    for (std::size_t j = 1; j < sol.residualHistory.size(); ++j)
      if (sol.residualHistory[j] > sol.residualHistory[j - 1]) rises = true;
    ct::check(rises, "real solve: the fixture's residual rises at least once (the test can see a minimum)");
    checkMonotoneUntilLast(feed(sol, problem.maxIterations, tol), "real solve",
                           sol.residualHistory.size());
  }
  // Stopped at the iteration cap before the tolerance.
  {
    const double tol = 1e-30;
    const cc::ConductionProblem problem = slab(tol, 12);
    const cc::ConductionSolution sol = cc::makeConductionBackend(cc::BackendPreference::Cpu)->solve(problem, 1);
    ct::check(sol.iterations == 12, "capped solve: ran to the cap", "iterations=" + std::to_string(sol.iterations));
    ct::check(sol.residualHistory.size() == 13, "capped solve: 13 residuals",
              "history=" + std::to_string(sol.residualHistory.size()));
    if (sol.residualHistory.size() != 13) return;
    checkMonotoneUntilLast(feed(sol, problem.maxIterations, tol), "capped solve", 13);
  }
}

void testRunningMinimum() {
  // The residual rises at report 3. A fraction of the current residual would fall there.
  const double r0 = 1.0, tol = 1e-6;
  const double residuals[] = {1.0, 1e-2, 1e-4, 1e-3, 1e-5, 1e-7};
  SolveTracker tracker;
  std::vector<double> fractions;
  for (std::int64_t it = 0; it < 6; ++it) {
    const std::optional<SolveProgress> p =
        tracker.onReport(report(it, 5000, r0, residuals[it], tol), true);
    ct::check(p.has_value(), "running minimum: every finite report gives a value");
    if (p.has_value()) fractions.push_back(p->fraction);
  }
  bool nonDecreasing = true;
  for (std::size_t j = 1; j < fractions.size(); ++j)
    if (fractions[j] < fractions[j - 1]) nonDecreasing = false;
  ct::check(nonDecreasing, "running minimum: the fraction holds when the residual rises");
  ct::check(fractions.size() == 6 && fractions[3] == fractions[2],
            "running minimum: the rise at report 3 leaves the fraction where report 2 put it");
  ct::check(fractions.size() == 6 && fractions[5] == 1.0 && fractions[4] < 1.0,
            "running minimum: 1 only once the residual is at the tolerance");
}

void testNonFiniteReportsArePolls() {
  SolveTracker tracker;
  ct::check(!tracker.onReport(report(0, 5000, kNaN, kNaN, 1e-6), true).has_value(),
            "poll: a NaN set-up report gives nothing");
  ct::check(!tracker.onReport(report(0, 5000, kInf, kInf, 1e-6), true).has_value(),
            "poll: an infinite residual gives nothing");
  ct::check(!tracker.onReport(report(3, 5000, 1.0, 0.5, 1e-6), true).has_value(),
            "poll: a finite report before any solve began gives nothing");
  const std::optional<SolveProgress> first = tracker.onReport(report(0, 5000, 1.0, 1.0, 1e-6), true);
  ct::check(first.has_value() && first->solveIndex == 1,
            "poll: the polls did not count as a solve (the first real report is solve 1)");
  ct::check(!tracker.onReport(report(4, 5000, 1.0, kNaN, 1e-6), true).has_value(),
            "poll: a NaN residual mid-solve gives nothing");
  const std::optional<SolveProgress> next = tracker.onReport(report(5, 5000, 1.0, 1e-3, 1e-6), true);
  ct::check(next.has_value() && next->solveIndex == 1 && closeTo(next->fraction, 0.5),
            "poll: the NaN report left the running minimum alone");
}

void testSecondSolve() {
  SolveTracker tracker;
  const std::optional<SolveProgress> a0 = tracker.onReport(report(0, 5000, 1.0, 1.0, 1e-6), true);
  ct::check(a0.has_value() && a0->solveIndex == 1 && a0->singleSolve && a0->fraction == 0.0,
            "second solve: solve 1 started as single, fraction 0");
  const std::optional<SolveProgress> a1 = tracker.onReport(report(50, 5000, 1.0, 1e-4, 1e-6), true);
  ct::check(a1.has_value() && a1->solveIndex == 1 && a1->singleSolve && a1->fraction > 0.5,
            "second solve: solve 1 is still single and moved on");
  const std::optional<SolveProgress> b0 = tracker.onReport(report(0, 4000, 2.0, 2.0, 1e-6), true);
  ct::check(b0.has_value() && b0->solveIndex == 2, "second solve: a second iteration 0 is solve 2");
  ct::check(b0.has_value() && !b0->singleSolve, "second solve: singleSolve is cleared");
  ct::check(b0.has_value() && b0->fraction == 0.0, "second solve: the fraction starts again from 0");
  const std::optional<SolveProgress> b1 = tracker.onReport(report(10, 4000, 2.0, 1.0, 1e-6), true);
  ct::check(b1.has_value() && b1->solveIndex == 2 && !b1->singleSolve,
            "second solve: later reports of solve 2 are not single either");

  SolveTracker notSingle;
  const std::optional<SolveProgress> c0 = notSingle.onReport(report(0, 5000, 1.0, 1.0, 1e-6), false);
  ct::check(c0.has_value() && !c0->singleSolve, "single flag: false at the first report stays false");
  const std::optional<SolveProgress> c1 = notSingle.onReport(report(5, 5000, 1.0, 0.5, 1e-6), true);
  ct::check(c1.has_value() && !c1->singleSolve, "single flag: it is read at iteration 0 only");
}

}  // namespace

int main() {
  testFormula();
  testRealSolve();
  testRunningMinimum();
  testNonFiniteReportsArePolls();
  testSecondSolve();
  return ct::exitCode();
}
