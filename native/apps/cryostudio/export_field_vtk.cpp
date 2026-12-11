// export_field_vtk.cpp — see export_field_vtk.hpp (E17 1C.4).
#include "export_field_vtk.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <vector>

#include "build_info.hpp"
#include "cryo/adaptive_field.hpp"
#include "cryo/app/units.hpp"

namespace cryostudio {
namespace {

/// Token after the input hash in line 2; ties the file's units to its stamp.
constexpr const char* kUnitsToken = "units=m,C";
/// Token at the end of line 2 of a result whose inputs changed since the run ([F] ruling 33).
constexpr const char* kNotCurrentToken = "inputs_current=false";
/// VTK readers take at most 256 characters of title.
constexpr std::size_t kMaxTitleBytes = 255;

// Big-endian, from the bit pattern, by shifts: the same bytes on any host.
void putU32(std::string& out, std::uint32_t v) {
  for (int shift = 24; shift >= 0; shift -= 8)
    out.push_back(static_cast<char>(static_cast<unsigned char>((v >> shift) & 0xFFu)));
}

void putU64(std::string& out, std::uint64_t v) {
  for (int shift = 56; shift >= 0; shift -= 8)
    out.push_back(static_cast<char>(static_cast<unsigned char>((v >> shift) & 0xFFu)));
}

void putI32(std::string& out, std::int32_t v) {
  std::uint32_t bits = 0;
  std::memcpy(&bits, &v, sizeof bits);
  putU32(out, bits);
}

void putF32(std::string& out, float v) {
  if (v != v) v = std::numeric_limits<float>::quiet_NaN();  // one NaN spelling, whatever the solver wrote
  std::uint32_t bits = 0;
  static_assert(sizeof bits == sizeof v, "float is 32 bits");
  std::memcpy(&bits, &v, sizeof bits);
  putU32(out, bits);
}

void putF64(std::string& out, double v) {
  if (v != v) v = std::numeric_limits<double>::quiet_NaN();
  std::uint64_t bits = 0;
  static_assert(sizeof bits == sizeof v, "double is 64 bits");
  std::memcpy(&bits, &v, sizeof bits);
  putU64(out, bits);
}

/// %.17g of a double; the app never calls setlocale, so the decimal mark is '.'.
std::string number17(double v) {
  char buffer[40] = {0};
  std::snprintf(buffer, sizeof buffer, "%.17g", v);
  return buffer;
}

/// Lines 1 to 3, the title from fieldVtkTitle with the build's releaseLine().
std::string header(const ExportStamp& stamp) {
  return "# vtk DataFile Version 3.0\n" + fieldVtkTitle(releaseLine(), stamp) + "\nBINARY\n";
}

}  // namespace

std::string fieldVtkTitle(const std::string& releaseLine, const ExportStamp& stamp) {
  std::string tail = " " + stamp.inputHash + " " + kUnitsToken;
  if (!stamp.inputsCurrent) tail += std::string(" ") + kNotCurrentToken;
  // Only the release line gives way: the hash, the units token and the inputs_current token stay
  // whole. A hash so long that even an empty release line leaves no room keeps the plain cut.
  if (tail.size() > kMaxTitleBytes) {
    std::string title = releaseLine + tail;
    title.resize(kMaxTitleBytes);
    return title;
  }
  return releaseLine.substr(0, kMaxTitleBytes - tail.size()) + tail;
}

std::optional<std::string> uniformFieldVtk(const cryo::PlateSimResult& result,
                                           const ExportStamp& stamp) {
  const cryo::VoxelGridInfo& g = result.grid;
  if (g.nx <= 0 || g.ny <= 0 || g.nz <= 0) return std::nullopt;
  const std::uint64_t cells = static_cast<std::uint64_t>(g.nx) * static_cast<std::uint64_t>(g.ny) *
                              static_cast<std::uint64_t>(g.nz);
  if (result.T.size() != cells || result.solid.size() != cells) return std::nullopt;

  std::string out = header(stamp);
  out.reserve(out.size() + 256 + static_cast<std::size_t>(cells) * 5);
  out += "DATASET STRUCTURED_POINTS\n";
  out += "DIMENSIONS " + std::to_string(static_cast<long long>(g.nx) + 1) + " " +
         std::to_string(static_cast<long long>(g.ny) + 1) + " " +
         std::to_string(static_cast<long long>(g.nz) + 1) + "\n";
  out += "ORIGIN " + number17(g.origin[0]) + " " + number17(g.origin[1]) + " " +
         number17(g.origin[2]) + "\n";
  out += "SPACING " + number17(g.dx) + " " + number17(g.dx) + " " + number17(g.dx) + "\n";
  out += "CELL_DATA " + std::to_string(cells) + "\n";
  out += "SCALARS T_C float 1\nLOOKUP_TABLE default\n";
  for (std::size_t i = 0; i < static_cast<std::size_t>(cells); ++i) {
    // A fixed quiet NaN for a void cell: the bytes do not depend on how the solver spelled its NaN.
    putF32(out, result.solid[i] == 1
                    ? static_cast<float>(cryo::app::toC(static_cast<double>(result.T[i])))
                    : std::numeric_limits<float>::quiet_NaN());
  }
  out += "\n";
  out += "SCALARS solid unsigned_char 1\nLOOKUP_TABLE default\n";
  for (std::size_t i = 0; i < static_cast<std::size_t>(cells); ++i)
    out.push_back(static_cast<char>(static_cast<unsigned char>(result.solid[i])));
  out += "\n";
  return out;
}

std::optional<std::string> adaptiveFieldVtk(const cryo::PlateSimResult& result,
                                            const ExportStamp& stamp) {
  if (!result.adaptive) return std::nullopt;
  std::vector<const cryo::AdaptivePlateCell*> kept;
  kept.reserve(result.adaptive->cells.size());
  bool allHaveFlux = true;
  for (const cryo::AdaptivePlateCell& cell : result.adaptive->cells) {
    if (cell.excluded) continue;
    kept.push_back(&cell);
    if (!cell.heatFlux) allHaveFlux = false;
  }
  const std::size_t n = kept.size();

  std::string out = header(stamp);
  out.reserve(out.size() + 256 + n * (8 * 24 + 9 * 4 + 4 + 8 + 1 + 24));
  out += "DATASET UNSTRUCTURED_GRID\n";
  out += "POINTS " + std::to_string(8 * static_cast<std::uint64_t>(n)) + " double\n";
  for (const cryo::AdaptivePlateCell* cell : kept) {
    const auto& lo = cell->min;
    const auto& hi = cell->max;
    // VTK_VOXEL corner order: x fastest, then y, then z.
    for (int corner = 0; corner < 8; ++corner) {
      putF64(out, (corner & 1) ? hi[0] : lo[0]);
      putF64(out, (corner & 2) ? hi[1] : lo[1]);
      putF64(out, (corner & 4) ? hi[2] : lo[2]);
    }
  }
  out += "\n";
  out += "CELLS " + std::to_string(n) + " " + std::to_string(9 * static_cast<std::uint64_t>(n)) +
         "\n";
  for (std::size_t c = 0; c < n; ++c) {
    putI32(out, 8);
    for (std::size_t k = 0; k < 8; ++k) putI32(out, static_cast<std::int32_t>(8 * c + k));
  }
  out += "\n";
  out += "CELL_TYPES " + std::to_string(n) + "\n";
  for (std::size_t c = 0; c < n; ++c) putI32(out, 11);  // VTK_VOXEL
  out += "\n";
  out += "CELL_DATA " + std::to_string(n) + "\n";
  out += "SCALARS T_C double 1\nLOOKUP_TABLE default\n";
  for (const cryo::AdaptivePlateCell* cell : kept) putF64(out, cryo::app::toC(cell->temperature));
  out += "\n";
  out += "SCALARS is_body unsigned_char 1\nLOOKUP_TABLE default\n";
  for (const cryo::AdaptivePlateCell* cell : kept) out.push_back(cell->bodyId.empty() ? '\0' : '\1');
  out += "\n";
  if (allHaveFlux && n > 0) {
    out += "VECTORS heat_flux_W_per_cm2 double\n";
    for (const cryo::AdaptivePlateCell* cell : kept) {
      for (double component : *cell->heatFlux) putF64(out, component / 1e4);
    }
    out += "\n";
  }
  return out;
}

std::optional<std::string> temperatureFieldVtk(const cryo::PlateSimResult& result,
                                               const ExportStamp& stamp) {
  return result.adaptive ? adaptiveFieldVtk(result, stamp) : uniformFieldVtk(result, stamp);
}

}  // namespace cryostudio
