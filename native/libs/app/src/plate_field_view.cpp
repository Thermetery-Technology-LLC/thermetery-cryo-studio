#include "cryo/app/plate_field_view.hpp"

#include <algorithm>
#include <numeric>
#include <cmath>
#include <limits>
#include <new>
#include <stdexcept>
#include <utility>

namespace cryo::app {
namespace {
bool finite(const std::array<double, 3>& p) {
  return std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]);
}

class UniformFieldView final : public PlateFieldView {
 public:
  UniformFieldView(std::shared_ptr<const cryo::PlateSimResult> result,
                   PlateFieldIdentity id, std::vector<uint8_t> excluded)
      : result_(std::move(result)), id_(std::move(id)), excluded_(std::move(excluded)) {}
  const PlateFieldIdentity& identity() const noexcept override { return id_; }
  PlateFieldSample probe(const PlatePhysicalProbe& request) const override {
    if (!finite(request.position)) return {};
    const auto& g = result_->grid;
    const std::array<int, 3> dims{g.nx, g.ny, g.nz};
    std::array<size_t, 3> cell{};
    for (size_t a = 0; a < 3; ++a) {
      const double p = request.position[a];
      const double lo = g.origin[a];
      const double hi = lo + dims[a] * g.dx;
      const bool positive = request.side[a] == PlateProbeSide::Positive;
      if (positive ? (p < lo || p >= hi) : (p <= lo || p > hi))
        return {PlateFieldValidity::Outside, std::nullopt};
      // Compare actual world faces rather than floor((p-origin)/dx), which
      // can round a representable contact face onto the wrong side.
      int left = 0, right = dims[a];
      while (left + 1 < right) {
        const int mid = left + (right - left) / 2;
        const double face = lo + mid * g.dx;
        if (positive ? p >= face : p > face) left = mid;
        else right = mid;
      }
      cell[a] = static_cast<size_t>(left);
    }
    const size_t idx = cell[0] + static_cast<size_t>(g.nx) *
                                   (cell[1] + static_cast<size_t>(g.ny) * cell[2]);
    if (!excluded_.empty() && excluded_[idx]) return {PlateFieldValidity::Excluded, std::nullopt};
    if (!result_->solid[idx]) return {PlateFieldValidity::Void, std::nullopt};
    const double t = result_->T[idx];
    if (!std::isfinite(t)) return {};
    return {PlateFieldValidity::Valid, t};
  }
 private:
  std::shared_ptr<const cryo::PlateSimResult> result_;
  PlateFieldIdentity id_;
  std::vector<uint8_t> excluded_;
};
} // namespace

UniformFieldViewBuild makeUniformPlateFieldView(std::shared_ptr<const cryo::PlateSimResult> r,
                                               PlateFieldIdentity id,
                                               std::vector<uint8_t> excluded) {
  if (!r) return {{}, UniformFieldError::MissingResult};
  if (!r->ok) return {{}, UniformFieldError::IncompleteResult};
  if (r->adaptive) return {{}, UniformFieldError::InvalidStorage};
  if (id.method != PlateFieldMethod::Uniform || id.physicalRevision.empty() ||
      id.topology.empty() || id.field.empty() || id.run.empty())
    return {{}, UniformFieldError::InvalidIdentity};
  const auto& g = r->grid;
  if (g.nx <= 0 || g.ny <= 0 || g.nz <= 0 || !std::isfinite(g.dx) || g.dx <= 0 || !finite(g.origin))
    return {{}, UniformFieldError::InvalidGrid};
  size_t count = 1;
  const std::array<int, 3> dims{g.nx, g.ny, g.nz};
  for (size_t a = 0; a < 3; ++a) {
    if (static_cast<size_t>(dims[a]) > std::numeric_limits<size_t>::max() / count)
      return {{}, UniformFieldError::InvalidGrid};
    count *= static_cast<size_t>(dims[a]);
    const double end = g.origin[a] + dims[a] * g.dx;
    // Reject collapsed floating-point faces as well as nonfinite bounds.
    if (!std::isfinite(end) || !(g.origin[a] + g.dx > g.origin[a]) ||
        !(end > g.origin[a] + (dims[a] - 1) * g.dx))
      return {{}, UniformFieldError::InvalidGrid};
  }
  if (r->solid.size() != count || r->T.size() != count || (!excluded.empty() && excluded.size() != count))
    return {{}, UniformFieldError::InvalidStorage};
  // Endpoint spacing alone misses an interior collapse when dx is close to the
  // local ULP (rounding can alternate wide and zero-width cells). Check every
  // physical face, after storage validation bounds the work to an actual field.
  for (size_t a = 0; a < 3; ++a) {
    double previous = g.origin[a];
    for (size_t face = 1; face <= static_cast<size_t>(dims[a]); ++face) {
      const double current = g.origin[a] + static_cast<double>(face) * g.dx;
      if (!(current > previous)) return {{}, UniformFieldError::InvalidGrid};
      previous = current;
    }
  }
  for (size_t i = 0; i < count; ++i)
    if (r->solid[i] > 1 || (!excluded.empty() && excluded[i] > 1))
      return {{}, UniformFieldError::InvalidStorage};
  return {std::make_shared<UniformFieldView>(std::move(r), std::move(id), std::move(excluded)),
          UniformFieldError::None};
}

