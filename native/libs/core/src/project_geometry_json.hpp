#pragma once
#include <cmath>
#include <limits>
#include <string>
#include <nlohmann/json.hpp>
#include "cryo/project_geometry.hpp"
#include "cryo/types.hpp"
namespace cryo {
// Shared by desktop project adoption and standalone design lowering. Never trusts embedded
// counts, numeric conversions, or source filenames to authorize geometry associations.
inline bool readProjectGeometryMesh(const nlohmann::ordered_json& raw, TriangleMesh& mesh,
                                    bool& imported, std::string& error) {
  if (!raw.is_object() || raw.value("version", nlohmann::ordered_json()) != 1 ||
      !raw.contains("positions") || !raw["positions"].is_array() ||
      !raw.contains("imported") || !raw["imported"].is_boolean()) {
    error = "Unsupported or malformed embedded project geometry."; return false;
  }
  const auto& coordinates = raw["positions"];
  if (coordinates.empty() || coordinates.size() % 9 != 0 ||
      coordinates.size() / 9 > kMaxProjectGeometryTriangles) {
    error = "Embedded geometry has invalid triangle data or exceeds 2,000,000 triangles."; return false;
  }
  mesh.positions.reserve(coordinates.size());
  for (const auto& coordinate : coordinates) {
    if (!coordinate.is_number()) { error = "Embedded geometry coordinate is not numeric."; return false; }
    const double value = coordinate.get<double>();
    if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max()) {
      error = "Embedded geometry coordinate is not finite f32 data."; return false;
    }
    mesh.positions.push_back(static_cast<float>(value));
  }
  imported = raw["imported"].get<bool>();
  return true;
}
}  // namespace cryo
