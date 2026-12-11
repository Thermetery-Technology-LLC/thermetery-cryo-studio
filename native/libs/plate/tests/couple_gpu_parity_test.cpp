// ============================================================================================
// couple_gpu_parity_test — N4.3 (b)+(c): the coupled steady-CHT solve on the GPU-f64 conduction
// backend vs the CPU-f64 backend, cross-backend toleranced (NEVER byte — the GPU CG iteration
// counts are chunk-quantized, so the per-outer trajectory legitimately differs; the converged
// fixed point must still agree).
//
// Gate (design Gate C2): GPU-vs-CPU |ΔT|∞ ≤ 1e-3 K AND duty/ṁ/dP ≤ 0.05% rel; both ok; outer
// count within ±1. Label "gpu" — runs LOCALLY on the dev GPU (never CI); a committed report
// captures the numbers. Skips (does NOT fail) if no shaderFloat64 device is reachable.
//
// One Vulkan context per process: a single GPU backend is created once and reused for every
// solve; the CPU comparison run uses couple's internal CPU backend (no Vulkan).
// ============================================================================================
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/plate/channels/couple.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/voxelize.hpp"
#include "faces.hpp"
#include "golden.hpp"

using nlohmann::json;
namespace ct = cryo::testing;
namespace cp = cryo::plate;
namespace cc = cryo::conduction;

