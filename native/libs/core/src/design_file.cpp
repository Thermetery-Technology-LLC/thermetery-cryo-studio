// ============================================================================================
// design_file.cpp — design JSON open/sanitize/save, document-preserving (N1.1; v5 since E4/P1).
// Semantics ported from src/store/designFile.ts (parse/serialize, line/port/channel/node
// sanitization) plus src/store/designValidation.ts plate-field rules.
// ============================================================================================
#include "design_file.hpp"

#include <array>
#include <cmath>
#include <limits>
#include <string>
#include <unordered_set>

#include "coolant_fluid_json.hpp"  // E15/M0: parseCoolantFluidSpec (channels.fluid)
#include "json_adapters.hpp"

namespace cryo {

using ojson = nlohmann::ordered_json;

namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();

// Known builder part kinds (graphTypes.ts PART_KINDS). An unknown kind rejects the file.
bool isKnownPartKind(const std::string& k) {
  return k == "compressor" || k == "condenser" || k == "evaporator" || k == "coldplate" ||
         k == "txv" || k == "captube" || k == "cascadehx";
}

template <typename Json>
bool isFinite(const Json& j) {
  return j.is_number() && std::isfinite(j.template get<double>());
}
template <typename Json>
bool isFinitePos(const Json& j) {
  return isFinite(j) && j.template get<double>() > 0.0;
}
template <typename Json>
bool isFiniteNonNeg(const Json& j) {
  return isFinite(j) && j.template get<double>() >= 0.0;
}

// Recursively revive the string "Infinity" to +inf under the mediumFlowCapacity key ONLY
// (key-scoped, designFile.ts contract). Applied to the whole document on open().
void reviveInfinity(ojson& j) {
  if (j.is_object()) {
    for (auto& [key, val] : j.items()) {
      if (key == "mediumFlowCapacity" && val.is_string() && val.get<std::string>() == "Infinity") {
        val = kInf;
      } else {
        reviveInfinity(val);
      }
    }
  } else if (j.is_array()) {
    for (auto& e : j) reviveInfinity(e);
  }
}

// Inverse of reviveInfinity: encode +inf under mediumFlowCapacity as the string "Infinity".
void encodeInfinity(ojson& j) {
  if (j.is_object()) {
    for (auto& [key, val] : j.items()) {
      if (key == "mediumFlowCapacity" && val.is_number() && std::isinf(val.get<double>()) &&
          val.get<double>() > 0) {
        val = "Infinity";
      } else {
        encodeInfinity(val);
      }
    }
  } else if (j.is_array()) {
    for (auto& e : j) encodeInfinity(e);
  }
}

template <typename Json>
bool finiteTriple(const Json& v, std::array<double, 3>& out) {
  if (!v.is_array() || v.size() != 3) return false;
  for (size_t i = 0; i < 3; ++i) {
    if (!isFinite(v[i])) return false;
    out[i] = v[i].template get<double>();
  }
  return true;
}

}  // namespace

// --------------------------------------------------------------------------------------------
// Sanitizer primitives
// --------------------------------------------------------------------------------------------
template <typename Json>
std::optional<std::vector<LineSegment>> cleanLineSegments(const Json& raw, const LineSpec& line) {
  if (!raw.is_array() || raw.empty()) return std::nullopt;
  std::vector<LineSegment> segs;
  for (const auto& rawSeg : raw) {
    if (!rawSeg.is_object()) return std::nullopt;
    if (!rawSeg.contains("length") || !isFinitePos(rawSeg["length"])) return std::nullopt;
    if (!rawSeg.contains("innerDiameter") || !isFinitePos(rawSeg["innerDiameter"])) return std::nullopt;
    if (!rawSeg.contains("bendCount") || !isFiniteNonNeg(rawSeg["bendCount"])) return std::nullopt;
    if (rawSeg.contains("totalBendAngle") && !isFiniteNonNeg(rawSeg["totalBendAngle"]))
      return std::nullopt;
    if (rawSeg.contains("heatGain") && !isFiniteNonNeg(rawSeg["heatGain"])) return std::nullopt;
    LineSegment seg;
    seg.length = rawSeg["length"].template get<double>();
    seg.innerDiameter = rawSeg["innerDiameter"].template get<double>();
    seg.bendCount = rawSeg["bendCount"].template get<double>();
    if (rawSeg.contains("totalBendAngle"))
      seg.totalBendAngle = rawSeg["totalBendAngle"].template get<double>();
    if (rawSeg.contains("heatGain")) seg.heatGain = rawSeg["heatGain"].template get<double>();
    segs.push_back(seg);
  }
  double len = 0, bends = 0, angle = 0;
  for (const auto& s : segs) {
    len += s.length;
    bends += s.bendCount;
    angle += s.totalBendAngle.value_or(0.0);
  }
  if (std::fabs(len - line.length) > 1e-3 * line.length) return std::nullopt;
  if (bends != line.bendCount) return std::nullopt;
  if (line.totalBendAngle.has_value() &&
      std::fabs(angle - *line.totalBendAngle) > std::max(1e-3 * *line.totalBendAngle, 1e-4)) {
    return std::nullopt;
  }
  return segs;
}

