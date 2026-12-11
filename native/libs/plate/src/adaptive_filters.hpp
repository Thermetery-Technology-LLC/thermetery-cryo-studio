#pragma once
// Test-only controls of the filtered predicates in adaptive_geometry.cpp (E17
// P5, [F] ruling 24, docs/design/e17-long-double-audit.md, Cost).
//
// The filters decide a geometric comparison in plain double when a derived
// error bound proves that the double-double evaluation decides it the same
// way, and fall back to double-double otherwise, so they change no output.
// They are always on. Nothing a user can set reaches this switch (no design
// field, CLI flag or UI): it exists so that a test can prepare the same
// geometry with the filters forced off and require identical results.
#include <array>
#include <cstddef>
#include <cstdint>

namespace cryo::plate::detail {

enum class FilterSite : std::size_t {
  TriangleBox,      // separating-axis triangle/box test (refinement, surface cells)
  RayBox,           // slab test of a ray against a BVH node or a triangle's bounds
  RayTriangle,      // one ray/triangle test of the inside/outside cast
  NearestPrune,     // nearest-normal search: is a BVH node beyond the best distance
  NearestOrder,     // nearest-normal search: which child is visited first
  NearestTriangle,  // nearest-normal search: a triangle that cannot change the result
  Count
};
constexpr std::size_t filterSiteCount = static_cast<std::size_t>(FilterSite::Count);

// How often each filter decided in double and how often it fell back to
// double-double, counted for the calling thread since its last reset.
struct FilterCounts {
  std::array<std::uint64_t, filterSiteCount> decided{};
  std::array<std::uint64_t, filterSiteCount> fellBack{};
};

// Process-wide; a preparation reads it once when it starts.
void setPredicateFiltersForTesting(bool enabled);
bool predicateFiltersEnabled();
FilterCounts predicateFilterCounts();
void resetPredicateFilterCounts();

}  // namespace cryo::plate::detail