PlateSectionRaster PlateFieldView::section(const PlatePhysicalSection& s, size_t maxSamples,
                                         const std::function<bool()>& cancelled) const {
  PlateSectionRaster out;
  out.identity = identity();
  out.section = s;
  if (!s.width || !s.height || !finite(s.origin) || !finite(s.spanU) || !finite(s.spanV)) return out;
  if (s.width > maxSamples / s.height) {
    out.status = PlateRasterStatus::BudgetExceeded;
    return out;
  }
  // Reject zero-area or numerically unrepresentable planes.
  const std::array<double, 3> cross{
      s.spanU[1]*s.spanV[2] - s.spanU[2]*s.spanV[1],
      s.spanU[2]*s.spanV[0] - s.spanU[0]*s.spanV[2],
      s.spanU[0]*s.spanV[1] - s.spanU[1]*s.spanV[0]};
  if (!finite(cross) || (cross[0] == 0 && cross[1] == 0 && cross[2] == 0)) return out;
  for (size_t a = 0; a < 3; ++a)
    if (!std::isfinite(s.origin[a] + s.spanU[a]) || !std::isfinite(s.origin[a] + s.spanV[a]) ||
        !std::isfinite(s.origin[a] + s.spanU[a] + s.spanV[a])) return out;
  if (cancelled && cancelled()) { out.status = PlateRasterStatus::Cancelled; return out; }
  try {
    std::vector<PlateFieldSample> samples;
    samples.reserve(s.width * s.height);
    for (size_t j = 0; j < s.height; ++j) {
      for (size_t i = 0; i < s.width; ++i) {
        if (cancelled && cancelled()) { out.status = PlateRasterStatus::Cancelled; return out; }
        PlatePhysicalProbe p;
        p.side = s.side;
        const double u = (static_cast<double>(i) + 0.5) / static_cast<double>(s.width);
        const double v = (static_cast<double>(j) + 0.5) / static_cast<double>(s.height);
        for (size_t a = 0; a < 3; ++a) p.position[a] = s.origin[a] + u*s.spanU[a] + v*s.spanV[a];
        samples.push_back(probe(p));
      }
    }
    out.samples = std::move(samples);
    out.status = PlateRasterStatus::Complete;
  } catch (const std::bad_alloc&) { out.status = PlateRasterStatus::AllocationFailed; }
    catch (const std::length_error&) { out.status = PlateRasterStatus::AllocationFailed; }
  return out;
}
} // namespace cryo::app