template <typename Json>
std::optional<LineSpec> cleanLineSpec(const Json& raw) {
  if (!raw.is_object()) return std::nullopt;
  if (!raw.contains("length") || !isFinitePos(raw["length"])) return std::nullopt;
  if (!raw.contains("innerDiameter") || !isFinitePos(raw["innerDiameter"])) return std::nullopt;
  if (!raw.contains("bendCount") || !isFiniteNonNeg(raw["bendCount"])) return std::nullopt;
  if (raw.contains("totalBendAngle") && !isFiniteNonNeg(raw["totalBendAngle"])) return std::nullopt;
  if (raw.contains("heatGain") && !isFiniteNonNeg(raw["heatGain"])) return std::nullopt;
  LineSpec line;
  line.length = raw["length"].template get<double>();
  line.innerDiameter = raw["innerDiameter"].template get<double>();
  line.bendCount = raw["bendCount"].template get<double>();
  if (raw.contains("totalBendAngle")) line.totalBendAngle = raw["totalBendAngle"].template get<double>();
  if (raw.contains("heatGain")) line.heatGain = raw["heatGain"].template get<double>();
  if (raw.contains("segments")) {
    auto segs = cleanLineSegments(raw["segments"], line);
    if (segs.has_value()) line.segments = std::move(segs);
    // else: segments dropped, lumped scalars kept (fail-safe to the proven path).
  }
  return line;
}

template <typename Json>
std::optional<PortRegion> sanitizePortRegion(const Json& v) {
  if (v.is_null() || !v.is_object()) return std::nullopt;
  const auto shapeIt = v.find("shape");
  if (shapeIt == v.end() || !shapeIt->is_string()) return std::nullopt;
  const std::string shape = shapeIt->template get<std::string>();
  if (shape == "box") {
    std::array<double, 3> mn{}, mx{};
    if (v.contains("min") && v.contains("max") && finiteTriple(v["min"], mn) &&
        finiteTriple(v["max"], mx)) {
      PortBox b;
      b.min = mn;
      b.max = mx;
      return PortRegion{b};
    }
    return std::nullopt;
  }
  if (shape == "sphere") {
    std::array<double, 3> c{};
    if (v.contains("center") && finiteTriple(v["center"], c) && v.contains("radius") &&
        v["radius"].is_number() && v["radius"].template get<double>() > 0) {
      PortSphere s;
      s.center = c;
      s.radius = v["radius"].template get<double>();
      return PortRegion{s};
    }
    return std::nullopt;
  }
  return std::nullopt;
}

// Explicit instantiations so the templated sanitizers link from cryo_core for both json flavors.
template std::optional<LineSpec> cleanLineSpec<nlohmann::json>(const nlohmann::json&);
template std::optional<LineSpec> cleanLineSpec<nlohmann::ordered_json>(const nlohmann::ordered_json&);
template std::optional<std::vector<LineSegment>> cleanLineSegments<nlohmann::json>(
    const nlohmann::json&, const LineSpec&);
template std::optional<std::vector<LineSegment>> cleanLineSegments<nlohmann::ordered_json>(
    const nlohmann::ordered_json&, const LineSpec&);
template std::optional<PortRegion> sanitizePortRegion<nlohmann::json>(const nlohmann::json&);
template std::optional<PortRegion> sanitizePortRegion<nlohmann::ordered_json>(
    const nlohmann::ordered_json&);

