// ============================================================================================
// design_lower.cpp — DesignFile → PlateSimInput (see design_lower.hpp for the porting contract).
// ============================================================================================
#include "cryo/plate/design_lower.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

#include "cryo/plate/cold_plate_generator.hpp"  // E18 2A.2: plate.generator regeneration
#include "cryo/plate/sample.hpp"  // generateSamplePlate
#include "cryo/plate/stl.hpp"
#include "json_adapters.hpp"
#include "design_file.hpp"        // cryo::DesignFile (core/src is on cryo_core's PUBLIC include path)
#include "project_geometry_json.hpp"

namespace cryo::plate {

namespace {

// Web defaults from src/store/plateSlice.ts defaultPlateLabState — applied when a design omits a key, so
// lowering matches "open this file in a fresh session" (loadDesign patches file keys over the
// session's plate state, which starts at these defaults).
constexpr double kDefaultHCoolant = 6000.0;      // W/(m²·K)
constexpr double kDefaultTcoolantK = 253.15;     // K (-20 °C), the TcoolantManual default
constexpr double kDefaultVoxelSize = 1e-3;       // m

// E12β — carry the APP-OWNED `plate.jet` design block onto the pool spec (the carryJetSpec
// pattern the coupled forward/probe seams already use for the runtime spec).
//
// WHY THIS READS THE RAW DOCUMENT. `plate.jet` is an app-layer persisted key, like `plate.transient`
// and `plate.meshImport`: cryo_core's DesignFile::PlateView does not model it, and DesignFile::open()
// reads the plate object CONST, so the key survives parse → save untouched and is available here
// through document(). Modelling it in PlateView would be a core schema change; reading it here is
// not.
//
// WHY IT MUST BE CARRIED AT ALL. Without this, a design that AUTHORS a jet lowers jet-ABSENT on
// every legacy-CLI path (--solve-async / --dump-field / --dump-3d / --check-input-vs-lower) and
// silently solves a DIFFERENT physical problem than the same file opened in the app — the exact
// silent-feature-loss class the ihsBlock and cell-cap carries were added to close (see the
// input.ihsBlock / maxSolidCells notes below, same failure, same fix). Absent block ⇒ nothing
// attached ⇒ jet-absent lowering is byte-identical to before this existed.
//
// The validation is the MINIMAL shape check, field-for-field the same rule as the app-side reader
// (cryo::app::parseJetConfig): an integral jet count in [1, cryo::FLOODED_JET_COUNT_MAX],
// finite/positive shape, a finite target, and EXACTLY ONE SUPPLIED drive — none, or two of the
// three, is the D-E12-5 spec error that would DROP the credit, and adopting it would lower an
// input the solve is guaranteed to refuse. Malformed ⇒ ABSENT (the ihsBlock/transient "malformed
// stays absent" rule). Envelope semantics — the transfer bands, the hard drops, the cap and the
// floor — are the engine's and reach the user as its warnings; nothing here duplicates or
// pre-empts them.
//
// READER PARITY. This reader and the app-side cryo::app::parseJetConfig are pinned EQUAL (valid
// and malformed) by cryostudio::design_lower_jet, which compares the canonical inputs the two
// paths assemble. The E12γ from-cycle drive was implemented HERE first, because the engine half of
// the arc (R1–R3) is what makes the drive mean anything, and for one arc step this reader knew a
// drive the app's did not. Ruling R7 closed that: parseJetConfig now models the drive, the closed
// CR range and the three-way exclusivity, so the from-cycle rows sit in the SHARED parity table
// and the valid from-cycle cases are pinned on both readers at once.
//
// E12ε findings 5/6/7 — THIS READER FOLLOWS THE SAME ONE RULE AS THE OTHER TWO
// (cryo::app::parseJetConfig, which carries the full rationale, and the web sanitizeJetConfig):
// **structure is the reader's, value is the ENGINE's.** SUPPLIED = the key is present and carries
// a JSON number (null reads as absent); a supplied number is carried VERBATIM — zero, negative,
// out of band — because jetChfMultiplier() is the sole authority on whether a spec earns credit
// and it hard-drops what it cannot honour, in a warning the user reads. A key present but carrying
// a NON-NUMBER cannot be preserved at all, so that residue rejects the WHOLE block. Dropping an
// authored value silently is not "no opinion": on the escape hatch it promotes the spec onto the
// correlation path (up to 3.00x), on the drives it launders two supplied drives into one, and on
// the target it deletes an array the UI itself authors and merely warns about.
// This reader is the one the legacy CLI paths use, so it must reach the SAME verdict as the app
// reader on every one of those inputs — that equality is what design_lower_jet_test pins.
// The E12γ THREE-way XOR survives unchanged in SHAPE: the two numeric drives are counted by
// SUPPLIED-ness, `fromCycle` by the literal `true` that engages it, and the count must be 1.
// `circulationRatio` also keeps its E12γ whole-block rejection — the plate engine never reads it,
// so there is no engine authority to hard-drop an out-of-band CR, which is precisely the condition
// the preserve rule requires.
std::optional<cryo::FloodedJetSpec> carryJetSpec(const nlohmann::ordered_json& doc) {
  if (!doc.is_object() || !doc.contains("plate") || !doc["plate"].is_object()) return std::nullopt;
  const nlohmann::ordered_json& plate = doc["plate"];
  if (!plate.contains("jet")) return std::nullopt;
  const nlohmann::ordered_json& j = plate["jet"];
  auto finiteNum = [](const nlohmann::ordered_json& v) {
    return v.is_number() && std::isfinite(v.get<double>());
  };
  auto finitePos = [&](const nlohmann::ordered_json& v) {
    return finiteNum(v) && v.get<double>() > 0.0;
  };
  // SUPPLIED = present, not null, and finite numeric; wrongType = present but not finite numeric.
  auto supplied = [&](const char* key) {
    return j.contains(key) && !j[key].is_null() && finiteNum(j[key]);
  };
  auto wrongType = [&](const char* key) {
    return j.contains(key) && !j[key].is_null() && !finiteNum(j[key]);
  };
  if (!j.is_object()) return std::nullopt;
  if (!j.contains("jets") || !finiteNum(j["jets"])) return std::nullopt;
  const double jets = j["jets"].get<double>();
  if (jets < 1.0 || jets > static_cast<double>(cryo::FLOODED_JET_COUNT_MAX) ||
      jets != std::floor(jets))
    return std::nullopt;
  if (!j.contains("nozzleDiameter") || !finitePos(j["nozzleDiameter"])) return std::nullopt;
  if (!j.contains("pitch") || !finitePos(j["pitch"])) return std::nullopt;
  if (!j.contains("standoff") || !finiteNum(j["standoff"]) || j["standoff"].get<double>() < 0)
    return std::nullopt;
  if (!j.contains("target") || !j["target"].is_object()) return std::nullopt;
  const nlohmann::ordered_json& t = j["target"];
  for (const char* key : {"x", "y", "w", "d"}) {
    if (!t.contains(key) || !finiteNum(t[key])) return std::nullopt;
  }
  // E12ε F7: NO sign test on w/d — the engine hard-drops a non-positive extent as TargetRange.
  // E12ε F6: the drive XOR is on KEY PRESENCE, matching resolveDrive's has_value().
  if (wrongType("nozzleVelocity") || wrongType("volumetricFlow")) return std::nullopt;
  const bool hasVel = supplied("nozzleVelocity");
  const bool hasFlow = supplied("volumetricFlow");
  // E12γ (R1): the drive is a THREE-way XOR. `fromCycle` counts as a drive here even though this
  // path can never resolve it — a design lowered for the legacy CLI runs plate-local, where the
  // engine's FromCycleUnresolved hard-drop is the honest answer AND the visible one (a
  // JET_CHF_DROPPED warning naming the reason). That is exactly why the block is carried rather
  // than dropped: dropping it here would restore the silent-feature-loss this reader exists to
  // close. Only a literal `true` engages the drive — any other JSON value is not a drive.
  const bool hasCycle =
      j.contains("fromCycle") && j["fromCycle"].is_boolean() && j["fromCycle"].get<bool>();
  if (static_cast<int>(hasVel) + static_cast<int>(hasFlow) + static_cast<int>(hasCycle) != 1)
    return std::nullopt;  // two of three, or none ⇒ the drive XOR is violated
  // circulationRatio rides the from-cycle drive only. Out of [1, 10] — or present with a
  // non-from-cycle drive, where it would silently do nothing — is MALFORMED for the whole block,
  // NOT a dropped key like chfMultiplier: a CR the user did not mean resolves a WRONG FLOW, and a
  // wrong flow is a wrong ceiling. The plate engine never reads CR; the coupled resolver repeats
  // the closed range as defense in depth for callers of the public coupled API.
  std::optional<double> circulationRatio;
  if (j.contains("circulationRatio")) {
    if (!hasCycle || !finiteNum(j["circulationRatio"])) return std::nullopt;
    const double cr = j["circulationRatio"].get<double>();
    if (!(cr >= 1.0) || !(cr <= 10.0)) return std::nullopt;
    circulationRatio = cr;
  }

  cryo::FloodedJetSpec spec;
  spec.jets = static_cast<int>(jets);
  spec.nozzleDiameter = j["nozzleDiameter"].get<double>();
  spec.pitch = j["pitch"].get<double>();
  spec.standoff = j["standoff"].get<double>();
  spec.target = cryo::FloodedJetTarget{t["x"].get<double>(), t["y"].get<double>(),
                                       t["w"].get<double>(), t["d"].get<double>()};
  if (hasVel) spec.nozzleVelocity = j["nozzleVelocity"].get<double>();
  else if (hasFlow) spec.volumetricFlow = j["volumetricFlow"].get<double>();
  else spec.fromCycle = true;
  spec.circulationRatio = circulationRatio;
  // E12ε F5: the labeled escape hatch rides present-IFF-authored and is carried VERBATIM — the
  // engine owns the cap, the floor AND the refusal, and says so in its own warning.
  if (wrongType("chfMultiplier")) return std::nullopt;
  if (supplied("chfMultiplier")) spec.chfMultiplier = j["chfMultiplier"].get<double>();
  return spec;
}

}  // namespace

void resolveSourceBodyComponents(PlateSimInput& input,
                                 const std::vector<cryo::TriangleMesh>& components,
                                 const std::vector<int>& hiddenComponents) {
  if (std::none_of(input.sourceBodies.begin(), input.sourceBodies.end(),
                   [](const auto& body) { return body.component.has_value(); })) return;
  input.sourceBodyComponents.clear();
  input.sourceBodyComponents.resize(components.size());
  if (components.empty()) return;  // no import: engine emits the named unresolved refusal
  TriangleMesh plateMesh;
  for (std::size_t i = 0; i < components.size(); ++i) {
    if (std::find(hiddenComponents.begin(), hiddenComponents.end(), static_cast<int>(i)) !=
        hiddenComponents.end()) continue;
    const bool tagged = std::any_of(input.sourceBodies.begin(), input.sourceBodies.end(),
        [&](const auto& body) { return body.component == static_cast<int>(i); });
    if (tagged && !components[i].positions.empty()) input.sourceBodyComponents[i] = components[i];
    if (!tagged) plateMesh.positions.insert(plateMesh.positions.end(),
        components[i].positions.begin(), components[i].positions.end());
  }
  input.mesh = std::move(plateMesh);
  if (!input.mesh.positions.empty()) {
    const auto plateBounds = meshBounds(input.mesh);
    for (auto& body : input.sourceBodies) {
      if (!body.component || *body.component < 0 ||
          static_cast<std::size_t>(*body.component) >= input.sourceBodyComponents.size()) continue;
      const auto& component = input.sourceBodyComponents[static_cast<std::size_t>(*body.component)];
      if (!component) continue;
      const auto bounds = meshBounds(*component);
      body.x = bounds.min[0] - plateBounds.min[0];
      body.y = bounds.min[1] - plateBounds.min[1];
      body.w = bounds.max[0] - bounds.min[0];
      body.d = bounds.max[1] - bounds.min[1];
      body.h = bounds.max[2] - bounds.min[2];
    }
  }
}

DesignLowerResult lowerDesign(const cryo::DesignFile& design,
                              std::optional<cryo::TriangleMesh> meshOverride,
                              const std::vector<cryo::TriangleMesh>* importedComponents,
                              const std::vector<int>* hiddenComponents) {
  DesignLowerResult out;
  const auto& plate = design.plate();
  if (!plate.present) {
    out.error = "Design file has no plate section to solve.";
    return out;
  }

  PlateSimInput input;
  const auto& plateDocument = design.document()["plate"];
  // mutableDocument() may have patched policy after open(); validate again at lowering.
  if (plateDocument.contains("discretization")) {
    try {
      input.discretization = nlohmann::json(plateDocument["discretization"]).get<DiscretizationSpec>();
    } catch (const std::exception& e) {
      out.error = std::string("E16_DISCRETIZATION_INVALID: ") + e.what();
      return out;
    }
  }
  std::vector<TriangleMesh> embeddedComponents;
  std::vector<int> embeddedHidden;
  // E18 2A.7 (F1-gen-ports-stored): the port bands a readable plate.generator block derives, set
  // when the plate solved here is the one that block builds (regenerated below, or embedded direct
  // geometry byte-equal to it). They replace the stored channels.inlet / .outlet, exactly as
  // AppState::loadDesign adopts them, so the app and the CLI solve the same ports.
  std::optional<std::pair<PortBox, PortBox>> derivedPorts;
  bool embeddedDirect = false;
  const bool hasEmbedded = plateDocument.is_object() && plateDocument.contains("geometry");
  if (hasEmbedded) {
    const auto& geometry = plateDocument["geometry"];
    if (geometry.is_object() && geometry.contains("unresolvedBindings")) {
      const auto& bindings = geometry["unresolvedBindings"];
      if (!bindings.is_array() || bindings.size() > kMaxProjectGeometryTriangles) {
        out.error = "Malformed geometry binding review."; return out;
      }
      for (const auto& binding : bindings) {
        if (!binding.is_object() || !binding.contains("bodyId") || !binding["bodyId"].is_string() ||
            !binding.contains("fingerprint") || !binding["fingerprint"].is_string() ||
            !binding.contains("reason") || !binding["reason"].is_string()) {
          out.error = "Malformed geometry binding review entry."; return out;
        }
        const auto id = binding["bodyId"].get<std::string>();
        if (id.empty() || std::any_of(plate.sourceBodies.begin(), plate.sourceBodies.end(),
            [&](const auto& body) { return body.id == id; })) {
          out.error = "Geometry revision needs review in the app before solving."; return out;
        }
      }
    }
    if (meshOverride && !importedComponents) {
      out.error = "An embedded project cannot use an unchecked --mesh override. Reimport the revision in the app or use --import-stl to verify its component mappings.";
      return out;
    }
    if (!meshOverride && !importedComponents) {
      TriangleMesh raw;
      bool imported = false;
      if (!readProjectGeometryMesh(geometry, raw, imported, out.error)) return out;
      if (imported) {
        std::string face = "-z";
        bool center = false;
        if (plateDocument.contains("meshImport") && plateDocument["meshImport"].is_object()) {
          const auto& settings = plateDocument["meshImport"];
          if (settings.contains("loadFace") && settings["loadFace"].is_string()) face = settings["loadFace"].get<std::string>();
          center = settings.contains("center") && settings["center"].is_boolean() && settings["center"].get<bool>();
          if (settings.contains("hiddenBodies") && settings["hiddenBodies"].is_array())
            for (const auto& index : settings["hiddenBodies"]) if (index.is_number()) {
              const double value = index.get<double>();
              if (std::isfinite(value) && value == std::floor(value) && value >= 0 && value < 10000)
                embeddedHidden.push_back(static_cast<int>(value));
            }
        }
        if (face == "+z") raw = rotateMesh90(raw,RotAxis::X,2);
        else if (face == "-y") raw = rotateMesh90(raw,RotAxis::X,1);
        else if (face == "+y") raw = rotateMesh90(raw,RotAxis::X,3);
        else if (face == "+x") raw = rotateMesh90(raw,RotAxis::Y,1);
        else if (face == "-x") raw = rotateMesh90(raw,RotAxis::Y,3);
        embeddedComponents = splitComponents(raw);
        auto hidden = [&](std::size_t i) { return std::find(embeddedHidden.begin(), embeddedHidden.end(), static_cast<int>(i)) != embeddedHidden.end(); };
        for (std::size_t i = 0; i < embeddedComponents.size(); ++i) if (!hidden(i))
          input.mesh.positions.insert(input.mesh.positions.end(),embeddedComponents[i].positions.begin(),embeddedComponents[i].positions.end());
        if (center && !input.mesh.positions.empty()) {
          const auto bounds = meshBounds(input.mesh);
          const double x = -(bounds.min[0] + bounds.max[0]) / 2;
          const double y = -(bounds.min[1] + bounds.max[1]) / 2;
          const double z = -bounds.min[2];
          if (x != 0 || y != 0 || z != 0) {
            input.mesh = translateMesh(input.mesh,x,y,z);
            for (auto& component : embeddedComponents) component = translateMesh(component,x,y,z);
          }
        }
        for (const auto& body : plate.sourceBodies) if (body.component &&
            (*body.component < 0 || static_cast<std::size_t>(*body.component) >= embeddedComponents.size())) {
          out.error = "Saved source-body component is missing. Remap it in the app before solving."; return out;
        }
      } else {
        if (std::any_of(plate.sourceBodies.begin(), plate.sourceBodies.end(), [](const auto& body) { return body.component.has_value(); })) {
          out.error = "Direct project geometry cannot resolve imported source-body component indices."; return out;
        }
        input.mesh = std::move(raw);
        embeddedDirect = true;
      }
      if (input.mesh.positions.empty()) { out.error = "Embedded geometry has no visible plate components."; return out; }
    }
  }

  // --- mesh: geometry is not serialized (only meshName). The procedural sample's sentinel name
  //     always rebuilds via generateSamplePlate (the sentinel wins so an override can't silently
  //     replace the built-in sample). Otherwise, a caller-supplied meshOverride (e.g. an STL the
  //     app imported) provides the geometry; without one, a named STL or a blank name is an error
  //     rather than a silent wrong-geometry solve. ----------------------------------------------
  const std::string meshName = plate.meshName.value_or(std::string{});
  if (hasEmbedded && !meshOverride && !importedComponents) {
    // Embedded geometry above is authoritative, including native procedural meshes.
  } else if (meshName == kSampleMeshName && !hasEmbedded) {
    input.mesh = generateSamplePlate();
  } else if (!hasEmbedded && plateDocument.is_object() && plateDocument.contains("generator")) {
    // E18 / spec 2A (2A.2): a parametric cold plate saved without its mesh (a web save drops
    // plate.geometry) is regenerated from its parameters, exactly as AppState::loadDesign does.
    // Like the sample sentinel it wins over a mesh override: the parameters are the design's
    // geometry. A block this build cannot read as version 1, or parameters that cannot be
    // generated, refuse with a named error rather than solving some other plate.
    const ColdPlateSpecParse parsed = parseColdPlateSpec(plateDocument["generator"]);
    if (!parsed.spec.has_value()) {
      // The version is named from its JSON text, not converted: an unsigned value above
      // LLONG_MAX would wrap through get<long long>() and name a negative version. (The parser's
      // own error is not reused: it ends "the embedded mesh is used", which is false here.)
      const auto& block = plateDocument["generator"];
      const bool otherVersion = block.is_object() && block.contains("version") &&
          block["version"].is_number_integer() &&
          block["version"].dump() != std::to_string(kColdPlateSpecVersion);
      out.error = otherVersion
          ? "Design plate.generator is version " + block["version"].dump() +
                ", which this build cannot read (it reads version " +
                std::to_string(kColdPlateSpecVersion) +
                "), and the design embeds no plate geometry to solve instead."
          : std::string("Design plate.generator cannot be read as version 1 cold plate parameters, "
                        "and the design embeds no plate geometry to solve instead.");
      return out;
    }
    GeneratedColdPlate generated = generateColdPlate(*parsed.spec);
    if (!generated.ok()) {
      out.error = "Design plate.generator cannot be generated: " + generated.error->message +
                  " The design embeds no plate geometry to solve instead.";
      return out;
    }
    if (std::any_of(plate.sourceBodies.begin(), plate.sourceBodies.end(), [](const auto& body) { return body.component.has_value(); })) {
      out.error = "Generated plate geometry cannot resolve imported source-body component indices."; return out;
    }
    derivedPorts = std::make_pair(generated.inlet, generated.outlet);
    input.mesh = std::move(generated.mesh);
  } else if (meshOverride.has_value()) {
    input.mesh = std::move(*meshOverride);
  } else if (meshName.empty()) {
    out.error = "Design does not name a mesh; the native standalone can only rebuild the "
                "procedural sample plate and never auto-substitutes geometry (the web solves the "
                "in-session mesh, which this shell has none of).";
    return out;
  } else {
    out.error = "Design references imported mesh \"" + meshName +
                "\"; supply it with --mesh <file.stl> (the design stores only the mesh name, not "
                "the geometry — the native standalone otherwise rebuilds only the procedural "
                "sample plate).";
    return out;
  }

  if (embeddedDirect && plateDocument.contains("generator")) {
    const ColdPlateSpecParse parsed = parseColdPlateSpec(plateDocument["generator"]);
    if (parsed.spec.has_value()) {
      const GeneratedColdPlate generated = generateColdPlate(*parsed.spec);
      if (generated.ok() && generated.mesh.positions == input.mesh.positions)
        derivedPorts = std::make_pair(generated.inlet, generated.outlet);
    }
  }

  // --- scalar plate fields (file value, else web default) ------------------------------------
  input.material = plate.material.value_or(PlateMaterial{"Copper", 390.0});
  input.hCoolant = plate.hCoolant.value_or(kDefaultHCoolant);
  input.wettedMode = plate.wettedMode.value_or(WettedMode::InternalChannels);
  // v5 (E4): file value, else the web default (defaultPlateLabState().floodLevel = 0.5) — the
  // same value_or idiom as the scalars above, so beginRunPlate ≡ lowerDesign field-for-field
  // (the plate_e2e_ui --check-input-vs-lower clause). Solve guarded until P2.
  input.floodLevel = plate.floodLevel.value_or(0.5);
  // v5 amendment (E4/P2): absent ⇒ 0.0 (canonical-absent — adiabatic vapor space), the SAME
  // rule as AppState adoption, so --check-input-vs-lower stays field-for-field.
  input.floodVaporH = plate.floodVaporH.value_or(0.0);
  input.voxelSize = plate.voxelSize.value_or(kDefaultVoxelSize);
  input.load = plate.load.value_or(LoadMap{});
  // E8/α (D-E8-8, review persistence MAJOR-2): the meshed-IHS slab is PERSISTED (not runtime-only
  // like solveFor), so lowering must carry it — the web twin derivePlateInput and the interactive
  // AppState::plateInput() both post-assign it; dropping it here lowered slab designs to FLAT
  // plates (silently wrong physics on the legacy CLI). The PlateView optional is already the
  // sanitized value; absent stays absent (byte-identical legacy lowering).
  input.ihsBlock = plate.ihsBlock;
  // E13/P0 (D-E13-9): source bodies + interfaces are PERSISTED plate-section arrays — carried like
  // ihsBlock (empty stays empty ⇒ byte-identical legacy lowering).
  input.sourceBodies = plate.sourceBodies;
  input.interfaces = plate.interfaces;
  if (meshName != kSampleMeshName || !embeddedComponents.empty() || importedComponents != nullptr) {
    if (!embeddedComponents.empty()) {
      resolveSourceBodyComponents(input, embeddedComponents, embeddedHidden);
    } else if (importedComponents != nullptr) {
      resolveSourceBodyComponents(input, *importedComponents,
                                  hiddenComponents ? *hiddenComponents : std::vector<int>{});
    } else if (std::any_of(input.sourceBodies.begin(), input.sourceBodies.end(),
                          [](const auto& b) { return b.component.has_value(); })) {
      // Raw legacy overrides have no hidden components; the CLI refuses transformed/hidden
      // imports before reaching this path. Never split an app's filtered merged mesh.
      resolveSourceBodyComponents(input, splitComponents(input.mesh));
    }
  }
  // D-V4-2 / D-V4-7: the cell-cap overrides are PERSISTED optionals too, and were the only modeled
  // PlateView fields this lowering dropped — so a design authoring `maxSolidCells` solved on
  // --run-plate (AppState::plateInput() post-assigns both, mirroring the web derivePlateInput at
  // src/store/plateInput.ts:425/427) but was refused at the default solid-cell cap of that time
  // (600,000; E19 no-cap removed the default) on every legacy-CLI path that lowers through here
  // (--solve-async / --dump-field / --dump-3d). Absent stays absent, so legacy lowering is
  // byte-identical.
  input.maxTotalCells = plate.maxTotalCells;
  input.maxSolidCells = plate.maxSolidCells;

  // Tcoolant: the native standalone has no cycle solve, so selectEffectiveTcoolant always falls
  // back to TcoolantManual — regardless of TcoolantMode ("fromCycle" degrades to it).
  input.Tcoolant = plate.tcoolantManual.value_or(kDefaultTcoolantK);

  if (!(input.voxelSize > 0) || !std::isfinite(input.voxelSize)) {
    out.error = "Design plate.voxelSize must be a positive length in metres.";
    return out;
  }

  // --- channels (E1): mirror plateInput.ts selectEffectiveChannelSpec (no-cycle context) -------
  // E4/P2 + E7δ (web parity): flooded AND bath replace the E1 march — the selector returns null
  // in floodedPool OR bath mode, so a flooded/bath design with a stale enabled channels config
  // must lower with channels ABSENT (and must not hard-error on unresolvable channel fields the
  // web ignores). Without the `!= Bath` guard a bath design would attach a stale ChannelFlowSpec
  // and diverge from AppState::plateInput() (which excludes channels in bath mode).
  DesignFile::ChannelsUIView ui = design.channelsUI();
  if (derivedPorts.has_value()) {  // E18 2A.7: a generated plate's ports are the derived bands
    ui.inlet = PortRegion{derivedPorts->first};
    ui.outlet = PortRegion{derivedPorts->second};
  }
  if (input.wettedMode != WettedMode::FloodedPool && input.wettedMode != WettedMode::Bath &&
      ui.enabled && ui.inlet.has_value() && ui.outlet.has_value()) {
    if (ui.phase == ChannelPhase::SinglePhase) {
      // Single-phase coolant: use the authored fluid name, or the legacy Water default, just as
      // AppState::effectiveChannelSpec does. The cycle/manual source does not select this fluid.
      // The caller resolves inletTemperature → inletEnthalpy off a LiquidPropTable (not a SatTable),
      // so needsSatTable stays false; a bare mdot/pressure guard mirrors the web selector's null.
      if (ui.mdotManual > 0 && ui.inletPressureManual > 0) {
        ChannelFlowSpec spec;
        spec.refrigerant = ui.fluid.has_value() ? coolantFluidName(*ui.fluid) : "Water";
        spec.mdotTotal = ui.mdotManual;
        spec.inletPressure = ui.inletPressureManual;
        spec.inletEnthalpy = 0.0;
        spec.inlet = *ui.inlet;
        spec.outlet = *ui.outlet;
        spec.phase = ChannelPhase::SinglePhase;
        spec.inletTemperature = ui.inletTemperature;
        input.channels = std::move(spec);
      }
      // else: mdot/pressure non-positive ⇒ effectiveChannelSpec returns null ⇒ E0 (web parity).
    } else if (ui.phase == ChannelPhase::Supercritical) {
      // E7ζ supercritical (D-E7-25 — EXPERIMENTAL, integration Part 3): fixed CO₂, inletTemperature
      // + mass flow + operating pressure — never reads the cycle/manual source. The prep validates
      // P > Pcrit and resolves inletTemperature → inletEnthalpy off a SupercriticalPropTable (not a
      // SatTable), so needsSatTable stays false. Third mirror of selectEffectiveChannelSpec /
      // effectiveChannelSpec (the δ design_lower mirror rule).
      if (ui.mdotManual > 0 && ui.inletPressureManual > 0) {
        ChannelFlowSpec spec;
        spec.refrigerant = "R744";
        spec.mdotTotal = ui.mdotManual;
        spec.inletPressure = ui.inletPressureManual;
        spec.inletEnthalpy = 0.0;
        spec.inlet = *ui.inlet;
        spec.outlet = *ui.outlet;
        spec.phase = ChannelPhase::Supercritical;
        spec.inletTemperature = ui.inletTemperature;
        input.channels = std::move(spec);
      }
      // else: mdot/pressure non-positive ⇒ effectiveChannelSpec returns null ⇒ E0 (web parity).
    } else if (ui.source == "manual") {
      // Web: refrigerant = refrigerantManual ?? the COMPRESSOR NODE's refrigerant. The native
      // DesignFile does not reify the builder graph, so when refrigerantManual is unset we cannot
      // tell whether the web would have resolved a refrigerant from the compressor (⇒ E1 march) or
      // not (⇒ E0). Fail loudly rather than silently solving E0 — silent wrong-physics is the
      // worse outcome for a design that explicitly enabled channels.
      const bool haveRefrigerant = ui.refrigerantManual.has_value() && !ui.refrigerantManual->empty();
      if (!haveRefrigerant) {
        out.error = "Design enables channels but channels.refrigerantManual is unset; the native "
                    "standalone resolves the channel refrigerant only from refrigerantManual (the "
                    "web also reads it from the compressor node, which this shell does not model). "
                    "Set channels.refrigerantManual, or disable channels to solve E0.";
        return out;
      }
      if (ui.mdotManual > 0 && ui.inletPressureManual > 0) {
        ChannelFlowSpec spec;
        spec.refrigerant = *ui.refrigerantManual;
        spec.mdotTotal = ui.mdotManual;
        spec.inletPressure = ui.inletPressureManual;
        spec.inletEnthalpy = 0.0;  // caller resolves from inletQuality via the built sat table
        spec.inletQuality = std::min(1.0, std::max(0.0, ui.inletQualityManual));
        spec.inlet = *ui.inlet;
        spec.outlet = *ui.outlet;
        spec.correlation = ui.correlation;
        input.channels = std::move(spec);
        out.needsSatTable = true;
      }
      // else: mdot/pressure non-positive ⇒ effectiveChannelSpec returns null ⇒ E0. Faithful: the
      // web sees the same values here and also degrades (no graph dependency for these).
    }
    // source == "fromCycle": no low loop natively ⇒ effectiveChannelSpec returns null ⇒ E0.
  }

  // --- flooded pool (E4/P2): mirror plateInput.ts selectEffectiveFloodedSpec (no cycle) --------
  if (ui.enabled && ui.phase == ChannelPhase::SinglePhase && !input.channels &&
      input.wettedMode != WettedMode::FloodedPool && input.wettedMode != WettedMode::Bath &&
      std::any_of(input.load.sources.begin(), input.load.sources.end(),
                  [](const HeatSourceRect& s) { return s.tec.has_value(); })) {
    out.error = "A water-cooled TEC requires both channel ports, positive flow and inlet pressure.";
    return out;
  }
  // The pool spec reuses the channels source keys (source/refrigerantManual/
  // inletPressureManual); it does NOT depend on channels.enabled or the port regions —
  // floodedPool has no hydraulics. Unlike channels, floodedPool NEVER falls back to another
  // mode, so an unresolvable source here is a LOUD lowering error rather than a doomed solve.
  if (input.wettedMode == WettedMode::FloodedPool) {
    if (ui.source == "manual") {
      // Web: refrigerant = refrigerantManual ?? the COMPRESSOR NODE's refrigerant. The native
      // DesignFile does not reify the builder graph (same limitation as the channels manual
      // path above) — fail loudly rather than silently solving nothing.
      const bool haveRefrigerant = ui.refrigerantManual.has_value() && !ui.refrigerantManual->empty();
      if (!haveRefrigerant) {
        out.error = "Design uses the floodedPool wetted mode with a manual pool source but "
                    "channels.refrigerantManual is unset; the native standalone resolves the pool "
                    "refrigerant only from refrigerantManual (the web also reads it from the "
                    "compressor node, which this shell does not model). Set "
                    "channels.refrigerantManual, or switch the wetted mode.";
        return out;
      }
      if (ui.inletPressureManual > 0) {
        input.flooded = FloodedPoolSpec{*ui.refrigerantManual, ui.inletPressureManual, std::nullopt};
        // E12β (D-E12-3): the OPT-IN jet array, carried verbatim off the app-owned `plate.jet`
        // block — the same value AppState::effectiveFloodedSpec() lowers, so a saved jet design
        // solves the same problem on the CLI as it does in the app. Absent ⇒ the byte-identical
        // pre-E12 pool spec. See carryJetSpec above.
        input.flooded->jet = carryJetSpec(design.document());
        out.needsSatTable = true;
      }
      // else: pressure non-positive ⇒ effectiveFloodedSpec returns null on the web too; the
      // solve then dies with the engine's own critical FLOODED_SOURCE_MISSING (never E0).
    } else {
      // source == "fromCycle": the headless standalone has no cycle solve, so a cycle-sourced
      // pool can never resolve — every solve would die with FLOODED_SOURCE_MISSING. Fail
      // loudly at lowering instead of shipping a doomed input (never silently degrade).
      out.error = "Design uses the floodedPool wetted mode with a cycle-sourced pool "
                  "(channels.source \"fromCycle\"), but the native standalone has no cycle solve "
                  "to read the pool refrigerant/pressure from. Set channels.source to \"manual\" "
                  "with channels.refrigerantManual + channels.inletPressureManual, or switch the "
                  "wetted mode.";
      return out;
    }
  }

  // --- bath (E7δ): mirror plateInput.ts selectEffectiveBathSpec / AppState::effectiveBathSpec ---
  // The bath family (LN2 pot / dry-ice bath) re-derives its runtime-only BathSpec from the same
  // persisted channels-UI bath keys the interactive path reads. A bath needs a top-seal to
  // classify its interior cavity (VOID_INTERNAL, D-E7-18); without one the spec stays absent and
  // the engine emits its own critical BATH_SOURCE_MISSING (never falls back to another mode) —
  // byte-for-byte the interactive-path discrimination, so beginRunPlate ≡ lowerDesign
  // field-for-field on a bath design (the plate_e2e_ui --check-input-vs-lower clause). `pressure`
  // is carried for NucleatePool, `bathTemp` for NaturalConvection (the discriminated closure).
  if (input.wettedMode == WettedMode::Bath && ui.bathSeal.has_value()) {
    BathSpec spec;
    spec.family = ui.bathFamily;
    spec.fluid = ui.bathFluid;
    if (ui.bathPouredBasis == "mass") {
      spec.poured.massKg = ui.bathPouredValue;
    } else {
      spec.poured.volumeM3 = ui.bathPouredValue;
    }
    spec.seal = *ui.bathSeal;
    // E7ε (D-E7-22): post-assign loop only for a closed-loop NUCLEATEPOOL bath — absent ⇒ Open,
    // byte-identical (mirror of selectEffectiveBathSpec / effectiveBathSpec, so a saved closed-loop
    // bath lowers identically). A naturalConvection bath has no vapor loop to close, so a stray
    // Closed coerces to Open here (ui#2); the sanitizer normalizes the stored key too (lockstep).
    if (ui.bathLoop == BathLoop::Closed && ui.bathFamily == BathFamily::NucleatePool) {
      spec.loop = BathLoop::Closed;
    }
    if (ui.bathFamily == BathFamily::NucleatePool) {
      spec.pressure = ui.bathPressure;
      out.needsSatTable = true;  // Nitrogen pool table (like flooded); IPA is internal.
    } else {
      spec.bathTemp = ui.bathTemp;
    }
    input.bath = std::move(spec);
  }

  out.input = std::move(input);
  out.ok = true;
  return out;
}

}  // namespace cryo::plate
