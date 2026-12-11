// plate::host_memory_admission (E19 no-cap) — the engine's host memory admission in
// simprep::preparePlate against an injected PlateSimInput::hostMemoryBudgetBytes:
//   * stage A (lower bound before the mask), stage B (exact counts after voxelize and after each
//     augmentation), the augmentation's own admission total, and the transient's extras;
//   * an admitted run is byte-identical to a run with no budget;
//   * the structural ceiling refuses before any memory check;
//   * retained backend state is released only when it is in the way, and the backend receives
//     the headroom the run leaves;
//   * a solve-for design refuses at its first probe, before any solve.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "cryo/conduction.hpp"
#include "cryo/conduction_memory.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "cryo/plate/transient.hpp"
#include "cryo/plate/voxelize.hpp"
#include "golden.hpp"

namespace ct = cryo::testing;
namespace cp = cryo::plate;
namespace cc = cryo::conduction;
namespace mem = cryo::conduction::memory;

namespace {

const std::string kTail = " Use a coarser voxel size or Adaptive meshing.";

// Copper cube 10×10×10 mm at 2 mm (5×5×5, all solid), allExceptBase, one full-base source.
cp::TransientInput cubeRig() {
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
  r.power = 5;
  r.label = "block";
  in.plate.load.sources.push_back(r);
  in.profiles.push_back({"block", cp::PowerProfile{{{0.0, 5.0}, {0.0, 0.0}}}});
  return in;
}

// 20×20×6 mm block, one 4 mm channel (the source_body_test rig), with one box body below it.
cryo::PlateSimInput bodyRig(double bodyHeight) {
  cryo::PlateSimInput in;
  in.mesh = cp::generateWaterblockMesh(0.02, 0.02, 0.006, 0.004, 0.002, 0.018, 0.002, 0.004);
  in.voxelSize = 1e-3;
  in.material = cryo::PlateMaterial{"Copper", 390.0};
  in.hCoolant = 10000.0;
  in.Tcoolant = 300.0;
  in.wettedMode = cryo::WettedMode::InternalChannels;
  cryo::SourceBodySpec b;
  b.id = "die";
  b.x = 0.007;
  b.y = 0.007;
  b.w = 0.006;
  b.d = 0.006;
  b.h = bodyHeight;
  b.power = 20;
  in.sourceBodies = {b};
  return in;
}

int countCode(const cryo::PlateSimResult& r, const std::string& code) {
  int n = 0;
  for (const cryo::SimWarning& w : r.warnings)
    if (w.code == code) n++;
  return n;
}

const cryo::SimWarning* find(const cryo::PlateSimResult& r, const std::string& code) {
  for (const cryo::SimWarning& w : r.warnings)
    if (w.code == code) return &w;
  return nullptr;
}

std::uint64_t totalOf(const cryo::PlateSimResult& r) {
  return static_cast<std::uint64_t>(r.grid.nx) * static_cast<std::uint64_t>(r.grid.ny) *
         static_cast<std::uint64_t>(r.grid.nz);
}

std::uint64_t solidOf(const cryo::PlateSimResult& r) {
  return static_cast<std::uint64_t>(std::count(r.solid.begin(), r.solid.end(), uint8_t{1}));
}

bool sameF64(double a, double b) { return ct::bitEqualF64({a}, {b}); }

// Every field a Uniform E0 result carries, bit for bit.
bool sameResult(const cryo::PlateSimResult& a, const cryo::PlateSimResult& b) {
  if (a.ok != b.ok || a.error != b.error || a.iterations != b.iterations ||
      a.warnings.size() != b.warnings.size() || a.grid.nx != b.grid.nx || a.grid.ny != b.grid.ny ||
      a.grid.nz != b.grid.nz || !sameF64(a.grid.dx, b.grid.dx) || a.solid != b.solid ||
      !ct::bitEqualF32(a.T, b.T) || !sameF64(a.Tmax, b.Tmax) || !sameF64(a.TbaseAvg, b.TbaseAvg) ||
      !sameF64(a.Rjc, b.Rjc) || !sameF64(a.residual, b.residual) ||
      !sameF64(a.totalPower, b.totalPower) || !sameF64(a.wettedArea, b.wettedArea) ||
      !sameF64(a.energyBalance.Qin, b.energyBalance.Qin) ||
      !sameF64(a.energyBalance.Qout, b.energyBalance.Qout) ||
      !sameF64(a.energyBalance.relError, b.energyBalance.relError) ||
      a.provenance.has_value() != b.provenance.has_value())
    return false;
  for (int i = 0; i < 3; ++i)
    if (!sameF64(a.grid.origin[static_cast<std::size_t>(i)], b.grid.origin[static_cast<std::size_t>(i)]) ||
        !sameF64(a.TmaxLocation[static_cast<std::size_t>(i)], b.TmaxLocation[static_cast<std::size_t>(i)]))
      return false;
  for (std::size_t i = 0; i < a.warnings.size(); ++i)
    if (a.warnings[i].code != b.warnings[i].code || a.warnings[i].severity != b.warnings[i].severity ||
        a.warnings[i].message != b.warnings[i].message)
      return false;
  return true;
}

// A CPU backend that reports a fixed retained size and records the memory calls.
class SpyBackend final : public cc::ConductionBackend {
 public:
  explicit SpyBackend(std::uint64_t retained) : retained_(retained) {}
  cc::ConductionSolution solve(const cc::ConductionProblem& problem, int threadCount) override {
    ++solves;
    return inner_->solve(problem, threadCount);
  }
  const char* kind() const override { return inner_->kind(); }
  const std::string& fallbackReason() const override { return inner_->fallbackReason(); }
  void setHostHeadroom(std::optional<std::uint64_t> bytes) override { headrooms.push_back(bytes); }
  std::uint64_t retainedHostBytes() const override { return retained_; }
  void releaseRetained() override { ++releases; }
  std::vector<std::optional<std::uint64_t>> headrooms;
  int releases = 0;
  int solves = 0;

