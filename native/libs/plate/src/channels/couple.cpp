// ============================================================================================
// couple.cpp — E1 outer coupling orchestrator (N4.3, [F]). 1:1 port of
// src/engine/plate/channels/couple.ts (version: E1_ENGINE_VERSION, couple.hpp). See couple.hpp for
// the scheme statement.
//
// The outer problem is the fixed point G: T_w → T_w′ on the wall-temperature field at the fed
// wetted faces. Scheme (as shipped): damped Picard on the wall field with the GW E/S factors
// frozen at the LAGGED bin flux, full ω=1 steps, growth safeguard (2 consecutive ‖f‖∞ increases
// → one 0.25·f step), duty under-relax ω=0.5 with the E/S lag reading the RAW previous
// extraction, gates walls < 0.05 K AND per-channel duty totals < 1%. Anderson(3) is NOT
// implemented here (flag-gated experiment only; excluded from every gate).
//
// Conduction goes through the ConductionBackend interface (CPU-f64 by default; a GPU-f64 backend
// swaps in behind the same interface — build order (a) CPU first, (b) GPU swap). The reductions
// and the wall/duty extraction are index-ordered f64, so the coupled solve is byte-identical on
// rerun per backend (cross-backend GPU-vs-CPU is toleranced, never byte).
// ============================================================================================
#include "cryo/plate/channels/couple.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>

#include "cryo/plate/channels/correlations.hpp"
#include "cryo/plate/channels/flowSplit.hpp"
#include "cryo/plate/channels/geodesic.hpp"
#include "cryo/plate/channels/hField.hpp"
#include "cryo/plate/channels/label.hpp"
#include "cryo/plate/stl.hpp"  // meshBounds — the plate-local port frame (E18 2B.1)
#include "cryo/plate/channels/march.hpp"
#include "cryo/plate/channels/satTable.hpp"
#include "cryo/plate/channels/warnings.hpp"
#include "faces.hpp"  // cryo::conduction::{GridView, BoundaryFaces, collectBoundaryFaces, WettedMode}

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
constexpr double INF = std::numeric_limits<double>::infinity();

cryo::SimWarning fatal(const std::string& code, const std::string& message) {
  return cryo::SimWarning{code, cryo::WarningSeverity::Critical, message};
}

/// w + ω·f (fresh array — histories keep their snapshots).
std::vector<double> axpy(const std::vector<double>& w, const std::vector<double>& f, double omega) {
  std::vector<double> out(w.size());
  for (std::size_t i = 0; i < w.size(); ++i) out[i] = w[i] + omega * f[i];
  return out;
}

/// Local channel geometry (mirrors couple.ts ChannelGeom; binOfFace == bins.binOfFace).
struct ChannelGeom {
  int id{0};
  std::vector<int32_t> cells;
  ChannelBins bins;
  std::vector<int32_t> faceSolidCell;
  std::vector<int32_t> faceVoidCell;
  std::vector<double> binFaceCount;
  int64_t faceOffset{0};
};

/// One evaluation of the fixed-point map G.
struct Evaluation {
  std::vector<double> wNext;
  cc::ConductionSolution sol;
  std::vector<cc::RobinFace> robin;
  SplitResult split;
  HFieldResult hf;
  std::vector<std::vector<double>> Qraw;  ///< Raw extracted per-bin duty (unrelaxed).
  double qRes{INF};
  double fNorm{INF};
};

}  // namespace

