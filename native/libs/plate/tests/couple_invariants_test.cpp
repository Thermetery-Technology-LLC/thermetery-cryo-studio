// ============================================================================================
// couple_invariants_test — N4.3 / Gate C2 physical invariants, natively re-derived (not golden
// parity — these exercise inputs the goldens don't and assert conservation/symmetry the solve
// must satisfy). Ported from src/engine/plate/channels/invariants.test.ts. Uses the synthetic
// couple fixture's constant-property SatTable as the base, modifying load/mdot per invariant.
//
//   1. mass conservation:  Σ channel ṁ == ṁ_total (machine precision — flowSplit exact rescale)
//   2. zero load:          T ≡ Tcoolant, exit quality ≡ inlet x, duty ≈ 0
//   3. mirror symmetry:    a full-width (y-spanning) load heats the 5 channels ~evenly; the
//                          mirror pairs (0,4) and (1,3) match in ṁ and ΔP (couple gates the same
//                          split-softness at <5%); total duty closes to 200 W
//   4. energy closure:     a second operating point (ṁ 0.01, 300 W) closes duty→300 W within 2%
//   + perf smoke:          the 1 mm sample-plate solve wall-time (report; soft gate ≤ 5 s)
// ============================================================================================
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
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

// (re)build neumann + appliedPower from a load-source list on a voxel grid (mirrors index.ts).
void buildNeumann(const cp::VoxelGrid& grid, const std::vector<cryo::HeatSourceRect>& sources,
                  std::vector<cc::NeumannSource>& neumann, double& appliedPower) {
  neumann.clear();
  appliedPower = 0;
  cc::GridView gv{grid.nx, grid.ny, grid.nz, grid.dx, &grid.solid};
  for (const cryo::HeatSourceRect& r : sources) {
    if (!(r.power >= 0) || !(r.w > 0) || !(r.d > 0)) continue;
    const std::vector<int64_t> cells = cc::findLoadedCells(gv, cc::LoadRect{r.x, r.y, r.w, r.d});
    if (cells.empty()) continue;
    const double perCell = r.power / static_cast<double>(cells.size());
    for (int64_t cell : cells) neumann.push_back({cell, perCell});
    appliedPower += r.power;
  }
}

// The synthetic-fixture base: sample plate @ 1 mm, its embedded constant-property table.
struct Base {
  cp::VoxelGrid grid;
  cryo::SatTable table;
  cryo::PlateSimInput input;  // channels spec filled; load/mesh set per test
  cryo::TriangleMesh mesh;
};

Base loadBase() {
  const json j = ct::loadModuleCase("couple", "couple-sample-plate-synthetic");
  const json& in = j.at("inputs");
  Base b;
  b.mesh = cp::generateSamplePlate();
  b.grid = cp::voxelize(b.mesh, in.at("voxelSize").get<double>()).grid;
  b.table = parseSatTable(in.at("satTable"));
  const json& jc = in.at("channels");
  cryo::ChannelFlowSpec spec;
  spec.refrigerant = jc.at("refrigerant").get<std::string>();
  spec.mdotTotal = jc.at("mdotTotal").get<double>();
  spec.inletPressure = jc.at("inletPressure").get<double>();
  spec.inletEnthalpy = jc.at("inletEnthalpy").get<double>();
  spec.inlet = parsePortRegion(jc.at("inlet"));
  spec.outlet = parsePortRegion(jc.at("outlet"));
  b.input.mesh = b.mesh;
  b.input.voxelSize = in.at("voxelSize").get<double>();
  b.input.material.k = in.at("material").at("k").get<double>();
  b.input.hCoolant = in.at("hCoolant").get<double>();
  b.input.Tcoolant = in.at("Tcoolant").get<double>();
  b.input.wettedMode = cryo::WettedMode::InternalChannels;
  b.input.channels = spec;
  return b;
}

