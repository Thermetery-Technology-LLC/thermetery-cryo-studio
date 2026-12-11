// ============================================================================================
// checks.cpp - see checks.hpp.
// ============================================================================================
#include "checks.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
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
#include "geometry.hpp"
#include "mac.hpp"
#include "momentum.hpp"
#include "poisson.hpp"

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

V4Level v4Solve(int cpm, int threads) {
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
    const double ph = std::cos(pi * (y - y0) / W) * std::cos(pi * (z - z0) / H) * std::sin(pi * (x1 - x) / (2.0 * L));
    exact[static_cast<std::size_t>(P)] = ph;
    Q[static_cast<std::size_t>(P)] = dx * dx * dx * k2 * ph;  // -dx^3 lap(phi)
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

void checkV4Levels(Reporter& rep, const CheckOptions& opt, const std::vector<int>& cpms, const std::string& name) {
  rep.line("== " + name + " Poisson manufactured solution (bore cpm " + fmtArray(cpms) + ")");
  std::vector<V4Level> lv;
  for (const int c : cpms) {
    lv.push_back(v4Solve(c, opt.threads));
    const V4Level& l = lv.back();
    rep.expect(l.ok, name + " cpm " + fmt(l.cpm) + " (" + fmt(l.fluid) + " fluid cells): PCG iterations " +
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
    rep.expect(p2 >= 1.8 && p2 <= 2.2, name + " order p2 " + pair + " = " + fmt(p2) + " (1.8 to 2.2)");
    rep.line("INFO " + name + " order pInf " + pair + " = " + fmt(pInf) + " (reported; expected >= 1.8)");
  }
  if (!opt.outDir.empty()) {
    JsonWriter j;
    j.kv("schema", "e19-alpha-check-v4-1");
    j.kvArray("cpm", cpms);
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
    writeFile(opt.outDir + "/" + name + ".json", j.finish());
  }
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
V5Level v5Solve(int cpmm, Scheme scheme, int threads) {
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

std::string energyLine(const EnergyResult& r) {
  return "sweeps " + fmt(r.sweeps) + (r.sweepCapReached ? " (cap)" : "") + ", BiCGStab iterations " +
         fmt(r.bicgIterations) + ", BiCGStab failures " + fmt(r.bicgFailures) + ", last change " + fmt(r.lastChange);
}

void checkV5(Reporter& rep, const CheckOptions& opt) {
  rep.line("== v5 energy operator, manufactured solution (4 x 4 x 16 mm box, dx 0.5, 0.25, 0.125 mm)");
  const int cpmms[3] = {2, 4, 8};
  JsonWriter j;
  j.kv("schema", "e19-alpha-check-v5-1");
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
/// u = cos(pi xi) cos(pi eta) sin(pi zeta) on x-faces, v = u / 2 on y-faces, w = 0.
V12Level v12Solve(int cpmm, Scheme scheme, int threads) {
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
  const auto exact = [&](int comp, const std::array<double, 3>& x) {
    return amp[comp] * std::cos(kx * x[0]) * std::cos(ky * x[1]) * std::sin(kz * x[2]);
  };
  const auto source = [&](int comp, const std::array<double, 3>& x) {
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

void checkV12(Reporter& rep, const CheckOptions& opt) {
  rep.line("== v12 momentum convection operator, manufactured solution (4 x 4 x 16 mm box, dx 0.5, 0.25, 0.125 mm)");
  const int cpmms[3] = {2, 4, 8};
  JsonWriter j;
  j.kv("schema", "e19-alpha-check-v12-1");
  j.kvArray("cellsPerMm", std::vector<int>{2, 4, 8});
  for (const Scheme s : {Scheme::Upwind, Scheme::VanLeer}) {
    const std::string sn = schemeName(s);
    std::vector<V12Level> lv;
    for (const int c : cpmms) {
      lv.push_back(v12Solve(c, s, opt.threads));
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
  if (!opt.outDir.empty()) writeFile(opt.outDir + "/v12.json", j.finish());
}

// ---- mom: the other conditions of build step B7 ------------------------------------------------------
std::string violationsLine(const MatrixViolations& v) {
  return "rows " + fmt(v.rows) + ", interior violations " + fmt(v.interior) + ", outflowBackflow " +
         fmt(v.outflowBackflow) + ", min (a_P - sum a_nb) / a_P " + fmt(v.minRelMargin);
}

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
      {"v12", checkV12},
      {"mom", checkMom},
  };
  return r;
}

}  // namespace

int runChecks(const std::vector<std::string>& names, const CheckOptions& opt) {
  if (names.empty()) {
    std::fputs("check: --which needs at least one name\n", stderr);
    return 2;
  }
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
