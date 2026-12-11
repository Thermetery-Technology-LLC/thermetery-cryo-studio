// ============================================================================================
// couple.cpp (singlePhase) — single-phase waterblock orchestrator (E7β, [F]).
// 1:1 transliteration of src/engine/plate/channels/singlePhase/couple.ts (version:
// E7_SP_ENGINE_VERSION_NATIVE, couple.hpp). See the header for the scheme. The geometry scaffolding
// mirrors couple.cpp (the two-phase couple.cpp is byte-frozen, so it is re-expressed here rather
// than shared — byte-freeze safety over DRY).
// ============================================================================================
#include "cryo/plate/channels/singlePhase/couple.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>

#include "cryo/plate/channels/geodesic.hpp"
#include "cryo/plate/channels/label.hpp"
#include "cryo/plate/stl.hpp"  // meshBounds — the plate-local port frame (E18 2B.1)
#include "cryo/plate/channels/singlePhase/duct.hpp"  // DuctShape, ductShapeFromBins (E18 2D.4)
#include "cryo/plate/channels/singlePhase/flowSplit.hpp"
#include "cryo/plate/channels/singlePhase/hField.hpp"
#include "cryo/plate/channels/singlePhase/liquidTable.hpp"
#include "cryo/plate/channels/singlePhase/march.hpp"
#include "cryo/plate/channels/singlePhase/warnings.hpp"
#include "cryo/plate/channels/warnings.hpp"  // flowMaldistribution/splitNotConverged/outerNotConverged/...
#include "faces.hpp"                          // cc::{GridView, BoundaryFaces, collectBoundaryFaces}
#include "tec.hpp"