 private:
  std::unique_ptr<cc::ConductionBackend> inner_ = cc::makeConductionBackend(cc::BackendPreference::Cpu);
  std::uint64_t retained_;
};

void steadyStages() {
  cryo::PlateSimInput in = cubeRig().plate;
  const cryo::PlateSimResult free = cp::simulatePlate(in, std::nullopt);
  ct::check(free.ok && totalOf(free) == 125 && solidOf(free) == 125,
            "no budget: the 5x5x5 cube solves (no budget is invented)");
  const std::uint64_t need = mem::uniformHostBytes(125, 125);
  const std::uint64_t lower = mem::uniformHostLowerBound(125);

  in.hostMemoryBudgetBytes = need;
  const cryo::PlateSimResult at = cp::simulatePlate(in, std::nullopt);
  ct::check(at.ok && sameResult(at, free), "budget = estimate: admitted, byte-identical to no budget");

  in.hostMemoryBudgetBytes = need - 1;
  const cryo::PlateSimResult over = cp::simulatePlate(in, std::nullopt);
  const cryo::SimWarning* w = find(over, "HOST_MEMORY_EXCEEDED");
  ct::check(!over.ok && over.error == std::optional<std::string>("Not enough memory for this run"),
            "budget = estimate - 1: refused", over.error.value_or("(no error)"));
  ct::check(countCode(over, "HOST_MEMORY_EXCEEDED") == 1 && w != nullptr &&
                w->severity == cryo::WarningSeverity::Critical,
            "budget = estimate - 1: one HOST_MEMORY_EXCEEDED, Critical");
  ct::check(over.grid.nx == 0 && over.T.empty() && over.solid.empty(),
            "budget = estimate - 1: no grid in the refusal");
  ct::check(w != nullptr && w->message ==
                                "This run needs about 0.1 GB of memory (125 grid cells, 125 solid); "
                                "this machine can give one run 0.1 GB." + kTail,
            "budget = estimate - 1: the stage-B text", w ? w->message : "(none)");

  in.hostMemoryBudgetBytes = lower;  // stage A passes at equality; stage B refuses
  const cryo::PlateSimResult atLower = cp::simulatePlate(in, std::nullopt);
  const cryo::SimWarning* wl = find(atLower, "HOST_MEMORY_EXCEEDED");
  ct::check(!atLower.ok && wl != nullptr && wl->message.find("needs about") != std::string::npos,
            "budget = lower bound: stage A admits, stage B refuses", wl ? wl->message : "(none)");

  in.hostMemoryBudgetBytes = lower - 1;
  const cryo::PlateSimResult below = cp::simulatePlate(in, std::nullopt);
  const cryo::SimWarning* wa = find(below, "HOST_MEMORY_EXCEEDED");
  ct::check(!below.ok && below.grid.nx == 0 && countCode(below, "HOST_MEMORY_EXCEEDED") == 1 &&
                wa != nullptr &&
                wa->message == "This run needs at least 0.1 GB of memory for 125 grid cells; this "
                               "machine can give one run 0.1 GB." + kTail,
            "budget below the lower bound: the stage-A text", wa ? wa->message : "(none)");

  in.hostMemoryBudgetBytes = 1;
  const cryo::PlateSimResult gb = cp::simulatePlate(in, std::nullopt);
  const cryo::SimWarning* wg = find(gb, "HOST_MEMORY_EXCEEDED");
  ct::check(wg != nullptr && wg->message == "This run needs at least 0.1 GB of memory for 125 grid "
                                            "cells; this machine can give one run 0.0 GB." + kTail,
            "budget 1 B reads 0.0 GB", wg ? wg->message : "(none)");
}

void structuralFirst() {
  cryo::PlateSimInput in = cubeRig().plate;
  in.voxelSize = 1e-300;
  in.hostMemoryBudgetBytes = 1;
  const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
  bool saturatedTotal = r.error && r.error->find("2147483648") != std::string::npos;
  for (const cryo::SimWarning& w : r.warnings)
    saturatedTotal = saturatedTotal || w.message.find("2147483648") != std::string::npos;
  ct::check(!r.ok && r.error == std::optional<std::string>("Voxel grid too large") &&
                countCode(r, "GRID_TOO_LARGE") == 1 && countCode(r, "HOST_MEMORY_EXCEEDED") == 0 &&
                !saturatedTotal,
            "voxel 1e-300, budget 1: the structural refusal, no memory refusal",
            r.error.value_or("(no error)"));
}

// Lead ruling 13: a refusal that follows from the design file alone reads the same on every
// machine, so the design's own cap keys are answered before the memory admission.
void capKeysFirst() {
  const auto refusedBy = [](const cryo::PlateSimResult& r, const std::string& code,
                            const std::string& error) {
    return !r.ok && r.error == std::optional<std::string>(error) && countCode(r, code) == 1 &&
           countCode(r, "HOST_MEMORY_EXCEEDED") == 0;
  };
  {  // an explicit total key below the grid: GRID_TOO_LARGE, not the memory refusal
    cryo::PlateSimInput in = cubeRig().plate;
    in.maxTotalCells = 124;
    in.hostMemoryBudgetBytes = 1;
    const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
    ct::check(refusedBy(r, "GRID_TOO_LARGE", "Voxel grid too large"),
              "ruling 13: total key below the grid, budget 1: GRID_TOO_LARGE, no memory refusal",
              r.error.value_or("(admitted)"));
    ct::check(!cp::hostMemoryStageARefusal(in).has_value(),
              "ruling 13: the app boundary's stage A leaves a total key below the grid to voxelize");
    in.hostMemoryBudgetBytes.reset();
    const cryo::PlateSimResult none = cp::simulatePlate(in, std::nullopt);
    ct::check(sameResult(r, none), "ruling 13: the cap refusal is the same bytes with no budget");
  }
  {  // a total key at the grid still meets the memory admission
    cryo::PlateSimInput in = cubeRig().plate;
    in.maxTotalCells = 125;
    in.hostMemoryBudgetBytes = 1;
    const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
    const cryo::SimWarning* w = find(r, "HOST_MEMORY_EXCEEDED");
    ct::check(!r.ok && countCode(r, "HOST_MEMORY_EXCEEDED") == 1 && countCode(r, "GRID_TOO_LARGE") == 0 &&
                  w != nullptr && w->message.rfind("This run needs at least ", 0) == 0,
              "ruling 13: a total key at the grid, budget 1: stage A's memory refusal",
              w ? w->message : r.error.value_or("(admitted)"));
  }
  {  // a total key past the structural ceiling: GRID_CAP_UNSUPPORTED
    cryo::PlateSimInput in = cubeRig().plate;
    in.maxTotalCells = cp::MAX_STRUCTURAL_CELLS + 1;
    in.hostMemoryBudgetBytes = 1;
    const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
    ct::check(refusedBy(r, "GRID_CAP_UNSUPPORTED", "Grid cell cap exceeds structural limit"),
              "ruling 13: total key past the ceiling, budget 1: GRID_CAP_UNSUPPORTED",
              r.error.value_or("(admitted)"));
  }
  {  // a solid key past the structural ceiling: GRID_CAP_UNSUPPORTED
    cryo::PlateSimInput in = cubeRig().plate;
    in.maxSolidCells = cp::MAX_STRUCTURAL_CELLS + 1;
    in.hostMemoryBudgetBytes = 1;
    const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
    ct::check(refusedBy(r, "GRID_CAP_UNSUPPORTED", "Solid cell cap exceeds structural limit"),
              "ruling 13: solid key past the ceiling, budget 1: GRID_CAP_UNSUPPORTED",
              r.error.value_or("(admitted)"));
  }
  {  // a solid key below the solid count, budget past stage A: TOO_MANY_SOLID_CELLS before stage B
    cryo::PlateSimInput in = cubeRig().plate;
    in.maxSolidCells = 124;
    in.hostMemoryBudgetBytes = mem::uniformHostLowerBound(125);
    const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
    ct::check(refusedBy(r, "TOO_MANY_SOLID_CELLS", "Too many solid voxels"),
              "ruling 13: solid key below the count: TOO_MANY_SOLID_CELLS before stage B",
              r.error.value_or("(admitted)"));
  }
  {  // an augmentation's cap refusal comes before its memory refusal
    cryo::PlateSimInput tall = bodyRig(0.1);
    const cp::VoxelizeOutcome vox = cp::voxelize(tall.mesh, tall.voxelSize);
    const auto t0 = static_cast<std::uint64_t>(vox.grid.nx) * static_cast<std::uint64_t>(vox.grid.ny) *
                    static_cast<std::uint64_t>(vox.grid.nz);
    tall.maxTotalCells = static_cast<int64_t>(t0);  // admits the plate, not the 100 mm body
    tall.hostMemoryBudgetBytes = mem::uniformHostBytes(t0, static_cast<std::uint64_t>(vox.solidCount));
    const cryo::PlateSimResult r = cp::simulatePlate(tall, std::nullopt);
    ct::check(!r.ok && countCode(r, "GRID_CAP_EXCEEDED_AFTER_AUGMENT") == 1 &&
                  countCode(r, "HOST_MEMORY_EXCEEDED") == 0,
              "ruling 13: tall body over its total key: the augmentation cap refusal, no memory refusal",
              r.error.value_or("(admitted)"));
  }
}

// The IHS branch of preparePlate: the augmentation's admission total and stage B after it.
void ihsAugmentation() {
  cryo::PlateSimInput in;
  in.mesh = cp::generateWaterblockMesh(0.02, 0.02, 0.006, 0.004, 0.002, 0.018, 0.002, 0.004);
  in.voxelSize = 1e-3;
  in.material = cryo::PlateMaterial{"Copper", 390.0};
  in.hCoolant = 10000.0;
  in.Tcoolant = 300.0;
  in.wettedMode = cryo::WettedMode::InternalChannels;
  in.ihsBlock = cryo::IhsBlockSpec{0.004, 0.004, 0.012, 0.012, 100.0};  // 100 layers at 1 mm
  in.load.sources.push_back(cryo::HeatSourceRect{0.007, 0.007, 0.006, 0.006, 50.0, std::string("die")});
  const cp::VoxelizeOutcome vox = cp::voxelize(in.mesh, in.voxelSize);
  const auto t0 = static_cast<std::uint64_t>(vox.grid.nx) * static_cast<std::uint64_t>(vox.grid.ny) *
                  static_cast<std::uint64_t>(vox.grid.nz);
  const auto s0 = static_cast<std::uint64_t>(vox.solidCount);
  const std::uint64_t ta = static_cast<std::uint64_t>(vox.grid.nx) *
                           static_cast<std::uint64_t>(vox.grid.ny) *
                           (static_cast<std::uint64_t>(vox.grid.nz) + 100);
  const cryo::PlateSimResult free = cp::simulatePlate(in, std::nullopt);
  const std::uint64_t sa = solidOf(free);
  ct::check(free.ok && totalOf(free) == ta && sa > s0, "IHS rig: the slab augments the grid",
            free.error.value_or(std::to_string(totalOf(free))));
  ct::check(mem::uniformHostBytes(t0, s0) < mem::uniformHostLowerBound(ta) - 1,
            "IHS rig: the plate alone fits a budget below the augmented lower bound");

  in.hostMemoryBudgetBytes = mem::uniformHostLowerBound(ta) - 1;
  const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
  const cryo::SimWarning* w = find(r, "HOST_MEMORY_EXCEEDED");
  ct::check(!r.ok && r.grid.nx == 0 && countCode(r, "HOST_MEMORY_EXCEEDED") == 1 && w != nullptr &&
                w->message == "This run needs at least 0.1 GB of memory for " + std::to_string(ta) +
                                  " grid cells; this machine can give one run 0.1 GB." + kTail,
            "IHS rig: the augmentation refuses with the stage-A text for its total",
            w ? w->message : r.error.value_or("(admitted)"));

  in.hostMemoryBudgetBytes = mem::uniformHostBytes(ta, sa) - 1;
  const cryo::PlateSimResult rb = cp::simulatePlate(in, std::nullopt);
  const cryo::SimWarning* wb = find(rb, "HOST_MEMORY_EXCEEDED");
  ct::check(!rb.ok && rb.grid.nx == 0 && wb != nullptr &&
                wb->message == "This run needs about 0.1 GB of memory (" + std::to_string(ta) +
                                   " grid cells, " + std::to_string(sa) +
                                   " solid); this machine can give one run 0.1 GB." + kTail,
            "IHS rig: stage B after the augmentation refuses, naming the augmented counts",
            wb ? wb->message : rb.error.value_or("(admitted)"));

  in.hostMemoryBudgetBytes = mem::uniformHostBytes(ta, sa);
  ct::check(sameResult(cp::simulatePlate(in, std::nullopt), free),
            "IHS rig: budget = augmented estimate is byte-identical to no budget");

  // Lead ruling 13: a total key that admits the plate but not the slab gives the augmentation's
  // cap refusal before its memory refusal.
  in.maxTotalCells = static_cast<int64_t>(t0);
  in.hostMemoryBudgetBytes = mem::uniformHostBytes(t0, s0);
  const cryo::PlateSimResult rc = cp::simulatePlate(in, std::nullopt);
  ct::check(!rc.ok && countCode(rc, "GRID_CAP_EXCEEDED_AFTER_AUGMENT") == 1 &&
                countCode(rc, "HOST_MEMORY_EXCEEDED") == 0,
            "ruling 13: IHS slab over its total key: the augmentation cap refusal, no memory refusal",
            rc.error.value_or("(admitted)"));
}

void augmentation() {
  // Pre-augmentation counts, from the plate mesh alone.
  const cryo::PlateSimInput small = bodyRig(0.003);
  const cp::VoxelizeOutcome vox = cp::voxelize(small.mesh, small.voxelSize);
  const auto t0 = static_cast<std::uint64_t>(vox.grid.nx) * static_cast<std::uint64_t>(vox.grid.ny) *
                  static_cast<std::uint64_t>(vox.grid.nz);
  const auto s0 = static_cast<std::uint64_t>(vox.solidCount);
  const cryo::PlateSimResult free = cp::simulatePlate(small, std::nullopt);
  const std::uint64_t ta = totalOf(free), sa = solidOf(free);
  ct::check(free.ok && ta > t0 && sa > s0, "body rig: the body augments the grid");

  // Stage B after the augmentation: the plate alone fits, the augmented grid does not.
  cryo::PlateSimInput in = small;
  in.hostMemoryBudgetBytes = mem::uniformHostBytes(ta, sa) - 1;
  ct::check(mem::uniformHostBytes(t0, s0) <= *in.hostMemoryBudgetBytes &&
                mem::uniformHostLowerBound(ta) <= *in.hostMemoryBudgetBytes,
            "body rig: the budget admits the plate and the augmented lower bound");
  const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
  const cryo::SimWarning* w = find(r, "HOST_MEMORY_EXCEEDED");
  const std::string expected = "This run needs about 0.1 GB of memory (" + std::to_string(ta) +
                               " grid cells, " + std::to_string(sa) +
                               " solid); this machine can give one run 0.1 GB." + kTail;
  ct::check(!r.ok && r.grid.nx == 0 && w != nullptr && w->message == expected,
            "body rig: refused after augmentation, naming the augmented total",
            w ? w->message : r.error.value_or("(admitted)"));
  in.hostMemoryBudgetBytes = mem::uniformHostBytes(ta, sa);
  ct::check(sameResult(cp::simulatePlate(in, std::nullopt), free),
            "body rig: budget = augmented estimate is byte-identical to no budget");

  // The augmentation's admission total: a 100 mm body whose grid's lower bound alone is over.
  cryo::PlateSimInput tall = bodyRig(0.1);
  const std::uint64_t tallTotal = static_cast<std::uint64_t>(vox.grid.nx) *
                                  static_cast<std::uint64_t>(vox.grid.ny) *
                                  (static_cast<std::uint64_t>(vox.grid.nz) + 100);
  tall.hostMemoryBudgetBytes = mem::uniformHostBytes(t0, s0);
  ct::check(mem::uniformHostLowerBound(tallTotal) > *tall.hostMemoryBudgetBytes,
            "tall body: its augmented lower bound is over the budget");
  const cryo::PlateSimResult rt = cp::simulatePlate(tall, std::nullopt);
  const cryo::SimWarning* wt = find(rt, "HOST_MEMORY_EXCEEDED");
  ct::check(!rt.ok && rt.grid.nx == 0 && countCode(rt, "GRID_CAP_EXCEEDED_AFTER_AUGMENT") == 0 &&
                wt != nullptr &&
                wt->message == "This run needs at least 0.1 GB of memory for " +
                                   std::to_string(tallTotal) +
                                   " grid cells; this machine can give one run 0.1 GB." + kTail,
            "tall body: the augmentation refuses with the stage-A text for its total",
            wt ? wt->message : rt.error.value_or("(admitted)"));
}

void transient() {
  const cp::TransientInput rig = cubeRig();
  cp::TransientSpec spec;
  spec.durationS = 1.0;
  spec.step.dtMaxS = 0.25;
  const std::uint64_t steady = mem::uniformHostBytes(125, 125);
  const std::uint64_t march = steady + mem::transientExtraBytes(125, cp::kTransientDefaultFrameBudgetBytes);

  cp::TransientInput in = rig;
  in.plate.hostMemoryBudgetBytes = steady;
  ct::check(cp::simulatePlate(in.plate, std::nullopt).ok, "transient rig: the steady run is admitted");
  const cp::TransientResult r = cp::runTransient(in, spec);
  bool marchText = false;
  for (const cryo::SimWarning& w : r.warnings)
    marchText = marchText || (w.code == "HOST_MEMORY_EXCEEDED" &&
                              w.message.rfind("This time march needs at least 0.6 GB of memory for "
                                              "125 grid cells; this machine can give one run 0.1 GB.",
                                              0) == 0);
  ct::check(!r.ok && r.error == std::optional<std::string>("Not enough memory for this run") && marchText,
            "transient rig: the march is refused with the time-march text", r.error.value_or("(admitted)"));

  in.plate.hostMemoryBudgetBytes = march;
  const cp::TransientResult admitted = cp::runTransient(in, spec);
  const cp::TransientResult freeRun = cp::runTransient(rig, spec);
  ct::check(admitted.ok && freeRun.ok && admitted.peakTjK == freeRun.peakTjK &&
                admitted.keyframes.size() == freeRun.keyframes.size(),
            "transient rig: budget = march estimate admits the march as with no budget");
  in.plate.hostMemoryBudgetBytes = march - 1;
  ct::check(!cp::runTransient(in, spec).ok, "transient rig: one byte under the march estimate refuses");
}

void retainedAndHeadroom() {
  cryo::PlateSimInput in = cubeRig().plate;
  const std::uint64_t need = mem::uniformHostBytes(125, 125);
  const std::uint64_t retained = 1'000'000;
  const cryo::PlateSimResult free = cp::simulatePlate(in, std::nullopt);

  {  // need <= budget < need + retained: released once, headroom = budget - need
    SpyBackend spy(retained);
    in.hostMemoryBudgetBytes = need + retained - 1;
    const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt, &spy);
    ct::check(r.ok && sameResult(r, free), "spy: the run is admitted with the same bytes");
    ct::check(spy.releases == 1, "spy: retained state in the way is released once",
              std::to_string(spy.releases));
    ct::check(spy.headrooms.size() == 1 &&
                  spy.headrooms[0] == std::optional<std::uint64_t>(retained - 1),
              "spy: the headroom is budget - need");
  }
  {  // need + retained <= budget: nothing released
    SpyBackend spy(retained);
    in.hostMemoryBudgetBytes = need + retained;
    cp::simulatePlate(in, std::nullopt, &spy);
    ct::check(spy.releases == 0, "spy: retained state that fits is kept", std::to_string(spy.releases));
    ct::check(spy.headrooms.size() == 1 && spy.headrooms[0] == std::optional<std::uint64_t>(retained),
              "spy: the headroom is budget - need (kept case)");
  }
  {  // no budget: no headroom, nothing released
    SpyBackend spy(retained);
    in.hostMemoryBudgetBytes.reset();
    cp::simulatePlate(in, std::nullopt, &spy);
    ct::check(spy.releases == 0 && spy.headrooms.size() == 1 && !spy.headrooms[0].has_value(),
              "spy: no budget gives no headroom");
  }
  {  // a transient also sets the headroom, after its extras
    SpyBackend spy(0);
    cp::TransientInput rig = cubeRig();
    const std::uint64_t march = need + mem::transientExtraBytes(125, cp::kTransientDefaultFrameBudgetBytes);
    rig.plate.hostMemoryBudgetBytes = march + 7;
    cp::TransientSpec spec;
    spec.durationS = 1.0;
    spec.step.dtMaxS = 0.25;
    const cp::TransientResult r = cp::runTransient(rig, spec, {}, std::nullopt, &spy);
    ct::check(r.ok && !spy.headrooms.empty() && spy.headrooms[0] == std::optional<std::uint64_t>(7),
              "spy: the march's headroom is budget - (steady + extras)");
  }
  {  // the CPU backend's own retained state: reported, released, and rebuilt with the same bytes
    const std::unique_ptr<cc::ConductionBackend> cpu = cc::makeConductionBackend(cc::BackendPreference::Cpu);
    in.hostMemoryBudgetBytes.reset();
    ct::check(cpu->retainedHostBytes() == 0, "cpu: nothing retained before a solve");
    const cryo::PlateSimResult first = cp::simulatePlate(in, std::nullopt, cpu.get());
    const std::uint64_t held = cpu->retainedHostBytes();
    // n = T = 125: the PCG workspace (5 x 8 B per unknown) and the topology cache (the 24 B
    // neighbour table, 8 B rank and 1 B degree per unknown, the 4 B active map and the 1 B mask
    // per cell) are both counted.
    ct::check(held >= (5 * 8 + 24 + 8 + 1) * 125 + (4 + 1) * 125,
              "cpu: the workspace and the topology cache are retained after a solve",
              std::to_string(held));
    cpu->releaseRetained();
    ct::check(cpu->retainedHostBytes() == 0, "cpu: releaseRetained frees them");
    const cryo::PlateSimResult second = cp::simulatePlate(in, std::nullopt, cpu.get());
    ct::check(sameResult(first, second) && sameResult(first, free) && cpu->retainedHostBytes() == held,
              "cpu: a solve after the release has the same bytes and retains the same state");
  }
}

void solveForFirstProbe() {
  cryo::PlateSimInput in = cubeRig().plate;
  in.solveFor = cryo::SolveForSpec{"block", 350.0};
  in.hostMemoryBudgetBytes = 1;
  SpyBackend spy(0);
  const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt, &spy);
  ct::check(!r.ok && countCode(r, "HOST_MEMORY_EXCEEDED") == 1 &&
                r.error == std::optional<std::string>("Not enough memory for this run"),
            "solve-for: refused for memory", r.error.value_or("(admitted)"));
  ct::check(spy.solves == 0, "solve-for: no probe reaches the solver", std::to_string(spy.solves));
  ct::check(r.solveForResult && r.solveForResult->solves == 2 && !r.solveForResult->converged,
            "solve-for: the first probe refuses (one probe, then the forward report)",
            r.solveForResult ? std::to_string(r.solveForResult->solves) : "(no solveForResult)");
}

}  // namespace

int main() {
  steadyStages();
  structuralFirst();
  capKeysFirst();
  ihsAugmentation();
  augmentation();
  transient();
  retainedAndHeadroom();
  solveForFirstProbe();
  return ct::exitCode();
}
