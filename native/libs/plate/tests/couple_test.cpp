// ============================================================================================
// couple_test — N4.3 coupled steady-CHT trajectory + final-state gate (Gate C2 core).
//
// For each native/tests/fixtures/modules/couple/*.json fixture: build the sample-plate mesh
// (generateSamplePlate), voxelize, assemble the SatTable / PlateSimInput / neumann exactly as
// plate/index.ts does, run runCoupledChannels against the CPU-f64 conduction backend, and gate:
//   - per-outer TRAJECTORY {evalIndex, fNorm, qRes, cgIterations} — the strongest drift detector.
//     Outer count EQUAL; evalIndex + cgIterations EXACT; fNorm ≤ 1e-6 K abs; qRes ≤ 1e-6 rel
//     (bootstrap fNorm/qRes are non-finite ⇔ golden null).
//   - final T field: |ΔT|∞ ≤ 1e-4 K at the 200 sampled indices (void ⇔ NaN).
//   - PlateChannelsResult scalars (duty/totalDP/mixedExit) ≤ 1e-6 rel; outerIterations/converged
//     exact; per-channel mdot/dP ≤ 1e-6 rel; exit quality/superheat toleranced.
//   - provenance.audits iterations/cap/converged EXACT, residual toleranced (backend/engineVersion
//     ignored per Amendment 2 §9); warning-code multiset identity; wettedArea ≤ 1e-9 rel;
//     solOk/solIterations EXACT, solResidual toleranced.
//   - DETERMINISM: a second run is byte-identical (memcmp T field + trajectory).
// Cross-backend GPU-vs-CPU parity is a SEPARATE toleranced check (cryoparity), never byte here.
// ============================================================================================
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/plate/channels/couple.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/voxelize.hpp"
#include "faces.hpp"  // cryo::conduction::{GridView, LoadRect, findLoadedCells}
#include "golden.hpp"

using nlohmann::json;
namespace ct = cryo::testing;
namespace cp = cryo::plate;
namespace cc = cryo::conduction;

