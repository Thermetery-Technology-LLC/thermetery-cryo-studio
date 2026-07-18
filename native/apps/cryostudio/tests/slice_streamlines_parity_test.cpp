// ============================================================================================
// slice_streamlines_parity_test.cpp — section-slice + streamlines CROSS-ENGINE byte-parity
// gate, NATIVE half (section-slice review math MINOR-3 / ui MINOR-2; the
// contactMaterials.parity.json pattern applied to the mirrored platelab presentation math).
//
// Reads the SHARED fixture (src/ui/platelab/sliceStreamlines.parity.json — generated from the
// web modules, the source of truth; the same file sliceStreamlines.parity.test.ts verifies),
// rebuilds the synthetic grid (f32 T, voids), runs extractPlateSlice and computeStreamlines,
// and compares EVERY number with EXACT equality — no tolerance anywhere. Slice values encode
// NaN as null. A one-sided arithmetic edit to either engine's twin fails that side's gate.
//
// The fixture path arrives via the CRYO_SLICE_PARITY_FIXTURE env var (the CRYO_VALIDATION_DIR
// convention), set by the ctest registration.
// ============================================================================================
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/types.hpp"
#include "ui/platelab/plate_viewport_model.hpp"
#include "ui/platelab/streamlines.hpp"

namespace {

int failures = 0;

void check(bool condition, const std::string& message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message.c_str());
  ++failures;
}

cryostudio::ui::SliceAxis axisFromString(const std::string& s) {
  if (s == "x") return cryostudio::ui::SliceAxis::X;
  if (s == "y") return cryostudio::ui::SliceAxis::Y;
  return cryostudio::ui::SliceAxis::Z;
}

std::string axisToString(cryostudio::ui::SliceAxis a) {
  return a == cryostudio::ui::SliceAxis::X ? "x" : a == cryostudio::ui::SliceAxis::Y ? "y" : "z";
}

}  // namespace

