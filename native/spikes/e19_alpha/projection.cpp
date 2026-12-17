// ============================================================================================
// projection.cpp - see projection.hpp and plan 2.6, 2.10, V8.
// ============================================================================================
#include "projection.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <stdexcept>
#include <string>

#include "bicgstab.hpp"
#include "probe_math.hpp"
#include "simplec.hpp"

namespace e19a {

// ---- SteadinessMonitor --------------------------------------------------------------------------------
MonitorDecision SteadinessMonitor::push(int n, double rMom, double rCont, const std::array<double, 3>& probes) {
  flagNow_ = false;
  probes_.push_back(probes);
  if (n == 0) rMom0_ = rMom;
  const bool conv = rMom <= c_.momTol * rMom0_ && rCont <= c_.contTol;
  if (n == 0) {
    if (!c_.noStop && conv) return MonitorDecision::Converged;
    return c_.maxSteps <= 0 ? MonitorDecision::Cap : MonitorDecision::Continue;
  }
  const int W = c_.window;
  const int pos = (n - 1) % W;
  winMin_ = pos == 0 ? rMom : std::min(winMin_, rMom);
  if (!c_.noStop && conv) return MonitorDecision::Converged;
  if (pos == W - 1) {
    mins_.push_back(winMin_);
    const std::size_t k = mins_.size() - 1;
    if (k >= 1) lastRatio_ = mins_[k] / mins_[k - 1];
    if (k >= 2 && mins_[k] > c_.stallFactor * mins_[k - 1]) {
      flagNow_ = true;
      if (firstStall_ < 0) firstStall_ = n;
    }
    if (!c_.noStop && k >= 2 && mins_[k] >= mins_[k - 1] && mins_[k - 1] >= mins_[k - 2]) return MonitorDecision::Plateau;
  }
  if (n >= c_.maxSteps) return MonitorDecision::Cap;
  return MonitorDecision::Continue;
}

std::array<int, 3> SteadinessMonitor::lastWindowSignChanges() const {
  std::array<int, 3> out{};
  const std::size_t rows = probes_.size();
  const std::size_t span = std::min(rows, static_cast<std::size_t>(c_.window) + 1);
  for (int q = 0; q < 3; ++q) {
    int changes = 0, lastSign = 0;
    for (std::size_t r = rows - span + 1; r < rows; ++r) {
      const double d = probes_[r][static_cast<std::size_t>(q)] - probes_[r - 1][static_cast<std::size_t>(q)];
      if (!(std::fabs(d) > c_.probeGuard)) continue;
      const int s = d > 0.0 ? 1 : -1;
      if (lastSign != 0 && s != lastSign) ++changes;
      lastSign = s;
    }
    out[static_cast<std::size_t>(q)] = changes;
  }
  return out;
}

std::array<double, 3> SteadinessMonitor::probeSwing(int back) const {
  std::array<double, 3> out{{-1.0, -1.0, -1.0}};
  const int64_t rows = static_cast<int64_t>(probes_.size());
  const int64_t W = c_.window;
  const int64_t end = rows - static_cast<int64_t>(back) * W;  // one past the last row of the window
  const int64_t begin = end - W;
  if (W <= 0 || begin < 1) return out;
  for (int q = 0; q < 3; ++q) {
    double lo = probes_[static_cast<std::size_t>(begin)][static_cast<std::size_t>(q)], hi = lo;
    for (int64_t r = begin + 1; r < end; ++r) {
      lo = std::min(lo, probes_[static_cast<std::size_t>(r)][static_cast<std::size_t>(q)]);
      hi = std::max(hi, probes_[static_cast<std::size_t>(r)][static_cast<std::size_t>(q)]);
    }
    out[static_cast<std::size_t>(q)] = hi - lo;
  }
  return out;
}

std::string SteadinessMonitor::classify(MonitorDecision stop) const {
  if (stop == MonitorDecision::Converged) return "converged";
  const std::array<int, 3> sc = lastWindowSignChanges();
  for (const int s : sc)
    if (s >= 2) return "oscillating";
  return stop == MonitorDecision::Plateau ? "stalled" : "cap";
}

// ---- the step rule -----------------------------------------------------------------------------------
double dtauFromRule(bool viscRule, double c, double mdotBore, const Props& props, double dx) {
  if (viscRule) return c * props.rho * kChannelDh * kChannelDh / props.mu;
  const double Ub = mdotBore / (props.rho * kChannelArea);
  return c * dx / Ub;
}

// ---- probes ------------------------------------------------------------------------------------------
std::array<int32_t, 3> probeFaces(const Geometry& g, const Mac& mac) {
  static const double serp[3][3] = {{63.0, 15.1, 5.1}, {17.0, 33.1, 5.1}, {63.0, 51.1, 5.1}};
  static const double other[3][3] = {{40.0, 9.1, 5.1}, {20.0, 9.1, 5.1}, {60.0, 9.1, 5.1}};
  const double (*pts)[3] = g.kind == CaseKind::Serpentine ? serp : other;
  const FaceSpace& F = mac.F[0];
  std::array<int32_t, 3> out{{-1, -1, -1}};
  for (int q = 0; q < 3; ++q) {
    double best = std::numeric_limits<double>::infinity();
    for (int64_t f = 0; f < F.size(); ++f) {
      const int32_t L = F.lo[static_cast<std::size_t>(f)], H = F.hi[static_cast<std::size_t>(f)];
      const int32_t P = L >= 0 ? L : H;
      int64_t i = 0, j = 0, k = 0;
      g.ijk(g.cellOf[static_cast<std::size_t>(P)], i, j, k);
      const double xi = static_cast<double>(L >= 0 ? i + 1 : i);  // face plane in cells
      const double x = g.origin[0] * 1e3 + xi * g.dx * 1e3;
      const double y = g.origin[1] * 1e3 + (static_cast<double>(j) + 0.5) * g.dx * 1e3;
      const double z = g.origin[2] * 1e3 + (static_cast<double>(k) + 0.5) * g.dx * 1e3;
      const double d2 = (x - pts[q][0]) * (x - pts[q][0]) + (y - pts[q][1]) * (y - pts[q][1]) +
                        (z - pts[q][2]) * (z - pts[q][2]);
      if (d2 < best) {
        best = d2;
        out[static_cast<std::size_t>(q)] = static_cast<int32_t>(f);
      }
    }
  }
  return out;
}

const std::vector<std::string>& historyHeader(bool restart) {
  static const std::vector<std::string> h = {"step",   "dtau",      "rMom",   "rMomNorm",  "rMomU",      "rMomV",
                                             "rMomW",  "rCont",     "dmMax",  "massImbMaxRel", "pcgIts", "pcgRelRes",
                                             "pcgColdIts", "bicgU", "bicgV",  "bicgW",     "stallFlag",  "probe1",
                                             "probe2", "probe3"};
  static const auto ta = [] {
    auto extended = h;
    extended.insert(extended.end(), {"deltaProbe1", "deltaProbe2", "deltaProbe3"});
    return extended;
  }();
  return restart ? ta : h;
}

namespace {

/// Per-bore port bookkeeping: the face indices (axis 0..2 packed as axis * 2^31 is avoided; we
/// keep the axis alongside) and the outward sign seen from the fluid cell.
struct PortRef {
  int axis;
  int32_t face;
  double outSign;
};

struct Bookkeeping {
  std::vector<std::vector<PortRef>> in, out;  // per bore
  std::vector<std::vector<int32_t>> cells;    // fluid cells per bore, ascending
  // outflow extrapolation: per axis, (outflow face, upstream Interior face)
  std::array<std::vector<std::pair<int32_t, int32_t>>, 3> extrap;
};

Bookkeeping makeBookkeeping(const Geometry& g, const Mac& mac) {
  Bookkeeping b;
  b.in.resize(static_cast<std::size_t>(g.nBores));
  b.out.resize(static_cast<std::size_t>(g.nBores));
  b.cells.resize(static_cast<std::size_t>(g.nBores));
  for (int bo = 0; bo < g.nBores; ++bo) {
    for (int pass = 0; pass < 2; ++pass) {
      const std::vector<PortFace>& list = pass == 0 ? g.inflow[static_cast<std::size_t>(bo)] : g.outflow[static_cast<std::size_t>(bo)];
      for (const PortFace& pf : list) {
        const int32_t f = mac.cellFace[static_cast<std::size_t>(6 * static_cast<int64_t>(pf.fluid) + pf.dir)];
        if (f < 0) throw std::runtime_error("runProjection: a port face has no face index");
        const PortRef r{pf.dir / 2, f, pf.dir % 2 == 1 ? 1.0 : -1.0};
        (pass == 0 ? b.in : b.out)[static_cast<std::size_t>(bo)].push_back(r);
        if (pass == 1) {
          const int32_t up = mac.cellFace[static_cast<std::size_t>(6 * static_cast<int64_t>(pf.fluid) + opposite(pf.dir))];
          if (up < 0 || mac.F[static_cast<std::size_t>(pf.dir / 2)].kind[static_cast<std::size_t>(up)] != FaceKind::Interior)
            throw std::runtime_error("runProjection: an outflow face has no Interior face upstream");
          b.extrap[static_cast<std::size_t>(pf.dir / 2)].push_back({f, up});
        }
      }
    }
  }
  for (int32_t P = 0; P < static_cast<int32_t>(g.fluidCells()); ++P)
    b.cells[static_cast<std::size_t>(g.bore[static_cast<std::size_t>(P)])].push_back(P);
  return b;
}

/// Sum over a port list of the outward flux (fixed-block reduction).
double portOutward(Pool& pool, const Flow& flow, const std::vector<PortRef>& list) {
  std::vector<double> v(list.size());
  for (std::size_t i = 0; i < list.size(); ++i)
    v[i] = list[i].outSign * flow.m[static_cast<std::size_t>(list[i].axis)][static_cast<std::size_t>(list[i].face)];
  return sumFixed(pool, v.data(), static_cast<int64_t>(v.size()));
}

struct MassState {
  double rCont{0};
  double imbMaxRel{0};
  std::vector<double> imbRel;  // per bore
  double telescopeMaxRel{0};
};

MassState massState(Pool& pool, const Geometry& g, const Mac& mac, const Bookkeeping& bk, const Flow& flow, double mb) {
  MassState s;
  std::vector<double> div;
  cellDivergence(pool, g, mac, flow, div);
  s.rCont = maxAbs(pool, div.data(), g.fluidCells()) / mb;
  s.imbRel.assign(static_cast<std::size_t>(g.nBores), 0.0);
  for (int bo = 0; bo < g.nBores; ++bo) {
    const double in = -portOutward(pool, flow, bk.in[static_cast<std::size_t>(bo)]);
    const double out = portOutward(pool, flow, bk.out[static_cast<std::size_t>(bo)]);
    const double imb = std::fabs(in - out) / mb;
    s.imbRel[static_cast<std::size_t>(bo)] = imb;
    s.imbMaxRel = std::max(s.imbMaxRel, imb);
    const std::vector<int32_t>& cells = bk.cells[static_cast<std::size_t>(bo)];
    std::vector<double> dv(cells.size());
    for (std::size_t i = 0; i < cells.size(); ++i) dv[i] = div[static_cast<std::size_t>(cells[i])];
    const double sumDiv = sumFixed(pool, dv.data(), static_cast<int64_t>(dv.size()));
    s.telescopeMaxRel = std::max(s.telescopeMaxRel, std::fabs(sumDiv - (out - in)) / mb);
  }
  return s;
}

std::array<double, 3> probeValues(const Flow& flow, const std::array<int32_t, 3>& faces, double rdx2) {
  std::array<double, 3> v{};
  for (int q = 0; q < 3; ++q)
    v[static_cast<std::size_t>(q)] = faces[static_cast<std::size_t>(q)] < 0
                                         ? 0.0
                                         : flow.m[0][static_cast<std::size_t>(faces[static_cast<std::size_t>(q)])] / rdx2;
  return v;
}

// The MAC face lies on the lower plane of its high-side cell. Only Interior
// faces receive the perturbation. The normal step-0 projection follows.
void perturb(Pool& pool, const Geometry& g, const Mac& mac, Flow& flow, double amplitude) {
  for (int a = 0; a < 3; ++a) {
    const auto& faces = mac.F[a];
    forEach(pool, faces.unknowns(), [&](int64_t lo, int64_t hi) {
      for (int64_t n = lo; n < hi; ++n) {
        const auto f = faces.faceOf[n];
        int64_t i, j, k;
        g.ijk(g.cellOf[faces.hi[f]], i, j, k);
        flow.m[a][f] += amplitude * probe_math::sinPhase(0.7 * i + 1.3 * j + 0.9 * k);
      }
    });
  }
}

void measureProbe(Pool& pool, const std::vector<std::array<double, 3>>& deviations, FlowRun& r) {
  const double omega = 2 * probe_math::pi * 0.2 * r.Ub / kChannelDh;
  r.detectionThreshold = 0.5 * omega * omega * r.dtau;
  // Least-squares slope over complete 100-step windows of the second half.
  // Center the window indices so no intercept or mean-log estimate is needed.
  const int windows = (r.steps / 2) / 100;
  if (windows < 2) return;
  const int first = r.steps - 100 * windows + 1;
  int dominant = 0;
  double peak = 0;
  std::vector<double> t(windows), y(windows);
  for (int w = 0; w < windows; ++w) {
    double amplitude = 0;
    for (int n = first + 100 * w; n < first + 100 * (w + 1); ++n) {
      for (int q = 0; q < 3; ++q) {
        const double change = std::abs(deviations[n][q]);
        if (change > peak) {
          peak = change;
          dominant = q;
        }
        amplitude = std::max(amplitude, change);
      }
    }
    if (!(amplitude > 0 && std::isfinite(amplitude))) return;
    t[w] = w - 0.5 * (windows - 1);
    y[w] = probe_math::logPositive(amplitude);
  }
  r.growthRate = dotFixed(pool, t.data(), y.data(), windows) /
                 (100 * r.dtau * dotFixed(pool, t.data(), t.data(), windows));
  r.growthMeasured = true;
  // Adjacent crossings are half a period apart. Interpolate their locations
  // on the strongest probe, leaving period undefined for non-oscillatory decay.
  int count = 0, last = first;
  double start = 0, end = 0;
  for (int n = first + 1; n <= r.steps; ++n) {
    const double a = deviations[last][dominant], b = deviations[n][dominant];
    if (b == 0) continue;
    if ((a < 0 && b > 0) || (a > 0 && b < 0)) {
      end = last + (n - last) * (a / (a - b));
      if (++count == 1) start = end;
    }
    last = n;
  }
  if (count >= 3) r.period = 2 * (end - start) * r.dtau / (count - 1);
}

double maxChange(Pool& pool, const Flow& a, const Flow& b) {
  double m = 0.0;
  for (int ax = 0; ax < 3; ++ax) {
    const std::vector<double>& x = a.m[static_cast<std::size_t>(ax)];
    const std::vector<double>& y = b.m[static_cast<std::size_t>(ax)];
    std::vector<double> d(x.size());
    forEach(pool, static_cast<int64_t>(x.size()), [&](int64_t lo, int64_t hi) {
      for (int64_t i = lo; i < hi; ++i) d[static_cast<std::size_t>(i)] = x[static_cast<std::size_t>(i)] - y[static_cast<std::size_t>(i)];
    });
    m = std::max(m, maxAbs(pool, d.data(), static_cast<int64_t>(d.size())));
  }
  return m;
}

}  // namespace

static FlowRun runFlowLoop(Pool& pool, const Geometry& g, const Mac& mac, const Props& props, double mdotTotal,
                           const FlowControls& c, PoissonWrapper& pw, TsvWriter* history, ProjectionTestHook* hook,
                           SimplecPressure* simplec) {
  const int64_t nF = g.fluidCells();
  const double dx = g.dx;
  const double rdx2 = props.rho * dx * dx;
  FlowRun R;
  R.mdotTotal = mdotTotal;
  R.mdotBore = mdotPerBore(g, mdotTotal)[0];
  const double mb = R.mdotBore;
  R.Ub = mb / (props.rho * kChannelArea);
  if (!simplec) R.dtau = c.dtauFixedS > 0.0 ? c.dtauFixedS : dtauFromRule(c.viscRule, c.dtauC, mb, props, dx);
  const double dtau = R.dtau;
  const double predictorDtau = simplec ? std::numeric_limits<double>::infinity() : dtau;
  for (int bo = 0; bo < g.nBores; ++bo)
    R.uIn.push_back(mb / (props.rho * static_cast<double>(g.inflow[static_cast<std::size_t>(bo)].size()) * dx * dx));
  const double normScale = mdotTotal * R.Ub;
  const std::array<MomentumTopology, 3> topo = buildMomentumTopologies(g, mac);
  const Bookkeeping bk = makeBookkeeping(g, mac);
  const std::array<int32_t, 3> pf = probeFaces(g, mac);

  MonitorControls mc;
  mc.window = c.stallWindow;
  mc.stallFactor = c.stallFactor;
  mc.momTol = c.momTol;
  mc.contTol = c.contTol;
  mc.maxSteps = c.maxSteps;
  mc.noStop = c.noStop;
  mc.probeGuard = 1e-8 * R.Ub;
  SteadinessMonitor mon(mc);

  // step 0
  Flow flow = c.restart ? *c.restart : initialFlow(g, mac, mdotTotal);
  std::array<double, 3> reference{};
  std::vector<std::array<double, 3>> deviations;
  if (c.restart) {
    reference = probeValues(flow, pf, rdx2);
    perturb(pool, g, mac, flow, c.perturbA * R.Ub * rdx2);
  }
  const Flow raw = flow;
  std::vector<double> phi;
  const PoissonWrapper::Out o0 = projectStartField(pool, g, mac, pw, flow, c.poissonTol, phi);
  R.coldStep0 = o0.iterations;
  R.poissonTotal += o0.iterations;
  if (!o0.ok) ++R.poissonFailures;

  const auto record = [&](int n, double rMom, const std::array<double, 3>& per, const MassState& ms, double dm,
                          int64_t pcgIts, double pcgRel, int64_t pcgCold, const std::array<int64_t, 3>& bic,
                          const std::array<double, 3>& probes, bool flag) {
    const double norm = rMom / normScale;
    const double th[3] = {1e-6, 1e-8, 1e-10};
    for (int q = 0; q < 3; ++q)
      if (R.stepsToNorm[static_cast<std::size_t>(q)] < 0 && norm < th[q]) R.stepsToNorm[static_cast<std::size_t>(q)] = n;
    if (c.restart)
      deviations.push_back({probes[0] - reference[0], probes[1] - reference[1], probes[2] - reference[2]});
    if (history == nullptr) return;
    history->col(n);
    history->col(dtau);
    history->col(rMom);
    history->col(norm);
    history->col(per[0]);
    history->col(per[1]);
    history->col(per[2]);
    history->col(ms.rCont);
    history->col(dm);
    history->col(ms.imbMaxRel);
    history->col(pcgIts);
    history->col(pcgRel);
    history->col(pcgCold);
    history->col(bic[0]);
    history->col(bic[1]);
    history->col(bic[2]);
    history->col(flag ? 1 : 0);
    history->col(probes[0]);
    history->col(probes[1]);
    history->col(probes[2]);
    if (c.restart)
      for (double v : deviations.back()) history->col(v);
    history->endRow();
  };

  std::array<double, 3> per{};
  double rMom = steadyMomentumResidual(pool, g, mac, topo, props, flow, c.scheme, &per);
  MassState ms = massState(pool, g, mac, bk, flow, mb);
  R.telescopeMaxRel = ms.telescopeMaxRel;
  std::array<double, 3> probes = probeValues(flow, pf, rdx2);
  R.rMom0 = rMom;
  MonitorDecision dec = mon.push(0, rMom, ms.rCont, probes);
  record(0, rMom, per, ms, maxChange(pool, flow, raw), o0.iterations, o0.relRes, -1, {{0, 0, 0}}, probes, false);

  std::array<Op7, 3> A;
  std::array<std::vector<double>, 3> rhs;
  std::vector<double> div, Q, phiCold;
  int n = 0;
  bool nonFinite = !std::isfinite(rMom);
  while (dec == MonitorDecision::Continue && !nonFinite) {
    ++n;
    // 1. momentum predictor
    Flow star = flow;
    std::array<int64_t, 3> bic{};
    double b2 = 0.0;
    for (int a = 0; a < 3; ++a) {
      const auto axis = static_cast<std::size_t>(a);
      assembleMomentum(pool, g, mac, topo[axis], props, flow, predictorDtau, c.scheme,
                       A[axis], rhs[axis], nullptr, simplec ? nullptr : &R.mMatrix);
      std::vector<double> x = rowVelocities(mac, props, dx, a, flow);
      if (simplec) simplec->relax(a, x, A[axis], rhs[axis], R.mMatrix);
      const KrylovResult k = bicgstab(pool, A[static_cast<std::size_t>(a)], rhs[static_cast<std::size_t>(a)].data(),
                                      x.data(), c.bicgTol, c.bicgMax);
      b2 += dotFixed(pool, rhs[static_cast<std::size_t>(a)].data(), rhs[static_cast<std::size_t>(a)].data(),
                     A[static_cast<std::size_t>(a)].n);
      bic[static_cast<std::size_t>(a)] = k.iterations;
      AxisKrylov& ak = R.bicg[static_cast<std::size_t>(a)];
      ak.total += k.iterations;
      ak.max = std::max<int64_t>(ak.max, k.iterations);
      R.breakdownRestarts += k.breakdownRestarts;
      R.residualRestarts += k.residualRestarts;
      if (k.status == KrylovStatus::Breakdown) ++R.breakdowns;
      if (k.status == KrylovStatus::Stagnated) ++R.stagnated;
      if (k.status == KrylovStatus::MaxIterations) ++R.maxReached;
      if (k.status == KrylovStatus::NonFinite) ++R.nonFinite;
      const FaceSpace& F = mac.F[static_cast<std::size_t>(a)];
      std::vector<double>& ms_ = star.m[static_cast<std::size_t>(a)];
      forEach(pool, F.unknowns(), [&](int64_t lo, int64_t hi) {
        for (int64_t r = lo; r < hi; ++r)
          ms_[static_cast<std::size_t>(F.faceOf[static_cast<std::size_t>(r)])] = x[static_cast<std::size_t>(r)] * rdx2;
      });
    }
    R.bNormFinal = std::sqrt(b2);
    // 2. outflow faces: zero gradient from the Interior face upstream
    for (int a = 0; a < 3; ++a)
      for (const auto& e : bk.extrap[static_cast<std::size_t>(a)])
        star.m[static_cast<std::size_t>(a)][static_cast<std::size_t>(e.first)] =
            star.m[static_cast<std::size_t>(a)][static_cast<std::size_t>(e.second)];
    const bool keep = hook != nullptr && n <= hook->steps;
    if (keep) {
      hook->rec.emplace_back();
      hook->rec.back().n = n;
      hook->rec.back().before = flow;
      hook->rec.back().star = star;
    }
    // 3. Poisson
    cellDivergence(pool, g, mac, star, div);
    int64_t coldIts = -1;
    PoissonWrapper::Out ow{};
    if (simplec) {
      ow = simplec->correct(pool, div, phi, star);
    } else {
      Q.resize(div.size());
      forEach(pool, nF, [&](int64_t lo, int64_t hi) {
        for (int64_t i = lo; i < hi; ++i) Q[static_cast<std::size_t>(i)] = -div[static_cast<std::size_t>(i)] / dtau;
      });
      if (n == 1 || (c.coldProbeEvery > 0 && n % c.coldProbeEvery == 0)) {
        const PoissonWrapper::Out oc = pw.solve(Q, phiCold, false, c.poissonTol);
        coldIts = oc.iterations;
        R.coldProbes.push_back({n, oc.iterations});
        R.poissonTotal += oc.iterations;
        if (!oc.ok) ++R.poissonFailures;
      }
      ow = pw.solve(Q, phi, true, c.poissonTol);
      R.warmTotal += ow.iterations;
      R.warmMax = std::max(R.warmMax, ow.iterations);
      correctFluxes(pool, g, mac, dtau, phi, star);
    }
    R.poissonTotal += ow.iterations;
    if (!ow.ok) ++R.poissonFailures;
    // 4. fluxes corrected, update pressure with no pressure relaxation
    forEach(pool, nF, [&](int64_t lo, int64_t hi) {
      for (int64_t i = lo; i < hi; ++i) star.p[static_cast<std::size_t>(i)] += phi[static_cast<std::size_t>(i)];
    });
    if (keep) hook->rec.back().after = star;
    const double dm = maxChange(pool, star, flow) / mb;
    flow = std::move(star);
    // record
    rMom = steadyMomentumResidual(pool, g, mac, topo, props, flow, c.scheme, &per);
    ms = massState(pool, g, mac, bk, flow, mb);
    R.telescopeMaxRel = std::max(R.telescopeMaxRel, ms.telescopeMaxRel);
    R.rContStepMax = std::max(R.rContStepMax, ms.rCont);
    probes = probeValues(flow, pf, rdx2);
    nonFinite = !std::isfinite(rMom) || !std::isfinite(ms.rCont);
    dec = nonFinite ? MonitorDecision::Cap : mon.push(n, rMom, ms.rCont, probes);
    record(n, rMom, per, ms, dm, ow.iterations, ow.relRes, coldIts, bic, probes, mon.flagNow());
  }

  R.steps = n;
  R.status = nonFinite ? "nonfinite" : mon.classify(dec);
  R.firstStallStep = mon.firstStallStep();
  R.stallLastRatio = mon.lastRatio();
  R.probeSwingLast = mon.probeSwing(0);
  R.probeSwingPrev = mon.probeSwing(1);
  R.rMomFinal = rMom;
  R.rMomNormFinal = rMom / normScale;
  R.rContFinal = ms.rCont;
  R.massImbalanceRel = ms.imbRel;
  R.momFloorMargin = R.bNormFinal > 0.0 ? c.momTol * R.rMom0 / (c.bicgTol * R.bNormFinal) : -1.0;
  R.warmMean = n > 0 ? static_cast<double>(R.warmTotal) / static_cast<double>(n) : 0.0;
  if (!R.coldProbes.empty() && n > 0) {
    int64_t sc = 0;
    for (const auto& cp : R.coldProbes) sc += cp.second;
    const double coldMean = static_cast<double>(sc) / static_cast<double>(R.coldProbes.size());
    R.warmOverCold = coldMean > 0.0 ? R.warmMean / coldMean : -1.0;
  } else {
    R.warmOverCold = -1.0;
  }
  for (int bo = 0; bo < g.nBores; ++bo)
    for (const PortRef& r : bk.out[static_cast<std::size_t>(bo)])
      if (r.outSign * flow.m[static_cast<std::size_t>(r.axis)][static_cast<std::size_t>(r.face)] < 0.0) ++R.outletBackflowFaces;
  R.probesFinal = probes;
  if (c.restart && !nonFinite) measureProbe(pool, deviations, R);
  R.flow = std::move(flow);
  return R;
}

FlowRun runProjection(Pool& pool, const Geometry& g, const Mac& mac, const Props& props, double mdotTotal,
                      const FlowControls& c, PoissonWrapper& pw, TsvWriter* history, ProjectionTestHook* hook) {
  return runFlowLoop(pool, g, mac, props, mdotTotal, c, pw, history, hook, nullptr);
}

FlowRun runSimplec(Pool& pool, const Geometry& g, const Mac& mac, const Props& props, double mdotTotal,
                   double alphaU, const FlowControls& c, PoissonWrapper& pw, TsvWriter* history) {
  SimplecPressure pressure(g, mac, props, alphaU);
  FlowRun result = runFlowLoop(pool, g, mac, props, mdotTotal, c, pw, history, nullptr, &pressure);
  result.alphaU = alphaU;
  return result;
}

// ---- pressure outputs ------------------------------------------------------------------------------------
std::vector<double> portFacePressure(Pool& pool, const Geometry& g, const std::vector<double>& p, int which) {
  std::vector<double> out(static_cast<std::size_t>(g.nBores), 0.0);
  for (int bo = 0; bo < g.nBores; ++bo) {
    const std::vector<PortFace>& list = which == 0 ? g.inflow[static_cast<std::size_t>(bo)] : g.outflow[static_cast<std::size_t>(bo)];
    std::vector<double> v(list.size());
    for (std::size_t i = 0; i < list.size(); ++i) {
      const int32_t P = list[i].fluid;
      const int32_t Pi = g.fluidNeighbour(P, opposite(list[i].dir));
      const double pP = p[static_cast<std::size_t>(P)];
      v[i] = Pi >= 0 ? pP + 0.5 * (pP - p[static_cast<std::size_t>(Pi)]) : pP;
    }
    out[static_cast<std::size_t>(bo)] = sumFixed(pool, v.data(), static_cast<int64_t>(v.size())) / static_cast<double>(v.size());
  }
  return out;
}

std::vector<double> shiftedPressure(Pool& pool, const Geometry& g, const std::vector<double>& p) {
  const std::vector<double> ref = portFacePressure(pool, g, p, 1);
  std::vector<double> s(p.size());
  for (std::size_t P = 0; P < p.size(); ++P) s[P] = p[P] - ref[static_cast<std::size_t>(g.bore[P])];
  return s;
}

std::vector<double> dpCore(Pool& pool, const Geometry& g, const std::vector<double>& p) {
  const std::vector<double> in = portFacePressure(pool, g, p, 0);
  const std::vector<double> out = portFacePressure(pool, g, p, 1);
  std::vector<double> d(in.size());
  for (std::size_t b = 0; b < in.size(); ++b) d[b] = in[b] - out[b];
  return d;
}

// ---- the files of a flow run ---------------------------------------------------------------------------
namespace {

struct LayerCell {
  int32_t bore;
  int64_t j, k;
  int32_t idx;  // fluid cell or face
};

bool layerLess(const LayerCell& a, const LayerCell& b) {
  if (a.bore != b.bore) return a.bore < b.bore;
  if (a.j != b.j) return a.j < b.j;
  return a.k < b.k;
}

/// Split a sorted list into groups of one bore with contiguous j (a pass, or a bore).
std::vector<std::pair<std::size_t, std::size_t>> passGroups(const std::vector<LayerCell>& v) {
  std::vector<std::pair<std::size_t, std::size_t>> g;
  std::size_t start = 0;
  for (std::size_t i = 1; i <= v.size(); ++i) {
    if (i == v.size() || v[i].bore != v[i - 1].bore || v[i].j > v[i - 1].j + 1) {
      if (i > start) g.push_back({start, i});
      start = i;
    }
  }
  return g;
}

}  // namespace

FlowOutputs flowOutputs(Pool& pool, const Geometry& g, const Mac& mac, const Flow& flow) {
  FlowOutputs o;
  o.dpCorePa = dpCore(pool, g, flow.p);
  const std::vector<double> ps = shiftedPressure(pool, g, flow.p);
  // the section mean at x = 40 mm: the layer centred nearest 40 mm, ties to the lower layer
  const int64_t i40 = 40 * static_cast<int64_t>(g.cpm) - 1;
  std::vector<LayerCell> layer;
  for (int32_t P = 0; P < static_cast<int32_t>(g.fluidCells()); ++P) {
    int64_t i = 0, j = 0, k = 0;
    g.ijk(g.cellOf[static_cast<std::size_t>(P)], i, j, k);
    if (i == i40) layer.push_back({g.bore[static_cast<std::size_t>(P)], j, k, P});
  }
  std::sort(layer.begin(), layer.end(), layerLess);
  for (const auto& gr : passGroups(layer)) {
    std::vector<double> v;
    for (std::size_t q = gr.first; q < gr.second; ++q) v.push_back(ps[static_cast<std::size_t>(layer[q].idx)]);
    o.passMidPressurePa.push_back(sumFixed(pool, v.data(), static_cast<int64_t>(v.size())) / static_cast<double>(v.size()));
  }
  // recirculation: Interior x-faces on planes 9 cpm < plane < 71 cpm (9 < x < 71 mm)
  const FaceSpace& F = mac.F[0];
  const int64_t lo = 9 * static_cast<int64_t>(g.cpm), hi = 71 * static_cast<int64_t>(g.cpm);
  std::vector<std::vector<LayerCell>> planes(static_cast<std::size_t>(g.nx + 1));
  for (int64_t f = 0; f < F.size(); ++f) {
    if (F.kind[static_cast<std::size_t>(f)] != FaceKind::Interior) continue;
    int64_t i = 0, j = 0, k = 0;
    g.ijk(g.cellOf[static_cast<std::size_t>(F.lo[static_cast<std::size_t>(f)])], i, j, k);
    const int64_t plane = i + 1;
    if (plane <= lo || plane >= hi) continue;
    planes[static_cast<std::size_t>(plane)].push_back({F.bore[static_cast<std::size_t>(f)], j, k, static_cast<int32_t>(f)});
  }
  for (std::vector<LayerCell>& pl : planes) {
    if (pl.empty()) continue;
    std::sort(pl.begin(), pl.end(), layerLess);
    for (const auto& gr : passGroups(pl)) {
      std::vector<double> v;
      for (std::size_t q = gr.first; q < gr.second; ++q) v.push_back(flow.m[0][static_cast<std::size_t>(pl[q].idx)]);
      const double net = sumFixed(pool, v.data(), static_cast<int64_t>(v.size()));
      o.straightFaces += static_cast<int64_t>(v.size());
      if (net == 0.0) continue;
      for (const double m : v)
        if ((net > 0.0 && m < 0.0) || (net < 0.0 && m > 0.0)) ++o.recirculationFaces;
    }
  }
  o.recirculationFaceFraction =
      o.straightFaces > 0 ? static_cast<double>(o.recirculationFaces) / static_cast<double>(o.straightFaces) : 0.0;
  return o;
}

std::string flowResultJson(const Geometry& g, const Mac& mac, const Props& props, const FlowControls& c,
                           const FlowRun& r, const FlowOutputs& o) {
  const GeometryCounts gc = countGeometry(g);
  const MacCounts mcnt = countMac(mac);
  JsonWriter j;
  j.kv("schema", "e19-alpha-flow-2");
  j.kv("case", caseName(g.kind));
  j.kv("cpm", g.cpm);
  j.kv("nx", g.nx);
  j.kv("ny", g.ny);
  j.kv("nz", g.nz);
  j.kv("totalCells", g.totalCells());
  j.kv("solidCells", gc.solidCells);
  j.kv("fluidCells", gc.fluidCells);
  j.kv("bores", g.nBores);
  j.kvArray("inflowFaces", gc.inflowFaces);
  j.kvArray("outflowFaces", gc.outflowFaces);
  j.beginObject("interiorFaces");
  j.kv("x", mcnt.interior[0]);
  j.kv("y", mcnt.interior[1]);
  j.kv("z", mcnt.interior[2]);
  j.endObject();
  j.kv("wettedFaces", gc.wettedFaces);
  j.kv("mdotTotal", r.mdotTotal);
  j.kv("mdotPerBore", r.mdotBore);
  j.kv("rho", props.rho);
  j.kv("mu", props.mu);
  j.kv("uIn", r.uIn.empty() ? 0.0 : r.uIn[0]);
  j.kv("Ub", r.Ub);
  j.kv("reBore300K", 4.0 * r.mdotBore / (props.mu * kChannelPerimeter));
  j.kv("scheme", schemeName(c.scheme));
  if (r.alphaU > 0.0) {
    j.kv("alphaU", r.alphaU);
    j.kv("dtauRule", "none");
  } else {
    j.kv("dtauRule", c.dtauFixedS > 0.0 ? "fixed" : (c.viscRule ? "visc" : "cfl"));
  }
  j.kv("dtauC", c.dtauC);
  j.kv("dtau", r.dtau);
  j.kv("poissonTol", c.poissonTol);
  j.kv("bicgTol", c.bicgTol);
  j.kv("status", r.status);
  j.kv("steps", r.steps);
  j.kv("firstStallStep", r.firstStallStep);
  j.kvArray("stepsToNorm", std::vector<int>(r.stepsToNorm.begin(), r.stepsToNorm.end()));
  j.kv("rMom0", r.rMom0);
  j.kv("rMomFinal", r.rMomFinal);
  j.kv("rMomNormFinal", r.rMomNormFinal);
  j.kv("rContFinal", r.rContFinal);
  j.kv("momFloorMargin", r.momFloorMargin);
  j.kvArray("massImbalanceRel", r.massImbalanceRel);
  j.beginObject("poisson");
  j.kv("coldStep0", r.coldStep0);
  std::string cps = "[";
  for (std::size_t i = 0; i < r.coldProbes.size(); ++i) {
    if (i > 0) cps += ", ";
    cps += "[" + fmt(r.coldProbes[i].first) + ", " + fmt(r.coldProbes[i].second) + "]";
  }
  j.kvRaw("coldProbes", cps + "]");
  j.kv("warmMean", r.warmMean);
  j.kv("warmMax", r.warmMax);
  j.kv("warmOverCold", r.warmOverCold);
  j.kv("total", r.poissonTotal);
  j.endObject();
  j.beginObject("bicgstab");
  const char* ax[3] = {"u", "v", "w"};
  for (int a = 0; a < 3; ++a) {
    j.beginObject(ax[a]);
    j.kv("total", r.bicg[static_cast<std::size_t>(a)].total);
    j.kv("max", r.bicg[static_cast<std::size_t>(a)].max);
    j.endObject();
  }
  j.kv("breakdownRestarts", r.breakdownRestarts);
  j.kv("residualRestarts", r.residualRestarts);
  j.kv("breakdowns", r.breakdowns);
  j.kv("stagnated", r.stagnated);
  j.kv("maxReached", r.maxReached);
  j.endObject();
  j.beginObject("mMatrixViolations");
  j.kv("interior", r.mMatrix.interior);
  j.kv("outflowBackflow", r.mMatrix.outflowBackflow);
  j.endObject();
  j.kv("outletBackflowFaces", r.outletBackflowFaces);
  j.kvArray("dpCorePa", o.dpCorePa);
  j.kvArray("passMidPressurePa", o.passMidPressurePa);
  j.kv("recirculationFaceFraction", o.recirculationFaceFraction);
  j.kvArray("probesFinal", std::vector<double>(r.probesFinal.begin(), r.probesFinal.end()));
  j.kv("stallLastRatio", r.stallLastRatio);
  if (c.restart) {
    j.beginObject("ta");
    j.kv("dtau", r.dtau);
    j.kv("steps", r.steps);
    j.kv("perturb", c.perturbA);
    j.kvRaw("growthRate", r.growthMeasured ? fmt(r.growthRate) : "null");
    j.kvRaw("period", r.period > 0 ? fmt(r.period) : "null");
    j.kv("detectionThreshold", r.detectionThreshold);
    j.endObject();
  }
  j.beginObject("extra");
  j.kv("maxSteps", c.maxSteps);
  j.kv("bNormFinal", r.bNormFinal);
  j.kv("telescopeMaxRel", r.telescopeMaxRel);
  j.kv("rContStepMax", r.rContStepMax);
  j.kvArray("probeSwingLast", std::vector<double>(r.probeSwingLast.begin(), r.probeSwingLast.end()));
  j.kvArray("probeSwingPrev", std::vector<double>(r.probeSwingPrev.begin(), r.probeSwingPrev.end()));
  j.kv("mMatrixRows", r.mMatrix.rows);
  j.kv("mMatrixMinRelMargin", r.mMatrix.minRelMargin);
  j.kv("poissonWarmTotal", r.warmTotal);
  j.kv("poissonFailures", r.poissonFailures);
  j.kv("bicgNonFinite", r.nonFinite);
  j.kv("recirculationFaces", o.recirculationFaces);
  j.kv("straightFaces", o.straightFaces);
  j.endObject();
  return j.finish();
}

std::string admissionJson(const Geometry& g, const Props& props, double mdotTotal) {
  const double mb = mdotTotal / static_cast<double>(g.nBores);
  JsonWriter j;
  j.kv("schema", "e19-alpha-admission-1");
  j.kv("case", caseName(g.kind));
  j.kv("mdotTotal", mdotTotal);
  j.kv("mdotPerBore", mb);
  for (const double Q : {100.0, 200.0}) {
    // D-E19-3: T_gate = T_in + max(10 K, 1.5 Q / (mdot c_p)); Vogel fit of 2.1; Re = 4 mdot_b / (mu P)
    const double Tgate = props.Tin + std::max(10.0, 1.5 * Q / (mdotTotal * props.cp));
    const double mu = 2.414e-5 * std::pow(10.0, 247.8 / (Tgate - 140.0));
    j.beginObject(Q == 100.0 ? "w100" : "w200");
    j.kv("powerW", Q);
    j.kv("Tgate", Tgate);
    j.kv("muGate", mu);
    j.kv("reGate", 4.0 * mb / (mu * kChannelPerimeter));
    j.endObject();
  }
  return j.finish();
}

}  // namespace e19a
