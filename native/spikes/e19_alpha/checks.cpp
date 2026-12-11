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
#include <stdexcept>
#include <string>
#include <vector>

#include "bicgstab.hpp"
#include "common.hpp"
#include "geometry.hpp"
#include "mac.hpp"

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

const std::vector<CheckEntry>& registry() {
  static const std::vector<CheckEntry> r = {
      {"v1", checkV1},
      {"geom", checkGeom},
      {"mac", checkMac},
      {"v2", checkV2},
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
