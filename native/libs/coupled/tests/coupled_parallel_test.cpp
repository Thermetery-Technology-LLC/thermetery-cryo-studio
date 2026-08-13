// ============================================================================================
// coupled_parallel_test — v0.7.2 (Lane C) PARALLEL-STAGE-1 EQUIVALENCE gate.
//
// runCoupledPlate gained an optional second property backend (`auxProps`): when present, the two
// stage-1 searches — the loop-capacity ceiling and the turndown floor — run CONCURRENTLY, the
// capacity search on the caller's primary backend and the turndown search on a memo of its own over
// the aux backend. This test is the proof obligation for that change: the SAME coupled solve-for,
// run SEQUENTIALLY (auxProps = null) and in PARALLEL (auxProps = a second makeCoolPropBackend()),
// must produce IDENTICAL results — not "within tolerance", identical, down to the f32 temperature
// field, the warning list including message text, and every solveForResult field.
//
// WHY IT MUST HOLD (the claim being gated). Both searches are pure boolean searches over
// cycleFeasible(solveSystem(withImposedLoad(spec, Q), props)), a deterministic function of (spec, Q).
// The property layer between them is a memo over a memo — invisible to results by construction —
// and the CoolProp backend beneath it is history-independent (which coupled::coupled case (c)
// already gates in the other direction, by polluting one backend with a maximally divergent solve
// between two runs). Splitting the two searches onto two backends therefore changes only WHICH
// cache absorbs which call. If any of that were false, this test is where it shows up.
//
// EACH MEASURED RUN GETS FRESH BACKENDS. That makes the comparison the strongest available form —
// identical answers from cold caches on both sides, rather than the parallel run inheriting the
// sequential run's warm state — and it makes the printed wall times comparable rather than the
// second run merely benefiting from the first.
//
// The cases are the SAME coupled-* rigs coupled::coupled_golden owns (loop-limited cascade,
// junction-bound single-stage, infeasible-at-zero, and the two sole-source rigs), so the equivalence
// is gated across every stage-1 shape the ledger covers: a bounded ceiling and an unbounded one, a
// turndown floor that expands down to the guard and one that brackets immediately.
//
// It also PRINTS its own wall clock per case ([coupled-parallel-timing]) — the only place the
// sequential-vs-parallel stage-1 speedup is measurable, since the headless CLI stays sequential by
// design (a null aux) so the byte-determinism CLI gate keeps covering the sequential path.
// CoolProp label. std::chrono is fine here: the determinism grep-guard scans libs/coupled/src only.
// ============================================================================================
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/coupled/coupled.hpp"
#include "cryo/plate/sample.hpp"  // generateSamplePlate
#include "cryo/props.hpp"         // makeCoolPropBackend
#include "cryo/types.hpp"
#include "golden.hpp"         // cryo::testing::{systemCaseIdsForGate, loadSystemCase, check}
#include "json_adapters.hpp"  // cryo_core: SystemSpec ADL parse (via cryo_core PUBLIC include)

using nlohmann::json;
namespace ct = cryo::testing;
namespace cp = cryo::plate;