CoupleOutcome runCoupledChannels(const CoupleArgs& args) {
  const cryo::PlateSimInput& input = args.input;
  const VoxelGrid& grid = args.grid;
  const cryo::SatTable& table = args.table;
  std::vector<cryo::SimWarning> warnings;

  auto progress = [&](double pct, const std::string& note) {
    if (args.onProgress) args.onProgress(std::optional<double>(pct), note);
  };

  if (!input.channels.has_value())
    return {false, {}, {}, 0, {}, {}, {fatal("CHANNEL_SPEC_INVALID", "channels spec absent")}};
  const cryo::ChannelFlowSpec& spec = *input.channels;

  if (input.wettedMode != cryo::WettedMode::InternalChannels) {
    return {false, {}, {}, 0, {}, {},
            {fatal("CHANNEL_MODE_UNSUPPORTED",
                   "Per-channel simulation requires wettedMode 'internalChannels' — fell back to "
                   "the uniform-h solve.")}};
  }
  if (!(spec.mdotTotal > 0) || !std::isfinite(spec.inletPressure) ||
      !std::isfinite(spec.inletEnthalpy)) {
    return {false, {}, {}, 0, {}, {},
            {fatal("CHANNEL_SPEC_INVALID",
                   "Invalid channel-flow spec (mdot=" + std::to_string(spec.mdotTotal) +
                       " kg/s, P=" + std::to_string(spec.inletPressure) +
                       " Pa) — fell back to the uniform-h solve.")}};
  }

  // Conduction engine: caller-supplied backend, else a fresh CPU-f64 backend (build order (a)).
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
  // E14/M0 (D-E13-21 breakage 1): `args.addedLayers` is the D-E8γ-1 load-face region. Without it
  // a source body's side/bottom faces (and the lifted plate bottom) classify exteriorUnwetted and
  // take the AMBIENT Robin below — the die would be cooled by room air. 0 (every caller that does
  // not place bodies) ⇒ byte-identically the shipped isBottomPlane rule.
  const cc::BoundaryFaces faces = cc::collectBoundaryFaces(
      gridView, cls, cc::WettedMode::InternalChannels, args.addedLayers, args.loadFaceMask);

  const std::vector<int32_t>& compId = resolved.labeled.compId;
  const int32_t count = resolved.labeled.count;
  ResolvePortsResult& ports = resolved.ports;
  for (auto& w : ports.warnings) warnings.push_back(w);
  for (const auto& w : ports.warnings)
    if (w.severity == cryo::WarningSeverity::Critical) return {false, {}, {}, 0, {}, {}, warnings};
  if (ports.fedChannelIds.empty()) {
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
    g.binFaceCount.assign(static_cast<std::size_t>(g.bins.nBins), 0.0);
    for (std::size_t f = 0; f < g.bins.binOfFace.size(); ++f) {
      const int16_t j = g.bins.binOfFace[f];
      g.binFaceCount[static_cast<std::size_t>(j < 0 ? g.bins.nBins - 1 : j)] += 1;
    }
    g.faceOffset = faceOffset;
    faceOffset += static_cast<int64_t>(g.faceSolidCell.size());
    if (g.bins.branched) warnings.push_back(topologyBranched(i));
    geoms.push_back(std::move(g));
  }
  const int64_t nFacesTotal = faceOffset;

  double minAVox = INF;
  for (const auto& g : geoms)
    for (int64_t j = 0; j < g.bins.nBins; ++j)
      minAVox = std::min(minAVox, g.bins.A[static_cast<std::size_t>(j)] / (dx * dx));
  if (minAVox < 3) warnings.push_back(resolutionLow(minAVox));

  // --- properties + duty state ---------------------------------------------------------------
  SatInterp interp(table);
  const double pFloor = table.P[0];
  const int maxOuter = std::min(30, std::max(2, spec.maxOuterIterations.value_or(12)));
  const cryo::BoilingCorrelation correlation =
      spec.correlation.value_or(cryo::BoilingCorrelation::GungorWinterton);
  const double molarG = table.molarMass * 1000.0;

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
  auto runSplit = [&]() -> SplitResult {
    SplitOptions opts;
    if (hasLastMdot) opts.initialMdot = lastMdot;
    SplitResult r = splitFlow(
        spec.mdotTotal, meanAreas,
        [&](int i, double m) -> MarchResult {
          MarchInput mi;
          mi.mdot = m;
          mi.bins = &geoms[static_cast<std::size_t>(i)].bins;
          mi.inletP = spec.inletPressure;
          mi.inletH = spec.inletEnthalpy;
          mi.Q = Q[static_cast<std::size_t>(i)];
          mi.interp = &interp;
          mi.pFloor = pFloor;
          return marchChannel(mi);
        },
        opts);
    lastMdot = r.mdot;
    hasLastMdot = true;
    return r;
  };

  auto buildRobin = [&](const HFieldResult& hf) -> std::vector<cc::RobinFace> {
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
  auto extractDuty = [&](const std::vector<double>& T, const HFieldResult& hf) -> DutyOut {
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

  // The solid mask is identical for every rung of this ladder AND for the final polish solve, so
  // freeze it ONCE and share it by pointer. Two things follow: the ~25 MB mask copy stops
  // happening per rung, and — the bigger one — the backend's AssemblyCache can match the topology
  // by POINTER IDENTITY instead of re-running an O(total) content compare on each of the ~100
  // solves a coupled solve-for issues (assemble.cpp topologyMatches).
  const auto solidShared = cc::freezeMask(std::vector<std::uint8_t>(grid.solid));

  std::vector<double> prevT;  // empty ⇒ undefined (constant-guess warm start).
  std::vector<std::vector<double>> prevQraw;
  bool hasPrevQraw = false;

  // One evaluation of G at the proposed wall field (w == nullptr ⇒ bootstrap).
  auto evalG = [&](const std::vector<double>* w) -> Evaluation {
    Evaluation ev;
    ev.split = runSplit();
    std::vector<ChannelFieldPack> packs(static_cast<std::size_t>(nCh));
    for (int i = 0; i < nCh; ++i) {
      auto& g = geoms[static_cast<std::size_t>(i)];
      // Lagged per-bin flux for the E/S freeze: RAW last extraction, not the relaxed duty.
      const std::vector<double>& lagSrc = hasPrevQraw ? prevQraw[static_cast<std::size_t>(i)] : Q[static_cast<std::size_t>(i)];
      std::vector<double> qppBin(static_cast<std::size_t>(g.bins.nBins), 0.0);
      for (int64_t j = 0; j < g.bins.nBins; ++j)
        qppBin[static_cast<std::size_t>(j)] =
            g.binFaceCount[static_cast<std::size_t>(j)] > 0
                ? lagSrc[static_cast<std::size_t>(j)] / (g.binFaceCount[static_cast<std::size_t>(j)] * faceArea)
                : 0.0;
      ChannelFieldPack& pk = packs[static_cast<std::size_t>(i)];
      pk.bins = &g.bins;
      pk.march = &ev.split.results[static_cast<std::size_t>(i)];
      pk.faceSolidCell = &g.faceSolidCell;
      pk.binOfFace = &g.bins.binOfFace;
      pk.qppBin = std::move(qppBin);
      if (w != nullptr) {
        pk.TwFace = w->data() + g.faceOffset;
        pk.TwFaceLen = g.faceSolidCell.size();
      } else {
        pk.TwFace = nullptr;
        pk.TwFaceLen = 0;
      }
    }
    HFieldOptions opts;
    opts.interp = &interp;
    opts.Pcrit = table.Pcrit;
    opts.molarMassGPerMol = molarG;
    opts.fluid = table.fluid;
    opts.correlation = correlation;
    opts.Twall = nullptr;  // couple always carries wall temps per-pack (TwFace), never full-grid.
    opts.TwallLen = 0;
    ev.hf = evaluateHField(packs, opts);
    ev.robin = buildRobin(ev.hf);

    cc::ConductionProblem problem;
    problem.nx = static_cast<int64_t>(grid.nx);
    problem.ny = static_cast<int64_t>(grid.ny);
    problem.nz = static_cast<int64_t>(grid.nz);
    problem.dx = dx;
    problem.solid = solidShared;
    problem.k = input.material.k;
    // E14/M0 (D-E13-21 breakage 2): the per-face operator inputs, forwarded verbatim.
    // cellK null/empty AND interfaces empty ⇒ assemble.cpp takes the SCALAR branch,
    // byte-identical; present ⇒ E13/P1 per-body materials and TIM resistances apply.
    problem.cellK = args.cellK;
    problem.interfaces = args.interfaces;
    problem.robin = ev.robin;
    problem.neumann = args.neumann;
    problem.tolerance = LADDER_TOL;
    problem.maxIterations = input.maxIterations.value_or(5000);
    problem.initialT = cc::freezeField(std::vector<double>(prevT));  // empty ⇒ absent
    ev.sol = backend->solve(problem, args.threadCount);

    const DutyOut d = extractDuty(ev.sol.T, ev.hf);
    ev.Qraw = d.Qraw;

    // Gate metric: per-channel duty totals.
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

    // Under-relax the duty state fed to the next split/march.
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
  int evals = 0;
  Evaluation boot = evalG(nullptr);
  if (args.onOuterEvaluation)
    args.onOuterEvaluation(OuterEvaluationStep{0, boot.fNorm, boot.qRes, static_cast<int>(boot.sol.iterations)});
  evals++;
  if (!boot.sol.ok && !boot.sol.error.empty()) {
    warnings.push_back(fatal("CHANNEL_CONDUCTION_FAILED",
                             "E1 conduction solve failed (" + boot.sol.error + ") — uniform-h fallback."));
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
    progress(30 + std::round((55.0 * evals) / maxOuter),
             "outer evaluation " + std::to_string(evals + 1) + "/" + std::to_string(maxOuter));
    Evaluation ev = evalG(&w);
    if (args.onOuterEvaluation)
      args.onOuterEvaluation(OuterEvaluationStep{evals, ev.fNorm, ev.qRes, static_cast<int>(ev.sol.iterations)});
    evals++;
    std::vector<double> f(static_cast<std::size_t>(nFacesTotal));
    for (int64_t i = 0; i < nFacesTotal; ++i)
      f[static_cast<std::size_t>(i)] = ev.wNext[static_cast<std::size_t>(i)] - w[static_cast<std::size_t>(i)];

    if (!haveBest || ev.fNorm < best.fNorm) {
      best = ev;
      haveBest = true;
    }
    if (ev.fNorm < W_TOL_K && ev.qRes < Q_TOL_REL) {
      accepted = ev;
      haveAccepted = true;
      converged = true;
      break;
    }

    // Growth safeguard: two consecutive residual increases → flush + damp.
    if (ev.fNorm > prevFNorm) growthStreak++;
    else growthStreak = 0;
    prevFNorm = ev.fNorm;

    w = axpy(w, f, growthStreak >= 2 ? SAFEGUARD_OMEGA : PICARD_OMEGA);
    if (growthStreak >= 2) growthStreak = 0;
  }

  if (!haveAccepted) {
    accepted = best;
    haveAccepted = true;
    warnings.push_back(outerNotConverged(accepted.fNorm, evals));
  }

  // --- final polish solve at 1e-6 with the accepted robin set --------------------------------
  progress(90, "final conduction solve");
  cc::ConductionProblem finalProblem;
  finalProblem.nx = static_cast<int64_t>(grid.nx);
  finalProblem.ny = static_cast<int64_t>(grid.ny);
  finalProblem.nz = static_cast<int64_t>(grid.nz);
  finalProblem.dx = dx;
  finalProblem.solid = solidShared;  // same buffer as every rung — cache hits by identity
  finalProblem.k = input.material.k;
  // E14/M0 (D-E13-21 breakage 2): the per-face operator inputs, forwarded verbatim.
  // cellK null/empty AND interfaces empty ⇒ assemble.cpp takes the SCALAR branch,
  // byte-identical; present ⇒ E13/P1 per-body materials and TIM resistances apply.
  finalProblem.cellK = args.cellK;
  finalProblem.interfaces = args.interfaces;
  finalProblem.robin = accepted.robin;
  finalProblem.neumann = args.neumann;
  finalProblem.tolerance = std::min(FINAL_TOL, input.tolerance.value_or(FINAL_TOL));
  finalProblem.maxIterations = input.maxIterations.value_or(5000);
  finalProblem.initialT = cc::freezeField(std::vector<double>(accepted.sol.T));
  cc::ConductionSolution solF = backend->solve(finalProblem, args.threadCount);
  const DutyOut finalDuty = extractDuty(solF.T, accepted.hf);
  const std::vector<std::vector<double>>& QF = finalDuty.Qraw;

  // --- warnings from the accepted hydraulics -------------------------------------------------
  const SplitResult& aSplit = accepted.split;
  const HFieldResult& aHf = accepted.hf;
  if (aSplit.ledinegg) warnings.push_back(ledineggRisk(0));
  if (!aSplit.converged) warnings.push_back(splitNotConverged(aSplit.spread));
  if (aSplit.ratio > 1.5) warnings.push_back(flowMaldistribution(aSplit.ratio));
  for (int i = 0; i < nCh; ++i) {
    if (aSplit.results[static_cast<std::size_t>(i)].pressureFloored)
      warnings.push_back(marchPressureFloor(i));
    const ChannelDryout& d = aHf.channels[static_cast<std::size_t>(i)].dryout;
    if (d.flag) warnings.push_back(dryoutRisk(i, d.onsetS, d.exitOnly, d.marginK));
  }
  if (aHf.correlationRangeHit) {
    double minDh = INF;
    double gRep = 0;
    for (int i = 0; i < nCh; ++i) {
      for (int64_t j = 0; j < geoms[static_cast<std::size_t>(i)].bins.nBins; ++j)
        minDh = std::min(minDh, geoms[static_cast<std::size_t>(i)].bins.Dh[static_cast<std::size_t>(j)]);
      const auto& G = aSplit.results[static_cast<std::size_t>(i)].G;
      gRep = std::max(gRep, !G.empty() ? G[0] : 0.0);
    }
    warnings.push_back(correlationRange(gRep, minDh));
  }
  if (aHf.kandlikarFallback) warnings.push_back(kandlikarFflFallback(table.fluid));
  if (interp.clampedLow() || interp.clampedHigh()) warnings.push_back(propsTableClamp(table.fluid));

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
    const MarchResult& m = aSplit.results[static_cast<std::size_t>(i)];
    const HFieldChannelOut& ch = aHf.channels[static_cast<std::size_t>(i)];
    const int64_t nB = g.bins.nBins;
    std::vector<double> s(static_cast<std::size_t>(nB));
    std::vector<double> qpp(static_cast<std::size_t>(nB));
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
    cr.exitQuality = m.exit.quality;
    cr.exitSuperheat = m.exit.superheat;
    cr.dryout = ch.dryout.flag;
    cr.dryoutS = ch.dryout.onsetS;
    cr.dryoutMarginK = ch.dryout.marginK;
    cr.hMean = !ch.h.empty() ? hSum / static_cast<double>(ch.h.size()) : 0.0;
    cr.charge = m.charge;
    cr.s = std::move(s);
    cr.h = ch.hBinMean;
    cr.x = m.x;
    cr.P = m.P;
    cr.Tf = m.Tf;
    cr.qpp = std::move(qpp);
    channelResults.push_back(std::move(cr));
  }

  double mh = 0, mp = 0;
  for (int i = 0; i < nCh; ++i) {
    mh += aSplit.mdot[static_cast<std::size_t>(i)] * aSplit.results[static_cast<std::size_t>(i)].exit.h;
    mp += aSplit.mdot[static_cast<std::size_t>(i)] * aSplit.results[static_cast<std::size_t>(i)].exit.P;
  }
  const double hMix = mh / spec.mdotTotal;
  const double pMix = mp / spec.mdotTotal;
  const SatSample sMix = interp.at(pMix);
  const double xMix = (hMix - sMix.hF) / sMix.hfg;
  const double mixedExitSuperheat = xMix >= 1 ? (hMix - sMix.hG) / sMix.cpG : 0.0;

  int64_t maxNBins = 0;
  for (const auto& g : geoms) maxNBins = std::max(maxNBins, g.bins.nBins);

  cryo::PlateChannelsResult channels;
  channels.channels = std::move(channelResults);
  channels.nBins = static_cast<int>(maxNBins);
  channels.totalDP = aSplit.dPCommon;
  channels.mixedExitEnthalpy = hMix;
  channels.mixedExitSuperheat = mixedExitSuperheat;
  channels.duty = finalDuty.duty;
  channels.outerIterations = evals;
  channels.converged = converged;
  channels.channelId = std::move(channelId);
  channels.sBin = std::move(sBin);

  std::vector<cryo::SolveAudit> audits = {
      {cryo::AuditLevel::OuterCHT, evals, maxOuter, accepted.fNorm, converged},
      {cryo::AuditLevel::FlowSplit, aSplit.iterations, 12, aSplit.spread, aSplit.converged},
      {cryo::AuditLevel::ChannelMarch, static_cast<int>(maxNBins), 200, 0.0, true},
      {cryo::AuditLevel::WallFlux, 40, 40, 0.0, true},
      {cryo::AuditLevel::Cg, static_cast<int>(solF.iterations), input.maxIterations.value_or(5000),
       solF.residual, solF.ok}};

  cryo::ResultProvenance provenance;
  provenance.backend = cryo::Backend::Native;
  provenance.precisionF64 = true;
  provenance.deterministicByte = true;
  provenance.engineVersion = E1_ENGINE_VERSION;
  provenance.audits = std::move(audits);

  CoupleOutcome out;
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