namespace {

cryo::PortRegion parsePortRegion(const json& r) {
  if (r.at("shape").get<std::string>() == "sphere") {
    cryo::PortSphere s;
    const auto c = ct::loadF64Array(r.at("center"));
    s.center = {c[0], c[1], c[2]};
    s.radius = r.at("radius").get<double>();
    return s;
  }
  cryo::PortBox b;
  const auto mn = ct::loadF64Array(r.at("min"));
  const auto mx = ct::loadF64Array(r.at("max"));
  b.min = {mn[0], mn[1], mn[2]};
  b.max = {mx[0], mx[1], mx[2]};
  return b;
}

cryo::SatTable parseSatTable(const json& t) {
  cryo::SatTable s;
  s.fluid = t.at("fluid").get<std::string>();
  s.Pcrit = t.at("Pcrit").get<double>();
  s.Tcrit = t.at("Tcrit").get<double>();
  s.molarMass = t.at("molarMass").get<double>();
  s.P = ct::loadF64Array(t.at("P"));
  s.Tbubble = ct::loadF64Array(t.at("Tbubble"));
  s.Tdew = ct::loadF64Array(t.at("Tdew"));
  s.hF = ct::loadF64Array(t.at("hF"));
  s.hG = ct::loadF64Array(t.at("hG"));
  s.rhoF = ct::loadF64Array(t.at("rhoF"));
  s.rhoG = ct::loadF64Array(t.at("rhoG"));
  s.muF = ct::loadF64Array(t.at("muF"));
  s.muG = ct::loadF64Array(t.at("muG"));
  s.kF = ct::loadF64Array(t.at("kF"));
  s.kG = ct::loadF64Array(t.at("kG"));
  s.cpF = ct::loadF64Array(t.at("cpF"));
  s.cpG = ct::loadF64Array(t.at("cpG"));
  s.sigma = ct::loadF64Array(t.at("sigma"));
  return s;
}

// Build a CoupleArgs (owning its mesh/grid/table/neumann) from a couple fixture's inputs.
cp::CoupleArgs buildArgs(const json& in) {
  cp::CoupleArgs args;
  cryo::TriangleMesh mesh;
  if (in.value("generator", std::string()) == "samplePlate") {
    mesh = cp::generateSamplePlate();
  } else {
    for (double v : ct::loadF64Array(in.at("meshPositions"))) mesh.positions.push_back(static_cast<float>(v));
  }
  const double voxelSize = in.at("voxelSize").get<double>();
  const cp::VoxelizeOutcome vo = cp::voxelize(mesh, voxelSize);
  args.grid = vo.grid;

  const json& jc = in.at("channels");
  cryo::ChannelFlowSpec spec;
  spec.refrigerant = jc.at("refrigerant").get<std::string>();
  spec.mdotTotal = jc.at("mdotTotal").get<double>();
  spec.inletPressure = jc.at("inletPressure").get<double>();
  spec.inletEnthalpy = jc.at("inletEnthalpy").get<double>();
  spec.inlet = parsePortRegion(jc.at("inlet"));
  spec.outlet = parsePortRegion(jc.at("outlet"));
  if (jc.contains("maxOuterIterations")) spec.maxOuterIterations = jc.at("maxOuterIterations").get<int>();

  args.input.mesh = mesh;
  args.input.voxelSize = voxelSize;
  args.input.material.k = in.at("material").at("k").get<double>();
  args.input.material.name = in.at("material").value("name", std::string());
  args.input.hCoolant = in.at("hCoolant").get<double>();
  args.input.Tcoolant = in.at("Tcoolant").get<double>();
  args.input.wettedMode = cryo::WettedMode::InternalChannels;
  for (const json& src : in.at("load").at("sources")) {
    cryo::HeatSourceRect r;
    r.x = src.at("x").get<double>(); r.y = src.at("y").get<double>();
    r.w = src.at("w").get<double>(); r.d = src.at("d").get<double>();
    r.power = src.at("power").get<double>();
    args.input.load.sources.push_back(r);
  }
  args.input.channels = spec;

  cc::GridView gv{args.grid.nx, args.grid.ny, args.grid.nz, args.grid.dx, &args.grid.solid};
  double appliedPower = 0;
  for (const cryo::HeatSourceRect& r : args.input.load.sources) {
    if (!(r.power >= 0) || !(r.w > 0) || !(r.d > 0)) continue;
    const std::vector<int64_t> cells = cc::findLoadedCells(gv, cc::LoadRect{r.x, r.y, r.w, r.d});
    if (cells.empty()) continue;
    const double perCell = r.power / static_cast<double>(cells.size());
    for (int64_t cell : cells) args.neumann.push_back({cell, perCell});
    appliedPower += r.power;
  }
  args.appliedPower = appliedPower;
  args.table = parseSatTable(in.at("satTable"));
  return args;
}

double maxAbsDT(const std::vector<double>& a, const std::vector<double>& b) {
  double m = 0;
  const std::size_t n = std::min(a.size(), b.size());
  for (std::size_t i = 0; i < n; ++i) {
    // Shared void (NaN on both) agrees and is skipped. A cell finite on one
    // backend and NaN on the other is a real divergence: fail closed rather than
    // let std::max(m, NaN) silently drop it (NaN breaks the compare). Mirrors the
    // TS absErr discipline in src/engine/validation/parity.ts.
    if (std::isnan(a[i]) && std::isnan(b[i])) continue;
    if (std::isnan(a[i]) || std::isnan(b[i])) return std::numeric_limits<double>::infinity();
    m = std::max(m, std::abs(a[i] - b[i]));
  }
  return m;
}
// Fail-closed relative error: an asymmetric NaN (finite vs NaN) returns Infinity
// so the gate trips (|a-e|/... would be NaN and get masked by std::max); both-NaN
// agrees (0). Mirrors TS relErr in src/engine/validation/parity.ts.
double relErr(double a, double e) {
  const bool an = std::isnan(a), en = std::isnan(e);
  if (an != en) return std::numeric_limits<double>::infinity();
  if (an) return 0.0;
  return std::abs(a - e) / std::max(1e-30, std::abs(e));
}

}  // namespace

