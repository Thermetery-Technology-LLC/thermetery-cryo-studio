// ============================================================================================
// export_field_vtk_test.cpp — E17 1C.4 acceptance test 7 (spec 1C): the legacy-VTK field writer.
//
// A 2x1x1 uniform result with one void voxel, and a one-cell adaptive result (plus an excluded
// cell). Pins the three header lines, the title (releaseLine(), the input hash, "units=m,C"),
// DIMENSIONS, the metre ORIGIN and SPACING as stored (%.17g), the big-endian float32 T_C with NaN
// for the void cell, the solid bytes, the adaptive CELLS / CELL_TYPES / VTK_VOXEL block and the
// first point in metres, determinism (exportedUtc does not matter; inputsCurrent changes line 2
// only, [F] ruling 33), the title rule of fieldVtkTitle (the stale token, the 255-byte cut that
// shortens only the release line) and the nullopt refusals. The adaptive field is a default-constructed AdaptivePlateField: no version
// string is pinned here.
// ============================================================================================
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <string>

#include "build_info.hpp"
#include "cryo/adaptive_field.hpp"
#include "cryo/app/units.hpp"
#include "cryo/types.hpp"
#include "export_field_vtk.hpp"
#include "export_stamp.hpp"

namespace {

int failures = 0;

void check(bool condition, const std::string& message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message.c_str());
  ++failures;
}

/// Bounds-checked big-endian reads: a short file makes the check print FAIL instead of crashing.
bool readU32(const std::string& s, std::size_t pos, std::uint32_t& out) {
  if (pos + 4 > s.size()) return false;
  out = 0;
  for (std::size_t i = 0; i < 4; ++i) out = (out << 8) | static_cast<unsigned char>(s[pos + i]);
  return true;
}

bool readU64(const std::string& s, std::size_t pos, std::uint64_t& out) {
  if (pos + 8 > s.size()) return false;
  out = 0;
  for (std::size_t i = 0; i < 8; ++i) out = (out << 8) | static_cast<unsigned char>(s[pos + i]);
  return true;
}

bool readF32(const std::string& s, std::size_t pos, float& out) {
  std::uint32_t bits = 0;
  if (!readU32(s, pos, bits)) return false;
  std::memcpy(&out, &bits, sizeof out);
  return true;
}

bool readF64(const std::string& s, std::size_t pos, double& out) {
  std::uint64_t bits = 0;
  if (!readU64(s, pos, bits)) return false;
  std::memcpy(&out, &bits, sizeof out);
  return true;
}

/// The text line k (0-based) of the file; "<missing line k>" when absent.
std::string lineAt(const std::string& s, int k) {
  std::size_t start = 0;
  for (int i = 0; i < k; ++i) {
    const std::size_t nl = s.find('\n', start);
    if (nl == std::string::npos) return "<missing line " + std::to_string(k) + ">";
    start = nl + 1;
  }
  const std::size_t nl = s.find('\n', start);
  if (nl == std::string::npos) return "<missing line " + std::to_string(k) + ">";
  return s.substr(start, nl - start);
}

/// The byte offset just after the first line that equals `line` (or npos).
std::size_t afterLine(const std::string& s, const std::string& line) {
  const std::string needle = line + "\n";
  std::size_t pos = 0;
  while (true) {
    pos = s.find(needle, pos);
    if (pos == std::string::npos) return std::string::npos;
    if (pos == 0 || s[pos - 1] == '\n') return pos + needle.size();
    ++pos;
  }
}

std::string g17(double v) {
  char buffer[40] = {0};
  std::snprintf(buffer, sizeof buffer, "%.17g", v);
  return buffer;
}

cryostudio::ExportStamp stampWith(const std::string& hash, const std::string& utc, bool current) {
  cryostudio::ExportStamp stamp = cryostudio::buildIdentityStamp();
  stamp.inputHash = hash;
  stamp.inputsCurrent = current;
  stamp.exportedUtc = utc;
  return stamp;
}

const std::string kHash = "fnv1a64:0123456789abcdef";

/// 2x1x1: cell 0 solid at 350.25 K, cell 1 void at NaN. dx and origin are metres, chosen so their
/// millimetre values (1, 10, 20, 30) differ from what the file must say.
cryo::PlateSimResult uniformResult(double t0) {
  cryo::PlateSimResult r;
  r.ok = true;
  r.grid.nx = 2;
  r.grid.ny = 1;
  r.grid.nz = 1;
  r.grid.dx = 0.001;
  r.grid.origin = {0.01, 0.02, 0.03};
  r.solid = {1, 0};
  r.T = {static_cast<float>(t0), std::numeric_limits<float>::quiet_NaN()};
  return r;
}

