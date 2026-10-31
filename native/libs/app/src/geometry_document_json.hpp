#pragma once
#include <cmath>
#include <limits>
#include <memory>
#include <nlohmann/json.hpp>
#include "cryo/app/app_state.hpp"
#include "project_geometry_json.hpp"

namespace cryo::app {
struct ParsedProjectGeometry {
  std::shared_ptr<const TriangleMesh> mesh;
  bool imported{false};
  std::string sourceName;
  std::vector<std::string> names;
  std::vector<GeometryUnresolvedBinding> unresolved;
};

inline bool parseProjectGeometry(const nlohmann::ordered_json& raw,
                                  ParsedProjectGeometry& result, std::string& error) {
  TriangleMesh mesh;
  if (!readProjectGeometryMesh(raw, mesh, result.imported, error)) return false;
  result.mesh = std::make_shared<const TriangleMesh>(std::move(mesh));
  if (raw.contains("sourceName") && raw["sourceName"].is_string())
    result.sourceName = raw["sourceName"].get<std::string>().substr(0, 4096);
  if (raw.contains("componentNames")) {
    if (!raw["componentNames"].is_array() || raw["componentNames"].size() > kMaxGeometryTriangles) {
      error = "Malformed embedded geometry component names."; return false;
    }
    for (const auto& name : raw["componentNames"])
      result.names.push_back(name.is_string() ? name.get<std::string>().substr(0, 256) : "");
  }
  if (raw.contains("unresolvedBindings")) {
    const auto& bindings = raw["unresolvedBindings"];
    if (!bindings.is_array() || bindings.size() > kMaxGeometryTriangles) {
      error = "Malformed embedded geometry binding review."; return false;
    }
    for (const auto& binding : bindings) {
      if (!binding.is_object() || !binding.contains("bodyId") || !binding["bodyId"].is_string() ||
          !binding.contains("fingerprint") || !binding["fingerprint"].is_string() ||
          !binding.contains("reason") || !binding["reason"].is_string()) {
        error = "Malformed embedded geometry binding review entry."; return false;
      }
      if (binding["bodyId"].get_ref<const std::string&>().size() > 4096) {
        error = "Geometry binding identifier exceeds 4096 bytes."; return false;
      }
      result.unresolved.push_back({binding["bodyId"].get<std::string>(),
          binding["fingerprint"].get<std::string>().substr(0, 256),
          binding["reason"].get<std::string>().substr(0, 1024)});
    }
  }
  return true;
}

inline nlohmann::ordered_json projectGeometryToJson(const PlateLabState& plate) {
  const auto& mesh = plate.rawImport ? plate.rawImport : plate.mesh;
  nlohmann::ordered_json raw = nlohmann::ordered_json::object();
  raw["version"] = 1;
  raw["imported"] = plate.rawImport != nullptr;
  raw["sourceName"] = plate.meshName.value_or("");
  raw["positions"] = mesh->positions;
  raw["componentNames"] = plate.geometryComponentNames;
  raw["unresolvedBindings"] = nlohmann::ordered_json::array();
  for (const auto& binding : plate.geometryUnresolvedBindings)
    raw["unresolvedBindings"].push_back({{"bodyId", binding.bodyId},
        {"fingerprint", binding.fingerprint}, {"reason", binding.reason}});
  return raw;
}
}  // namespace cryo::app