namespace cryo::app {
namespace {
using Point3 = std::array<double, 3>;
bool inBox(const PlatePhysicalProbe& p, const Point3& lo, const Point3& hi) {
  for (size_t a = 0; a < 3; ++a) {
    const double v = p.position[a];
    if (p.side[a] == PlateProbeSide::Positive ? (v < lo[a] || v >= hi[a])
                                             : (v <= lo[a] || v > hi[a])) return false;
  }
  return true;
}
bool validBox(const Point3& lo, const Point3& hi) {
  if (!finite(lo) || !finite(hi)) return false;
  for (size_t a = 0; a < 3; ++a)
    if (!(hi[a] > lo[a]) || !std::isfinite(hi[a] - lo[a])) return false;
  return true;
}
class AdaptiveFieldView final : public PlateFieldView {
  struct Node {
    Point3 lo{}, hi{};
    size_t begin{0}, end{0}, left{0}, right{0};
  };
 public:
  AdaptiveFieldView(std::shared_ptr<const cryo::PlateSimResult> r, PlateFieldIdentity id)
      : result_(std::move(r)), id_(std::move(id)) {
    const auto& f = *result_->adaptive;
    order_.resize(f.cells.size());
    std::iota(order_.begin(), order_.end(), size_t{0});
    nodes_.reserve(f.cells.size() * 2);
    if (!order_.empty()) build(0, order_.size());
    contacts_.resize(f.cells.size());
    observations_.reserve(f.patches.size());
    for (size_t i = 0; i < f.patches.size(); ++i) {
      const auto& p = f.patches[i];
      observations_.push_back({p.min, p.max, p.axis, p.direction, p.area, p.traceA, p.traceB,
                               p.heatRateA, p.heatRateB, p.kind, p.entityId, p.exchangeArea});
      if (p.kind == cryo::AdaptivePatchKind::Contact) {
        contacts_[p.a].push_back(i);
        if (p.b >= 0) contacts_[static_cast<size_t>(p.b)].push_back(i);
      }
    }
  }
  const PlateFieldIdentity& identity() const noexcept override { return id_; }
  const std::vector<PlatePhysicalPatchObservation>& patches() const override { return observations_; }
  PlateFieldSample probe(const PlatePhysicalProbe& request) const override {
    if (!finite(request.position)) return {};
    const auto& f = *result_->adaptive;
    if (!inBox(request, f.domainMin, f.domainMax))
      return {PlateFieldValidity::Outside, std::nullopt};
    size_t found = 0, count = 0;
    if (!nodes_.empty()) locate(0, request, found, count);
    if (count == 0) return {PlateFieldValidity::Void, std::nullopt};
    if (count != 1) return {}; // overlapping corrupt leaves must not choose an arbitrary value
    const auto& c = f.cells[found];
    if (c.excluded) return {PlateFieldValidity::Excluded, std::nullopt};
    double temperature = c.temperature;
    std::optional<double> trace;
    for (const auto id : contacts_[found]) {
      const auto& patch = f.patches[id];
      if (request.position[patch.axis] != patch.min[patch.axis]) continue;
      bool inside = true;
      for (size_t a = 0; a < 3; ++a) if (a != patch.axis) {
        const double v = request.position[a];
        if (request.side[a] == PlateProbeSide::Positive
                ? (v < patch.min[a] || v >= patch.max[a])
                : (v <= patch.min[a] || v > patch.max[a])) inside = false;
      }
      if (!inside) continue;
      const double value = patch.a == found ? patch.traceA : patch.traceB;
      if (trace && *trace != value) return {}; // intersecting incompatible traces are undefined
      trace = value;
    }
    if (trace) temperature = *trace;
    if (!std::isfinite(temperature)) return {};
    PlateFieldSample sample{PlateFieldValidity::Valid, temperature};
    if (c.heatFlux && finite(*c.heatFlux)) sample.heatFlux = c.heatFlux;
    sample.bodyId = c.bodyId;
    return sample;
  }
 private:
  size_t build(size_t begin, size_t end) {
    const auto& cells = result_->adaptive->cells;
    Node node;
    node.begin = begin; node.end = end;
    node.lo = cells[order_[begin]].min; node.hi = cells[order_[begin]].max;
    for (size_t i = begin + 1; i < end; ++i) for (size_t a = 0; a < 3; ++a) {
      node.lo[a] = std::min(node.lo[a], cells[order_[i]].min[a]);
      node.hi[a] = std::max(node.hi[a], cells[order_[i]].max[a]);
    }
    const size_t id = nodes_.size(); nodes_.push_back(node);
    if (end - begin > 8) {
      size_t axis = 0;
      for (size_t a = 1; a < 3; ++a)
        if (node.hi[a] - node.lo[a] > node.hi[axis] - node.lo[axis]) axis = a;
      const size_t mid = begin + (end - begin) / 2;
      std::nth_element(order_.begin() + static_cast<ptrdiff_t>(begin),
                       order_.begin() + static_cast<ptrdiff_t>(mid),
                       order_.begin() + static_cast<ptrdiff_t>(end), [&](size_t a, size_t b) {
        const double x = cells[a].min[axis] + (cells[a].max[axis] - cells[a].min[axis]) * 0.5;
        const double y = cells[b].min[axis] + (cells[b].max[axis] - cells[b].min[axis]) * 0.5;
        return x == y ? a < b : x < y;
      });
      nodes_[id].left = build(begin, mid);
      nodes_[id].right = build(mid, end);
    }
    return id;
  }
  void locate(size_t id, const PlatePhysicalProbe& p, size_t& found, size_t& count) const {
    const auto& n = nodes_[id];
    if (count > 1 || !inBox(p, n.lo, n.hi)) return;
    if (n.left || n.right) { locate(n.left, p, found, count); locate(n.right, p, found, count); return; }
    const auto& cells = result_->adaptive->cells;
    for (size_t i = n.begin; i < n.end; ++i) {
      const auto j = order_[i];
      if (inBox(p, cells[j].min, cells[j].max)) { found = j; if (++count > 1) return; }
    }
  }
  std::shared_ptr<const cryo::PlateSimResult> result_;
  PlateFieldIdentity id_;
  std::vector<size_t> order_;
  std::vector<Node> nodes_;
  std::vector<std::vector<size_t>> contacts_;
  std::vector<PlatePhysicalPatchObservation> observations_;
};
} // namespace

AdaptiveFieldViewBuild makeAdaptivePlateFieldView(std::shared_ptr<const cryo::PlateSimResult> r,
                                                  PlateFieldIdentity id) {
  if (!r) return {{}, AdaptiveFieldError::MissingResult};
  if (!r->ok) return {{}, AdaptiveFieldError::IncompleteResult};
  if (!r->adaptive) return {{}, AdaptiveFieldError::MissingField};
  const auto& f = *r->adaptive;
  if (f.cells.empty() || !r->T.empty() || !r->solid.empty()) return {{}, AdaptiveFieldError::InvalidStorage};
  if (id.method != PlateFieldMethod::Adaptive || id.physicalRevision.empty() || id.run.empty() ||
      id.field.empty() || id.topology.empty() || id.topology != f.meshFingerprint)
    return {{}, AdaptiveFieldError::InvalidIdentity};
  if (f.version != 1 || !validBox(f.domainMin, f.domainMax))
    return {{}, AdaptiveFieldError::InvalidGeometry};
  for (const auto& c : f.cells) {
    if (!validBox(c.min, c.max)) return {{}, AdaptiveFieldError::InvalidGeometry};
    for (size_t a = 0; a < 3; ++a)
      if (c.min[a] < f.domainMin[a] || c.max[a] > f.domainMax[a])
        return {{}, AdaptiveFieldError::InvalidGeometry};
  }
  for (const auto& p : f.patches) {
    if (p.a >= f.cells.size() || p.b < -1 ||
        (p.b >= 0 && static_cast<size_t>(p.b) >= f.cells.size()) || p.axis > 2 ||
        (p.direction != -1 && p.direction != 1) || !finite(p.min) || !finite(p.max) ||
        !(p.area > 0) || !std::isfinite(p.area) ||
        (p.exchangeArea && (!std::isfinite(*p.exchangeArea) || *p.exchangeArea < 0))) return {{}, AdaptiveFieldError::InvalidStorage};
    for (size_t a = 0; a < 3; ++a)
      if (a == p.axis ? p.min[a] != p.max[a] : !(p.max[a] > p.min[a]))
        return {{}, AdaptiveFieldError::InvalidGeometry};
    if (p.b >= 0 && static_cast<size_t>(p.b) == p.a)
      return {{}, AdaptiveFieldError::InvalidStorage};
    const auto& owner = f.cells[p.a];
    if (p.min[p.axis] != (p.direction > 0 ? owner.max[p.axis] : owner.min[p.axis]))
      return {{}, AdaptiveFieldError::InvalidGeometry};
    for (size_t a = 0; a < 3; ++a) if (a != p.axis)
      if (p.min[a] < owner.min[a] || p.max[a] > owner.max[a])
        return {{}, AdaptiveFieldError::InvalidGeometry};
    if (p.b >= 0) {
      const auto& neighbor = f.cells[static_cast<size_t>(p.b)];
      if (p.min[p.axis] != (p.direction > 0 ? neighbor.min[p.axis] : neighbor.max[p.axis]))
        return {{}, AdaptiveFieldError::InvalidGeometry};
      for (size_t a = 0; a < 3; ++a) if (a != p.axis)
        if (p.min[a] < neighbor.min[a] || p.max[a] > neighbor.max[a])
          return {{}, AdaptiveFieldError::InvalidGeometry};
    }
  }
  try { return {std::make_shared<AdaptiveFieldView>(std::move(r), std::move(id)), AdaptiveFieldError::None}; }
  catch (const std::bad_alloc&) { return {{}, AdaptiveFieldError::AllocationFailed}; }
  catch (const std::length_error&) { return {{}, AdaptiveFieldError::AllocationFailed}; }
}
} // namespace cryo::app
