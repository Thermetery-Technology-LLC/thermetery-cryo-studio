// ============================================================================================
// mac.cpp - see mac.hpp. Serial and integer only.
// ============================================================================================
#include "mac.hpp"

#include <stdexcept>
#include <string>

namespace e19a {

namespace {
// per (fluid cell, direction): 0 none, 1 inflow port face, 2 outflow port face
std::vector<uint8_t> portMarks(const Geometry& g) {
  std::vector<uint8_t> mark(static_cast<std::size_t>(6 * g.fluidCells()), 0);
  for (int pass = 0; pass < 2; ++pass) {
    const auto& set = pass == 0 ? g.inflow : g.outflow;
    for (const auto& list : set)
      for (const PortFace& pf : list) {
        uint8_t& m = mark[static_cast<std::size_t>(6 * static_cast<int64_t>(pf.fluid) + pf.dir)];
        if (m != 0) throw std::runtime_error("buildMac: a port face is listed twice");
        m = static_cast<uint8_t>(pass + 1);
      }
  }
  return mark;
}
}  // namespace

Mac buildMac(const Geometry& g) {
  Mac m;
  const int64_t nF = g.fluidCells();
  m.cellFace.assign(static_cast<std::size_t>(6 * nF), -1);
  const std::vector<uint8_t> mark = portMarks(g);
  for (int a = 0; a < 3; ++a) {
    FaceSpace& F = m.F[static_cast<std::size_t>(a)];
    F.axis = a;
    const int dLo = 2 * a, dHi = 2 * a + 1;
    const auto add = [&](int32_t lo, int32_t hi, int32_t bore, FaceKind k) {
      F.lo.push_back(lo);
      F.hi.push_back(hi);
      F.bore.push_back(bore);
      F.kind.push_back(k);
      if (k == FaceKind::Interior) {
        F.unknownOf.push_back(static_cast<int32_t>(F.faceOf.size()));
        F.faceOf.push_back(static_cast<int32_t>(F.kind.size() - 1));
      } else {
        F.unknownOf.push_back(-1);
      }
      return static_cast<int32_t>(F.kind.size() - 1);
    };
    for (int32_t P = 0; P < static_cast<int32_t>(nF); ++P) {
      const int32_t bore = g.bore[static_cast<std::size_t>(P)];
      const std::size_t base = static_cast<std::size_t>(6 * static_cast<int64_t>(P));
      // -a face: only when it is a port face (an interior -a face was numbered by the neighbour)
      if (mark[base + static_cast<std::size_t>(dLo)] != 0) {
        const FaceKind k = mark[base + static_cast<std::size_t>(dLo)] == 1 ? FaceKind::Inflow : FaceKind::Outflow;
        m.cellFace[base + static_cast<std::size_t>(dLo)] = add(-1, P, bore, k);
      }
      // +a face: interior (fluid neighbour) or a port face
      const int32_t Q = g.fluidNeighbour(P, dHi);
      if (Q >= 0) {
        const int32_t f = add(P, Q, bore, FaceKind::Interior);
        m.cellFace[base + static_cast<std::size_t>(dHi)] = f;
        m.cellFace[static_cast<std::size_t>(6 * static_cast<int64_t>(Q) + dLo)] = f;
      } else if (mark[base + static_cast<std::size_t>(dHi)] != 0) {
        const FaceKind k = mark[base + static_cast<std::size_t>(dHi)] == 1 ? FaceKind::Inflow : FaceKind::Outflow;
        m.cellFace[base + static_cast<std::size_t>(dHi)] = add(P, -1, bore, k);
      }
    }
  }
  return m;
}

MacCounts countMac(const Mac& m) {
  MacCounts c;
  for (int a = 0; a < 3; ++a)
    for (const FaceKind k : m.F[static_cast<std::size_t>(a)].kind) {
      if (k == FaceKind::Interior) ++c.interior[static_cast<std::size_t>(a)];
      else if (k == FaceKind::Inflow) ++c.inflow[static_cast<std::size_t>(a)];
      else ++c.outflow[static_cast<std::size_t>(a)];
    }
  return c;
}

std::string verifyMac(const Geometry& g, const Mac& m) {
  const int64_t nF = g.fluidCells();
  const std::vector<uint8_t> mark = portMarks(g);
  // every face: Interior has two fluid sides that are +a neighbours; port faces one fluid side;
  // round trip face -> cells -> face; unknownOf / faceOf inverse
  for (int a = 0; a < 3; ++a) {
    const FaceSpace& F = m.F[static_cast<std::size_t>(a)];
    const std::string ax = std::to_string(a);
    if (F.axis != a) return "axis tag wrong on F[" + ax + "]";
    for (int64_t f = 0; f < F.size(); ++f) {
      const std::size_t fs = static_cast<std::size_t>(f);
      const int32_t lo = F.lo[fs], hi = F.hi[fs];
      if (F.kind[fs] == FaceKind::Interior) {
        if (lo < 0 || hi < 0) return "Interior face without two fluid sides on axis " + ax;
        if (g.fluidNeighbour(lo, 2 * a + 1) != hi) return "Interior face sides are not +a neighbours on axis " + ax;
        if (g.bore[static_cast<std::size_t>(lo)] != F.bore[fs] || g.bore[static_cast<std::size_t>(hi)] != F.bore[fs])
          return "Interior face bore mismatch on axis " + ax;
        const int32_t row = F.unknownOf[fs];
        if (row < 0 || F.faceOf[static_cast<std::size_t>(row)] != static_cast<int32_t>(f)) return "unknownOf/faceOf mismatch";
      } else {
        if ((lo < 0) == (hi < 0)) return "port face must have exactly one fluid side on axis " + ax;
        if (F.unknownOf[fs] != -1) return "port face carries a momentum row";
        const int32_t P = lo >= 0 ? lo : hi;
        if (g.bore[static_cast<std::size_t>(P)] != F.bore[fs]) return "port face bore mismatch";
      }
      if (lo >= 0 && m.cellFace[static_cast<std::size_t>(6 * static_cast<int64_t>(lo) + 2 * a + 1)] != f)
        return "round trip face -> lo cell -> face fails on axis " + ax;
      if (hi >= 0 && m.cellFace[static_cast<std::size_t>(6 * static_cast<int64_t>(hi) + 2 * a)] != f)
        return "round trip face -> hi cell -> face fails on axis " + ax;
    }
    for (std::size_t r = 0; r < F.faceOf.size(); ++r)
      if (F.unknownOf[static_cast<std::size_t>(F.faceOf[r])] != static_cast<int32_t>(r)) return "faceOf/unknownOf mismatch";
  }
  // every fluid cell's six entries: a face, a wall (wallFace set) or a port, consistent with fid
  for (int32_t P = 0; P < static_cast<int32_t>(nF); ++P) {
    for (int d = 0; d < 6; ++d) {
      const std::size_t e = static_cast<std::size_t>(6 * static_cast<int64_t>(P) + d);
      const int32_t nb = g.fluidNeighbour(P, d);
      const int32_t cf = m.cellFace[e];
      const int32_t wf = g.wallFace[e];
      const FaceSpace& F = m.F[static_cast<std::size_t>(d / 2)];
      if (nb >= 0) {
        if (cf < 0 || F.kind[static_cast<std::size_t>(cf)] != FaceKind::Interior) return "fluid neighbour without an Interior face";
        if (wf >= 0) return "fluid neighbour with a wall face";
      } else if (mark[e] != 0) {
        if (cf < 0 || F.kind[static_cast<std::size_t>(cf)] == FaceKind::Interior) return "port without a port face";
        if ((F.kind[static_cast<std::size_t>(cf)] == FaceKind::Inflow) != (mark[e] == 1)) return "port kind mismatch";
        if (wf < 0 || g.wettedIsCap[static_cast<std::size_t>(wf)] == 0) return "port face is not a cap wetted face";
      } else {
        if (cf >= 0) return "wall direction carries a face";
        if (wf < 0) return "wall direction without a wetted face";
        if (g.wettedIsCap[static_cast<std::size_t>(wf)] != 0) return "cap wetted face without a port face";
      }
    }
  }
  // port face counts per bore equal the geometry's
  std::vector<int64_t> in(static_cast<std::size_t>(g.nBores), 0), out(static_cast<std::size_t>(g.nBores), 0);
  for (int a = 0; a < 3; ++a) {
    const FaceSpace& F = m.F[static_cast<std::size_t>(a)];
    for (int64_t f = 0; f < F.size(); ++f) {
      if (F.kind[static_cast<std::size_t>(f)] == FaceKind::Inflow) ++in[static_cast<std::size_t>(F.bore[static_cast<std::size_t>(f)])];
      if (F.kind[static_cast<std::size_t>(f)] == FaceKind::Outflow) ++out[static_cast<std::size_t>(F.bore[static_cast<std::size_t>(f)])];
    }
  }
  for (int b = 0; b < g.nBores; ++b) {
    if (in[static_cast<std::size_t>(b)] != static_cast<int64_t>(g.inflow[static_cast<std::size_t>(b)].size())) return "inflow count per bore differs";
    if (out[static_cast<std::size_t>(b)] != static_cast<int64_t>(g.outflow[static_cast<std::size_t>(b)].size())) return "outflow count per bore differs";
  }
  return "";
}

}  // namespace e19a
