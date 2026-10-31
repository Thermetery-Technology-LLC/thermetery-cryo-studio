#include "cryo/app/plate_field_view.hpp"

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
