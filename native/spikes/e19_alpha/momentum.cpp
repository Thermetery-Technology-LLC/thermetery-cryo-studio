// ============================================================================================
// momentum.cpp - see momentum.hpp and plan 2.5, 2.6, 2.10.
// ============================================================================================
#include "momentum.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>

namespace e19a {

namespace {

[[noreturn]] void topoFail(int axis, int32_t face, int d, const std::string& what) {
  throw std::runtime_error("momentum topology: axis " + std::to_string(axis) + " face " + std::to_string(face) +
                           " side " + std::to_string(d) + ": " + what);
}

inline int32_t cf(const Mac& mac, int32_t P, int d) {
  return mac.cellFace[static_cast<std::size_t>(6 * static_cast<int64_t>(P) + d)];
}

}  // namespace

MomentumTopology buildMomentumTopology(const Geometry& g, const Mac& mac, int axis) {
  const FaceSpace& Fa = mac.F[static_cast<std::size_t>(axis)];
  MomentumTopology t;
  t.axis = axis;
  const int64_t rows = Fa.unknowns();
  t.side.resize(static_cast<std::size_t>(6 * rows));
  for (int64_t r = 0; r < rows; ++r) {
    const int32_t f = Fa.faceOf[static_cast<std::size_t>(r)];
    const int32_t P = Fa.lo[static_cast<std::size_t>(f)];
    const int32_t Q = Fa.hi[static_cast<std::size_t>(f)];
    for (int d = 0; d < 6; ++d) {
      MomentumSide& s = t.side[static_cast<std::size_t>(6 * r + d)];
      s.sign = static_cast<int8_t>(d % 2 == 1 ? 1 : -1);
      if (d / 2 == axis) {
        // axial: the far face of P (-a) or of Q (+a)
        const int32_t far = (d % 2 == 0) ? cf(mac, P, d) : cf(mac, Q, d);
        s.fluxAxis = static_cast<int8_t>(axis);
        s.fluxA = (d % 2 == 0) ? far : f;
        s.fluxB = (d % 2 == 0) ? f : far;
        if (far < 0) {
          s.kind = SideKind::Known;  // wall face: value 0 at distance dx
          s.node = -1;
        } else {
          switch (Fa.kind[static_cast<std::size_t>(far)]) {
            case FaceKind::Interior: s.kind = SideKind::Unknown; s.node = far; break;
            case FaceKind::Inflow: s.kind = SideKind::Known; s.node = far; break;
            case FaceKind::Outflow: s.kind = SideKind::Fold; s.node = far; break;
          }
        }
        continue;
      }
      // lateral, axis b
      const int b = d / 2;
      const FaceSpace& Fb = mac.F[static_cast<std::size_t>(b)];
      s.fluxAxis = static_cast<int8_t>(b);
      s.fluxA = cf(mac, P, d);
      s.fluxB = cf(mac, Q, d);
      const int32_t Pp = g.fluidNeighbour(P, d);
      const int32_t Qp = g.fluidNeighbour(Q, d);
      if (Pp >= 0 && Qp >= 0) {
        const int32_t f2 = cf(mac, Pp, 2 * axis + 1);
        if (f2 < 0 || Fa.kind[static_cast<std::size_t>(f2)] != FaceKind::Interior ||
            Fa.lo[static_cast<std::size_t>(f2)] != Pp || Fa.hi[static_cast<std::size_t>(f2)] != Qp)
          topoFail(axis, f, d, "both lateral cells are fluid but the face between them is not Interior");
        s.kind = SideKind::Unknown;
        s.node = f2;
      } else if (Pp < 0 && Qp < 0) {
        const auto kindOf = [&](int32_t face) {
          return face < 0 ? -1 : static_cast<int>(Fb.kind[static_cast<std::size_t>(face)]);
        };
        const int ka = kindOf(s.fluxA), kb = kindOf(s.fluxB);
        if (ka == -1 && kb == -1) {
          s.kind = SideKind::GhostWall;
        } else if (ka == static_cast<int>(FaceKind::Inflow) && kb == static_cast<int>(FaceKind::Inflow)) {
          s.kind = SideKind::InflowPlane;
        } else if (ka == static_cast<int>(FaceKind::Outflow) && kb == static_cast<int>(FaceKind::Outflow)) {
          s.kind = SideKind::Fold;
        } else {
          topoFail(axis, f, d, "mixed lateral side (wall and port, or inflow and outflow)");
        }
      } else {
        // staircase corner: the a-face between P' and Q' is a wall face or a port face
        const int32_t f2 = Pp >= 0 ? cf(mac, Pp, 2 * axis + 1) : cf(mac, Qp, 2 * axis);
        if (f2 >= 0 && Fa.kind[static_cast<std::size_t>(f2)] == FaceKind::Interior)
          topoFail(axis, f, d, "staircase side with an Interior face");
        s.kind = SideKind::Known;
        s.node = f2;
      }
    }
  }
  return t;
}

std::array<MomentumTopology, 3> buildMomentumTopologies(const Geometry& g, const Mac& mac) {
  return {buildMomentumTopology(g, mac, 0), buildMomentumTopology(g, mac, 1), buildMomentumTopology(g, mac, 2)};
}

void assembleMomentum(Pool& pool, const Geometry& g, const Mac& mac, const MomentumTopology& topo,
                      const Props& props, const Flow& lag, double dtau, Scheme scheme, Op7& A,
                      std::vector<double>& rhs, const MomentumExtras* ex, MatrixViolations* stats) {
  const int a = topo.axis;
  const FaceSpace& Fa = mac.F[static_cast<std::size_t>(a)];
  const int64_t rows = Fa.unknowns();
  const Flow& fld = (ex != nullptr && ex->field != nullptr) ? *ex->field : lag;
  const std::vector<double>& fm = fld.m[static_cast<std::size_t>(a)];
  const double dx = g.dx;
  const double rdx2 = props.rho * dx * dx;
  const double D = props.mu * dx;
  const double D2 = 2.0 * props.mu * dx;
  const bool transient = std::isfinite(dtau);
  const double cT = transient ? props.rho * dx * dx * dx / dtau : 0.0;
  const double dx2 = dx * dx;
  const bool vl = scheme == Scheme::VanLeer;
  const bool havePressure = !lag.p.empty();
  const std::vector<double>* src = (ex != nullptr && ex->source != nullptr) ? &(*ex->source)[static_cast<std::size_t>(a)] : nullptr;
  const bool tangentHook = ex != nullptr && static_cast<bool>(ex->inflowTangent);
  A.n = rows;
  A.diag.assign(static_cast<std::size_t>(rows), 0.0);
  A.off.assign(static_cast<std::size_t>(6 * rows), 0.0);
  A.nb.assign(static_cast<std::size_t>(6 * rows), -1);
  rhs.assign(static_cast<std::size_t>(rows), 0.0);
  std::vector<double> margin;
  std::vector<uint8_t> viol;
  if (stats != nullptr) {
    margin.assign(static_cast<std::size_t>(rows), 0.0);
    viol.assign(static_cast<std::size_t>(rows), 0);
  }
  const auto val = [&](int32_t face) { return face < 0 ? 0.0 : fm[static_cast<std::size_t>(face)] / rdx2; };
  const auto usable = [](const MomentumSide& s) { return s.kind == SideKind::Unknown || s.kind == SideKind::Known; };
  const auto flux = [&](const MomentumSide& s) {
    const std::vector<double>& mb = lag.m[static_cast<std::size_t>(s.fluxAxis)];
    const double ma = s.fluxA < 0 ? 0.0 : mb[static_cast<std::size_t>(s.fluxA)];
    const double mc = s.fluxB < 0 ? 0.0 : mb[static_cast<std::size_t>(s.fluxB)];
    return static_cast<double>(s.sign) * 0.5 * (ma + mc);
  };
  forEach(pool, rows, [&](int64_t lo, int64_t hi) {
    for (int64_t r = lo; r < hi; ++r) {
      const int32_t f = Fa.faceOf[static_cast<std::size_t>(r)];
      const int32_t P = Fa.lo[static_cast<std::size_t>(f)];
      const int32_t Q = Fa.hi[static_cast<std::size_t>(f)];
      const double uf = val(f);
      double diag = 0.0, b = 0.0, sumAnb = 0.0, dc = 0.0;
      bool backflowFold = false;
      if (transient) {
        diag += cT;
        b += cT * uf;
      }
      if (havePressure) b -= (lag.p[static_cast<std::size_t>(Q)] - lag.p[static_cast<std::size_t>(P)]) * dx2;
      if (src != nullptr) b += (*src)[static_cast<std::size_t>(f)];
      const MomentumSide* sides = &topo.side[static_cast<std::size_t>(6 * r)];
      for (int d = 0; d < 6; ++d) {
        const MomentumSide& s = sides[d];
        const double F = flux(s);
        const double Fpos = F > 0.0 ? F : 0.0;
        const double Fneg = F < 0.0 ? -F : 0.0;
        switch (s.kind) {
          case SideKind::Unknown: {
            double anb = D + Fneg;
            const MomentumSide& other = sides[opposite(d)];
            if (other.kind == SideKind::InflowPlane) anb += D / 3.0;
            if (other.kind == SideKind::Fold && other.fluxAxis == a) anb -= D / 3.0;
            diag += D + Fpos;
            A.off[static_cast<std::size_t>(6 * r + d)] = anb;
            A.nb[static_cast<std::size_t>(6 * r + d)] = Fa.unknownOf[static_cast<std::size_t>(s.node)];
            sumAnb += anb;
            break;
          }
          case SideKind::Known: {
            const double anb = D + Fneg;
            diag += D + Fpos;
            b += anb * val(s.node);
            sumAnb += anb;
            break;
          }
          case SideKind::GhostWall:
            diag += D2;
            break;
          case SideKind::InflowPlane: {
            // Tangential Dirichlet at 0, unknowns at h/2 and 3h/2.
            const bool paired = sides[opposite(d)].kind == SideKind::Unknown;
            const double anb = (paired ? 8.0 * D / 3.0 : D2) + Fneg;
            diag += (paired ? 3.0 * D : D2) + Fpos;
            if (tangentHook) b += anb * ex->inflowTangent(a, f, d);
            break;
          }
          case SideKind::Fold:
            diag += F;
            // Only the axial zero-gradient face lies a full h from the row.
            if (s.fluxAxis == a && sides[opposite(d)].kind == SideKind::Unknown) diag -= D / 3.0;
            if (F < 0.0) backflowFold = true;
            break;
        }
        if (!vl || F == 0.0 || !usable(s)) continue;
        if (F > 0.0) {
          // U = f, D = the neighbour, UU = the node on the opposite side of f
          const MomentumSide& so = sides[opposite(d)];
          if (!usable(so)) continue;
          dc += dcFace(val(so.node), uf, val(s.node), F);
        } else {
          // U = the neighbour, D = f, UU = the neighbour's node on the same side
          if (s.kind != SideKind::Unknown) continue;
          const int32_t r2 = Fa.unknownOf[static_cast<std::size_t>(s.node)];
          const MomentumSide& s2 = topo.side[static_cast<std::size_t>(6 * static_cast<int64_t>(r2) + d)];
          if (!usable(s2)) continue;
          dc += dcFace(val(s2.node), val(s.node), uf, F);
        }
      }
      A.diag[static_cast<std::size_t>(r)] = diag;
      rhs[static_cast<std::size_t>(r)] = b + dc;
      if (stats != nullptr) {
        const double mg = diag - sumAnb;
        margin[static_cast<std::size_t>(r)] = diag > 0.0 ? mg / diag : -1.0;
        const bool ok = diag > 0.0 && mg >= 0.0;  // a_nb >= 0 holds by construction (D > 0, max(.,0))
        viol[static_cast<std::size_t>(r)] = ok ? 0 : (backflowFold ? 2 : 1);
      }
    }
  });
  if (stats != nullptr) {
    stats->rows += rows;
    for (int64_t r = 0; r < rows; ++r) {
      const uint8_t v = viol[static_cast<std::size_t>(r)];
      if (v == 1) ++stats->interior;
      if (v == 2) ++stats->outflowBackflow;
      if (margin[static_cast<std::size_t>(r)] < stats->minRelMargin) stats->minRelMargin = margin[static_cast<std::size_t>(r)];
    }
  }
}

std::vector<double> rowVelocities(const Mac& mac, const Props& props, double dx, int axis, const Flow& flow) {
  const FaceSpace& Fa = mac.F[static_cast<std::size_t>(axis)];
  const double rdx2 = props.rho * dx * dx;
  std::vector<double> u(static_cast<std::size_t>(Fa.unknowns()));
  for (int64_t r = 0; r < Fa.unknowns(); ++r)
    u[static_cast<std::size_t>(r)] =
        flow.m[static_cast<std::size_t>(axis)][static_cast<std::size_t>(Fa.faceOf[static_cast<std::size_t>(r)])] / rdx2;
  return u;
}

double steadyMomentumResidual(Pool& pool, const Geometry& g, const Mac& mac,
                              const std::array<MomentumTopology, 3>& topo, const Props& props, const Flow& flow,
                              Scheme scheme, std::array<double, 3>* perAxis) {
  double sum2 = 0.0;
  for (int a = 0; a < 3; ++a) {
    Op7 A;
    std::vector<double> rhs;
    assembleMomentum(pool, g, mac, topo[static_cast<std::size_t>(a)], props, flow,
                     std::numeric_limits<double>::infinity(), scheme, A, rhs);
    const std::vector<double> u = rowVelocities(mac, props, g.dx, a, flow);
    std::vector<double> Au(u.size()), res(u.size());
    applyOp7(pool, A, u.data(), Au.data());
    forEach(pool, A.n, [&](int64_t lo, int64_t hi) {
      for (int64_t i = lo; i < hi; ++i)
        res[static_cast<std::size_t>(i)] = rhs[static_cast<std::size_t>(i)] - Au[static_cast<std::size_t>(i)];
    });
    const double n2 = dotFixed(pool, res.data(), res.data(), A.n);
    if (perAxis != nullptr) (*perAxis)[static_cast<std::size_t>(a)] = std::sqrt(n2);
    sum2 += n2;
  }
  return std::sqrt(sum2);
}

std::vector<double> mdotPerBore(const Geometry& g, double mdotTotal) {
  return std::vector<double>(static_cast<std::size_t>(g.nBores), mdotTotal / static_cast<double>(g.nBores));
}

Flow initialFlow(const Geometry& g, const Mac& mac, double mdotTotal) {
  Flow flow;
  const std::vector<double> mb = mdotPerBore(g, mdotTotal);
  std::vector<double> perFace(static_cast<std::size_t>(g.nBores));
  for (int b = 0; b < g.nBores; ++b)
    perFace[static_cast<std::size_t>(b)] =
        mb[static_cast<std::size_t>(b)] / static_cast<double>(g.inflow[static_cast<std::size_t>(b)].size());
  for (int a = 0; a < 3; ++a) {
    const FaceSpace& F = mac.F[static_cast<std::size_t>(a)];
    std::vector<double>& m = flow.m[static_cast<std::size_t>(a)];
    m.assign(static_cast<std::size_t>(F.size()), 0.0);
    for (int64_t f = 0; f < F.size(); ++f) {
      if (F.kind[static_cast<std::size_t>(f)] != FaceKind::Inflow) continue;
      const double v = perFace[static_cast<std::size_t>(F.bore[static_cast<std::size_t>(f)])];
      // the fluid cell on the hi side: flow into it is +a; on the lo side: -a
      m[static_cast<std::size_t>(f)] = F.lo[static_cast<std::size_t>(f)] < 0 ? v : -v;
    }
  }
  flow.p.assign(static_cast<std::size_t>(g.fluidCells()), 0.0);
  return flow;
}

void cellDivergence(Pool& pool, const Geometry& g, const Mac& mac, const Flow& flow, std::vector<double>& div) {
  const int64_t n = g.fluidCells();
  div.assign(static_cast<std::size_t>(n), 0.0);
  forEach(pool, n, [&](int64_t lo, int64_t hi) {
    for (int64_t P = lo; P < hi; ++P) {
      double s = 0.0;
      for (int d = 0; d < 6; ++d) {
        const int32_t f = mac.cellFace[static_cast<std::size_t>(6 * P + d)];
        if (f < 0) continue;
        const double m = flow.m[static_cast<std::size_t>(d / 2)][static_cast<std::size_t>(f)];
        s += (d % 2 == 1) ? m : -m;
      }
      div[static_cast<std::size_t>(P)] = s;
    }
  });
}

void correctFluxes(Pool& pool, const Geometry& g, const Mac& mac, double dtau, const std::vector<double>& phi,
                   Flow& flow) {
  const double c = dtau * g.dx;
  const double c2 = 2.0 * dtau * g.dx;
  for (int a = 0; a < 3; ++a) {
    const FaceSpace& F = mac.F[static_cast<std::size_t>(a)];
    std::vector<double>& m = flow.m[static_cast<std::size_t>(a)];
    forEach(pool, F.size(), [&](int64_t lo, int64_t hi) {
      for (int64_t f = lo; f < hi; ++f) {
        const std::size_t fs = static_cast<std::size_t>(f);
        const int32_t L = F.lo[fs], H = F.hi[fs];
        switch (F.kind[fs]) {
          case FaceKind::Interior:
            m[fs] -= c * (phi[static_cast<std::size_t>(H)] - phi[static_cast<std::size_t>(L)]);
            break;
          case FaceKind::Outflow:
            // outward normal +a when the fluid cell is on the lo side
            if (L >= 0) m[fs] += c2 * phi[static_cast<std::size_t>(L)];
            else m[fs] -= c2 * phi[static_cast<std::size_t>(H)];
            break;
          case FaceKind::Inflow:
            break;
        }
      }
    });
  }
}

PoissonWrapper::Out projectStartField(Pool& pool, const Geometry& g, const Mac& mac, PoissonWrapper& pw, Flow& flow,
                                      double poissonTol, std::vector<double>& phi) {
  std::vector<double> div;
  cellDivergence(pool, g, mac, flow, div);
  std::vector<double> Q(div.size());
  for (std::size_t i = 0; i < div.size(); ++i) Q[i] = -div[i];  // Q = -div / dtau with dtau = 1 s
  const PoissonWrapper::Out o = pw.solve(Q, phi, false, poissonTol);
  correctFluxes(pool, g, mac, 1.0, phi, flow);
  return o;
}

}  // namespace e19a
