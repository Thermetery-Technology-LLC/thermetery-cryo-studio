// ============================================================================================
// props_cache.cpp — per-solve memoization wrapper around PropsAPI.
//
// Direct port of src/engine/cycle/propsCache.ts. See props_cache.hpp for the layering rationale.
//
// Policy (verbatim from the TS):
//   * key = the full call tuple rendered as a string with the SAME field order the TS uses
//     (`p|out|n1|v1|n2|v2|fluid`, `td|fluid|P`, `tc|fluid`, …). Exact-float keyed — the doubles
//     are stringified so bit-identical inputs collide and nothing else does.
//   * both values AND PropsError failures are memoized (a known-bad state is never retried).
//   * unbounded within a backend/wrapper lifetime EXCEPT the TS MAX_ENTRIES guard: at 100_000
//     entries the whole map is cleared (a crude but deterministic cap; the cache is per-solve
//     and never reaches it in practice). Purely functional: results are identical with or
//     without the cache.
//   * saturationDome / fluids are pass-through (unmemoized here — the backend already caches the
//     dome per (fluid, n); fluids() is trivial). This matches the TS wrapper.
//
// WHY THE MARCH BYPASSES THIS CACHE
// ---------------------------------
// The per-channel march queries a saturation property at EVERY marching pressure, and each of
// those pressures is a distinct float, so an exact-float-keyed cache has a ~0% hit rate for it
// (it only ever grows, never hits). The march therefore does NOT go through this cache: it uses
// the SatTable (sat_table.cpp) — one dome sampling per solve onto a fixed log-spaced grid, then
// C¹ interpolation — which gives determinism (fixed grid ⇒ identical interpolants) AND never-NaN
// (range clamps) that a raw memo cache cannot. This cache is for the cycle Newton solver, whose
// overlapping states (same Pc while scanning Pe, base-point re-eval, final decoration) DO collide
// exactly and hit here.
// ============================================================================================
#include "props_cache.hpp"

#include <cstdio>
#include <functional>
#include <string>
#include <unordered_map>
#include <variant>

namespace cryo {
namespace {

constexpr std::size_t kMaxEntries = 100000;

// Stringify a double for a cache key. std::to_chars would be ideal but a fixed
// round-tripping printf ("%.17g" is exact for IEEE-754 doubles) is enough: bit-identical
// inputs map to the same key and distinct inputs never collide. Determinism only requires a
// stable function of the bits, which this is.
std::string keyNum(double v) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.17g", v);
  return std::string(buf);
}

class CachedProps final : public PropsAPI {
 public:
  explicit CachedProps(PropsAPI& base) : base_(base) {}

  double props(const std::string& o, const std::string& n1, double v1, const std::string& n2,
               double v2, const std::string& f) override {
    return memo("p|" + o + "|" + n1 + "|" + keyNum(v1) + "|" + n2 + "|" + keyNum(v2) + "|" + f,
                [&] { return base_.props(o, n1, v1, n2, v2, f); });
  }

  double TdewAtP(const std::string& f, double P) override {
    return memo("td|" + f + "|" + keyNum(P), [&] { return base_.TdewAtP(f, P); });
  }
  double TbubbleAtP(const std::string& f, double P) override {
    return memo("tb|" + f + "|" + keyNum(P), [&] { return base_.TbubbleAtP(f, P); });
  }
  double PdewAtT(const std::string& f, double T) override {
    return memo("pd|" + f + "|" + keyNum(T), [&] { return base_.PdewAtT(f, T); });
  }
  double PbubbleAtT(const std::string& f, double T) override {
    return memo("pb|" + f + "|" + keyNum(T), [&] { return base_.PbubbleAtT(f, T); });
  }
  double Tcrit(const std::string& f) override {
    return memo("tc|" + f, [&] { return base_.Tcrit(f); });
  }
  double Pcrit(const std::string& f) override {
    return memo("pc|" + f, [&] { return base_.Pcrit(f); });
  }
  double Tmin(const std::string& f) override {
    return memo("tn|" + f, [&] { return base_.Tmin(f); });
  }
  double Pmin(const std::string& f) override {
    return memo("pn|" + f, [&] { return base_.Pmin(f); });
  }

  SaturationDome saturationDome(const std::string& f, int n = 60) override {
    return base_.saturationDome(f, n);
  }
  std::vector<FluidInfo> fluids() override { return base_.fluids(); }

 private:
  // Entry is either a value or a cached PropsError.
  using Entry = std::variant<double, PropsError>;

  double memo(const std::string& key, const std::function<double()>& compute) {
    auto it = cache_.find(key);
    if (it != cache_.end()) {
      if (std::holds_alternative<PropsError>(it->second)) {
        throw std::get<PropsError>(it->second);
      }
      return std::get<double>(it->second);
    }
    if (cache_.size() >= kMaxEntries) cache_.clear();
    try {
      const double v = compute();
      cache_.emplace(key, Entry{std::in_place_type<double>, v});
      return v;
    } catch (const PropsError& err) {
      cache_.emplace(key, Entry{std::in_place_type<PropsError>, err});
      throw;
    }
  }

  PropsAPI& base_;
  std::unordered_map<std::string, Entry> cache_;
};

}  // namespace

std::unique_ptr<PropsAPI> makeCachedProps(PropsAPI& base) {
  return std::make_unique<CachedProps>(base);
}

}  // namespace cryo