namespace cryo::plate {

namespace {

namespace cc = cryo::conduction;

constexpr double OMEGA_Q = 0.5;
constexpr double PICARD_OMEGA = 1.0;
constexpr double SAFEGUARD_OMEGA = 0.25;
constexpr double W_TOL_K = 0.05;
constexpr double Q_TOL_REL = 0.01;
constexpr double LADDER_TOL = 1e-5;
constexpr double FINAL_TOL = 1e-6;
constexpr double HIGH_EXIT_DT_FRACTION = 0.5;
constexpr double INF = std::numeric_limits<double>::infinity();

cryo::SimWarning fatal(const std::string& code, const std::string& message) {
  return cryo::SimWarning{code, cryo::WarningSeverity::Critical, message};
}

std::vector<double> axpy(const std::vector<double>& w, const std::vector<double>& f, double omega) {
  std::vector<double> out(w.size());
  for (std::size_t i = 0; i < w.size(); ++i) out[i] = w[i] + omega * f[i];
  return out;
}

struct ChannelGeom {
  int id{0};
  std::vector<int32_t> cells;
  ChannelBins bins;
  std::vector<int32_t> faceSolidCell;
  std::vector<int32_t> faceVoidCell;
  std::vector<double> binFaceCount;
  int64_t faceOffset{0};
  /// E18 2D.4 (spec 2D "Duct shape"), corrected in E18 2D.8 ([F] ruling 44): the channel's duct
  /// shape, built once from the section between its ports and its leg count
  /// (ductSectionFromVoxels; fewer than three stations keep volume / (L + dx)). The march and the
  /// h field borrow it and run every bin at its channel flux G_c = ṁ/A_c.
  DuctShape duct;
  /// E18 2D.8 amendment: per wetted face, 1 ⇒ its void cell is an inlet-port cell (a wall of the
  /// inlet port region), which the h field gives the developed h (SinglePhaseFieldPack).
  std::vector<uint8_t> inletPortFace;
};

struct Evaluation {
  std::vector<double> wNext;
  cc::ConductionSolution sol;
  std::vector<cc::RobinFace> robin;
  SinglePhaseSplitResult split;
  SinglePhaseHFieldResult hf;
  std::vector<std::vector<double>> Qraw;
  double qRes{INF};
  double fNorm{INF};
  std::vector<cc::NeumannSource> tecLoads;
  std::vector<double> stageWatts;
  bool heatClosed{false};
};

// Compare each branch's independently marched enthalpy gain with the heat its
// walls delivered. The absolute allowance covers roundoff near zero flow duty.
bool waterHeatClosed(const SinglePhaseSplitResult& split, double inletH,
                     const std::vector<std::vector<double>>& binHeat) {
  for (std::size_t i = 0; i < binHeat.size(); ++i) {
    const auto& march = split.results[i];
    double watts = 0, absWatts = 0, absDefect = 0;
    for (std::size_t j = 0; j < binHeat[i].size(); ++j) {
      const double hOut = j + 1 < march.h.size() ? march.h[j + 1] : march.exit.h;
      const double q = binHeat[i][j];
      watts += q;
      absWatts += std::abs(q);
      absDefect += std::abs(q - split.mdot[i] * (hOut - march.h[j]));
    }
    // Check both the port balance and the spatial heat distribution. Opposite
    // errors in two parts of a channel cannot cancel in the second check.
    const double liquidW = split.mdot[i] * (march.exit.h - inletH);
    if (!(std::abs(watts - liquidW) <= 1e-4 + 1e-3 * std::abs(watts) &&
          absDefect <= 1e-4 + 1e-3 * absWatts)) return false;
  }
  return true;
}

bool usableLiquidTable(const cryo::LiquidPropTable& t) {
  const auto n = t.T.size();
  if (n < 2 || t.h.size() != n || t.rho.size() != n || t.mu.size() != n ||
      t.k.size() != n || t.cp.size() != n || !(t.Tsat > 0)) return false;
  for (std::size_t i = 0; i < n; ++i) {
    if (!(t.T[i] > 0 && std::isfinite(t.T[i]) && std::isfinite(t.h[i]) &&
          t.rho[i] > 0 && std::isfinite(t.rho[i]) && t.mu[i] > 0 && std::isfinite(t.mu[i]) &&
          t.k[i] > 0 && std::isfinite(t.k[i]) && t.cp[i] > 0 && std::isfinite(t.cp[i]))) return false;
    if (i && !(t.T[i] > t.T[i - 1] && t.h[i] > t.h[i - 1])) return false;
  }
  const auto& curve = t.saturationByPressure;
  if (curve.size() == 1) return false;
  for (std::size_t i = 0; i < curve.size(); ++i) {
    if (!(curve[i][0] > 0 && std::isfinite(curve[i][0]) && curve[i][1] > 0 && std::isfinite(curve[i][1])))
      return false;
    if (i && !(curve[i][0] > curve[i - 1][0] && curve[i][1] >= curve[i - 1][1])) return false;
  }
  return true;
}

std::optional<double> liquidCeilingAt(const cryo::LiquidPropTable& t, double p) {
  const auto& curve = t.saturationByPressure;
  if (curve.empty()) return t.Tsat;
  if (!(p >= curve.front()[0] && p <= curve.back()[0])) return std::nullopt;
  const auto hi = std::lower_bound(curve.begin(), curve.end(), p,
      [](const auto& knot, double pressure) { return knot[0] < pressure; });
  if (hi == curve.begin()) return (*hi)[1];
  const auto& lo = *(hi - 1);
  const double f = (p - lo[0]) / ((*hi)[0] - lo[0]);
  return lo[1] + f * ((*hi)[1] - lo[1]);
}

}  // namespace

SinglePhaseCoupleOutcome runSinglePhaseChannels(const SinglePhaseCoupleArgs& args) {
  const cryo::PlateSimInput& input = args.input;
  const VoxelGrid& grid = args.grid;
  const cryo::LiquidPropTable& table = args.table;
  std::vector<cryo::SimWarning> warnings;
  const bool transient = args.prevT || args.dt != 0 || args.rhoCp != 0;
  const bool strict = args.tecFold != nullptr || args.requireConvergence || transient;
  const auto refuse = [&](const std::string& code, const std::string& reason) {
    warnings.push_back(fatal(code, reason));
    SinglePhaseCoupleOutcome out;
    out.warnings = std::move(warnings);
    return out;
  };

  auto progress = [&](double pct, const std::string& note) {
    if (args.onProgress) args.onProgress(std::optional<double>(pct), note);
  };

  if (!input.channels.has_value())
    return {false, {}, {}, 0, {}, {}, {fatal("CHANNEL_SPEC_INVALID", "channels spec absent")}};
  const cryo::ChannelFlowSpec& spec = *input.channels;
  if (strict && !usableLiquidTable(table))
    return refuse("SP_PROPS_RANGE", "The liquid-property table cannot support a coupled channel solve.");

  if (input.wettedMode != cryo::WettedMode::InternalChannels) {
    if (strict) return refuse("CHANNEL_MODE_UNSUPPORTED", "Detailed cooling requires an internal-channel plate.");
    return {false, {}, {}, 0, {}, {},
            {fatal("CHANNEL_MODE_UNSUPPORTED",
                   "Per-channel simulation requires wettedMode 'internalChannels' — fell back to "
                   "the uniform-h solve.")}};
  }
  const bool tinOk = spec.inletTemperature.has_value() && std::isfinite(*spec.inletTemperature);
  if (!(spec.mdotTotal > 0) || !std::isfinite(spec.inletPressure) ||
      !std::isfinite(spec.inletEnthalpy) || !tinOk) {
    if (strict) return refuse("CHANNEL_SPEC_INVALID", "Detailed cooling requires a valid flow rate and inlet state.");
    return {false, {}, {}, 0, {}, {},
            {fatal("CHANNEL_SPEC_INVALID",
                   "Invalid single-phase channel-flow spec (mdot=" + std::to_string(spec.mdotTotal) +
                       " kg/s, P=" + std::to_string(spec.inletPressure) +
                       " Pa) — fell back to the uniform-h solve.")}};
  }
  const double inletTemperature = *spec.inletTemperature;
  if (strict && (!(spec.inletPressure > 0) || !std::isfinite(spec.mdotTotal)))
    return refuse("CHANNEL_SPEC_INVALID", "The channel inlet pressure and mass flow must be positive and finite.");

  std::unique_ptr<cc::ConductionBackend> ownedBackend;
  cc::ConductionBackend* backend = args.backend;
  if (backend == nullptr) {
    ownedBackend = cc::makeConductionBackend(cc::BackendPreference::Cpu);
    backend = ownedBackend.get();
  }

  // --- geometry: sealed classification, labels, ports, faces ---------------------------------
  progress(16, "classifying voids (sealed ports)");
  // E18 2B.1 (spec 2B "Coordinate frame"): ports are plate-local, so resolveChannelPorts shifts
  // them by the plate mesh's bbox minimum before the seal, label and resolve steps. The minimum
  // comes from the mesh, never from grid.origin, which body and IHS layers move.
  // E14/M4: the seal stops at the original plate top, so room air above an upper component
  // stays VOID_OUTSIDE (absent bound ⇒ the shipped seal). E14/M0 (D-E13-21, fourth breakage):
  // addedLayers skips the body-augment space in the port-leak scan.
  ResolveChannelPortsResult resolved =
      resolveChannelPorts(grid, spec.inlet, spec.outlet, meshBounds(input.mesh).min,
                          args.addedLayers, args.plateTopLayer);
  const std::vector<uint8_t>& cls = resolved.cls;

  cc::GridView gridView{static_cast<int64_t>(grid.nx), static_cast<int64_t>(grid.ny),
                        static_cast<int64_t>(grid.nz), grid.dx, &grid.solid};
  const cc::BoundaryFaces faces =
      // E14/M0 (D-E13-21 breakage 1): the D-E8γ-1 load-face region — body faces are adiabatic,
      // never ambient. 0 (no bodies placed) ⇒ byte-identically the shipped isBottomPlane rule.
      cc::collectBoundaryFaces(gridView, cls, cc::WettedMode::InternalChannels, args.addedLayers,
                               args.loadFaceMask);

  const std::vector<int32_t>& compId = resolved.labeled.compId;
  const int32_t count = resolved.labeled.count;
  ResolvePortsResult& ports = resolved.ports;
  for (auto& w : ports.warnings) warnings.push_back(w);
  for (const auto& w : ports.warnings)
    if (w.severity == cryo::WarningSeverity::Critical) return {false, {}, {}, 0, {}, {}, warnings};
  if (strict) {
    // resolvePorts returns both cell lists in index order, including snapped ports.
    for (std::size_t i = 0; i < ports.inletCells.size(); ++i) {
      const auto& outlets = ports.outletCells[i];
      for (const auto cell : ports.inletCells[i])
        if (std::binary_search(outlets.begin(), outlets.end(), cell))
          return refuse("CHANNEL_SPEC_INVALID", "The inlet and outlet share channel cells. Place distinct ports.");
    }
  }
  if (ports.fedChannelIds.empty()) {
    if (strict) return refuse("CHANNEL_NONE_FED", "No channel connects both port regions.");
    warnings.push_back(
        fatal("CHANNEL_NONE_FED", "No channel is fed by both port regions — uniform-h fallback."));
    return {false, {}, {}, 0, {}, {}, warnings};
  }

  const double dx = grid.dx;
  const double faceArea = dx * dx;
  const int64_t total =
      static_cast<int64_t>(grid.nx) * static_cast<int64_t>(grid.ny) * static_cast<int64_t>(grid.nz);

  std::vector<int32_t> compToCh(static_cast<std::size_t>(count), -1);
  for (std::size_t i = 0; i < ports.fedChannelIds.size(); ++i)
    compToCh[static_cast<std::size_t>(ports.fedChannelIds[i])] = static_cast<int32_t>(i);
  const int nCh = static_cast<int>(ports.fedChannelIds.size());

  std::vector<std::vector<int32_t>> chFaceSolid(static_cast<std::size_t>(nCh));
  std::vector<std::vector<int32_t>> chFaceVoid(static_cast<std::size_t>(nCh));
  std::vector<int64_t> fallbackFaces;
  for (std::size_t f = 0; f < faces.wetted.size(); ++f) {
    const int64_t vc = faces.wettedVoid[f];
    const int32_t ch =
        (vc >= 0 && compId[static_cast<std::size_t>(vc)] >= 0)
            ? compToCh[static_cast<std::size_t>(compId[static_cast<std::size_t>(vc)])]
            : -1;
    if (ch >= 0) {
      chFaceSolid[static_cast<std::size_t>(ch)].push_back(static_cast<int32_t>(faces.wetted[f]));
      chFaceVoid[static_cast<std::size_t>(ch)].push_back(static_cast<int32_t>(vc));
    } else {
      fallbackFaces.push_back(faces.wetted[f]);
    }
  }
  const double wettedArea = static_cast<double>(faces.wetted.size()) * faceArea;

  progress(20, "parameterizing channels");
  std::vector<std::vector<int32_t>> chCells(static_cast<std::size_t>(nCh));
  for (int64_t idx = 0; idx < total; ++idx) {
    const int32_t c = compId[static_cast<std::size_t>(idx)];
    if (c >= 0 && compToCh[static_cast<std::size_t>(c)] >= 0)
      chCells[static_cast<std::size_t>(compToCh[static_cast<std::size_t>(c)])].push_back(
          static_cast<int32_t>(idx));
  }

  std::vector<ChannelGeom> geoms;
  geoms.reserve(static_cast<std::size_t>(nCh));
  int64_t faceOffset = 0;
  for (int i = 0; i < nCh; ++i) {
    ChannelGeom g;
    g.id = i;
    g.cells = chCells[static_cast<std::size_t>(i)];
    g.faceSolidCell = chFaceSolid[static_cast<std::size_t>(i)];
    g.faceVoidCell = chFaceVoid[static_cast<std::size_t>(i)];
    ChannelGeodesicInput gi;
    gi.nx = static_cast<int64_t>(grid.nx);
    gi.ny = static_cast<int64_t>(grid.ny);
    gi.nz = static_cast<int64_t>(grid.nz);
    gi.dx = dx;
    gi.cells = g.cells;
    gi.inletCells = ports.inletCells[static_cast<std::size_t>(i)];
    gi.outletCells = ports.outletCells[static_cast<std::size_t>(i)];
    gi.faceSolidCell = g.faceSolidCell;
    gi.faceVoidCell = g.faceVoidCell;
    g.bins = channelGeodesic(gi);
    g.duct = ductShapeFromSection(g.bins, dx, ductSectionFromVoxels(gi, g.bins));
    {
      // E18 2D.8 amendment: flag the walls of the inlet port region by their void cell.
      std::vector<int32_t> inletSorted(gi.inletCells.begin(), gi.inletCells.end());
      std::sort(inletSorted.begin(), inletSorted.end());
      g.inletPortFace.assign(g.faceVoidCell.size(), 0);
      for (std::size_t f = 0; f < g.faceVoidCell.size(); ++f)
        g.inletPortFace[f] =
            std::binary_search(inletSorted.begin(), inletSorted.end(), g.faceVoidCell[f]) ? 1 : 0;
    }
    g.binFaceCount.assign(static_cast<std::size_t>(g.bins.nBins), 0.0);
    for (std::size_t f = 0; f < g.bins.binOfFace.size(); ++f) {
      const int16_t j = g.bins.binOfFace[f];
      g.binFaceCount[static_cast<std::size_t>(j < 0 ? g.bins.nBins - 1 : j)] += 1;
    }
    g.faceOffset = faceOffset;
    faceOffset += static_cast<int64_t>(g.faceSolidCell.size());
    if (g.bins.branched) {
      warnings.push_back(topologyBranched(i));
    } else if (g.duct.legs > 1) {
      // E18 2D.8: a connected cavity of N > 1 parallel legs runs one leg's shape at an equal
      // split; say so. A branched channel keeps its own warning and the square's values (spec 2D).
      warnings.push_back(spParallelLegs(i, g.duct.legs));
    }
    geoms.push_back(std::move(g));
  }
  const int64_t nFacesTotal = faceOffset;

  double minAVox = INF;
  for (const auto& g : geoms)
    for (int64_t j = 0; j < g.bins.nBins; ++j)
      // Per leg (E18 2D.8): a bin of N parallel legs holds N sections.
      minAVox = std::min(minAVox, g.bins.A[static_cast<std::size_t>(j)] / g.duct.legs / (dx * dx));
  if (minAVox < 3) warnings.push_back(resolutionLow(minAVox));

  // --- properties + duty state ---------------------------------------------------------------
  LiquidInterp interp(table);
  if (strict && (spec.inletEnthalpy < table.h.front() || spec.inletEnthalpy > table.h.back() ||
                 std::abs(interp.TfromH(spec.inletEnthalpy) - inletTemperature) > W_TOL_K))
    return refuse("SP_PROPS_RANGE", "The inlet temperature and enthalpy must describe the same tabulated liquid state.");
  const double pFloor = cryo::SP_PRESSURE_FLOOR_FRACTION * spec.inletPressure;
  const int maxOuter = std::min(30, std::max(2, spec.maxOuterIterations.value_or(strict ? 30 : 12)));

  const int64_t fedFaceCount = nFacesTotal;
  const double q0 =
      fedFaceCount > 0 ? std::max(0.0, args.appliedPower) / (static_cast<double>(fedFaceCount) * faceArea) : 0.0;
  std::vector<std::vector<double>> Q(static_cast<std::size_t>(nCh));
  for (int i = 0; i < nCh; ++i) {
    const auto& g = geoms[static_cast<std::size_t>(i)];
    std::vector<double> arr(static_cast<std::size_t>(g.bins.nBins), 0.0);
    for (int64_t j = 0; j < g.bins.nBins; ++j)
      arr[static_cast<std::size_t>(j)] = q0 * g.binFaceCount[static_cast<std::size_t>(j)] * faceArea;
    Q[static_cast<std::size_t>(i)] = std::move(arr);
  }

  std::vector<double> meanAreas(static_cast<std::size_t>(nCh), 0.0);
  for (int i = 0; i < nCh; ++i) {
    const auto& g = geoms[static_cast<std::size_t>(i)];
    double s = 0;
    for (int64_t j = 0; j < g.bins.nBins; ++j) s += g.bins.A[static_cast<std::size_t>(j)];
    meanAreas[static_cast<std::size_t>(i)] = s / static_cast<double>(g.bins.nBins);
  }

  std::vector<double> lastMdot;
  bool hasLastMdot = false;
  auto runSplit = [&]() -> SinglePhaseSplitResult {
    SplitOptions opts;
    if (hasLastMdot) opts.initialMdot = lastMdot;
    SinglePhaseSplitResult r = splitFlowSinglePhase(
        spec.mdotTotal, meanAreas,
        [&](int i, double m) -> SinglePhaseMarchResult {
          SinglePhaseMarchInput mi;
          mi.mdot = m;
          mi.bins = &geoms[static_cast<std::size_t>(i)].bins;
          mi.inletP = spec.inletPressure;
          mi.inletH = spec.inletEnthalpy;
          mi.Q = Q[static_cast<std::size_t>(i)];
          mi.interp = &interp;
          mi.pFloor = pFloor;
          mi.duct = &geoms[static_cast<std::size_t>(i)].duct;
          mi.channelFlux = true;  // E18 2D.8: the binned areas never set a flux on the voxel grid
          return marchSinglePhaseChannel(mi);
        },
        opts);
    lastMdot = r.mdot;
    hasLastMdot = true;
    return r;
  };

  auto buildRobin = [&](const SinglePhaseHFieldResult& hf) -> std::vector<cc::RobinFace> {
    std::vector<cc::RobinFace> robin;
    for (int i = 0; i < nCh; ++i) {
      const auto& g = geoms[static_cast<std::size_t>(i)];
      const auto& c = hf.channels[static_cast<std::size_t>(i)];
      for (std::size_t f = 0; f < g.faceSolidCell.size(); ++f)
        robin.push_back({static_cast<int64_t>(g.faceSolidCell[f]), c.h[f], c.Tf[f]});
    }
    for (const int64_t cell : fallbackFaces)
      robin.push_back({cell, input.hCoolant, input.Tcoolant});
    const bool ambientValid = input.hAmbient.has_value() && input.Tambient.has_value() &&
                              *input.hAmbient > 0 && std::isfinite(*input.Tambient);
    if (ambientValid) {
      for (const int64_t cell : faces.exteriorUnwetted)
        robin.push_back({cell, *input.hAmbient, *input.Tambient});
    }
    return robin;
  };

  auto sampleWall = [&](const std::vector<double>& T) -> std::vector<double> {
    std::vector<double> w(static_cast<std::size_t>(nFacesTotal), 0.0);
    for (int i = 0; i < nCh; ++i) {
      const auto& g = geoms[static_cast<std::size_t>(i)];
      for (std::size_t f = 0; f < g.faceSolidCell.size(); ++f) {
        const double v = T[static_cast<std::size_t>(g.faceSolidCell[f])];
        w[static_cast<std::size_t>(g.faceOffset) + f] = std::isfinite(v) ? v : input.Tcoolant;
      }
    }
    return w;
  };

  struct DutyOut {
    std::vector<std::vector<double>> Qraw;
    double duty{0};
  };
  auto extractDuty = [&](const std::vector<double>& T, const SinglePhaseHFieldResult& hf) -> DutyOut {
    DutyOut out;
    out.Qraw.resize(static_cast<std::size_t>(nCh));
    for (int i = 0; i < nCh; ++i)
      out.Qraw[static_cast<std::size_t>(i)].assign(
          static_cast<std::size_t>(geoms[static_cast<std::size_t>(i)].bins.nBins), 0.0);
    double duty = 0;
    for (int i = 0; i < nCh; ++i) {
      const auto& g = geoms[static_cast<std::size_t>(i)];
      const auto& c = hf.channels[static_cast<std::size_t>(i)];
      for (std::size_t f = 0; f < g.faceSolidCell.size(); ++f) {
        const double Tc = T[static_cast<std::size_t>(g.faceSolidCell[f])];
        if (!std::isfinite(Tc)) continue;
        const double q = c.h[f] * faceArea * (Tc - c.Tf[f]);
        const int16_t j = g.bins.binOfFace[f];
        out.Qraw[static_cast<std::size_t>(i)][static_cast<std::size_t>(j < 0 ? g.bins.nBins - 1 : j)] += q;
        duty += q;
      }
    }
    out.duty = duty;
    return out;
  };

  // One frozen mask for every rung and the final polish solve — see the two-phase couple.cpp
  // note: it retires the per-rung ~25 MB copy and lets AssemblyCache match by pointer identity
  // instead of content-scanning the mask on every solve of the ladder.
  if (transient && !(args.prevT && args.prevT->size() == grid.solid.size() &&
                     args.dt > 0 && std::isfinite(args.dt) && args.rhoCp > 0 && std::isfinite(args.rhoCp)))
    return refuse("CHANNEL_CONDUCTION_FAILED", "Incomplete backward-Euler storage data for the water-cooled plate.");

  cc::ConductionProblem problem;
  problem.nx = grid.nx;
  problem.ny = grid.ny;
  problem.nz = grid.nz;
  problem.dx = dx;
  problem.solid = args.solidMask ? args.solidMask : cc::freezeMask(std::vector<std::uint8_t>(grid.solid));
  problem.k = input.material.k;
  problem.cellK = args.cellK;
  problem.interfaces = args.interfaces;
  problem.maxIterations = input.maxIterations.value_or(5000);
  problem.prevT = args.prevT;
  problem.rhoCp = args.rhoCp;
  problem.dt = args.dt;
  // Absolute temperatures enter the BE mass RHS. Resolve small changes around
  // that baseline at short steps before testing the independent heat ledger.
  const double strictTol = std::min(transient ? 1e-11 : 1e-8, input.tolerance.value_or(FINAL_TOL));
  problem.tolerance = strict ? strictTol : LADDER_TOL;

  std::vector<double> prevT;
  std::vector<std::vector<double>> prevQraw;
  bool hasPrevQraw = false;

  auto evalG = [&](const std::vector<double>* w) -> Evaluation {
    Evaluation ev;
    ev.split = runSplit();
    std::vector<SinglePhaseFieldPack> packs(static_cast<std::size_t>(nCh));
    for (int i = 0; i < nCh; ++i) {
      auto& g = geoms[static_cast<std::size_t>(i)];
      SinglePhaseFieldPack& pk = packs[static_cast<std::size_t>(i)];
      pk.bins = &g.bins;
      pk.march = &ev.split.results[static_cast<std::size_t>(i)];
      pk.faceSolidCell = &g.faceSolidCell;
      pk.binOfFace = &g.bins.binOfFace;
      pk.duct = &g.duct;
      // E18 2D.8: the channel flux the march ran at (the split returns the ṁ its results used).
      pk.channelG = ev.split.mdot[static_cast<std::size_t>(i)] / g.duct.areaC;
      // E18 2D.8 amendment: the inlet port region's walls take the developed h.
      pk.inletPortFace = &g.inletPortFace;
    }
    SinglePhaseHFieldOptions opts;
    opts.interp = &interp;
    ev.hf = evaluateSinglePhaseHField(packs, opts);
    ev.robin = buildRobin(ev.hf);

    problem.robin = ev.robin;
    if (args.tecFold) {
      ev.tecLoads = args.tecFold->neumannFor(prevT.empty() ? args.prevT.get() : &prevT);
      ev.stageWatts = args.tecFold->depositedWatts();
    }
    problem.neumann = args.tecFold ? ev.tecLoads : args.neumann;
    problem.initialT = prevT.empty() && args.prevT ? args.prevT : cc::freezeField(std::vector<double>(prevT));
    ev.sol = backend->solve(problem, args.threadCount);
    if (ev.sol.T.size() != grid.solid.size() || (strict && !ev.sol.ok)) return ev;

    const DutyOut d = extractDuty(ev.sol.T, ev.hf);
    ev.Qraw = d.Qraw;
    ev.heatClosed = !strict || (ev.split.converged &&
        waterHeatClosed(ev.split, spec.inletEnthalpy, ev.Qraw) &&
        (!args.tecFold || args.tecFold->matchesDepositedHeat(ev.sol.T, ev.stageWatts)));

    double qRes = INF;
    if (hasPrevQraw) {
      qRes = 0;
      for (int i = 0; i < nCh; ++i) {
        double cur = 0, prev = 0;
        for (std::size_t j = 0; j < ev.Qraw[static_cast<std::size_t>(i)].size(); ++j) {
          cur += ev.Qraw[static_cast<std::size_t>(i)][j];
          prev += prevQraw[static_cast<std::size_t>(i)][j];
        }
        const double rel = std::abs(cur - prev) /
                           std::max(std::abs(prev), 0.02 * std::max(args.appliedPower, 1.0));
        if (rel > qRes) qRes = rel;
      }
    }
    ev.qRes = qRes;

    prevQraw = ev.Qraw;
    hasPrevQraw = true;
    prevT = ev.sol.T;

    for (int i = 0; i < nCh; ++i) {
      auto& q = Q[static_cast<std::size_t>(i)];
      const auto& qn = ev.Qraw[static_cast<std::size_t>(i)];
      for (std::size_t j = 0; j < q.size(); ++j) q[j] = OMEGA_Q * qn[j] + (1 - OMEGA_Q) * q[j];
    }

    ev.wNext = sampleWall(ev.sol.T);
    double fNorm = 0;
    if (w != nullptr) {
      for (int64_t f = 0; f < nFacesTotal; ++f)
        fNorm = std::max(fNorm, std::abs(ev.wNext[static_cast<std::size_t>(f)] - (*w)[static_cast<std::size_t>(f)]));
    } else {
      fNorm = INF;
    }
    ev.fNorm = fNorm;
    return ev;
  };

  // --- bootstrap + damped-Picard fixed point -------------------------------------------------
  progress(26, "bootstrap conduction solve");
  if (args.cancelled && args.cancelled()) return refuse("CHANNEL_CONDUCTION_FAILED", "Channel solve cancelled.");
  int evals = 0;
  Evaluation boot = evalG(nullptr);
  evals++;
  if (boot.wNext.empty() && (strict || !boot.sol.ok))
    return refuse("CHANNEL_CONDUCTION_FAILED", "Single-phase conduction failed. " + boot.sol.error);
  if (!boot.sol.ok && !boot.sol.error.empty()) {
    warnings.push_back(fatal("CHANNEL_CONDUCTION_FAILED",
                             "Single-phase conduction solve failed (" + boot.sol.error +
                                 ") — uniform-h fallback."));
    return {false, {}, {}, 0, {}, {}, warnings};
  }
  std::vector<double> w = boot.wNext;

  Evaluation accepted;
  bool haveAccepted = false;
  Evaluation best;
  bool haveBest = false;
  bool converged = false;
  int growthStreak = 0;
  double prevFNorm = INF;

  while (evals < maxOuter) {
    if (args.cancelled && args.cancelled()) return refuse("CHANNEL_CONDUCTION_FAILED", "Channel solve cancelled.");
    progress(30 + std::round((55.0 * evals) / maxOuter),
             "outer evaluation " + std::to_string(evals + 1) + "/" + std::to_string(maxOuter));
    Evaluation ev = evalG(&w);
    evals++;
    if (ev.wNext.size() != w.size() || (strict && !ev.sol.ok))
      return refuse("CHANNEL_CONDUCTION_FAILED", "Single-phase conduction failed. " + ev.sol.error);
    std::vector<double> f(static_cast<std::size_t>(nFacesTotal));
    for (int64_t i = 0; i < nFacesTotal; ++i)
      f[static_cast<std::size_t>(i)] = ev.wNext[static_cast<std::size_t>(i)] - w[static_cast<std::size_t>(i)];

    if (!strict && (!haveBest || ev.fNorm < best.fNorm)) {
      best = ev;
      haveBest = true;
    }
    if (ev.fNorm < W_TOL_K && ev.qRes < Q_TOL_REL && ev.heatClosed) {
      accepted = std::move(ev);
      haveAccepted = true;
      converged = true;
      break;
    }

    if (ev.fNorm > prevFNorm) growthStreak++;
    else growthStreak = 0;
    prevFNorm = ev.fNorm;

    w = axpy(w, f, growthStreak >= 2 ? SAFEGUARD_OMEGA : PICARD_OMEGA);
    if (growthStreak >= 2) growthStreak = 0;
  }

  if (!haveAccepted) {
    if (strict) {
      if (args.tecFold)
        warnings.push_back({"TEC_NOT_CONVERGED", cryo::WarningSeverity::Warning,
                            "No self-consistent water-cooled TEC operating point was found within the iteration limit."});
      return refuse("CHANNEL_CONDUCTION_FAILED",
                    "The water, wall temperatures and applied heat did not converge within the channel iteration limit.");
    }
    accepted = best;
    haveAccepted = true;
    warnings.push_back(outerNotConverged(accepted.fNorm, evals));
  }

  // --- final polish solve at 1e-6 with the accepted robin set --------------------------------
  progress(90, "final conduction solve");
  if (args.cancelled && args.cancelled()) return refuse("CHANNEL_CONDUCTION_FAILED", "Channel solve cancelled.");
  problem.robin = accepted.robin;
  problem.neumann = args.tecFold ? accepted.tecLoads : args.neumann;
  problem.tolerance = strict ? strictTol : std::min(FINAL_TOL, input.tolerance.value_or(FINAL_TOL));
  problem.initialT = cc::freezeField(std::move(accepted.sol.T));
  cc::ConductionSolution solF = backend->solve(problem, args.threadCount);
  if (args.cancelled && args.cancelled()) return refuse("CHANNEL_CONDUCTION_FAILED", "Channel solve cancelled.");
  if (solF.T.size() != grid.solid.size() || (strict && (!solF.ok || solF.excludedPower != 0)))
    return refuse("CHANNEL_CONDUCTION_FAILED", "The final water-cooled conduction solve failed or excluded a heat source. " + solF.error);
  const DutyOut finalDuty = extractDuty(solF.T, accepted.hf);
  const std::vector<std::vector<double>>& QF = finalDuty.Qraw;
  if (strict && (!waterHeatClosed(accepted.split, spec.inletEnthalpy, QF) ||
                 (args.tecFold && !args.tecFold->matchesDepositedHeat(solF.T, accepted.stageWatts))))
    return refuse("CHANNEL_CONDUCTION_FAILED", "The final wall flux and deposited heat disagree with the coupled operating point.");

  // --- warnings from the accepted hydraulics (NO Ledinegg on this path) -----------------------
  const SinglePhaseSplitResult& aSplit = accepted.split;
  const SinglePhaseHFieldResult& aHf = accepted.hf;
  if (!aSplit.converged) warnings.push_back(splitNotConverged(aSplit.spread));
  if (aSplit.ratio > 1.5) warnings.push_back(flowMaldistribution(aSplit.ratio));
  for (int i = 0; i < nCh; ++i) {
    if (aSplit.results[static_cast<std::size_t>(i)].pressureFloored) {
      warnings.push_back(marchPressureFloor(i));
      if (strict) return {false, {}, {}, 0, {}, {}, std::move(warnings)};
    }
  }

  // --- assemble PlateChannelsResult ----------------------------------------------------------
  std::vector<int32_t> channelId(static_cast<std::size_t>(total), -1);
  std::vector<int16_t> sBin(static_cast<std::size_t>(total), -1);
  for (int i = 0; i < nCh; ++i) {
    const auto& g = geoms[static_cast<std::size_t>(i)];
    for (std::size_t c = 0; c < g.cells.size(); ++c) {
      channelId[static_cast<std::size_t>(g.cells[c])] = i;
      sBin[static_cast<std::size_t>(g.cells[c])] = g.bins.binOfCell[c];
    }
  }

  std::vector<cryo::ChannelResult> channelResults;
  channelResults.reserve(static_cast<std::size_t>(nCh));
  for (int i = 0; i < nCh; ++i) {
    const auto& g = geoms[static_cast<std::size_t>(i)];
    const SinglePhaseMarchResult& m = aSplit.results[static_cast<std::size_t>(i)];
    const SinglePhaseHFieldChannelOut& ch = aHf.channels[static_cast<std::size_t>(i)];
    const int64_t nB = g.bins.nBins;
    std::vector<double> s(static_cast<std::size_t>(nB));
    std::vector<double> qpp(static_cast<std::size_t>(nB));
    // x is meaningless on the single-phase path — zeros; exitQuality=nullopt is the signal.
    std::vector<double> x(static_cast<std::size_t>(nB), 0.0);
    for (int64_t j = 0; j < nB; ++j) {
      s[static_cast<std::size_t>(j)] = (static_cast<double>(j) + 0.5) * g.bins.ds;
      qpp[static_cast<std::size_t>(j)] =
          g.binFaceCount[static_cast<std::size_t>(j)] > 0
              ? QF[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] /
                    (g.binFaceCount[static_cast<std::size_t>(j)] * faceArea)
              : 0.0;
    }
    double hSum = 0;
    for (std::size_t f = 0; f < ch.h.size(); ++f) hSum += ch.h[f];
    cryo::ChannelResult cr;
    cr.id = i;
    cr.cellCount = static_cast<int>(g.cells.size());
    cr.length = g.bins.L;
    cr.volume = g.bins.volume;
    cr.avgHydraulicDiameter = g.bins.avgDh;
    cr.mdot = aSplit.mdot[static_cast<std::size_t>(i)];
    cr.dP = m.dP;
    cr.exitQuality = std::nullopt;
    cr.exitSuperheat = 0;
    cr.dryout = false;
    cr.dryoutS = std::nullopt;
    cr.dryoutMarginK = 0;
    cr.hMean = !ch.h.empty() ? hSum / static_cast<double>(ch.h.size()) : 0.0;
    cr.charge = m.charge;
    cr.s = std::move(s);
    cr.h = ch.hBinMean;
    cr.x = std::move(x);
    cr.P = m.P;
    cr.Tf = m.T;
    cr.qpp = std::move(qpp);
    cr.phase = cryo::ChannelPhase::SinglePhase;
    // E18 2D.4 ([F] ruling 30(c)): the dP split, post-assigned only where the floor did not act
    // and the drop was not clamped at zero, so the three parts sum to cr.dP. A floored channel keeps
    // the CHANNEL_MARCH_PRESSURE_FLOOR warning above and carries no split.
    if (!m.pressureFloored && spec.inletPressure - m.exit.P >= 0)
      cr.dPParts = cryo::ChannelDpParts{m.dpFriction, m.dpPorts, m.dpAccel};
    channelResults.push_back(std::move(cr));
  }

  double mh = 0;
  for (int i = 0; i < nCh; ++i) {
    mh += aSplit.mdot[static_cast<std::size_t>(i)] * aSplit.results[static_cast<std::size_t>(i)].exit.h;
  }
  const double hMix = mh / spec.mdotTotal;
  // Enthalpy-conserving mixed exit temperature: stream mixing conserves ENTHALPY, so the mixed T is
  // T(hMix) via the inverted h column — NOT a flow-weighted mean of per-channel exit T. Review
  // physics#2 / D-E7-10.
  const double mixedExitTemperature = interp.TfromH(hMix);

  const double appliedW = args.tecFold ? args.tecFold->appliedPower(accepted.stageWatts) : args.appliedPower;
  if (strict) {
    // Fed walls are first in buildRobin. Measure their transported heat at the ports;
    // unfed cavities and ambient lose heat through their own distinct boundary faces.
    double removedW = spec.mdotTotal * (hMix - spec.inletEnthalpy);
    for (std::size_t i = static_cast<std::size_t>(nFacesTotal); i < accepted.robin.size(); ++i) {
      const auto& f = accepted.robin[i];
      removedW += f.h * faceArea * (solF.T[static_cast<std::size_t>(f.cell)] - f.Tf);
    }
    double storedW = 0;
    if (transient) {
      const double capacity = args.rhoCp * faceArea * dx;
      double storedJ = 0;
      for (std::size_t i = 0; i < grid.solid.size(); ++i)
        if (grid.solid[i] && std::isfinite(solF.T[i])) storedJ += capacity * (solF.T[i] - (*args.prevT)[i]);
      storedW = storedJ / args.dt;
    }
    const double scaleW = std::max({std::abs(appliedW), std::abs(removedW), std::abs(storedW)});
    if (!(std::abs(appliedW - removedW - storedW) <= 1e-3 + 0.01 * scaleW))
      return refuse("CHANNEL_CONDUCTION_FAILED", "The supplied heat, liquid uptake, boundary losses and solid storage did not balance.");
  }

  // --- honesty warnings: boiling onset + high exit ΔT ----------------------------------------
  double peakWallT = -INF;
  for (int i = 0; i < nCh; ++i) {
    const auto& g = geoms[static_cast<std::size_t>(i)];
    std::vector<double> ceiling;
    if (strict) {
      const auto& m = aSplit.results[static_cast<std::size_t>(i)];
      ceiling.reserve(m.P.size());
      for (std::size_t j = 0; j < m.P.size(); ++j) {
        const bool last = j + 1 == m.P.size();
        const double pExit = last ? m.exit.P : m.P[j + 1];
        const auto tStart = liquidCeilingAt(table, m.P[j]);
        const auto tEnd = liquidCeilingAt(table, pExit);
        if (!tStart || !tEnd) return refuse("SP_PROPS_RANGE", "A channel pressure left the tabulated saturation range.");
        ceiling.push_back(std::min(*tStart, *tEnd));
        if (std::max(m.T[j], last ? m.exit.T : m.T[j + 1]) >= ceiling.back()) {
          warnings.push_back(spBoilingOnset(std::max(m.T[j], last ? m.exit.T : m.T[j + 1]), ceiling.back()));
          return refuse("CHANNEL_MODE_UNSUPPORTED", "Liquid reached its single-phase limit at the local channel pressure.");
        }
      }
    }
    for (std::size_t f = 0; f < g.faceSolidCell.size(); ++f) {
      const double v = solF.T[static_cast<std::size_t>(g.faceSolidCell[f])];
      if (std::isfinite(v) && v > peakWallT) peakWallT = v;
      if (strict) {
        const auto bin = g.bins.binOfFace[f];
        const auto j = static_cast<std::size_t>(bin < 0 ? g.bins.nBins - 1 : bin);
        if (!(v < ceiling[j])) {
          warnings.push_back(spBoilingOnset(v, ceiling[j]));
          return refuse("CHANNEL_MODE_UNSUPPORTED", "The copper wall reached the single-phase limit at the local channel pressure.");
        }
      }
    }
  }
  if (peakWallT > table.Tsat || (strict && inletTemperature >= table.Tsat)) {
    warnings.push_back(spBoilingOnset(peakWallT, table.Tsat));
    if (strict) return refuse("CHANNEL_MODE_UNSUPPORTED", "The channel operating point is outside the single-phase regime.");
  }
  const double subcooling = table.Tsat - inletTemperature;
  const double exitDt = mixedExitTemperature - inletTemperature;
  if (subcooling > 0 && exitDt >= HIGH_EXIT_DT_FRACTION * subcooling)
    warnings.push_back(spHighExitDt(exitDt, subcooling));

  // Props-range honesty flag (review physics#1 / parity#4): any liquid-property lookup that left
  // the tabulated band during the solve set the sticky LiquidInterp clamp flags. Mirror the
  // two-phase PROPS_TABLE_CLAMP pattern — one emission per solve.
  if (strict) {
    // Split trials can temporarily query a clamped state. Only the accepted
    // march supplies the h field and branch outlets of the physical solution.
    const auto inBand = [&](double h) { return h >= table.h.front() && h <= table.h.back(); };
    if (!(inletTemperature >= table.T.front() && inletTemperature <= table.T.back()))
      return refuse("SP_PROPS_RANGE", "The inlet temperature lies outside the tabulated liquid range.");
    for (const auto& branch : aSplit.results)
      if (!inBand(branch.exit.h) || !std::all_of(branch.h.begin(), branch.h.end(), inBand))
        return refuse("SP_PROPS_RANGE", "A converged channel enthalpy lies outside the tabulated liquid range.");
  } else if (interp.clampedLow() || interp.clampedHigh())
    warnings.push_back(spPropsRangeClamp(table.fluid));

  int64_t maxNBins = 0;
  for (const auto& g : geoms) maxNBins = std::max(maxNBins, g.bins.nBins);

  cryo::PlateChannelsResult channels;
  channels.channels = std::move(channelResults);
  channels.nBins = static_cast<int>(maxNBins);
  channels.totalDP = aSplit.dPCommon;
  channels.mixedExitEnthalpy = hMix;
  channels.mixedExitSuperheat = 0;
  channels.duty = finalDuty.duty;
  channels.outerIterations = evals;
  channels.converged = converged;
  channels.channelId = std::move(channelId);
  channels.sBin = std::move(sBin);
  channels.phase = cryo::ChannelPhase::SinglePhase;
  channels.mixedExitTemperature = mixedExitTemperature;

  std::vector<cryo::SolveAudit> audits = {
      {cryo::AuditLevel::OuterCHT, evals, maxOuter, accepted.fNorm, converged},
      {cryo::AuditLevel::FlowSplit, aSplit.iterations, 12, aSplit.spread, aSplit.converged},
      {cryo::AuditLevel::ChannelMarch, static_cast<int>(maxNBins), 200, 0.0, true},
      {cryo::AuditLevel::WallFlux, 0, 0, 0.0, true},
      {cryo::AuditLevel::Cg, static_cast<int>(solF.iterations), input.maxIterations.value_or(5000),
       solF.residual, solF.ok}};

  cryo::ResultProvenance provenance;
  provenance.backend = cryo::Backend::Native;
  provenance.precisionF64 = true;
  provenance.deterministicByte = true;
  provenance.engineVersion = E7_SP_ENGINE_VERSION_NATIVE;
  provenance.audits = std::move(audits);

  SinglePhaseCoupleOutcome out;
  out.appliedPower = appliedW;
  if (args.tecFold) {
    auto stages = args.tecFold->finalize(solF.T);
    out.tecStages = std::move(stages.stages);
    out.depositedStageWatts = std::move(accepted.stageWatts);
    out.coldByRect = std::move(stages.coldByRect);
    for (auto& warning : stages.warnings) warnings.push_back(std::move(warning));
    provenance.engineVersion = cryo::E7_SP_TEC_ENGINE_VERSION;
    provenance.tecEngineVersion = cryo::E7_TEC_ENGINE_VERSION;
  }
  out.ok = true;
  out.sol = std::move(solF);
  out.robin = accepted.robin;
  out.wettedArea = wettedArea;
  out.channels = std::move(channels);
  out.provenance = std::move(provenance);
  out.warnings = std::move(warnings);
  return out;
}

}  // namespace cryo::plate