int main() {
  const char* fixturePath = std::getenv("CRYO_SLICE_PARITY_FIXTURE");
  check(fixturePath != nullptr && *fixturePath != '\0', "CRYO_SLICE_PARITY_FIXTURE env set");
  if (fixturePath == nullptr || *fixturePath == '\0') return 1;

  std::ifstream file(fixturePath, std::ios::binary);
  check(static_cast<bool>(file), std::string("fixture opens: ") + fixturePath);
  if (!file) return 1;
  const nlohmann::json fixture = nlohmann::json::parse(file, nullptr, false);
  check(!fixture.is_discarded(), "fixture parses as JSON");
  if (fixture.is_discarded()) return 1;

  // ---- rebuild the shared synthetic grid ------------------------------------------------------
  const auto& g = fixture.at("grid");
  cryo::VoxelGridInfo grid;
  grid.nx = g.at("nx").get<int>();
  grid.ny = g.at("ny").get<int>();
  grid.nz = g.at("nz").get<int>();
  grid.dx = g.at("dx").get<double>();
  grid.origin = {g.at("origin")[0].get<double>(), g.at("origin")[1].get<double>(),
                 g.at("origin")[2].get<double>()};
  const std::size_t n = static_cast<std::size_t>(grid.nx) * static_cast<std::size_t>(grid.ny) *
                        static_cast<std::size_t>(grid.nz);

  const auto& tArr = fixture.at("T");
  check(tArr.size() == n, "fixture T length == nx*ny*nz");
  std::vector<float> T(n);
  for (std::size_t i = 0; i < n; ++i) {
    const double v = tArr[i].get<double>();
    T[i] = static_cast<float>(v);
    // f32-exactness contract: a value that does not round-trip would desynchronize the engines
    // at load time rather than through an arithmetic divergence.
    check(static_cast<double>(T[i]) == v, "T[" + std::to_string(i) + "] is f32-exact");
  }
  std::vector<uint8_t> solid(n, 1);
  for (const auto& idx : fixture.at("voidIndices")) solid[idx.get<std::size_t>()] = 0;

  // ---- slice extraction cases -----------------------------------------------------------------
  for (const auto& c : fixture.at("slices")) {
    const auto axis = axisFromString(c.at("axis").get<std::string>());
    const int index = c.at("index").get<int>();
    const std::string where = "slice " + c.at("axis").get<std::string>() + "@" + std::to_string(index);
    const cryostudio::ui::PlateSliceData s =
        cryostudio::ui::extractPlateSlice(grid, solid, T, axis, index);
    const auto& e = c.at("expected");
    check(axisToString(s.axis) == e.at("axis").get<std::string>(), where + ": axis identity");
    check(s.index == e.at("index").get<int>(), where + ": index identity");
    check(s.worldPos == e.at("worldPos").get<double>(), where + ": worldPos exact");
    check(s.cols == e.at("cols").get<int>(), where + ": cols identity");
    check(s.rows == e.at("rows").get<int>(), where + ": rows identity");
    check(axisToString(s.colAxis) == e.at("colAxis").get<std::string>(), where + ": colAxis");
    check(axisToString(s.rowAxis) == e.at("rowAxis").get<std::string>(), where + ": rowAxis");
    check(s.colOrigin == e.at("colOrigin").get<double>(), where + ": colOrigin exact");
    check(s.rowOrigin == e.at("rowOrigin").get<double>(), where + ": rowOrigin exact");
    const auto& values = e.at("values");
    check(values.size() == s.values.size(), where + ": values length");
    const std::size_t vn = std::min<std::size_t>(values.size(), s.values.size());
    for (std::size_t i = 0; i < vn; ++i) {
      const bool ok = values[i].is_null()
                          ? std::isnan(s.values[i])
                          : static_cast<float>(values[i].get<double>()) == s.values[i];
      check(ok, where + ": values[" + std::to_string(i) + "] exact (null==NaN)");
    }
    const auto& range = e.at("range");
    if (range.is_null()) {
      check(!s.range.has_value(), where + ": range null identity");
    } else {
      check(s.range.has_value() && (*s.range)[0] == range[0].get<double>() &&
                (*s.range)[1] == range[1].get<double>(),
            where + ": range exact");
    }
  }

  // ---- streamline cases -----------------------------------------------------------------------
  for (const auto& c : fixture.at("streamlines")) {
    const auto axis = axisFromString(c.at("axis").get<std::string>());
    const int index = c.at("index").get<int>();
    const double dx = c.at("dx").get<double>();
    const double k = c.at("k").get<double>();
    const std::string where =
        "streamlines " + c.at("axis").get<std::string>() + "@" + std::to_string(index);
    const cryostudio::ui::PlateSliceData s =
        cryostudio::ui::extractPlateSlice(grid, solid, T, axis, index);
    const cryostudio::ui::StreamlineField f = cryostudio::ui::computeStreamlines(s, dx, k);
    const auto& e = c.at("expected");
    check(f.seedSpacing == e.at("seedSpacing").get<int>(), where + ": seedSpacing identity");
    const auto& magRange = e.at("magRange");
    if (magRange.is_null()) {
      check(!f.magRange.has_value(), where + ": magRange null identity");
    } else {
      check(f.magRange.has_value() && (*f.magRange)[0] == magRange[0].get<double>() &&
                (*f.magRange)[1] == magRange[1].get<double>(),
            where + ": magRange exact");
    }
    const auto& lines = e.at("lines");
    check(lines.size() == f.lines.size(), where + ": line count identity (" +
                                              std::to_string(f.lines.size()) + " vs " +
                                              std::to_string(lines.size()) + ")");
    const std::size_t ln = std::min<std::size_t>(lines.size(), f.lines.size());
    for (std::size_t i = 0; i < ln; ++i) {
      const std::string lw = where + " line " + std::to_string(i);
      check(f.lines[i].seedMag == lines[i].at("seedMag").get<double>(), lw + ": seedMag exact");
      const auto& pts = lines[i].at("points");
      check(pts.size() == f.lines[i].points.size(), lw + ": point count identity");
      const std::size_t pn = std::min<std::size_t>(pts.size(), f.lines[i].points.size());
      for (std::size_t p = 0; p < pn; ++p) {
        check(f.lines[i].points[p][0] == pts[p][0].get<double>() &&
                  f.lines[i].points[p][1] == pts[p][1].get<double>(),
              lw + ": point " + std::to_string(p) + " exact");
      }
    }
  }

  if (failures == 0) std::printf("slice_streamlines_parity: OK\n");
  return failures == 0 ? 0 : 1;
}