namespace {

cryo::PortRegion parsePortRegion(const json& r) {
  const std::string shape = r.at("shape").get<std::string>();
  if (shape == "sphere") {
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

// abs/rel comparators returning true on pass.
bool absOk(double a, double e, double tol) {
  if (std::isnan(a) && std::isnan(e)) return true;
  return std::abs(a - e) <= tol;
}
bool relOk(double a, double e, double tol) {
  if (std::isnan(a) && std::isnan(e)) return true;
  return std::abs(a - e) <= tol * std::max(1.0, std::abs(e));
}

// Build the CoupleArgs for one fixture (mesh → voxelize → spec → neumann).
struct BuiltCase {
  cp::CoupleArgs args;
  cryo::TriangleMesh mesh;  // owned; args.input.mesh references a copy
};

void runOne(const std::string& caseId) {
  const json j = ct::loadModuleCase("couple", caseId);
  const json& in = j.at("inputs");
  const json& ex = j.at("expected");

  // --- mesh + voxelization -----------------------------------------------------------------
  cryo::TriangleMesh mesh;
  if (in.value("generator", std::string()) == "samplePlate") {
    mesh = cp::generateSamplePlate();
  } else {
    mesh.positions.clear();
    for (double v : ct::loadF64Array(in.at("meshPositions"))) mesh.positions.push_back(static_cast<float>(v));
  }
  const double voxelSize = in.at("voxelSize").get<double>();
  const cp::VoxelizeOutcome vo = cp::voxelize(mesh, voxelSize);
  ct::check(vo.ok, caseId + ": voxelize ok");
  if (!vo.ok) return;
  const cp::VoxelGrid& grid = vo.grid;
  // grid sanity vs golden.
  const json& eg = ex.at("grid");
  ct::check(grid.nx == eg.at("nx").get<int>() && grid.ny == eg.at("ny").get<int>() &&
                grid.nz == eg.at("nz").get<int>(),
            caseId + ": grid dims", "nx/ny/nz vs golden");

  // --- spec / input ------------------------------------------------------------------------
  const json& jc = in.at("channels");
  cryo::ChannelFlowSpec spec;
  spec.refrigerant = jc.at("refrigerant").get<std::string>();
  spec.mdotTotal = jc.at("mdotTotal").get<double>();
  spec.inletPressure = jc.at("inletPressure").get<double>();
  spec.inletEnthalpy = jc.at("inletEnthalpy").get<double>();
  spec.inlet = parsePortRegion(jc.at("inlet"));
  spec.outlet = parsePortRegion(jc.at("outlet"));
  if (jc.contains("maxOuterIterations")) spec.maxOuterIterations = jc.at("maxOuterIterations").get<int>();

  cryo::PlateSimInput input;
  input.mesh = mesh;
  input.voxelSize = voxelSize;
  input.material.k = in.at("material").at("k").get<double>();
  input.material.name = in.at("material").value("name", std::string());
  input.hCoolant = in.at("hCoolant").get<double>();
  input.Tcoolant = in.at("Tcoolant").get<double>();
  input.wettedMode = cryo::WettedMode::InternalChannels;
  for (const json& src : in.at("load").at("sources")) {
    cryo::HeatSourceRect r;
    r.x = src.at("x").get<double>();
    r.y = src.at("y").get<double>();
    r.w = src.at("w").get<double>();
    r.d = src.at("d").get<double>();
    r.power = src.at("power").get<double>();
    input.load.sources.push_back(r);
  }
  input.channels = spec;

  // --- neumann from load (mirrors plate/index.ts) ------------------------------------------
  cc::GridView gv{grid.nx, grid.ny, grid.nz, grid.dx, &grid.solid};
  std::vector<cc::NeumannSource> neumann;
  double appliedPower = 0;
  for (const cryo::HeatSourceRect& r : input.load.sources) {
    if (!(r.power >= 0) || !(r.w > 0) || !(r.d > 0)) continue;
    cc::LoadRect lr{r.x, r.y, r.w, r.d};
    const std::vector<int64_t> cells = cc::findLoadedCells(gv, lr);
    if (cells.empty()) continue;
    const double perCell = r.power / static_cast<double>(cells.size());
    for (int64_t cell : cells) neumann.push_back({cell, perCell});
    appliedPower += r.power;
  }

  // --- run (CPU backend, capture trajectory) -----------------------------------------------
  std::vector<cp::OuterEvaluationStep> traj;
  cp::CoupleArgs args;
  args.input = input;
  args.grid = grid;
  args.table = parseSatTable(in.at("satTable"));
  args.neumann = neumann;
  args.appliedPower = appliedPower;
  args.backend = nullptr;  // fresh CPU-f64 backend (N4.3 build order (a)).
  args.onOuterEvaluation = [&](const cp::OuterEvaluationStep& s) { traj.push_back(s); };

  const cp::CoupleOutcome out = cp::runCoupledChannels(args);
  ct::check(out.ok, caseId + ": couple ok");
  if (!out.ok) return;

  // --- trajectory gate (the strongest drift detector) --------------------------------------
  const json& exTraj = ex.at("trajectory");
  ct::check(traj.size() == exTraj.size(),
            caseId + ": outer count", std::to_string(traj.size()) + " vs " + std::to_string(exTraj.size()));
  const std::size_t nT = std::min(traj.size(), exTraj.size());
  for (std::size_t k = 0; k < nT; ++k) {
    const auto& a = traj[k];
    const json& e = exTraj[k];
    ct::check(a.evalIndex == e.at("evalIndex").get<int>(), caseId + " traj evalIndex@" + std::to_string(k));
    ct::check(a.cgIterations == e.at("cgIterations").get<int>(),
              caseId + " traj cgIterations@" + std::to_string(k),
              std::to_string(a.cgIterations) + " vs " + std::to_string(e.at("cgIterations").get<int>()));
    // fNorm: golden null ⇔ non-finite (bootstrap).
    if (e.at("fNorm").is_null())
      ct::check(!std::isfinite(a.fNorm), caseId + " traj fNorm non-finite@" + std::to_string(k));
    else
      ct::check(absOk(a.fNorm, e.at("fNorm").get<double>(), 1e-6),
                caseId + " traj fNorm@" + std::to_string(k));
    if (e.at("qRes").is_null())
      ct::check(!std::isfinite(a.qRes), caseId + " traj qRes non-finite@" + std::to_string(k));
    else
      ct::check(relOk(a.qRes, e.at("qRes").get<double>(), 1e-6), caseId + " traj qRes@" + std::to_string(k));
  }

  // --- final T field at the sampled indices (|ΔT|∞ ≤ 1e-4 K) --------------------------------
  const std::vector<int32_t> idxs = ct::loadI32Array(ex.at("TSampleIndices"));
  const std::vector<double> samp = ct::loadF64Array(ex.at("TSample"));  // null → NaN
  double worstDT = 0;
  bool tOk = idxs.size() == samp.size();
  for (std::size_t k = 0; k < std::min(idxs.size(), samp.size()); ++k) {
    const double act = out.sol.T[static_cast<std::size_t>(idxs[k])];
    const double exp = samp[k];
    if (std::isnan(act) && std::isnan(exp)) continue;
    const double dT = std::abs(act - exp);
    if (dT > worstDT) worstDT = dT;
    if (!(dT <= 1e-4)) tOk = false;
  }
  ct::check(tOk, caseId + ": T sample |ΔT|∞ ≤ 1e-4 K", "worst=" + std::to_string(worstDT));

  // --- channels result ---------------------------------------------------------------------
  const json& ejc = ex.at("channels");
  ct::check(out.channels.outerIterations == ejc.at("outerIterations").get<int>(),
            caseId + ": outerIterations exact");
  ct::check(out.channels.converged == ejc.at("converged").get<bool>(), caseId + ": converged");
  ct::check(relOk(out.channels.duty, ejc.at("duty").get<double>(), 1e-6), caseId + ": duty ≤1e-6 rel");
  ct::check(relOk(out.channels.totalDP, ejc.at("totalDP").get<double>(), 1e-6), caseId + ": totalDP");
  ct::check(relOk(out.channels.mixedExitEnthalpy, ejc.at("mixedExitEnthalpy").get<double>(), 1e-6),
            caseId + ": mixedExitEnthalpy");
  const json& echs = ejc.at("channels");
  ct::check(out.channels.channels.size() == echs.size(), caseId + ": channel count");
  for (std::size_t i = 0; i < std::min(out.channels.channels.size(), echs.size()); ++i) {
    const cryo::ChannelResult& a = out.channels.channels[i];
    const json& e = echs[i];
    ct::check(relOk(a.mdot, e.at("mdot").get<double>(), 1e-6), caseId + " ch mdot@" + std::to_string(i));
    ct::check(relOk(a.dP, e.at("dP").get<double>(), 1e-6), caseId + " ch dP@" + std::to_string(i));
    ct::check(absOk(a.exitSuperheat, e.at("exitSuperheat").get<double>(), 1e-6),
              caseId + " ch exitSuperheat@" + std::to_string(i));
    if (e.at("exitQuality").is_null())
      ct::check(!a.exitQuality.has_value(), caseId + " ch exitQuality null@" + std::to_string(i));
    else
      ct::check(a.exitQuality.has_value() && absOk(*a.exitQuality, e.at("exitQuality").get<double>(), 1e-8),
                caseId + " ch exitQuality@" + std::to_string(i));
    // hField/march/geodesic-derived per-channel fields — gates the outputs the hField audit
    // flagged as otherwise couple-invisible (dryoutMarginK, hMean, per-bin h, etc.).
    ct::check(a.dryout == e.at("dryout").get<bool>(), caseId + " ch dryout@" + std::to_string(i));
    ct::check(relOk(a.dryoutMarginK, e.at("dryoutMarginK").get<double>(), 1e-6),
              caseId + " ch dryoutMarginK@" + std::to_string(i));
    if (e.at("dryoutS").is_null())
      ct::check(!a.dryoutS.has_value(), caseId + " ch dryoutS null@" + std::to_string(i));
    else
      ct::check(a.dryoutS.has_value() && relOk(*a.dryoutS, e.at("dryoutS").get<double>(), 1e-6),
                caseId + " ch dryoutS@" + std::to_string(i));
    ct::check(relOk(a.hMean, e.at("hMean").get<double>(), 1e-6), caseId + " ch hMean@" + std::to_string(i));
    ct::check(relOk(a.charge, e.at("charge").get<double>(), 1e-6), caseId + " ch charge@" + std::to_string(i));
    ct::check(relOk(a.length, e.at("length").get<double>(), 1e-9), caseId + " ch length@" + std::to_string(i));
    ct::check(relOk(a.avgHydraulicDiameter, e.at("avgHydraulicDiameter").get<double>(), 1e-9),
              caseId + " ch avgDh@" + std::to_string(i));
    ct::check(a.cellCount == e.at("cellCount").get<int>(), caseId + " ch cellCount@" + std::to_string(i));
    auto cmpArr = [&](const char* key, const std::vector<double>& av, double relTol, double absTol) {
      const ct::ArrayCompareReport r = ct::compareF64Arrays(ct::loadF64Array(e.at(key)), av, relTol, absTol);
      ct::check(r.pass, caseId + " ch " + std::string(key) + "@" + std::to_string(i), r.describe());
    };
    cmpArr("h", a.h, 1e-6, 1e-6);     // hField per-bin mean film coefficient
    cmpArr("x", a.x, 1e-6, 1e-8);     // march quality (near-zero bins need the abs floor)
    cmpArr("P", a.P, 1e-6, 1e-3);
    cmpArr("Tf", a.Tf, 1e-6, 1e-6);
    cmpArr("qpp", a.qpp, 1e-6, 1e-3);  // final wall heat flux
    cmpArr("s", a.s, 1e-9, 1e-12);     // geodesic bin centers
  }

  // --- provenance audits (iterations/cap/converged EXACT; residual toleranced) --------------
  const json& eaud = ex.at("provenance").at("audits");
  ct::check(out.provenance.audits.size() == eaud.size(), caseId + ": audit count");
  for (std::size_t i = 0; i < std::min(out.provenance.audits.size(), eaud.size()); ++i) {
    const cryo::SolveAudit& a = out.provenance.audits[i];
    const json& e = eaud[i];
    ct::check(a.iterations == e.at("iterations").get<int>(), caseId + " audit iters@" + std::to_string(i));
    ct::check(a.cap == e.at("cap").get<int>(), caseId + " audit cap@" + std::to_string(i));
    ct::check(a.converged == e.at("converged").get<bool>(), caseId + " audit conv@" + std::to_string(i));
    ct::check(relOk(a.residual, e.at("residual").get<double>(), 1e-6), caseId + " audit resid@" + std::to_string(i));
  }

  // --- warning-code multiset + scalars -----------------------------------------------------
  std::vector<std::pair<std::string, std::string>> actW, expW;
  for (const cryo::SimWarning& w : out.warnings)
    actW.emplace_back(w.code, std::string());  // code-only multiset (severity report-only here)
  for (const json& c : ex.at("warningCodes")) expW.emplace_back(c.get<std::string>(), std::string());
  const ct::WarningSetReport wr = ct::compareWarningSets(expW, actW);
  ct::check(wr.pass, caseId + ": warning codes", wr.describe());

  ct::check(relOk(out.wettedArea, ex.at("wettedArea").get<double>(), 1e-9), caseId + ": wettedArea");
  ct::check(out.sol.ok == ex.at("solOk").get<bool>(), caseId + ": solOk");
  ct::check(static_cast<int>(out.sol.iterations) == ex.at("solIterations").get<int>(),
            caseId + ": solIterations exact");
  ct::check(relOk(out.sol.residual, ex.at("solResidual").get<double>(), 1e-6), caseId + ": solResidual");

  // --- determinism: a second run is byte-identical -----------------------------------------
  std::vector<cp::OuterEvaluationStep> traj2;
  cp::CoupleArgs args2 = args;
  args2.onOuterEvaluation = [&](const cp::OuterEvaluationStep& s) { traj2.push_back(s); };
  const cp::CoupleOutcome out2 = cp::runCoupledChannels(args2);
  ct::check(ct::bitEqualF64(out.sol.T, out2.sol.T), caseId + ": rerun T byte-identical");
  bool trajSame = traj.size() == traj2.size();
  for (std::size_t k = 0; k < std::min(traj.size(), traj2.size()); ++k)
    trajSame = trajSame && traj[k].evalIndex == traj2[k].evalIndex &&
               traj[k].cgIterations == traj2[k].cgIterations &&
               (traj[k].fNorm == traj2[k].fNorm ||
                (std::isnan(traj[k].fNorm) && std::isnan(traj2[k].fNorm)) ||
                (!std::isfinite(traj[k].fNorm) && !std::isfinite(traj2[k].fNorm)));
  ct::check(trajSame, caseId + ": rerun trajectory identical");

  // --- couple-level thread-invariance: 1-thread vs N-thread byte-identical (Gate C2) ---------
  // Re-derives thread-invariance of the WHOLE outer loop (~12 conduction solves + CPU marches/
  // reductions), not just the bare conduction solve inherited from N1.2.
  std::vector<cp::OuterEvaluationStep> trajT1, trajT8;
  cp::CoupleArgs a1 = args;
  a1.threadCount = 1;
  a1.onOuterEvaluation = [&](const cp::OuterEvaluationStep& s) { trajT1.push_back(s); };
  cp::CoupleArgs a8 = args;
  a8.threadCount = 8;
  a8.onOuterEvaluation = [&](const cp::OuterEvaluationStep& s) { trajT8.push_back(s); };
  const cp::CoupleOutcome o1 = cp::runCoupledChannels(a1);
  const cp::CoupleOutcome o8 = cp::runCoupledChannels(a8);
  ct::check(ct::bitEqualF64(o1.sol.T, o8.sol.T), caseId + ": 1-vs-8-thread T byte-identical");
  bool tThreadSame = trajT1.size() == trajT8.size();
  for (std::size_t k = 0; k < std::min(trajT1.size(), trajT8.size()); ++k)
    tThreadSame = tThreadSame && trajT1[k].evalIndex == trajT8[k].evalIndex &&
                  trajT1[k].cgIterations == trajT8[k].cgIterations &&
                  trajT1[k].fNorm == trajT8[k].fNorm && trajT1[k].qRes == trajT8[k].qRes;
  ct::check(tThreadSame, caseId + ": 1-vs-8-thread trajectory identical");
}

}  // namespace

int main() {
  const std::vector<std::string> ids = ct::listModuleCaseIds("couple");
  ct::check(ids.size() >= 2, "couple: >= 2 golden cases required (synthetic + r134a)",
            "found " + std::to_string(ids.size()));
  for (const std::string& id : ids) runOne(id);
  return ct::exitCode();
}