cryo::PlateSimResult adaptiveResult() {
  auto field = std::make_shared<cryo::AdaptivePlateField>();  // default: no version pinned here
  cryo::AdaptivePlateCell excluded;
  excluded.min = {0, 0, 0};
  excluded.max = {1, 1, 1};
  excluded.temperature = 999;
  excluded.excluded = true;
  cryo::AdaptivePlateCell cell;
  cell.min = {0.011, 0.022, 0.033};
  cell.max = {0.015, 0.026, 0.037};
  cell.temperature = 330.5;
  cell.heatFlux = std::array<double, 3>{20000.0, -10000.0, 5000.0};
  cell.bodyId = "die";
  field->cells = {excluded, cell};
  cryo::PlateSimResult r;
  r.ok = true;
  r.adaptive = field;
  return r;
}

}  // namespace

int main() {
  using cryostudio::adaptiveFieldVtk;
  using cryostudio::temperatureFieldVtk;
  using cryostudio::uniformFieldVtk;

  const cryostudio::ExportStamp stamp = stampWith(kHash, "2026-01-01T00:00:00Z", true);

  // ---- Uniform ----
  const double t0 = 350.25;
  const cryo::PlateSimResult uni = uniformResult(t0);
  const std::optional<std::string> uv = uniformFieldVtk(uni, stamp);
  check(uv.has_value(), "uniform writer returned nullopt for a 2x1x1 result");
  if (uv) {
    const std::string& s = *uv;
    check(lineAt(s, 0) == "# vtk DataFile Version 3.0", "uniform line 1: " + lineAt(s, 0));
    check(lineAt(s, 1) == cryostudio::releaseLine() + " " + kHash + " units=m,C",
          "uniform title: " + lineAt(s, 1));
    check(lineAt(s, 2) == "BINARY", "uniform line 3: " + lineAt(s, 2));
    check(lineAt(s, 3) == "DATASET STRUCTURED_POINTS", "uniform line 4: " + lineAt(s, 3));
    check(lineAt(s, 4) == "DIMENSIONS 3 2 2", "uniform dimensions: " + lineAt(s, 4));
    // Metres as stored, %.17g: origin 0.01 0.02 0.03 and dx 0.001, not 10 20 30 and 1.
    check(lineAt(s, 5) == "ORIGIN " + g17(0.01) + " " + g17(0.02) + " " + g17(0.03),
          "uniform origin: " + lineAt(s, 5));
    check(lineAt(s, 6) == "SPACING " + g17(0.001) + " " + g17(0.001) + " " + g17(0.001),
          "uniform spacing: " + lineAt(s, 6));
    check(lineAt(s, 7) == "CELL_DATA 2", "uniform cell data: " + lineAt(s, 7));
    check(lineAt(s, 8) == "SCALARS T_C float 1", "uniform scalars: " + lineAt(s, 8));
    check(lineAt(s, 9) == "LOOKUP_TABLE default", "uniform lookup table: " + lineAt(s, 9));
    const std::size_t tPos = afterLine(s, "LOOKUP_TABLE default");
    check(tPos != std::string::npos, "uniform: no LOOKUP_TABLE line");
    if (tPos != std::string::npos) {
      float a = 0, b = 0;
      check(readF32(s, tPos, a), "uniform: the first T_C float is missing");
      check(a == static_cast<float>(t0 - 273.15), "uniform: first T_C is float(T0 - 273.15)");
      check(readF32(s, tPos + 4, b) && std::isnan(b), "uniform: the void cell's T_C is not NaN");
      check(tPos + 8 < s.size() && s[tPos + 8] == '\n', "uniform: no LF after the T_C block");
      // The void cell is the canonical quiet NaN, 7FC00000 big-endian.
      std::uint32_t bits = 0;
      check(readU32(s, tPos + 4, bits) && bits == 0x7FC00000u, "uniform: void cell is not 7FC00000");
    }
    const std::string solidHead = "SCALARS solid unsigned_char 1\nLOOKUP_TABLE default\n";
    const std::size_t h = s.find(solidHead);
    check(h != std::string::npos, "uniform: no solid block");
    if (h != std::string::npos) {
      const std::size_t at = h + solidHead.size();
      check(at + 2 < s.size() && s[at] == '\x01' && s[at + 1] == '\x00', "uniform: solid bytes are not 01 00");
      check(at + 2 < s.size() && s[at + 2] == '\n', "uniform: no LF after the solid block");
      check(s.size() == at + 3, "uniform: bytes after the solid block");
    }
  }

  // The solver's own NaN spelling does not change the bytes (a solid cell holding a NaN too).
  {
    cryo::PlateSimResult other = uni;
    other.T[1] = std::nanf("0x123");
    const std::optional<std::string> ov = uniformFieldVtk(other, stamp);
    check(ov.has_value() && uv.has_value() && *ov == *uv, "uniform: bytes depend on the NaN spelling");
  }

  // ---- Determinism ----
  {
    const std::optional<std::string> again = uniformFieldVtk(uni, stamp);
    check(again.has_value() && uv.has_value() && *again == *uv, "uniform: two writes differ");
    const cryostudio::ExportStamp later = stampWith(kHash, "2031-12-31T23:59:59Z", true);
    const std::optional<std::string> laterBytes = uniformFieldVtk(uni, later);
    check(laterBytes.has_value() && uv.has_value() && *laterBytes == *uv,
          "uniform: exportedUtc changed the bytes");
    // [F] ruling 33: a stale result changes line 2 and nothing after it.
    const std::optional<std::string> staleBytes =
        uniformFieldVtk(uni, stampWith(kHash, "2026-01-01T00:00:00Z", false));
    check(staleBytes.has_value() && uv.has_value(), "uniform: stale writer returned nullopt");
    if (staleBytes && uv) {
      const std::size_t lineTwoEnd = uv->find('\n', uv->find('\n') + 1);
      const std::size_t staleLineTwoEnd = staleBytes->find('\n', staleBytes->find('\n') + 1);
      check(lineTwoEnd != std::string::npos && staleLineTwoEnd != std::string::npos &&
                lineAt(*staleBytes, 1) == lineAt(*uv, 1) + " inputs_current=false" &&
                staleBytes->substr(staleLineTwoEnd) == uv->substr(lineTwoEnd) &&
                *staleBytes != *uv,
            "uniform: inputsCurrent false changed more than line 2");
    }
    const std::optional<std::string> otherHash =
        uniformFieldVtk(uni, stampWith("fnv1a64:ffffffffffffffff", "2026-01-01T00:00:00Z", true));
    check(otherHash.has_value() && uv.has_value() && *otherHash != *uv,
          "uniform: the input hash does not reach the title");
    const std::optional<std::string> entry = temperatureFieldVtk(uni, stamp);
    check(entry.has_value() && uv.has_value() && *entry == *uv,
          "temperatureFieldVtk differs from uniformFieldVtk for a uniform result");
  }

  // ---- Refusals ----
  {
    cryo::PlateSimResult shortT = uni;
    shortT.T.pop_back();
    check(!uniformFieldVtk(shortT, stamp).has_value(), "uniform: a short T must give nullopt");
    cryo::PlateSimResult shortSolid = uni;
    shortSolid.solid.pop_back();
    check(!uniformFieldVtk(shortSolid, stamp).has_value(), "uniform: a short solid must give nullopt");
    cryo::PlateSimResult noGrid = uni;
    noGrid.grid.nz = 0;
    check(!uniformFieldVtk(noGrid, stamp).has_value(), "uniform: nz = 0 must give nullopt");
    check(!temperatureFieldVtk(cryo::PlateSimResult{}, stamp).has_value(),
          "an empty result must give nullopt");
    check(!adaptiveFieldVtk(uni, stamp).has_value(), "adaptive writer: a null field must give nullopt");
  }

  // ---- Adaptive ----
  const cryo::PlateSimResult ad = adaptiveResult();
  const std::optional<std::string> av = temperatureFieldVtk(ad, stamp);
  check(av.has_value(), "adaptive writer returned nullopt for a one-cell field");
  if (av) {
    const std::string& s = *av;
    check(lineAt(s, 1) == cryostudio::releaseLine() + " " + kHash + " units=m,C",
          "adaptive title: " + lineAt(s, 1));
    check(lineAt(s, 3) == "DATASET UNSTRUCTURED_GRID", "adaptive line 4: " + lineAt(s, 3));
    check(lineAt(s, 4) == "POINTS 8 double", "adaptive points line: " + lineAt(s, 4));
    // First point: the cell's min corner, metres as stored.
    std::size_t pos = afterLine(s, "POINTS 8 double");
    check(pos != std::string::npos, "adaptive: no POINTS line");
    if (pos != std::string::npos) {
      double x = 0, y = 0, z = 0;
      check(readF64(s, pos, x) && x == 0.011 && readF64(s, pos + 8, y) && y == 0.022 &&
                readF64(s, pos + 16, z) && z == 0.033,
            "adaptive: the first point is not the cell's min in metres");
      // Second corner is (x1,y0,z0); eighth is (x1,y1,z1).
      check(readF64(s, pos + 24, x) && x == 0.015 && readF64(s, pos + 32, y) && y == 0.022,
            "adaptive: corner order, point 2");
      check(readF64(s, pos + 7 * 24, x) && x == 0.015 && readF64(s, pos + 7 * 24 + 8, y) &&
                y == 0.026 && readF64(s, pos + 7 * 24 + 16, z) && z == 0.037,
            "adaptive: corner order, point 8");
    }
    // CELLS 1 9 (the excluded cell is not written), then the ids, then CELL_TYPES 1 and 11.
    check(s.find("\nCELLS 1 9\n") != std::string::npos, "adaptive: no 'CELLS 1 9' line");
    check(s.find("\nCELL_TYPES 1\n") != std::string::npos, "adaptive: no 'CELL_TYPES 1' line");
    const std::size_t cp = afterLine(s, "CELLS 1 9");
    if (cp != std::string::npos) {
      std::uint32_t v = 0;
      check(readU32(s, cp, v) && v == 8, "adaptive: first CELLS int32 is not 8");
      for (std::uint32_t k = 0; k < 8; ++k)
        check(readU32(s, cp + 4 * (1 + k), v) && v == k, "adaptive: CELLS point id " + std::to_string(k));
    }
    const std::size_t tp = afterLine(s, "CELL_TYPES 1");
    if (tp != std::string::npos) {
      std::uint32_t v = 0;
      check(readU32(s, tp, v) && v == 11, "adaptive: the CELL_TYPES int32 is not 11");
      check(tp + 4 < s.size() && s[tp + 4] == '\n', "adaptive: no LF after CELL_TYPES");
    } else {
      check(false, "adaptive: no CELL_TYPES line");
    }
    check(s.find("\nCELL_DATA 1\n") != std::string::npos, "adaptive: no 'CELL_DATA 1' line");
    const std::string tHead = "SCALARS T_C double 1\nLOOKUP_TABLE default\n";
    const std::size_t th = s.find(tHead);
    if (th != std::string::npos) {
      double t = 0;
      check(readF64(s, th + tHead.size(), t) && t == cryo::app::toC(330.5), "adaptive: T_C is not toC(temperature)");
    } else {
      check(false, "adaptive: no T_C block");
    }
    const std::string bHead = "SCALARS is_body unsigned_char 1\nLOOKUP_TABLE default\n";
    const std::size_t bh = s.find(bHead);
    if (bh != std::string::npos) {
      check(bh + bHead.size() + 1 < s.size() && s[bh + bHead.size()] == '\x01', "adaptive: is_body is not 1");
    } else {
      check(false, "adaptive: no is_body block");
    }
    const std::string vHead = "VECTORS heat_flux_W_per_cm2 double\n";
    const std::size_t vh = s.find(vHead);
    if (vh != std::string::npos) {
      double fx = 0, fy = 0, fz = 0;
      check(readF64(s, vh + vHead.size(), fx) && fx == 2.0 && readF64(s, vh + vHead.size() + 8, fy) &&
                fy == -1.0 && readF64(s, vh + vHead.size() + 16, fz) && fz == 0.5,
            "adaptive: heat flux is not divided by 1e4");
    } else {
      check(false, "adaptive: no heat flux block");
    }
  }

  // The heat flux block is written only when every written cell has a flux.
  {
    cryo::PlateSimResult noFlux = ad;
    auto field = std::make_shared<cryo::AdaptivePlateField>(*ad.adaptive);
    cryo::AdaptivePlateCell plain = field->cells[1];
    plain.heatFlux.reset();
    plain.bodyId.clear();
    field->cells.push_back(plain);
    noFlux.adaptive = field;
    const std::optional<std::string> nv = adaptiveFieldVtk(noFlux, stamp);
    check(nv.has_value() && nv->find("CELLS 2 18\n") != std::string::npos, "adaptive: two kept cells");
    check(nv.has_value() && nv->find("VECTORS") == std::string::npos,
          "adaptive: a flux block with a cell lacking flux");
    // An excluded cell without flux does not suppress the block.
    cryo::PlateSimResult exclNoFlux = ad;
    auto f2 = std::make_shared<cryo::AdaptivePlateField>(*ad.adaptive);
    f2->cells[0].heatFlux.reset();
    exclNoFlux.adaptive = f2;
    const std::optional<std::string> ev = adaptiveFieldVtk(exclNoFlux, stamp);
    check(ev.has_value() && av.has_value() && *ev == *av, "adaptive: an excluded cell changed the bytes");
  }

  // Adaptive determinism.
  {
    const std::optional<std::string> again =
        adaptiveFieldVtk(ad, stampWith(kHash, "2031-12-31T23:59:59Z", true));
    check(again.has_value() && av.has_value() && *again == *av, "adaptive: bytes depend on the stamp's time");
    const std::optional<std::string> stale =
        adaptiveFieldVtk(ad, stampWith(kHash, "2026-01-01T00:00:00Z", false));
    check(stale.has_value() && av.has_value(), "adaptive: stale writer returned nullopt");
    if (stale && av) {
      const std::size_t lineTwoEnd = av->find('\n', av->find('\n') + 1);
      const std::size_t staleLineTwoEnd = stale->find('\n', stale->find('\n') + 1);
      check(lineTwoEnd != std::string::npos && staleLineTwoEnd != std::string::npos &&
                lineAt(*stale, 1) == lineAt(*av, 1) + " inputs_current=false" &&
                stale->substr(staleLineTwoEnd) == av->substr(lineTwoEnd) && *stale != *av,
            "adaptive: inputsCurrent false changed more than line 2");
    }
  }

  // ---- The title (fieldVtkTitle, [F] ruling 33) ----
  {
    using cryostudio::fieldVtkTitle;
    const cryostudio::ExportStamp current = stampWith(kHash, "2026-01-01T00:00:00Z", true);
    const cryostudio::ExportStamp stale = stampWith(kHash, "2026-01-01T00:00:00Z", false);
    check(fieldVtkTitle("rel 1.2", current) == "rel 1.2 " + kHash + " units=m,C",
          "title: a current result is the release line, the hash and the units token");
    check(fieldVtkTitle("rel 1.2", stale) == "rel 1.2 " + kHash + " units=m,C inputs_current=false",
          "title: a stale result ends with ' units=m,C inputs_current=false'");
    check(fieldVtkTitle(cryostudio::releaseLine(), current) ==
              cryostudio::releaseLine() + " " + kHash + " units=m,C",
          "title: the compiled release line is not cut");
    // A 300-byte release line: only the release line gives way, so the title is exactly 255 bytes
    // and ends with the whole hash and tokens.
    const std::string longRelease(300, 'r');
    const std::string unavailable = cryostudio::kStampUnavailable;
    for (const std::string& hash : {kHash, unavailable}) {
      for (const bool isCurrent : {true, false}) {
        const cryostudio::ExportStamp st = stampWith(hash, "2026-01-01T00:00:00Z", isCurrent);
        const std::string tail = " " + hash + " units=m,C" + (isCurrent ? "" : " inputs_current=false");
        const std::string title = fieldVtkTitle(longRelease, st);
        const std::string label = "title: 300-byte release line, hash " + hash +
                                  (isCurrent ? ", current" : ", stale");
        check(title.size() == 255, label + ": " + std::to_string(title.size()) + " bytes");
        check(title.size() >= tail.size() && title.compare(title.size() - tail.size(), tail.size(), tail) == 0,
              label + ": the hash and tokens are not whole at the end");
        check(title.compare(0, 255 - tail.size(), longRelease, 0, 255 - tail.size()) == 0,
              label + ": the release line was not cut from its end");
      }
    }
    // The writer's own line 2 is the function's value, whatever the result.
    check(lineAt(*uniformFieldVtk(uniformResult(300.0), stale), 1) ==
              fieldVtkTitle(cryostudio::releaseLine(), stale),
          "title: the writer's line 2 is fieldVtkTitle(releaseLine(), stamp)");
    // A hash so long that even an empty release line leaves no room: today's cut at 255 bytes.
    const cryostudio::ExportStamp huge = stampWith(std::string(400, 'h'), "2026-01-01T00:00:00Z", true);
    check(fieldVtkTitle("rel", huge).size() == 255, "title: an oversize hash keeps the 255-byte cut");
  }

  if (failures != 0) {
    std::fprintf(stderr, "%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("export_field_vtk_test: PASS\n");
  return 0;
}
