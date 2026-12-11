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

#include "common.hpp"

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

const std::vector<CheckEntry>& registry() {
  static const std::vector<CheckEntry> r = {
      {"v1", checkV1},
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