int main() {
  // One GPU backend for the whole process (one Vulkan context).
  auto gpu = cc::makeConductionBackend(cc::BackendPreference::Gpu);
  if (std::string(gpu->kind()) != "gpu") {
    std::printf("SKIP couple_gpu_parity: no GPU-f64 backend (%s)\n", gpu->fallbackReason().c_str());
    return 125;  // CTest must report unavailable hardware as skipped, never passed.
  }
  std::printf("couple GPU-vs-CPU cross-backend parity (%s) — gate |dT|inf<=1e-3 K, duty/mdot/dP<=5e-4 rel\n",
              gpu->describe().c_str());

  const double DT_GATE = 1e-3, REL_GATE = 5e-4;

  const std::vector<std::string> ids = ct::listModuleCaseIds("couple");
  ct::check(ids.size() >= 2, "couple: >= 2 golden cases required", "found " + std::to_string(ids.size()));

  for (const std::string& id : ids) {
    cp::CoupleArgs args = buildArgs(ct::loadModuleCase("couple", id).at("inputs"));

    args.backend = gpu.get();
    const cp::CoupleOutcome og = cp::runCoupledChannels(args);
    const cp::CoupleOutcome og2 = cp::runCoupledChannels(args);  // GPU self-rerun (same device)
    args.backend = nullptr;  // couple builds its own CPU backend
    const cp::CoupleOutcome oc = cp::runCoupledChannels(args);

    ct::check(og.ok && oc.ok, id + ": both backends ok");
    if (!(og.ok && oc.ok)) continue;

    // GPU same-device byte-determinism: fixed-shape no-atomics CG reductions ⇒ the whole coupled
    // solve reproduces itself bit-for-bit on rerun (design §3.3 per-backend byte gate).
    ct::check(ct::bitEqualF64(og.sol.T, og2.sol.T), id + ": GPU self-rerun byte-identical");

    const double dT = maxAbsDT(og.sol.T, oc.sol.T);
    const double dutyRel = relErr(og.channels.duty, oc.channels.duty);
    double mdotRel = 0, dPRel = 0;
    const std::size_t nch = std::min(og.channels.channels.size(), oc.channels.channels.size());
    for (std::size_t i = 0; i < nch; ++i) {
      mdotRel = std::max(mdotRel, relErr(og.channels.channels[i].mdot, oc.channels.channels[i].mdot));
      dPRel = std::max(dPRel, relErr(og.channels.channels[i].dP, oc.channels.channels[i].dP));
    }
    const int outerDelta = std::abs(og.channels.outerIterations - oc.channels.outerIterations);

    // headroom = how much of the |dT|inf gate is still unspent. The MG design's flip criterion
    // (3) is stated on this number (>= 1.5x on every case), so it is PRINTED, not derived by a
    // reader doing division — the validation report copies these lines verbatim.
    std::printf("  %-32s |dT|inf=%.3e K  dutyRel=%.3e  mdotRel=%.3e  dPRel=%.3e  outer(gpu=%d,cpu=%d)  headroom=%.3fx\n",
                id.c_str(), dT, dutyRel, mdotRel, dPRel, og.channels.outerIterations,
                oc.channels.outerIterations, DT_GATE / std::max(dT, 1e-30));

    ct::check(dT <= DT_GATE, id + ": |dT|inf <= 1e-3 K", "worst=" + std::to_string(dT));
    ct::check(dutyRel <= REL_GATE, id + ": duty <= 5e-4 rel", std::to_string(dutyRel));
    ct::check(mdotRel <= REL_GATE, id + ": mdot <= 5e-4 rel", std::to_string(mdotRel));
    ct::check(dPRel <= REL_GATE, id + ": dP <= 5e-4 rel", std::to_string(dPRel));
    ct::check(outerDelta <= 1, id + ": outer count within +/-1",
              "gpu=" + std::to_string(og.channels.outerIterations) + " cpu=" + std::to_string(oc.channels.outerIterations));
  }

  // --- 0.5mm: GPU-vs-CPU wall-time AND cross-backend PARITY --------------------------------
  // Local-only (label gpu) — the CPU 0.5mm solve is expensive and must never run in CI. The
  // 0.5mm sample plate (120×120×16 ≈ 230k cells) is where GPU conduction is meant to earn its
  // place; couple's physics (hField/march) is CPU-side for both backends, so this isolates the
  // conduction win.
  //
  // WHY THIS BLOCK NOW GATES PARITY, NOT JUST WALL TIME (adversarial-review finding). The
  // multigrid flip (docs/design/gpu-multigrid-preconditioner.md §12) engages the V-cycle only
  // above kMgMinCoarseN = 30000 unknowns. Both GOLDEN FIXTURES above sit below that floor, so
  // they DEGENERATE to the Chebyshev apply and their parity numbers are — by construction —
  // the pre-flip ones. That makes them a real regression guard for the shipped small-problem
  // path but a VACUOUS test of the multigrid path, and flip criterion (3) ("A/B parity headroom
  // >= 1.5x on every case") would have been asserted only where multigrid never runs.
  // This 230k-cell case is above the floor (c = 1 under the shipped constants), so it is the
  // one place in the suite where the DEFAULT preconditioner's V-cycle is measured against CPU
  // truth. The same gates the fixtures use are applied here, and the headroom is printed, so
  // criterion (3) is a permanent measured gate on the path that actually ships.
  {
    json in05 = ct::loadModuleCase("couple", "couple-sample-plate-synthetic").at("inputs");
    in05["voxelSize"] = 0.0005;
    cp::CoupleArgs a = buildArgs(in05);
    a.backend = gpu.get();
    const auto g0 = std::chrono::steady_clock::now();
    const cp::CoupleOutcome og = cp::runCoupledChannels(a);
    const double gsec = std::chrono::duration<double>(std::chrono::steady_clock::now() - g0).count();
    const cp::CoupleOutcome og2 = cp::runCoupledChannels(a);  // GPU self-rerun (same device)
    const cp::CoupleOutcome og3 = cp::runCoupledChannels(a);  // exercise another arena reuse
    a.backend = nullptr;
    const auto c0 = std::chrono::steady_clock::now();
    const cp::CoupleOutcome oc = cp::runCoupledChannels(a);
    const double csec = std::chrono::duration<double>(std::chrono::steady_clock::now() - c0).count();
    const long long kcells = static_cast<long long>(a.grid.nx * a.grid.ny * a.grid.nz) / 1000;
    ct::check(og.ok && og2.ok && og3.ok && oc.ok, "0.5mm: both backends and repeats ok");
    if (og.ok && oc.ok) {
      const double dT = maxAbsDT(og.sol.T, oc.sol.T);
      const double dutyRel = relErr(og.channels.duty, oc.channels.duty);
      double mdotRel = 0, dPRel = 0;
      const std::size_t nch = std::min(og.channels.channels.size(), oc.channels.channels.size());
      for (std::size_t i = 0; i < nch; ++i) {
        mdotRel = std::max(mdotRel, relErr(og.channels.channels[i].mdot, oc.channels.channels[i].mdot));
        dPRel = std::max(dPRel, relErr(og.channels.channels[i].dP, oc.channels.channels[i].dP));
      }
      const int outerDelta = std::abs(og.channels.outerIterations - oc.channels.outerIterations);
      std::printf("  %-32s |dT|inf=%.3e K  dutyRel=%.3e  mdotRel=%.3e  dPRel=%.3e  outer(gpu=%d,cpu=%d)  headroom=%.3fx\n",
                  "0.5mm-synthetic", dT, dutyRel, mdotRel, dPRel,
                  og.channels.outerIterations, oc.channels.outerIterations,
                  DT_GATE / std::max(dT, 1e-30));
      ct::check(ct::bitEqualF64(og.sol.T, og2.sol.T), "0.5mm: GPU self-rerun byte-identical");
      ct::check(ct::bitEqualF64(og.sol.T, og3.sol.T), "0.5mm: third GPU run byte-identical");
      ct::check(dT <= DT_GATE, "0.5mm: |dT|inf <= 1e-3 K", "worst=" + std::to_string(dT));
      ct::check(dutyRel <= REL_GATE, "0.5mm: duty <= 5e-4 rel", std::to_string(dutyRel));
      ct::check(mdotRel <= REL_GATE, "0.5mm: mdot <= 5e-4 rel", std::to_string(mdotRel));
      ct::check(dPRel <= REL_GATE, "0.5mm: dP <= 5e-4 rel", std::to_string(dPRel));
      ct::check(outerDelta <= 1, "0.5mm: outer count within +/-1",
                "gpu=" + std::to_string(og.channels.outerIterations) + " cpu=" +
                    std::to_string(oc.channels.outerIterations));
    }
    std::printf("perf 0.5mm (%lldk cells): GPU %.2f s, CPU %.2f s (gate: GPU <=25s, GPU not slower)\n",
                kcells, gsec, csec);
    ct::check(gsec < 25.0, "0.5mm: GPU solve < 25 s (warm path)", std::to_string(gsec) + " s");
    ct::check(gsec <= csec * 1.05, "0.5mm: GPU not slower than CPU",
              "gpu=" + std::to_string(gsec) + " cpu=" + std::to_string(csec));
  }
  return ct::exitCode();
}