// Run couple with a given load-source list and (optional) mdot override; CPU backend.
cp::CoupleOutcome run(Base& b, const std::vector<cryo::HeatSourceRect>& sources,
                      double mdotTotalOverride = -1) {
  cp::CoupleArgs args;
  args.input = b.input;
  args.input.load.sources = sources;
  if (mdotTotalOverride > 0) args.input.channels->mdotTotal = mdotTotalOverride;
  args.grid = b.grid;
  args.table = b.table;
  buildNeumann(b.grid, sources, args.neumann, args.appliedPower);
  args.backend = nullptr;
  return cp::runCoupledChannels(args);
}

cryo::HeatSourceRect rect(double x, double y, double w, double d, double power) {
  cryo::HeatSourceRect r; r.x = x; r.y = y; r.w = w; r.d = d; r.power = power; return r;
}

}  // namespace

int main() {
  Base base = loadBase();
  const double TSAT = base.input.Tcoolant;        // synthetic table: Tbubble≡Tdew≡Tcoolant(250)
  const double H_IN = base.input.channels->inletEnthalpy;  // 220000
  const double HF = base.table.hF[0];
  const double HFG = base.table.hG[0] - base.table.hF[0];

  // --- 1. mass conservation (base load) ----------------------------------------------------
  {
    const cp::CoupleOutcome o = run(base, {rect(0.01, 0.01, 0.04, 0.04, 200)});
    ct::check(o.ok, "mass: couple ok");
    if (o.ok) {
      double sum = 0;
      for (const auto& c : o.channels.channels) sum += c.mdot;
      ct::check(std::abs(sum - base.input.channels->mdotTotal) <= 1e-12 * base.input.channels->mdotTotal,
                "mass conservation Σṁ == ṁ_total (≤1e-12 rel)",
                "Σ=" + std::to_string(sum));
    }
  }

  // --- 2. zero load ------------------------------------------------------------------------
  {
    const cp::CoupleOutcome o = run(base, {});  // no sources ⇒ appliedPower 0
    ct::check(o.ok, "zero-load: couple ok");
    if (o.ok) {
      double worstT = 0;
      for (double v : o.sol.T) if (std::isfinite(v)) worstT = std::max(worstT, std::abs(v - TSAT));
      ct::check(worstT < 1e-6, "zero-load: every finite T ≡ Tcoolant", "worst |ΔT|=" + std::to_string(worstT));
      const double xIn = (H_IN - HF) / HFG;  // 0.1
      double worstX = 0;
      for (const auto& c : o.channels.channels) {
        ct::check(c.exitQuality.has_value(), "zero-load: exit quality present");
        if (c.exitQuality.has_value()) worstX = std::max(worstX, std::abs(*c.exitQuality - xIn));
      }
      ct::check(worstX < 1e-9, "zero-load: exit quality ≡ inlet x", "worst=" + std::to_string(worstX));
      ct::check(std::abs(o.channels.duty) < 1e-6, "zero-load: duty ≈ 0", "duty=" + std::to_string(o.channels.duty));
    }
  }

  // --- 3. mirror symmetry: full-width (y-spanning) load ------------------------------------
  {
    const cp::CoupleOutcome o = run(base, {rect(0.01, 0.0, 0.04, 0.06, 200)});
    ct::check(o.ok && o.channels.channels.size() == 5, "mirror: couple ok, 5 channels");
    if (o.ok && o.channels.channels.size() == 5) {
      const auto& ch = o.channels.channels;
      double total = 0;
      std::vector<double> duties, xs;
      for (const auto& c : ch) {
        ct::check(c.exitQuality.has_value(), "mirror: channel exit is two-phase (quality present)");
        const double xq = c.exitQuality.value_or(1.0);  // guarded — superheat would fail the check above
        const double d = c.mdot * (HF + xq * HFG - H_IN);
        duties.push_back(d); total += d; xs.push_back(xq);
      }
      for (double d : duties) ct::check(std::abs(d - 40) < 0.05 * 40, "mirror: per-channel duty ≈ 40 W (±5%)", "d=" + std::to_string(d));
      ct::check(std::abs(total - 200) < 0.02 * 200, "mirror: total duty closes to 200 W (±2%)", "Σ=" + std::to_string(total));
      double xspread = 0;
      for (double x : xs) for (double y : xs) xspread = std::max(xspread, std::abs(x - y));
      ct::check(xspread < 0.025, "mirror: exit-x spread < 0.025", "spread=" + std::to_string(xspread));
      // The TIGHT mirror invariant is the COMMON ΔP: the split converges every channel to one
      // shared ΔP (≤2e-3 rel across the pairs). The ṁ mirror pairs match only to the equal-ΔP
      // split softness (~few %, from the tiny voxel-grid asymmetry between mirror bores — the
      // same softness invariants.test.ts / couple.test.ts document and gate at <5%).
      auto relpair = [](double a, double b2) { return std::abs(a - b2) / std::max(1e-30, std::abs(b2)); };
      ct::check(std::abs(ch[0].dP - ch[4].dP) < 2e-3 * std::max(1.0, ch[4].dP) &&
                    std::abs(ch[1].dP - ch[3].dP) < 2e-3 * std::max(1.0, ch[3].dP),
                "mirror: ΔP pairs (0,4),(1,3) share the common ΔP ≤2e-3", "");
      ct::check(relpair(ch[0].mdot, ch[4].mdot) < 0.05 && relpair(ch[1].mdot, ch[3].mdot) < 0.05,
                "mirror: ṁ pairs (0,4),(1,3) match within split softness (≤5%)",
                "p04=" + std::to_string(relpair(ch[0].mdot, ch[4].mdot)) +
                    " p13=" + std::to_string(relpair(ch[1].mdot, ch[3].mdot)));
    }
  }

  // --- 4. energy closure at a second operating point (ṁ 0.01, 300 W) ----------------------
  {
    const cp::CoupleOutcome o = run(base, {rect(0.01, 0.01, 0.04, 0.04, 300)}, 0.01);
    ct::check(o.ok, "energy: couple ok");
    if (o.ok) {
      ct::check(std::abs(o.channels.duty - 300) / 300 < 0.02, "energy closure: fluid-side duty → 300 W (±2%)",
                "duty=" + std::to_string(o.channels.duty));
      ct::check(o.channels.converged, "energy closure: converged");
      // Conduction-side energy balance (the TS energyBalance.relError, absent from CoupleOutcome):
      // total wall heat leaving the solid over the accepted Robin set closes to the applied 300 W.
      const double faceArea = base.grid.dx * base.grid.dx;
      double Qout = 0;
      for (const auto& rf : o.robin) {
        const double Tc = o.sol.T[static_cast<std::size_t>(rf.cell)];
        if (std::isfinite(Tc)) Qout += rf.h * faceArea * (Tc - rf.Tf);
      }
      ct::check(std::abs(Qout - 300.0) / 300.0 < 0.01, "energy closure: conduction-side Qout → 300 W (<1%)",
                "Qout=" + std::to_string(Qout));
    }
  }

  // --- perf smoke: 1 mm solve wall-time (report; soft target ≤ 5 s) ------------------------
  // Wall-clock is host-dependent: this dev box (RX 6800M) lands ~5.3 s, CI is faster. The ≤ 5 s
  // figure is a REPORTED soft target (as this test's own header + printout have always said), not
  // a hard gate — asserting it hard flakes at the boundary on a slightly-slow machine. The real
  // correctness signal is that the coupled solve CONVERGED; the hard ceiling only trips on a GROSS
  // regression (2× the target), which still catches a genuine solver blowup.
  {
    const auto t0 = std::chrono::steady_clock::now();
    const cp::CoupleOutcome o = run(base, {rect(0.01, 0.01, 0.04, 0.04, 200)});
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("perf: 1 mm sample-plate couple solve = %.2f s (soft target <= 5 s), ok=%d\n", secs, o.ok ? 1 : 0);
    ct::check(o.ok, "perf: 1 mm solve converged");
    ct::check(secs < 10.0, "perf: 1 mm solve not grossly regressed (< 2x the 5 s soft target)",
              std::to_string(secs) + " s");
  }

  return ct::exitCode();
}
