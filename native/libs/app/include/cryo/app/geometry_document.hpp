#pragma once

#include <cstddef>
#include <string>
#include <vector>
#include "cryo/types.hpp"
#include "cryo/project_geometry.hpp"

namespace cryo::app {

// Native project geometry is SI triangle data, independent of the original STL path.
// Limits protect allocations at the file boundary, not the solver's modelling domain.
inline constexpr std::size_t kMaxGeometryTriangles = kMaxProjectGeometryTriangles;
inline constexpr std::size_t kMaxGeometryFileBytes = kMaxProjectGeometryFileBytes;

struct GeometryUnresolvedBinding {
  std::string bodyId;  // empty = visibility of an old component
  std::string fingerprint;
  std::string reason;
};

bool validProjectMesh(const TriangleMesh& mesh, std::string& error);
std::string geometryFingerprint(const TriangleMesh& mesh);
// For every old component returns its unique exact match, or -1. Compares canonical
// coordinates as well as fingerprints; hashes never authorize a binding on their own.
std::vector<int> matchGeometryComponents(const std::vector<TriangleMesh>& oldBodies,
                                         const std::vector<TriangleMesh>& newBodies);

}  // namespace cryo::app