namespace {

cryo::WettedMode parseWettedMode(const std::string& s) {
  if (s == "internalChannels") return cryo::WettedMode::InternalChannels;
  if (s == "allExceptBase") return cryo::WettedMode::AllExceptBase;
  if (s == "floodedPool") return cryo::WettedMode::FloodedPool;
  throw std::runtime_error("unknown wettedMode " + s);
}

// The coupled case's `plate` block → PlateSimInput. Field-for-field with coupled_golden_test's
// buildPlateInput (each native test parses the case fields explicitly — the ledger convention); the
// coupled module overrides `flooded` per candidate, so the seed table is never built here.
cryo::PlateSimInput buildPlateInput(const json& in) {
  cryo::PlateSimInput input;
  const std::string generator = in.value("generator", std::string("samplePlate"));
  if (generator == "samplePlate") input.mesh = cp::generateSamplePlate();
  else throw std::runtime_error("coupled_parallel_test: unsupported generator '" + generator + "'");
  input.voxelSize = in.at("voxelSize").get<double>();
  input.material.k = in.at("material").at("k").get<double>();
  input.material.name = in.at("material").value("name", std::string());
  input.hCoolant = in.at("hCoolant").get<double>();
  input.Tcoolant = in.at("Tcoolant").get<double>();
  input.wettedMode = parseWettedMode(in.at("wettedMode").get<std::string>());
  input.floodLevel = in.at("floodLevel").get<double>();
  input.floodVaporH = in.at("floodVaporH").get<double>();
  cryo::FloodedPoolSpec fl;  // per-candidate SEED (overridden from the re-solved cold loop).
  fl.refrigerant = in.at("flooded").at("refrigerant").get<std::string>();
  fl.pressure = in.at("flooded").at("pressure").get<double>();
  input.flooded = std::move(fl);
  for (const json& src : in.at("load").at("sources")) {
    cryo::HeatSourceRect r;
    r.x = src.at("x").get<double>();
    r.y = src.at("y").get<double>();
    r.w = src.at("w").get<double>();
    r.d = src.at("d").get<double>();
    r.power = src.at("power").get<double>();
    if (src.contains("label")) r.label = src.at("label").get<std::string>();
    if (src.contains("contactResistance")) r.contactResistance = src.at("contactResistance").get<double>();
    if (src.contains("tim1R")) r.tim1R = src.at("tim1R").get<double>();
    if (src.contains("tim2R")) r.tim2R = src.at("tim2R").get<double>();
    input.load.sources.push_back(r);
  }
  if (in.contains("ihsBlock")) {
    cryo::IhsBlockSpec ib;
    ib.x = in.at("ihsBlock").at("x").get<double>();
    ib.y = in.at("ihsBlock").at("y").get<double>();
    ib.w = in.at("ihsBlock").at("w").get<double>();
    ib.d = in.at("ihsBlock").at("d").get<double>();
    ib.thicknessMm = in.at("ihsBlock").at("thicknessMm").get<double>();
    input.ihsBlock = ib;
  }
  cryo::SolveForSpec sf;
  sf.label = in.at("solveFor").at("label").get<std::string>();
  sf.maxJunctionTemp = in.at("solveFor").at("maxJunctionTemp").get<double>();
  input.solveFor = sf;
  return input;
}

// --------------------------------------------------------------------------------------------
// Exact (bit-level) result comparison. NOT approxEqual — the whole point of this gate is that the
// parallel path is not merely close. NaN compares equal to NaN so void voxels and absent-as-NaN
// scalars do not spuriously fail; every other difference, including a 1-ulp one, fails.
// --------------------------------------------------------------------------------------------
class Diff {
 public:
  bool ok() const { return first_.empty(); }
  const std::string& what() const { return first_; }

  void note(bool same, const std::string& field) {
    if (!same && first_.empty()) first_ = field;
  }
  void num(double a, double b, const std::string& field) {
    note((std::isnan(a) && std::isnan(b)) || a == b, field);
  }
  void num(const std::optional<double>& a, const std::optional<double>& b, const std::string& field) {
    note(a.has_value() == b.has_value(), field + " (presence)");
    if (a.has_value() && b.has_value()) num(*a, *b, field);
  }
  template <typename T>
  void eq(const T& a, const T& b, const std::string& field) {
    note(a == b, field);
  }

