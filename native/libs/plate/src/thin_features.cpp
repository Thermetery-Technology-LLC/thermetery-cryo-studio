// ============================================================================================
// thin_features.cpp — E18 / spec 2C. See cryo/plate/thin_features.hpp for the contract.
//
// Determinism: every quantity is a double (no long double: its width differs between the
// Windows toolchain and aarch64, D-E17-12), the BVH split and the traversal order are fixed,
// every tie is broken by triangle index, there are no threads, clocks or random numbers, and the
// work bound is a triangle-test COUNT, never a time. -ffp-contract=off via cryo_fp_strict.
// ============================================================================================
#include "cryo/plate/thin_features.hpp"

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <numeric>
#include <string>
#include <utility>

#include "cryo/plate/adaptive_plate.hpp"  // adaptivePlateCapabilityIssue (the Adaptive offer)

namespace cryo::plate {
namespace {

using P3 = std::array<double, 3>;
constexpr std::size_t kNone = std::numeric_limits<std::size_t>::max();
constexpr double kInf = std::numeric_limits<double>::infinity();
/// Barycentric slack of the ray/triangle test, so a ray through a shared edge hits at least one
/// of the two triangles (the tie rule then picks the smaller index).
constexpr double kBarycentricSlack = 1e-9;
/// BVH box padding as a fraction of the bbox span. An accepted hit is the affine combination
/// sum(l_i p_i) with sum(l_i) = 1 and every l_i >= -kBarycentricSlack, so at most two weights
/// are negative and the point leaves the triangle's bounds by at most 2 kBarycentricSlack times
/// the triangle's extent per axis (never more than the span). The padding takes twice that, plus
/// 1e-9 of the span for the rounding of the slab and ray tests, so every hit lies inside the
/// padded box of every node on its path: no box is pruned while it still holds a hit, and the
/// nearest() result is a function of the hit set alone, as its comment says.
constexpr double kBvhPadSpanFraction = 4.0 * kBarycentricSlack + 1e-9;
/// A ray is parallel to a triangle when |cos| between them is below this.
constexpr double kParallelCos = 1e-12;
constexpr std::size_t kLeafSize = 8;

P3 sub(const P3& a, const P3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
P3 cross(const P3& a, const P3& b) {
  return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
double dot(const P3& a, const P3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

struct Tri {
  std::array<P3, 3> p{};
  P3 normal{};       ///< Unit outward normal from the winding.
  double twiceArea{0};
  P3 lo{}, hi{};     ///< Bounds.
  bool valid{false}; ///< Finite and non-degenerate.
};

struct Node {
  P3 lo{}, hi{};
  std::size_t begin{0}, end{0}, left{kNone}, right{kNone};
};

/// Thrown internally when the triangle-test budget is spent; caught in measureThinFeatures.
struct BudgetSpent {};

class Bvh {
 public:
  Bvh(const std::vector<Tri>& tris, double pad) : tris_(tris), pad_(pad) {
    for (std::size_t t = 0; t < tris.size(); ++t)
      if (tris[t].valid) order_.push_back(t);
    if (!order_.empty()) build(0, order_.size());
  }

  /// Reusable traversal state, so a probe allocates nothing once the vectors have grown.
  struct Scratch {
    std::vector<std::size_t> stack;
    std::vector<std::pair<double, std::size_t>> candidates; ///< (s, triangle) near the minimum.
  };

  /// Nearest triangle hit by the ray o + s d (d unit) with s > floor. Among every hit whose
  /// distance is within tieEps of the minimum hit distance, the smallest triangle index wins, and
  /// `bestT` is that triangle's own distance. The window is anchored on the true minimum, never on
  /// the running choice, so the answer is a function of the hit set alone: neither the traversal
  /// order nor the BVH layout can change it. Returns kNone when nothing is hit.
  std::size_t nearest(const P3& o, const P3& d, double floor, double tieEps, std::size_t budget,
                      std::size_t& tests, double& bestT, Scratch& scratch) const {
    bestT = kInf;
    if (nodes_.empty()) return kNone;
    double minT = kInf;
    auto& stack = scratch.stack;
    auto& candidates = scratch.candidates;
    stack.clear();
    candidates.clear();
    stack.push_back(0);
    while (!stack.empty()) {
      const std::size_t id = stack.back();
      stack.pop_back();
      const Node& node = nodes_[id];
      double entry = 0;
      // A pruned box cannot hold a hit within the final window: the minimum only decreases.
      if (!slab(o, d, node.lo, node.hi, entry) || entry > minT + tieEps) continue;
      if (node.left != kNone) {
        double el = kInf, er = kInf;
        const bool hl = slab(o, d, nodes_[node.left].lo, nodes_[node.left].hi, el);
        const bool hr = slab(o, d, nodes_[node.right].lo, nodes_[node.right].hi, er);
        // Push the farther child first so the nearer one is visited first; equal entries visit
        // the left child first. The order changes the work (and so the test count), not the hit.
        if (hl && hr) {
          if (el <= er) {
            stack.push_back(node.right);
            stack.push_back(node.left);
          } else {
            stack.push_back(node.left);
            stack.push_back(node.right);
          }
        } else if (hl) {
          stack.push_back(node.left);
        } else if (hr) {
          stack.push_back(node.right);
        }
        continue;
      }
      for (std::size_t i = node.begin; i < node.end; ++i) {
        const std::size_t t = order_[i];
        if (tests == budget) throw BudgetSpent{};
        ++tests;
        double s = 0;
        if (!intersect(tris_[t], o, d, s) || !(s > floor)) continue;
        if (s > minT + tieEps) continue;
        if (s < minT) {
          minT = s;
          // Drop the candidates the lower minimum has pushed out of the window.
          candidates.erase(std::remove_if(candidates.begin(), candidates.end(),
                                          [&](const std::pair<double, std::size_t>& c) {
                                            return c.first > minT + tieEps;
                                          }),
                           candidates.end());
        }
        candidates.emplace_back(s, t);
      }
    }
    std::size_t best = kNone;
    for (const auto& [s, t] : candidates) {
      if (best == kNone || t < best) {
        best = t;
        bestT = s;
      }
    }
    return best;
  }

 private:
  const std::vector<Tri>& tris_;
  double pad_;
  std::vector<std::size_t> order_;
  std::vector<Node> nodes_;

  /// The stable-sort midpoint split of adaptive_geometry.cpp (Geometry::build), in double.
  std::size_t build(std::size_t begin, std::size_t end) {
    P3 lo = tris_[order_[begin]].lo, hi = tris_[order_[begin]].hi;
    for (std::size_t i = begin + 1; i < end; ++i)
      for (std::size_t a = 0; a < 3; ++a) {
        lo[a] = std::min(lo[a], tris_[order_[i]].lo[a]);
        hi[a] = std::max(hi[a], tris_[order_[i]].hi[a]);
      }
    const std::size_t id = nodes_.size();
    Node node;
    for (std::size_t a = 0; a < 3; ++a) {
      node.lo[a] = lo[a] - pad_;
      node.hi[a] = hi[a] + pad_;
    }
    node.begin = begin;
    node.end = end;
    nodes_.push_back(node);
    if (end - begin <= kLeafSize) return id;
    std::size_t axis = 0;
    for (std::size_t a = 1; a < 3; ++a)
      if (hi[a] - lo[a] > hi[axis] - lo[axis]) axis = a;
    std::stable_sort(order_.begin() + static_cast<std::ptrdiff_t>(begin),
                     order_.begin() + static_cast<std::ptrdiff_t>(end),
                     [&](std::size_t a, std::size_t b) {
                       const Tri& ta = tris_[a];
                       const Tri& tb = tris_[b];
                       const double x = ta.lo[axis] + (ta.hi[axis] - ta.lo[axis]) * 0.5;
                       const double y = tb.lo[axis] + (tb.hi[axis] - tb.lo[axis]) * 0.5;
                       return x == y ? a < b : x < y;
                     });
    const std::size_t mid = begin + (end - begin) / 2;
    const std::size_t left = build(begin, mid);
    const std::size_t right = build(mid, end);
    nodes_[id].left = left;
    nodes_[id].right = right;
    return id;
  }

  /// Ray/box slab test over s >= 0; `entry` is the clipped entry distance (0 when inside).
  static bool slab(const P3& o, const P3& d, const P3& lo, const P3& hi, double& entry) {
    double s0 = 0, s1 = kInf;
    for (std::size_t a = 0; a < 3; ++a) {
      if (d[a] == 0) {
        if (o[a] < lo[a] || o[a] > hi[a]) return false;
        continue;
      }
      double u = (lo[a] - o[a]) / d[a];
      double v = (hi[a] - o[a]) / d[a];
      if (u > v) std::swap(u, v);
      s0 = std::max(s0, u);
      s1 = std::min(s1, v);
      if (s0 > s1) return false;
    }
    entry = s0;
    return true;
  }

  /// Moller-Trumbore in double with a small barycentric slack; parallel rays never hit.
  static bool intersect(const Tri& t, const P3& o, const P3& d, double& s) {
    const P3 e1 = sub(t.p[1], t.p[0]);
    const P3 e2 = sub(t.p[2], t.p[0]);
    const P3 pv = cross(d, e2);
    const double det = dot(e1, pv);  // = -dot(d, e1 x e2)
    if (!(std::abs(det) > kParallelCos * t.twiceArea)) return false;
    const double inv = 1.0 / det;
    const P3 sv = sub(o, t.p[0]);
    const double u = dot(sv, pv) * inv;
    if (u < -kBarycentricSlack || u > 1.0 + kBarycentricSlack) return false;
    const P3 q = cross(sv, e1);
    const double v = dot(d, q) * inv;
    if (v < -kBarycentricSlack || u + v > 1.0 + kBarycentricSlack) return false;
    s = dot(e2, q) * inv;
    return std::isfinite(s);
  }
};

/// Exact-coordinate vertex key (-0 folded onto +0 so the two spellings weld).
using Key = std::array<float, 3>;
Key keyOf(const float* v) {
  Key k{v[0], v[1], v[2]};
  for (float& c : k)
    if (c == 0.0f) c = 0.0f;
  return k;
}

struct EdgeEntry {
  Key a, b;
  std::size_t tri;
};

void buildAdjacency(const cryo::TriangleMesh& mesh, std::size_t n, const std::vector<Tri>& tris,
                    ThinFeatureMeasurement& m) {
  std::vector<EdgeEntry> edges;
  edges.reserve(3 * n);
  for (std::size_t t = 0; t < n; ++t) {
    if (!tris[t].valid) continue;
    const float* v = mesh.positions.data() + 9 * t;
    for (std::size_t e = 0; e < 3; ++e) {
      Key a = keyOf(v + 3 * e), b = keyOf(v + 3 * ((e + 1) % 3));
      if (a == b) continue;
      if (b < a) std::swap(a, b);
      edges.push_back({a, b, t});
    }
  }
  std::sort(edges.begin(), edges.end(), [](const EdgeEntry& x, const EdgeEntry& y) {
    if (x.a != y.a) return x.a < y.a;
    if (x.b != y.b) return x.b < y.b;
    return x.tri < y.tri;
  });
  std::vector<std::pair<std::size_t, std::size_t>> pairs;
  for (std::size_t i = 0; i < edges.size();) {
    std::size_t j = i + 1;
    while (j < edges.size() && edges[j].a == edges[i].a && edges[j].b == edges[i].b) ++j;
    for (std::size_t x = i; x < j; ++x)
      for (std::size_t y = i; y < j; ++y)
        if (edges[x].tri != edges[y].tri) pairs.emplace_back(edges[x].tri, edges[y].tri);
    i = j;
  }
  std::sort(pairs.begin(), pairs.end());
  pairs.erase(std::unique(pairs.begin(), pairs.end()), pairs.end());
  m.adjacencyOffset.assign(n + 1, 0);
  for (const auto& pr : pairs) ++m.adjacencyOffset[pr.first + 1];
  for (std::size_t t = 0; t < n; ++t) m.adjacencyOffset[t + 1] += m.adjacencyOffset[t];
  m.adjacency.resize(pairs.size());
  for (std::size_t i = 0; i < pairs.size(); ++i) m.adjacency[i] = pairs[i].second;
}

/// Union-find whose root is always the smallest member (order-independent roots).
struct Dsu {
  std::vector<std::size_t> parent;
  explicit Dsu(std::size_t n) : parent(n) { std::iota(parent.begin(), parent.end(), 0); }
  std::size_t find(std::size_t x) {
    std::size_t r = x;
    while (parent[r] != r) r = parent[r];
    while (parent[x] != r) {
      const std::size_t next = parent[x];
      parent[x] = r;
      x = next;
    }
    return r;
  }
  void unite(std::size_t a, std::size_t b) {
    a = find(a);
    b = find(b);
    if (a == b) return;
    if (b < a) std::swap(a, b);
    parent[b] = a;
  }
};

/// 10^k for k >= 0, built by repeated multiplication so it is EXACT up to 10^22 (the largest
/// power of ten a double represents exactly). std::pow is not guaranteed exact for these.
double exactPow10(int k) {
  double r = 1.0;
  for (int i = 0; i < k; ++i) r *= 10.0;
  return r;
}

}  // namespace

// Moved unchanged from libs/app/src/voxel_advisor.cpp (E14, D-E14-24), where it was file-local.
//
// The reconstruction divides by an EXACT power of ten rather than multiplying by 10^negative:
// 45 / 1e5 is the nearest double to 0.00045, while 45 * pow(10,-5) lands one ulp above it, and
// the offer's value is written straight into plate.voxelSize where an ulp of drift would make
// the applied number stop comparing equal to the number the card printed. The decade is
// re-normalized after the log10 — it can land units on 100 or 9.999…, silently adding or
// dropping a significant figure — and the result is clamped to never exceed the input (DOWN
// means DOWN: applying the offer must always be safe).
double floorToTwoSigFigs(double v) {
  if (!(std::isfinite(v) && v > 0.0)) return 0.0;
  int ex = static_cast<int>(std::floor(std::log10(v))) - 1;  // decade of the 2nd sig figure
  if (ex < -300 || ex > 300) return v;                       // physically unreachable; bail
  auto unitsAt = [v](int e) { return e < 0 ? v * exactPow10(-e) : v / exactPow10(e); };
  double units = unitsAt(ex);
  if (units >= 100.0) units = unitsAt(++ex);
  if (units < 10.0) units = unitsAt(--ex);
  // 1 + 1e-12 absorbs binary representation noise (units lives in [10, 100), so the nudge is
  // below 1e-10 of a unit) without ever reaching the next integer.
  const double u = std::floor(units * (1.0 + 1e-12));
  const double q = ex < 0 ? u / exactPow10(-ex) : u * exactPow10(ex);
  return q > v ? v : q;
}

namespace {
/// Step 2C.5b test and timing aids (thin_features.hpp, namespace detail). Neither feeds a result.
std::atomic<std::uint64_t> gMeasurementCount{0};
std::atomic<bool> gCacheEnabled{true};
}  // namespace

namespace detail {
std::uint64_t thinFeatureMeasurementCount() { return gMeasurementCount.load(std::memory_order_relaxed); }
void setThinFeatureCacheForTesting(bool enabled) { gCacheEnabled.store(enabled, std::memory_order_relaxed); }
bool thinFeatureCacheEnabled() { return gCacheEnabled.load(std::memory_order_relaxed); }
}  // namespace detail

std::shared_ptr<const ThinFeatureMeasurement> ThinFeatureMeasurementCache::measure(
    const cryo::TriangleMesh& mesh, std::size_t maxTriangleTests) {
  const std::vector<float>& p = mesh.positions;
  // The key compares bytes, not values: the measurement is a function of these exact bits.
  const bool same = held_ && budget_ == maxTriangleTests && positions_.size() == p.size() &&
                    (p.empty() || std::memcmp(positions_.data(), p.data(), p.size() * sizeof(float)) == 0);
  if (same && detail::thinFeatureCacheEnabled()) {
    ++reuses_;
    return held_;
  }
  ++measurements_;
  auto fresh = std::make_shared<const ThinFeatureMeasurement>(measureThinFeatures(mesh, maxTriangleTests));
  if (detail::thinFeatureCacheEnabled()) {
    positions_ = p;
    budget_ = maxTriangleTests;
    held_ = fresh;
  } else {
    positions_.clear();
    held_.reset();
  }
  return fresh;
}

ThinFeatureMeasurement measureThinFeatures(const cryo::TriangleMesh& mesh,
                                           std::size_t maxTriangleTests) {
  gMeasurementCount.fetch_add(1, std::memory_order_relaxed);
  ThinFeatureMeasurement m;
  const std::size_t n = mesh.positions.size() / 9;
  m.triangleCount = n;
  m.triangleArea.assign(n, 0.0);

  std::vector<Tri> tris(n);
  double maxAbs = 0;
  P3 lo{kInf, kInf, kInf}, hi{-kInf, -kInf, -kInf};
  for (std::size_t t = 0; t < n; ++t) {
    Tri& tri = tris[t];
    bool finite = true;
    for (std::size_t c = 0; c < 3; ++c)
      for (std::size_t a = 0; a < 3; ++a) {
        const double x = static_cast<double>(mesh.positions[9 * t + 3 * c + a]);
        tri.p[c][a] = x;
        if (!std::isfinite(x)) finite = false;
      }
    if (!finite) continue;
    const P3 nrm = cross(sub(tri.p[1], tri.p[0]), sub(tri.p[2], tri.p[0]));
    const double len = std::sqrt(dot(nrm, nrm));
    for (std::size_t a = 0; a < 3; ++a) {
      tri.lo[a] = std::min({tri.p[0][a], tri.p[1][a], tri.p[2][a]});
      tri.hi[a] = std::max({tri.p[0][a], tri.p[1][a], tri.p[2][a]});
      lo[a] = std::min(lo[a], tri.lo[a]);
      hi[a] = std::max(hi[a], tri.hi[a]);
      maxAbs = std::max({maxAbs, std::abs(tri.lo[a]), std::abs(tri.hi[a])});
    }
    if (!(len > 0) || !std::isfinite(len)) continue;
    tri.twiceArea = len;
    tri.normal = {nrm[0] / len, nrm[1] / len, nrm[2] / len};
    tri.valid = true;
    m.triangleArea[t] = 0.5 * len;
  }
  m.tolerance = 4.0 * static_cast<double>(FLT_EPSILON) * maxAbs;
  buildAdjacency(mesh, n, tris, m);

  double span = 0;
  for (std::size_t a = 0; a < 3; ++a)
    if (hi[a] >= lo[a]) span = std::max(span, hi[a] - lo[a]);
  if (!(span > 0)) return m;
  const double floorDistance = 64.0 * static_cast<double>(FLT_EPSILON) * span;
  const double tieEps = 64.0 * DBL_EPSILON * span;
  const Bvh bvh(tris, kBvhPadSpanFraction * span);
  Bvh::Scratch scratch;

  try {
    for (std::size_t t = 0; t < n; ++t) {
      const Tri& tri = tris[t];
      if (!tri.valid) continue;
      P3 o{};
      for (std::size_t a = 0; a < 3; ++a) o[a] = (tri.p[0][a] + tri.p[1][a] + tri.p[2][a]) / 3.0;
      for (const ThinFeatureKind kind : {ThinFeatureKind::Wall, ThinFeatureKind::Gap}) {
        const double sign = kind == ThinFeatureKind::Wall ? -1.0 : 1.0;
        const P3 d{sign * tri.normal[0], sign * tri.normal[1], sign * tri.normal[2]};
        double s = 0;
        const std::size_t hit =
            bvh.nearest(o, d, floorDistance, tieEps, maxTriangleTests, m.triangleTests, s, scratch);
        if (hit == kNone) continue;
        if (!(dot(tri.normal, tris[hit].normal) <= -kThinFeatureOpposingCos)) continue;
        ThinFeatureProbe probe;
        probe.kind = kind;
        probe.thickness = s;
        const double half = 0.5 * s;
        for (std::size_t a = 0; a < 3; ++a) {
          probe.halfSegment[a] = d[a] * half;
          probe.midpoint[a] = o[a] + probe.halfSegment[a];
        }
        probe.source = t;
        probe.hit = hit;
        m.probes.push_back(probe);
      }
    }
  } catch (const BudgetSpent&) {
    m.skipped = true;
    m.probes.clear();
    m.probes.shrink_to_fit();
  }
  return m;
}

std::vector<ThinFeatureGroup> classifyThinFeatureProbes(const ThinFeatureMeasurement& m,
                                                       const ThinFeatureProbeLookup& selectProbe) {
  std::vector<ThinFeatureGroup> out;
  if (m.skipped || m.probes.empty() || !selectProbe) return out;
  const std::size_t n = m.triangleCount;
  const bool haveAdjacency = m.adjacencyOffset.size() == n + 1;

  struct Kept {
    std::size_t probe;
    ThinFeatureCell cell;
  };
  std::vector<Kept> kept;
  for (std::size_t i = 0; i < m.probes.size(); ++i) {
    const ThinFeatureProbe& p = m.probes[i];
    if (p.source >= n || p.hit >= n) continue;
    const std::optional<ThinFeatureCell> cell = selectProbe(p);
    if (!cell || !(cell->size > 0) || !std::isfinite(cell->size)) continue;
    kept.push_back({i, *cell});
  }
  if (kept.empty()) return out;

  for (const ThinFeatureKind kind : {ThinFeatureKind::Wall, ThinFeatureKind::Gap}) {
    Dsu dsu(n);
    std::vector<uint8_t> flagged(n, 0);
    for (const Kept& k : kept) {
      const ThinFeatureProbe& p = m.probes[k.probe];
      if (p.kind != kind) continue;
      flagged[p.source] = 1;
      flagged[p.hit] = 1;
      dsu.unite(p.source, p.hit);
    }
    if (haveAdjacency)
      for (std::size_t t = 0; t < n; ++t) {
        if (!flagged[t]) continue;
        for (std::size_t e = m.adjacencyOffset[t]; e < m.adjacencyOffset[t + 1]; ++e)
          if (m.adjacency[e] < n && flagged[m.adjacency[e]]) dsu.unite(t, m.adjacency[e]);
      }
    // Groups in ascending order of their smallest triangle (the DSU root).
    std::vector<std::size_t> groupOf(n, kNone);
    std::vector<ThinFeatureGroup> groups;
    for (std::size_t t = 0; t < n; ++t) {
      if (!flagged[t]) continue;
      const std::size_t r = dsu.find(t);
      if (groupOf[r] == kNone) {
        groupOf[r] = groups.size();
        ThinFeatureGroup g;
        g.kind = kind;
        g.thickness = kInf;
        groups.push_back(std::move(g));
      }
      ThinFeatureGroup& g = groups[groupOf[r]];
      g.triangles.push_back(t);
      if (t < m.triangleArea.size()) g.area += m.triangleArea[t];
    }
    for (const Kept& k : kept) {
      const ThinFeatureProbe& p = m.probes[k.probe];
      if (p.kind != kind) continue;
      ThinFeatureGroup& g = groups[groupOf[dsu.find(p.source)]];
      ++g.probeCount;
      const bool wrong = kind == ThinFeatureKind::Wall ? !k.cell.solid : k.cell.solid;
      if (wrong) ++g.wrongOccupancyCount;
      if (p.thickness < g.thickness) {  // strict: the first (smallest-source) probe of a tie wins
        g.thickness = p.thickness;
        g.location = p.midpoint;
        g.cellSize = k.cell.size;
      }
    }
    for (ThinFeatureGroup& g : groups) {
      if (g.probeCount == 0) continue;
      if (g.area < g.cellSize * g.cellSize) continue;  // chamfer/fillet slivers
      g.lost = 2 * g.wrongOccupancyCount > g.probeCount;
      g.recommendedCellSize =
          floorToTwoSigFigs((g.thickness + m.tolerance) / static_cast<double>(kMinCellsAcross));
      out.push_back(std::move(g));
    }
  }
  std::stable_sort(out.begin(), out.end(), [](const ThinFeatureGroup& a, const ThinFeatureGroup& b) {
    if (a.thickness != b.thickness) return a.thickness < b.thickness;
    return a.triangles.front() < b.triangles.front();
  });
  return out;
}

std::vector<ThinFeatureGroup> classifyThinFeatures(const ThinFeatureMeasurement& measurement,
                                                   const ThinFeatureCellLookup& cellAt) {
  if (!cellAt) return {};
  return classifyThinFeatureProbes(measurement, [&](const ThinFeatureProbe& probe)
      -> std::optional<ThinFeatureCell> {
    auto cell = cellAt(probe.midpoint);
    if (!cell ||
        !(probe.thickness + measurement.tolerance < static_cast<double>(kMinCellsAcross) * cell->size))
      return std::nullopt;
    return cell;
  });
}

std::vector<ThinFeatureGroup> classifyThinFeatures(const ThinFeatureMeasurement& measurement,
                                                   const VoxelGrid& grid) {
  const double dx = grid.dx;
  const std::array<int64_t, 3> dims{grid.nx, grid.ny, grid.nz};
  if (!(dx > 0) || dims[0] <= 0 || dims[1] <= 0 || dims[2] <= 0 ||
      grid.solid.size() != static_cast<std::size_t>(dims[0] * dims[1] * dims[2]))
    return {};
  const ThinFeatureCellLookup lookup =
      [&grid, dx, dims](const std::array<double, 3>& p) -> std::optional<ThinFeatureCell> {
    std::array<int64_t, 3> ijk{};
    for (std::size_t a = 0; a < 3; ++a) {
      const double f = (p[a] - grid.origin[a]) / dx;
      // A point on the grid's outer face (to rounding) belongs to the boundary cell.
      if (!(f >= -1e-9 && f <= static_cast<double>(dims[a]) + 1e-9)) return std::nullopt;
      ijk[a] = std::clamp(static_cast<int64_t>(std::floor(f)), int64_t{0}, dims[a] - 1);
    }
    const std::size_t idx = static_cast<std::size_t>(ijk[0] + dims[0] * (ijk[1] + dims[1] * ijk[2]));
    return ThinFeatureCell{dx, grid.solid[idx] != 0};
  };
  return classifyThinFeatures(measurement, lookup);
}


// ---- Warning text (2C.2; one formatter, 2C.5b) -----------------------------------------------
// snprintf in the "C" locale the engine runs in. %g picks fixed notation exactly when the
// decimal exponent X of the value rounded to P significant figures satisfies -4 <= X < P, and
// then prints those P digits with trailing zeros removed. Outside that range it would print an
// exponent; there the same rounded digits ("%.*e" rounds to the same P figures) are placed in
// fixed notation instead, so a coordinate residue of 1e-17 mm reads 0.00000000000000001 and a
// 12345.6 mm coordinate reads 12350, never 1e-17 or 1.235e+04.
std::string thinFeatureMmText(double metres, int sigFigs) {
  const int p = std::max(1, sigFigs);
  const double mm = metres * 1e3 + 0.0;  // + 0.0 folds -0 onto 0
  char buf[48];
  std::snprintf(buf, sizeof buf, "%.*g", p, mm);
  if (!std::isfinite(mm) || std::strpbrk(buf, "eE") == nullptr) return buf;
  // "-d.ddde+XX": the sign, P digits and X, as %g rounded them.
  char sci[64];
  std::snprintf(sci, sizeof sci, "%.*e", p - 1, mm);
  const char* c = sci;
  std::string out;
  if (*c == '-') {
    out = "-";
    ++c;
  }
  std::string digits;
  for (; *c != '\0' && *c != 'e' && *c != 'E'; ++c)
    if (*c >= '0' && *c <= '9') digits.push_back(*c);
  const long x = (*c == '\0') ? 0 : std::strtol(c + 1, nullptr, 10);
  while (digits.size() > 1 && digits.back() == '0') digits.pop_back();
  if (x >= 0) {
    const std::size_t intDigits = static_cast<std::size_t>(x) + 1;
    if (digits.size() <= intDigits) {
      out += digits + std::string(intDigits - digits.size(), '0');
    } else {
      out += digits.substr(0, intDigits) + "." + digits.substr(intDigits);
    }
  } else {
    out += "0." + std::string(static_cast<std::size_t>(-x - 1), '0') + digits;
  }
  return out;
}

std::string thinFeatureLocationText(const std::array<double, 3>& p) {
  return "(" + thinFeatureMmText(p[0], 4) + ", " + thinFeatureMmText(p[1], 4) + ", " +
         thinFeatureMmText(p[2], 4) + ") mm";
}

namespace {

std::string mmText(double metres, int sigFigs) { return thinFeatureMmText(metres, sigFigs); }
std::string locationText(const std::array<double, 3>& p) { return thinFeatureLocationText(p); }

const char* kindWord(ThinFeatureKind k) { return k == ThinFeatureKind::Wall ? "wall" : "gap"; }

/// Mesh bounding-box extents exactly as voxelize() derives them (float coordinates widened).
std::array<double, 3> meshExtents(const cryo::TriangleMesh& mesh) {
  std::array<double, 3> lo{kInf, kInf, kInf}, hi{-kInf, -kInf, -kInf};
  for (std::size_t i = 0; i + 3 <= mesh.positions.size(); i += 3)
    for (std::size_t a = 0; a < 3; ++a) {
      const double v = static_cast<double>(mesh.positions[i + a]);
      lo[a] = std::min(lo[a], v);
      hi[a] = std::max(hi[a], v);
    }
  std::array<double, 3> ext{};
  for (std::size_t a = 0; a < 3; ++a) ext[a] = hi[a] >= lo[a] ? hi[a] - lo[a] : 0.0;
  return ext;
}

/// One warning for the thinnest of `groups` (all Lost or all Unresolved, thinnest first).
cryo::SimWarning uniformWarning(const cryo::PlateSimInput& input,
                                const std::vector<const ThinFeatureGroup*>& groups, bool lost) {
  const ThinFeatureGroup& g = *groups.front();
  const std::string kind = kindWord(g.kind);
  const std::string h = mmText(g.cellSize, 3);
  const std::string rec = mmText(g.recommendedCellSize, 3);
  std::string msg;
  if (lost) {
    msg = "Thin " + kind + " lost by the voxel grid: a " + mmText(g.thickness, 3) + " mm " + kind +
          " at " + locationText(g.location) +
          (g.kind == ThinFeatureKind::Wall ? " is mostly missing from the voxel grid" : " is mostly filled solid") +
          " at a voxel size of " + h + " mm.";
  } else {
    msg = "Thin " + kind + " under-resolved: a " + mmText(g.thickness, 3) + " mm " + kind + " at " +
          locationText(g.location) + " spans fewer than " + std::to_string(kMinCellsAcross) +
          " voxels at a voxel size of " + h + " mm.";
  }
  msg += " A voxel size of " + rec + " mm or finer resolves it (" +
         std::to_string(kMinCellsAcross) + " cells across).";
  const std::size_t others = groups.size() - 1;
  if (others > 0)
    msg += " " + std::to_string(others) + (others == 1 ? " other thin feature is" : " other thin features are") +
           (lost ? " also lost" : " also under-resolved") + "; the same voxel size resolves " +
           (others == 1 ? "it." : "them.");
  const int64_t cap = input.maxTotalCells.value_or(MAX_STRUCTURAL_CELLS);
  const VoxelGridEstimate est = voxelGridEstimate(meshExtents(input.mesh), g.recommendedCellSize);
  if (g.recommendedCellSize > 0 && est.total > cap) {
    // voxelGridEstimate saturates at MAX_STRUCTURAL_CELLS + 1: that value is a sentinel, not a
    // count, so the text never prints it.
    // Past the structural limit is past every cap, so that sentence names no cap (2C.5b, [F]
    // ruling 18: the cap there was redundant).
    if (est.total > MAX_STRUCTURAL_CELLS)
      msg += " That voxel size needs more grid cells than the solver supports.";
    else
      msg += " That voxel size needs " + std::to_string(est.total) +
             " grid cells, over the total cell cap of " + std::to_string(cap) + ".";
    // An offer, not a guarantee: Adaptive has its own refinement passes and cell limits.
    if (!adaptivePlateCapabilityIssue(input))
      msg += " Adaptive meshing with a minimum cell size of " + rec + " mm refines only near the feature.";
  }
  return {lost ? kThinFeatureLostCode : kThinFeatureUnresolvedCode, cryo::WarningSeverity::Warning,
          std::move(msg)};
}

}  // namespace

std::vector<cryo::SimWarning> uniformThinFeatureWarnings(const cryo::PlateSimInput& input,
                                                         const ThinFeatureMeasurement& measurement,
                                                         const std::vector<ThinFeatureGroup>& groups) {
  std::vector<cryo::SimWarning> out;
  if (measurement.skipped) {
    out.push_back({kThinFeatureCheckSkippedCode, cryo::WarningSeverity::Info,
                   "Thin-feature check skipped: the mesh needs more than " +
                       std::to_string(measurement.triangleTests) +
                       " ray-triangle tests. Walls, fins and gaps under " +
                       std::to_string(kMinCellsAcross) + " voxels across are not reported."});
    return out;
  }
  std::vector<const ThinFeatureGroup*> lost, unresolved;
  for (const ThinFeatureGroup& g : groups) (g.lost ? lost : unresolved).push_back(&g);
  if (!lost.empty()) out.push_back(uniformWarning(input, lost, true));
  if (!unresolved.empty()) out.push_back(uniformWarning(input, unresolved, false));
  return out;
}

}  // namespace cryo::plate