// --------------------------------------------------------------------------------------------
// DesignFile::open
// --------------------------------------------------------------------------------------------
DesignOpenResult DesignFile::open(const std::string& jsonText) {
  if (jsonText.size() > 512ull * 1024 * 1024)
    return {false, "Project file exceeds the 512 MiB safety limit."};
  ojson data;
  try {
    data = ojson::parse(jsonText);
  } catch (const std::exception& e) {
    return {false, std::string("design parse error: ") + e.what()};
  }
  reviveInfinity(data);

  if (!data.is_object()) return {false, "Not a Cryo Studio design file"};
  const std::string app = data.value("app", std::string{});
  if (app != "cryo-studio" && app != "cryobench") {
    return {false, "Not a Cryo Studio design file"};
  }
  if (!data.contains("nodes") || !data["nodes"].is_array() || !data.contains("edges") ||
      !data["edges"].is_array()) {
    return {false, "Not a Cryo Studio design file"};
  }

  // Version: accept 1..5. A missing version is treated as v1 (legacy files predate the field).
  int version = 1;
  if (data.contains("version") && data["version"].is_number()) {
    const double rawVersion = data["version"].get<double>();
    // Range-check before narrowing. Large unsigned JSON integers otherwise wrap through `int`
    // (e.g. 4294967297 → 1 on the supported compilers) and can masquerade as a supported file.
    if (!std::isfinite(rawVersion) ||
        rawVersion < static_cast<double>(std::numeric_limits<int>::min()) ||
        rawVersion > static_cast<double>(std::numeric_limits<int>::max())) {
      return {false, "Unsupported design file version " + data["version"].dump() +
                         " (this build accepts 1-5)"};
    }
    version = static_cast<int>(rawVersion);
  }
  if (version < 1 || version > 5) {
    return {false, "Unsupported design file version " + std::to_string(version) +
                       " (this build accepts 1-5)"};
  }

  // Validate node kinds; an unknown kind rejects the whole file, naming the node.
  std::unordered_set<std::string> nodeIds;
  for (size_t i = 0; i < data["nodes"].size(); ++i) {
    const auto& n = data["nodes"][i];
    if (!n.is_object() || !n.contains("id") || !n["id"].is_string() ||
        n["id"].get<std::string>().empty()) {
      return {false, "Design file node #" + std::to_string(i + 1) + " is malformed (missing string id)"};
    }
    const std::string id = n["id"].get<std::string>();
    const auto dataIt = n.find("data");
    std::string kind;
    if (dataIt != n.end() && dataIt->is_object() && dataIt->contains("kind") &&
        (*dataIt)["kind"].is_string()) {
      kind = (*dataIt)["kind"].get<std::string>();
    }
    if (!isKnownPartKind(kind)) {
      const std::string kindStr = kind.empty() ? "missing" : ("'" + kind + "'");
      return {false, "Design file node '" + id + "' has an unknown part kind (" + kindStr + ")"};
    }
    nodeIds.insert(id);
  }

  // Drop dangling edges silently; sanitize each surviving edge's data.line and extract it.
  std::vector<EdgeLine> edgeLines;
  ojson keptEdges = ojson::array();
  auto idKnown = [&](const std::string& s) { return nodeIds.count(s) != 0; };
  for (const auto& e : data["edges"]) {
    if (!e.is_object() || !e.contains("id") || !e["id"].is_string() || !e.contains("source") ||
        !e["source"].is_string() || !e.contains("target") || !e["target"].is_string()) {
      continue;  // not edge-like: drop
    }
    if (!idKnown(e["source"].get<std::string>()) || !idKnown(e["target"].get<std::string>())) {
      continue;  // dangling: drop silently
    }
    ojson edge = e;  // preserve the edge document
    // Sanitize data.line (v2): keep a validated copy or drop the field. Document-preserving —
    // we mutate the existing ordered_json line in place (drop `segments` if the sanitizer
    // dropped them; drop the whole `line` field if the spec is invalid) rather than
    // reconstructing it, so untouched numeric fields keep their exact source text.
    if (edge.contains("data") && edge["data"].is_object() && edge["data"].contains("line")) {
      auto line = cleanLineSpec(edge["data"]["line"]);
      if (line.has_value()) {
        if (!line->segments.has_value() && edge["data"]["line"].contains("segments")) {
          edge["data"]["line"].erase("segments");
        }
        edgeLines.push_back({edge["id"].get<std::string>(), *line});
      } else {
        edge["data"].erase("line");
      }
    }
    keptEdges.push_back(std::move(edge));
  }
  data["edges"] = std::move(keptEdges);

  // Plate view + channels UI sanitization (design v3+).
  PlateView plate;
  ChannelsUIView chUI;  // defaults per defaultPlateChannelsUI in plateInput.ts
  if (data.contains("plate") && data["plate"].is_object()) {
    const auto& p = data["plate"];
    plate.present = true;
    if (p.contains("discretization")) {
      try {
        plate.discretization = nlohmann::json(p["discretization"]).get<DiscretizationSpec>();
      } catch (const std::exception& e) {
        return {false, std::string("E16_DISCRETIZATION_INVALID: ") + e.what()};
      }
    }
    if (p.contains("material") && p["material"].is_object()) {
      try {
        plate.material = p["material"].get<PlateMaterial>();
      } catch (...) {
      }
    }
    if (p.contains("hCoolant") && isFinite(p["hCoolant"])) plate.hCoolant = p["hCoolant"].get<double>();
    if (p.contains("TcoolantMode") && p["TcoolantMode"].is_string())
      plate.tcoolantMode = p["TcoolantMode"].get<std::string>();
    if (p.contains("TcoolantManual") && isFinite(p["TcoolantManual"]))
      plate.tcoolantManual = p["TcoolantManual"].get<double>();
    if (p.contains("wettedMode") && p["wettedMode"].is_string()) {
      const std::string wm = p["wettedMode"].get<std::string>();
      if (wm == "internalChannels") plate.wettedMode = WettedMode::InternalChannels;
      else if (wm == "allExceptBase") plate.wettedMode = WettedMode::AllExceptBase;
      else if (wm == "floodedPool") plate.wettedMode = WettedMode::FloodedPool;  // v5 (E4/P1)
      else if (wm == "bath") plate.wettedMode = WettedMode::Bath;  // E7δ
    }
    if (p.contains("floodLevel") && isFinite(p["floodLevel"]))  // v5 (E4/P1)
      plate.floodLevel = p["floodLevel"].get<double>();
    // v5 amendment (E4/P2): finite && >= 0 or nullopt (adopts as 0.0 — canonical-absent).
    if (p.contains("floodVaporH") && isFinite(p["floodVaporH"]) &&
        p["floodVaporH"].get<double>() >= 0)
      plate.floodVaporH = p["floodVaporH"].get<double>();
    if (p.contains("voxelSize") && isFinite(p["voxelSize"])) plate.voxelSize = p["voxelSize"].get<double>();
    if (p.contains("load") && p["load"].is_object()) {
      try {
        plate.load = p["load"].get<LoadMap>();
      } catch (...) {
      }
    }
    // E8/α (D-E8-8): the meshed-IHS slab is a MODELED plate-section field. Adopt a present,
    // well-typed object whose x/y/w/d/thicknessMm are absent (⇒ 0) or finite; anything malformed
    // stays absent (byte-identical to no slab). Mirrors sanitizePersistedPlate's ihsBlock branch.
    if (p.contains("ihsBlock") && p["ihsBlock"].is_object()) {
      const auto& ib = p["ihsBlock"];
      auto fld = [&](const char* key, bool& ok) -> double {
        if (!ib.contains(key)) return 0.0;
        if (!isFinite(ib[key])) { ok = false; return 0.0; }
        return ib[key].get<double>();
      };
      bool ok = true;
      IhsBlockSpec spec;
      spec.x = fld("x", ok);
      spec.y = fld("y", ok);
      spec.w = fld("w", ok);
      spec.d = fld("d", ok);
      spec.thicknessMm = fld("thicknessMm", ok);
      if (ok) plate.ihsBlock = spec;
    }
    // E13/P0 (D-E13-9): source bodies + interfaces — MODELED plate-section arrays. Adopt a
    // well-typed array whose EVERY entry validates (id: non-empty string; x/y/w/d/h/power absent
    // (⇒ 0) or finite); one malformed entry leaves the WHOLE block absent (the ihsBlock "malformed
    // stays absent" rule) so a partial adoption can never scatter heat the author did not write.
    if (p.contains("sourceBodies") && p["sourceBodies"].is_array()) {
      std::vector<SourceBodySpec> bodies;
      bool ok = true;
      for (const auto& b : p["sourceBodies"]) {
        if (!b.is_object() || !b.contains("id") || !b["id"].is_string() ||
            b["id"].get<std::string>().empty()) {
          ok = false;
          break;
        }
        auto fld = [&](const char* key, bool& okk) -> double {
          if (!b.contains(key)) return 0.0;
          if (!isFinite(b[key])) { okk = false; return 0.0; }
          return b[key].get<double>();
        };
        SourceBodySpec s;
        s.id = b["id"].get<std::string>();
        s.x = fld("x", ok);
        s.y = fld("y", ok);
        s.w = fld("w", ok);
        s.d = fld("d", ok);
        s.h = fld("h", ok);
        s.power = fld("power", ok);
        // E13/P1 (D-E13-7): optional per-body material — the plate.material adapter, so a
        // malformed object rejects the block (never silently a plate-k body).
        if (b.contains("material")) {
          if (!b["material"].is_object()) {
            ok = false;
            break;
          }
          try {
            s.material = b["material"].get<PlateMaterial>();
          } catch (...) {
            ok = false;
            break;
          }
        }
        // E14/M1 (D-E14-3/4): per-body heat regions — the SAME all-or-nothing rule one level
        // down. A region entry must be an object with a non-empty string id and absent (⇒ 0) or
        // finite x/y/z/w/d/h/power; ONE malformed region leaves the WHOLE sourceBodies array
        // absent, so a partial adoption can never scatter watts the author did not write.
        if (b.contains("regions")) {
          if (!b["regions"].is_array()) {
            ok = false;
            break;
          }
          for (const auto& g : b["regions"]) {
            if (!g.is_object() || !g.contains("id") || !g["id"].is_string() ||
                g["id"].get<std::string>().empty()) {
              ok = false;
              break;
            }
            auto rfld = [&](const char* key, bool& okk) -> double {
              if (!g.contains(key)) return 0.0;
              if (!isFinite(g[key])) { okk = false; return 0.0; }
              return g[key].get<double>();
            };
            HeatRegionSpec rg;
            rg.id = g["id"].get<std::string>();
            rg.x = rfld("x", ok);
            rg.y = rfld("y", ok);
            rg.z = rfld("z", ok);
            rg.w = rfld("w", ok);
            rg.d = rfld("d", ok);
            rg.h = rfld("h", ok);
            rg.power = rfld("power", ok);
            if (!ok) break;
            s.regions.push_back(std::move(rg));
          }
          if (!ok) break;
        }
        if (b.contains("component")) {
          const auto& c = b["component"];
          if (!isFinite(c)) { ok = false; break; }
          const double index = c.get<double>();
          if (index != std::floor(index) || index < 0 || index > 2147483647.0) {
            ok = false; break;
          }
          s.component = static_cast<int>(index);
        }
        if (!ok) break;
        bodies.push_back(std::move(s));
      }
      if (ok) plate.sourceBodies = std::move(bodies);
    }
    if (p.contains("interfaces") && p["interfaces"].is_array()) {
      std::vector<InterfaceSpec> ifs;
      bool ok = true;
      for (const auto& e : p["interfaces"]) {
        if (!e.is_object() || !e.contains("a") || !e["a"].is_string()) {
          ok = false;
          break;
        }
        InterfaceSpec s;
        s.a = e["a"].get<std::string>();
        if (e.contains("b")) {
          if (!e["b"].is_string()) { ok = false; break; }
          s.b = e["b"].get<std::string>();
        }
        if (e.contains("resistance")) {
          if (!isFinite(e["resistance"])) { ok = false; break; }
          s.resistance = e["resistance"].get<double>();
        }
        // E13/P1 (D-E13-4): optional TIM layer (mm, W/(m·K)) composed onto the contact term.
        if (e.contains("timThicknessMm")) {
          if (!isFinite(e["timThicknessMm"])) { ok = false; break; }
          s.timThicknessMm = e["timThicknessMm"].get<double>();
        }
        if (e.contains("timK")) {
          if (!isFinite(e["timK"])) { ok = false; break; }
          s.timK = e["timK"].get<double>();
        }
        ifs.push_back(std::move(s));
      }
      if (ok) plate.interfaces = std::move(ifs);
    }
    // D-V4-2: grid-cell cap override — sanitize at the load boundary (mirror of designValidation.ts
    // sanitizePersistedPlate). A finite value >= 1 is FLOORED to an integer; NaN / non-finite / < 1
    // stays absent (⇒ no cap since E19 no-cap; the web defaults to 2,500,000). Preserved
    // as-authored even above the web UI field clamp — both engines enforce an explicit value alike;
    // only the UI field clamp diverges.
    // v0.4 review lens-2 MINOR-1: SATURATE the int64 narrowing. A raw static_cast of a double
    // above INT64_MAX is UB ([conv.fpint]; on x86-64 it lands INT64_MIN — a NEGATIVE cap that
    // skips the structural gate and diverges the refusal code vs web). Any value above the
    // structural ceiling saturates to ceiling + 1, which still refuses in voxelize with
    // GRID_CAP_UNSUPPORTED exactly like the web (which keeps the JS double and hits the same
    // gate). Over-ceiling values are unusable by contract, so collapsing them on load loses
    // nothing. kMaxStructuralCells duplicates cryo::plate::MAX_STRUCTURAL_CELLS (2^31 − 1)
    // because cryo_core cannot include cryo_plate headers (layering); the app_state_test D-V4-2
    // block pins the saturated value > cryo::plate::MAX_STRUCTURAL_CELLS, tying the two.
    if (p.contains("maxTotalCells") && isFinite(p["maxTotalCells"]) &&
        p["maxTotalCells"].get<double>() >= 1.0) {
      constexpr int64_t kMaxStructuralCells = 2'147'483'647;
      const double v = std::floor(p["maxTotalCells"].get<double>());
      plate.maxTotalCells = v > static_cast<double>(kMaxStructuralCells)
                                ? kMaxStructuralCells + 1
                                : static_cast<int64_t>(v);
    }
    // D-V4-7: solid-cell cap override — the SAME sanitizer + over-INT64_MAX saturation seam as
    // maxTotalCells (v0.4 review lens-2 MINOR-1). A finite value >= 1 floors and saturates above the
    // structural ceiling to ceiling + 1 (so voxelize refuses with GRID_CAP_UNSUPPORTED exactly like
    // the web); NaN / non-finite / < 1 stays absent (⇒ no cap since E19 no-cap). Mirror of
    // sanitizePersistedPlate's maxSolidCells branch.
    if (p.contains("maxSolidCells") && isFinite(p["maxSolidCells"]) &&
        p["maxSolidCells"].get<double>() >= 1.0) {
      constexpr int64_t kMaxStructuralCells = 2'147'483'647;
      const double v = std::floor(p["maxSolidCells"].get<double>());
      plate.maxSolidCells = v > static_cast<double>(kMaxStructuralCells)
                                ? kMaxStructuralCells + 1
                                : static_cast<int64_t>(v);
    }
    if (p.contains("meshName") && p["meshName"].is_string())
      plate.meshName = p["meshName"].get<std::string>();

    if (p.contains("channels")) {
      const auto& c = p["channels"];
      if (c.is_object()) {
        // Match sanitizeChannelsUI: enabled true only if strictly === true.
        chUI.enabled = c.contains("enabled") && c["enabled"].is_boolean() && c["enabled"].get<bool>();
        chUI.source = (c.contains("source") && c["source"].is_string() &&
                       c["source"].get<std::string>() == "manual")
                          ? "manual"
                          : "fromCycle";
        if (c.contains("refrigerantManual") && c["refrigerantManual"].is_string()) {
          const std::string r = c["refrigerantManual"].get<std::string>();
          if (!r.empty() && r.size() < 40) chUI.refrigerantManual = r;
        }
        auto numIn = [&](const char* key, double fb, double lo, double hi) {
          if (c.contains(key) && isFinite(c[key])) {
            double x = c[key].get<double>();
            if (x > lo && x < hi) return x;
          }
          return fb;
        };
        chUI.mdotManual = numIn("mdotManual", 0.005, 0, 100);
        chUI.inletPressureManual = numIn("inletPressureManual", 2e5, 0, 2e8);
        if (c.contains("inletQualityManual") && c["inletQualityManual"].is_number()) {
          double q = c["inletQualityManual"].get<double>();
          if (q >= 0 && q <= 1) chUI.inletQualityManual = q;
        }
        if (c.contains("inlet")) chUI.inlet = sanitizePortRegion(c["inlet"]);
        if (c.contains("outlet")) chUI.outlet = sanitizePortRegion(c["outlet"]);
        chUI.correlation = (c.contains("correlation") && c["correlation"].is_string() &&
                            c["correlation"].get<std::string>() == "kandlikar")
                               ? BoilingCorrelation::Kandlikar
                               : BoilingCorrelation::GungorWinterton;
        // E7β/E7ζ phase keys (mirror sanitizeChannelsUI: absent/unknown phase ⇒ TwoPhase; the
        // 3-way whitelist mirrors the web sanitizer — 'supercritical' added at integration Part 3).
        chUI.phase = ChannelPhase::TwoPhase;
        if (c.contains("phase") && c["phase"].is_string()) {
          const std::string phase = c["phase"].get<std::string>();
          if (phase == "singlePhase") chUI.phase = ChannelPhase::SinglePhase;
          else if (phase == "supercritical") chUI.phase = ChannelPhase::Supercritical;
        }
        chUI.inletTemperature = numIn("inletTemperature", 300.0, 0, 1000);
        // E15/M0 (D-E15-4): the coolant fluid object, all-or-nothing; absent/malformed ⇒ absent.
        if (c.contains("fluid")) chUI.fluid = parseCoolantFluidSpec(c["fluid"]);
        // E7ε bath vapor-loop discriminant (mirror sanitizeChannelsUI: absent/malformed ⇒ Open).
        chUI.bathLoop = (c.contains("bathLoop") && c["bathLoop"].is_string() &&
                         c["bathLoop"].get<std::string>() == "closed")
                            ? BathLoop::Closed
                            : BathLoop::Open;
        // E7δ bath UI keys (mirror sanitizeChannelsUI: fixed field set, malformed ⇒ default).
        chUI.bathFamily = (c.contains("bathFamily") && c["bathFamily"].is_string() &&
                           c["bathFamily"].get<std::string>() == "naturalConvection")
                              ? BathFamily::NaturalConvection
                              : BathFamily::NucleatePool;
        // ui#2: a closed loop is meaningful only for a nucleatePool (boiling) bath; a
        // naturalConvection (slurry) bath has no vapor loop to close (the selector is not rendered
        // for it), so a persisted `closed` there is a refused dead-end (BATH_LOOP_INVALID). Coerce
        // it to Open at the store boundary so the design loads runnable; the engine refusal stays as
        // the backstop. Mirror of sanitizeChannelsUI (lockstep with effectiveBathSpec/design_lower).
        if (chUI.bathFamily == BathFamily::NaturalConvection) chUI.bathLoop = BathLoop::Open;
        if (c.contains("bathFluid") && c["bathFluid"].is_string()) {
          const std::string f = c["bathFluid"].get<std::string>();
          if (!f.empty() && f.size() < 40) chUI.bathFluid = f;
        }
        chUI.bathPressure = numIn("bathPressure", 101325, 0, 2e8);
        chUI.bathTemp = numIn("bathTemp", 194.7, 0, 1000);
        chUI.bathPouredBasis = (c.contains("bathPouredBasis") &&
                                c["bathPouredBasis"].is_string() &&
                                c["bathPouredBasis"].get<std::string>() == "mass")
                                   ? "mass"
                                   : "volume";
        chUI.bathPouredValue = numIn("bathPouredValue", 1e-5, 0, 1e6);
        if (c.contains("bathSeal")) chUI.bathSeal = sanitizePortRegion(c["bathSeal"]);
      }
    }
  }

  // Commit.
  doc_ = std::move(data);
  version_ = version;
  app_ = app;
  plate_ = std::move(plate);
  channelsUI_ = std::move(chUI);
  edgeLines_ = std::move(edgeLines);
  return {true, {}};
}

// --------------------------------------------------------------------------------------------
// DesignFile::save
// --------------------------------------------------------------------------------------------
std::string DesignFile::save() const {
  ojson out = doc_;
  out["version"] = 5;  // writer always stamps v5 (E4/P1; matches the web serializeDesign).
  encodeInfinity(out);
  return out.dump(2);
}

}  // namespace cryo
