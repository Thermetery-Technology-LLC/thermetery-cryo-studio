#include "cryo/app/geometry_document.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <map>
#include <sstream>

namespace cryo::app {
namespace {
using Triangle = std::array<uint32_t, 9>;
using Canonical = std::vector<Triangle>;

Canonical canonical(const TriangleMesh& mesh) {
  Canonical result;
  result.reserve(mesh.positions.size() / 9);
  for (std::size_t i = 0; i + 8 < mesh.positions.size(); i += 9) {
    std::array<std::array<uint32_t, 3>, 3> vertices{};
    for (std::size_t v = 0; v < 3; ++v)
      for (std::size_t a = 0; a < 3; ++a) {
        const float value = mesh.positions[i + v * 3 + a];
        vertices[v][a] = value == 0 ? 0 : std::bit_cast<uint32_t>(value);
      }
    std::sort(vertices.begin(), vertices.end());
    Triangle triangle{};
    for (std::size_t v = 0; v < 3; ++v)
      std::copy(vertices[v].begin(), vertices[v].end(), triangle.begin() + v * 3);
    result.push_back(triangle);
  }
  std::sort(result.begin(), result.end());
  return result;
}

std::string fingerprint(const Canonical& data) {
  uint64_t hash = 14695981039346656037ull;
  for (const auto& t : data) for (uint32_t value : t)
    for (unsigned shift = 0; shift < 32; shift += 8) {
      hash ^= (value >> shift) & 255u;
      hash *= 1099511628211ull;
    }
  std::ostringstream out;
  out << "mesh1-" << data.size() << '-' << std::hex << std::setfill('0') << std::setw(16) << hash;
  return out.str();
}
}  // namespace

bool validProjectMesh(const TriangleMesh& mesh, std::string& error) {
  if (mesh.positions.empty() || mesh.positions.size() % 9 != 0) {
    error = "Geometry must contain complete triangles.";
    return false;
  }
  if (mesh.positions.size() / 9 > kMaxGeometryTriangles) {
    error = "Geometry exceeds the project safety limit of 2,000,000 triangles.";
    return false;
  }
  for (float value : mesh.positions) if (!std::isfinite(value)) {
    error = "Geometry contains a non-finite coordinate.";
    return false;
  }
  error.clear();
  return true;
}

std::string geometryFingerprint(const TriangleMesh& mesh) { return fingerprint(canonical(mesh)); }

std::vector<int> matchGeometryComponents(const std::vector<TriangleMesh>& oldBodies,
                                         const std::vector<TriangleMesh>& newBodies) {
  std::vector<Canonical> oldCanonical, newCanonical;
  std::map<std::string, std::vector<std::size_t>> oldIndex, newIndex;
  for (std::size_t i = 0; i < oldBodies.size(); ++i) {
    oldCanonical.push_back(canonical(oldBodies[i]));
    oldIndex[fingerprint(oldCanonical.back())].push_back(i);
  }
  for (std::size_t i = 0; i < newBodies.size(); ++i) {
    newCanonical.push_back(canonical(newBodies[i]));
    newIndex[fingerprint(newCanonical.back())].push_back(i);
  }
  std::vector<int> result(oldBodies.size(), -1);
  for (const auto& [key, indices] : oldIndex) {
    const auto found = newIndex.find(key);
    if (indices.size() == 1 && found != newIndex.end() && found->second.size() == 1 &&
        oldCanonical[indices[0]] == newCanonical[found->second[0]])
      result[indices[0]] = static_cast<int>(found->second[0]);
  }
  return result;
}
}  // namespace cryo::app
