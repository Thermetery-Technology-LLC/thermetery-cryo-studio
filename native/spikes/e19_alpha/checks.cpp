// ============================================================================================
// checks.cpp - see checks.hpp.
// ============================================================================================
#include "checks.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <functional>
#include <limits>
#include <utility>
#include <stdexcept>
#include <string>
#include <vector>

#include "bicgstab.hpp"
#include "common.hpp"
#include "convection.hpp"
#include "energy.hpp"
#include "fieldio.hpp"
#include "geometry.hpp"
#include "mac.hpp"
#include "momentum.hpp"
#include "poisson.hpp"
#include "projection.hpp"
#include "seam.hpp"
#include "simplec.hpp"

namespace e19a {

namespace {

/// Collects PASS / FAIL lines, prints them as they come, and counts failures.
class Reporter {
 public:
  void line(const std::string& s) {
    std::fputs(s.c_str(), stdout);
    std::fputs("\n", stdout);
    std::fflush(stdout);
    text_ += s;
    text_ += "\n";
  }
  bool expect(bool ok, const std::string& what) {
    line(std::string(ok ? "PASS " : "FAIL ") + what);
    if (!ok) ++failures_;
    return ok;
  }
  int failures() const { return failures_; }
  const std::string& text() const { return text_; }

 private:
  std::string text_;
  int failures_{0};
};

std::string bitsHex(double v) {
  uint64_t u = 0;
  std::memcpy(&u, &v, sizeof(u));
  static const char hex[] = "0123456789abcdef";
  std::string s = "0x";
  for (int sh = 60; sh >= 0; sh -= 4) s += hex[(u >> sh) & 0xFu];
  return s;
}

bool sameBits(double a, double b) { return std::memcmp(&a, &b, sizeof(double)) == 0; }

// ---- V1: writer and reductions -------------------------------------------------------------------
void checkV1(Reporter& rep, const CheckOptions&) {
  rep.line("== v1 writer and reductions");
  // fmt (plan 6.3)
  struct Case { double v; const char* want; bool nonFinite; };
  const Case cases[] = {
      {0.1, "0.1", false},
      {-0.0, "-0", false},
      {1e-300, "1e-300", false},
      {1.0, "1", false},
      {-2.5, "-2.5", false},
      {std::numeric_limits<double>::quiet_NaN(), "null", true},
      {std::numeric_limits<double>::infinity(), "null", true},
      {-std::numeric_limits<double>::infinity(), "null", true},
  };
  for (const Case& c : cases) {
    fmtResetNonFinite();
    const std::string got = fmt(c.v);
    const bool flag = fmtSawNonFinite();
    rep.expect(got == c.want && flag == c.nonFinite,
               std::string("v1 fmt -> \"") + got + "\" (want \"" + c.want + "\"), non-finite flag " +
                   (flag ? "set" : "clear"));
  }
  fmtResetNonFinite();
  rep.expect(fmt(int64_t{-9007199254740993}) == "-9007199254740993", "v1 fmt int64");

  // JsonWriter / TsvWriter shape (plan 6.3)
  {
    JsonWriter j;
    j.kv("schema", "x");
    j.kv("n", int64_t{3});
    j.beginObject("sub");
    j.kv("a", 0.5);
    j.kvArray("arr", std::vector<int64_t>{1, -1});
    j.endObject();
    j.beginObject("empty");
    j.endObject();
    j.kvRaw("nested", "[[1, 2], [3, 4]]");
    j.kv("flag", true);
    const std::string got = j.finish();
    const std::string want =
        "{\n  \"schema\": \"x\",\n  \"n\": 3,\n  \"sub\": {\n    \"a\": 0.5,\n    \"arr\": [1, -1]\n"
        "  },\n  \"empty\": {},\n  \"nested\": [[1, 2], [3, 4]],\n  \"flag\": true\n}\n";
    rep.expect(got == want, "v1 JsonWriter layout (one key per line, two-space indent, inline arrays, final LF)");
  }

  // Fixed-block reductions at widths 1, 3, 8 and 20 (plan V1): the same bits.
  const int64_t sizes[] = {0, 1, 255, 256, 257, 1000003};
  const unsigned widths[] = {1u, 3u, 8u, 20u};
  for (const int64_t n : sizes) {
    std::vector<double> a(static_cast<std::size_t>(n)), b(static_cast<std::size_t>(n));
    for (int64_t i = 0; i < n; ++i) {
      a[static_cast<std::size_t>(i)] = static_cast<double>(i % 97) / 97.0 - 0.5;
      b[static_cast<std::size_t>(i)] = static_cast<double>((7 * i) % 89) / 89.0 - 0.5;
    }
    double ref[4] = {0, 0, 0, 0};
    bool same = true;
    for (std::size_t w = 0; w < 4; ++w) {
      Pool pool(widths[w]);
      const double v[4] = {dotFixed(pool, a.data(), a.data(), n), dotFixed(pool, a.data(), b.data(), n),
                           sumFixed(pool, a.data(), n), maxAbs(pool, a.data(), n)};
      if (w == 0) {
        for (int q = 0; q < 4; ++q) ref[q] = v[q];
      } else {
        for (int q = 0; q < 4; ++q) same = same && sameBits(v[q], ref[q]);
      }
    }
    rep.expect(same, "v1 n=" + fmt(n) + " dot(a,a)=" + bitsHex(ref[0]) + " dot(a,b)=" + bitsHex(ref[1]) +
                         " sum(a)=" + bitsHex(ref[2]) + " maxAbs(a)=" + bitsHex(ref[3]) +
                         " identical at widths 1,3,8,20");
  }
  // A serial recomputation of the block model must give the same bits (the reduction is the
  // copied cg_cpu shape, not an accident of one width).
  {
    const int64_t n = 1000003;
    std::vector<double> a(static_cast<std::size_t>(n));
    for (int64_t i = 0; i < n; ++i) a[static_cast<std::size_t>(i)] = static_cast<double>(i % 97) / 97.0 - 0.5;
    const int64_t K = 256, chunk = (n + K - 1) / K;
    std::vector<double> part(static_cast<std::size_t>(K), 0.0);
    for (int64_t blk = 0; blk < K; ++blk) {
      const int64_t lo = std::min(n, blk * chunk), hi = std::min(n, blk * chunk + chunk);
      double s = 0.0;
      for (int64_t i = lo; i < hi; ++i) s += a[static_cast<std::size_t>(i)] * a[static_cast<std::size_t>(i)];
      part[static_cast<std::size_t>(blk)] = s;
    }
    for (int64_t w = K; w > 1; w /= 2)
      for (int64_t i = 0; i < w / 2; ++i) part[static_cast<std::size_t>(i)] += part[static_cast<std::size_t>(i + w / 2)];
    Pool pool(8u);
    rep.expect(sameBits(part[0], dotFixed(pool, a.data(), a.data(), n)),
               "v1 dotFixed equals the serial 256-block model, bits " + bitsHex(part[0]));
  }
  // maxAbs propagates NaN.
  {
    std::vector<double> a = {1.0, -3.0, std::numeric_limits<double>::quiet_NaN(), 2.0};
    Pool pool(3u);
    rep.expect(std::isnan(maxAbs(pool, a.data(), 4)), "v1 maxAbs propagates NaN");
  }
}

struct CheckEntry {
  const char* name;
  std::function<void(Reporter&, const CheckOptions&)> run;
};

// ---- geom and mac: the plan 2.2 table, the 2.3 ports, the Robin order, the face spaces -------------
struct TableRow {
  CaseKind kind;
  int cpm;
  int64_t nx, ny, nz, total, solid, fluid, ix, iy, iz, wetted, portTotal, portPerBore;
};
// plan 2.2, "Expected counts" (inflow = outflow faces, in total and per bore)
const TableRow kTable[9] = {
    {CaseKind::Parallel, 2, 160, 120, 20, 384000, 312320, 71680, 71168, 62720, 62720, 36864, 512, 64},
    {CaseKind::Parallel, 3, 240, 180, 30, 1296000, 1054080, 241920, 240768, 221760, 221760, 82944, 1152, 144},
    {CaseKind::Parallel, 4, 320, 240, 40, 3072000, 2498560, 573440, 571392, 537600, 537600, 147456, 2048, 256},
    {CaseKind::Serpentine, 2, 160, 120, 20, 384000, 310528, 73472, 72736, 64960, 64288, 36864, 64, 64},
    {CaseKind::Serpentine, 3, 240, 180, 30, 1296000, 1048032, 247968, 246312, 228816, 227304, 82944, 144, 144},
    {CaseKind::Serpentine, 4, 320, 240, 40, 3072000, 2484224, 587776, 584832, 553728, 551040, 147456, 256, 256},
    {CaseKind::Bore, 2, 160, 36, 20, 115200, 106240, 8960, 8896, 7840, 7840, 4608, 64, 64},
    {CaseKind::Bore, 3, 240, 54, 30, 388800, 358560, 30240, 30096, 27720, 27720, 10368, 144, 144},
    {CaseKind::Bore, 4, 320, 72, 40, 921600, 849920, 71680, 71424, 67200, 67200, 18432, 256, 256},
};

std::string rowTag(const TableRow& t) { return std::string(caseName(t.kind)) + " cpm " + std::to_string(t.cpm); }

void checkGeom(Reporter& rep, const CheckOptions&) {
  rep.line("== geom plan 2.2 counts, 2.3 ports, Robin order");
  for (const TableRow& t : kTable) {
    const Geometry g = buildCase({t.kind, t.cpm});
    const GeometryCounts c = countGeometry(g);
    int64_t in = 0, out = 0;
    bool perBore = true;
    for (int b = 0; b < g.nBores; ++b) {
      in += c.inflowFaces[static_cast<std::size_t>(b)];
      out += c.outflowFaces[static_cast<std::size_t>(b)];
      perBore = perBore && c.inflowFaces[static_cast<std::size_t>(b)] == t.portPerBore &&
                c.outflowFaces[static_cast<std::size_t>(b)] == t.portPerBore;
    }
    const bool counts = g.nx == t.nx && g.ny == t.ny && g.nz == t.nz && g.totalCells() == t.total &&
                        c.solidCells == t.solid && c.fluidCells == t.fluid && c.interiorFaces[0] == t.ix &&
                        c.interiorFaces[1] == t.iy && c.interiorFaces[2] == t.iz && c.wettedFaces == t.wetted &&
                        in == t.portTotal && out == t.portTotal && perBore;
    rep.expect(counts, "geom " + rowTag(t) + " grid " + fmt(g.nx) + "x" + fmt(g.ny) + "x" + fmt(g.nz) + " total " +
                           fmt(g.totalCells()) + " solid " + fmt(c.solidCells) + " fluid " + fmt(c.fluidCells) +
                           " interior " + fmt(c.interiorFaces[0]) + "/" + fmt(c.interiorFaces[1]) + "/" +
                           fmt(c.interiorFaces[2]) + " wetted " + fmt(c.wettedFaces) + " inflow " + fmt(in) +
                           " outflow " + fmt(out) + " (plan 2.2 table)");
    rep.expect(c.wallFaceSet == c.wettedFaces && c.capWettedFaces == in + out,
               "geom " + rowTag(t) + " wallFace set " + fmt(c.wallFaceSet) + " = wetted, cap wetted " +
                   fmt(c.capWettedFaces) + " = port faces");
    // ports, plan 2.3 item 5 (x plane in cells: 5 mm and 75 mm)
    bool ports = true;
    const int64_t x5 = 5 * t.cpm, x75 = 75 * t.cpm;
    for (int b = 0; b < g.nBores; ++b) {
      const PortInfo& pi = g.inletInfo[static_cast<std::size_t>(b)];
      const PortInfo& po = g.outletInfo[static_cast<std::size_t>(b)];
      ports = ports && pi.dOpen == 1 && pi.faceDir == 0 && pi.planeIndex == x5;
      if (t.kind == CaseKind::Serpentine) {
        ports = ports && po.dOpen == 1 && po.faceDir == 0 && po.planeIndex == x5 && pi.faceBox[1] == 7 * t.cpm &&
                pi.faceBox[4] + 1 == 11 * t.cpm && po.faceBox[1] == 49 * t.cpm && po.faceBox[4] + 1 == 53 * t.cpm;
      } else {
        ports = ports && po.dOpen == 0 && po.faceDir == 1 && po.planeIndex == x75;
      }
    }
    rep.expect(ports, "geom " + rowTag(t) + " port faces as plan 2.3 item 5");
    const bool robin = t.kind == CaseKind::Parallel ? (c.robinGroupedByBore && !c.robinIsCbfOrder) : c.robinIsCbfOrder;
    rep.expect(robin, "geom " + rowTag(t) + (t.kind == CaseKind::Parallel ? " Robin order grouped by channel"
                                                                        : " Robin order = collectBoundaryFaces order"));
  }
}

void checkMac(Reporter& rep, const CheckOptions&) {
  rep.line("== mac face spaces (plan 2.4)");
  for (const TableRow& t : kTable) {
    const Geometry g = buildCase({t.kind, t.cpm});
    const Mac m = buildMac(g);
    const MacCounts c = countMac(m);
    const bool interior = c.interior[0] == t.ix && c.interior[1] == t.iy && c.interior[2] == t.iz;
    rep.expect(interior, "mac " + rowTag(t) + " Interior faces " + fmt(c.interior[0]) + "/" + fmt(c.interior[1]) + "/" +
                             fmt(c.interior[2]) + " (plan 2.2 table)");
    const bool ports = c.inflow[0] == t.portTotal && c.outflow[0] == t.portTotal && c.inflow[1] == 0 &&
                       c.inflow[2] == 0 && c.outflow[1] == 0 && c.outflow[2] == 0;
    rep.expect(ports, "mac " + rowTag(t) + " x-axis inflow " + fmt(c.inflow[0]) + " outflow " + fmt(c.outflow[0]) +
                          ", none on y and z");
    const std::string why = verifyMac(g, m);
    rep.expect(why.empty(), "mac " + rowTag(t) + " structure (two fluid sides, six entries per cell, round trip)" +
                                (why.empty() ? "" : ": " + why));
  }
  // The verifier itself must see a broken table (a check that cannot fail proves nothing).
  {
    const Geometry g = buildCase({CaseKind::Bore, 2});
    Mac broken = buildMac(g);
    broken.cellFace[6 * 100 + 1] = -1;  // drop the +x face of fluid cell 100
    const std::string a = verifyMac(g, broken);
    Mac broken2 = buildMac(g);
    broken2.F[1].hi[5] = broken2.F[1].lo[5];  // a y-face whose two sides are the same cell
    const std::string b = verifyMac(g, broken2);
    rep.expect(!a.empty() && !b.empty(), "mac verifier rejects two corrupted tables (" + a + "; " + b + ")");
  }
}

// ---- V2: BiCGStab -------------------------------------------------------------------------------------
std::string krylovLine(const KrylovResult& k) {
  return std::string(krylovStatusName(k.status)) + ", iterations " + fmt(k.iterations) + ", breakdownRestarts " +
         fmt(k.breakdownRestarts) + ", residualRestarts " + fmt(k.residualRestarts) + ", trueRelRes " +
         fmt(k.trueRelRes);
}

/// A non-symmetric 7-point upwind operator on an nx x ny x nz box (V2 c): per face a diffusion
/// conductance D and a convective flux F (outward from the row) from fixed integer formulas;
/// a_nb = D + max(-F, 0), a_P = sum over all six faces (D + max(F, 0)) + 0.01. Faces on the box
/// boundary are Dirichlet-zero walls (their D + max(F, 0) stays on the diagonal).
Op7 boxUpwindOperator(int nx, int ny, int nz) {
  Op7 A;
  A.n = static_cast<int64_t>(nx) * ny * nz;
  A.diag.assign(static_cast<std::size_t>(A.n), 0.0);
  A.off.assign(static_cast<std::size_t>(6 * A.n), 0.0);
  A.nb.assign(static_cast<std::size_t>(6 * A.n), -1);
  const auto id = [&](int i, int j, int k) { return static_cast<int64_t>(i) + nx * (static_cast<int64_t>(j) + static_cast<int64_t>(ny) * k); };
  // velocity per axis on the face between a cell and its + neighbour, from the lower cell's (i,j,k)
  const auto faceU = [&](int axis, int i, int j, int k) {
    const double base[3] = {2.0, -1.25, 0.75};
    return base[axis] * (1.0 + 0.125 * static_cast<double>((i + 2 * j + 3 * k) % 4));
  };
  const auto faceD = [&](int i, int j, int k) { return 1.0 + 0.1 * static_cast<double>((3 * i + 5 * j + 7 * k) % 4); };
  for (int k = 0; k < nz; ++k)
    for (int j = 0; j < ny; ++j)
      for (int i = 0; i < nx; ++i) {
        const int64_t P = id(i, j, k);
        double diag = 0.01;
        for (int d = 0; d < 6; ++d) {
          const int axis = d / 2;
          const int s = (d % 2 == 0) ? -1 : 1;
          int c[3] = {i, j, k};
          c[axis] += s;
          // the face's lower cell
          int lo[3] = {i, j, k};
          if (s < 0) lo[axis] -= 1;
          const double U = faceU(axis, lo[0], lo[1], lo[2]);
          const double F = s > 0 ? U : -U;  // outward from P
          const double D = faceD(lo[0], lo[1], lo[2]);
          const bool inside = c[0] >= 0 && c[0] < nx && c[1] >= 0 && c[1] < ny && c[2] >= 0 && c[2] < nz;
          diag += D + (F > 0 ? F : 0.0);
          if (inside) {
            A.nb[static_cast<std::size_t>(6 * P + d)] = static_cast<int32_t>(id(c[0], c[1], c[2]));
            A.off[static_cast<std::size_t>(6 * P + d)] = D + (F < 0 ? -F : 0.0);
          }
        }
        A.diag[static_cast<std::size_t>(P)] = diag;
      }
  return A;
}

void zeroResidualHook(double* r, int64_t n) {
  for (int64_t i = 0; i < n; ++i) r[i] = 0.0;
}

void checkV2(Reporter& rep, const CheckOptions& opt) {
  rep.line("== v2 BiCGStab (plan 2.8)");
  // (a) identity: one iteration
  {
    Op7 A;
    A.n = 50;
    A.diag.assign(50, 1.0);
    A.off.assign(300, 0.0);
    A.nb.assign(300, -1);
    std::vector<double> b(50), x(50, 0.0);
    for (int i = 0; i < 50; ++i) b[static_cast<std::size_t>(i)] = 1.0 + 0.5 * i;
    Pool pool(resolveWidth(opt.threads, A.n));
    const KrylovResult k = bicgstab(pool, A, b.data(), x.data(), 1e-12, 100);
    rep.expect(k.status == KrylovStatus::Converged && k.iterations == 1 && x == b, "v2(a) identity: " + krylovLine(k));
  }
  // (b) A = [[1, 2], [0, -1]], b = (1, 1): rhat . v = 0 at the first step, again after the restart
  {
    Op7 A;
    A.n = 2;
    A.diag = {1.0, -1.0};
    A.off.assign(12, 0.0);
    A.nb.assign(12, -1);
    A.nb[1] = 1;      // row 0, +x neighbour = unknown 1
    A.off[1] = -2.0;  // (A x)_0 = x0 - (-2) x1
    std::vector<double> b = {1.0, 1.0}, x = {0.0, 0.0};
    Pool pool(1u);
    const KrylovResult k = bicgstab(pool, A, b.data(), x.data(), 1e-12, 100);
    rep.expect(k.status == KrylovStatus::Breakdown && k.breakdownRestarts == 1, "v2(b) breakdown: " + krylovLine(k));
  }
  const int bx = 10, by = 7, bz = 5;
  const Op7 A = boxUpwindOperator(bx, by, bz);
  std::vector<double> xs(static_cast<std::size_t>(A.n)), b(static_cast<std::size_t>(A.n));
  for (int64_t i = 0; i < A.n; ++i) xs[static_cast<std::size_t>(i)] = 1.0 + 0.01 * static_cast<double>((i * 13 + (i / 10) * 7 + (i / 70) * 3) % 17);
  {
    Pool pool(1u);
    applyOp7(pool, A, xs.data(), b.data());
  }
  // (b') true-residual miss forced by the hook: two residualRestarts, then Stagnated
  {
    std::vector<double> x(static_cast<std::size_t>(A.n), 0.0);
    BicgTestHook hook;
    hook.onRecursiveResidual = zeroResidualHook;
    Pool pool(resolveWidth(opt.threads, A.n));
    const KrylovResult k = bicgstab(pool, A, b.data(), x.data(), 1e-12, 1000, &hook);
    rep.expect(k.status == KrylovStatus::Stagnated && k.residualRestarts == 2, "v2(b') forced miss: " + krylovLine(k));
  }
  // (c) b = A x*, relTol 1e-12: |x - x*|_inf / |x*|_inf <= 1e-9;  (d) widths 1 and 8 identical
  std::vector<double> x1(static_cast<std::size_t>(A.n), 0.0), x8(static_cast<std::size_t>(A.n), 0.0);
  KrylovResult k1, k8;
  {
    Pool pool(1u);
    k1 = bicgstab(pool, A, b.data(), x1.data(), 1e-12, 5000);
  }
  {
    Pool pool(8u);
    k8 = bicgstab(pool, A, b.data(), x8.data(), 1e-12, 5000);
  }
  double emax = 0.0, xmax = 0.0;
  for (int64_t i = 0; i < A.n; ++i) {
    emax = std::max(emax, std::fabs(x1[static_cast<std::size_t>(i)] - xs[static_cast<std::size_t>(i)]));
    xmax = std::max(xmax, std::fabs(xs[static_cast<std::size_t>(i)]));
  }
  rep.expect(k1.status == KrylovStatus::Converged && emax / xmax <= 1e-9,
             "v2(c) 10x7x5 upwind box: " + krylovLine(k1) + ", |x-x*|/|x*| = " + fmt(emax / xmax) + " (<= 1e-9)");
  const bool same = std::memcmp(x1.data(), x8.data(), sizeof(double) * x1.size()) == 0 && k1.iterations == k8.iterations &&
                    sameBits(k1.trueRelRes, k8.trueRelRes);
  rep.expect(same, "v2(d) widths 1 and 8: x memcmp equal, iterations " + fmt(k1.iterations) + " and " + fmt(k8.iterations));
  // b = 0 returns x = 0
  {
    std::vector<double> z(static_cast<std::size_t>(A.n), 0.0), x(static_cast<std::size_t>(A.n), 3.0);
    Pool pool(1u);
    const KrylovResult k = bicgstab(pool, A, z.data(), x.data(), 1e-12, 10);
    bool zero = true;
    for (const double v : x) zero = zero && v == 0.0;
    rep.expect(k.status == KrylovStatus::Converged && zero, "v2 b = 0 gives x = 0: " + krylovLine(k));
  }
}

// ---- V3, V4: the Poisson wrapper ---------------------------------------------------------------------
/// The Poisson operator of plan 2.6 step 3, assembled by hand from the geometry (independent of
/// the wrapper and of the conduction assembly): (A phi)_P = sum over fluid neighbours
/// dx (phi_P - phi_nb) + (number of outflow faces of P) 2 dx phi_P, gathered in d = 0..5 order.
std::vector<double> handPoissonApply(const Geometry& g, const std::vector<double>& phi) {
  const int64_t nF = g.fluidCells();
  std::vector<int> nOut(static_cast<std::size_t>(nF), 0);
  for (const auto& list : g.outflow)
    for (const PortFace& pf : list) ++nOut[static_cast<std::size_t>(pf.fluid)];
  std::vector<double> q(static_cast<std::size_t>(nF), 0.0);
  for (int32_t P = 0; P < static_cast<int32_t>(nF); ++P) {
    const double pP = phi[static_cast<std::size_t>(P)];
    double s = 0.0;
    for (int d = 0; d < 6; ++d) {
      const int32_t nb = g.fluidNeighbour(P, d);
      if (nb >= 0) s += g.dx * (pP - phi[static_cast<std::size_t>(nb)]);
    }
    for (int o = 0; o < nOut[static_cast<std::size_t>(P)]; ++o) s += 2.0 * g.dx * pP;
    q[static_cast<std::size_t>(P)] = s;
  }
  return q;
}

void checkV3(Reporter& rep, const CheckOptions& opt) {
  rep.line("== v3 Poisson operator identity (bore cpm 2)");
  const Geometry g = buildCase({CaseKind::Bore, 2});
  const int64_t nF = g.fluidCells();
  std::vector<double> star(static_cast<std::size_t>(nF));
  for (int64_t P = 0; P < nF; ++P) {
    int64_t i = 0, j = 0, k = 0;
    g.ijk(g.cellOf[static_cast<std::size_t>(P)], i, j, k);
    star[static_cast<std::size_t>(P)] = std::sin(0.37 * static_cast<double>(i)) + std::cos(0.53 * static_cast<double>(j)) +
                                        0.1 * static_cast<double>(k);
  }
  const std::vector<double> Q = handPoissonApply(g, star);
  PoissonWrapper pw(g, opt.threads);
  std::vector<double> phi;
  const PoissonWrapper::Out o = pw.solve(Q, phi, false, 1e-13);
  double emax = 0.0, smax = 0.0;
  for (int64_t P = 0; P < nF; ++P) {
    emax = std::max(emax, std::fabs(phi[static_cast<std::size_t>(P)] - star[static_cast<std::size_t>(P)]));
    smax = std::max(smax, std::fabs(star[static_cast<std::size_t>(P)]));
  }
  rep.expect(o.ok && emax / smax <= 1e-8, "v3 wrapper vs hand operator: ok " + std::string(o.ok ? "true" : "false") +
                                              ", PCG iterations " + fmt(o.iterations) + ", relRes " + fmt(o.relRes) +
                                              ", |phi-phi*|/|phi*| = " + fmt(emax / smax) + " (<= 1e-8)");
  // The warm path (initialT = the previous phi scattered to the full grid) from the converged
  // field needs fewer iterations than the cold solve and lands on the same field.
  std::vector<double> warm = phi;
  const PoissonWrapper::Out w = pw.solve(Q, warm, true, 1e-13);
  double dmax = 0.0;
  for (int64_t P = 0; P < nF; ++P) dmax = std::max(dmax, std::fabs(warm[static_cast<std::size_t>(P)] - star[static_cast<std::size_t>(P)]));
  rep.expect(w.ok && w.iterations < o.iterations && dmax / smax <= 1e-8,
             "v3 warm start from the solution: PCG iterations " + fmt(w.iterations) + ", |phi-phi*|/|phi*| = " + fmt(dmax / smax));
}

struct V4Level {
  int cpm;
  int64_t fluid;
  int64_t iterations;
  double relRes;
  double eInf, e2;
  bool ok;
};

/// meanMode false: the plan's field cos cos sin. meanMode true (added after the B0-B10 review):
/// (1 + cos cos) sin, which adds the section-mean mode sin(pi (x1 - x) / 2L); that mode is not
/// screened by a transverse wavenumber, so the outflow half-cell Dirichlet face sets its error.
V4Level v4Solve(int cpm, int threads, bool meanMode = false) {
  const Geometry g = buildCase({CaseKind::Bore, cpm});
  const int64_t nF = g.fluidCells();
  // the bore's extent from its cells: x0 <= x <= x1, y0 <= y <= y0 + W, z0 <= z <= z0 + H
  int64_t lo[3] = {INT64_MAX, INT64_MAX, INT64_MAX}, hi[3] = {INT64_MIN, INT64_MIN, INT64_MIN};
  for (const int64_t idx : g.cellOf) {
    int64_t c[3] = {0, 0, 0};
    g.ijk(idx, c[0], c[1], c[2]);
    for (int q = 0; q < 3; ++q) {
      lo[q] = std::min(lo[q], c[q]);
      hi[q] = std::max(hi[q], c[q]);
    }
  }
  const double dx = g.dx;
  const double x0 = static_cast<double>(lo[0]) * dx, x1 = static_cast<double>(hi[0] + 1) * dx;
  const double y0 = static_cast<double>(lo[1]) * dx, W = static_cast<double>(hi[1] + 1 - lo[1]) * dx;
  const double z0 = static_cast<double>(lo[2]) * dx, H = static_cast<double>(hi[2] + 1 - lo[2]) * dx;
  const double L = x1 - x0;
  const double pi = 3.14159265358979323846;
  const double k2 = (pi / W) * (pi / W) + (pi / H) * (pi / H) + (pi / (2.0 * L)) * (pi / (2.0 * L));
  std::vector<double> exact(static_cast<std::size_t>(nF)), Q(static_cast<std::size_t>(nF));
  for (int64_t P = 0; P < nF; ++P) {
    int64_t i = 0, j = 0, k = 0;
    g.ijk(g.cellOf[static_cast<std::size_t>(P)], i, j, k);
    const double x = (static_cast<double>(i) + 0.5) * dx, y = (static_cast<double>(j) + 0.5) * dx,
                 z = (static_cast<double>(k) + 0.5) * dx;
    if (!meanMode) {
      const double ph = std::cos(pi * (y - y0) / W) * std::cos(pi * (z - z0) / H) * std::sin(pi * (x1 - x) / (2.0 * L));
      exact[static_cast<std::size_t>(P)] = ph;
      Q[static_cast<std::size_t>(P)] = dx * dx * dx * k2 * ph;  // -dx^3 lap(phi)
    } else {
      const double sx = std::sin(pi * (x1 - x) / (2.0 * L));
      const double cc = std::cos(pi * (y - y0) / W) * std::cos(pi * (z - z0) / H);
      exact[static_cast<std::size_t>(P)] = (1.0 + cc) * sx;
      const double kx2 = (pi / (2.0 * L)) * (pi / (2.0 * L));
      Q[static_cast<std::size_t>(P)] = dx * dx * dx * (k2 * cc * sx + kx2 * sx);  // -dx^3 lap(phi)
    }
  }
  PoissonWrapper pw(g, threads);
  std::vector<double> phi;
  const PoissonWrapper::Out o = pw.solve(Q, phi, false, 1e-13);
  double eInf = 0.0, sum2 = 0.0;
  for (int64_t P = 0; P < nF; ++P) {
    const double e = phi[static_cast<std::size_t>(P)] - exact[static_cast<std::size_t>(P)];
    eInf = std::max(eInf, std::fabs(e));
    sum2 += e * e;
  }
  return {cpm, nF, o.iterations, o.relRes, eInf, std::sqrt(sum2 / static_cast<double>(nF)), o.ok};
}

/// One field of V4 on the levels cpms: a PASS line per level, the p2 band per pair, pInf as INFO;
/// the numbers go into the JSON object j (keys prefixed by `key`).
void v4Field(Reporter& rep, const CheckOptions& opt, const std::vector<int>& cpms, const std::string& tag, bool meanMode,
             JsonWriter& j) {
  std::vector<V4Level> lv;
  for (const int c : cpms) {
    lv.push_back(v4Solve(c, opt.threads, meanMode));
    const V4Level& l = lv.back();
    rep.expect(l.ok, tag + " cpm " + fmt(l.cpm) + " (" + fmt(l.fluid) + " fluid cells): PCG iterations " +
                         fmt(l.iterations) + ", relRes " + fmt(l.relRes) + ", eInf " + fmt(l.eInf) + ", e2 " + fmt(l.e2));
  }
  std::vector<double> p2s, pInfs;
  for (std::size_t q = 0; q + 1 < lv.size(); ++q) {
    // h1 / h2 = cpm2 / cpm1 (h = 1 mm / cpm)
    const double hr = std::log(static_cast<double>(lv[q + 1].cpm) / static_cast<double>(lv[q].cpm));
    const double p2 = std::log(lv[q].e2 / lv[q + 1].e2) / hr;
    const double pInf = std::log(lv[q].eInf / lv[q + 1].eInf) / hr;
    p2s.push_back(p2);
    pInfs.push_back(pInf);
    const std::string pair = "(" + fmt(4 * lv[q].cpm) + "," + fmt(4 * lv[q + 1].cpm) + ")";
    rep.expect(p2 >= 1.8 && p2 <= 2.2, tag + " order p2 " + pair + " = " + fmt(p2) + " (1.8 to 2.2)");
    rep.line("INFO " + tag + " order pInf " + pair + " = " + fmt(pInf) + " (reported; expected >= 1.8)");
  }
  std::vector<int64_t> fl, its;
  std::vector<double> rr, ei, e2;
  for (const V4Level& l : lv) {
    fl.push_back(l.fluid);
    its.push_back(l.iterations);
    rr.push_back(l.relRes);
    ei.push_back(l.eInf);
    e2.push_back(l.e2);
  }
  j.kvArray("fluidCells", fl);
  j.kvArray("pcgIterations", its);
  j.kvArray("relRes", rr);
  j.kvArray("eInf", ei);
  j.kvArray("e2", e2);
  j.kvArray("p2", p2s);
  j.kvArray("pInf", pInfs);
}

void checkV4Levels(Reporter& rep, const CheckOptions& opt, const std::vector<int>& cpms, const std::string& name) {
  rep.line("== " + name + " Poisson manufactured solution (bore cpm " + fmtArray(cpms) + ")");
  JsonWriter j;
  j.kv("schema", "e19-alpha-check-v4-2");
  j.kvArray("cpm", cpms);
  v4Field(rep, opt, cpms, name, false, j);
  // Added after the B0-B10 review: the plan's field is one transverse eigenmode, screened about
  // 0.9 mm from the outflow plane, so a wrong outflow half-cell Dirichlet factor barely moves its
  // e2. The same band on the field with the section-mean mode added catches it.
  rep.line("== " + name + " mean-mode field (1 + cos cos) sin (added after the B0-B10 review)");
  j.beginObject("meanMode");
  v4Field(rep, opt, cpms, name + " mean-mode", true, j);
  j.endObject();
  if (!opt.outDir.empty()) writeFile(opt.outDir + "/" + name + ".json", j.finish());
}

void checkV4(Reporter& rep, const CheckOptions& opt) { checkV4Levels(rep, opt, {2, 3, 4}, "v4"); }
void checkV4Lite(Reporter& rep, const CheckOptions& opt) { checkV4Levels(rep, opt, {2, 3}, "v4-lite"); }

// ---- synthetic box (V5, V12): every grid cell is fluid, built here, independent of --case -------
/// An nx x ny x nz box of fluid cells (no solid padding), one bore. Box-boundary faces in the
/// directions of `inflowDirs` are inflow port faces, those in `outflowDirs` outflow port faces,
/// every other box-boundary face is a wall (a wetted face with no solid cell).
Geometry makeBoxGeometry(int64_t nx, int64_t ny, int64_t nz, double dx, const std::vector<int>& inflowDirs,
                         const std::vector<int>& outflowDirs) {
  Geometry g;
  g.kind = CaseKind::Bore;
  g.cpm = 0;
  g.nx = nx;
  g.ny = ny;
  g.nz = nz;
  g.dx = dx;
  const int64_t total = nx * ny * nz;
  g.solid.assign(static_cast<std::size_t>(total), 0);
  std::vector<int32_t> fid(static_cast<std::size_t>(total));
  for (int64_t i = 0; i < total; ++i) {
    fid[static_cast<std::size_t>(i)] = static_cast<int32_t>(i);
    g.cellOf.push_back(i);
    g.bore.push_back(0);
  }
  g.fid = std::make_shared<const std::vector<int32_t>>(std::move(fid));
  g.nBores = 1;
  g.inflow.resize(1);
  g.outflow.resize(1);
  g.inletInfo.resize(1);
  g.outletInfo.resize(1);
  g.wallFace.assign(static_cast<std::size_t>(6 * total), -1);
  const auto has = [](const std::vector<int>& v, int d) { return std::find(v.begin(), v.end(), d) != v.end(); };
  for (int64_t P = 0; P < total; ++P) {
    for (int d = 0; d < 6; ++d) {
      if (g.gridNeighbour(P, d) >= 0) continue;
      const PortFace pf{static_cast<int32_t>(P), static_cast<int8_t>(d)};
      if (has(inflowDirs, d)) {
        g.inflow[0].push_back(pf);
      } else if (has(outflowDirs, d)) {
        g.outflow[0].push_back(pf);
      } else {
        g.wallFace[static_cast<std::size_t>(6 * P + d)] = static_cast<int32_t>(g.wettedSolid.size());
        g.wettedSolid.push_back(-1);
        g.wettedFluid.push_back(static_cast<int32_t>(P));
        g.wettedDir.push_back(static_cast<int8_t>(opposite(d)));
        g.wettedIsCap.push_back(0);
        g.wettedCbfIndex.push_back(static_cast<int64_t>(g.wettedCbfIndex.size()));
      }
    }
  }
  return g;
}

/// Observed order between two levels whose spacing halves: log2(e1 / e2).
double order2(double e1, double e2) { return std::log(e1 / e2) / std::log(2.0); }

// ---- V5: energy operator, manufactured solution (G8-lite) -----------------------------------------
struct NormErr {
  double l1{0}, l2{0}, linf{0};
};

struct V5Level {
  int cpmm;  // cells per mm
  NormErr e;
  EnergyResult r;
};

/// The 4 x 4 x 16 mm box at dx = 1 mm / cpmm, plug flux along x, adiabatic walls,
/// theta = cos(pi xi) cos(pi eta) cos(pi zeta), U for a cell Peclet number of 10 at dx = 0.5 mm.
V5Level v5Solve(int cpmm, Scheme scheme, int threads, int maxSweeps = EnergyControls{}.maxSweeps) {
  const Props props;
  const double dx = 1e-3 / static_cast<double>(cpmm);
  const int64_t nx = 16 * cpmm, ny = 4 * cpmm, nz = 4 * cpmm;
  const Geometry g = makeBoxGeometry(nx, ny, nz, dx, {0}, {1});
  const Mac mac = buildMac(g);
  const double L = 16e-3, W = 4e-3, H = 4e-3;
  const double U = 10.0 * props.kf / (props.rho * props.cp * 0.5e-3);
  const double pi = 3.14159265358979323846;
  Flow flow;
  for (int a = 0; a < 3; ++a) flow.m[static_cast<std::size_t>(a)].assign(static_cast<std::size_t>(mac.F[static_cast<std::size_t>(a)].size()), 0.0);
  const double mx = props.rho * U * dx * dx;
  for (double& v : flow.m[0]) v = mx;
  const int64_t n = g.fluidCells();
  std::vector<double> exact(static_cast<std::size_t>(n)), src(static_cast<std::size_t>(n));
  const double kx = pi / L, ky = pi / W, kz = pi / H;
  for (int64_t P = 0; P < n; ++P) {
    int64_t i = 0, j = 0, k = 0;
    g.ijk(P, i, j, k);
    const double x = (static_cast<double>(i) + 0.5) * dx, y = (static_cast<double>(j) + 0.5) * dx,
                 z = (static_cast<double>(k) + 0.5) * dx;
    const double cx = std::cos(kx * x), cy = std::cos(ky * y), cz = std::cos(kz * z);
    const double th = cx * cy * cz;
    exact[static_cast<std::size_t>(P)] = th;
    const double dthdx = -kx * std::sin(kx * x) * cy * cz;
    const double lap = -(kx * kx + ky * ky + kz * kz) * th;
    src[static_cast<std::size_t>(P)] = (props.rho * props.cp * U * dthdx - props.kf * lap) * dx * dx * dx;
  }
  // theta_in on the inflow faces: theta at the face centre (x = 0)
  std::array<std::vector<double>, 3> thIn;
  thIn[0].assign(static_cast<std::size_t>(mac.F[0].size()), 0.0);
  for (int64_t f = 0; f < mac.F[0].size(); ++f) {
    if (mac.F[0].kind[static_cast<std::size_t>(f)] != FaceKind::Inflow) continue;
    int64_t i = 0, j = 0, k = 0;
    g.ijk(mac.F[0].hi[static_cast<std::size_t>(f)], i, j, k);
    const double y = (static_cast<double>(j) + 0.5) * dx, z = (static_cast<double>(k) + 0.5) * dx;
    thIn[0][static_cast<std::size_t>(f)] = std::cos(ky * y) * std::cos(kz * z);
  }
  EnergyExtras ex;
  ex.inflowTheta = &thIn;
  ex.source = &src;
  // walls adiabatic: G_sf = 0 on every wetted face
  std::vector<double> Gsf(g.wettedSolid.size(), 0.0), wall(g.wettedSolid.size(), 0.0);
  EnergyControls c;
  c.scheme = scheme;
  c.maxSweeps = maxSweeps;
  Pool pool(resolveWidth(threads, n));
  std::vector<double> theta(static_cast<std::size_t>(n), 0.0);
  V5Level lv;
  lv.cpmm = cpmm;
  lv.r = solveEnergy(pool, g, mac, props, flow, Gsf, wall, c, theta, &ex);
  double s1 = 0.0, s2 = 0.0, smax = 0.0;
  for (int64_t P = 0; P < n; ++P) {
    const double e = std::fabs(theta[static_cast<std::size_t>(P)] - exact[static_cast<std::size_t>(P)]);
    s1 += e;
    s2 += e * e;
    smax = std::max(smax, e);
  }
  lv.e.l1 = s1 / static_cast<double>(n);
  lv.e.l2 = std::sqrt(s2 / static_cast<double>(n));
  lv.e.linf = smax;
  return lv;
}

/// V5's problem in another frame (added after the B0-B10 review): the box long along axis `ax`
/// (16 mm), the plug flux along +ax (rev false) or -ax (rev true), inflow on the upstream end,
/// outflow on the downstream end, theta = cos(pi s / L) cos(pi t1 / W) cos(pi t2 / H) in the
/// local coordinates (s along the flow from the inflow plane). Every frame is a rotation or
/// reflection of V5's +x frame, so its L1, L2 and Linf must equal the +x frame's to round-off:
/// this exercises the lateral (y, z) and negative-direction convective fluxes that V5 does not.
/// The frames are solved tighter than V5 (BiCGStab 1e-13, sweeps to 1e-13 K) so that the
/// comparison sees the operator, not where the default solve stopped. `ok` reports a solve
/// without BiCGStab failure and without the sweep cap.
NormErr v5SolveFrame(int cpmm, Scheme scheme, int threads, int ax, bool rev, bool& ok) {
  const Props props;
  const double dx = 1e-3 / static_cast<double>(cpmm);
  int64_t n3[3] = {4 * cpmm, 4 * cpmm, 4 * cpmm};
  double Ld[3] = {4e-3, 4e-3, 4e-3};
  n3[ax] = 16 * cpmm;
  Ld[ax] = 16e-3;
  const int din = 2 * ax + (rev ? 1 : 0), dout = 2 * ax + (rev ? 0 : 1);
  const Geometry g = makeBoxGeometry(n3[0], n3[1], n3[2], dx, {din}, {dout});
  const Mac mac = buildMac(g);
  const double U = 10.0 * props.kf / (props.rho * props.cp * 0.5e-3);
  const double pi = 3.14159265358979323846;
  Flow flow;
  for (int a = 0; a < 3; ++a) flow.m[static_cast<std::size_t>(a)].assign(static_cast<std::size_t>(mac.F[static_cast<std::size_t>(a)].size()), 0.0);
  const double mx = props.rho * U * dx * dx;
  for (double& v : flow.m[static_cast<std::size_t>(ax)]) v = rev ? -mx : mx;
  // the two lateral axes in ascending order
  const int t1 = ax == 0 ? 1 : 0, t2 = ax == 2 ? 1 : 2;
  const double ks = pi / Ld[ax], k1 = pi / Ld[t1], k2 = pi / Ld[t2];
  const auto local = [&](const double* x, double& s, double& y1, double& y2) {
    s = rev ? Ld[ax] - x[ax] : x[ax];
    y1 = x[t1];
    y2 = x[t2];
  };
  const int64_t n = g.fluidCells();
  std::vector<double> exact(static_cast<std::size_t>(n)), src(static_cast<std::size_t>(n));
  for (int64_t P = 0; P < n; ++P) {
    int64_t c[3] = {0, 0, 0};
    g.ijk(P, c[0], c[1], c[2]);
    double x[3];
    for (int q = 0; q < 3; ++q) x[q] = (static_cast<double>(c[q]) + 0.5) * dx;
    double sv = 0.0, y1 = 0.0, y2 = 0.0;
    local(x, sv, y1, y2);
    const double cs = std::cos(ks * sv), c1 = std::cos(k1 * y1), c2 = std::cos(k2 * y2);
    const double th = cs * c1 * c2;
    exact[static_cast<std::size_t>(P)] = th;
    const double dthds = -ks * std::sin(ks * sv) * c1 * c2;
    const double lap = -(ks * ks + k1 * k1 + k2 * k2) * th;
    src[static_cast<std::size_t>(P)] = (props.rho * props.cp * U * dthds - props.kf * lap) * dx * dx * dx;
  }
  std::array<std::vector<double>, 3> thIn;
  for (int a = 0; a < 3; ++a) thIn[static_cast<std::size_t>(a)].assign(static_cast<std::size_t>(mac.F[static_cast<std::size_t>(a)].size()), 0.0);
  const FaceSpace& Fa = mac.F[static_cast<std::size_t>(ax)];
  for (int64_t f = 0; f < Fa.size(); ++f) {
    if (Fa.kind[static_cast<std::size_t>(f)] != FaceKind::Inflow) continue;
    const int32_t P = Fa.lo[static_cast<std::size_t>(f)] >= 0 ? Fa.lo[static_cast<std::size_t>(f)] : Fa.hi[static_cast<std::size_t>(f)];
    int64_t c[3] = {0, 0, 0};
    g.ijk(P, c[0], c[1], c[2]);
    double x[3];
    for (int q = 0; q < 3; ++q) x[q] = (static_cast<double>(c[q]) + 0.5) * dx;
    double sv = 0.0, y1 = 0.0, y2 = 0.0;
    local(x, sv, y1, y2);
    thIn[static_cast<std::size_t>(ax)][static_cast<std::size_t>(f)] = std::cos(k1 * y1) * std::cos(k2 * y2);  // s = 0
  }
  EnergyExtras ex;
  ex.inflowTheta = &thIn;
  ex.source = &src;
  std::vector<double> Gsf(g.wettedSolid.size(), 0.0), wall(g.wettedSolid.size(), 0.0);
  EnergyControls ec;
  ec.scheme = scheme;
  ec.energyTol = 1e-13;
  ec.sweepTolK = 1e-13;
  Pool pool(resolveWidth(threads, n));
  std::vector<double> theta(static_cast<std::size_t>(n), 0.0);
  const EnergyResult er = solveEnergy(pool, g, mac, props, flow, Gsf, wall, ec, theta, &ex);
  ok = !er.sweepCapReached && er.bicgFailures == 0;
  NormErr e;
  double s1 = 0.0, s2 = 0.0, smax = 0.0;
  for (int64_t P = 0; P < n; ++P) {
    const double d = std::fabs(theta[static_cast<std::size_t>(P)] - exact[static_cast<std::size_t>(P)]);
    s1 += d;
    s2 += d * d;
    smax = std::max(smax, d);
  }
  e.l1 = s1 / static_cast<double>(n);
  e.l2 = std::sqrt(s2 / static_cast<double>(n));
  e.linf = smax;
  return e;
}

std::string energyLine(const EnergyResult& r) {
  return "sweeps " + fmt(r.sweeps) + (r.sweepCapReached ? " (cap)" : "") + ", BiCGStab iterations " +
         fmt(r.bicgIterations) + ", BiCGStab failures " + fmt(r.bicgFailures) + ", last change " + fmt(r.lastChange);
}

void checkV5(Reporter& rep, const CheckOptions& opt) {
  rep.line("== v5 energy operator, manufactured solution (4 x 4 x 16 mm box, dx 0.5, 0.25, 0.125 mm)");
  // A converged linear solve does not establish convergence of the deferred
  // correction. Only the explicitly lagged seam requests a single sweep.
  const auto capped = v5Solve(2, Scheme::VanLeer, opt.threads, 1).r;
  SeamRun normal, lagged;
  rep.expect(capped.sweeps == 1 && capped.sweepCapReached && capped.bicgFailures == 0 &&
                 !normal.recordEnergy(capped, false) && normal.sweepCaps == 1 && !normal.v10(),
             "v5 seam rejects capped van Leer solve: " + energyLine(capped));
  rep.expect(lagged.recordEnergy(capped, true) && lagged.sweepCaps == 0 && lagged.v10(),
             "v5 lagged seam accepts the requested single sweep");
  const int cpmms[3] = {2, 4, 8};
  JsonWriter j;
  j.kv("schema", "e19-alpha-check-v5-2");
  j.kvArray("cellsPerMm", std::vector<int>{2, 4, 8});
  for (const Scheme s : {Scheme::Upwind, Scheme::VanLeer}) {
    const std::string sn = schemeName(s);
    std::vector<V5Level> lv;
    for (const int c : cpmms) {
      lv.push_back(v5Solve(c, s, opt.threads));
      const V5Level& l = lv.back();
      rep.expect(!l.r.sweepCapReached && l.r.bicgFailures == 0,
                 "v5 " + sn + " dx 1/" + fmt(c) + " mm: " + energyLine(l.r) + ", L1 " + fmt(l.e.l1) + ", L2 " +
                     fmt(l.e.l2) + ", Linf " + fmt(l.e.linf));
    }
    const double lo = s == Scheme::Upwind ? 0.8 : 1.8, hi = s == Scheme::Upwind ? 1.2 : 2.2;
    std::vector<double> p1s, p2s, pis;
    for (int q = 0; q < 2; ++q) {
      const double p1 = order2(lv[static_cast<std::size_t>(q)].e.l1, lv[static_cast<std::size_t>(q + 1)].e.l1);
      const double p2 = order2(lv[static_cast<std::size_t>(q)].e.l2, lv[static_cast<std::size_t>(q + 1)].e.l2);
      const double pi = order2(lv[static_cast<std::size_t>(q)].e.linf, lv[static_cast<std::size_t>(q + 1)].e.linf);
      p1s.push_back(p1);
      p2s.push_back(p2);
      pis.push_back(pi);
      const std::string pair = "(1/" + fmt(cpmms[q]) + ",1/" + fmt(cpmms[q + 1]) + " mm)";
      const std::string band = " (" + fmt(lo) + " to " + fmt(hi) + ")";
      rep.expect(p1 >= lo && p1 <= hi, "v5 " + sn + " order L1 " + pair + " = " + fmt(p1) + band);
      rep.expect(p2 >= lo && p2 <= hi, "v5 " + sn + " order L2 " + pair + " = " + fmt(p2) + band);
      rep.line("INFO v5 " + sn + " order Linf " + pair + " = " + fmt(pi) + " (reported)");
    }
    j.beginObject(sn);
    std::vector<double> l1, l2, li;
    std::vector<int64_t> sw, its;
    for (const V5Level& l : lv) {
      l1.push_back(l.e.l1);
      l2.push_back(l.e.l2);
      li.push_back(l.e.linf);
      sw.push_back(l.r.sweeps);
      its.push_back(l.r.bicgIterations);
    }
    j.kvArray("L1", l1);
    j.kvArray("L2", l2);
    j.kvArray("Linf", li);
    j.kvArray("pL1", p1s);
    j.kvArray("pL2", p2s);
    j.kvArray("pLinf", pis);
    j.kvArray("sweeps", sw);
    j.kvArray("bicgIterations", its);
    // the rotated and reversed frames against the +x frame (added after the B0-B10 review)
    std::vector<double> worstPerLevel;
    for (std::size_t q = 0; q < 3; ++q) {
      bool allOk = true, ok = true;
      const NormErr ref = v5SolveFrame(cpmms[q], s, opt.threads, 0, false, ok);
      allOk = allOk && ok;
      double worst = 0.0;
      std::string l;
      for (int ax = 0; ax < 3; ++ax)
        for (const bool rev : {false, true}) {
          if (ax == 0 && !rev) continue;
          const NormErr e = v5SolveFrame(cpmms[q], s, opt.threads, ax, rev, ok);
          allOk = allOk && ok;
          worst = std::max({worst, std::fabs(e.l1 / ref.l1 - 1.0), std::fabs(e.l2 / ref.l2 - 1.0),
                            std::fabs(e.linf / ref.linf - 1.0)});
          l += std::string(l.empty() ? "" : ", ") + (rev ? "-" : "+") + "xyz"[ax] + " L1 " + fmt(e.l1);
        }
      worstPerLevel.push_back(worst);
      rep.expect(allOk && worst <= 1e-8, "v5 " + sn + " frames dx 1/" + fmt(cpmms[q]) + " mm (solves " +
                                             std::string(allOk ? "ok" : "FAILED") + "): +x L1 " + fmt(ref.l1) + "; " + l +
                                             "; max relative difference of L1, L2, Linf to +x " + fmt(worst) + " (<= 1e-8)");
    }
    j.kvArray("framesMaxRelDiff", worstPerLevel);
    j.endObject();
  }
  if (!opt.outDir.empty()) writeFile(opt.outDir + "/v5.json", j.finish());
}

// ---- V12: momentum convection operator, manufactured solution ---------------------------------------
/// Centre of face f of F[axis] in metres (grid origin at 0).
std::array<double, 3> faceCentre(const Geometry& g, const Mac& mac, int axis, int32_t f) {
  const FaceSpace& F = mac.F[static_cast<std::size_t>(axis)];
  const int32_t L = F.lo[static_cast<std::size_t>(f)], H = F.hi[static_cast<std::size_t>(f)];
  const int32_t P = L >= 0 ? L : H;
  int64_t c[3] = {0, 0, 0};
  g.ijk(g.cellOf[static_cast<std::size_t>(P)], c[0], c[1], c[2]);
  std::array<double, 3> x{};
  for (int q = 0; q < 3; ++q) x[static_cast<std::size_t>(q)] = (static_cast<double>(c[q]) + 0.5) * g.dx;
  x[static_cast<std::size_t>(axis)] += (L >= 0 ? 0.5 : -0.5) * g.dx;
  return x;
}

// Unit-spacing ports, D = rho = 1. Probe the central face next to each boundary
// through the actual MAC, assembly and matrix product. For x measured inward from
// the port, the negative second derivative of B + x^2/2 is -1. The four orthogonal
// sides cancel on this field, but contribute four to the full row diagonal.
void checkPortRows(Reporter& rep, const CheckOptions& opt) {
  rep.line("== ports momentum diffusion and advection, all six directions");
  struct Probe {
    const char* name;
    SideKind boundary;
    bool axial;
    int width, degree;
    double B, inwardMass, diagonal, oppositeWeight, upwindResidual, vanLeerResidual;
  };
  // These are analytical moments and row totals, independent of the assembly.
  // For inward mass -2 the upstream slopes are (-2,-1) at a tangent or
  // (-5/2,-3/2) on the axis. Van Leer increments are -2/3 and -15/16.
  using K = SideKind;
  const Probe probes[] = {
      {"inlet tangent", K::InflowPlane, false, 5, 2, 1.25, 0, 8, 4./3, -1, -1},
      {"inlet zero tangent", K::InflowPlane, false, 5, 2, 0, 0, 8, 4./3, -1, -1},
      {"inlet constant", K::InflowPlane, false, 5, 0, 1.25, 0, 8, 4./3, 0, 0},
      {"inlet linear", K::InflowPlane, false, 5, 1, 1.25, 0, 8, 4./3, 0, 0},
      {"inlet advection", K::InflowPlane, false, 5, 2, 1.25, 2, 10, 4./3, -.75, -.75},
      {"inlet reverse", K::InflowPlane, false, 5, 2, 1.25, -2, 10, 10./3, -3, -5./3},
      {"outlet axial", K::Fold, true, 5, 2, 1.25, 0, 14./3, 2./3, -1, -1},
      {"outlet constant", K::Fold, true, 5, 0, 1.25, 0, 14./3, 2./3, 0, 0},
      {"outlet advection", K::Fold, true, 5, 2, 1.25, -2, 20./3, 8./3, -4, -2.125},
      {"outlet reverse", K::Fold, true, 5, 2, 1.25, 2, 14./3, 2./3, -1, -1},
      {"inlet axial control", K::Known, true, 5, 2, 1.25, 0, 6, 1, -1, -1},
      {"outlet tangent control", K::Fold, false, 5, 2, 1.25, 0, 5, 1, -1, -1},
      {"wall control", K::GhostWall, false, 5, 2, 0, 0, 7, 1, -.75, -.75},
      {"inlet opposite fold", K::InflowPlane, false, 1, 2, 1.25, 0, 6, 0, .25, .25},
      {"outlet opposite known", K::Fold, true, 2, 2, 1.25, 0, 5, 0, -1.5, -1.5},
  };
  const auto near = [](double x, double target) {
    return std::abs(x - target) <= 128 * std::numeric_limits<double>::epsilon() * std::max(1., std::abs(target));
  };
  Pool pool(resolveWidth(opt.threads, 125));
  Props props;
  props.rho = props.mu = 1;
  for (const Scheme scheme : {Scheme::Upwind, Scheme::VanLeer}) {
    for (const Probe& test : probes) {
      const double expected = scheme == Scheme::Upwind ? test.upwindResidual : test.vanLeerResidual;
      std::string failure;
      for (int d = 0; d < 6; ++d) {
        const int normal = d / 2;
        const bool high = (d & 1) != 0;
        int size[3] = {5, 5, 5};
        size[normal] = test.width;
        std::vector<int> in, out;
        if (test.boundary != K::GhostWall) {
          in.push_back(test.boundary == K::Fold ? opposite(d) : d);
          out.push_back(opposite(in.front()));
        }
        const Geometry g = makeBoxGeometry(size[0], size[1], size[2], 1., in, out);
        const Mac mac = buildMac(g);
        for (int a = 0; a < 3; ++a) {
          if ((a == normal) != test.axial) continue;
          const FaceSpace& F = mac.F[a];
          const MomentumTopology topo = buildMomentumTopology(g, mac, a);
          int ijk[3] = {2, 2, 2};
          ijk[normal] = high ? test.width - 1 - int(test.axial) : 0;
          const int p = ijk[0] + size[0] * (ijk[1] + size[1] * ijk[2]);
          const auto r = F.unknownOf.at(mac.cellFace.at(6 * p + 2 * a + 1));
          const int opp = 6 * r + opposite(d);
          Flow adv, field;
          for (int k = 0; k < 3; ++k)
            adv.m[k].assign(mac.F[k].size(), k == normal ? (high ? -test.inwardMass : test.inwardMass) : 0.);
          for (int32_t f = 0; f < F.size(); ++f) {
            const double pos = faceCentre(g, mac, a, f)[normal];
            const double x = high ? test.width - pos : pos;
            field.m[a].push_back(test.B + (test.degree == 2 ? .5 * x * x : test.degree == 1 ? x : 0.));
          }
          MomentumExtras ex;
          ex.field = &field;
          if (test.boundary == K::InflowPlane && test.B != 0.)
            ex.inflowTangent = [&](int, int32_t, int) { return test.B; };
          Op7 A;
          std::vector<double> rhs;
          assembleMomentum(pool, g, mac, topo, props, adv, std::numeric_limits<double>::infinity(), scheme, A, rhs, &ex);
          const auto u = rowVelocities(mac, props, g.dx, a, field);
          std::vector<double> Au(u.size());
          applyOp7(pool, A, u.data(), Au.data());
          const double value = Au.at(r) - rhs.at(r);
          const K other = test.width == 1 ? K::Fold : test.width == 2 ? K::Known : K::Unknown;
          bool ok = topo.side[6 * r + d].kind == test.boundary && topo.side[opp].kind == other &&
                    near(A.diag[r], test.diagonal) && near(A.off[opp], test.oppositeWeight) && near(value, expected);
          for (int side = 0; side < 6; ++side)
            if (side / 2 != normal && A.off[6 * r + side] != 1.) ok = false;
          if (!ok && failure.empty())
            failure = " direction " + fmt(d) + " axis " + fmt(a) + " diag " + fmt(A.diag[r]) +
                      " opposite weight " + fmt(A.off[opp]) + " Au-b " + fmt(value) + " expected " + fmt(expected);
        }
      }
      rep.expect(failure.empty(), "ports " + std::string(schemeName(scheme)) + " " + test.name + failure);
    }
  }
}

struct V12Level {
  int cpmm;
  std::array<NormErr, 2> e;  // u (x-faces), v (y-faces)
  int sweeps{0};
  bool sweepCap{false};
  int64_t bicgIterations{0};
  int bicgFailures{0};
};

/// The 4 x 4 x 16 mm box with inflow port faces on -x and -y, outflow on +x and +y, walls on +-z;
/// frozen uniform flux (U, V, 0), V = U / 2, U for a cell Reynolds number of 10 at dx = 0.5 mm.
/// u = F(xi) F(eta) sin(pi zeta) on x-faces, v = u / 2 on y-faces, w = 0.
/// Gate both fields. The original cosines exercise nonzero port curvature, while
/// the extra quintic profile has zero slope and curvature at both ports.
V12Level v12Solve(int cpmm, Scheme scheme, int threads, bool cosine) {
  const Props props;
  const double dx = 1e-3 / static_cast<double>(cpmm);
  const Geometry g = makeBoxGeometry(16 * cpmm, 4 * cpmm, 4 * cpmm, dx, {0, 2}, {1, 3});
  const Mac mac = buildMac(g);
  const std::array<MomentumTopology, 3> topo = buildMomentumTopologies(g, mac);
  const double L = 16e-3, W = 4e-3, H = 4e-3;
  const double pi = 3.14159265358979323846;
  const double kx = pi / L, ky = pi / W, kz = pi / H, k2 = kx * kx + ky * ky + kz * kz;
  const double U = 10.0 * props.mu / (props.rho * 0.5e-3);
  const double V = 0.5 * U;
  const double amp[2] = {1.0, 0.5};
  const auto F = [](double s) { return 1.0 - 0.5 * s * s * s * (10.0 + s * (6.0 * s - 15.0)); };
  const auto dF = [](double s) { return -15.0 * s * s * (s - 1.0) * (s - 1.0); };
  const auto ddF = [](double s) { return -30.0 * s * (s - 1.0) * (2.0 * s - 1.0); };
  const auto exact = [&](int comp, const std::array<double, 3>& x) {
    if (!cosine) return amp[comp] * F(x[0] / L) * F(x[1] / W) * std::sin(kz * x[2]);
    return amp[comp] * std::cos(kx * x[0]) * std::cos(ky * x[1]) * std::sin(kz * x[2]);
  };
  const auto source = [&](int comp, const std::array<double, 3>& x) {
    if (!cosine) {
      const double s = x[0] / L, t = x[1] / W;
      const double adv = U * dF(s) * F(t) / L + V * F(s) * dF(t) / W;
      const double lap = ddF(s) * F(t) / (L * L) + F(s) * ddF(t) / (W * W) - kz * kz * F(s) * F(t);
      return amp[comp] * std::sin(kz * x[2]) * (props.rho * adv - props.mu * lap);
    }
    const double cx = std::cos(kx * x[0]), sx = std::sin(kx * x[0]), cy = std::cos(ky * x[1]),
                 sy = std::sin(ky * x[1]), sz = std::sin(kz * x[2]);
    const double u = amp[comp] * cx * cy * sz;
    const double ux = -amp[comp] * kx * sx * cy * sz, uy = -amp[comp] * ky * cx * sy * sz;
    return props.rho * (U * ux + V * uy) + props.mu * k2 * u;
  };
  const double rdx2 = props.rho * dx * dx;
  Flow adv, fld;
  std::array<std::vector<double>, 3> src;
  for (int a = 0; a < 3; ++a) {
    const FaceSpace& F = mac.F[static_cast<std::size_t>(a)];
    const double mAdv = a == 0 ? props.rho * U * dx * dx : (a == 1 ? props.rho * V * dx * dx : 0.0);
    adv.m[static_cast<std::size_t>(a)].assign(static_cast<std::size_t>(F.size()), mAdv);
    fld.m[static_cast<std::size_t>(a)].assign(static_cast<std::size_t>(F.size()), 0.0);
    src[static_cast<std::size_t>(a)].assign(static_cast<std::size_t>(F.size()), 0.0);
    if (a == 2) continue;
    for (int64_t f = 0; f < F.size(); ++f) {
      const std::array<double, 3> x = faceCentre(g, mac, a, static_cast<int32_t>(f));
      if (F.kind[static_cast<std::size_t>(f)] != FaceKind::Interior)
        fld.m[static_cast<std::size_t>(a)][static_cast<std::size_t>(f)] = rdx2 * exact(a, x);
      else
        src[static_cast<std::size_t>(a)][static_cast<std::size_t>(f)] = source(a, x) * dx * dx * dx;
    }
  }
  MomentumExtras ex;
  ex.field = &fld;
  ex.source = &src;
  ex.inflowTangent = [&](int axis, int32_t f, int dir) {
    std::array<double, 3> x = faceCentre(g, mac, axis, f);
    x[static_cast<std::size_t>(dir / 2)] = 0.0;  // the inflow planes are -x and -y, at 0
    return axis < 2 ? exact(axis, x) : 0.0;
  };
  Pool pool(resolveWidth(threads, mac.F[0].unknowns()));
  V12Level lv;
  lv.cpmm = cpmm;
  const bool vl = scheme == Scheme::VanLeer;
  while (true) {
    double change = 0.0;
    for (int a = 0; a < 2; ++a) {
      Op7 A;
      std::vector<double> rhs;
      assembleMomentum(pool, g, mac, topo[static_cast<std::size_t>(a)], props, adv,
                       std::numeric_limits<double>::infinity(), scheme, A, rhs, &ex);
      std::vector<double> x = rowVelocities(mac, props, dx, a, fld);
      const std::vector<double> x0 = x;
      const KrylovResult k = bicgstab(pool, A, rhs.data(), x.data(), 1e-12, 20000);
      lv.bicgIterations += k.iterations;
      if (k.status != KrylovStatus::Converged) ++lv.bicgFailures;
      const FaceSpace& F = mac.F[static_cast<std::size_t>(a)];
      for (int64_t r = 0; r < A.n; ++r) {
        change = std::max(change, std::fabs(x[static_cast<std::size_t>(r)] - x0[static_cast<std::size_t>(r)]));
        fld.m[static_cast<std::size_t>(a)][static_cast<std::size_t>(F.faceOf[static_cast<std::size_t>(r)])] =
            x[static_cast<std::size_t>(r)] * rdx2;
      }
    }
    ++lv.sweeps;
    if (!vl || change <= 1e-10) break;
    if (lv.sweeps >= 200) {
      lv.sweepCap = true;
      break;
    }
  }
  for (int a = 0; a < 2; ++a) {
    const FaceSpace& F = mac.F[static_cast<std::size_t>(a)];
    double s1 = 0.0, s2 = 0.0, smax = 0.0;
    for (int64_t r = 0; r < F.unknowns(); ++r) {
      const int32_t f = F.faceOf[static_cast<std::size_t>(r)];
      const double u = fld.m[static_cast<std::size_t>(a)][static_cast<std::size_t>(f)] / rdx2;
      const double e = std::fabs(u - exact(a, faceCentre(g, mac, a, f)));
      s1 += e;
      s2 += e * e;
      smax = std::max(smax, e);
    }
    const double n = static_cast<double>(F.unknowns());
    lv.e[static_cast<std::size_t>(a)] = {s1 / n, std::sqrt(s2 / n), smax};
  }
  return lv;
}

void checkV12Profile(Reporter& rep, const CheckOptions& opt, bool cosine) {
  const int cpmms[3] = {2, 4, 8};
  JsonWriter j;
  j.kv("schema", "e19-alpha-check-v12-1");
  j.kv("profile", cosine ? "cosine" : "quintic");
  j.kvArray("cellsPerMm", std::vector<int>{2, 4, 8});
  for (const Scheme s : {Scheme::Upwind, Scheme::VanLeer}) {
    const std::string sn = schemeName(s);
    std::vector<V12Level> lv;
    for (const int c : cpmms) {
      lv.push_back(v12Solve(c, s, opt.threads, cosine));
      const V12Level& l = lv.back();
      rep.expect(!l.sweepCap && l.bicgFailures == 0,
                 "v12 " + sn + " dx 1/" + fmt(c) + " mm: sweeps " + fmt(l.sweeps) + ", BiCGStab iterations " +
                     fmt(l.bicgIterations) + ", failures " + fmt(l.bicgFailures) + "; u L1 " + fmt(l.e[0].l1) + " L2 " +
                     fmt(l.e[0].l2) + " Linf " + fmt(l.e[0].linf) + "; v L1 " + fmt(l.e[1].l1) + " L2 " +
                     fmt(l.e[1].l2) + " Linf " + fmt(l.e[1].linf));
    }
    const double lo = s == Scheme::Upwind ? 0.8 : 1.8, hi = s == Scheme::Upwind ? 1.2 : 2.2;
    j.beginObject(sn);
    for (int comp = 0; comp < 2; ++comp) {
      const std::string cn = comp == 0 ? "u" : "v";
      std::vector<double> l1, l2, li, p1s, p2s, pis;
      for (const V12Level& l : lv) {
        l1.push_back(l.e[static_cast<std::size_t>(comp)].l1);
        l2.push_back(l.e[static_cast<std::size_t>(comp)].l2);
        li.push_back(l.e[static_cast<std::size_t>(comp)].linf);
      }
      for (std::size_t q = 0; q < 2; ++q) {
        const double p1 = order2(l1[q], l1[q + 1]), p2 = order2(l2[q], l2[q + 1]), pi = order2(li[q], li[q + 1]);
        p1s.push_back(p1);
        p2s.push_back(p2);
        pis.push_back(pi);
        const std::string pair = "(1/" + fmt(cpmms[q]) + ",1/" + fmt(cpmms[q + 1]) + " mm)";
        const std::string band = " (" + fmt(lo) + " to " + fmt(hi) + ")";
        rep.expect(p1 >= lo && p1 <= hi, "v12 " + sn + " " + cn + " order L1 " + pair + " = " + fmt(p1) + band);
        rep.expect(p2 >= lo && p2 <= hi, "v12 " + sn + " " + cn + " order L2 " + pair + " = " + fmt(p2) + band);
        rep.line("INFO v12 " + sn + " " + cn + " order Linf " + pair + " = " + fmt(pi) + " (reported)");
      }
      j.beginObject(cn);
      j.kvArray("L1", l1);
      j.kvArray("L2", l2);
      j.kvArray("Linf", li);
      j.kvArray("pL1", p1s);
      j.kvArray("pL2", p2s);
      j.kvArray("pLinf", pis);
      j.endObject();
    }
    std::vector<int64_t> sw, its;
    for (const V12Level& l : lv) {
      sw.push_back(l.sweeps);
      its.push_back(l.bicgIterations);
    }
    j.kvArray("sweeps", sw);
    j.kvArray("bicgIterations", its);
    j.endObject();
  }
  if (!opt.outDir.empty()) writeFile(opt.outDir + (cosine ? "/v12-cosine.json" : "/v12.json"), j.finish());
}

void checkV12(Reporter& rep, const CheckOptions& opt) {
  rep.line("== v12 momentum convection operator, quintic profile (4 x 4 x 16 mm box, dx 0.5, 0.25, 0.125 mm)");
  checkV12Profile(rep, opt, false);
  rep.line("== v12 momentum convection operator, original cosine profile (same grids and order bands)");
  checkV12Profile(rep, opt, true);
}

// ---- V9: field file round trip ------------------------------------------------------------------------
bool sameBitsVec(const std::vector<double>& a, const std::vector<double>& b) {
  return a.size() == b.size() && (a.empty() || std::memcmp(a.data(), b.data(), sizeof(double) * a.size()) == 0);
}

std::string readBytes(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

void checkV9(Reporter& rep, const CheckOptions& opt) {
  rep.line("== v9 field file round trip (bore cpm 2, synthetic field)");
  const Geometry g = buildCase({CaseKind::Bore, 2});
  const Mac mac = buildMac(g);
  // a synthetic field from a fixed formula of the indices, with a negative zero and a subnormal
  Flow f;
  for (int a = 0; a < 3; ++a) {
    std::vector<double>& m = f.m[static_cast<std::size_t>(a)];
    m.resize(static_cast<std::size_t>(mac.F[static_cast<std::size_t>(a)].size()));
    for (std::size_t i = 0; i < m.size(); ++i)
      m[i] = (static_cast<double>((static_cast<int64_t>(i) * 31 + 7 * a) % 97) / 97.0 - 0.5) * 1e-5;
  }
  f.p.resize(static_cast<std::size_t>(g.fluidCells()));
  for (std::size_t P = 0; P < f.p.size(); ++P) f.p[P] = static_cast<double>(static_cast<int64_t>(P) % 89) * 0.25 - 3.0;
  f.m[0][0] = -0.0;
  f.p[1] = 4.9406564584124654e-324;
  const double mdot = 6.832e-5;
  // the files go to --out when given, else to a fresh directory under the system temporary folder
  namespace fs = std::filesystem;
  fs::path dir;
  bool removeDir = false;
  if (!opt.outDir.empty()) {
    dir = fs::path(opt.outDir);
  } else {
    std::error_code ec;
    const fs::path tmp = fs::temp_directory_path(ec);
    for (int i = 0; i < 1000 && dir.empty(); ++i) {
      const fs::path cand = tmp / ("e19a-v9-" + std::to_string(i));
      if (fs::create_directory(cand, ec) && !ec) dir = cand;
    }
    if (dir.empty()) throw std::runtime_error("v9: cannot create a temporary directory");
    removeDir = true;
  }
  const std::string fa = (dir / "v9-a-field.bin").string(), fb = (dir / "v9-b-field.bin").string();
  saveField(fa, g, mac, mdot, f, fieldStatusCode("cap"), 1234);
  double mdotBack = 0.0;
  FieldHeader h;
  const Flow back = loadField(fa, g, mac, mdotBack, &h);
  saveField(fb, g, mac, mdotBack, back, h.status, h.steps);
  const std::string ba = readBytes(fa), bb = readBytes(fb);
  rep.expect(!ba.empty() && ba == bb, "v9 save, load, save: the two files are byte-identical (" + fmt(static_cast<int64_t>(ba.size())) + " bytes)");
  const bool arrays = sameBitsVec(back.m[0], f.m[0]) && sameBitsVec(back.m[1], f.m[1]) && sameBitsVec(back.m[2], f.m[2]) &&
                      sameBitsVec(back.p, f.p) && sameBits(mdotBack, mdot);
  rep.expect(arrays, "v9 the loaded arrays equal the originals bit for bit (including -0 and a subnormal)");
  rep.expect(h.version == 2 && h.caseId == 2 && h.cpm == 2 && h.status == 3 && h.steps == 1234 && h.fluidCells == g.fluidCells(),
             "v9 header fields: version " + fmt(h.version) + ", case " + fmt(h.caseId) + ", cpm " + fmt(h.cpm) + ", status " +
                 fmt(h.status) + ", steps " + fmt(h.steps) + ", fluidCells " + fmt(h.fluidCells));
  // the size is exactly the header (8 + 5 * 4 + 4 * 8 + 8 bytes) plus the arrays: no padding
  const int64_t want = 8 + 5 * 4 + 4 * 8 + 8 + 8 * (mac.F[0].size() + mac.F[1].size() + mac.F[2].size() + g.fluidCells());
  rep.expect(static_cast<int64_t>(ba.size()) == want, "v9 file size " + fmt(static_cast<int64_t>(ba.size())) +
                                                          " = 68 header bytes + 8 per value (no padding)");
  // a field of another case is refused
  {
    const Geometry g3 = buildCase({CaseKind::Bore, 3});
    const Mac mac3 = buildMac(g3);
    std::string why;
    try {
      double md = 0.0;
      (void)loadField(fa, g3, mac3, md);
    } catch (const std::exception& e) {
      why = e.what();
    }
    rep.expect(!why.empty(), "v9 loading into bore cpm 3 is refused (" + why + ")");
  }
  // a truncated file is refused
  {
    const std::string ft = (dir / "v9-c-truncated.bin").string();
    writeFile(ft, ba.substr(0, ba.size() - 3));
    std::string why;
    try {
      double md = 0.0;
      (void)loadField(ft, g, mac, md);
    } catch (const std::exception& e) {
      why = e.what();
    }
    rep.expect(!why.empty(), "v9 a truncated file is refused (" + why + ")");
  }
  if (removeDir) {
    std::error_code ec;
    fs::remove_all(dir, ec);
  }
}

// ---- M-matrix counts (V8) ---------------------------------------------------------------------------
std::string violationsLine(const MatrixViolations& v) {
  return "rows " + fmt(v.rows) + ", interior violations " + fmt(v.interior) + ", outflowBackflow " +
         fmt(v.outflowBackflow) + ", min (a_P - sum a_nb) / a_P " + fmt(v.minRelMargin);
}

// ---- V6: the steadiness detector on synthetic sequences -----------------------------------------------
struct V6Out {
  MonitorDecision dec{MonitorDecision::Continue};
  int stop{-1};
  int firstStall{-1};
  std::string status;
  std::array<int, 3> signChanges{};
};

V6Out runSynthetic(const std::function<double(int)>& r, const std::function<std::array<double, 3>(int)>& probe,
                   int maxSteps) {
  MonitorControls mc;
  mc.maxSteps = maxSteps;
  mc.probeGuard = 1e-8;  // 10^-8 U_b with U_b = 1 for the synthetic probes
  SteadinessMonitor mon(mc);
  V6Out o;
  for (int n = 0;; ++n) {
    o.dec = mon.push(n, r(n), 0.0, probe(n));
    if (o.dec != MonitorDecision::Continue) {
      o.stop = n;
      break;
    }
  }
  o.firstStall = mon.firstStallStep();
  o.status = mon.classify(o.dec);
  o.signChanges = mon.lastWindowSignChanges();
  return o;
}

const char* decisionName(MonitorDecision d) {
  switch (d) {
    case MonitorDecision::Continue: return "continue";
    case MonitorDecision::Converged: return "converged";
    case MonitorDecision::Plateau: return "plateau";
    case MonitorDecision::Cap: return "cap";
  }
  return "continue";
}

std::string v6Line(const V6Out& o) {
  return "stop " + std::string(decisionName(o.dec)) + " at step " + fmt(o.stop) + ", status " + o.status +
         ", firstStallStep " + fmt(o.firstStall) + ", last-window sign changes " + fmt(o.signChanges[0]) + "/" +
         fmt(o.signChanges[1]) + "/" + fmt(o.signChanges[2]);
}

/// First step n with base^n <= tol (base^0 = 1), by repeated evaluation of std::pow as the
/// sequence itself is evaluated.
int firstBelow(double base, double tol) {
  int n = 0;
  while (std::pow(base, n) > tol) ++n;
  return n;
}

/// The plateau stop the rule of 2.10 implies for a residual sequence: windows of 50 steps from
/// step 1, m_k the window minimum, the first k >= 2 with m_k >= m_{k-1} >= m_{k-2}; returns the
/// step at the end of that window (a serial recomputation, independent of SteadinessMonitor).
int plateauStopOf(const std::function<double(int)>& r, int maxSteps) {
  std::vector<double> m;
  for (int k = 0; (k + 1) * 50 <= maxSteps; ++k) {
    double mn = r(k * 50 + 1);
    for (int n = k * 50 + 2; n <= (k + 1) * 50; ++n) mn = std::min(mn, r(n));
    m.push_back(mn);
    const std::size_t q = m.size() - 1;
    if (q >= 2 && m[q] >= m[q - 1] && m[q - 1] >= m[q - 2]) return (k + 1) * 50;
  }
  return -1;
}

void checkV6(Reporter& rep, const CheckOptions&) {
  rep.line("== v6 steadiness detector (synthetic sequences, window 50, factor 0.5, cap 3000)");
  const auto mono = [](const std::function<double(int)>& r) {
    return [r](int n) { const double v = r(n); return std::array<double, 3>{{v, 0.5 * v, 0.25 * v}}; };
  };
  // (a) 0.97^n: converges, flag never raised
  {
    const std::function<double(int)> r = [](int n) { return std::pow(0.97, n); };
    const V6Out o = runSynthetic(r, mono(r), 3000);
    const int want = firstBelow(0.97, 1e-8);
    rep.expect(o.dec == MonitorDecision::Converged && o.stop == want && o.firstStall == -1 && o.status == "converged",
               "v6(a) 0.97^n: " + v6Line(o) + " (want converged at " + fmt(want) + ", flag never)");
  }
  // (b) 0.995^n: flag at step 150, the run continues and converges. Named deviation: the cap is
  //     4000 here, because 0.995^n first reaches 1e-8 after step 3000 (see the report).
  {
    const std::function<double(int)> r = [](int n) { return std::pow(0.995, n); };
    const V6Out o = runSynthetic(r, mono(r), 4000);
    const int want = firstBelow(0.995, 1e-8);
    rep.expect(o.dec == MonitorDecision::Converged && o.stop == want && o.firstStall == 150 && o.status == "converged",
               "v6(b) 0.995^n (cap 4000): " + v6Line(o) + " (want converged at " + fmt(want) +
                   " with firstStallStep 150: converged-slow)");
  }
  // (c), (d): a decreasing approach, then 1 + 0.1 sin(0.3 n) after step 120
  const std::function<double(int)> plateau = [](int n) {
    return n <= 120 ? 1.1 * std::pow(0.97, n - 120) : 1.0 + 0.1 * std::sin(0.3 * n);
  };
  const int wantStop = plateauStopOf(plateau, 3000);
  {
    const std::function<std::array<double, 3>(int)> pr = [](int n) {
      const double v = n <= 120 ? 1e-3 * n : 0.1 * std::sin(0.3 * n);
      return std::array<double, 3>{{v, 0.5 * v, 0.25 * v}};
    };
    const V6Out o = runSynthetic(plateau, pr, 3000);
    rep.expect(o.dec == MonitorDecision::Plateau && o.stop == wantStop && o.status == "oscillating",
               "v6(c) plateau 1 + 0.1 sin(0.3 n) after step 120, probes on the same sine: " + v6Line(o) +
                   " (want a plateau stop at " + fmt(wantStop) + ", status oscillating)");
    rep.line("INFO v6(c) the plateau stop comes " + fmt(o.stop - 120) +
             " steps after the plateau starts at step 121, not two windows: the window minima of the sampled sine "
             "still decrease slightly for several windows (see the report)");
  }
  {
    const std::function<std::array<double, 3>(int)> pr = [](int n) {
      const double v = 1e-3 * n;
      return std::array<double, 3>{{v, -v, 0.5 * v}};
    };
    const V6Out o = runSynthetic(plateau, pr, 3000);
    rep.expect(o.dec == MonitorDecision::Plateau && o.stop == wantStop && o.status == "stalled",
               "v6(d) the same plateau, monotone drifting probes: " + v6Line(o) + " (want stalled, never oscillating)");
  }
  // (e) still decreasing at 0.999 per step at the cap
  {
    const std::function<double(int)> r = [](int n) { return std::pow(0.999, n); };
    const V6Out o = runSynthetic(r, mono(r), 3000);
    rep.expect(o.dec == MonitorDecision::Cap && o.stop == 3000 && o.status == "cap" && o.firstStall == 150,
               "v6(e) 0.999^n: " + v6Line(o) + " (want cap at 3000)");
  }
}

// ---- V7: developed duct flow (G1, both stages) and V8 on its runs ------------------------------------------
/// f Re of the rectangular duct -a <= y <= a, -b <= z <= b, a <= b (series to i = 399).
double fReSeries(double a, double b) {
  const double pi = 3.14159265358979323846;
  double s = 0.0;
  for (int i = 1; i <= 399; i += 2) s += std::tanh(i * pi * b / (2.0 * a)) / std::pow(static_cast<double>(i), 5);
  const double bracket = 1.0 - 192.0 * a / (std::pow(pi, 5) * b) * s;
  // Q = (4 b a^3 / (3 mu)) G bracket, U = Q / (4 a b), f Re = 2 D_h^2 G / (mu U), D_h = 4 a b / (a + b)
  const double Dh = 4.0 * a * b / (a + b);
  const double UoverG = a * a / 3.0 * bracket;  // U mu / G
  return 2.0 * Dh * Dh / UoverG;
}

/// Jacobi-preconditioned CG on a small SPD system in the Op7 form (the 2-D Poiseuille problem).
int64_t pcgSmall(Pool& pool, const Op7& A, const std::vector<double>& b, std::vector<double>& x, double relTol) {
  const int64_t n = A.n;
  const std::size_t un = static_cast<std::size_t>(n);
  x.assign(un, 0.0);
  std::vector<double> r = b, z(un), p(un), Ap(un);
  const double bn = norm2Fixed(pool, b.data(), n);
  if (bn == 0.0) return 0;
  for (std::size_t i = 0; i < un; ++i) z[i] = r[i] / A.diag[i];
  p = z;
  double rz = dotFixed(pool, r.data(), z.data(), n);
  int64_t it = 0;
  while (it < 100000) {
    ++it;
    applyOp7(pool, A, p.data(), Ap.data());
    const double alpha = rz / dotFixed(pool, p.data(), Ap.data(), n);
    for (std::size_t i = 0; i < un; ++i) {
      x[i] += alpha * p[i];
      r[i] -= alpha * Ap[i];
    }
    if (norm2Fixed(pool, r.data(), n) / bn <= relTol) break;
    for (std::size_t i = 0; i < un; ++i) z[i] = r[i] / A.diag[i];
    const double rzNew = dotFixed(pool, r.data(), z.data(), n);
    const double beta = rzNew / rz;
    rz = rzNew;
    for (std::size_t i = 0; i < un; ++i) p[i] = z[i] + beta * p[i];
  }
  return it;
}

struct V7Level {
  int cpm{0};
  FlowRun run;
  int64_t sectionCells{0}, pcg2d{0};
  double U{0}, G3D{0}, G2D{0}, ratio{0}, profileDev{0}, fRe3D{0}, fRe2D{0}, Dh{0};
  double fReSeriesValue{0};
};

V7Level v7Solve(int cpm, const CheckOptions& opt, const std::string& historyPath) {
  const Props props;
  const double mdot = 6.832e-5;
  const Geometry g = buildCase({CaseKind::Bore, cpm});
  const Mac mac = buildMac(g);
  PoissonWrapper pw(g, opt.threads);
  Pool pool(resolveWidth(opt.threads, g.fluidCells()));
  FlowControls fc;
  fc.scheme = Scheme::VanLeer;
  fc.viscRule = true;
  fc.dtauC = 0.03;
  TsvWriter hist;
  if (!historyPath.empty()) hist.open(historyPath, historyHeader());
  V7Level lv;
  lv.cpm = cpm;
  lv.run = runProjection(pool, g, mac, props, mdot, fc, pw, historyPath.empty() ? nullptr : &hist);
  hist.close();
  const Flow& fl = lv.run.flow;
  const double dx = g.dx;
  // section means at the layers centred nearest x = 40 and 60 mm (ties to the lower layer)
  const int64_t i40 = 40 * cpm - 1, i60 = 60 * cpm - 1, i50 = 50 * cpm - 1;
  const auto layerMean = [&](int64_t layer) {
    std::vector<double> v;
    for (int64_t P = 0; P < g.fluidCells(); ++P) {
      int64_t i = 0, j = 0, k = 0;
      g.ijk(g.cellOf[static_cast<std::size_t>(P)], i, j, k);
      if (i == layer) v.push_back(fl.p[static_cast<std::size_t>(P)]);
    }
    return sumFixed(pool, v.data(), static_cast<int64_t>(v.size())) / static_cast<double>(v.size());
  };
  lv.G3D = (layerMean(i40) - layerMean(i60)) / (static_cast<double>(i60 - i40) * dx);
  // the cross-section at the layer i50 and the 2-D discrete Poiseuille problem on it
  std::vector<int64_t> secJ, secK;
  int64_t jmin = INT64_MAX, jmax = INT64_MIN, kmin = INT64_MAX, kmax = INT64_MIN;
  for (int64_t P = 0; P < g.fluidCells(); ++P) {
    int64_t i = 0, j = 0, k = 0;
    g.ijk(g.cellOf[static_cast<std::size_t>(P)], i, j, k);
    if (i != i50) continue;
    secJ.push_back(j);
    secK.push_back(k);
    jmin = std::min(jmin, j);
    jmax = std::max(jmax, j);
    kmin = std::min(kmin, k);
    kmax = std::max(kmax, k);
  }
  const int64_t ns = static_cast<int64_t>(secJ.size());
  lv.sectionCells = ns;
  const int64_t wj = jmax - jmin + 1, wk = kmax - kmin + 1;
  std::vector<int32_t> idx(static_cast<std::size_t>(wj * wk), -1);
  for (int64_t s = 0; s < ns; ++s)
    idx[static_cast<std::size_t>((secK[static_cast<std::size_t>(s)] - kmin) * wj + (secJ[static_cast<std::size_t>(s)] - jmin))] =
        static_cast<int32_t>(s);
  Op7 A;
  A.n = ns;
  A.diag.assign(static_cast<std::size_t>(ns), 0.0);
  A.off.assign(static_cast<std::size_t>(6 * ns), 0.0);
  A.nb.assign(static_cast<std::size_t>(6 * ns), -1);
  for (int64_t s = 0; s < ns; ++s) {
    const int64_t j = secJ[static_cast<std::size_t>(s)] - jmin, k = secK[static_cast<std::size_t>(s)] - kmin;
    const int64_t nbJ[4] = {j - 1, j + 1, j, j}, nbK[4] = {k, k, k - 1, k + 1};
    double d = 0.0;
    for (int q = 0; q < 4; ++q) {
      const bool inside = nbJ[q] >= 0 && nbJ[q] < wj && nbK[q] >= 0 && nbK[q] < wk;
      const int32_t t = inside ? idx[static_cast<std::size_t>(nbK[q] * wj + nbJ[q])] : -1;
      if (t >= 0) {
        d += 1.0;
        A.off[static_cast<std::size_t>(6 * s + q)] = 1.0;
        A.nb[static_cast<std::size_t>(6 * s + q)] = t;
      } else {
        d += 2.0;  // the half-cell ghost u_g = -u_P
      }
    }
    A.diag[static_cast<std::size_t>(s)] = d;
  }
  // -mu lap_h u = G with G = 1: (A u)_s = G dx^2 / mu
  std::vector<double> b(static_cast<std::size_t>(ns), dx * dx / props.mu), u1;
  lv.pcg2d = pcgSmall(pool, A, b, u1, 1e-14);
  const double u1mean = sumFixed(pool, u1.data(), ns) / static_cast<double>(ns);
  lv.U = mdot / (props.rho * static_cast<double>(ns) * dx * dx);
  lv.G2D = lv.U / u1mean;
  lv.ratio = lv.G3D / lv.G2D;
  // the section profile at x = 50 mm (the x-faces of the plane 50 cpm) against the scaled 2-D profile
  const FaceSpace& F = mac.F[0];
  double dev = 0.0;
  int64_t seen = 0;
  for (int64_t f = 0; f < F.size(); ++f) {
    if (F.kind[static_cast<std::size_t>(f)] != FaceKind::Interior) continue;
    int64_t i = 0, j = 0, k = 0;
    g.ijk(g.cellOf[static_cast<std::size_t>(F.lo[static_cast<std::size_t>(f)])], i, j, k);
    if (i != i50) continue;
    const int32_t s = idx[static_cast<std::size_t>((k - kmin) * wj + (j - jmin))];
    const double u3 = fl.m[0][static_cast<std::size_t>(f)] / (props.rho * dx * dx);
    dev = std::max(dev, std::fabs(u3 - u1[static_cast<std::size_t>(s)] * lv.G2D));
    ++seen;
  }
  lv.profileDev = seen == ns ? dev / lv.U : std::numeric_limits<double>::infinity();
  const double a = 0.5 * static_cast<double>(std::min(wj, wk)) * dx, bb = 0.5 * static_cast<double>(std::max(wj, wk)) * dx;
  lv.Dh = 4.0 * a * bb / (a + bb);
  lv.fRe3D = 2.0 * lv.Dh * lv.Dh * lv.G3D / (props.mu * lv.U);
  lv.fRe2D = 2.0 * lv.Dh * lv.Dh * lv.G2D / (props.mu * lv.U);
  lv.fReSeriesValue = fReSeries(a, bb);
  return lv;
}

void checkV7(Reporter& rep, const CheckOptions& opt) {
  rep.line("== v7 developed duct flow, bore cpm 2, 3, 4, mdot 6.832e-5 kg/s (Re 20), van Leer, visc rule c 0.03");
  // the series self-check
  const double sq = fReSeries(1.0, 1.0), half = fReSeries(1.0, 2.0);
  rep.expect(std::fabs(sq / 56.908 - 1.0) <= 1e-4 && std::fabs(half / 62.192 - 1.0) <= 1e-4,
             "v7 series f Re: square " + fmt(sq) + " (56.908), aspect 0.5 " + fmt(half) + " (62.192), to 1e-4");
  std::vector<V7Level> lv;
  JsonWriter j;
  j.kv("schema", "e19-alpha-check-v7-1");
  for (const int cpm : {2, 3, 4}) {
    const std::string hp = opt.outDir.empty() ? "" : opt.outDir + "/v7-cpm" + std::to_string(cpm) + "-history.tsv";
    lv.push_back(v7Solve(cpm, opt, hp));
    const V7Level& l = lv.back();
    const FlowRun& r = l.run;
    const std::string tag = "v7 cpm " + fmt(cpm);
    rep.expect(r.status == "converged",
               tag + " projection: status " + r.status + ", steps " + fmt(r.steps) + ", dtau " + fmt(r.dtau) +
                   " s, rMom0 " + fmt(r.rMom0) + ", rMomFinal " + fmt(r.rMomFinal) + ", rContFinal " + fmt(r.rContFinal) +
                   ", firstStallStep " + fmt(r.firstStallStep));
    rep.line("INFO " + tag + " iterations: Poisson cold step 0 " + fmt(r.coldStep0) + ", warm mean " + fmt(r.warmMean) +
             ", warm max " + fmt(r.warmMax) + ", total " + fmt(r.poissonTotal) + "; BiCGStab u/v/w total " +
             fmt(r.bicg[0].total) + "/" + fmt(r.bicg[1].total) + "/" + fmt(r.bicg[2].total) + ", max " +
             fmt(r.bicg[0].max) + "/" + fmt(r.bicg[1].max) + "/" + fmt(r.bicg[2].max) + "; momFloorMargin " +
             fmt(r.momFloorMargin));
    rep.expect(std::fabs(l.ratio - 1.0) <= 1e-3,
               tag + " stage 1: G3D " + fmt(l.G3D) + " Pa/m, G2D " + fmt(l.G2D) + " Pa/m (2-D PCG " + fmt(l.pcg2d) +
                   " iterations, " + fmt(l.sectionCells) + " section cells), |G3D/G2D - 1| = " + fmt(std::fabs(l.ratio - 1.0)) +
                   " (<= 1e-3)");
    rep.expect(l.profileDev <= 1e-3, tag + " stage 1: profile at x = 50 mm, max |u3D - u2D| / U = " + fmt(l.profileDev) +
                                         " (<= 1e-3), U " + fmt(l.U) + " m/s");
    rep.line("INFO " + tag + " f Re 3-D " + fmt(l.fRe3D) + " (" + fmt(100.0 * (l.fRe3D / 56.908 - 1.0)) +
             " %), 2-D discrete " + fmt(l.fRe2D) + " (" + fmt(100.0 * (l.fRe2D / 56.908 - 1.0)) + " %), D_h " + fmt(l.Dh));
    // V8 on this run
    bool imb = true;
    for (const double v : r.massImbalanceRel) imb = imb && v <= 1e-10;
    rep.expect(r.telescopeMaxRel <= 1e-12, tag + " v8 telescoping identity, max over steps and bores " +
                                               fmt(r.telescopeMaxRel) + " mdot_b (<= 1e-12)");
    rep.expect(r.status == "converged" && imb && r.rContFinal <= 1e-9,
               tag + " v8 at convergence: |in - out| / mdot_b " + fmtArray(r.massImbalanceRel) +
                   " (<= 1e-10), max |div| / mdot_b " + fmt(r.rContFinal) + " (<= 1e-9)");
    // Added after the B0-B10 review: plan 2.6 step 4 closes the mass of every step to the
    // Poisson tolerance, so the G6 bound holds at every step n >= 1, not only at convergence
    // (a projection that leaves part of the divergence each step converges with every other
    // condition passing).
    rep.expect(r.steps >= 1 && r.rContStepMax <= 1e-9, tag + " v8 every step n >= 1: max over steps of max |div| / mdot_b " +
                                                         fmt(r.rContStepMax) + " (<= 1e-9)");
    rep.expect(r.mMatrix.interior == 0, tag + " v8 momentum rows after step 0: " + violationsLine(r.mMatrix) +
                                            ", outlet backflow faces " + fmt(r.outletBackflowFaces));
  }
  // stage 2: Richardson 8/16 and the observed order
  const double f8 = lv[0].fRe3D, f12 = lv[1].fRe3D, f16 = lv[2].fRe3D;
  const double rich = (4.0 * f16 - f8) / 3.0;
  rep.expect(std::fabs(rich / 56.908 - 1.0) <= 5e-3, "v7 stage 2: Richardson (4 f16 - f8) / 3 = " + fmt(rich) + " (" +
                                                         fmt(100.0 * (rich / 56.908 - 1.0)) + " % of 56.908, within 0.5 %)");
  // observed order: (f8 - f12) / (f12 - f16) = (1 - (2/3)^p) / ((2/3)^p - (1/2)^p), by bisection
  const double target = (f8 - f12) / (f12 - f16);
  const auto ratioOf = [](double p) {
    const double a = std::pow(2.0 / 3.0, p), b = std::pow(0.5, p);
    return (1.0 - a) / (a - b);
  };
  double lo = 0.25, hi = 6.0, p = -1.0;
  if ((ratioOf(lo) - target) * (ratioOf(hi) - target) < 0.0) {
    for (int it = 0; it < 200; ++it) {
      const double mid = 0.5 * (lo + hi);
      if ((ratioOf(lo) - target) * (ratioOf(mid) - target) <= 0.0) hi = mid;
      else lo = mid;
    }
    p = 0.5 * (lo + hi);
  }
  rep.line("INFO v7 stage 2: observed order of f Re from 8, 12, 16 cells = " + fmt(p) +
           " (reported; expected about 1.83, G1's band 1.8 to 2.2)");
  if (!opt.outDir.empty()) {
    std::vector<double> G3, G2, rat, dev, f3, f2;
    std::vector<int64_t> steps, cold, warmTot, bu, bv, bw;
    std::vector<double> margin;
    for (const V7Level& l : lv) {
      G3.push_back(l.G3D);
      G2.push_back(l.G2D);
      rat.push_back(l.ratio);
      dev.push_back(l.profileDev);
      f3.push_back(l.fRe3D);
      f2.push_back(l.fRe2D);
      steps.push_back(l.run.steps);
      cold.push_back(l.run.coldStep0);
      warmTot.push_back(l.run.warmTotal);
      bu.push_back(l.run.bicg[0].total);
      bv.push_back(l.run.bicg[1].total);
      bw.push_back(l.run.bicg[2].total);
      margin.push_back(l.run.momFloorMargin);
    }
    j.kvArray("cpm", std::vector<int>{2, 3, 4});
    j.kvArray("steps", steps);
    j.kvArray("G3D", G3);
    j.kvArray("G2D", G2);
    j.kvArray("G3DoverG2D", rat);
    j.kvArray("profileDevOverU", dev);
    j.kvArray("fRe3D", f3);
    j.kvArray("fRe2D", f2);
    j.kv("richardson816", rich);
    j.kvArray("poissonColdStep0", cold);
    j.kvArray("poissonWarmTotal", warmTot);
    j.kvArray("bicgU", bu);
    j.kvArray("bicgV", bv);
    j.kvArray("bicgW", bw);
    j.kvArray("momFloorMargin", margin);
    writeFile(opt.outDir + "/v7.json", j.finish());
  }
}

// ---- proj: the one-step projection identity (plan 2.6 steps 2 to 4; added after the B0-B10 review) --
/// Outward-signed flux sum of every fluid cell, written here from cellFace (independent of
/// cellDivergence).
std::vector<double> handDivergence(const Mac& mac, const Flow& flow, int64_t nF) {
  std::vector<double> div(static_cast<std::size_t>(nF), 0.0);
  for (int64_t P = 0; P < nF; ++P) {
    double s = 0.0;
    for (int d = 0; d < 6; ++d) {
      const int32_t f = mac.cellFace[static_cast<std::size_t>(6 * P + d)];
      if (f < 0) continue;
      const double m = flow.m[static_cast<std::size_t>(d / 2)][static_cast<std::size_t>(f)];
      s += d % 2 == 1 ? m : -m;
    }
    div[static_cast<std::size_t>(P)] = s;
  }
  return div;
}

/// Runs `steps` pseudo-steps of the projection (van Leer, visc rule c 0.03, as V7) through the
/// test hook and checks each step against plan 2.6, written independently of projection.cpp:
/// (a) every outflow face's m* equals the m* of the Interior face one cell upstream (the face of
///     the same fluid cell in direction opposite(dir)), bit for bit;
/// (b) inflow faces are unchanged by the predictor and the correction, bit for bit;
/// (c) Interior faces: m^{n+1} - m* = -dtau dx (dp_hi - dp_lo), dp = p^{n+1} - p^n;
/// (d) outflow faces (outward normal s): m^{n+1} - m* = s 2 dtau dx dp_P;
/// (e) per cell: sum_f m^{n+1}_f = -dtau r_P, r = Q - A_hand dp, Q = -(1/dtau) sum_f m*_f;
/// (f) mass closes at the step: max |sum_f m^{n+1}_f| / mdot_b <= 1e-9 (the G6 bound).
/// (c) to (e) to 1e-12 mdot_b, V8's round-off bound for the telescoping identity. dtau is
/// recomputed here from the visc rule of 2.10.
void checkProjCase(Reporter& rep, const CheckOptions& opt, CaseKind kind, double mdot, int steps) {
  const Props props;
  const Geometry g = buildCase({kind, 2});
  const Mac mac = buildMac(g);
  PoissonWrapper pw(g, opt.threads);
  Pool pool(resolveWidth(opt.threads, g.fluidCells()));
  FlowControls fc;
  fc.scheme = Scheme::VanLeer;
  fc.viscRule = true;
  fc.dtauC = 0.03;
  fc.maxSteps = steps;
  ProjectionTestHook hook;
  hook.steps = steps;
  const FlowRun run = runProjection(pool, g, mac, props, mdot, fc, pw, nullptr, &hook);
  const std::string tag = "proj " + std::string(caseName(g.kind)) + " cpm 2 mdot " + fmt(mdot);
  const double dtau = 0.03 * props.rho * 4e-3 * 4e-3 / props.mu;
  const double mb = mdot / static_cast<double>(g.nBores);
  const double dx = g.dx;
  const int64_t nF = g.fluidCells();
  rep.expect(static_cast<int>(hook.rec.size()) == steps && run.steps == steps && sameBits(run.dtau, dtau),
             tag + ": " + fmt(static_cast<int64_t>(hook.rec.size())) + " steps recorded (" + fmt(steps) + "), dtau " +
                 fmt(run.dtau) + " s (visc rule here: " + fmt(dtau) + " s)");
  for (const ProjectionStepRecord& R : hook.rec) {
    const std::string st = tag + " step " + fmt(R.n);
    std::vector<double> dp(static_cast<std::size_t>(nF));
    for (int64_t P = 0; P < nF; ++P)
      dp[static_cast<std::size_t>(P)] = R.after.p[static_cast<std::size_t>(P)] - R.before.p[static_cast<std::size_t>(P)];
    // (a) and (b)
    int64_t pairs = 0, extrapBad = 0, inflowBad = 0, inflowFaces = 0;
    for (int bo = 0; bo < g.nBores; ++bo) {
      for (const PortFace& pf : g.outflow[static_cast<std::size_t>(bo)]) {
        const int a = pf.dir / 2;
        const int32_t f = mac.cellFace[static_cast<std::size_t>(6 * static_cast<int64_t>(pf.fluid) + pf.dir)];
        const int32_t up = mac.cellFace[static_cast<std::size_t>(6 * static_cast<int64_t>(pf.fluid) + opposite(pf.dir))];
        ++pairs;
        const bool ok = f >= 0 && up >= 0 &&
                        mac.F[static_cast<std::size_t>(a)].kind[static_cast<std::size_t>(up)] == FaceKind::Interior &&
                        sameBits(R.star.m[static_cast<std::size_t>(a)][static_cast<std::size_t>(f)],
                                 R.star.m[static_cast<std::size_t>(a)][static_cast<std::size_t>(up)]);
        if (!ok) ++extrapBad;
      }
      for (const PortFace& pf : g.inflow[static_cast<std::size_t>(bo)]) {
        const std::size_t a = static_cast<std::size_t>(pf.dir / 2);
        const int32_t f = mac.cellFace[static_cast<std::size_t>(6 * static_cast<int64_t>(pf.fluid) + pf.dir)];
        ++inflowFaces;
        if (f < 0 || !sameBits(R.star.m[a][static_cast<std::size_t>(f)], R.before.m[a][static_cast<std::size_t>(f)]) ||
            !sameBits(R.after.m[a][static_cast<std::size_t>(f)], R.before.m[a][static_cast<std::size_t>(f)]))
          ++inflowBad;
      }
    }
    rep.expect(pairs > 0 && extrapBad == 0, st + " (a) outflow m* = m* of the Interior face upstream, bit for bit: " +
                                                fmt(pairs - extrapBad) + " of " + fmt(pairs) + " faces");
    rep.expect(inflowFaces > 0 && inflowBad == 0, st + " (b) inflow faces unchanged, bit for bit: " +
                                                      fmt(inflowFaces - inflowBad) + " of " + fmt(inflowFaces) + " faces");
    // (c) and (d)
    double eInt = 0.0, eOut = 0.0, corrMax = 0.0;
    int64_t nInt = 0, nOut = 0;
    for (int a = 0; a < 3; ++a) {
      const FaceSpace& F = mac.F[static_cast<std::size_t>(a)];
      const std::vector<double>& ms = R.star.m[static_cast<std::size_t>(a)];
      const std::vector<double>& m1 = R.after.m[static_cast<std::size_t>(a)];
      for (int64_t f = 0; f < F.size(); ++f) {
        const std::size_t fs = static_cast<std::size_t>(f);
        const int32_t L = F.lo[fs], H = F.hi[fs];
        const double corr = m1[fs] - ms[fs];
        if (F.kind[fs] == FaceKind::Interior) {
          const double pred = -dtau * dx * (dp[static_cast<std::size_t>(H)] - dp[static_cast<std::size_t>(L)]);
          eInt = std::max(eInt, std::fabs(corr - pred));
          corrMax = std::max(corrMax, std::fabs(corr));
          ++nInt;
        } else if (F.kind[fs] == FaceKind::Outflow) {
          const double sgn = L >= 0 ? 1.0 : -1.0;
          const int32_t P = L >= 0 ? L : H;
          const double pred = sgn * 2.0 * dtau * dx * dp[static_cast<std::size_t>(P)];
          eOut = std::max(eOut, std::fabs(corr - pred));
          corrMax = std::max(corrMax, std::fabs(corr));
          ++nOut;
        }
      }
    }
    rep.line("INFO " + st + " max |m^{n+1} - m*| / mdot_b = " + fmt(corrMax / mb) + " (the size of the correction)");
    rep.expect(nInt > 0 && corrMax > 0.0 && eInt / mb <= 1e-12,
               st + " (c) Interior m^{n+1} - m* = -dtau dx (dp_hi - dp_lo): max deviation / mdot_b " + fmt(eInt / mb) +
                   " over " + fmt(nInt) + " faces (<= 1e-12)");
    rep.expect(nOut > 0 && eOut / mb <= 1e-12, st + " (d) outflow m^{n+1} - m* = s 2 dtau dx dp_P: max deviation / mdot_b " +
                                                   fmt(eOut / mb) + " over " + fmt(nOut) + " faces (<= 1e-12)");
    // (e) and (f)
    const std::vector<double> divStar = handDivergence(mac, R.star, nF);
    const std::vector<double> divAfter = handDivergence(mac, R.after, nF);
    const std::vector<double> Adp = handPoissonApply(g, dp);
    double eSum = 0.0, rCont = 0.0;
    for (int64_t P = 0; P < nF; ++P) {
      const std::size_t i = static_cast<std::size_t>(P);
      const double r = -divStar[i] / dtau - Adp[i];
      eSum = std::max(eSum, std::fabs(divAfter[i] + dtau * r));
      rCont = std::max(rCont, std::fabs(divAfter[i]));
    }
    rep.expect(eSum / mb <= 1e-12, st + " (e) sum_f m^{n+1}_f = -dtau r_P (r = Q - A dp, Q = -div(m*) / dtau): max deviation / mdot_b " +
                                       fmt(eSum / mb) + " (<= 1e-12)");
    rep.expect(rCont / mb <= 1e-9, st + " (f) mass closes at the step: max |sum_f m^{n+1}_f| / mdot_b " + fmt(rCont / mb) +
                                       " (<= 1e-9; max |div m*| / mdot_b " + fmt(maxAbs(pool, divStar.data(), nF) / mb) + ")");
  }
}

void checkProj(Reporter& rep, const CheckOptions& opt) {
  rep.line("== proj one-step projection identity (plan 2.6 steps 2 to 4; added after the B0-B10 review)");
  checkProjCase(rep, opt, CaseKind::Bore, 6.832e-5, 3);
  checkProjCase(rep, opt, CaseKind::Serpentine, 0.003, 2);
}

// ---- mom: the other conditions of build step B7 ------------------------------------------------------
void checkMom(Reporter& rep, const CheckOptions& opt) {
  rep.line("== mom momentum assembly on the plates (B7): M-matrix rows on the step-0 field, zero field");
  const Props props;
  // serp cpm 2 at SP3 (3 g/s): the step-0 field
  {
    const Geometry g = buildCase({CaseKind::Serpentine, 2});
    const Mac mac = buildMac(g);
    const std::array<MomentumTopology, 3> topo = buildMomentumTopologies(g, mac);
    std::array<int64_t, 5> kinds{};
    for (const MomentumTopology& t : topo)
      for (const MomentumSide& s : t.side) ++kinds[static_cast<std::size_t>(s.kind)];
    rep.line("INFO mom serp cpm 2 side kinds: Unknown " + fmt(kinds[0]) + ", Known " + fmt(kinds[1]) + ", GhostWall " +
             fmt(kinds[2]) + ", InflowPlane " + fmt(kinds[3]) + ", Fold " + fmt(kinds[4]));
    const double mdot = 0.003;
    Pool pool(resolveWidth(opt.threads, g.fluidCells()));
    Flow raw = initialFlow(g, mac, mdot);
    Flow flow = raw;
    PoissonWrapper pw(g, opt.threads);
    std::vector<double> phi;
    const PoissonWrapper::Out o = projectStartField(pool, g, mac, pw, flow, 1e-10, phi);
    std::vector<double> div;
    cellDivergence(pool, g, mac, flow, div);
    const double rCont = maxAbs(pool, div.data(), g.fluidCells()) / mdot;
    rep.expect(o.ok && rCont <= 1e-9, "mom serp cpm 2 SP3 step 0: Poisson ok " + std::string(o.ok ? "true" : "false") +
                                          ", cold PCG iterations " + fmt(o.iterations) + ", relRes " + fmt(o.relRes) +
                                          ", max |div| / mdot_b " + fmt(rCont));
    // pseudo-time steps spanning the calibration range of 6.5 (cfl C 10 and 640, visc c 0.003 and 0.1)
    const double Ub = mdot / (props.rho * 16e-6);
    const double tVisc = props.rho * 16e-6 / props.mu;
    const std::vector<std::pair<std::string, double>> dts = {
        {"cfl 10", 10.0 * g.dx / Ub}, {"cfl 640", 640.0 * g.dx / Ub}, {"visc 0.003", 0.003 * tVisc}, {"visc 0.1", 0.1 * tVisc}};
    for (const auto& dt : dts) {
      MatrixViolations v;
      for (int a = 0; a < 3; ++a) {
        Op7 A;
        std::vector<double> rhs;
        assembleMomentum(pool, g, mac, topo[static_cast<std::size_t>(a)], props, flow, dt.second, Scheme::VanLeer, A, rhs,
                         nullptr, &v);
      }
      rep.expect(v.interior == 0, "mom serp cpm 2 SP3 step-0 field, dtau " + fmt(dt.second) + " s (" + dt.first +
                                      "): " + violationsLine(v));
      MatrixViolations vr;
      for (int a = 0; a < 3; ++a) {
        Op7 A;
        std::vector<double> rhs;
        assembleMomentum(pool, g, mac, topo[static_cast<std::size_t>(a)], props, raw, dt.second, Scheme::VanLeer, A, rhs,
                         nullptr, &vr);
      }
      rep.line("INFO mom serp cpm 2 SP3 raw start field (no step 0), dtau " + fmt(dt.second) + " s: " + violationsLine(vr));
    }
    std::array<double, 3> per{};
    const double r0 = steadyMomentumResidual(pool, g, mac, topo, props, flow, Scheme::VanLeer, &per);
    rep.line("INFO mom serp cpm 2 SP3 rMom(0) " + fmt(r0) + " (u " + fmt(per[0]) + ", v " + fmt(per[1]) + ", w " +
             fmt(per[2]) + "), rMom(0) / (mdot Ub) " + fmt(r0 / (mdot * Ub)));
  }
  // zero field, zero pressure, zero inflow: a zero residual
  for (const CaseKind k : {CaseKind::Serpentine, CaseKind::Bore, CaseKind::Parallel}) {
    const Geometry g = buildCase({k, 2});
    const Mac mac = buildMac(g);
    const std::array<MomentumTopology, 3> topo = buildMomentumTopologies(g, mac);
    Pool pool(resolveWidth(opt.threads, g.fluidCells()));
    const Flow zero = initialFlow(g, mac, 0.0);
    for (const Scheme s : {Scheme::Upwind, Scheme::VanLeer}) {
      const double r = steadyMomentumResidual(pool, g, mac, topo, props, zero, s);
      rep.expect(r == 0.0, "mom " + std::string(caseName(k)) + " cpm 2 zero field, zero pressure, zero inflow (" +
                               schemeName(s) + "): steady residual " + fmt(r));
    }
  }
}

void checkP1(Reporter& rep, const CheckOptions& opt) {
  rep.line("== p1 projection and SIMPLEC on bore cpm 2 at Re 20");
  const Geometry g = buildCase({CaseKind::Bore, 2});
  const Mac mac = buildMac(g);
  const Props props;
  const double mdot = 6.832e-5;
  Pool pool(resolveWidth(opt.threads, g.fluidCells()));
  PoissonWrapper pw(g, opt.threads);
  FlowControls c;
  c.viscRule = true;
  c.dtauC = 0.03;
  const FlowRun p = runProjection(pool, g, mac, props, mdot, c, pw, nullptr);
  const FlowRun s = runSimplec(pool, g, mac, props, mdot, 0.8, FlowControls{}, pw, nullptr);
  rep.expect(sameBits(p.rMom0, s.rMom0), "p1 same step-0 momentum residual " + fmt(p.rMom0));
  for (const FlowRun* r : {&p, &s}) {
    const std::string method = r == &p ? "projection" : "simplec";
    int64_t work = r->poissonTotal * g.fluidCells(), bicg = 0;
    for (std::size_t a = 0; a < 3; ++a) {
      work += r->bicg[a].total * mac.F[a].unknowns();
      bicg += r->bicg[a].total;
    }
    rep.expect(r->status == "converged" && r->rMomFinal <= 1e-8 * p.rMom0 && r->rContFinal <= 1e-10 &&
                   r->poissonFailures == 0 && !r->breakdowns && !r->stagnated && !r->maxReached && !r->nonFinite,
               "p1 " + method + " " + r->status + " steps " + fmt(r->steps) + " rMom " + fmt(r->rMomFinal) +
                   " rCont " + fmt(r->rContFinal) + " PCG " + fmt(r->poissonTotal) + " BiCGStab " + fmt(bicg) +
                   " work " + fmt(work));
  }
  double dm = 0.0;
  for (std::size_t a = 0; a < 3; ++a)
    for (std::size_t f = 0; f < p.flow.m[a].size(); ++f)
      dm = std::max(dm, std::fabs(s.flow.m[a][f] - p.flow.m[a][f]) / mdot);
  const double dp = std::fabs(dpCore(pool, g, s.flow.p)[0] / dpCore(pool, g, p.flow.p)[0] - 1.0);
  rep.expect(dm <= 1e-6, "p1 max face flux difference / mdot " + fmt(dm) + " <= 1e-6");
  rep.expect(dp <= 1e-6, "p1 relative core pressure drop difference " + fmt(dp) + " <= 1e-6");
}

const std::vector<CheckEntry>& registry() {
  static const std::vector<CheckEntry> r = {
      {"v1", checkV1},
      {"geom", checkGeom},
      {"mac", checkMac},
      {"v2", checkV2},
      {"v3", checkV3},
      {"v4", checkV4},
      {"v4-lite", checkV4Lite},
      {"v5", checkV5},
      {"ports", checkPortRows},
      {"v12", checkV12},
      {"mom", checkMom},
      {"v6", checkV6},
      {"v7", checkV7},
      {"proj", checkProj},
      {"v9", checkV9},
      {"p1", checkP1},
  };
  return r;
}

}  // namespace

int runChecks(const std::vector<std::string>& names, const CheckOptions& opt) {
  if (names.empty()) {
    std::fputs("check: --which needs at least one name\n", stderr);
    return 2;
  }
  if (names.size() == 1 && names.front() == "smoke")
    return runChecks({"v1", "v2", "v3", "v4-lite", "v6", "v9", "proj", "ports"}, opt);
  std::vector<const CheckEntry*> todo;
  for (const std::string& n : names) {
    if (n == "all") {
      for (const CheckEntry& e : registry()) todo.push_back(&e);
      continue;
    }
    const CheckEntry* hit = nullptr;
    for (const CheckEntry& e : registry())
      if (n == e.name) hit = &e;
    if (hit == nullptr) {
      std::fprintf(stderr, "check: unknown or not yet built check '%s'\n", n.c_str());
      return 2;
    }
    todo.push_back(hit);
  }
  if (!opt.outDir.empty()) makeOutDir(opt.outDir);
  Reporter rep;
  for (const CheckEntry* e : todo) {
    try {
      e->run(rep, opt);
    } catch (const std::exception& ex) {
      rep.expect(false, std::string(e->name) + " threw: " + ex.what());
    }
  }
  rep.line(rep.failures() == 0 ? "ALL PASS" : "FAILURES " + fmt(rep.failures()));
  if (!opt.outDir.empty()) writeFile(opt.outDir + "/check.txt", rep.text());
  return rep.failures() == 0 ? 0 : 1;
}

}  // namespace e19a