 private:
  std::string first_;
};

void diffWarnings(const std::vector<cryo::SimWarning>& a, const std::vector<cryo::SimWarning>& b,
                  Diff& d) {
  d.eq(a.size(), b.size(), "warnings.size");
  const std::size_t n = a.size() < b.size() ? a.size() : b.size();
  for (std::size_t i = 0; i < n; ++i) {
    const std::string at = "warnings[" + std::to_string(i) + "]";
    // Order AND message text, not just the (code, severity) multiset: warning ORDER is an
    // observable of this module (finish() interleaves plate, cycle-envelope and SOLVEFOR_* codes in
    // a pinned order), and a message carries formatted numbers that would expose a moved probe.
    d.eq(a[i].code, b[i].code, at + ".code");
    d.eq(static_cast<int>(a[i].severity), static_cast<int>(b[i].severity), at + ".severity");
    d.eq(a[i].message, b[i].message, at + ".message");
  }
}

void diffSolveFor(const std::optional<cryo::SolveForResult>& a,
                  const std::optional<cryo::SolveForResult>& b, Diff& d) {
  d.note(a.has_value() == b.has_value(), "solveForResult (presence)");
  if (!a.has_value() || !b.has_value()) return;
  d.eq(a->label, b->label, "solveForResult.label");
  d.eq(a->method, b->method, "solveForResult.method");
  d.eq(a->solves, b->solves, "solveForResult.solves");
  d.eq(a->converged, b->converged, "solveForResult.converged");
  d.num(a->allowablePower, b->allowablePower, "solveForResult.allowablePower");
  d.num(a->achievedJunctionTemp, b->achievedJunctionTemp, "solveForResult.achievedJunctionTemp");
  d.eq(a->bindingConstraint, b->bindingConstraint, "solveForResult.bindingConstraint");
  d.note(a->loop.has_value() == b->loop.has_value(), "solveForResult.loop (presence)");
  if (!a->loop.has_value() || !b->loop.has_value()) return;
  // The two stage-1 answers themselves: capacity is the capacity search's output, turndownFloor the
  // turndown search's — i.e. exactly the two numbers this change moved onto separate threads.
  d.num(a->loop->poolPressure, b->loop->poolPressure, "loop.poolPressure");
  d.num(a->loop->poolTemp, b->loop->poolTemp, "loop.poolTemp");
  d.num(a->loop->cycleResidual, b->loop->cycleResidual, "loop.cycleResidual");
  d.eq(a->loop->cycleConverged, b->loop->cycleConverged, "loop.cycleConverged");
  d.num(a->loop->capacity, b->loop->capacity, "loop.capacity");
  d.num(a->loop->turndownFloor, b->loop->turndownFloor, "loop.turndownFloor");
}

std::string resultDiff(const cryo::PlateSimResult& a, const cryo::PlateSimResult& b) {
  Diff d;
  d.eq(a.ok, b.ok, "ok");
  d.eq(a.error, b.error, "error");
  d.eq(a.grid.nx, b.grid.nx, "grid.nx");
  d.eq(a.grid.ny, b.grid.ny, "grid.ny");
  d.eq(a.grid.nz, b.grid.nz, "grid.nz");
  d.num(a.grid.dx, b.grid.dx, "grid.dx");
  for (int i = 0; i < 3; ++i)
    d.num(a.grid.origin[static_cast<std::size_t>(i)], b.grid.origin[static_cast<std::size_t>(i)],
          "grid.origin[" + std::to_string(i) + "]");
  d.eq(a.solid, b.solid, "solid");
  // The published f32 temperature field, bit for bit — the broadest single discriminator there is.
  d.eq(a.T.size(), b.T.size(), "T.size");
  d.note(ct::bitEqualF32(a.T, b.T), "T (field)");
  d.num(a.Tmax, b.Tmax, "Tmax");
  for (int i = 0; i < 3; ++i)
    d.num(a.TmaxLocation[static_cast<std::size_t>(i)], b.TmaxLocation[static_cast<std::size_t>(i)],
          "TmaxLocation[" + std::to_string(i) + "]");
  d.num(a.TbaseAvg, b.TbaseAvg, "TbaseAvg");
  d.num(a.Rjc, b.Rjc, "Rjc");
  d.num(a.totalPower, b.totalPower, "totalPower");
  d.num(a.wettedArea, b.wettedArea, "wettedArea");
  d.num(a.energyBalance.Qin, b.energyBalance.Qin, "energyBalance.Qin");
  d.num(a.energyBalance.Qout, b.energyBalance.Qout, "energyBalance.Qout");
  d.num(a.energyBalance.relError, b.energyBalance.relError, "energyBalance.relError");
  d.eq(a.iterations, b.iterations, "iterations");
  d.num(a.residual, b.residual, "residual");
  diffWarnings(a.warnings, b.warnings, d);
  diffSolveFor(a.solveForResult, b.solveForResult, d);
  d.note(a.flooded.has_value() == b.flooded.has_value(), "flooded (presence)");
  if (a.flooded.has_value() && b.flooded.has_value()) {
    d.num(a.flooded->levelFraction, b.flooded->levelFraction, "flooded.levelFraction");
    d.num(a.flooded->levelHeightM, b.flooded->levelHeightM, "flooded.levelHeightM");
    d.num(a.flooded->swellFraction, b.flooded->swellFraction, "flooded.swellFraction");
    d.num(a.flooded->liquidMassKg, b.flooded->liquidMassKg, "flooded.liquidMassKg");
    d.num(a.flooded->vaporMassKg, b.flooded->vaporMassKg, "flooded.vaporMassKg");
    d.num(a.flooded->chfRatio, b.flooded->chfRatio, "flooded.chfRatio");
    d.eq(a.flooded->outerIterations, b.flooded->outerIterations, "flooded.outerIterations");
    d.eq(a.flooded->converged, b.flooded->converged, "flooded.converged");
  }
  d.note(a.forwardLoop.has_value() == b.forwardLoop.has_value(), "forwardLoop (presence)");
  d.note(a.provenance.has_value() == b.provenance.has_value(), "provenance (presence)");
  if (a.provenance.has_value() && b.provenance.has_value()) {
    d.eq(a.provenance->engineVersion, b.provenance->engineVersion, "provenance.engineVersion");
    d.eq(a.provenance->coupledEngineVersion, b.provenance->coupledEngineVersion,
         "provenance.coupledEngineVersion");
    d.eq(a.provenance->precisionF64, b.provenance->precisionF64, "provenance.precisionF64");
    d.eq(a.provenance->deterministicByte, b.provenance->deterministicByte,
         "provenance.deterministicByte");
  }
  return d.ok() ? std::string() : d.what();
}

double secondsSince(const std::chrono::steady_clock::time_point& t0) {
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

void runCase(const std::string& caseId) {
  const json caseDoc = ct::loadSystemCase(caseId);
  const json& in = caseDoc.at("input");

  cryo::coupled::CoupledPlateArgs args;
  args.input = buildPlateInput(in.at("plate"));
  args.cycleSpec = in.at("cycleSpec").get<cryo::SystemSpec>();
  if (in.contains("commandedChargeKg")) args.commandedChargeKg = in.at("commandedChargeKg").get<double>();

  // --- SEQUENTIAL: aux absent ⇒ the pre-Lane-C stage 1, one property path, one thread ---------
  std::unique_ptr<cryo::PropsAPI> seqProps = cryo::makeCoolPropBackend();
  const auto seqStart = std::chrono::steady_clock::now();
  const cryo::PlateSimResult seq = cryo::coupled::runCoupledPlate(args, *seqProps);
  const double seqSec = secondsSince(seqStart);

  // --- PARALLEL: a second, DISTINCT backend ⇒ the turndown search runs on its own thread ------
  // Fresh primary too, so both measured runs start from equally cold CoolProp caches.
  std::unique_ptr<cryo::PropsAPI> parProps = cryo::makeCoolPropBackend();
  std::unique_ptr<cryo::PropsAPI> parAux = cryo::makeCoolPropBackend();
  ct::check(parProps.get() != parAux.get(), caseId + ": aux backend is a distinct instance");
  const auto parStart = std::chrono::steady_clock::now();
  const cryo::PlateSimResult par =
      cryo::coupled::runCoupledPlate(args, *parProps, nullptr, {}, parAux.get());
  const double parSec = secondsSince(parStart);

  const std::string diff = resultDiff(seq, par);
  ct::check(diff.empty(), caseId + ": parallel stage 1 == sequential stage 1 (exact)",
            diff.empty() ? "" : "first differing field: " + diff);

  // Sanity: the run actually took the two-stage solve-for path this gate is about (a case that
  // degraded to a forward run would compare two trivially-equal results and prove nothing).
  ct::check(seq.solveForResult.has_value() && seq.solveForResult->loop.has_value() &&
                seq.solveForResult->loop->turndownFloor.has_value(),
            caseId + ": exercised stage 1 (loop readout carries a turndown floor)");

  std::printf("[coupled-parallel-timing] %-46s sequential %7.2f s | parallel %7.2f s | %+6.1f %% | "
              "solves %d | capacity %.4f | turndown %.4f\n",
              caseId.c_str(), seqSec, parSec, 100.0 * (parSec - seqSec) / (seqSec > 0 ? seqSec : 1),
              seq.solveForResult.has_value() ? seq.solveForResult->solves : -1,
              seq.solveForResult.has_value() && seq.solveForResult->loop.has_value()
                  ? seq.solveForResult->loop->capacity.value_or(std::nan(""))
                  : std::nan(""),
              seq.solveForResult.has_value() && seq.solveForResult->loop.has_value()
                  ? seq.solveForResult->loop->turndownFloor.value_or(std::nan(""))
                  : std::nan(""));
  std::fflush(stdout);
}

}  // namespace

int main() {
  const std::vector<std::string> cases = ct::systemCaseIdsForGate("coupled::coupled_golden");
  ct::check(!cases.empty(), "coupled_parallel: at least one coupled case to run");
  for (const std::string& caseId : cases) runCase(caseId);
  return ct::exitCode();
}
