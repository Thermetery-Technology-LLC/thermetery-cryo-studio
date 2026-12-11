// ============================================================================================
// app_state.cpp — native application state transitions, solver admission, and design-file
// composition. State mutations are synchronous; asynchronous cycle/plate execution uses the
// begin/finish/fail split declared in app_state.hpp and completed by the application shell.
//
// Persistence uses DesignFile's backing document: graph, ambient, and workshop patch through
// graph_io; this file serializes the modeled plate section then delegates its ownership-aware
// document merge to plate_document_patch. Untouched document extensions remain intact. SI units
// throughout; user-visible error strings are part of the application contract.
// ============================================================================================
#include "cryo/app/app_state.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>   // stderr orphan-profile warning (review F-6)
#include <functional>  // E17 1B.7: writeDesignWith
#include <limits>
#include <stdexcept>
#include <set>
#include <utility>

#include <nlohmann/json.hpp>

#include "coolant_fluid_json.hpp"  // E15/M0: coolantFluidSpecToOjson (channels.fluid)
#include "secondary_loop_json.hpp"  // E15/M1: plate.loop.{lines, pump, sink} parse / write

#include "cryo/app/compile.hpp"     // compileGraph (beginRunCycle)
#include "cryo/app/loadmap.hpp"     // totalPlatePower, carryPlateItemsWithDatum
#include "cryo/plate/channels/label.hpp"  // classifyVoidsSealed/labelComponents (F10 load guard)
#include "cryo/plate/design_lower.hpp"    // kSampleMeshName (the E12β pool presets' sentinel mesh)
#include "cryo/plate/adaptive_plate.hpp"
#include "cryo/plate/simulate.hpp"     // E19 no-cap: hostMemoryStageARefusal (Run)
#include "cryo/conduction_memory.hpp"  // E19 no-cap: uniformHostBytes (the Run-time cavity check)
#include "cryo/plate/sample.hpp"    // generateBathPotMesh (E7δ design presets)
#include "cryo/plate/stl.hpp"       // rotateMesh90/translateMesh/splitComponents (deriveImportedMesh)
#include "cryo/plate/voxelize.hpp"  // voxelize (F10 load-path void-classification guard)
#include "design_file.hpp"          // cryo::DesignFile (private core header)
#include "graph_io.hpp"             // readGraph/patchGraph/patchAmbient
#include "json_adapters.hpp"        // to_json for PlateMaterial / LoadMap / PortRegion
#include "plate_document_patch.hpp"  // ownership-aware merge of the persisted plate section
#include "geometry_document_json.hpp"
#include "edit_history.hpp"        // E17 1B.1: DocumentHistory and its slices

namespace cryo::app {

using ojson = nlohmann::ordered_json;

namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();

// ---- serializeDesign plate-section encoders (web serializeDesign key order) -----------------
// The plate patch is NOT owned by graph_io (which only touches nodes/edges/ambient); we write
// it here via mutableDocument(), compare-then-write so an unchanged plate section leaves the
// document byte-identical (integer tokens, "Infinity", etc. survive) — the round-trip gate.

// PortRegion -> ordered_json in the web key order (shape first). nullopt encodes JSON null
// (channels.inlet/outlet are `PortRegion | null`, serialized as null when unset).
ojson portRegionToOjson(const std::optional<PortRegion>& region) {
  if (!region.has_value()) return ojson(nullptr);
  ojson j = ojson::object();
  std::visit(
      [&](const auto& r) {
        using T = std::decay_t<decltype(r)>;
        if constexpr (std::is_same_v<T, PortBox>) {
          j["shape"] = "box";
          j["min"] = ojson::array({r.min[0], r.min[1], r.min[2]});
          j["max"] = ojson::array({r.max[0], r.max[1], r.max[2]});
        } else if constexpr (std::is_same_v<T, PortSphere>) {
          j["shape"] = "sphere";
          j["center"] = ojson::array({r.center[0], r.center[1], r.center[2]});
          j["radius"] = r.radius;
        }
      },
      *region);
  return j;
}

// LoadMap -> ordered_json { sources: [...] } in HeatSourceRect field order, including optional
// label/contact/TEC/TIM/face keys only when present. Mirrors the web
// serializeDesignFile, which stringifies the raw HeatSourceRect (tec rides on the load subtree).
ojson loadMapToOjson(const LoadMap& load) {
  ojson sources = ojson::array();
  for (const auto& s : load.sources) {
    ojson sj = ojson::object();
    sj["x"] = s.x;
    sj["y"] = s.y;
    sj["w"] = s.w;
    sj["d"] = s.d;
    sj["power"] = s.power;
    if (s.label.has_value()) sj["label"] = *s.label;
    if (s.contactResistance.has_value()) sj["contactResistance"] = *s.contactResistance;  // E5/α
    // E7γ (D-E7-11): the nested TEC sub-object. Persists by placement — this hand-rolled writer
    // must emit it explicitly (the ADL to_json(HeatSourceRect) covers the CLI/golden dump, not
    // AppState::serializeDesign). TecStageSpec field order (json_adapters to_json); `modules`
    // optional (absent ⇒ default 1). Absent tec ⇒ key absent, byte-identical to pre-E7γ.
    if (s.tec.has_value()) {
      const TecStageSpec& t = *s.tec;
      ojson tj = ojson::object();
      tj["qMax"] = t.qMax;
      tj["dtMax"] = t.dtMax;
      tj["iMax"] = t.iMax;
      tj["vMax"] = t.vMax;
      tj["thRef"] = t.thRef;
      tj["current"] = t.current;
      if (t.modules.has_value()) tj["modules"] = *t.modules;
      sj["tec"] = std::move(tj);
    }
    // E8/α (D-E8-3): split TIMs ride the raw load subtree (after tec, the struct order); emitted
    // only when present so absent ⇒ byte-identical to pre-E8. Mirrors the web raw serialization.
    if (s.tim1R.has_value()) sj["tim1R"] = *s.tim1R;
    if (s.tim2R.has_value()) sj["tim2R"] = *s.tim2R;
    // E14 (D-E14-6): the app writer owns this optional key, including for fresh/renamed sources
    // that cannot inherit it from a matched backing-document node. Absent stays byte-identical.
    if (s.face.has_value()) sj["face"] = std::string(toString(*s.face));
    sources.push_back(std::move(sj));
  }
  ojson j = ojson::object();
  j["sources"] = std::move(sources);
  return j;
}

// Deep-equal for a persisted seal PortRegion (nullopt-aware). PortBox/PortSphere carry no
// operator==, so compare the variant alternatives explicitly — mirror of the web samePortRegion.
bool samePortRegion(const std::optional<PortRegion>& a, const std::optional<PortRegion>& b) {
  if (a.has_value() != b.has_value()) return false;
  if (!a.has_value()) return true;
  if (a->index() != b->index()) return false;
  if (const auto* boxA = std::get_if<PortBox>(&*a)) {
    const auto& boxB = std::get<PortBox>(*b);
    return boxA->min == boxB.min && boxA->max == boxB.max;
  }
  const auto& sphA = std::get<PortSphere>(*a);
  const auto& sphB = std::get<PortSphere>(*b);
  return sphA.center == sphB.center && sphA.radius == sphB.radius;
}

// True when every bath UI key equals its default. The serializer omits the bath keys then so
// pre-E7δ v5 designs stay byte-identical (the floodVaporH "default ⇒ absent key" pattern; a
// runnable bath always carries a non-default seal, so its config is always persisted). Mirror of
// designFile.ts isDefaultBathConfig — the defaults are single-sourced from a default-constructed
// PlateChannelsUI{} (the struct member-initializers), the seal included, so a future default
// change can't desync the emit gate from the struct (persist#2 / regress#3).
bool isDefaultBathConfig(const PlateChannelsUI& ch) {
  const PlateChannelsUI d{};
  return ch.bathFamily == d.bathFamily && ch.bathFluid == d.bathFluid &&
         ch.bathPressure == d.bathPressure && ch.bathTemp == d.bathTemp &&
         ch.bathPouredBasis == d.bathPouredBasis && ch.bathPouredValue == d.bathPouredValue &&
         ch.bathLoop == d.bathLoop &&  // E7ε: a non-default loop persists the bath block
         samePortRegion(ch.bathSeal, d.bathSeal);
}

// PlateChannelsUI -> ordered_json in defaultPlateChannelsUI key order (plateInput.ts).
ojson channelsToOjson(const PlateChannelsUI& ch) {
  ojson j = ojson::object();
  j["enabled"] = ch.enabled;
  j["source"] = (ch.source == ChannelsSource::Manual) ? "manual" : "fromCycle";
  j["refrigerantManual"] =
      ch.refrigerantManual.has_value() ? ojson(*ch.refrigerantManual) : ojson(nullptr);
  j["mdotManual"] = ch.mdotManual;
  j["inletPressureManual"] = ch.inletPressureManual;
  j["inletQualityManual"] = ch.inletQualityManual;
  j["inlet"] = portRegionToOjson(ch.inlet);
  j["outlet"] = portRegionToOjson(ch.outlet);
  j["correlation"] =
      (ch.correlation == BoilingCorrelation::Kandlikar) ? "kandlikar" : "gungorWinterton";
  // E7β/E7ζ phase pair: rides iff phase is non-default (SinglePhase or Supercritical), so every
  // pre-δ two-phase design stays byte-identical (mirror of serializeChannelsSection). Same key
  // order as the web.
  if (ch.phase == ChannelPhase::SinglePhase || ch.phase == ChannelPhase::Supercritical) {
    j["phase"] = std::string(toString(ch.phase));
    j["inletTemperature"] = ch.inletTemperature;
  }
  // E15/M0 (D-E15-4): the coolant fluid object rides after inletTemperature, present-IFF authored
  // (absent ⇒ the shipped Water path; every pre-E15 design stays byte-identical).
  if (ch.fluid.has_value()) j["fluid"] = coolantFluidSpecToOjson(*ch.fluid);
  // E7δ bath UI keys (runtime-only BathSpec re-derived from these). Emitted iff non-default; same
  // order + encoding as the web serializer (JSON.stringify) — bathSeal null mirrors inlet/outlet.
  if (!isDefaultBathConfig(ch)) {
    j["bathFamily"] = std::string(toString(ch.bathFamily));
    j["bathFluid"] = ch.bathFluid;
    j["bathPressure"] = ch.bathPressure;
    j["bathTemp"] = ch.bathTemp;
    j["bathPouredBasis"] = ch.bathPouredBasis;
    j["bathPouredValue"] = ch.bathPouredValue;
    // E7ε vapor-loop discriminant: strictly default⇒absent (Open = default = absent), like the sp
    // pair above — so re-saving a pre-δ-final non-default-bath design does NOT insert bathLoop:"open"
    // between bathPouredValue and bathSeal (persist F3; mirror of serializeChannelsSection). A closed
    // loop is non-default ⇒ persisted; isDefaultBathConfig still gates the block on bathLoop.
    if (ch.bathLoop == BathLoop::Closed) j["bathLoop"] = std::string(toString(ch.bathLoop));
    j["bathSeal"] = portRegionToOjson(ch.bathSeal);
  }
  return j;
}

// meshImport (design v5, E4/P1) -> ordered_json in serializeDesign's key order
// (loadFace, center, hiddenBodies).
ojson meshImportToOjson(const MeshImportSettings& m) {
  ojson j = ojson::object();
  j["loadFace"] = std::string(toString(m.loadFace));
  j["center"] = m.center;
  ojson hidden = ojson::array();
  for (int i : m.hiddenBodies) hidden.push_back(i);
  j["hiddenBodies"] = std::move(hidden);
  return j;
}

// E18 / spec 2A (2A.2): the `plate.generator` block. A readable version-1 block is written from
// its spec (cryo::plate::writeColdPlateSpec, the one writer lowering and loadDesign share); any
// other block is written back from its verbatim text, unchanged. nullopt only for a block that
// carries neither (no loader produces one), which then writes no key.
std::optional<ojson> generatorBlockToOjson(const ColdPlateGeneratorBlock& block) {
  if (block.spec.has_value()) return ojson(cryo::plate::writeColdPlateSpec(*block.spec));
  ojson parsed = ojson::parse(block.verbatim, nullptr, /*allow_exceptions=*/false);
  if (parsed.is_discarded()) return std::nullopt;
  return parsed;
}

// Whole plate section -> ordered_json in serializeDesign's key order (material, hCoolant,
// TcoolantMode, TcoolantManual, wettedMode, floodLevel, [floodVaporH,] voxelSize, load,
// meshName, meshImport, channels — floodLevel/meshImport are v5, E4/P1; floodVaporH is the
// v5 amendment, E4/P2, emitted iff > 0: the canonical form of 0 is an ABSENT key, which
// keeps every pre-P2 v5 fixture byte-identical). meshName is `string | null` (null when the
// session has no mesh name).
// E9/α (D-E9-12): parse the `plate.transient` spec block with validation (malformed ⇒ nullopt —
// the ihsBlock "malformed stays absent" rule). durationS/dtMaxS must be finite > 0; every optional
// adopts a finite/typed value only (else absent ⇒ engine default). Read from the raw document at
// the app seam (cryo_core's PlateView never models cryo::plate config).
std::optional<PlateTransientConfig> parseTransientConfig(const ojson& t) {
  auto finiteNum = [](const ojson& j) { return j.is_number() && std::isfinite(j.get<double>()); };
  auto finitePos = [&](const ojson& j) { return finiteNum(j) && j.get<double>() > 0.0; };
  if (!t.is_object()) return std::nullopt;
  if (!t.contains("durationS") || !finitePos(t["durationS"])) return std::nullopt;
  if (!t.contains("step") || !t["step"].is_object()) return std::nullopt;
  const ojson& step = t["step"];
  if (!step.contains("dtMaxS") || !finitePos(step["dtMaxS"])) return std::nullopt;

  PlateTransientConfig tc;
  tc.durationS = t["durationS"].get<double>();
  tc.dtMaxS = step["dtMaxS"].get<double>();
  if (step.contains("refineAfterBreakpoint") && step["refineAfterBreakpoint"].is_number())
    tc.refineAfterBreakpoint = step["refineAfterBreakpoint"].get<int>();
  if (step.contains("maxSteps") && step["maxSteps"].is_number())
    tc.maxSteps = step["maxSteps"].get<int64_t>();
  if (t.contains("frames") && t["frames"].is_object()) {
    const ojson& fr = t["frames"];
    if (fr.contains("budgetBytes") && fr["budgetBytes"].is_number())
      tc.frameBudgetBytes = fr["budgetBytes"].get<int64_t>();
    if (fr.contains("keyframeStride") && fr["keyframeStride"].is_number())
      tc.keyframeStride = fr["keyframeStride"].get<int64_t>();
    if (fr.contains("keepPeak") && fr["keepPeak"].is_boolean())
      tc.keepPeak = fr["keepPeak"].get<bool>();
  }
  if (t.contains("junctionLimitK") && finiteNum(t["junctionLimitK"]))
    tc.junctionLimitK = t["junctionLimitK"].get<double>();
  if (t.contains("maxStepCellProduct") && t["maxStepCellProduct"].is_number())
    tc.maxStepCellProduct = t["maxStepCellProduct"].get<int64_t>();
  // E9/β (D-E9β-1): the pool posture block. Only the spelled "dynamic" engages β; anything
  // else (absent, malformed, unknown spelling) stays frozen — the α behavior, never a guess.
  if (t.contains("pool") && t["pool"].is_object()) {
    const ojson& pool = t["pool"];
    if (pool.contains("posture") && pool["posture"].is_string() &&
        pool["posture"].get<std::string>() == "dynamic")
      tc.poolDynamic = true;
    if (tc.poolDynamic && pool.contains("macroStepK") && pool["macroStepK"].is_number())
      tc.poolMacroStepK = pool["macroStepK"].get<int64_t>();
  }
  // E9/γ (D-E9γ-6): the EXPERIMENTAL gamma block. Only a literal-true "enabled" engages γ
  // (absent/malformed/false stays off — never a guess); knobs adopt finite values only (the
  // engine refuses out-of-range values loudly — TRANSIENT_BAD_SPEC, the NEW-3 posture).
  if (t.contains("gamma") && t["gamma"].is_object()) {
    const ojson& g = t["gamma"];
    if (g.contains("enabled") && g["enabled"].is_boolean() && g["enabled"].get<bool>())
      tc.gammaEnabled = true;
    if (tc.gammaEnabled) {
      if (g.contains("tauPulldownS") && finiteNum(g["tauPulldownS"]))
        tc.gammaTauPulldownS = g["tauPulldownS"].get<double>();
      if (g.contains("tauCondenserS") && finiteNum(g["tauCondenserS"]))
        tc.gammaTauCondenserS = g["tauCondenserS"].get<double>();
      if (g.contains("evapWallJK") && finiteNum(g["evapWallJK"]))
        tc.gammaEvapWallJK = g["evapWallJK"].get<double>();
      if (g.contains("loopVaporVolM3") && finiteNum(g["loopVaporVolM3"]))
        tc.gammaLoopVaporVolM3 = g["loopVaporVolM3"].get<double>();
      if (g.contains("rewetFraction") && finiteNum(g["rewetFraction"]))
        tc.gammaRewetFraction = g["rewetFraction"].get<double>();
    }
  }
  return tc;
}

// E13/P2 (D-E13-17): parse the `plate.loop` block off the raw document (the parseTransientConfig
// precedent — cryo_core's PlateView never models coupled types). MALFORMED ⇒ nullopt (the ihsBlock
// "malformed stays absent" rule), which is also what an out-of-range shape means: a design that
// asks for 99 branches is not a design the authoring surface can express, so the block is dropped
// whole rather than silently clamped into something the user never wrote.
std::optional<PlateLoopUI> parseLoopConfig(const ojson& l) {
  auto finiteNum = [](const ojson& j) { return j.is_number() && std::isfinite(j.get<double>()); };
  auto finitePos = [&](const ojson& j) { return finiteNum(j) && j.get<double>() > 0.0; };
  // Value-integrality, not token type (the hiddenBodies rule): a float-token integer counts.
  auto intInRange = [&](const ojson& j, int lo, int hi, int& out) {
    if (!finiteNum(j)) return false;
    const double d = j.get<double>();
    if (d != std::floor(d) || d < lo || d > hi) return false;
    out = static_cast<int>(d);
    return true;
  };
  if (!l.is_object()) return std::nullopt;
  if (!l.contains("enabled") || !l["enabled"].is_boolean()) return std::nullopt;
  if (!l.contains("branches") || !l.contains("stationsPerBranch")) return std::nullopt;

  PlateLoopUI ui;
  ui.enabled = l["enabled"].get<bool>();
  if (!intInRange(l["branches"], 1, kLoopMaxBranches, ui.branches)) return std::nullopt;
  if (!intInRange(l["stationsPerBranch"], 1, kLoopMaxStationsPerBranch, ui.stationsPerBranch)) {
    return std::nullopt;
  }
  if (!l.contains("inlet") || !l["inlet"].is_object()) return std::nullopt;
  const ojson& in = l["inlet"];
  if (!in.contains("source") || !in["source"].is_string()) return std::nullopt;
  const std::string source = in["source"].get<std::string>();
  if (source == "manual") {
    ui.source = LoopInletSource::Manual;
  } else if (source == "fromCycle") {
    ui.source = LoopInletSource::FromCycle;
  } else {
    return std::nullopt;
  }
  if (!in.contains("fluid") || !in["fluid"].is_string()) return std::nullopt;
  ui.fluidManual = in["fluid"].get<std::string>();
  if (!in.contains("phase") || !in["phase"].is_string()) return std::nullopt;
  const std::string phase = in["phase"].get<std::string>();
  if (phase == "twoPhase") {
    ui.phaseManual = cryo::LoopPhase::TwoPhase;
  } else if (phase == "singlePhase") {
    ui.phaseManual = cryo::LoopPhase::SinglePhase;
  } else {
    return std::nullopt;
  }
  if (!in.contains("mdotTotal") || !finitePos(in["mdotTotal"])) return std::nullopt;
  ui.mdotManual = in["mdotTotal"].get<double>();
  if (!in.contains("pressure") || !finitePos(in["pressure"])) return std::nullopt;
  ui.pressureManual = in["pressure"].get<double>();
  if (!in.contains("quality") || !finiteNum(in["quality"])) return std::nullopt;
  ui.qualityManual = in["quality"].get<double>();
  if (ui.qualityManual < 0.0 || ui.qualityManual > 1.0) return std::nullopt;
  if (!in.contains("temperature") || !finiteNum(in["temperature"])) return std::nullopt;
  ui.temperatureManual = in["temperature"].get<double>();
  // e0Reference: ONLY the spelled "mean" engages Mean (absent/malformed/unknown ⇒ Inlet, the
  // default — never a guess, the transient `pool.posture` rule).
  if (l.contains("e0Reference") && l["e0Reference"].is_string() &&
      l["e0Reference"].get<std::string>() == "mean") {
    ui.e0Reference = cryo::E0Reference::Mean;
  }
  // powerScales: branch-major, length EXACTLY B·S of finite positives, else the whole block is
  // malformed (a partial scale vector would silently rescale the wrong stations).
  if (l.contains("powerScales")) {
    if (!l["powerScales"].is_array()) return std::nullopt;
    const ojson& ps = l["powerScales"];
    const std::size_t want = static_cast<std::size_t>(ui.branches) *
                             static_cast<std::size_t>(ui.stationsPerBranch);
    if (ps.size() != want) return std::nullopt;
    for (const ojson& v : ps) {
      if (!finitePos(v)) return std::nullopt;
      ui.powerScales.push_back(v.get<double>());
    }
    ui.powerScales = canonicalPowerScales(std::move(ui.powerScales));
  }
  // E15/M1 (D-E15-11): the four secondary sub-objects, each adopted ALL-OR-NOTHING — one
  // malformed member drops THAT sub-object only (the ihsBlock rule, chosen over the E13
  // whole-block drop so a malformed pump never erases an authored fluid).
  if (l.contains("fluid")) ui.fluid = cryo::parseCoolantFluidSpec(l["fluid"]);
  if (l.contains("lines")) ui.lines = cryo::parseSecondaryLinesSpec(l["lines"]);
  if (l.contains("pump")) ui.pump = cryo::parsePumpSpec(l["pump"]);
  if (l.contains("sink")) ui.sink = cryo::parseSinkSpec(l["sink"]);
  return ui;
}

// E13/P2: the `plate.loop` block -> ordered_json in the PERSISTED key order (enabled, branches,
// stationsPerBranch, inlet{source, fluid, phase, mdotTotal, pressure, quality, temperature},
// e0Reference?, powerScales?). Every manual inlet key persists regardless of `source` (the
// PlateChannelsUI discipline — switching the radio never loses an authored value); `e0Reference`
// is present-IFF Mean and `powerScales` present-IFF non-canonical (all-ones ⇒ no key).
ojson loopToOjson(const PlateLoopUI& ui) {
  ojson j = ojson::object();
  j["enabled"] = ui.enabled;
  j["branches"] = ui.branches;
  j["stationsPerBranch"] = ui.stationsPerBranch;
  ojson in = ojson::object();
  in["source"] = ui.source == LoopInletSource::Manual ? "manual" : "fromCycle";
  in["fluid"] = ui.fluidManual;
  in["phase"] = ui.phaseManual == cryo::LoopPhase::SinglePhase ? "singlePhase" : "twoPhase";
  in["mdotTotal"] = ui.mdotManual;
  in["pressure"] = ui.pressureManual;
  in["quality"] = ui.qualityManual;
  in["temperature"] = ui.temperatureManual;
  j["inlet"] = std::move(in);
  // E15/M1 (D-E15-11): fluid / lines / pump / sink after `inlet`, before `e0Reference`, each
  // present-IFF authored.
  if (ui.fluid.has_value()) j["fluid"] = coolantFluidSpecToOjson(*ui.fluid);
  if (ui.lines.has_value()) j["lines"] = cryo::secondaryLinesSpecToOjson(*ui.lines);
  if (ui.pump.has_value()) j["pump"] = cryo::pumpSpecToOjson(*ui.pump);
  if (ui.sink.has_value()) j["sink"] = cryo::sinkSpecToOjson(*ui.sink);
  if (ui.e0Reference == cryo::E0Reference::Mean) j["e0Reference"] = "mean";
  const std::vector<double> scales = canonicalPowerScales(ui.powerScales);
  if (!scales.empty()) {
    ojson arr = ojson::array();
    for (double s : scales) arr.push_back(s);
    j["powerScales"] = std::move(arr);
  }
  return j;
}

// E9/α (D-E9-7): lower each LABELED load source's `powerProfile` from the raw plate object into a
// label-keyed PlateSourcePowerProfile (the app-seam lowering of Lane B's SourceProfile binding). A
// profile on an unlabeled source, or with a malformed/empty breakpoint list, is skipped.
std::vector<PlateSourcePowerProfile> parseSourceProfiles(const ojson& plateObj) {
  auto finiteNum = [](const ojson& j) { return j.is_number() && std::isfinite(j.get<double>()); };
  std::vector<PlateSourcePowerProfile> out;
  if (!plateObj.contains("load") || !plateObj["load"].is_object()) return out;
  const ojson& load = plateObj["load"];
  if (!load.contains("sources") || !load["sources"].is_array()) return out;
  for (const ojson& sj : load["sources"]) {
    if (!sj.is_object() || !sj.contains("powerProfile") || !sj["powerProfile"].is_object()) continue;
    if (!sj.contains("label") || !sj["label"].is_string()) continue;  // label-keyed binding only
    const ojson& pp = sj["powerProfile"];
    if (!pp.contains("breakpoints") || !pp["breakpoints"].is_array()) continue;
    PlateSourcePowerProfile sp;
    sp.label = sj["label"].get<std::string>();
    bool ok = true;
    for (const ojson& bj : pp["breakpoints"]) {
      if (!bj.is_object() || !bj.contains("tS") || !bj.contains("powerW") || !finiteNum(bj["tS"]) ||
          !finiteNum(bj["powerW"])) {
        ok = false;
        break;
      }
      sp.breakpoints.push_back({bj["tS"].get<double>(), bj["powerW"].get<double>()});
    }
    if (ok && !sp.breakpoints.empty()) out.push_back(std::move(sp));
  }
  return out;
}

// E12β (D-E12-3 authoring surface): the `plate.jet` block -> ordered_json in the CANONICAL INPUT
// DUMP's key order (plate_cli_json.cpp: jets, nozzleDiameter, pitch, standoff, target{x,y,w,d},
// the drive, circulationRatio?, chfMultiplier?) so a design block and the canonical input read
// identically. The drive is EXCLUSIVE: exactly the selected one is written — writing two is the
// spec error that drops the credit (D-E12-5/E12γ R1), so the writer must never manufacture
// another half.
//
// E12γ (R7): `fromCycle` is written present-IFF-ENGAGED (a `false` key is never emitted), which is
// what keeps every velocity- and flow-driven design — and every pre-E12γ design — byte-identical.
// `circulationRatio` rides that drive ONLY and is present-IFF-authored: absent is NOT 1.0 written
// down, it is the absent key, and the resolver's own 1.0 floor then applies.
ojson jetToOjson(const PlateJetUI& j) {
  ojson t = ojson::object();
  t["x"] = j.target.x;
  t["y"] = j.target.y;
  t["w"] = j.target.w;
  t["d"] = j.target.d;
  ojson jj = ojson::object();
  jj["jets"] = j.jets;
  jj["nozzleDiameter"] = j.nozzleDiameter;
  jj["pitch"] = j.pitch;
  jj["standoff"] = j.standoff;
  jj["target"] = std::move(t);
  if (j.drive == JetDrive::VolumetricFlow) jj["volumetricFlow"] = j.volumetricFlow;
  else if (j.drive == JetDrive::FromCycle) jj["fromCycle"] = true;
  else jj["nozzleVelocity"] = j.nozzleVelocity;
  if (j.drive == JetDrive::FromCycle && j.circulationRatio.has_value())
    jj["circulationRatio"] = *j.circulationRatio;
  if (j.chfMultiplier.has_value()) jj["chfMultiplier"] = *j.chfMultiplier;
  return jj;
}

// E12β: parse `plate.jet` with MINIMAL validation (the ihsBlock/transient "malformed stays absent"
// rule). An integral jet count in [1, cryo::FLOODED_JET_COUNT_MAX], nozzleDiameter/pitch > 0,
// standoff >= 0, a finite target, and EXACTLY ONE SUPPLIED drive. Envelope semantics — the
// transfer bands, the hard drops, the cap and the floor — are NOT checked here: they are the
// engine's, and they reach the user as its warnings.
//
// E12γ (R7): this reader is now the app-side TWIN of `cryo::plate::lowerDesign`'s `carryJetSpec`
// (design_lower.cpp) and must stay predicate for predicate with it — cryostudio::design_lower_jet
// pins the two EQUAL on the same bytes, valid and malformed. Two rules are E12γ's:
//   * the drive is a THREE-way XOR, and only a literal `true` engages `fromCycle`;
//   * `circulationRatio` rides the from-cycle drive alone, inside the closed range
//     [kJetCirculationRatioMin, kJetCirculationRatioMax]. Out of range — or present with another
//     drive, where it would silently do nothing — is MALFORMED for the WHOLE block, not a dropped
//     key like chfMultiplier. The plate core never reads CR; the coupled resolver repeats the
//     closed range as defense in depth for callers of the public coupled API.
// A from-cycle block is adopted here regardless of the session's pool source. The selector is what
// stops a user AUTHORING one on a manual pool; a hand-authored design that does it anyway must
// still load and then hard-drop VISIBLY in the engine (fromCycleUnresolved), not vanish at parse.
//
// ----------------------------------------------------------------------------------------------
// E12ε findings 5/6/7 — THE ONE RULE ALL THREE READERS FOLLOW (this one, the web
// sanitizeJetConfig in designValidation.ts, and carryJetSpec in design_lower.cpp):
// **structure is the reader's, value is the ENGINE's.** A key is SUPPLIED iff it is present and
// carries a JSON number (`null` reads as absent — the E9/α density/cp house rule). A supplied
// number is carried VERBATIM: zero, negative, out of band, whatever the author wrote.
// jetChfMultiplier() is the sole authority on whether a spec earns credit, and it HARD-DROPS what
// it cannot honour (SpecInvalid / TargetRange) with a warning the user actually reads.
//
// WHY PRESERVE RATHER THAN REJECT. Silently DROPPING an authored value is not "no opinion", it is
// a DIFFERENT AND MORE GENEROUS opinion:
//   * F5 `chfMultiplier: 0` — dropping the key switches the spec off the override path and onto
//     the CORRELATION path, where it can earn up to the full 3.00x cap. The author asked for zero
//     and got the correlation's number. This is authorable in the SHIPPED product: the override
//     field in controls_panel.cpp has min 0.0, jetToOjson writes the 0 faithfully, and the very
//     next load inverted it.
//   * F6 `nozzleVelocity: 0` alongside a `volumetricFlow` — the old positivity-based XOR never
//     saw the velocity, so TWO supplied drives were laundered into ONE valid flow drive. The
//     engine's own XOR (resolveDrive) is on has_value(), i.e. KEY PRESENCE; this reader was
//     measuring a different predicate than the contract it claims to mirror.
//   * F7 a zero-extent target — the old reader threw away the WHOLE array, so a footprint the UI
//     itself lets you author and merely WARNS about (jetFootprintNote, "The footprint has no
//     extent...") could not survive save->reload. That is content loss, not validation.
// PRESERVE strains no schema: PlateJetUI::chfMultiplier is std::optional<double> and the target is
// four plain doubles, so the authored value always has somewhere to live.
//
// WHERE THE OTHER ARM STILL APPLIES. A key present but carrying a NON-NUMBER cannot be preserved
// (there is no double for the optional to hold), so that residue takes the spec's named
// alternative and rejects the WHOLE block rather than silently omitting the author's intent.
//
// WHAT DELIBERATELY DID NOT MOVE. jets / nozzleDiameter / pitch / standoff keep their value
// checks: their failure mode drops the whole block, which WITHDRAWS credit rather than inventing
// it, and the panel cannot author those states. Finiteness stays a reader-side floor everywhere —
// JSON cannot carry NaN or infinity, so a non-finite value is corruption, not an authoring choice.
// The E12γ THREE-way XOR keeps its shape: the two numeric drives are counted by SUPPLIED-ness,
// `fromCycle` by the literal `true` that engages it, and the count must be exactly 1.
// `circulationRatio` also keeps its E12γ whole-block rejection — the plate core never reads it, so
// there is no engine authority to hard-drop an out-of-band CR, which is exactly the condition the
// preserve rule depends on.
std::optional<PlateJetUI> parseJetConfig(const ojson& j) {
  auto finiteNum = [](const ojson& v) { return v.is_number() && std::isfinite(v.get<double>()); };
  auto finitePos = [&](const ojson& v) { return finiteNum(v) && v.get<double>() > 0.0; };
  // SUPPLIED = present, not null, and finite numeric.
  auto supplied = [&](const char* key) {
    return j.contains(key) && !j[key].is_null() && finiteNum(j[key]);
  };
  // Present but not a finite number — unpreservable, so it rejects the block.
  auto wrongType = [&](const char* key) {
    return j.contains(key) && !j[key].is_null() && !finiteNum(j[key]);
  };
  if (!j.is_object()) return std::nullopt;
  if (!j.contains("jets") || !j["jets"].is_number()) return std::nullopt;
  const double jets = j["jets"].get<double>();
  if (!std::isfinite(jets) || jets < 1.0 ||
      jets > static_cast<double>(cryo::FLOODED_JET_COUNT_MAX) || jets != std::floor(jets))
    return std::nullopt;
  if (!j.contains("nozzleDiameter") || !finitePos(j["nozzleDiameter"])) return std::nullopt;
  if (!j.contains("pitch") || !finitePos(j["pitch"])) return std::nullopt;
  if (!j.contains("standoff") || !finiteNum(j["standoff"]) || j["standoff"].get<double>() < 0)
    return std::nullopt;
  if (!j.contains("target") || !j["target"].is_object()) return std::nullopt;
  const ojson& t = j["target"];
  for (const char* key : {"x", "y", "w", "d"}) {
    if (!t.contains(key) || !finiteNum(t[key])) return std::nullopt;
  }
  // E12ε F7: NO sign test on w/d. A zero (or negative) extent is a state the panel authors and
  // warns about; the engine hard-drops it as TargetRange, which is the verdict the user sees.
  // E12ε F6: the drive XOR is on KEY PRESENCE, matching resolveDrive's has_value().
  if (wrongType("nozzleVelocity") || wrongType("volumetricFlow")) return std::nullopt;
  const bool hasVel = supplied("nozzleVelocity");
  const bool hasFlow = supplied("volumetricFlow");
  // E12γ (R1/R7): only a literal `true` engages the from-cycle drive — any other JSON value is not
  // a drive at all, so `"fromCycle": false` on an otherwise drive-less block is "neither drive".
  const bool hasCycle =
      j.contains("fromCycle") && j["fromCycle"].is_boolean() && j["fromCycle"].get<bool>();
  if (static_cast<int>(hasVel) + static_cast<int>(hasFlow) + static_cast<int>(hasCycle) != 1)
    return std::nullopt;  // two of three, or none ⇒ the drive XOR is violated
  std::optional<double> circulationRatio;
  if (j.contains("circulationRatio")) {
    if (!hasCycle || !finiteNum(j["circulationRatio"])) return std::nullopt;
    const double cr = j["circulationRatio"].get<double>();
    if (!(cr >= kJetCirculationRatioMin) || !(cr <= kJetCirculationRatioMax)) return std::nullopt;
    circulationRatio = cr;
  }

  PlateJetUI out;
  out.jets = static_cast<int>(jets);
  out.nozzleDiameter = j["nozzleDiameter"].get<double>();
  out.pitch = j["pitch"].get<double>();
  out.standoff = j["standoff"].get<double>();
  out.target = cryo::FloodedJetTarget{t["x"].get<double>(), t["y"].get<double>(),
                                      t["w"].get<double>(), t["d"].get<double>()};
  if (hasVel) {
    out.drive = JetDrive::Velocity;
    out.nozzleVelocity = j["nozzleVelocity"].get<double>();
  } else if (hasFlow) {
    out.drive = JetDrive::VolumetricFlow;
    out.volumetricFlow = j["volumetricFlow"].get<double>();
  } else {
    out.drive = JetDrive::FromCycle;
  }
  out.circulationRatio = circulationRatio;
  // E12ε F5: the escape hatch rides present-IFF-authored and is carried VERBATIM — the engine owns
  // the cap, the floor AND the refusal, and says so in its own warning.
  if (wrongType("chfMultiplier")) return std::nullopt;
  if (supplied("chfMultiplier")) out.chfMultiplier = j["chfMultiplier"].get<double>();
  return out;
}

ojson plateSectionToOjson(const PlateLabState& p) {
  ojson j = ojson::object();
  ojson mat = ojson::object();
  mat["name"] = p.material.name;
  mat["k"] = p.material.k;
  // E9/α (D-E9-6): density/cp present-IFF set, emitted right after k — the same key order the
  // web serializer's material insertion order produces (name, k, density, cp). Absent keeps
  // every pre-E9 design byte-identical.
  if (p.material.density.has_value()) mat["density"] = *p.material.density;
  if (p.material.cp.has_value()) mat["cp"] = *p.material.cp;
  j["material"] = std::move(mat);
  j["hCoolant"] = p.hCoolant;
  j["TcoolantMode"] = (p.tcoolantMode == TcoolantMode::Manual) ? "manual" : "fromCycle";
  j["TcoolantManual"] = p.tcoolantManual;
  j["wettedMode"] = std::string(toString(p.wettedMode));
  j["floodLevel"] = p.floodLevel;
  if (p.floodVaporH > 0) j["floodVaporH"] = p.floodVaporH;  // v5 amendment (E4/P2)
  // E12β (D-E12-3): the jet block sits with the OTHER pool keys (right after floodVaporH, before
  // voxelSize) rather than in the trailing optional-object run — a reader looking for the pool
  // configuration finds level, vapor-space h and the jet array together. Present-IFF-set: absent
  // emits NO key, so every pre-E12β design is byte-identical.
  if (p.jet.has_value()) j["jet"] = jetToOjson(*p.jet);
  j["voxelSize"] = p.voxelSize;
  if (p.discretization) j["discretization"] = nlohmann::json(*p.discretization);
  j["load"] = loadMapToOjson(p.load);
  // E9/α (D-E9-7): per-source power profiles ride each LABELED load source's `powerProfile`,
  // appended after that source's existing keys (byte-position-stable; the web preserves it raw via
  // sanitizeLoadMap's {...source} spread). Matched by label to the source object loadMapToOjson
  // just wrote. A profile whose label matches no source cannot be persisted (nothing to ride) —
  // that is CONTENT LOSS on save, so it warns LOUDLY instead of dropping silently (review F-6;
  // the UI rename-carry hook prevents the common cause, but a hand-authored orphan still lands
  // here). The write itself proceeds — refusing the whole save over one orphan would be worse.
  if (!p.transientProfiles.empty() && j["load"].contains("sources") &&
      j["load"]["sources"].is_array()) {
    for (const PlateSourcePowerProfile& sp : p.transientProfiles) {
      bool matched = false;
      for (ojson& sj : j["load"]["sources"]) {
        if (sj.contains("label") && sj["label"].is_string() &&
            sj["label"].get<std::string>() == sp.label) {
          ojson bps = ojson::array();
          for (const std::array<double, 2>& b : sp.breakpoints) {
            ojson bp = ojson::object();
            bp["tS"] = b[0];
            bp["powerW"] = b[1];
            bps.push_back(std::move(bp));
          }
          ojson pp = ojson::object();
          pp["breakpoints"] = std::move(bps);
          sj["powerProfile"] = std::move(pp);
          matched = true;
          break;
        }
      }
      if (!matched) {
        std::fprintf(stderr,
                     "[design] WARNING: transient power profile '%s' matches no load-source "
                     "label — it cannot be persisted and is OMITTED from this save (relabel a "
                     "source '%s' or clear the profile to silence this).\n",
                     sp.label.c_str(), sp.label.c_str());
      }
    }
  }
  // E8/α (D-E8-8): the meshed-IHS slab — emitted after `load`, before `meshName` (the web
  // serializeDesignFile order), present-IFF-set (absent ⇒ byte-identical to pre-E8 designs).
  if (p.ihsBlock.has_value()) {
    const IhsBlockSpec& ib = *p.ihsBlock;
    ojson ihs = ojson::object();
    ihs["x"] = ib.x;
    ihs["y"] = ib.y;
    ihs["w"] = ib.w;
    ihs["d"] = ib.d;
    ihs["thicknessMm"] = ib.thicknessMm;
    j["ihsBlock"] = std::move(ihs);
  }
  // E13/P0 (D-E13-9): source bodies + interfaces — emitted after `ihsBlock`, present-IFF-non-empty
  // (empty ⇒ no key ⇒ byte-identical to a pre-E13 design), fixed key order per entry.
  if (!p.sourceBodies.empty()) {
    ojson arr = ojson::array();
    for (const SourceBodySpec& b : p.sourceBodies) {
      ojson e = ojson::object();
      e["id"] = b.id;
      e["x"] = b.x;
      e["y"] = b.y;
      e["w"] = b.w;
      e["d"] = b.d;
      e["h"] = b.h;
      e["power"] = b.power;
      // E13/P1 (D-E13-7): per-body material, the plate.material key order, present-IFF-set.
      if (b.material.has_value()) {
        // NAMED bodyMat, not mat: it would shadow the plate-material `mat` at the top of this
        // function, which MSVC /W4 reports as C4456 and /WX turns into a build error. GCC's
        // -Wall -Wextra does not include -Wshadow, so the MSVC portability gate is the only
        // thing that sees it. Same keys, same order, same bytes.
        ojson bodyMat = ojson::object();
        bodyMat["name"] = b.material->name;
        bodyMat["k"] = b.material->k;
        if (b.material->density.has_value()) bodyMat["density"] = *b.material->density;
        if (b.material->cp.has_value()) bodyMat["cp"] = *b.material->cp;
        e["material"] = std::move(bodyMat);
      }
      // E14/M1 (D-E14-3): heat regions, emitted AFTER `material` (the struct's declaration
      // order), present-IFF-non-empty — a region-less body emits NO key, so every pre-E14
      // design serializes byte-identically. Fixed key order per entry (the struct order).
      if (!b.regions.empty()) {
        ojson regions = ojson::array();
        for (const HeatRegionSpec& g : b.regions) {
          ojson rg = ojson::object();
          rg["id"] = g.id;
          rg["x"] = g.x;
          rg["y"] = g.y;
          rg["z"] = g.z;
          rg["w"] = g.w;
          rg["d"] = g.d;
          rg["h"] = g.h;
          rg["power"] = g.power;
          regions.push_back(std::move(rg));
        }
        e["regions"] = std::move(regions);
      }
      // E14/M4 (D-E14-12): the split-component index, ONE integer, emitted LAST (the struct's
      // declaration order), present-IFF-set.
      if (b.component.has_value()) e["component"] = *b.component;
      arr.push_back(std::move(e));
    }
    j["sourceBodies"] = std::move(arr);
  }
  if (!p.interfaces.empty()) {
    ojson arr = ojson::array();
    for (const InterfaceSpec& itf : p.interfaces) {
      ojson e = ojson::object();
      e["a"] = itf.a;
      e["b"] = itf.b;
      e["resistance"] = itf.resistance;
      // E13/P1 (D-E13-4): optional TIM layer, present-IFF-set.
      if (itf.timThicknessMm.has_value()) e["timThicknessMm"] = *itf.timThicknessMm;
      if (itf.timK.has_value()) e["timK"] = *itf.timK;
      arr.push_back(std::move(e));
    }
    j["interfaces"] = std::move(arr);
  }
  // E13/P2 (D-E13-17): the loop-of-plates block — emitted after `interfaces`, before `transient`
  // (the slot the web loopRaw re-emits, D-E13-19), present-IFF-set (absent ⇒ no key ⇒
  // byte-identical to a pre-E13/P2 design).
  if (p.loop.has_value()) j["loop"] = loopToOjson(*p.loop);
  // E9/α (D-E9-12): the transient spec block — emitted after `ihsBlock`, before the cap overrides
  // (exactly the slot the web transientRaw re-emits, D-E9-7), present-IFF-set (absent ⇒ no key ⇒
  // byte-identical to a pre-E9 design). Optionals ride present-IFF-set (writeOpt discipline).
  if (p.transient.has_value()) {
    const PlateTransientConfig& tc = *p.transient;
    ojson tj = ojson::object();
    tj["durationS"] = tc.durationS;
    ojson step = ojson::object();
    step["dtMaxS"] = tc.dtMaxS;
    if (tc.refineAfterBreakpoint.has_value()) step["refineAfterBreakpoint"] = *tc.refineAfterBreakpoint;
    if (tc.maxSteps.has_value()) step["maxSteps"] = *tc.maxSteps;
    tj["step"] = std::move(step);
    ojson frames = ojson::object();
    if (tc.frameBudgetBytes.has_value()) frames["budgetBytes"] = *tc.frameBudgetBytes;
    if (tc.keyframeStride.has_value()) frames["keyframeStride"] = *tc.keyframeStride;
    frames["keepPeak"] = tc.keepPeak;
    tj["frames"] = std::move(frames);
    if (tc.junctionLimitK.has_value()) tj["junctionLimitK"] = *tc.junctionLimitK;
    if (tc.maxStepCellProduct.has_value()) tj["maxStepCellProduct"] = *tc.maxStepCellProduct;
    // E9/β (D-E9β-1): the pool block, PRESENT-IFF dynamic (frozen ⇒ no key — α saves and every
    // pre-β design stay byte-identical; a foreign-authored explicit-frozen block canonicalizes
    // to absent on save, the recorded B-2-class posture).
    if (tc.poolDynamic) {
      ojson pool = ojson::object();
      pool["posture"] = "dynamic";
      if (tc.poolMacroStepK.has_value()) pool["macroStepK"] = *tc.poolMacroStepK;
      tj["pool"] = std::move(pool);
    }
    // E9/γ (D-E9γ-6): the gamma block, PRESENT-IFF enabled (off ⇒ no key — α/β saves and every
    // pre-γ design stay byte-identical; an explicit-disabled foreign block canonicalizes to
    // absent, the recorded B-2 posture). Knobs ride present-IFF-set, faithfully.
    if (tc.gammaEnabled) {
      ojson gamma = ojson::object();
      gamma["enabled"] = true;
      if (tc.gammaTauPulldownS.has_value()) gamma["tauPulldownS"] = *tc.gammaTauPulldownS;
      if (tc.gammaTauCondenserS.has_value()) gamma["tauCondenserS"] = *tc.gammaTauCondenserS;
      if (tc.gammaEvapWallJK.has_value()) gamma["evapWallJK"] = *tc.gammaEvapWallJK;
      if (tc.gammaLoopVaporVolM3.has_value())
        gamma["loopVaporVolM3"] = *tc.gammaLoopVaporVolM3;
      if (tc.gammaRewetFraction.has_value()) gamma["rewetFraction"] = *tc.gammaRewetFraction;
      tj["gamma"] = std::move(gamma);
    }
    j["transient"] = std::move(tj);
  }
  // D-V4-2: the grid-cell cap override — emitted after `ihsBlock`, before `meshName` (the web
  // serializeDesignFile order), present-IFF-set (absent ⇒ byte-identical, no key).
  if (p.maxTotalCells.has_value()) j["maxTotalCells"] = *p.maxTotalCells;
  // D-V4-7: the solid-cell cap override — emitted right after `maxTotalCells` (same key order as the
  // web serializeDesignFile), present-IFF-set (absent ⇒ byte-identical, no key).
  if (p.maxSolidCells.has_value()) j["maxSolidCells"] = *p.maxSolidCells;
  const auto& persistedMeshName = !p.mesh && !p.rawImport && p.expectedMeshName ? p.expectedMeshName : p.meshName;
  j["meshName"] = persistedMeshName.has_value() ? ojson(*persistedMeshName) : ojson(nullptr);
  j["meshImport"] = meshImportToOjson(p.meshImport);
  // E18 / spec 2A: the generator block sits after meshImport and before geometry, present IFF
  // set (absent ⇒ no key ⇒ byte-identical to every design before it).
  if (p.generator.has_value()) {
    if (std::optional<ojson> block = generatorBlockToOjson(*p.generator)) j["generator"] = std::move(*block);
  }
  if ((p.rawImport && !p.rawImport->positions.empty()) || (p.mesh && !p.mesh->positions.empty()))
    j["geometry"] = projectGeometryToJson(p);
  j["channels"] = channelsToOjson(p.channels);
  return j;
}

// Deep-equal guard for setEdgeLine: mirror of graphActions.ts sameSegments (exact element-wise;
// undefined-vs-array unequal).
bool sameSegments(const std::optional<std::vector<LineSegment>>& a,
                  const std::optional<std::vector<LineSegment>>& b) {
  if (!a.has_value() || !b.has_value()) return a.has_value() == b.has_value();
  if (a->size() != b->size()) return false;
  for (std::size_t i = 0; i < a->size(); ++i) {
    const LineSegment& x = (*a)[i];
    const LineSegment& y = (*b)[i];
    if (x.length != y.length || x.innerDiameter != y.innerDiameter ||
        x.bendCount != y.bendCount || x.totalBendAngle != y.totalBendAngle ||
        x.heatGain != y.heatGain) {
      return false;
    }
  }
  return true;
}

// mesh bounding box (mirror of plateMeshState.ts meshBoundsOf) — [min, max] over positions.
std::array<std::array<double, 3>, 2> meshBoundsOf(const TriangleMesh& mesh) {
  std::array<double, 3> mn{kInf, kInf, kInf};
  std::array<double, 3> mx{-kInf, -kInf, -kInf};
  const auto& p = mesh.positions;
  for (std::size_t i = 0; i + 2 < p.size(); i += 3) {
    for (int a = 0; a < 3; ++a) {
      const double v = static_cast<double>(p[i + static_cast<std::size_t>(a)]);
      if (v < mn[static_cast<std::size_t>(a)]) mn[static_cast<std::size_t>(a)] = v;
      if (v > mx[static_cast<std::size_t>(a)]) mx[static_cast<std::size_t>(a)] = v;
    }
  }
  return {mn, mx};
}

// E12β (D-E12-3): lower the persisted jet UI state onto the RUNTIME FloodedJetSpec. Values are
// carried VERBATIM — the engine owns every validation and the whole two-class envelope, and its
// warnings are the user-facing verdict (this layer must not pre-empt them). The drive lowers
// EXCLUSIVE (exactly one of nozzleVelocity / volumetricFlow), which is the D-E12-5 XOR.
std::optional<cryo::FloodedJetSpec> lowerJetUi(const std::optional<PlateJetUI>& jet) {
  if (!jet.has_value()) return std::nullopt;
  cryo::FloodedJetSpec spec;
  spec.jets = jet->jets;
  spec.nozzleDiameter = jet->nozzleDiameter;
  spec.pitch = jet->pitch;
  spec.standoff = jet->standoff;
  spec.target = jet->target;
  if (jet->drive == JetDrive::VolumetricFlow) spec.volumetricFlow = jet->volumetricFlow;
  else if (jet->drive == JetDrive::FromCycle) spec.fromCycle = true;
  else spec.nozzleVelocity = jet->nozzleVelocity;
  // E12γ (R7): CR rides the from-cycle drive only — the same exclusivity the writer and the three
  // readers enforce, so a stale CR left over from a drive toggle can never reach the resolver.
  if (jet->drive == JetDrive::FromCycle) spec.circulationRatio = jet->circulationRatio;
  spec.chfMultiplier = jet->chfMultiplier;
  return spec;
}

// The refrigerant on the first compressor node in graph order (effectiveChannelSpec manual
// fallback + applyPlateToLoop manual-source rule). nullopt when there is no compressor.
std::optional<std::string> firstCompressorRefrigerant(const std::vector<PartNode>& nodes) {
  for (const PartNode& n : nodes) {
    if (kindOf(n.data) == PartKind::Compressor) {
      return std::get<CompressorData>(n.data).refrigerant;
    }
  }
  return std::nullopt;
}

}  // namespace

// E17 1B.1: the Plate Lab history (PlateEditHistory) became the document history in
// edit_history.{hpp,cpp}. The plate slice is still populated ONLY by copyPlateAuthoring below
// (through capturePlateAuthoring): runtime result/progress/running/provenance and derived body
// meshes remain empty defaults.
namespace {
void copyPlateAuthoring(PlateLabState& target, const PlateLabState& source) {
#define CRYO_COPY_PLATE_FIELD(field) target.field = source.field
  CRYO_COPY_PLATE_FIELD(mesh); CRYO_COPY_PLATE_FIELD(meshName);
  CRYO_COPY_PLATE_FIELD(meshTriangles); CRYO_COPY_PLATE_FIELD(meshBounds);
  CRYO_COPY_PLATE_FIELD(material); CRYO_COPY_PLATE_FIELD(hCoolant);
  CRYO_COPY_PLATE_FIELD(tcoolantMode); CRYO_COPY_PLATE_FIELD(tcoolantManual);
  CRYO_COPY_PLATE_FIELD(wettedMode); CRYO_COPY_PLATE_FIELD(voxelSize);
  CRYO_COPY_PLATE_FIELD(discretization); CRYO_COPY_PLATE_FIELD(creationMethodNotice);
  CRYO_COPY_PLATE_FIELD(load); CRYO_COPY_PLATE_FIELD(expectedMeshName);
  CRYO_COPY_PLATE_FIELD(channels); CRYO_COPY_PLATE_FIELD(floodLevel);
  CRYO_COPY_PLATE_FIELD(floodVaporH); CRYO_COPY_PLATE_FIELD(jet);
  CRYO_COPY_PLATE_FIELD(solveFor); CRYO_COPY_PLATE_FIELD(ihsBlock);
  CRYO_COPY_PLATE_FIELD(sourceBodies); CRYO_COPY_PLATE_FIELD(interfaces);
  CRYO_COPY_PLATE_FIELD(maxTotalCells); CRYO_COPY_PLATE_FIELD(maxSolidCells);
  CRYO_COPY_PLATE_FIELD(transient); CRYO_COPY_PLATE_FIELD(transientProfiles);
  CRYO_COPY_PLATE_FIELD(loop); CRYO_COPY_PLATE_FIELD(meshImport);
  CRYO_COPY_PLATE_FIELD(generator);  // E18 2A.2 (generatorNotice is UI state: not copied)
  CRYO_COPY_PLATE_FIELD(rawImport); CRYO_COPY_PLATE_FIELD(geometryComponentNames);
  CRYO_COPY_PLATE_FIELD(geometryUnresolvedBindings); CRYO_COPY_PLATE_FIELD(geometryImportNotice);
#undef CRYO_COPY_PLATE_FIELD
  // generatorNotice describes the edit or load that wrote it (a carry's overhang list, a load's
  // Regenerate notice). Copying authored fields lands on another state (undo, redo, cancel, a
  // fresh design), for which that text is stale, so it is dropped here, once for every caller
  // (E18 2A.3 review). The history keeps no notice, so redo does not bring one back.
  target.generatorNotice.reset();
}

PlateLabState capturePlateAuthoring(const PlateLabState& source) {
  PlateLabState snapshot;
  copyPlateAuthoring(snapshot, source);
  // Rebuild derived meshes on restore; retaining them would multiply history's memory use.
  if (snapshot.rawImport) snapshot.mesh.reset();
  return snapshot;
}

// The plate section of documentKey (E17 1A.1): everything the plate part of serializeDesign
// writes, plus the metadata that rides the saved geometry block, minus the two runtime-only
// fields plateAuthoringKey adds back (`_solveFor`, `_geometryNotice`: never saved). Geometry is
// not serialized here (that would walk megabytes per key); it enters as a pointer token, the
// samePlateAuthoring rule: rawImport, else mesh.
ojson plateDocumentKey(const PlateLabState& source) {
  PlateLabState config = capturePlateAuthoring(source);
  config.rawImport.reset();
  config.mesh.reset();
  config.transientProfiles.clear();  // orphan profiles still participate below, without save warnings
  ojson key = plateSectionToOjson(config);
  key["_actualMeshName"] = source.meshName ? ojson(*source.meshName) : ojson(nullptr);
  key["_expectedMeshName"] = source.expectedMeshName ? ojson(*source.expectedMeshName) : ojson(nullptr);
  key["_componentNames"] = source.geometryComponentNames;
  key["_unresolved"] = ojson::array();
  for (const auto& binding : source.geometryUnresolvedBindings)
    key["_unresolved"].push_back({binding.bodyId, binding.fingerprint, binding.reason});
  key["_profiles"] = ojson::array();
  for (const auto& profile : source.transientProfiles)
    key["_profiles"].push_back({profile.label, profile.breakpoints});
  const TriangleMesh* geometry = source.rawImport ? source.rawImport.get() : source.mesh.get();
  key["_geometry"] = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(geometry));
  return key;
}

ojson plateAuthoringKey(const PlateLabState& source) {
  ojson key = plateDocumentKey(source);
  key["_solveFor"] = {source.solveFor.enabled, source.solveFor.label, source.solveFor.maxJunctionTemp};
  key["_geometryNotice"] = source.geometryImportNotice;
  return key;
}

bool samePlateAuthoring(const PlateLabState& a, const PlateLabState& b) {
  return a.rawImport == b.rawImport && (a.rawImport || a.mesh == b.mesh) &&
      plateAuthoringKey(a) == plateAuthoringKey(b);
}

// Physics edits advance plateInputRevision under the store contract. Geometry labels and
// review messages are UI metadata, compared directly so renaming never needs a solver revision.
bool samePlateMetadata(const PlateLabState& a, const PlateLabState& b) {
  return a.rawImport == b.rawImport && (a.rawImport || a.mesh == b.mesh) &&
      a.meshName == b.meshName && a.expectedMeshName == b.expectedMeshName &&
      a.geometryComponentNames == b.geometryComponentNames &&
      a.geometryImportNotice == b.geometryImportNotice &&
      a.geometryUnresolvedBindings.size() == b.geometryUnresolvedBindings.size() &&
      std::equal(a.geometryUnresolvedBindings.begin(), a.geometryUnresolvedBindings.end(),
          b.geometryUnresolvedBindings.begin(), [](const auto& x, const auto& y) {
            return x.bodyId == y.bodyId && x.fingerprint == y.fingerprint && x.reason == y.reason;
          });
}

// --- E17 1B.1: capture, compare and labels for the document history ----------------------

std::shared_ptr<const PlateSlice> capturePlateSlice(DocumentHistory& history,
                                                    const PlateLabState& source) {
  ++history.stats.captures;
  auto slice = std::make_shared<PlateSlice>();
  slice->authoring = capturePlateAuthoring(source);
  slice->bytes = estimatePlateBytes(slice->authoring);
  return slice;
}

std::shared_ptr<const AmbientSlice> captureAmbientSlice(DocumentHistory& history,
                                                        const AppState::Ambient& ambient) {
  ++history.stats.captures;
  return std::make_shared<AmbientSlice>(AmbientSlice{ambient.T, ambient.relHumidity});
}

std::shared_ptr<const WorkshopSlice> captureWorkshop(DocumentHistory& history,
                                                     const AppState& st) {
  ++history.stats.captures;
  return captureWorkshopSlice(st.workshop.transforms, st.workshop.routes);
}

std::string buildGraphKey(DocumentHistory& history, const std::vector<PartNode>& nodes,
                          const std::vector<PartEdge>& edges) {
  ++history.stats.keyBuilds;
  return graph_io::graphKey(nodes, edges, /*includePositions=*/true);
}

std::shared_ptr<const GraphSlice> captureGraph(DocumentHistory& history,
                                               const std::vector<PartNode>& nodes,
                                               const std::vector<PartEdge>& edges,
                                               std::string key) {
  ++history.stats.captures;
  return captureGraphSlice(nodes, edges, std::move(key));
}

// The idle-frame checks: input revisions, node ids and positions, edge ids, the two ambient
// numbers and the plate metadata. No key is built and nothing is copied. Every graph data edit
// advances cycleInputRevision (the header's staleness rule), so an equal revision with an equal
// shape means an equal graph.
bool graphUnchangedCheap(const GraphSlice& slice, const AppState& st, uint64_t cycleRevision) {
  return st.cycleInputRevision == cycleRevision && sameGraphShape(slice, st.nodes, st.edges);
}
// No revision covers the workshop records, so the idle-frame check is the value compare itself
// (E17 1B.3): two walks over the records, no copy, no key.
bool workshopUnchanged(const WorkshopSlice& slice, const AppState& st) {
  return sameWorkshopValue(slice, st.workshop.transforms, st.workshop.routes);
}
bool plateUnchangedCheap(const PlateSlice& slice, const AppState& st, uint64_t plateRevision) {
  return st.plateInputRevision == plateRevision && samePlateMetadata(slice.authoring, st.plate);
}

// The doc companion (E17 1B.2) for the state that becomes `current`: nothing is read while the
// backing document has not moved since the present companion was taken (every idle frame);
// once it has, the subtrees are compared token for token and copied only when they differ, so
// a save that changed nothing in them keeps the pointer.
void refreshDocSlice(DocumentHistory& h, std::shared_ptr<const DocSlice>& slot,
                     const ojson& document, uint64_t docGeneration) {
  if (slot && h.currentDocGeneration == docGeneration) return;
  if (!slot || !sameDocSlice(*slot, document)) {
    ++h.stats.captures;
    slot = captureDocSlice(document);
  }
  h.currentDocGeneration = docGeneration;
}

// Bring the present state up to date in place: a slice whose cheap check fails is compared by
// value (graph, ambient) or recaptured (plate, the rememberCurrentPlate rule); the doc companion
// follows the backing document's generation. Keeps the label, the view and the serial: a
// refresh never makes a step.
void refreshCurrent(DocumentHistory& h, const AppState& st, const ojson& document,
                    uint64_t docGeneration) {
  if (!h.current) {
    HistoryEntry e;
    e.snapshot.graph = captureGraph(h, st.nodes, st.edges, buildGraphKey(h, st.nodes, st.edges));
    e.snapshot.ambient = captureAmbientSlice(h, st.ambient);
    e.snapshot.workshop = captureWorkshop(h, st);
    e.snapshot.plate = capturePlateSlice(h, st.plate);
    refreshDocSlice(h, e.snapshot.doc, document, docGeneration);
    e.view = st.view;
    e.serial = h.serial;
    h.current = std::move(e);
  } else {
    DocumentSnapshot& s = h.current->snapshot;
    if (!graphUnchangedCheap(*s.graph, st, h.currentCycleRevision)) {
      std::string key = buildGraphKey(h, st.nodes, st.edges);
      if (key != s.graph->key) s.graph = captureGraph(h, st.nodes, st.edges, std::move(key));
    }
    if (!sameAmbientValue(*s.ambient, st.ambient.T, st.ambient.relHumidity))
      s.ambient = captureAmbientSlice(h, st.ambient);
    if (!workshopUnchanged(*s.workshop, st)) s.workshop = captureWorkshop(h, st);
    if (!plateUnchangedCheap(*s.plate, st, h.currentPlateRevision))
      s.plate = capturePlateSlice(h, st.plate);
    refreshDocSlice(h, s.doc, document, docGeneration);
  }
  h.currentCycleRevision = st.cycleInputRevision;
  h.currentPlateRevision = st.plateInputRevision;
}

// A transaction is open and has no mark yet: only then is a label worth building (the first
// label wins, and outside a transaction markUserEdit is a no-op anyway).
bool markWanted(const std::unique_ptr<DocumentHistory>& h) {
  return h && h->pending && !h->markLabel;
}

// partNoun and nodeNoun (the Builder and Workshop label nouns) live in edit_history.cpp.

// Label of a step whose plate changed with no mark (today's Plate Lab history has none).
constexpr const char* kPlateEditLabel = "Plate edit";
}  // namespace

// loadFaceRotation (web engine/plate/stl.ts table consumed by plateMeshState.ts):
// pinned face -> (axis, turns) mapping. See app_state.hpp FaceRotation doc comment for the
// full table; also pinned by the marker-lands-at-min-z sweep in plate_stl_test.cpp.
FaceRotation loadFaceRotation(LoadFace face) {
  switch (face) {
    case LoadFace::NegZ: return {plate::RotAxis::X, 0};
    case LoadFace::PosZ: return {plate::RotAxis::X, 2};
    case LoadFace::NegY: return {plate::RotAxis::X, 1};
    case LoadFace::PosY: return {plate::RotAxis::X, 3};
    case LoadFace::PosX: return {plate::RotAxis::Y, 1};
    case LoadFace::NegX: return {plate::RotAxis::Y, 3};
  }
  return {plate::RotAxis::X, 0};
}

// deriveImportedMesh (web plateMeshState.ts deriveImportedMesh, P1.2 contract): rotate -> split ->
// visible = components not in hiddenBodies (out-of-range indices simply don't match any
// component index — they are neither applied nor rejected here, the caller's settings object
// keeps them verbatim) -> center offset from the VISIBLE merged bbox, applied to ALL
// components -> merged = concat of the visible (translated) components in component order.
DerivedImport deriveImportedMesh(const TriangleMesh& raw, const MeshImportSettings& s) {
  const FaceRotation fr = loadFaceRotation(s.loadFace);
  const TriangleMesh rotated = plate::rotateMesh90(raw, fr.axis, fr.turns);
  std::vector<TriangleMesh> comps = plate::splitComponents(rotated);

  auto isHidden = [&](std::size_t idx) {
    return std::find(s.hiddenBodies.begin(), s.hiddenBodies.end(), static_cast<int>(idx)) !=
           s.hiddenBodies.end();
  };

  // Offset: from the VISIBLE merged bbox when centering (x/y center -> 0, z-min -> 0); zero
  // otherwise. Applied to every component (hidden included) so ghost bodies stay registered.
  std::array<double, 3> offset{0.0, 0.0, 0.0};
  if (s.center) {
    std::array<double, 3> mn{kInf, kInf, kInf};
    std::array<double, 3> mx{-kInf, -kInf, -kInf};
    bool any = false;
    for (std::size_t i = 0; i < comps.size(); i++) {
      if (isHidden(i)) continue;
      const std::vector<float>& p = comps[i].positions;
      if (!p.empty()) any = true;
      for (std::size_t k = 0; k + 2 < p.size(); k += 3) {
        for (int a = 0; a < 3; a++) {
          const double v = static_cast<double>(p[k + static_cast<std::size_t>(a)]);
          if (v < mn[static_cast<std::size_t>(a)]) mn[static_cast<std::size_t>(a)] = v;
          if (v > mx[static_cast<std::size_t>(a)]) mx[static_cast<std::size_t>(a)] = v;
        }
      }
    }
    if (any) {
      offset[0] = -(mn[0] + mx[0]) / 2.0;
      offset[1] = -(mn[1] + mx[1]) / 2.0;
      offset[2] = -mn[2];
    }
  }

  DerivedImport out;
  // Zero offset: reuse the components directly — web parity (plateMeshState.ts skips the copy).
  // translateMesh(0) is NOT a bit-identical no-op: float(double(-0.0f) + 0.0) flushes
  // -0.0f to +0.0f, so translating would bit-diverge from the web for meshes carrying -0.
  if (offset[0] == 0.0 && offset[1] == 0.0 && offset[2] == 0.0) {
    out.bodies = std::move(comps);
  } else {
    out.bodies.reserve(comps.size());
    for (const TriangleMesh& c : comps) {
      out.bodies.push_back(plate::translateMesh(c, offset[0], offset[1], offset[2]));
    }
  }

  std::size_t total = 0;
  for (std::size_t i = 0; i < out.bodies.size(); i++) {
    if (!isHidden(i)) total += out.bodies[i].positions.size();
  }
  std::vector<float> merged;
  merged.reserve(total);
  for (std::size_t i = 0; i < out.bodies.size(); i++) {
    if (isHidden(i)) continue;
    const std::vector<float>& p = out.bodies[i].positions;
    merged.insert(merged.end(), p.begin(), p.end());
  }
  out.merged.positions = std::move(merged);
  return out;
}

// --------------------------------------------------------------------------------------------
// Ctor / dtor — defaults verbatim from plateSlice.ts defaultPlateLabState and
// plateInput.ts defaultPlateChannelsUI (app_state.hpp already
// carries the scalar defaults as member initializers; here we set the composite ones the header
// left for the .cpp: material, wettedMode, load). doc_ starts as an empty new-design document
// whose top-level shape mirrors serializeDesign so serializeDesign works before any load.
// --------------------------------------------------------------------------------------------
NativePlateCreationMethod nativePlateTemplateCreationMethod(const PlateSimInput& input,const std::string& presetId) {
  NativePlateCreationMethod result;
  const auto issue=cryo::plate::adaptivePlateCapabilityIssue(input);
  // E18 / spec 2A (2A.3): the two generated cold plates. "cold-plate-serpentine" is one
  // multi-pass void, which Adaptive refuses (several section contours), so it is created Uniform
  // with a notice (D-E18-5); createColdPlate sets 0.5 mm.
  // E17 1D.9 ([F] ruling 52; owner decision of 2026-11-24): the Waterblock and
  // "cold-plate-parallel" are created Uniform too, at 0.25 mm (loadPlateDesignPreset) and 0.5 mm
  // (createColdPlate). No Adaptive policy measured meets the 0.2 K target on either plate within
  // the default budgets, and Uniform at these sizes is closer to a finer run and far faster. The
  // notice states the measured accuracy and that a Uniform run has no Resolution check, which is
  // the only reason the first run carries no resolution warning.
  // E17 1D.11 ([F] ruling 61 (a); owner decision of 2026-12-08, relayed; option (2) of ruling 57):
  // "thermetery-2hp-404a-14900k" (the pool template, not the "-jet" variant) is created Uniform at
  // 0.25 mm too (loadPlateDesignPreset), for the same reason: the Adaptive default stops its first
  // run on the request budget (E16_RESOURCE_LIMIT) and a budget alone does not meet the target
  // (ruling 57). Uniform at 0.25 mm runs in the time of today's stopped run and was measured close
  // to the estimated limit. The four bath templates stay Adaptive.
  const bool serpentine=presetId=="cold-plate-serpentine";
  const bool waterblock=presetId=="waterblock";
  const bool parallel=presetId=="cold-plate-parallel";
  const bool pool404a=presetId=="thermetery-2hp-404a-14900k";
  if(issue || presetId=="sco2-block" || serpentine || waterblock || parallel || pool404a) {
    result.discretization=DiscretizationSpec{1,DiscretizationMode::Uniform,std::nullopt};
    result.notice=issue?"This new template uses Uniform/manual: "+*issue:
        serpentine?"This new serpentine cold plate uses Uniform/manual at 0.5 mm: Adaptive coupling does not qualify a multi-pass channel, so the solve is coarser and slower than a parallel-bore plate's. Its pressure drop leaves out the turn losses and is a lower bound.":
        waterblock?"This new waterblock uses Uniform/manual at 0.25 mm. Its peak temperature was measured about 0.2 K below a run at half the voxel size (0.125 mm), and the finer run is not the limit either. A Uniform run has no Resolution check, so no resolution warning appears and the result carries no evidence of its own accuracy. Adaptive did not reach its 0.2 K target on this plate within the default budgets.":
        pool404a?"This new 404A pool template uses Uniform/manual at 0.25 mm. Against a refinement series from 1 mm to 0.125 mm its source mean was measured about 0.03 K above the estimated limit and its hottest cell about 0.2 K below it. A Uniform run has no Resolution check, so no resolution warning appears and the result carries no evidence of its own accuracy. Adaptive did not reach its 0.2 K target on this plate within the default budgets.":
        parallel?"This new parallel cold plate uses Uniform/manual at 0.5 mm. Its peak temperature was measured about 0.15 K below a run at half the voxel size (0.25 mm), and the finer run is not the limit either. A Uniform run has no Resolution check, so no resolution warning appears and the result carries no evidence of its own accuracy. Adaptive did not reach its 0.2 K target on this plate within the default budgets.":
        "This new experimental supercritical CO2 template uses Uniform/manual: its operating point has not qualified Adaptive coupling within the default budgets. Explicit Adaptive remains available for qualified operating points.";
  } else {
    AdaptiveDiscretizationPolicy policy;
    // E17 1D.8 ([F] ruling 51): the four bath templates mark at half the target, to a 0.125 mm
    // floor in 5 passes, so their first run meets the Resolution check. By preset id, not by
    // wetted mode: the 404a is a pool template too, but since E17 1D.11 it is created Uniform and
    // never reaches this branch. What does reach it and is not a bath template ("-jet", the
    // tec-cold-plate, the sample plate) keeps the default policy.
    if(presetId=="ln2-pot" || presetId=="dry-ice-pot" || presetId=="novec-immersion" ||
        presetId=="water-vacuum-bath") {
      policy.minCellSize=.000125;policy.maxRefinementPasses=5;policy.markingFraction=.5;
    }
    result.discretization=DiscretizationSpec{1,DiscretizationMode::Adaptive,policy};
  }
  return result;
}

AppState::AppState(PlateCreationPolicy creationPolicy)
    : history_(std::make_unique<DocumentHistory>()) {
  // Composite plate defaults (header comments defer these to app_state.cpp).
  plate.material = PlateMaterial{"Copper", 390};
  plate.wettedMode = WettedMode::InternalChannels;
  plate.load =
      LoadMap{{HeatSourceRect{0.015, 0.015, 0.03, 0.03, 400, std::string("die")}}};

  if(creationPolicy==PlateCreationPolicy::NativeQualifiedDefaults)
    plate.discretization=DiscretizationSpec{1,DiscretizationMode::Adaptive,AdaptiveDiscretizationPolicy{}};

  // Empty new-design backing document, in serializeDesign's top-level key order so an
  // unedited store already serializes to a valid v5 design. version/app/nodes/edges/ambient/
  // workshop{transforms,routes}/plate. (save() re-stamps version 5 regardless; the value
  // here just keeps the backing doc self-consistent.)
  ojson doc = ojson::object();
  doc["version"] = 5;
  doc["app"] = "cryo-studio";
  doc["nodes"] = ojson::array();
  doc["edges"] = ojson::array();
  ojson amb = ojson::object();
  amb["T"] = ambient.T;
  amb["relHumidity"] = ambient.relHumidity;
  doc["ambient"] = std::move(amb);
  ojson ws = ojson::object();
  ws["transforms"] = ojson::object();
  ws["routes"] = ojson::object();
  doc["workshop"] = std::move(ws);
  doc["plate"] = plateSectionToOjson(plate);

  doc_ = std::make_unique<DesignFile>();
  // open() sanitizes + adopts the document (no nodes ⇒ trivially valid). This wires the typed
  // views so a later serializeDesign patches a well-formed base.
  doc_->open(doc.dump());

  // E17 1A.1 ([F] ruling 2026-11-17): a freshly constructed AppState reads clean, the same as
  // after newDesign. Last statement of the only constructor, so every member documentKey()
  // reads (nodes, edges, ambient, workshop, plate) is initialised. It needs no engine, no
  // props and no geometry, and for an empty design it serializes a few hundred bytes.
  markDocumentSaved();
}

AppState::~AppState() = default;

// --------------------------------------------------------------------------------------------
// Builder graph transitions (graphActions.ts/graphSlice.ts): the staleness matrix plus
// graph-input revision invalidation. Position/selection-only changes do neither.
// --------------------------------------------------------------------------------------------

// onNodesChange(position) analogue — never marks stale (graphActions.ts non-structural branch).
void AppState::moveNode(const std::string& id, Vec2 position) {
  if (markWanted(history_)) markUserEdit("Move " + nodeNoun(nodes, id));  // E17 1B.1
  for (PartNode& n : nodes) {
    if (n.id == id) {
      n.position = position;
      break;
    }
  }
}

// onEdgesChange(remove) analogue — marks stale (graphActions.ts structural branch).
void AppState::deleteEdge(const std::string& id) {
  if (markWanted(history_)) markUserEdit("Delete wire");  // E17 1B.1
  // Detach from caller storage: `id` may alias the very edge this erase shifts/destroys (the
  // remove_if predicate keeps reading it while elements move), e.g. a caller passing edge.id.
  const std::string edgeId = id;
  edges.erase(std::remove_if(edges.begin(), edges.end(),
                             [&](const PartEdge& e) { return e.id == edgeId; }),
              edges.end());
  cycleStale = true;
  invalidateGraphInputs();
}

// onConnect (graphActions.ts connectGraph): id template + one-edge-per-(source,handle)-AND-per-
// (target,handle) replacement filter, defaults 'out'/'in' in the comparison. Marks stale.
void AppState::onConnect(const Connection& connection) {
  if (markWanted(history_)) {  // E17 1B.1
    markUserEdit("Connect " + nodeNoun(nodes, connection.source) + " to " +
                 nodeNoun(nodes, connection.target));
  }
  const std::string sh = connection.sourceHandle.value_or("out");
  const std::string th = connection.targetHandle.value_or("in");

  PartEdge edge;
  edge.id = "e" + connection.source + ":" + sh + "-" + connection.target + ":" + th;
  edge.source = connection.source;
  edge.target = connection.target;
  edge.sourceHandle = connection.sourceHandle;
  edge.targetHandle = connection.targetHandle;

  // one edge per (source handle) and per (target handle): replace existing.
  std::vector<PartEdge> kept;
  kept.reserve(edges.size() + 1);
  for (const PartEdge& e : edges) {
    const bool sameSourceHandle =
        e.source == edge.source && e.sourceHandle.value_or("out") == sh;
    const bool sameTargetHandle =
        e.target == edge.target && e.targetHandle.value_or("in") == th;
    if (sameSourceHandle || sameTargetHandle) continue;  // filtered out (replaced)
    kept.push_back(e);
  }
  kept.push_back(std::move(edge));
  edges = std::move(kept);
  cycleStale = true;
  invalidateGraphInputs();
}

// addPart (graphActions.ts addGraphPart): id `{kind}-{counter++}` with defaultPartData, selects it,
// marks stale. Returns the new id.
std::string AppState::addPart(PartKind kind, Vec2 position) {
  if (markWanted(history_)) markUserEdit("Add " + partNoun(kind));  // E17 1B.1
  std::string id = std::string(toString(kind)) + "-" + std::to_string(nodeCounter_++);
  PartNode node;
  node.id = id;
  node.position = position;
  node.data = defaultPartData(kind);
  nodes.push_back(std::move(node));
  selectedNodeId = id;
  cycleStale = true;
  invalidateGraphInputs();
  return id;
}

// setEdgeLine (graphActions.ts setGraphEdgeLine): deep-equal no-op guard (missing edge or unchanged spec ⇒
// no stale re-flag, no edges churn). Marks stale on real change.
void AppState::setEdgeLine(const std::string& edgeId, const std::optional<LineSpec>& line) {
  auto it = std::find_if(edges.begin(), edges.end(),
                         [&](const PartEdge& e) { return e.id == edgeId; });
  if (it == edges.end()) return;  // e.g. a flushed write for a just-deleted tube

  const std::optional<LineSpec>& current = it->line;
  bool unchanged;
  if (!line.has_value()) {
    unchanged = !current.has_value();
  } else {
    unchanged = current.has_value() && current->length == line->length &&
                current->innerDiameter == line->innerDiameter &&
                current->bendCount == line->bendCount &&
                current->totalBendAngle == line->totalBendAngle &&
                current->heatGain == line->heatGain &&
                sameSegments(current->segments, line->segments);
  }
  if (unchanged) return;

  it->line = line;  // set or clear
  cycleStale = true;
  invalidateGraphInputs();
}

// updateNodeData (graphActions.ts updateGraphNodeData): replace the node's data (kind unchanged by contract).
// Marks stale.
void AppState::updateNodeData(const std::string& id, const PartData& data) {
  if (markWanted(history_)) markUserEdit("Edit " + nodeNoun(nodes, id));  // E17 1B.1
  for (PartNode& n : nodes) {
    if (n.id == id) {
      n.data = data;
      break;
    }
  }
  cycleStale = true;
  invalidateGraphInputs();
}

// deleteNode (graphActions.ts deleteGraphNode): remove the node + its edges; clear selection if it pointed
// here. Marks stale.
void AppState::deleteNode(const std::string& id) {
  if (markWanted(history_)) markUserEdit("Delete " + nodeNoun(nodes, id));  // E17 1B.1
  // Detach from caller storage: `id` may alias the erased node's own id string (the Inspector's
  // Delete-part passes node->id) — the node erase would leave it dangling for the edge-cascade
  // filter and the selection compare below (UB; N6 gate fix).
  const std::string nodeId = id;
  nodes.erase(std::remove_if(nodes.begin(), nodes.end(),
                             [&](const PartNode& n) { return n.id == nodeId; }),
              nodes.end());
  edges.erase(
      std::remove_if(edges.begin(), edges.end(),
                     [&](const PartEdge& e) { return e.source == nodeId || e.target == nodeId; }),
      edges.end());
  if (selectedNodeId.has_value() && *selectedNodeId == nodeId) selectedNodeId = std::nullopt;
  cycleStale = true;
  invalidateGraphInputs();
}

// clearGraph (graphActions.ts clearGraphState): empty graph; reset result/stale/compileErrors.
void AppState::clearGraph() {
  nodes.clear();
  edges.clear();
  cycleResult.reset();
  cycleStale = false;
  compileErrors.clear();
  invalidateGraphInputs();
}

// setGraph (graphActions.ts replaceGraphState + allocator.observe): bulk load; advance the node
// counter past supplied ids; reset
// result/stale/compileErrors.
void AppState::setGraph(std::vector<PartNode> newNodes, std::vector<PartEdge> newEdges) {
  nodes = std::move(newNodes);
  edges = std::move(newEdges);
  advanceNodeCounter();
  cycleResult.reset();
  cycleStale = false;
  compileErrors.clear();
  invalidateGraphInputs();
}

// --------------------------------------------------------------------------------------------
// Engine / cycle transitions
// --------------------------------------------------------------------------------------------

// web initEngine resolve (cycleSlice.ts success branch).
void AppState::engineReady(std::vector<FluidInfo> list) {
  engineCoordinator = setEngineAvailability(engineCoordinator, EngineAvailability::Ready);
  workerError = std::nullopt;
  fluids = std::move(list);
}

// web initEngine reject (cycleSlice.ts catch branch).
void AppState::engineFailed(const std::string& message) {
  engineCoordinator = setEngineAvailability(engineCoordinator, EngineAvailability::Error);
  workerError = message;
}

// setAmbient (cycleSlice.ts): patch T/relHumidity; stale IFF a cycleResult exists.
void AppState::setAmbient(std::optional<double> T, std::optional<double> relHumidity) {
  markUserEdit("Edit ambient");  // E17 1B.1
  if (T.has_value()) ambient.T = *T;
  if (relHumidity.has_value()) ambient.relHumidity = *relHumidity;
  cycleStale = (cycleResult != nullptr);
  ++cycleInputRevision;
  if (platePowerSearchUsesCycle()) ++plateInputRevision;
}

// beginRunCycle (cycleSlice.ts runCycle admission): compileGraph → compileErrors always set; nullopt on no
// spec. A valid spec still returns nullopt when availability is not ready or another job owns
// the serial worker. Success returns the spec with its generation claim.
std::optional<CycleRunRequest> AppState::beginRunCycle() {
  CompileOutput out = cycleRunInputs();
  compileErrors = out.errors;
  if (!out.spec.has_value()) return std::nullopt;

  SystemSpec spec = std::move(*out.spec);
  const auto started = startEngineJob(engineCoordinator, EngineJobKind::Cycle);
  if (!started.has_value()) return std::nullopt;
  engineCoordinator = started->coordinator;
  activeCycleInputRevision_ = cycleInputRevision;
  return CycleRunRequest{std::move(spec), started->token};
}

// E18 2E.2 (spec 2E "Validity"): beginRunCycle's compile without the claim or the compileErrors
// write. The ambient attach is compileGraphForRun's (E18 2E.8: its one definition, shared with
// the cycle sweep), so the request and the current-state fingerprint cannot disagree about it.
CompileOutput AppState::cycleRunInputs() const {
  return compileGraphForRun(nodes, edges, AmbientConditions{ambient.T, ambient.relHumidity});
}

// finishRunCycle (cycleSlice.ts success completion): only the owning token with the captured
// cycleInputRevision may publish result/domes/navigation. A changed input revision releases
// that same claim without publishing; another generation is never released.
void AppState::finishRunCycle(const EngineJobToken& token,
                              std::shared_ptr<const SystemResult> result,
                              std::map<std::string, SaturationDome> newDomes, bool stay) {
  if (!ownsEngineJob(engineCoordinator, token)) return;
  if (cycleInputRevision != activeCycleInputRevision_) {
    engineCoordinator = finishEngineJob(engineCoordinator, token);
    return;
  }
  cycleResult = std::move(result);
  for (auto& [k, v] : newDomes) {
    domes.emplace(k, std::move(v));  // emplace: existing keys win (web only fetched missing)
  }
  cycleStale = false;
  ++plateInputRevision;
  if (!stay) view = AppView::Results;
  engineCoordinator = finishEngineJob(engineCoordinator, token);
}

// failRunCycle (cycleSlice.ts failure completion): the owning token publishes an error-shaped
// SystemResult only while its captured cycleInputRevision is current. Otherwise it releases
// without publishing. Result acceptance and claim release are one synchronous transition.
void AppState::failRunCycle(const EngineJobToken& token, const std::string& message) {
  if (!ownsEngineJob(engineCoordinator, token)) return;
  if (cycleInputRevision != activeCycleInputRevision_) {
    engineCoordinator = finishEngineJob(engineCoordinator, token);
    return;
  }
  auto r = std::make_shared<SystemResult>();
  r->ok = false;
  r->loops = {};
  r->netCapacity = 0;
  r->systemCOP = 0;
  r->iterations = 0;
  r->residual = 0;
  r->warnings = {};
  r->error = message;
  cycleResult = std::move(r);
  cycleStale = false;
  ++plateInputRevision;
  engineCoordinator = finishEngineJob(engineCoordinator, token);
}

// --------------------------------------------------------------------------------------------
// Plate lab transitions
// --------------------------------------------------------------------------------------------

// E7δ parametric design presets (mirror of src/domain/plate/designPresets.ts).
// Top-seal box over a pot's open rim (D-E7-18; mirror of designPresets.ts bathPotSeal). The z
// offsets are EMPIRICALLY tuned to the shipped pots, not a general voxel-size derivation (regress#6
// / ui F6): the `pz - 0.0015` floor caps the top interior cell column for dx ≤ 2 mm (default 1 mm),
// but at dx ≳ 2.5 mm the discretization leaks the classification (both pots fail the one-cavity
// invariant at dx ∈ {2.5, 2.9, 3.0} mm) — coarser voxels degrade LOUDLY via BATH_NO_INTERIOR_VOID,
// so the supported range for the shipped pots is dx ≤ 2 mm. `pz + 0.026` clears the tallest rim.
PortRegion bathPotSeal(double px, double py, double pz, double wall) {
  return PortBox{{wall, wall, pz - 0.0015}, {px - wall, py - wall, pz + 0.026}};
}

const std::vector<PlateDesignPreset>& plateDesignPresets() {
  static const std::vector<PlateDesignPreset> presets = [] {
    std::vector<PlateDesignPreset> v;
    PlateDesignPreset ln2;
    ln2.id = "ln2-pot";
    ln2.name = "LN2 pot";
    ln2.description =
        "A 40 × 40 × 24 mm copper pot: liquid nitrogen poured into the interior cavity boils on "
        "the inner walls (nucleate pool boiling) while the die is bolted to the exterior base.";
    ln2.meshName = "LN2 pot (procedural)";
    ln2.px = 0.04; ln2.py = 0.04; ln2.pz = 0.024; ln2.wall = 0.006; ln2.floor = 0.006;
    ln2.material = PlateMaterial{"Copper", 390};
    ln2.wettedMode = WettedMode::Bath;
    ln2.load.sources = {HeatSourceRect{0.014, 0.014, 0.012, 0.012, 40, "die"}};
    ln2.bathFamily = BathFamily::NucleatePool;
    ln2.bathFluid = "Nitrogen";
    ln2.bathPressure = 101325;
    ln2.bathTemp = 194.7;
    ln2.bathPouredBasis = "mass";
    ln2.bathPouredValue = 0.006;
    v.push_back(ln2);

    PlateDesignPreset dry;
    dry.id = "dry-ice-pot";
    dry.name = "Dry-ice bath";
    dry.description =
        "A wider/shallower 60 × 60 × 16 mm copper pot: a dry-ice/IPA slurry poured into the "
        "interior cavity cools the inner walls by natural convection while the die is bolted to "
        "the base.";
    dry.meshName = "Dry-ice pot (procedural)";
    dry.px = 0.06; dry.py = 0.06; dry.pz = 0.016; dry.wall = 0.006; dry.floor = 0.006;
    dry.material = PlateMaterial{"Copper", 390};
    dry.wettedMode = WettedMode::Bath;
    dry.load.sources = {HeatSourceRect{0.02, 0.02, 0.02, 0.02, 30, "die"}};
    dry.bathFamily = BathFamily::NaturalConvection;
    dry.bathFluid = "IPA";
    dry.bathPressure = 101325;
    dry.bathTemp = 194.7;
    dry.bathPouredBasis = "volume";
    dry.bathPouredValue = 1.5e-5;
    v.push_back(dry);

    // E7β waterblock (Q-E7-3 v1): single straight-through-channel, single-phase Water.
    PlateDesignPreset wb;
    wb.id = "waterblock";
    wb.name = "Waterblock";
    wb.description =
        "A 60 × 20 × 8 mm copper waterblock with a single straight through-channel: water is pumped "
        "through the sealed internal channel and carries the die heat away as a sensible temperature "
        "rise (single-phase — no boiling).";
    wb.meshName = "Waterblock (procedural)";
    wb.material = PlateMaterial{"Copper", 390};
    wb.wettedMode = WettedMode::InternalChannels;
    wb.load.sources = {HeatSourceRect{0.024, 0.005, 0.012, 0.01, 200, "die"}};
    wb.wbX = 0.06; wb.wbY = 0.02; wb.wbZ = 0.008; wb.wbChW = 0.005;
    wb.wbChX0 = 0.002; wb.wbChX1 = 0.058; wb.wbChZ0 = 0.002; wb.wbChZ1 = 0.006;
    wb.chInletTemperature = 300;
    wb.chMdot = 0.02;
    wb.chInletPressure = 2e5;
    wb.chInlet = PortBox{{0.0015, 0, 0}, {0.004, 0.02, 0.008}};
    wb.chOutlet = PortBox{{0.056, 0, 0}, {0.0585, 0.02, 0.008}};
    v.push_back(wb);

    // ---------------------------------------------------------------------------------------
    // E7 mode-showcase presets (mirror of designPresets.ts). Physics from the VALIDATED golden
    // case inputs under validation/golden/cases/. The three bath presets reuse the 40×40×24 mm
    // LN2-pot geometry (their golden seals ARE the LN2-pot seal).
    // ---------------------------------------------------------------------------------------
    // sources validation/golden/cases/plate-bath-novec-closed.json
    PlateDesignPreset novec;
    novec.id = "novec-immersion";
    novec.name = "Novec immersion";
    novec.description =
        "The LN2-pot copper cavity filled with Novec 649 as a closed-loop nucleate-pool bath: an "
        "ideal condenser returns the condensate, so the pool boil-off is reported as a vapor-"
        "generation rate rather than consumed (nothing dries out).";
    novec.meshName = "LN2 pot (procedural)";
    novec.px = 0.04; novec.py = 0.04; novec.pz = 0.024; novec.wall = 0.006; novec.floor = 0.006;
    novec.material = PlateMaterial{"Copper", 390};
    novec.wettedMode = WettedMode::Bath;
    novec.load.sources = {HeatSourceRect{0.014, 0.014, 0.012, 0.012, 20, "die"}};
    novec.bathFamily = BathFamily::NucleatePool;
    novec.bathFluid = "Novec649";
    novec.bathPressure = 101325;
    novec.bathTemp = 194.7;
    novec.bathPouredBasis = "mass";
    novec.bathPouredValue = 0.012;
    novec.bathLoop = BathLoop::Closed;
    v.push_back(novec);

    // sources validation/golden/cases/plate-bath-water-vac.json
    PlateDesignPreset watervac;
    watervac.id = "water-vacuum-bath";
    watervac.name = "Water vacuum bath";
    watervac.description =
        "The LN2-pot copper cavity holding water pumped down to ≈ 5 kPa: the pool boils sub-ambient "
        "(Tsat ≈ 33 °C). The low-pressure Cooper correlation extrapolation is flagged "
        "(BATH_LOWPR_COOPER) — an accepted caveat of the sub-atmospheric showcase.";
    watervac.meshName = "LN2 pot (procedural)";
    watervac.px = 0.04; watervac.py = 0.04; watervac.pz = 0.024; watervac.wall = 0.006;
    watervac.floor = 0.006;
    watervac.material = PlateMaterial{"Copper", 390};
    watervac.wettedMode = WettedMode::Bath;
    watervac.load.sources = {HeatSourceRect{0.014, 0.014, 0.012, 0.012, 40, "die"}};
    watervac.bathFamily = BathFamily::NucleatePool;
    watervac.bathFluid = "Water";
    watervac.bathPressure = 5000;
    watervac.bathTemp = 194.7;
    watervac.bathPouredBasis = "mass";
    watervac.bathPouredValue = 0.007;
    v.push_back(watervac);

    // sources validation/golden/cases/plate-tec-flooded.json (TEC composes with a bath — the E0
    // alternative has no sealed cavity for the preset void-classification guard).
    PlateDesignPreset tec;
    tec.id = "tec-cold-plate";
    tec.name = "TEC cold plate";
    tec.description =
        "A thermoelectric (Peltier) stage under the die, pumping its heat into the LN2-pot copper "
        "plate cooled by a dry-ice/IPA natural-convection bath (≈ −78.5 °C). The die junction sits "
        "below the plate base at the TEC cold-side temperature.";
    tec.meshName = "LN2 pot (procedural)";
    tec.px = 0.04; tec.py = 0.04; tec.pz = 0.024; tec.wall = 0.006; tec.floor = 0.006;
    tec.material = PlateMaterial{"Copper", 390};
    tec.wettedMode = WettedMode::Bath;
    HeatSourceRect tecDie{0.014, 0.014, 0.012, 0.012, 4, "die"};
    tecDie.tec = TecStageSpec{57, 66, 6.4, 14.4, 300, 2, std::nullopt};
    tec.load.sources = {tecDie};
    tec.bathFamily = BathFamily::NaturalConvection;
    tec.bathFluid = "IPA";
    tec.bathPressure = 101325;
    tec.bathTemp = 194.7;
    tec.bathPouredBasis = "volume";
    tec.bathPouredValue = 7e-6;
    v.push_back(tec);

    // sources validation/golden/cases/plate-sc-sco2-mild.json (waterblock-style channel geometry).
    PlateDesignPreset sco2;
    sco2.id = "sco2-block";
    sco2.name = "Supercritical CO₂ block (EXPERIMENTAL)";
    sco2.description =
        "The waterblock channel run with supercritical CO₂ (R744) above the critical point: ≈ 32 °C "
        "inlet at 80 bar stays a single dense phase (no boiling, no dryout). Uses the EXPERIMENTAL "
        "Jackson heat-transfer correlation.";
    sco2.meshName = "Waterblock (procedural)";
    sco2.material = PlateMaterial{"Copper", 390};
    sco2.wettedMode = WettedMode::InternalChannels;
    sco2.load.sources = {HeatSourceRect{0.024, 0.005, 0.012, 0.01, 200, "die"}};
    sco2.wbX = 0.06; sco2.wbY = 0.02; sco2.wbZ = 0.008; sco2.wbChW = 0.005;
    sco2.wbChX0 = 0.002; sco2.wbChX1 = 0.058; sco2.wbChZ0 = 0.002; sco2.wbChZ1 = 0.006;
    sco2.chPhase = ChannelPhase::Supercritical;
    sco2.chInletTemperature = 305;
    sco2.chMdot = 0.06;  // the ζ golden's mdotTotal — cleanest solve on the waterblock channel
    sco2.chInletPressure = 8e6;
    sco2.chInlet = PortBox{{0.0015, 0, 0}, {0.004, 0.02, 0.008}};
    sco2.chOutlet = PortBox{{0.056, 0, 0}, {0.0585, 0.02, 0.008}};
    v.push_back(sco2);

    // ---------------------------------------------------------------------------------------
    // E12β FLOODED-POOL pair (the jet UI arc's shipped demo; mirror of designPresets.ts). Both
    // entries are the SAME rig — the procedural 60 × 60 × 8 mm sample cold plate fully flooded with
    // R404A at 1.2 bar (the pool state of the two R404A plate jet goldens: Tsat 231.249 K,
    // ρf/ρg ≈ 201, Zuber CHF ≈ 238.5 kW/m²) under a CENTRED 12 × 24 mm die at 253 W (a 14900K
    // package at its PL2/MTP) — and differ in exactly one field: the jet array. That is the point:
    // loading one after the other shows what the jet credit is worth on an otherwise identical
    // design. The mesh is the kSampleMeshName sentinel, the one geometry the standalone lowering
    // rebuilds by itself, so these designs stay solvable on the legacy CLI too.
    const HeatSourceRect k14900kDie{0.024, 0.018, 0.012, 0.024, 253, "die"};

    PlateDesignPreset pool;
    pool.id = "thermetery-2hp-404a-14900k";
    pool.name = "2hp single-stage 404A + 14900K die";
    pool.description =
        "The procedural 60 × 60 × 8 mm copper cold plate fully flooded with R404A at 1.2 bar (≈ −42 °C) "
        "— the suction-side pool a 2 HP single-stage R404A machine holds (Builder demo "
        "\"Thermetery 2 HP single-stage\"; switch the pool source to From cycle to let the solved "
        "loop set it) — with a centred 12 × 24 mm die dissipating 253 W.";
    pool.meshName = cryo::plate::kSampleMeshName;
    pool.material = PlateMaterial{"Copper", 390};
    pool.wettedMode = WettedMode::FloodedPool;
    pool.load.sources = {k14900kDie};
    pool.poolRefrigerant = "R404A";
    pool.poolPressure = 1.2e5;
    pool.floodLevel = 1.0;
    pool.floodVaporH = 40;
    v.push_back(pool);

    // The jet variant. Geometry is deliberately A-2 WELL-POSED on the FULL TOP FACE (E12 review
    // A-2, jetChf.hpp): the footprint covers the whole 60 × 60 mm plate and the full pool submerges
    // its canonical +z faces — the demo-safe choice, because with a CENTRED die the peak +z flux
    // is attained on several faces at once and a proper sub-rect can leave the peak family untouched, crediting
    // nothing (E3 reconnaissance F-1) — and the array TILES that footprint EXACTLY:
    // N·pitch² = 36 · (10 mm)² = 3.6e-3 m² == target.w·target.d, so the cell-consistency transfer
    // (A-2(iii)) is silent at a mismatch of 0, the 6 × 6 shape spans (6−1)·10 = 50 mm ≤ 60 mm so
    // the array FITS (A-2(ii)), and D_n / pitch / N / A_r / H·D_n⁻¹ / U_n all sit inside the fitted
    // database. H = 8 mm is inside the 6.2·D_n = 12.4 mm potential core ⇒ f_arr = 1 exactly (no
    // standoff derate). What is NOT in band — and cannot be, at this product's pool pressures — is
    // ρf/ρg ≈ 201 vs the fitted 28.7–96, so the standing density-ratio transfer disclosure fires
    // on this preset by design, alongside the unconditional confined→unconfined configuration
    // transfer (A-1). Both are correct, expected, and are the reason the preset exists in a
    // product that refuses to hide them.
    PlateDesignPreset poolJet = pool;
    poolJet.id = "thermetery-2hp-404a-14900k-jet";
    poolJet.name = "2hp single-stage 404A + 14900K die (jet array)";
    poolJet.description =
        "The same 253 W 14900K die on the same R404A pool, with a 36-nozzle submerged jet array "
        "(2 mm nozzles on a 10 mm pitch, 8 mm standoff, 1 m/s) aimed at the whole top face. The "
        "jet raises the CHF CEILING inside its footprint — it does not change the boiling closure "
        "at design load — so the plate carries the same die further from dryout. The credit is a "
        "correlation transfer and says so in its own warnings.";
    PlateJetUI jet;
    jet.jets = 36;
    jet.nozzleDiameter = 2e-3;
    jet.pitch = 10e-3;
    jet.standoff = 8e-3;
    jet.target = cryo::FloodedJetTarget{0.0, 0.0, 0.06, 0.06};  // the full 60 × 60 mm top face
    jet.drive = JetDrive::Velocity;
    jet.nozzleVelocity = 1.0;
    poolJet.jet = jet;
    v.push_back(poolJet);
    return v;
  }();
  return presets;
}

namespace {

// F10 void-classification invariant for a preset at a voxel size (regress#3 / D-E7-18), enforced in
// the LOAD path before any solve. Per-family replica of the invariant design_presets_test.cpp
// asserts: a bath pot seals its rim with the single top-seal (both slots) and must classify EXACTLY
// one enclosed cavity with interior cells present and NO reachable exterior void (a sealed pot — the
// seal leaks exterior void in at dx ≳ 2.5 mm, see bathPotSeal); a waterblock seals its enclosed
// channel with the two ports and is an open slab, so only count == 1 with interior cells is required.
// It began as a port of designPresets.ts presetVoidClassificationHolds; the E19 caps below are
// native only, so it no longer mirrors the web.
//
// E18 / spec 2A (2A.3) generalises the count: a generated cold plate seals its channels with its
// derived inlet and outlet bands and must classify exactly `expectedComponents` enclosed cavities
// (channelCount separate bores for Parallel, one multi-pass void for Serpentine). The presets keep
// expecting exactly one, through the wrapper below, unchanged.
//
// E19 cap amendment (docs/PLAN-v2.md, 2026-12-08): the check voxelizes with the design's own cell
// caps (`maxTotalCells`, `maxSolidCells`; absent ⇒ the voxelize.hpp defaults), the caps the solve
// uses, so a raised cap is classified rather than refused. When the voxelizer refuses the grid for a
// cap (GRID_TOO_LARGE, TOO_MANY_SOLID_CELLS or GRID_CAP_UNSUPPORTED) there is nothing to classify and
// the check holds, so the solve refuses with its own cap message instead of a void message that asks
// for another voxel size. Any other voxelization failure does not hold.
//
// E19 no-cap: `budget` is the run's host memory budget (AppState::hostMemoryBudget). At Run
// (`atRun`), a grid whose memory estimate (cryo/conduction_memory.hpp) is over the budget holds
// after voxelize and before classification, so the solve reports the memory refusal. Before Run
// (the card, a preset load, apply), a grid estimated above `interactiveCells`
// (AppState::kInteractiveGridCells) is not voxelized on the UI thread: the check is deferred to
// Run, holds, and `*deferredCells` names the estimate.
bool voidClassificationHolds(const TriangleMesh& mesh, double voxelSize,
                             std::optional<int64_t> maxTotalCells,
                             std::optional<int64_t> maxSolidCells, const PortRegion& sealA,
                             const PortRegion& sealB, int expectedComponents, bool sealed,
                             std::optional<std::uint64_t> budget, bool atRun,
                             std::int64_t interactiveCells,
                             std::optional<std::int64_t>* deferredCells = nullptr) {
  if (!atRun && std::isfinite(voxelSize) && voxelSize > 0) {
    const cryo::plate::MeshBounds bb = cryo::plate::meshBounds(mesh);
    bool finiteBox = true;
    for (std::size_t a = 0; a < 3; ++a)
      finiteBox = finiteBox && std::isfinite(bb.min[a]) && std::isfinite(bb.max[a]);
    if (finiteBox) {
      const cryo::plate::VoxelGridEstimate e = cryo::plate::voxelGridEstimate(
          {bb.max[0] - bb.min[0], bb.max[1] - bb.min[1], bb.max[2] - bb.min[2]}, voxelSize);
      if (e.total > interactiveCells) {
        if (deferredCells != nullptr) *deferredCells = e.total;
        return true;  // the check runs when the run starts
      }
    }
  }
  const cryo::plate::VoxelizeOutcome vox =
      cryo::plate::voxelize(mesh, voxelSize, maxTotalCells, maxSolidCells);
  if (!vox.ok) {
    for (const cryo::SimWarning& w : vox.warnings)
      if (w.code == "GRID_TOO_LARGE" || w.code == "TOO_MANY_SOLID_CELLS" ||
          w.code == "GRID_CAP_UNSUPPORTED")
        return true;  // a cap refusal: the solve refuses with its own message
    return false;
  }
  if (atRun && budget) {
    const std::uint64_t total = static_cast<std::uint64_t>(vox.grid.nx) *
                                static_cast<std::uint64_t>(vox.grid.ny) *
                                static_cast<std::uint64_t>(vox.grid.nz);
    if (cryo::conduction::memory::uniformHostBytes(
            total, static_cast<std::uint64_t>(vox.solidCount)) > *budget)
      return true;  // the solve refuses with the memory refusal
  }
  const std::vector<std::uint8_t> cls = cryo::plate::classifyVoidsSealed(vox.grid, sealA, sealB);
  int internal = 0;
  int outside = 0;
  for (std::uint8_t c : cls) {
    if (c == 2) ++internal;       // VOID_INTERNAL=2 (channels/label.hpp)
    else if (c == 1) ++outside;   // VOID_OUTSIDE=1
  }
  if (cryo::plate::labelComponents(vox.grid, cls).count != expectedComponents || internal == 0)
    return false;
  return sealed ? outside == 0 : true;  // sealed pot has no reachable exterior void; open slab does
}

bool presetVoidClassificationHolds(const PlateDesignPreset& preset, const TriangleMesh& mesh,
                                   double voxelSize, std::optional<int64_t> maxTotalCells,
                                   std::optional<int64_t> maxSolidCells,
                                   std::int64_t interactiveCells) {
  const bool isBath = preset.wettedMode == WettedMode::Bath;
  if (isBath) {
    const PortRegion seal = bathPotSeal(preset.px, preset.py, preset.pz, preset.wall);
    return voidClassificationHolds(mesh, voxelSize, maxTotalCells, maxSolidCells, seal, seal, 1,
                                   true, std::nullopt, false, interactiveCells);
  }
  return voidClassificationHolds(mesh, voxelSize, maxTotalCells, maxSolidCells, preset.chInlet,
                                 preset.chOutlet, 1, false, std::nullopt, false, interactiveCells);
}

// A refused plate run has no field or operating point. Preserve the reason for the Results pane.
std::shared_ptr<PlateSimResult> plateRunRefusal(std::string error,
                                                std::vector<SimWarning> warnings) {
  constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
  auto r = std::make_shared<PlateSimResult>();
  r->ok = false;
  r->grid = VoxelGridInfo{0, 0, 0, 0, {0, 0, 0}};
  r->Tmax = kNaN;
  r->TmaxLocation = {0, 0, 0};
  r->TbaseAvg = kNaN;
  r->Rjc = kNaN;
  r->totalPower = 0;
  r->wettedArea = 0;
  r->energyBalance = PlateSimResult::EnergyBalance{0, 0, kNaN};
  r->iterations = 0;
  r->residual = kNaN;
  r->error = std::move(error);
  r->warnings = std::move(warnings);
  return r;
}

std::shared_ptr<PlateSimResult> plateRunRefusal(std::string error) {
  return plateRunRefusal(std::move(error), {});
}

}  // namespace

// E17 1D.9 ([F] ruling 52): the Waterblock template's Uniform voxel size, m. Its 542,720 solid
// voxels sat about 10% under the default solid cap of that time, 600,000.
constexpr double kWaterblockTemplateVoxelSize = 0.25e-3;
// E17 1D.9: the Waterblock template's authored solid-cell cap, twice the default of that time
// (600,000). D-V4-7 (docs/PLAN-v0.4-batch.md) records the 600,000 default as a latency guard of the
// web era, not a correctness limit. The template's measured run at 542,720 solid voxels takes about
// 2 s. Since the E19 cap amendment the default MAX_SOLID_CELLS (voxelize.hpp) is above this
// authored value, which now lowers the template's cap; the amendment keeps it (dropping it is a
// separate choice). The template does not depend on it: its 542,720 solid voxels sit under 600,000
// as well. cryostudio::e16_defaults' default-cap case removes this cap; since E19 that runs the
// template under MAX_SOLID_CELLS, so the case no longer checks the 600,000 margin.
constexpr int64_t kWaterblockTemplateMaxSolidCells = 1'200'000;
// E17 1D.11 ([F] ruling 61 (a)): the 404a pool template's Uniform voxel size, m.
constexpr double k404aTemplateVoxelSize = 0.25e-3;
// E17 1D.11: the 404a template's authored solid-cell cap. At 0.25 mm it has 1,484,800 solid voxels,
// above the default solid cap of that time (600,000), so unlike the Waterblock it could not run
// under the default cap. Ruling 61 (b): the default rose in E19 (MAX_SOLID_CELLS, voxelize.hpp),
// and the template's voxels now fit under it; the amendment keeps this authored value, which now
// lowers the template's cap. No total-cell cap is authored: the bounding box is 240 x 240 x 32 =
// 1,843,200 cells, under MAX_TOTAL_CELLS.
constexpr int64_t k404aTemplateMaxSolidCells = 2'000'000;
// E17 1D.9 (third part; ruling 55): the voxel size of a fresh state, which every plate design
// preset other than the Waterblock created Uniform authors. Read from the member initializer so
// the value is written once.
const double kFreshPlateVoxelSize = PlateLabState{}.voxelSize;

// loadPlateDesignPreset (plateSlice.ts): seed mesh (via setPlateMesh — clears the stale result +
// resets import state, one revision bump) then the plate config + channels-UI bath keys. Unknown
// id ⇒ no-op (matches the web find-or-return).
void AppState::loadPlateDesignPreset(const std::string& id,PlateCreationPolicy creationPolicy) {
  const std::vector<PlateDesignPreset>& presets = plateDesignPresets();
  const PlateDesignPreset* preset = nullptr;
  for (const PlateDesignPreset& p : presets) {
    if (p.id == id) { preset = &p; break; }
  }
  if (!preset) return;
  // A bath preset builds a pot + seeds the bath keys; a waterblock preset (E7β) builds the single-
  // channel slab + seeds the single-phase channel keys + ports; a flooded-pool preset (E12β)
  // rebuilds the PROCEDURAL SAMPLE PLATE under its sentinel name + seeds the pool source keys and
  // the optional jet array. Mirror of loadPlateDesignPreset.
  if (preset->wettedMode == WettedMode::FloodedPool) {
    setPlateMesh(std::make_shared<const TriangleMesh>(cryo::plate::generateSamplePlate()),
                 preset->meshName);
  } else if (preset->wettedMode == WettedMode::Bath) {
    setPlateMesh(std::make_shared<const TriangleMesh>(cryo::plate::generateBathPotMesh(
                     preset->px, preset->py, preset->pz, preset->wall, preset->floor)),
                 preset->meshName);
  } else {
    setPlateMesh(std::make_shared<const TriangleMesh>(cryo::plate::generateWaterblockMesh(
                     preset->wbX, preset->wbY, preset->wbZ, preset->wbChW, preset->wbChX0,
                     preset->wbChX1, preset->wbChZ0, preset->wbChZ1)),
                 preset->meshName);
  }
  plate.discretization.reset();  // legacy preset API keeps absence semantics
  plate.creationMethodNotice.reset();
  plate.material = preset->material;
  plate.wettedMode = preset->wettedMode;
  plate.load = preset->load;
  // E8/α (D-E8-8, review persistence MAJOR-1): the preset is authoritative for the slab — seed it
  // UNCONDITIONALLY (no α preset carries one ⇒ clears; the β carrier plugs in here). Without this,
  // a loaded slab-bearing design leaks a phantom IHS lid into every subsequently applied preset
  // (the bathLoop unconditional-seed discipline). Mirror of plateSlice.ts.
  plate.ihsBlock = std::nullopt;
  // E13/P0: same unconditional-seed discipline — a preset carries no bodies, so clear them.
  plate.sourceBodies.clear();
  plate.interfaces.clear();
  // E9 (D-E9-7/12), the SAME unconditional-seed discipline: the preset is authoritative, so a
  // transient spec and its label-keyed profiles from the previously loaded design must not ride
  // through. This matters more natively than on the web because `transientProfiles` is a SEPARATE
  // label-keyed store: every shipped preset labels its single source "die" (app_state.cpp:863,
  // designPresets.ts:193), so `resolveBindings` finds exactly one match, emits NO
  // TRANSIENT_PROFILE_UNMATCHED, and the OLD design's power schedule silently drives the preset's
  // die — visibly, in the profile editor — and `serializeDesign` re-attaches it by label. These
  // two lines are the same resets `loadDesign` already does at :1778-1779.
  plate.transient = std::nullopt;
  plate.transientProfiles.clear();
  // E13/P2 (D-E13-17), the SAME unconditional-seed discipline: a preset is a single plate, so a
  // previously loaded design's loop topology (and its per-station power scales, which index
  // stations that no longer exist) must not ride through onto it.
  plate.loop = std::nullopt;
  resetLoopResult();
  // E12β (D-E12-3), the SAME unconditional-seed discipline, and it matters here as much as it does
  // for the slab: the jet array is pool GEOMETRY belonging to the preset's rig, so a jet-less
  // preset must CLEAR the previously loaded preset's array rather than let it ride through onto a
  // different plate (where its footprint means something else entirely, or nothing at all).
  plate.jet = preset->jet;
  if (preset->wettedMode == WettedMode::FloodedPool) {
    // The pool source reuses the channels source keys (effectiveFloodedSpec / design_lower):
    // MANUAL + refrigerant + pressure, so the preset resolves a pool with no builder graph and no
    // cycle solve. floodLevel/floodVaporH are plate-section fields, not channels-UI ones.
    plate.channels.source = ChannelsSource::Manual;
    plate.channels.refrigerantManual = preset->poolRefrigerant;
    plate.channels.inletPressureManual = preset->poolPressure;
    plate.floodLevel = preset->floodLevel;
    plate.floodVaporH = preset->floodVaporH;
  } else if (preset->wettedMode == WettedMode::Bath) {
    plate.channels.bathFamily = preset->bathFamily;
    plate.channels.bathFluid = preset->bathFluid;
    plate.channels.bathPressure = preset->bathPressure;
    plate.channels.bathTemp = preset->bathTemp;
    plate.channels.bathPouredBasis = preset->bathPouredBasis;
    plate.channels.bathPouredValue = preset->bathPouredValue;
    // E7ε: set unconditionally so a preset load is deterministic (a Closed preset seeds Closed;
    // every other bath preset resets to Open — loading Novec-closed then Water-vac must not carry
    // Closed over). Open == default ⇒ still absent on serialize (byte-identical). Mirror of
    // plateSlice.ts; selectEffectiveBathSpec only honors Closed for a nucleatePool bath.
    plate.channels.bathLoop = preset->bathLoop;
    plate.channels.bathSeal = bathPotSeal(preset->px, preset->py, preset->pz, preset->wall);
  } else {
    plate.channels.enabled = true;
    plate.channels.source = ChannelsSource::Manual;
    // E7β singlePhase (default) or E7ζ supercritical; the derive hardcodes the fluid per phase.
    plate.channels.phase = preset->chPhase;
    plate.channels.fluid.reset();  // E15/M0: presets clear (D-E15-11); the derive is fixed-Water
    plate.channels.inletTemperature = preset->chInletTemperature;
    plate.channels.mdotManual = preset->chMdot;
    plate.channels.inletPressureManual = preset->chInletPressure;
    plate.channels.inlet = preset->chInlet;
    plate.channels.outlet = preset->chOutlet;
  }

  if(creationPolicy==PlateCreationPolicy::NativeQualifiedDefaults) {
    // E17 1D.9 (third part; ruling 55): a template creation authors the whole discretization of
    // the new plate, so a template as created does not depend on what was created before it: the
    // voxel size a fresh state has and no cell cap, unless the template authors its own below.
    // Set before the void-classification guard, which then checks the cavity at the size that will
    // run. (LegacyUniform keeps the state's voxel size and caps: it mirrors the frozen web store.)
    plate.voxelSize=kFreshPlateVoxelSize;
    plate.maxSolidCells.reset();
    plate.maxTotalCells.reset();
    const auto input=plateInput();
    if(input) {
      const auto method=nativePlateTemplateCreationMethod(*input,id);
      plate.discretization=method.discretization;plate.creationMethodNotice=method.notice;
      // E17 1D.9 ([F] ruling 52): the Waterblock template runs Uniform at 0.25 mm. Its solid-cell
      // cap is authored beside the voxel size (saved present-iff-set, part of the document key and
      // of the undo snapshot like any user-set cap).
      if(id=="waterblock" && plate.discretization->mode==DiscretizationMode::Uniform) {
        plate.voxelSize=kWaterblockTemplateVoxelSize;
        plate.maxSolidCells=kWaterblockTemplateMaxSolidCells;
      }
      // E17 1D.11 ([F] ruling 61 (a)): the 404a pool template runs Uniform at 0.25 mm with its own
      // solid-cell cap, set the way the Waterblock's is.
      if(id=="thermetery-2hp-404a-14900k" && plate.discretization->mode==DiscretizationMode::Uniform) {
        plate.voxelSize=k404aTemplateVoxelSize;
        plate.maxSolidCells=k404aTemplateMaxSolidCells;
      }
    } else {
      plate.discretization=DiscretizationSpec{1,DiscretizationMode::Uniform,std::nullopt};
      plate.creationMethodNotice="This new template uses Uniform/manual: geometry is unresolved; review its physical assignments.";
    }
  }

  // F10 void-classification invariant, enforced in the LOAD path before any solve (regress#3):
  // the shipped presets classify EXACTLY one enclosed cavity at the current voxel size (dx ≤ 2 mm
  // is the supported range). If not — a coarser voxel, or a regressed generator/seal — refuse
  // LOUDLY with a failed result rather than silently seeding a wrong/empty wetted set the solve
  // would then run on. The bath's own BATH_NO_INTERIOR_VOID is a solve-time backstop; this is the
  // load-time guard. Mirror of the web loadPlateDesignPreset guard (verbatim error string).
  //
  // E12β: a FLOODED-POOL preset is EXEMPT, and not by convenience — the invariant is about a
  // SEALED coolant cavity (a pot's interior, a waterblock's bored channel), and a pool preset has
  // none: its coolant is the pool OUTSIDE the solid, so its wetted set is exterior faces. The
  // sample plate's five bores are enclosed voids that carry no pool at all, so the "exactly one
  // cavity" test would fail on a rig that is perfectly correct. Its geometry is also not
  // parametric (the frozen procedural sample), so there is no generator to regress.
  if ((!plate.discretization || plate.discretization->mode==DiscretizationMode::Uniform) &&
      preset->wettedMode != WettedMode::FloodedPool && plate.mesh &&
      !presetVoidClassificationHolds(*preset, *plate.mesh, plate.voxelSize, plate.maxTotalCells,
                                     plate.maxSolidCells, kInteractiveGridCells)) {
    plate.result = plateRunRefusal(
        "Design preset \"" + preset->name +
        "\" does not classify exactly one enclosed cavity at the current voxel size; the "
        "wetted set would be wrong. Adjust the voxel size (supported <= 2 mm) before solving.");
  }
}

// setPlateMesh (plateMeshState.ts replacePlateMesh): triangles = positions/9, bounds via meshBoundsOf, result
// reset; expectedMeshName resolves when the imported name matches the pending hint. E4/P1:
// non-import geometry (sample plate / legacy caller) also clears the import pipeline —
// rawImport/bodies null, meshImport back to identity defaults (old transforms are meaningless
// for a different mesh). This keeps identity meshImport serializing byte-identically, so
// v5SchemaRoundTrips stays green.
void AppState::setPlateMesh(std::shared_ptr<const TriangleMesh> mesh,
                            std::optional<std::string> name) {
  plateDatumCarry = PlateDatumCarryMemo{};  // E18 2A.7: the plate is replaced as a whole
  plate.mesh = mesh;
  plate.meshName = name;
  plate.meshTriangles = mesh ? static_cast<int>(mesh->positions.size() / 9) : 0;
  if (mesh) {
    plate.meshBounds = meshBoundsOf(*mesh);
  } else {
    plate.meshBounds = std::nullopt;
  }
  plate.result.reset();
  plate.resultPresentationProvenance.reset();
  resetLoopResult();  // E13/P2: a loop readout must never outlive the plate it was solved on
  // importing the mesh the design file expected resolves the mismatch hint.
  if (name.has_value() && plate.expectedMeshName.has_value() &&
      *name == *plate.expectedMeshName) {
    plate.expectedMeshName = std::nullopt;
  }
  // else: keep the existing hint (web: `name === expectedMeshName ? null : expectedMeshName`).
  plate.rawImport.reset();
  plate.bodies.clear();
  plate.geometryComponentNames.clear();
  plate.geometryUnresolvedBindings.clear();
  plate.geometryImportNotice.clear();
  for (auto& body : plate.sourceBodies) if (body.component) {
    plate.geometryUnresolvedBindings.push_back({body.id, "replaced-geometry", "Geometry was replaced. Remap this source body or explicitly use its saved analytic body."});
    body.component.reset();
  }
  plate.meshImport = MeshImportSettings{};
  // E18 / spec 2A (2A.3), clear-on-replace: the generator block describes the mesh it built, so a
  // replaced mesh drops it and its notice. applyColdPlateGenerator re-assigns the block after
  // this call; the preset loader, "Use sample plate" and the CLI sample staging leave it cleared.
  plate.generator.reset();
  plate.generatorNotice.reset();
  ++plateInputRevision;
}

// importPlateMesh (web plateMeshState.ts importPlateMeshState, E4/P1): keep the current meshImport when
// `name` matches expectedMeshName or the current meshName (re-importing a saved design's
// named STL re-applies its transforms); otherwise reset to identity defaults first. Derives
// via deriveImportedMesh, stashes rawImport + the full per-body split, and routes the merged
// mesh through the SAME field rules setPlateMesh applies (mesh/meshName/meshTriangles/
// meshBounds/result/expectedMeshName) — inlined rather than calling setPlateMesh, which would
// immediately wipe the rawImport/bodies/meshImport this action just set.
static void separateSourceComponents(PlateLabState& plate) {
  if (!plate.rawImport || std::none_of(plate.sourceBodies.begin(), plate.sourceBodies.end(),
      [](const auto& b) { return b.component.has_value(); })) return;
  PlateSimInput input;
  input.sourceBodies = plate.sourceBodies;
  cryo::plate::resolveSourceBodyComponents(input, plate.bodies, plate.meshImport.hiddenBodies);
  const bool any = !input.mesh.positions.empty();
  plate.mesh = any ? std::make_shared<const TriangleMesh>(std::move(input.mesh)) : nullptr;
  plate.meshTriangles = any ? static_cast<int>(plate.mesh->positions.size() / 9) : 0;
  plate.meshBounds = any ? std::optional(meshBoundsOf(*plate.mesh)) : std::nullopt;
  plate.sourceBodies = std::move(input.sourceBodies);
}

void AppState::importPlateMesh(std::shared_ptr<const TriangleMesh> mesh, const std::string& name) {
  std::string meshError;
  if (mesh && !validProjectMesh(*mesh, meshError)) throw std::invalid_argument(meshError);
  plateDatumCarry = PlateDatumCarryMemo{};  // E18 2A.7: a new import replaces the plate
  const bool hadGeometry = plate.rawImport != nullptr;
  const bool legacyNamed = !hadGeometry && plate.expectedMeshName == std::optional(name);
  const auto previous = hadGeometry ? cryo::plate::splitComponents(*plate.rawImport) : std::vector<TriangleMesh>{};
  const auto next = mesh ? cryo::plate::splitComponents(*mesh) : std::vector<TriangleMesh>{};
  const auto matches = matchGeometryComponents(previous, next);
  const auto oldHidden = plate.meshImport.hiddenBodies;
  const auto oldNames = plate.geometryComponentNames;
  if (!hadGeometry && !legacyNamed) plate.meshImport = MeshImportSettings{};
  plate.meshImport.hiddenBodies.clear();
  plate.geometryComponentNames.assign(next.size(), "");
  auto matchedIndex = [&](int index) {
    return index >= 0 && static_cast<std::size_t>(index) < matches.size() ? matches[static_cast<std::size_t>(index)] : -1;
  };
  auto oldFingerprint = [&](int index) {
    return index >= 0 && static_cast<std::size_t>(index) < previous.size() ?
        geometryFingerprint(previous[static_cast<std::size_t>(index)]) : std::string("legacy-unverified");
  };
  for (std::size_t i = 0; i < matches.size(); ++i)
    if (matches[i] >= 0 && i < oldNames.size())
      plate.geometryComponentNames[static_cast<std::size_t>(matches[i])] = oldNames[i];
  for (std::size_t i = 0; i < next.size(); ++i)
    if (plate.geometryComponentNames[i].empty()) plate.geometryComponentNames[i] = "Body " + std::to_string(i + 1);
  for (int index : oldHidden) {
    const int target = matchedIndex(index);
    if (target >= 0) plate.meshImport.hiddenBodies.push_back(target);
    else plate.geometryUnresolvedBindings.push_back({"", oldFingerprint(index), "A previously hidden component changed or is missing. Review revised visibility."});
  }
  for (SourceBodySpec& body : plate.sourceBodies) if (body.component.has_value()) {
    const int target = matchedIndex(*body.component);
    if (target >= 0) body.component = target;
    else {
      plate.geometryUnresolvedBindings.push_back({body.id, oldFingerprint(*body.component),
          "Source body geometry changed or is missing. Choose its component or explicitly use an analytic body."});
      body.component.reset();
    }
  }
  const bool allMatched = hadGeometry && previous.size() == next.size() &&
      std::all_of(matches.begin(), matches.end(), [](int index) { return index >= 0; });
  plate.geometryImportNotice = allMatched ? "Exact geometry matched. Component assignments and visibility retained." :
      hadGeometry ? "Geometry revision imported. Exact component matches retained; review changes below." :
      legacyNamed ? "Legacy design restored. Component assignments require review because the original geometry was not embedded." :
      "Geometry is embedded when this project is saved.";

  plate.rawImport = mesh;
  const DerivedImport derived = mesh ? deriveImportedMesh(*mesh, plate.meshImport) : DerivedImport{};
  plate.bodies = derived.bodies;

  const bool hasMerged = !derived.merged.positions.empty();
  plate.mesh = hasMerged ? std::make_shared<const TriangleMesh>(derived.merged) : nullptr;
  plate.meshName = name;
  plate.meshTriangles = hasMerged ? static_cast<int>(derived.merged.positions.size() / 9) : 0;
  plate.meshBounds = hasMerged ? std::optional(meshBoundsOf(derived.merged)) : std::nullopt;
  separateSourceComponents(plate);
  plate.result.reset();
  plate.resultPresentationProvenance.reset();
  resetLoopResult();  // E13/P2: a loop readout must never outlive the plate it was solved on
  plate.expectedMeshName = std::nullopt;
  plate.generator.reset();  // E18 2A.3, clear-on-replace: an imported mesh is not generated
  plate.generatorNotice.reset();
  ++plateInputRevision;
}

// --------------------------------------------------------------------------------------------
// E18 / spec 2A (step 2A.3): create, apply and carry. Both mutators are user mutators (one
// markUserEdit each, so one committed edit is one undo step, which restores the old block and the
// old mesh pointer through copyPlateAuthoring). Everything they derive (the port bands, the
// carry, the creation method, the invariant's refusal) is a derived write and marks nothing.
// --------------------------------------------------------------------------------------------
namespace {

constexpr const char* kColdPlateMeshName = "Cold plate";

// generatorNotice for one carry: loads that now overhang the plate and side-face loads that were
// not moved (spec 2A "Geometry and stable identities"). nullopt when neither list has a name.
std::optional<std::string> footprintCarryNotice(const FootprintCarryReport& report) {
  auto list = [](const std::vector<std::string>& names) {
    std::string text;
    for (std::size_t i = 0; i < names.size(); ++i) {
      if (i > 0) text += ", ";
      text += "\"" + names[i] + "\"";
    }
    return text;
  };
  std::string notice;
  if (!report.overhanging.empty())
    notice = "Loads keep their offset from the plate centre; " + list(report.overhanging) +
             (report.overhanging.size() == 1 ? " now overhangs" : " now overhang") +
             " the plate.";
  if (!report.unmoved.empty()) {
    if (!notice.empty()) notice += " ";
    notice += "Side-face loads were not moved: " + list(report.unmoved) + ".";
  }
  if (notice.empty()) return std::nullopt;
  return notice;
}

}  // namespace

// E18 2A.7 (F1-apply-carry-from-params): the footprint a generator carry measures from, shared by
// applyColdPlateGenerator and regenerateColdPlate, so both measure the plate the user sees: loads
// keep their offset from the centre of the plate they were placed on (D-E18-1). `spec` is the new
// spec and `generatedMesh` the mesh it builds.
//   * The plate in place is the one its readable block builds (positions byte-equal): its
//     footprint is exactly the block's lengthX x widthY, so the carry takes those doubles and an
//     edit of a matching plate moves loads by exactly half the change (no float noise).
//   * Otherwise (an embedded plate that differs from its block, the sample a design names, an
//     import, no readable block): read from the meshes. Both footprints come from float meshes
//     (the replaced one and the generated one), so the shift is their difference: a plate whose
//     extent equals the new one moves nothing, and the carry takes it as an old footprint against
//     the spec's.
//   * No mesh in place, or nothing generated: nothing to carry from (nullopt).
static std::optional<std::array<double, 2>> generatorCarryFootprint(
    const PlateLabState& plate, const cryo::plate::ColdPlateSpec& spec,
    const TriangleMesh& generatedMesh) {
  if (!plate.mesh || !plate.meshBounds || generatedMesh.positions.empty()) return std::nullopt;
  if (plate.generator && plate.generator->spec && !plate.rawImport) {
    const cryo::plate::ColdPlateSpec& old = *plate.generator->spec;
    const cryo::plate::GeneratedColdPlate built = cryo::plate::generateColdPlate(old);
    if (built.ok() && built.mesh.positions == plate.mesh->positions)
      return std::array<double, 2>{old.lengthX, old.widthY};
  }
  const auto& b = *plate.meshBounds;
  const auto g = meshBoundsOf(generatedMesh);
  return std::array<double, 2>{spec.lengthX + ((b[1][0] - b[0][0]) - (g[1][0] - g[0][0])),
                               spec.widthY + ((b[1][1] - b[0][1]) - (g[1][1] - g[0][1]))};
}

// E18 2A.7 (F1-apply-keeps-sentinel-name): the name a generated plate takes on apply and on
// Regenerate. A name the user's generated plate already carries is kept; an import's file name,
// the sample's sentinel (which would make a save without embedded geometry reopen as the sample,
// ruling 35 (d)) and the name of a plate that was not generated are not, and "Cold plate" is used.
static std::string generatedPlateName(const PlateLabState& plate) {
  const bool keep = plate.generator && plate.meshName && !plate.rawImport &&
                    *plate.meshName != cryo::plate::kSampleMeshName;
  return keep ? *plate.meshName : std::string(kColdPlateMeshName);
}

// The part of create and apply after validation: replace the mesh (setPlateMesh clears the block
// and bumps the input revision once), then assign the block and the derived ports with no second
// bump, and carry when an old footprint is given. A private helper so neither public mutator
// calls the other (each marks once, with its own label).
static void installGeneratedColdPlate(AppState& st, const cryo::plate::ColdPlateSpec& spec,
                                      cryo::plate::GeneratedColdPlate generated, std::string name,
                                      std::optional<std::array<double, 2>> oldFootprint) {
  st.setPlateMesh(std::make_shared<const TriangleMesh>(std::move(generated.mesh)), std::move(name));
  st.plate.generator = ColdPlateGeneratorBlock{spec, {}};
  st.plate.channels.inlet = PortRegion{generated.inlet};
  st.plate.channels.outlet = PortRegion{generated.outlet};
  if (oldFootprint.has_value()) {
    const FootprintCarryReport report =
        carryFootprintByCentre(st, *oldFootprint, {spec.lengthX, spec.widthY});
    st.plate.generatorNotice = footprintCarryNotice(report);
  }
}

// The generalised void invariant (the F10 load-path guard) on a generated plate: under Uniform
// with InternalChannels it must classify channelCount enclosed cavities (Parallel) or one
// (Serpentine) at the current voxel size, else the failed-result refusal is set. Only a channel
// solve reads the sealed cavity (the E12β pool exemption's reasoning), so under another wetted
// mode the generator still rebuilds the mesh and ports and nothing is refused.
//
// E18 2A.4 (E18 [F] ruling 35, third carried item): the check is a function of the current state
// (generatedVoidRefusal), not a record kept in plate.result. apply and create still publish its
// refusal at once, as the spec says, and coldPlateGeneratorStatus() re-derives it for the card
// and for Run, so undo, redo and a later change of the cell size or method are checked again.
static std::optional<std::string> generatedVoidRefusal(
    const PlateLabState& plate, const cryo::plate::ColdPlateSpec& spec,
    std::optional<std::uint64_t> budget, bool atRun, std::int64_t interactiveCells,
    std::optional<std::int64_t>* deferredCells = nullptr) {
  const bool uniform =
      !plate.discretization || plate.discretization->mode == DiscretizationMode::Uniform;
  if (!uniform || plate.wettedMode != WettedMode::InternalChannels || !plate.mesh ||
      !plate.channels.inlet || !plate.channels.outlet)
    return std::nullopt;
  const int expected =
      spec.pattern == cryo::plate::ColdPlatePattern::Parallel ? spec.channelCount : 1;
  if (voidClassificationHolds(*plate.mesh, plate.voxelSize, plate.maxTotalCells,
                              plate.maxSolidCells, *plate.channels.inlet, *plate.channels.outlet,
                              expected, false, budget, atRun, interactiveCells, deferredCells))
    return std::nullopt;
  const std::string cavities = expected == 1 ? std::string("one enclosed channel")
                                             : std::to_string(expected) + " enclosed channels";
  return "The cold plate does not classify exactly " + cavities +
         " at the current voxel size; the wetted set would be wrong. Reduce the voxel size "
         "before solving.";
}

static void checkGeneratedVoids(AppState& st, const cryo::plate::ColdPlateSpec& spec) {
  if (std::optional<std::string> refusal =
          generatedVoidRefusal(st.plate, spec, st.hostMemoryBudget, false,
                               st.kInteractiveGridCells))
    st.plate.result = plateRunRefusal(std::move(*refusal));
}

AppState::ColdPlateGeneratorStatus AppState::coldPlateGeneratorStatus(bool atRun) const {
  ColdPlateGeneratorStatus out;
  if (!plate.generator || !plate.generator->spec) return out;
  out.readable = true;
  if (!plate.mesh || plate.rawImport) return out;
  const cryo::plate::GeneratedColdPlate generated =
      cryo::plate::generateColdPlate(*plate.generator->spec);
  if (!generated.ok() || generated.mesh.positions != plate.mesh->positions) return out;
  out.matchesParameters = true;
  // Only the plate the parameters build is held to their channel count: an embedded mesh that
  // differs (or the sample a design names) is solved as it stands, like any other mesh.
  std::optional<std::int64_t> deferredCells;
  out.voidRefusal = generatedVoidRefusal(plate, *plate.generator->spec, hostMemoryBudget, atRun,
                                         kInteractiveGridCells, &deferredCells);
  if (deferredCells)
    out.voidCheckDeferred = "Cavity check runs when the run starts: about " +
                            std::to_string(*deferredCells) + " grid cells at this voxel size.";
  return out;
}

void AppState::createColdPlate(cryo::plate::ColdPlatePattern pattern) {
  markUserEdit("New cold plate");
  const cryo::plate::ColdPlateSpec spec = cryo::plate::defaultColdPlateSpec(pattern);
  cryo::plate::GeneratedColdPlate generated = cryo::plate::generateColdPlate(spec);
  if (!generated.ok()) return;  // the default specs always generate (plate::cold_plate_generator)
  // Seed the plate once (the waterblock preset's channel keys): single-phase water, Manual.
  plate.wettedMode = WettedMode::InternalChannels;
  plate.channels.enabled = true;
  plate.channels.source = ChannelsSource::Manual;
  plate.channels.phase = ChannelPhase::SinglePhase;
  plate.channels.fluid.reset();  // the fixed-Water derive, as the presets seed it (D-E15-11)
  plate.channels.inletTemperature = 300;
  plate.channels.mdotManual = 0.02;
  plate.channels.inletPressureManual = 2e5;
  if (plate.load.sources.empty()) {
    HeatSourceRect die;
    die.x = (spec.lengthX - 0.02) / 2;
    die.y = (spec.widthY - 0.02) / 2;
    die.w = 0.02;
    die.d = 0.02;
    die.power = 200;
    die.label = "die";
    plate.load.sources.push_back(die);
  }
  installGeneratedColdPlate(*this, spec, std::move(generated), kColdPlateMeshName, std::nullopt);
  const std::string id = pattern == cryo::plate::ColdPlatePattern::Parallel
                             ? "cold-plate-parallel"
                             : "cold-plate-serpentine";
  if (const std::optional<PlateSimInput> input = plateInput()) {
    const NativePlateCreationMethod method = nativePlateTemplateCreationMethod(*input, id);
    plate.discretization = method.discretization;
    plate.creationMethodNotice = method.notice;
  } else {
    plate.discretization = DiscretizationSpec{1, DiscretizationMode::Uniform, std::nullopt};
    plate.creationMethodNotice = "This new template uses Uniform/manual: geometry is unresolved; "
                                 "review its physical assignments.";
  }
  // 0.5 mm (kMinGeneratedWall, the thinnest wall the generator builds): both patterns are created
  // Uniform (a serpentine, D-E18-5; the parallel plate, E17 1D.9), as is a plate a capability
  // issue forces Uniform. E17 1D.9 (third part; ruling 55): the creation authors the whole
  // discretization, so the voxel size is set whatever the mode and both cell caps are cleared; the
  // new plate does not depend on what was open before it.
  plate.voxelSize = cryo::plate::kMinGeneratedWall;
  plate.maxSolidCells.reset();
  plate.maxTotalCells.reset();
  checkGeneratedVoids(*this, spec);
}

std::optional<cryo::plate::ColdPlateSpecError> AppState::applyColdPlateGenerator(
    const cryo::plate::ColdPlateSpec& spec) {
  cryo::plate::GeneratedColdPlate generated = cryo::plate::generateColdPlate(spec);
  if (!generated.ok()) return generated.error;  // an invalid spec never replaces the plate
  markUserEdit("Edit cold plate");
  // E18 2A.7 (F1-apply-carry-from-params, F1-apply-keeps-sentinel-name): the carry and the name
  // follow Regenerate's rules, through the same two helpers.
  const std::optional<std::array<double, 2>> oldFootprint =
      generatorCarryFootprint(plate, spec, generated.mesh);
  std::string name = generatedPlateName(plate);
  installGeneratedColdPlate(*this, spec, std::move(generated), std::move(name), oldFootprint);
  checkGeneratedVoids(*this, spec);
  return std::nullopt;
}

// Run's side of the invariant (E18 2A.4): a generated plate that fails it is not solved. The
// refusal is published as the failed result, exactly as apply publishes it, and the caller takes
// no claim on the engine. Absent generator: nothing is generated or voxelized.
static bool refuseGeneratedVoidsAtRun(AppState& st) {
  if (!st.plate.generator) return false;
  std::optional<std::string> refusal = st.coldPlateGeneratorStatus(true).voidRefusal;
  if (!refusal) return false;
  st.plate.result = plateRunRefusal(std::move(*refusal));
  st.plate.resultPresentationProvenance.reset();
  return true;
}

// E19 no-cap: Run's stage A of the host memory admission (the lower bound of the grid the solve
// would build, against AppState::hostMemoryBudget), before the cavity check voxelizes on this
// thread. Uniform only. A refusal is published as the failed result, with the solve's own error
// and HOST_MEMORY_EXCEEDED warning, and the caller takes no claim on the engine.
static bool refuseHostMemoryAtRun(AppState& st, const PlateSimInput& input) {
  if (input.discretization && input.discretization->mode != DiscretizationMode::Uniform)
    return false;
  std::optional<PlateSimResult> refusal = cryo::plate::hostMemoryStageARefusal(input);
  if (!refusal) return false;
  st.plate.result = plateRunRefusal(refusal->error.value_or(std::string()),
                                    std::move(refusal->warnings));
  st.plate.resultPresentationProvenance.reset();
  return true;
}

void AppState::detachColdPlateGenerator() {
  if (!plate.generator) return;
  markUserEdit("Detach cold plate");
  // The mesh, its name, the loads and the ports stay as they are: the ports were the derived
  // bands and are now ordinary authored ports. Nothing the solve reads changes, but the block is
  // authored plate state, and under the store contract every authored plate write advances the
  // revision (the history's cheap unchanged-check reads it), so it moves once.
  plate.generator.reset();
  plate.generatorNotice.reset();
  ++plateInputRevision;
}

std::optional<cryo::plate::ColdPlateSpecError> AppState::regenerateColdPlate() {
  if (!plate.generator || !plate.generator->spec) return std::nullopt;
  const cryo::plate::ColdPlateSpec spec = *plate.generator->spec;
  cryo::plate::GeneratedColdPlate generated = cryo::plate::generateColdPlate(spec);
  if (!generated.ok()) return generated.error;  // never replaces the plate
  markUserEdit("Regenerate cold plate");
  // The plate being replaced is not the one the parameters build, so the carry measures from the
  // mesh actually there (generatorCarryFootprint, shared with apply).
  const std::optional<std::array<double, 2>> oldFootprint =
      generatorCarryFootprint(plate, spec, generated.mesh);
  std::string name = generatedPlateName(plate);
  installGeneratedColdPlate(*this, spec, std::move(generated), std::move(name), oldFootprint);
  checkGeneratedVoids(*this, spec);
  return std::nullopt;
}

void AppState::stageSamplePlate() {
  if (plate.generator && plate.mesh && !plate.rawImport &&
      plate.meshName == std::optional<std::string>(cryo::plate::kSampleMeshName) &&
      plate.mesh->positions == cryo::plate::generateSamplePlate().positions)
    return;  // loadDesign staged the sample the design names; keep the block (ruling 35)
  setPlateMesh(std::make_shared<const TriangleMesh>(cryo::plate::generateSamplePlate()),
               std::string(cryo::plate::kSampleMeshName));
}

void AppState::resolveGeometryBinding(const std::string& bodyId) {
  if (std::erase_if(plate.geometryUnresolvedBindings, [&](const auto& binding) { return binding.bodyId == bodyId; }) > 0)
    ++plateInputRevision;
}

bool AppState::hasUnresolvedGeometryBindings() const {
  return std::any_of(plate.geometryUnresolvedBindings.begin(), plate.geometryUnresolvedBindings.end(), [&](const auto& binding) {
    return binding.bodyId.empty() || std::any_of(plate.sourceBodies.begin(), plate.sourceBodies.end(),
        [&](const auto& body) { return body.id == binding.bodyId; });
  });
}

void AppState::carryGeometryBindingReview(const std::string& oldId, const std::string& newId) {
  if (oldId.empty() || oldId == newId) return;
  const auto previous = plate.geometryUnresolvedBindings;
  bool copied = false;
  for (auto binding : previous) if (binding.bodyId == oldId) {
    binding.bodyId = newId;
    plate.geometryUnresolvedBindings.push_back(std::move(binding));
    copied = true;
  }
  if (!copied) return;
  if (std::none_of(plate.sourceBodies.begin(), plate.sourceBodies.end(), [&](const auto& body) { return body.id == oldId; }))
    std::erase_if(plate.geometryUnresolvedBindings, [&](const auto& binding) { return binding.bodyId == oldId; });
  ++plateInputRevision;
}

// setMeshImport (web plateMeshState.ts updatePlateMeshImport, E4/P1): `next` is the caller's ALREADY-merged
// patch (the native signature takes the full settings rather than a Partial<> — the caller
// copies plate.meshImport and edits the changed field); sanitizeMeshImport's hiddenBodies
// filter rule (integers in [0, 10000)) is re-applied here since hostile/odd values can still
// reach this entry point via the UI or a caller. loadFace/center are already type-safe C++
// domains (enum / bool) so nothing to sanitize there. Re-derives from rawImport when present
// (bodies + merged mesh + bounds + triangles, and result resets — the merged solve mesh
// changed, so a prior sim no longer matches it); without rawImport only the settings are
// stored (they apply at the next import) — the current mesh is left untouched.
// Re-derive the live import pipeline from rawImport with the CURRENT meshImport, refreshing
// bodies/mesh/triangles/bounds and resetting the (now mismatched) result. No-op without a
// live import. Shared by setMeshImport and loadDesign — both adopt new settings over an
// existing derivation (web parity: both re-derive so the Geometry card never contradicts
// the solve mesh).
static void rederivePlateImport(PlateLabState& plate) {
  if (!plate.rawImport) return;
  const DerivedImport derived = deriveImportedMesh(*plate.rawImport, plate.meshImport);
  plate.bodies = derived.bodies;

  const bool hasMerged = !derived.merged.positions.empty();
  plate.mesh = hasMerged ? std::make_shared<const TriangleMesh>(derived.merged) : nullptr;
  plate.meshTriangles = hasMerged ? static_cast<int>(derived.merged.positions.size() / 9) : 0;
  plate.meshBounds = hasMerged ? std::optional(meshBoundsOf(derived.merged)) : std::nullopt;
  separateSourceComponents(plate);
  plate.result.reset();
  plate.resultPresentationProvenance.reset();
  // E13/P2: a loop readout must never outlive the plate it was solved on (free function — the
  // AppState::resetLoopResult body, spelled out).
  plate.loopResult.reset();
  plate.loopStationProvenance.clear();
  plate.loopStationSelected = 0;
}

// --------------------------------------------------------------------------------------------
// Document edit history (E17 1B.1, spec 1B). Bookkeeping lives in edit_history.cpp; capture,
// compare and restore live here because they read the plate registry and private state.
// --------------------------------------------------------------------------------------------
namespace {
// The open transaction would push a step if committed now (cheap checks only: it may say yes
// for a revision bump whose values turn out equal, as canUndoPlateEdit always did).
bool pendingMayPush(const DocumentHistory& h, const AppState& st) {
  if (!h.pending) return false;
  const DocumentSnapshot& was = h.before.snapshot;
  if (!plateUnchangedCheap(*was.plate, st, h.pendingPlateRevision)) return true;
  return h.markLabel.has_value() &&
         (!graphUnchangedCheap(*was.graph, st, h.pendingCycleRevision) ||
          !sameAmbientValue(*was.ambient, st.ambient.T, st.ambient.relHumidity) ||
          !workshopUnchanged(*was.workshop, st));
}
}  // namespace

void AppState::beginDocumentEdit() {
  DocumentHistory& h = *history_;
  if (h.pending) return;
  refreshCurrent(h, *this, doc_->document(), docGeneration_);
  h.pending = true;
  h.before = *h.current;  // shared slices: no copy of document data
  h.pendingCycleRevision = h.currentCycleRevision;
  h.pendingPlateRevision = h.currentPlateRevision;
  h.markLabel.reset();
}

bool AppState::commitDocumentEdit() {
  DocumentHistory& h = *history_;
  if (!h.pending) return false;
  h.pending = false;
  HistoryEntry before = std::move(h.before);
  h.before = HistoryEntry{};
  const std::optional<std::string> label = std::move(h.markLabel);
  h.markLabel.reset();

  const DocumentSnapshot& was = before.snapshot;
  const bool graphCheap = graphUnchangedCheap(*was.graph, *this, h.pendingCycleRevision);
  const bool ambientChanged = !sameAmbientValue(*was.ambient, ambient.T, ambient.relHumidity);
  const bool plateCheap = plateUnchangedCheap(*was.plate, *this, h.pendingPlateRevision);
  const bool workshopChanged = !workshopUnchanged(*was.workshop, *this);
  if (graphCheap && !ambientChanged && !workshopChanged && plateCheap) {
    ++h.stats.unchangedCommits;
    return false;
  }

  DocumentSnapshot after = was;  // an unchanged slice keeps its pointer
  bool graphChanged = false;
  if (!graphCheap) {
    std::string key = buildGraphKey(h, nodes, edges);
    if (key != was.graph->key) {
      graphChanged = true;
      after.graph = captureGraph(h, nodes, edges, std::move(key));
    }
  }
  if (ambientChanged) after.ambient = captureAmbientSlice(h, ambient);
  if (workshopChanged) after.workshop = captureWorkshop(h, *this);
  bool plateChanged = false;
  if (!plateCheap) {
    ++h.stats.jsonComparisons;
    if (!samePlateAuthoring(was.plate->authoring, plate)) {
      plateChanged = true;
      after.plate = capturePlateSlice(h, plate);
    }
  }
  h.currentCycleRevision = cycleInputRevision;
  h.currentPlateRevision = plateInputRevision;

  // The doc companion never decides a step: it follows the backing document (a save inside
  // the transaction moved it), and `before` keeps the companion the transaction began with.
  refreshDocSlice(h, after.doc, doc_->document(), docGeneration_);

  // A step needs a mark and a value change (graph, ambient or workshop), or an authored plate
  // change (the Plate Lab rule, whose panels do not mark). Anything else is a derived or
  // unmarked write (syncToGraph, routeSync's setRoute, a writeback tick): absorb it into the
  // present state, keeping its label, view and serial.
  if (!(plateChanged || (label && (graphChanged || ambientChanged || workshopChanged)))) {
    h.current->snapshot = std::move(after);
    return false;
  }
  HistoryEntry next;
  next.snapshot = std::move(after);
  next.label = label ? *label : std::string(kPlateEditLabel);
  next.view = label ? h.markView : view;
  h.push(std::move(before), std::move(next));
  return true;
}

void AppState::markUserEdit(const std::string& label) {
  DocumentHistory& h = *history_;
  if (!h.pending || h.markLabel) return;  // outside a transaction: no-op; first label wins
  h.markLabel = label;
  h.markView = view;
}

bool AppState::hasPendingUserEdit() const {
  return history_->pending && history_->markLabel.has_value();
}

bool AppState::canUndo() const {
  return !history_->undo.empty() || pendingMayPush(*history_, *this);
}
bool AppState::canRedo() const { return !history_->redo.empty(); }

std::string AppState::undoLabel() const {
  const DocumentHistory& h = *history_;
  if (pendingMayPush(h, *this)) return h.markLabel ? *h.markLabel : std::string(kPlateEditLabel);
  if (!h.undo.empty() && h.current) return h.current->label;
  return {};
}
std::string AppState::redoLabel() const {
  return history_->redo.empty() ? std::string{} : history_->redo.back().label;
}

uint64_t AppState::documentEditSerial() const { return history_->serial; }

EditHistoryStats AppState::editHistoryStats() const {
  EditHistoryStats stats = history_->stats;
  stats.undoDepth = history_->undo.size();
  stats.redoDepth = history_->redo.size();
  stats.geometryBytes = history_->geometryBytes();
  stats.otherBytes = history_->otherBytes();
  return stats;
}

RestoreReport AppState::undoEdit() { return restoreFromHistory(false); }
RestoreReport AppState::redoEdit() { return restoreFromHistory(true); }

RestoreReport AppState::restoreFromHistory(bool redo) {
  RestoreReport report;
  commitDocumentEdit();  // closes the transaction: nothing below can mark
  DocumentHistory& h = *history_;
  std::vector<HistoryEntry>& source = redo ? h.redo : h.undo;
  std::vector<HistoryEntry>& sink = redo ? h.undo : h.redo;
  if (source.empty()) return report;
  // Derived writes since the last commit join the state we leave, and so does a save since
  // then: the companion we leave holds the bytes that save wrote.
  refreshCurrent(h, *this, doc_->document(), docGeneration_);

  HistoryEntry leaving = std::move(*h.current);
  leaving.serial = h.serial;
  HistoryEntry target = std::move(source.back());
  source.pop_back();
  // Undo acts on the edit that produced the present state; redo on the one that produced the
  // target.
  const HistoryEntry& step = redo ? target : leaving;
  report.label = step.label;
  report.view = step.view;

  const DocumentSnapshot& from = leaving.snapshot;
  const DocumentSnapshot& to = target.snapshot;
  const bool graphChanged = from.graph != to.graph && from.graph->key != to.graph->key;
  const bool ambientChanged = from.ambient != to.ambient &&
      !sameAmbientValue(*from.ambient, to.ambient->T, to.ambient->relHumidity);
  // The workshop slice, by value (no revision covers it): the target's records against the
  // live ones, since the present state may have absorbed derived writes after `from` was taken.
  const bool workshopChanged = from.workshop != to.workshop && !workshopUnchanged(*to.workshop, *this);
  bool plateChanged = false;
  if (from.plate != to.plate) {
    ++h.stats.jsonComparisons;
    plateChanged = !samePlateAuthoring(from.plate->authoring, to.plate->authoring);
  }
  // The physics identity before anything is written (1B.4): graphKey without positions, plus
  // ambient. Compared once with the same key after the settle, below.
  ++h.stats.keyBuilds;
  const PhysicsKey physicsBefore = physicsKey(nodes, edges, ambient.T, ambient.relHumidity);

  // Restore order (spec 1B, "Restore, staleness and solves"): plate first, then graph, ambient,
  // workshop and the doc companion, then the settle, then staleness once.
  //
  // Plate first, with today's Plate Lab sequence: authored fields, re-derived import, no revived
  // result, and applyLoadSources. Its cold plate mirror writes the live graph (Q, a stale flag,
  // revision bumps), so it runs before the graph restore, whose slice then wins: the restored
  // graph is the target's exactly, whatever Q the mirror derived from the restored loads.
  if (plateChanged) {
    copyPlateAuthoring(plate, to.plate->authoring);
    if (!plate.rawImport) plate.bodies.clear();
    rederivePlateImport(plate);
    plate.result.reset(); plate.resultPresentationProvenance.reset(); resetLoopResult();
    applyLoadSources(*this, plate.load.sources);
  }
  // The graph: when its slice differs, and after any plate restore (the mirror may have written
  // the live cold plate even when the two graph slices are equal).
  if (graphChanged || plateChanged) {
    nodes = to.graph->nodes;
    edges = to.graph->edges;
    advanceNodeCounter();  // only ever raises: ids stay monotonic across undo and redo
    if (selectedNodeId && std::none_of(nodes.begin(), nodes.end(), [&](const PartNode& n) {
          return n.id == *selectedNodeId;
        })) {
      selectedNodeId = std::nullopt;  // deleteNode's rule for a selection that no longer exists
    }
  }
  if (ambientChanged) {
    ambient.T = to.ambient->T;
    ambient.relHumidity = to.ambient->relHumidity;
  }
  if (workshopChanged) {
    workshop.transforms = to.workshop->transforms;
    workshop.routes = to.workshop->routes;
    // syncToGraph's selection rule: a selection that names nothing any more is cleared, or a
    // stale waypoint index would freeze a route and make a bogus "Delete waypoint" step.
    if (workshop.selected) {
      const WorkshopSelection& sel = *workshop.selected;
      bool names = false;
      if (sel.kind == WorkshopSelection::Kind::Part) {
        names = workshop.transforms.contains(sel.id);
      } else if (const TubeRoute* r = workshop.routes.find(sel.id)) {
        names = sel.kind == WorkshopSelection::Kind::Tube ||
                (sel.waypointIndex && *sel.waypointIndex >= 0 &&
                 static_cast<std::size_t>(*sel.waypointIndex) < r->waypoints.size());
      }
      if (!names) workshop.selected = std::nullopt;
    }
  }
  // Doc companion (1B.2): put the target's backing subtrees back, so the next serializeDesign
  // patches the document the target state was saved from. A node this undo re-adds keeps its
  // old index and its unknown keys; the restored workshop subtree passes patchWorkshop's
  // sanitize-compare guard untouched when the workshop state matches it.
  if (to.doc && from.doc != to.doc) {
    writeBackDocSlice(*to.doc, doc_->mutableDocument());
    ++docGeneration_;
  }
  // Settle (1B.3): every restored state's edge lines match its routes. The transaction is
  // closed, so nothing it writes can join a step; its writes land in the present state through
  // the refresh below. A line it rewrites advances both input revisions (setEdgeLine).
  settleWorkshopRoutes(*this);
  // Staleness, once (1B.4). physicsChanged compares the physics key before the restore with the
  // key after the settle, so a line the settle derived or a Q the plate mirror wrote counts, and
  // a restore that moved only positions (Builder layout, Workshop transforms and waypoints whose
  // lines are unchanged) does not. On a physics or plate change the revisions advance
  // explicitly, so a solve captured before the restore cannot publish, and the cycle result is
  // kept but marked stale (setAmbient's rule: stale only when a result exists). A layout-only
  // restore bumps nothing: a running solve still publishes. Results are never revived: the plate
  // restore above reset the plate result, and a kept cycle result is never made current here.
  ++h.stats.keyBuilds;
  const bool physicsChanged =
      !(physicsKey(nodes, edges, ambient.T, ambient.relHumidity) == physicsBefore);
  if (plateChanged || physicsChanged) {
    markPlateInputChanged();
    invalidateGraphInputs();
    cycleStale = (cycleResult != nullptr);
  }
  report.plateChanged = plateChanged;
  report.physicsChanged = physicsChanged;

  sink.push_back(std::move(leaving));
  h.serial = target.serial;
  h.current = std::move(target);
  h.currentCycleRevision = cycleInputRevision;
  h.currentPlateRevision = plateInputRevision;
  h.currentDocGeneration = docGeneration_;  // doc_ now holds the target's companion
  // The present state follows what the settle wrote (a line it rewrote; it never re-routes).
  // The plate mirror's writes need no refresh: the graph restore ran after them. By value, not
  // by revision: the settle advanced cycleInputRevision and the code above just adopted it, so a
  // revision check would call the slices current. Serial, label and view stay the target's.
  if (!workshop.routes.empty()) {
    std::string key = buildGraphKey(h, nodes, edges);
    if (key != h.current->snapshot.graph->key)
      h.current->snapshot.graph = captureGraph(h, nodes, edges, std::move(key));
  }
  if (!workshopUnchanged(*h.current->snapshot.workshop, *this))
    h.current->snapshot.workshop = captureWorkshop(h, *this);
  if (redo) h.trim();
  return report;
}

// Plate Lab's history API: wrappers over the document history.
void AppState::beginPlateEdit() { beginDocumentEdit(); }
bool AppState::commitPlateEdit() { return commitDocumentEdit(); }
bool AppState::canUndoPlateEdit() const { return canUndo(); }
bool AppState::canRedoPlateEdit() const { return canRedo(); }
PlateEditHistoryStats AppState::plateEditHistoryStats() const {
  const EditHistoryStats& s = history_->stats;
  return PlateEditHistoryStats{s.captures, s.jsonComparisons, s.unchangedCommits};
}

bool AppState::undoPlateEdit() {
  commitDocumentEdit();
  if (history_->undo.empty()) return false;
  (void)undoEdit();
  return true;
}

bool AppState::redoPlateEdit() {
  commitDocumentEdit();
  if (history_->redo.empty()) return false;
  (void)redoEdit();
  return true;
}

// Plate-only, as before (only a test calls it): put back the plate fields the transaction began
// with and close it without a step. Other slices keep their values; the next begin refreshes
// the present state over them.
void AppState::cancelPlateEdit() {
  DocumentHistory& h = *history_;
  if (!h.pending) return;
  h.pending = false;
  const std::shared_ptr<const PlateSlice> before = h.before.snapshot.plate;
  h.before = HistoryEntry{};
  h.markLabel.reset();
  copyPlateAuthoring(plate, before->authoring);
  if (!plate.rawImport) plate.bodies.clear();
  rederivePlateImport(plate);
  plate.result.reset(); plate.resultPresentationProvenance.reset(); resetLoopResult();
  applyLoadSources(*this, plate.load.sources);  // restores linked coldplate total power too
  // E18 2E.8 (review note N1): the plate inputs changed back, so the revision advances, which
  // RunFingerprintCache relies on. applyLoadSources above advances it too; this one does not
  // depend on that.
  markPlateInputChanged();
  h.current->snapshot.plate = before;
  h.currentPlateRevision = plateInputRevision;
}

// The full re-derive. With unchanged import settings it reproduces plate.bodies exactly (they are
// a pure function of rawImport + meshImport), so a pure tag change keeps every component index
// and world transform; when tagSourceBodyComponent has shown or hidden a component it re-centres
// exactly as the Geometry card's own toggle (setMeshImport) does, so the session never differs
// from a reopen of the saved design.
void AppState::refreshSourceBodyGeometry() { rederivePlateImport(plate); }

std::string AppState::emptyPlateImportReason() const {
  if (hasUnresolvedGeometryBindings()) return "Geometry revision needs review. Resolve source-body mappings and revised visibility in Geometry before solving.";
  if (!plate.rawImport || plate.mesh) return std::string();
  return "Every visible imported component is hidden or tagged as a source body, so no plate "
         "geometry remains. Leave the plate component visible and untagged.";
}

void AppState::setMeshImport(const MeshImportSettings& next) {
  MeshImportSettings sanitized;
  sanitized.loadFace = next.loadFace;
  sanitized.center = next.center;
  for (int i : next.hiddenBodies) {
    if (i >= 0 && i < 10000) sanitized.hiddenBodies.push_back(i);
  }
  // E14 (D-E14-7): hiding or showing a component moves the plate's bottom bbox plane (the
  // side-face z datum) exactly as tagging one does, so the Geometry card carries the side-face
  // loads too — each keeps its world position. Measured before the store changes.
  // E18 2B (carry trigger table, loadmap.hpp): the same hide/show moves the plate's bbox minimum,
  // which the plate-local ports are measured from, so the ports are carried beside the loads.
  // E18 2A.7 ([F] ruling 44): one carry for every plate-local item, so one hide moves no load,
  // IHS block, analytic body or jet target relative to the plate or to the ports.
  if (sanitized.hiddenBodies != plate.meshImport.hiddenBodies)
    carryPlateItemsWithDatum(*this, plate.sourceBodies, sanitized.hiddenBodies);
  // E18 2B: a load-face change rotates a live import, so plate-local ports no longer name the
  // same place. They are cleared (not rotated; spec 2B "Out of scope") with a notice, and Ctrl+Z
  // restores them with the old load face. A centre toggle is a rigid shift and moves nothing.
  // Without a live import nothing rotates now (the settings apply at the next import), so the
  // ports stay. The sentence is appended to any notice already shown (a fresh import's -y default
  // arrives here right after importPlateMesh set its own notice), and names no cause the user may
  // not have taken: on that path the user changed nothing, and undo rolls back the whole import.
  // The notice persists until the next import or load, so a second clear (ports re-placed, load
  // face changed again) must not append the same sentence twice.
  if (plate.rawImport && sanitized.loadFace != plate.meshImport.loadFace &&
      (plate.channels.inlet.has_value() || plate.channels.outlet.has_value())) {
    plate.channels.inlet.reset();
    plate.channels.outlet.reset();
    const std::string portsCleared =
        "The load face changed, so the inlet and outlet ports were cleared; place them again.";
    if (plate.geometryImportNotice.empty()) plate.geometryImportNotice = portsCleared;
    else if (plate.geometryImportNotice.find(portsCleared) == std::string::npos)
      plate.geometryImportNotice += " " + portsCleared;
  }
  plate.meshImport = std::move(sanitized);
  rederivePlateImport(plate);
  ++plateInputRevision;
}

// plateInput (web plateInput.ts derivePlateInput): nullopt when no mesh; otherwise assembles
// PlateSimInput from state (Tcoolant = effectiveTcoolant, optional branches post-assigned).
std::optional<PlateSimInput> AppState::plateInput() const {
  if (!plate.mesh || hasUnresolvedGeometryBindings()) return std::nullopt;

  PlateSimInput in;
  in.mesh = *plate.mesh;
  in.voxelSize = plate.voxelSize;
  in.discretization = plate.discretization;
  in.material = plate.material;
  in.hCoolant = plate.hCoolant;
  in.Tcoolant = effectiveTcoolant();
  in.wettedMode = plate.wettedMode;
  in.floodLevel = plate.floodLevel;  // consumed by floodedPool only
  in.floodVaporH = plate.floodVaporH;  // floodedPool only; 0 = adiabatic vapor space
  in.load = plate.load;
  if (auto ch = effectiveChannelSpec(); ch.has_value()) in.channels = std::move(ch);
  if (auto flooded = effectiveFloodedSpec(); flooded.has_value()) {
    in.flooded = std::move(flooded);
  }
  if (auto bath = effectiveBathSpec(); bath.has_value()) in.bath = std::move(bath);
  // E5γ (D-E5-6): carry the solve-for-power spec onto the run request only when the toggle is ON
  // AND a source label is set (mirror of selectEffectiveSolveFor). The label is passed through
  // verbatim; the engine owns the exactly-one-match validation (SOLVEFOR_BAD_SOURCE).
  if (plate.solveFor.enabled && !plate.solveFor.label.empty()) {
    in.solveFor = SolveForSpec{plate.solveFor.label, plate.solveFor.maxJunctionTemp};
  }
  // E8/α (D-E8-1): post-assign the meshed-IHS slab iff present (absent ⇒ byte-identical input).
  if (plate.ihsBlock.has_value()) in.ihsBlock = plate.ihsBlock;
  // E13/P0: carry the bodies + interfaces (empty ⇒ byte-identical input).
  in.sourceBodies = plate.sourceBodies;
  in.interfaces = plate.interfaces;
  if (plate.rawImport) {
    cryo::plate::resolveSourceBodyComponents(in, plate.bodies, plate.meshImport.hiddenBodies);
  }
  // D-V4-2: post-assign the grid-cell cap override iff present (absent ⇒ byte-identical input).
  if (plate.maxTotalCells.has_value()) in.maxTotalCells = plate.maxTotalCells;
  // D-V4-7: post-assign the solid-cell cap override iff present (absent ⇒ byte-identical input).
  if (plate.maxSolidCells.has_value()) in.maxSolidCells = plate.maxSolidCells;
  // E19 no-cap: the machine's per-run budget, runtime-only (absent ⇒ no memory admission).
  if (hostMemoryBudget.has_value()) in.hostMemoryBudgetBytes = hostMemoryBudget;
  return in;
}

bool AppState::platePowerSearchUsesCycle() const {
  if (!plate.solveFor.enabled || plate.solveFor.label.empty() ||
      plate.wettedMode == WettedMode::Bath) return false;
  if (plate.wettedMode == WettedMode::FloodedPool)
    return plate.channels.source == ChannelsSource::FromCycle;
  if (plate.channels.enabled && plate.channels.phase == ChannelPhase::TwoPhase &&
      plate.channels.source == ChannelsSource::FromCycle) return true;
  // All channel phases use scalar h and T on wetted faces outside the fed channels.
  return plate.tcoolantMode == TcoolantMode::FromCycle;
}

std::optional<std::string> AppState::platePowerSearchBlocker() const {
  if (!plate.solveFor.enabled || plate.solveFor.label.empty()) return std::nullopt;
  const bool pool = plate.wettedMode == WettedMode::FloodedPool;
  if (!pool && plate.wettedMode != WettedMode::Bath && plate.channels.enabled) {
    if (plate.channels.phase == ChannelPhase::TwoPhase &&
        plate.channels.source == ChannelsSource::FromCycle)
      return "Power search with cycle-fed two-phase channels requires a per-load refrigerant "
             "inlet model. Use a From-cycle flooded pool or disable channel flow and select "
             "From cycle for the coolant temperature.";
    if (plate.tcoolantMode == TcoolantMode::FromCycle)
      return "Channel-flow power search needs a manual coolant temperature for wetted faces "
             "outside the fed channels. Select manual cooling in Simulation setup.";
    if (!effectiveChannelSpec())
      return "Complete the channel inlet, outlet and flow settings before searching for power.";
    return std::nullopt;
  }
  if (!platePowerSearchUsesCycle()) return std::nullopt;
  const auto& compiled = compiledGraphForLoop();
  if (!compiled.spec || compiled.spec->loops.empty())
    return "Power search needs a working refrigeration graph in Builder. Correct the cycle "
           "connections or select manual cooling for an independent plate calculation.";
  if (pool) {
    if (cycleStale || !cycleResult || !cycleResult->ok || cycleResult->loops.empty())
      return "Run the current Builder cycle to establish the flooded-pool refrigerant state "
             "before searching for power.";
    return std::nullopt;
  }
  const auto& evaporator = compiled.spec->loops.front().evaporator;
  const auto* load = evaporator ? std::get_if<EvaporatorImposedLoad>(&*evaporator) : nullptr;
  if (!load)
    return "Power search with a cycle-derived coolant temperature needs a Cold plate on the "
           "cold-stage Builder loop.";
  if (!std::isfinite(load->Q) || load->Q <= 0)
    return "Set a positive reference heat load on the Builder cold plate before searching for power.";
  if (!plate.sourceBodies.empty() ||
      std::any_of(plate.load.sources.begin(), plate.load.sources.end(),
                  [](const HeatSourceRect& source) { return source.tec.has_value(); }))
    return "Cycle-backed power search with a specified coolant heat-transfer coefficient "
           "supports passive surface loads. Source bodies and TEC stages require a separate "
           "cold-side duty calculation.";
  return std::nullopt;
}

std::optional<PlateRunInputs> AppState::plateRunInputs() const {
  return assemblePlateRunInputs(false, nullptr);
}

std::optional<std::string> AppState::singlePhaseChannelSetupBlocker(bool transient) const {
  if (plate.wettedMode == WettedMode::FloodedPool || plate.wettedMode == WettedMode::Bath ||
      !plate.channels.enabled || plate.channels.phase != ChannelPhase::SinglePhase)
    return std::nullopt;
  const bool hasTec = std::any_of(plate.load.sources.begin(), plate.load.sources.end(),
                                  [](const HeatSourceRect& s) { return s.tec.has_value(); });
  if ((transient || hasTec) && !effectiveChannelSpec())
    return "Set the single-phase channel inlet, outlet, positive flow and pressure before running.";
  return std::nullopt;
}

std::optional<PlateRunInputs> AppState::assemblePlateRunInputs(bool preparing, std::string* refusal) const {
  std::optional<PlateSimInput> input = plateInput();
  if (!input.has_value()) return std::nullopt;
  if (!preparing) {
    if (auto why = singlePhaseChannelSetupBlocker(false)) {
      if (refusal) *refusal = std::move(*why);
      return std::nullopt;
    }
    if (auto why = platePowerSearchBlocker()) {
      if (refusal) *refusal = std::move(*why);
      return std::nullopt;
    }
  }
  PlateRunInputs run{std::move(*input), std::nullopt, std::nullopt, std::nullopt};
  // E15/M0 (D-E15-4): hand the authored coolant to the prep ONLY on a single-phase channels run
  // (the typed value persists across a phase switch but never reaches a two-phase or sc prep).
  if (run.input.channels.has_value() &&
      run.input.channels->phase.value_or(ChannelPhase::TwoPhase) == ChannelPhase::SinglePhase) {
    run.coolantFluid = plate.channels.fluid;
  }
  const bool cyclePool = plate.wettedMode == WettedMode::FloodedPool &&
                         plate.channels.source == ChannelsSource::FromCycle && run.input.flooded;
  if (!preparing && (cyclePool || platePowerSearchUsesCycle())) {
    CompileOutput compiled = cycleRunInputs();
    if (!compiled.spec && run.input.solveFor) return std::nullopt;
    run.coupledCycleSpec = std::move(compiled.spec);
    if (cyclePool && run.coupledCycleSpec)
      run.commandedChargeKg = commandedChargeKgForColdLoop();
    if (!cyclePool) run.input.Tcoolant = 0.0;  // Supplied by each cycle solve, including the final one.
  }
  return run;
}

std::optional<PlateRunRequest> AppState::beginRunPlate() {
  return beginPlateJob(false);
}

std::optional<PlateRunRequest> AppState::beginPlateJob(bool preparing) {
  const auto started = startEngineJob(engineCoordinator, EngineJobKind::Plate);
  if (!started.has_value()) return std::nullopt;
  std::string refusal;
  auto run = assemblePlateRunInputs(preparing, &refusal);
  if (!run) {
    if (!refusal.empty()) {
      plate.result = plateRunRefusal(std::move(refusal));
      plate.resultPresentationProvenance.reset();
      plate.resultInputRevision = plateInputRevision;
      resetLoopResult();
    }
    return std::nullopt;
  }
  PlateSimInput& input = run->input;
  if (!preparing && refuseHostMemoryAtRun(*this, input)) return std::nullopt;  // E19: no claim
  if (refuseGeneratedVoidsAtRun(*this)) return std::nullopt;  // E18 2A.4: the claim is not taken
  engineCoordinator = started->coordinator;
  plate.running = true;
  plate.preparing = preparing;
  plate.progress = PlateProgress{std::nullopt, preparing ? "preparing geometry and assignments" : "starting"};
  activePlateInputRevision_ = plateInputRevision;
  activePlateBackendToken_ = PlateBackendJobToken{started->token.generation, std::to_string(plateInputRevision)};
  (void)plateBackendJob.begin(*activePlateBackendToken_);
  PlateResultPresentationProvenance provenance;
  provenance.loadSources = input.load.sources;
  if (!input.solveFor && !input.channels && input.wettedMode != WettedMode::FloodedPool &&
      input.wettedMode != WettedMode::Bath && plate.tcoolantMode == TcoolantMode::FromCycle &&
      cycleResult && cycleResult->ok && !cycleResult->loops.empty() &&
      std::isfinite(cycleResult->loops.front().Qevap)) {
    provenance.fixedCoolantCycleDutyW = cycleResult->loops.front().Qevap;
  }
  if (input.channels.has_value()) {
    provenance.channelsCorrelation = input.channels->correlation.value_or(
        BoilingCorrelation::GungorWinterton);
    if (plate.channels.source == ChannelsSource::FromCycle) {
      provenance.channelCycleContext =
          selectPlateChannelCycleContext(nodes, edges, cycleResult.get());
    }
  }
  if (input.bath.has_value()) provenance.bathFluid = input.bath->fluid;  // E7ε bath title
  // D-V4-8 (0.4.2 review MAJOR-1): the POOL state came From cycle — a floodedPool run whose pool
  // spec resolved (effectiveFloodedSpec's FromCycle branch requires a solved loop, so
  // input.flooded present ⇔ the loop resolved). NOT keyed on channelCycleContext (channels-only,
  // mutually exclusive with a pool run) and NEVER true for a bath (its pool state comes from the
  // bath UI keys; channels.source defaults to FromCycle). Mirror of plateSlice.ts runPlate.
  provenance.poolFromCycle = plate.wettedMode == WettedMode::FloodedPool &&
                             input.flooded.has_value() &&
                             plate.channels.source == ChannelsSource::FromCycle;
  // E12β: did THIS run's pool spec carry a jet array? Captured from the submitted input (not from
  // the live store, which the user may edit while the solve runs) — the result's stash reports
  // whether credit was GRANTED, never whether one was ASKED for, and the readout needs both.
  provenance.jetRequested =
      input.flooded.has_value() && input.flooded->jet.has_value();
  // ... and did it author the ESCAPE HATCH? Same capture rule, same reason: the readout has to
  // attribute a clamped ceiling to the right author (review A2), and the stash cannot say.
  provenance.jetOverride = provenance.jetRequested ? input.flooded->jet->chfMultiplier
                                                   : std::nullopt;
  activePlatePresentationProvenance_ = std::move(provenance);
  // The request is plateRunInputs() plus the claim: the coolant and coupled fields come from it
  // unchanged (E18 2E.2).
  return PlateRunRequest{std::move(input), started->token, std::move(run->coupledCycleSpec),
                         run->commandedChargeKg, std::move(run->coolantFluid)};
}

std::optional<PlateRunRequest> AppState::beginPreparePlate() {
  if (!plate.discretization || plate.discretization->mode != DiscretizationMode::Adaptive)
    return std::nullopt;
  return beginPlateJob(true);
}
bool AppState::finishPreparePlate(const EngineJobToken& token, PlatePreparationReport report) {
  if (!plate.preparing || !ownsEngineJob(engineCoordinator,token)) return false;
  const bool current=plateInputRevision==activePlateInputRevision_ &&
      report.physicalRevision==std::to_string(activePlateInputRevision_);
  if (current) {
    plate.preparationReport=std::move(report);plate.preparationInputRevision=activePlateInputRevision_;
    if (activePlateBackendToken_) {
      if(plate.preparationReport->completion==PlateSolveCompletion::Completed)
        (void)plateBackendJob.completePreparation(*activePlateBackendToken_,std::to_string(plateInputRevision));
      else if(plate.preparationReport->completion==PlateSolveCompletion::Cancelled)
        (void)plateBackendJob.cancel(*activePlateBackendToken_);
      else (void)plateBackendJob.fail(*activePlateBackendToken_);
    }
  } else if(activePlateBackendToken_) (void)plateBackendJob.cancel(*activePlateBackendToken_);
  plate.preparing=false;plate.running=false;plate.progress.reset();
  engineCoordinator=finishEngineJob(engineCoordinator,token);
  activePlatePresentationProvenance_.reset();activeLoopStationProvenance_.clear();
  return current;
}

// E9/β (D-E9β-6, NATIVE-ONLY): the compiled cycle spec for a DYNAMIC-pool transient march —
// the beginRunPlate coupled-routing condition minus solveFor AND minus the fromCycle source
// requirement (a MANUAL pool pressure is the dynamic march's INITIAL CONDITION; the attached
// graph is still the machine pumping the pool — without it the march is a sealed vessel and
// can never recover). No engine claim (the transient pipeline stays outside the coordinator;
// recorded α posture).
std::optional<SystemSpec> AppState::transientCycleSpec() const {
  if (plate.wettedMode != WettedMode::FloodedPool) return std::nullopt;
  if (!effectiveFloodedSpec().has_value()) return std::nullopt;
  CompileOutput compiled = cycleRunInputs();  // E18 2E.8: the one ambient attach
  if (!compiled.spec.has_value()) return std::nullopt;
  return std::move(*compiled.spec);
}

// v0.5 (D-V5-1): the commanded charge (kg) of the cold loop's compressor — the scalar
// runCoupledPlate needs for the per-candidate chargeInverse. Mirror of effectiveFloodedSpec's
// compressor source: the loop id IS the owning compressor id (compile pins loop.id = comp.id), so
// the charge is read from loops[0]'s own compressor, never a sibling circuit's.
std::optional<double> AppState::commandedChargeKgForColdLoop() const {
  if (!(cycleResult && cycleResult->ok && !cycleResult->loops.empty())) return std::nullopt;
  const LoopResult& loop = cycleResult->loops[0];
  for (const PartNode& n : nodes) {
    if (n.id == loop.loopId && kindOf(n.data) == PartKind::Compressor) {
      const std::optional<double> chargeG = std::get<CompressorData>(n.data).refrigerantCharge;
      if (chargeG.has_value() && *chargeG > 0) return *chargeG / 1000.0;
      return std::nullopt;
    }
  }
  return std::nullopt;
}

// setPlateProgress (plateSlice.ts progress callback): both source token and captured
// plateInputRevision must still match, so neither an old generation nor obsolete inputs can
// overwrite current progress.
void AppState::setPlateProgress(const EngineJobToken& token, std::optional<double> pct,
                                const std::string& note, std::optional<PlateBackendJobPhase> phase) {
  if (!ownsEngineJob(engineCoordinator, token) ||
      plateInputRevision != activePlateInputRevision_) {
    return;
  }
  plate.progress = PlateProgress{pct, note};
  if (phase && activePlateBackendToken_)
    (void)plateBackendJob.advance(*activePlateBackendToken_, *phase, 0);
}

bool AppState::plateResultCurrent() const {
  return plate.result && plate.result->ok && plate.resultInputRevision &&
         *plate.resultInputRevision == plateInputRevision;
}
bool AppState::plateLoopResultCurrent() const {
  return plate.loopResult && plate.loopResult->ok && plate.loopResultInputRevision &&
         *plate.loopResultInputRevision == plateInputRevision;
}
bool AppState::cancelRunPlate(const EngineJobToken& token) {
  if (token.kind != EngineJobKind::Plate || !ownsEngineJob(engineCoordinator, token)) return false;
  if (activePlateBackendToken_) (void)plateBackendJob.cancel(*activePlateBackendToken_);
  plate.running = false; plate.preparing = false; plate.progress.reset();
  engineCoordinator = finishEngineJob(engineCoordinator, token);
  activePlatePresentationProvenance_.reset(); activeLoopStationProvenance_.clear();
  return true;
}
void AppState::completePlateBackendPublication(const EngineJobToken& token, const PlateSimResult* result) {
  if (!activePlateBackendToken_) return;
  const auto& backendToken = *activePlateBackendToken_;
  if (plateInputRevision != activePlateInputRevision_) {
    (void)plateBackendJob.cancel(backendToken); return;
  }
  if (!result || !result->ok) { (void)plateBackendJob.fail(backendToken); return; }
  (void)plateBackendJob.advance(backendToken, PlateBackendJobPhase::Solving, 0);
  (void)plateBackendJob.advance(backendToken, PlateBackendJobPhase::Checking, 0);
  PlateFieldIdentity identity;
  identity.method = result->adaptive ? PlateFieldMethod::Adaptive : PlateFieldMethod::Uniform;
  identity.physicalRevision = backendToken.physicalRevision;
  identity.topology = result->adaptive ? result->adaptive->meshFingerprint :
      "uniform-revision:" + backendToken.physicalRevision;
  identity.field = "temperature"; identity.run = std::to_string(token.generation);
  (void)plateBackendJob.complete(backendToken, std::to_string(plateInputRevision), identity);
}

// finishRunPlate (plateSlice.ts success completion): the owner always clears running/progress
// and releases atomically, but publishes the result only for the captured plateInputRevision.
// The acceptance flag lets shell-only viewport state follow the same revision guard.
bool AppState::finishRunPlate(const EngineJobToken& token,
                              std::shared_ptr<const PlateSimResult> result) {
  if (!ownsEngineJob(engineCoordinator, token)) return false;
  const bool currentInput = plateInputRevision == activePlateInputRevision_;
  completePlateBackendPublication(token, result.get());
  if (currentInput) {
    plate.resultInputRevision = activePlateInputRevision_;
    if (result && result->ok) {
      plate.lastCompletedResult = result;
      plate.lastCompletedProvenance = activePlatePresentationProvenance_;
      plate.lastCompletedInputRevision = activePlateInputRevision_;
    }
    plate.result = std::move(result);
    plate.resultPresentationProvenance = activePlatePresentationProvenance_;
    // E13/P2: a PLAIN plate run supersedes a loop run — clear the loop readout so the results
    // card cannot show a station selector over a result `plate.result` no longer aliases into.
    resetLoopResult();
  }
  plate.running = false;
  plate.progress = std::nullopt;
  engineCoordinator = finishEngineJob(engineCoordinator, token);
  activePlatePresentationProvenance_.reset();
  return currentInput;
}

// failRunPlate (plateSlice.ts failure completion): builds the web-shaped error result, publishes
// it only for the captured plateInputRevision, then clears running/progress and releases atomically.
void AppState::failRunPlate(const EngineJobToken& token, const std::string& message) {
  if (!ownsEngineJob(engineCoordinator, token)) return;
  const bool currentInput = plateInputRevision == activePlateInputRevision_;
  constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
  auto r = std::make_shared<PlateSimResult>();
  r->ok = false;
  r->grid = VoxelGridInfo{0, 0, 0, 0, {0, 0, 0}};
  r->solid = {};
  r->T = {};
  r->Tmax = kNaN;
  r->TmaxLocation = {0, 0, 0};
  r->TbaseAvg = kNaN;
  r->Rjc = kNaN;
  r->totalPower = 0;
  r->wettedArea = 0;
  r->energyBalance = PlateSimResult::EnergyBalance{0, 0, kNaN};
  r->iterations = 0;
  r->residual = kNaN;
  r->warnings = {};
  r->error = message;
  completePlateBackendPublication(token, r.get());
  if (currentInput) {
    plate.resultInputRevision = activePlateInputRevision_;
    plate.result = std::move(r);
    plate.resultPresentationProvenance = activePlatePresentationProvenance_;
    resetLoopResult();  // E13/P2: same supersede rule as finishRunPlate
  }
  plate.running = false;
  plate.progress = std::nullopt;
  engineCoordinator = finishEngineJob(engineCoordinator, token);
  activePlatePresentationProvenance_.reset();
}

// --------------------------------------------------------------------------------------------
// Pure plate selectors (web src/store/plateInput.ts)
// --------------------------------------------------------------------------------------------

// selectEffectiveTcoolant: fromCycle low-stage Te when a solved cycle exists, else manual.
double AppState::effectiveTcoolant() const {
  if (plate.tcoolantMode == TcoolantMode::FromCycle) {
    if (cycleResult && cycleResult->ok && !cycleResult->loops.empty()) {
      return cycleResult->loops[0].Te;
    }
  }
  return plate.tcoolantManual;
}

// selectTotalLoad: sum of source powers, W. Native-only: source-body watts are plate power too, so
// this is the SAME total the load-map chip and the linked-coldplate Q mirror read (totalPlatePower
// — rects alone while the body list is empty, so every pre-E13 design is unchanged).
double AppState::totalLoad() const {
  return totalPlatePower(plate.load.sources, plate.sourceBodies);
}

// selectEffectiveChannelSpec: assemble the solver-facing ChannelFlowSpec.
// nullopt when disabled, ports unset, or the source is unavailable.
std::optional<ChannelFlowSpec> AppState::effectiveChannelSpec() const {
  // E4/P2 (web parity, plateInput.ts): flooded AND bath (E7δ) replace the E1 march — never both
  // at once. The worker dispatch is channels-first, so without this gate a stale enabled channels
  // config would route a flooded/bath run through prepareChannelsRun (Gate-P2 adversarial finding).
  if (plate.wettedMode == WettedMode::FloodedPool || plate.wettedMode == WettedMode::Bath)
    return std::nullopt;
  const PlateChannelsUI& ui = plate.channels;
  if (!ui.enabled || !ui.inlet.has_value() || !ui.outlet.has_value()) return std::nullopt;

  // E7β single-phase waterblock (D-E7-8): a fixed-Water sensible march driven by the inlet
  // temperature + mass flow — it never reads the cycle/manual source. phase + inletTemperature are
  // post-assigned so a two-phase spec stays byte-identical. Mirror of selectEffectiveChannelSpec.
  if (ui.phase == ChannelPhase::SinglePhase) {
    if (!(ui.mdotManual > 0) || !(ui.inletPressureManual > 0)) return std::nullopt;
    ChannelFlowSpec spec;
    // E15/M0 (D-E15-4): an authored coolant names the spec (its display name); absent ⇒ "Water".
    spec.refrigerant = ui.fluid.has_value() ? coolantFluidName(*ui.fluid) : "Water";
    spec.mdotTotal = ui.mdotManual;
    spec.inletPressure = ui.inletPressureManual;
    spec.inletEnthalpy = 0;  // worker resolves from inletTemperature via the LiquidPropTable
    spec.inlet = *ui.inlet;
    spec.outlet = *ui.outlet;
    spec.phase = ChannelPhase::SinglePhase;
    spec.inletTemperature = ui.inletTemperature;
    return spec;
  }

  // E7ζ supercritical (D-E7-25 — EXPERIMENTAL, integration Part 3): a fixed-CO₂ Jackson march
  // driven by the inlet temperature + mass flow + OPERATING pressure — like single-phase it never
  // reads the cycle/manual source. The worker prep validates P > Pcrit (SC_SUBCRITICAL_PRESSURE
  // refusal) and resolves inletTemperature → inletEnthalpy off the built table's low knot.
  // Mirror of selectEffectiveChannelSpec (plateInput.ts) + design_lower.cpp.
  if (ui.phase == ChannelPhase::Supercritical) {
    if (!(ui.mdotManual > 0) || !(ui.inletPressureManual > 0)) return std::nullopt;
    ChannelFlowSpec spec;
    spec.refrigerant = "R744";
    spec.mdotTotal = ui.mdotManual;
    spec.inletPressure = ui.inletPressureManual;
    spec.inletEnthalpy = 0;  // worker resolves from inletTemperature via the SupercriticalPropTable
    spec.inlet = *ui.inlet;
    spec.outlet = *ui.outlet;
    spec.phase = ChannelPhase::Supercritical;
    spec.inletTemperature = ui.inletTemperature;
    return spec;
  }

  if (ui.source == ChannelsSource::FromCycle) {
    if (!(cycleResult && cycleResult->ok && !cycleResult->loops.empty())) return std::nullopt;
    const LoopResult& loop = cycleResult->loops[0];
    const StatePoint* p4 = nullptr;
    for (const StatePoint& sp : loop.statePoints) {
      if (sp.id == "4") {
        p4 = &sp;
        break;
      }
    }
    if (!p4) return std::nullopt;
    ChannelFlowSpec spec;
    spec.refrigerant = loop.refrigerant;
    spec.mdotTotal = loop.massFlow;
    spec.inletPressure = p4->P;
    spec.inletEnthalpy = p4->h;
    spec.inlet = *ui.inlet;
    spec.outlet = *ui.outlet;
    spec.correlation = ui.correlation;
    return spec;
  }

  // manual source: refrigerant = refrigerantManual ?? first compressor's refrigerant.
  std::optional<std::string> refrigerant = ui.refrigerantManual;
  if (!refrigerant.has_value()) refrigerant = firstCompressorRefrigerant(nodes);
  if (!refrigerant.has_value() || !(ui.mdotManual > 0) || !(ui.inletPressureManual > 0)) {
    return std::nullopt;
  }
  ChannelFlowSpec spec;
  spec.refrigerant = *refrigerant;
  spec.mdotTotal = ui.mdotManual;
  spec.inletPressure = ui.inletPressureManual;
  spec.inletEnthalpy = 0;  // worker resolves from inletQuality via the sat table
  spec.inletQuality = std::min(1.0, std::max(0.0, ui.inletQualityManual));
  spec.inlet = *ui.inlet;
  spec.outlet = *ui.outlet;
  spec.correlation = ui.correlation;
  return spec;
}

// selectEffectiveFloodedSpec: assemble the solver-facing FloodedPoolSpec.
// nullopt outside floodedPool mode or when the selected source is unavailable.
std::optional<FloodedPoolSpec> AppState::effectiveFloodedSpec() const {
  // E4/P2: pool source assembly — mirror of the web effectiveFloodedSpec (pinned rules). Only
  // the floodedPool wetted mode carries a pool spec; it reuses the channels source keys but
  // does NOT depend on channels.enabled or the port regions (no hydraulics in a pool):
  //  - manual: refrigerant = refrigerantManual ?? first compressor's refrigerant (the same
  //    fallback effectiveChannelSpec uses) + inletPressureManual; require a non-empty
  //    refrigerant AND pressure > 0, else leave nullopt.
  //  - fromCycle: cycleResult loops[0] refrigerant + Pe; nullopt when absent/not ok.
  // Unresolvable ⇒ nullopt and the engine emits its own critical FLOODED_SOURCE_MISSING
  // (floodedPool never falls back to another mode).
  if (plate.wettedMode != WettedMode::FloodedPool) return std::nullopt;
  const PlateChannelsUI& ui = plate.channels;
  if (ui.source == ChannelsSource::Manual) {
    std::optional<std::string> refrigerant = ui.refrigerantManual;
    if (!refrigerant.has_value()) refrigerant = firstCompressorRefrigerant(nodes);
    // isfinite mirrors the web Number.isFinite gate (parity: +inf must NOT resolve a spec).
    if (refrigerant.has_value() && !refrigerant->empty() &&
        std::isfinite(ui.inletPressureManual) && ui.inletPressureManual > 0) {
      FloodedPoolSpec spec{*refrigerant, ui.inletPressureManual, std::nullopt};
      // E12β (D-E12-3): the OPT-IN jet array rides both source branches — it is pool GEOMETRY, not
      // pool state, so it is independent of where the refrigerant/pressure came from. Absent ⇒ the
      // byte-identical pre-E12 pool spec.
      spec.jet = lowerJetUi(plate.jet);
      return spec;
    }
    return std::nullopt;
  }

  if (!(cycleResult && cycleResult->ok && !cycleResult->loops.empty())) return std::nullopt;
  const LoopResult& loop = cycleResult->loops[0];
  FloodedPoolSpec spec{loop.refrigerant, loop.Pe, std::nullopt};
  spec.jet = lowerJetUi(plate.jet);  // E12β (D-E12-3), see the manual branch above
  // E4/P3 M2: level-from-charge inverse — fromCycle ONLY (a manual pool source never
  // attaches it; there is no cycle inventory to subtract). Present iff THE COMPRESSOR
  // OF loops[0] carries a commanded charge (grams, > 0) AND the solved loop carries
  // the M10 charge inventory. The node id IS the loop id (compile pins
  // loop.id = comp.id), so a cascade's charge is inverted against ITS OWN circuit's
  // inventory/ṁ, never a sibling's (Gate-P3 finding: the old first-node rule
  // cross-wired hermetic circuits; web plateInput.ts matches loop.loopId identically):
  //   commandedKg         = node grams / 1000
  //   externalInventoryKg = Σ ChargeItem.mass over segments ≠ evaporator
  //   mdotTotal           = loop massFlow (feeds the Zivi characteristic quality)
  std::optional<double> chargeG;
  for (const PartNode& n : nodes) {
    if (n.id == loop.loopId && kindOf(n.data) == PartKind::Compressor) {
      chargeG = std::get<CompressorData>(n.data).refrigerantCharge;
      break;
    }
  }
  if (chargeG.has_value() && *chargeG > 0 && loop.charge.has_value()) {
    double externalKg = 0;
    for (const ChargeItem& item : loop.charge->items) {
      if (item.segment != ChargeSegment::Evaporator) externalKg += item.mass;
    }
    spec.chargeInverse = FloodedChargeInverse{*chargeG / 1000.0, externalKg, loop.massFlow};
  }
  return spec;
}

// selectEffectiveBathSpec (plateInput.ts): assemble the bath source (LN2 pot / dry-ice bath)
// from the channels UI bath keys. nullopt outside bath mode or when no seal is set (a bath
// needs a top-seal to classify its interior cavity — VOID_INTERNAL, D-E7-18; unresolved ⇒ the
// engine emits its own critical BATH_SOURCE_MISSING and never falls back). pressure is carried
// for NucleatePool, bathTemp for NaturalConvection (the discriminated closure).
std::optional<BathSpec> AppState::effectiveBathSpec() const {
  if (plate.wettedMode != WettedMode::Bath) return std::nullopt;
  const PlateChannelsUI& ui = plate.channels;
  if (!ui.bathSeal.has_value()) return std::nullopt;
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
  // byte-identical to every pre-ε design. A naturalConvection bath has no vapor loop to close, so a
  // stray Closed there coerces to Open here (ui#2) rather than deriving a spec the engine refuses
  // (BATH_LOOP_INVALID); the sanitizers normalize the stored key too. Lockstep with
  // selectEffectiveBathSpec / design_lower. Engine refusal stays as the backstop.
  if (ui.bathLoop == BathLoop::Closed && ui.bathFamily == BathFamily::NucleatePool) {
    spec.loop = BathLoop::Closed;
  }
  if (ui.bathFamily == BathFamily::NucleatePool) {
    spec.pressure = ui.bathPressure;
  } else {
    spec.bathTemp = ui.bathTemp;
  }
  return spec;
}

// applyPlateToLoop (plateSlice.ts): duty Q + evapDP into the single cold-plate node (unlink it);
// mark stale. Channels path writes channel duty + ΔP; the v0.5 flooded-pool path (no channels)
// writes totalPower + flooded:true + evapDP 0. Reason strings VERBATIM.
AppState::ApplyResult AppState::applyPlateToLoop() {
  markUserEdit("Apply plate to loop");  // E17 1B.1: first, so this label wins over updateNodeData's
  if (plate.result && plate.result->ok && !plateResultCurrent()) return {false, "Retained plate result is stale or has no publication revision — run again before applying."};
  if (!(plate.result && plate.result->channels.has_value())) {
    // v0.5 (D-V5-5 δ, Lane E): a flooded-pool run carries no per-channel block, yet a converged
    // pool solve is still applicable — impose its total absorbed power on the coldplate node as a
    // flooded imposed load ({mode:'imposedLoad', Q, flooded:true} once compiled). There is no
    // channel flow, so no evaporator ΔP rides the loop (evapDP 0). linkedToPlateLab stays false
    // exactly as the channels path leaves it. Any other no-channel result (unconverged, or not a
    // flooded pool) keeps the byte-frozen reason. Mirror of plateSlice.ts applyPlateToLoop.
    if (plate.result && plate.result->ok && plate.wettedMode == WettedMode::FloodedPool) {
      std::vector<PartNode*> plates;
      for (PartNode& n : nodes) {
        if (kindOf(n.data) == PartKind::Coldplate) plates.push_back(&n);
      }
      if (plates.size() != 1) {
        return {false, plates.empty()
                           ? "The graph has no cold-plate part to receive the plate results."
                           : "Multiple cold-plate parts in the graph — apply the values manually."};
      }
      ColdPlateData patched = std::get<ColdPlateData>(plates[0]->data);
      patched.Q = plate.result->totalPower;
      patched.evapDP = 0;
      patched.flooded = true;
      patched.linkedToPlateLab = false;
      updateNodeData(plates[0]->id, PartData{patched});
      return {true, {}};
    }
    return {false,
            "No per-channel plate result to apply — run the plate sim with channels enabled."};
  }
  const PlateChannelsResult& ch = *plate.result->channels;

  std::vector<PartNode*> plates;
  for (PartNode& n : nodes) {
    if (kindOf(n.data) == PartKind::Coldplate) plates.push_back(&n);
  }
  if (plates.size() != 1) {
    return {false, plates.empty()
                       ? "The graph has no cold-plate part to receive the plate results."
                       : "Multiple cold-plate parts in the graph — apply the values manually."};
  }

  // Apply scope (user decision 2026-07-05): duty Q + evapDP ONLY. Unlink from the load-map
  // mirror so the applied duty is not overwritten. Mirror updateNodeData (marks stale).
  ColdPlateData patched = std::get<ColdPlateData>(plates[0]->data);
  patched.Q = ch.duty;
  patched.evapDP = ch.totalDP;
  patched.linkedToPlateLab = false;
  updateNodeData(plates[0]->id, PartData{patched});
  return {true, {}};
}

// --------------------------------------------------------------------------------------------
// E13/P2 loops of plates (D-E13-17) — a SEPARATE Run path under the same Plate admission.
// --------------------------------------------------------------------------------------------

// effectiveLoopInlet: the engine-facing manifold inlet. FromCycle walks the SAME loops[0] +
// state-point-'4' path effectiveChannelSpec uses (:1812-1832) and carries `Te` as the authored
// inlet temperature (the D-E13-20(e) identity: station 1 uses it VERBATIM). Manual carries the
// authored keys with enthalpy 0 — preparePlateLoopRun is the ONE resolution site.
std::optional<PlateLoopInlet> AppState::effectiveLoopInlet() const {
  if (!plate.loop.has_value()) return std::nullopt;
  const PlateLoopUI& ui = *plate.loop;
  PlateLoopInlet inlet;
  if (ui.source == LoopInletSource::FromCycle) {
    if (!(cycleResult && cycleResult->ok && !cycleResult->loops.empty())) return std::nullopt;
    const LoopResult& loop = cycleResult->loops[0];
    const StatePoint* p4 = nullptr;
    for (const StatePoint& sp : loop.statePoints) {
      if (sp.id == "4") {
        p4 = &sp;
        break;
      }
    }
    if (!p4) return std::nullopt;
    inlet.fluid = loop.refrigerant;
    inlet.phase = LoopPhase::TwoPhase;  // a cycle's cold leg is always the two-phase evaporator
    inlet.mdotTotal = loop.massFlow;
    inlet.pressure = p4->P;
    inlet.enthalpy = p4->h;
    inlet.temperature = loop.Te;
  } else if (loopHasSecondary(ui)) {
    // E15/M1 (D-E15-1/11): the secondary loop DERIVES the inlet. The authored manual keys persist
    // but are shadowed: fluid = the loop's own fluid object (absent ⇒ the manual HEOS name),
    // ṁ = the fixed-flow pump's mdot (a volumeFlow converts in the engine off the table's low
    // knot; absent pump ⇒ the authored ṁ), T = the sink setpoint (the state the prep anchors the
    // table at), P = the authored pressure read as the pump discharge datum. A secondary block
    // is single-phase only; a two-phase manual phase is a blocker, not a derivation.
    if (ui.phaseManual != LoopPhase::SinglePhase) return std::nullopt;
    inlet.fluid = ui.fluid.has_value() ? coolantFluidName(*ui.fluid) : ui.fluidManual;
    inlet.phase = LoopPhase::SinglePhase;
    inlet.mdotTotal = (ui.pump.has_value() && ui.pump->mdot.has_value()) ? *ui.pump->mdot
                                                                            : ui.mdotManual;
    inlet.pressure = ui.pressureManual;
    inlet.enthalpy = 0;  // resolved by preparePlateLoopRun off the built table (at the anchor)
    // The table ANCHOR: the setpoint for a setpoint sink; the evaporator saturation temperature
    // for an evaporatorUA sink (E15/M2 — the chiller outlet can never sit below Tsat, so the
    // floor is Tsat and the return state rides above it); the manual key when the sink has none.
    // E15/M3: a fromCycle sink carries the SOLVED cycle's Te as a placeholder anchor (a
    // solved cycle is a blocker precondition); the worker's prep REPLACES it with its own
    // estimate of the coupled evaporating temperature minus a margin (solver_thread.cpp).
    std::optional<double> anchor;
    switch (ui.sink->kind) {
      case SinkKind::Setpoint: anchor = ui.sink->supplyT; break;
      case SinkKind::EvaporatorUA: anchor = ui.sink->Tsat; break;
      case SinkKind::FromCycle:
        if (cycleResult && cycleResult->ok && !cycleResult->loops.empty()) {
          anchor = cycleResult->loops[0].Te;
        }
        break;
    }
    inlet.temperature = anchor.has_value() ? *anchor : ui.temperatureManual;
  } else {
    inlet.fluid = ui.fluidManual;
    inlet.phase = ui.phaseManual;
    inlet.mdotTotal = ui.mdotManual;
    inlet.pressure = ui.pressureManual;
    inlet.enthalpy = 0;  // resolved by preparePlateLoopRun off the built table
    if (ui.phaseManual == LoopPhase::TwoPhase) {
      inlet.quality = std::min(1.0, std::max(0.0, ui.qualityManual));
    } else {
      inlet.temperature = ui.temperatureManual;
    }
  }
  if (!(std::isfinite(inlet.mdotTotal) && inlet.mdotTotal > 0)) return std::nullopt;
  if (!(std::isfinite(inlet.pressure) && inlet.pressure > 0)) return std::nullopt;
  return inlet;
}

// E15/M3: the cached graph compile for the fromCycle admission (see app_state.hpp).
const CompileOutput& AppState::compiledGraphForLoop() const {
  if (!loopCompile_.has_value() || loopCompileRevision_ != cycleInputRevision) {
    loopCompile_ = compileGraph(nodes, edges);
    loopCompileRevision_ = cycleInputRevision;
  }
  return *loopCompile_;
}

// E18 2F.1: the context the pure secondaryLoopIssues needs. The graph is compiled only for a
// fromCycle sink with a solved cycle (the shipped gate additionally skipped the compile after an
// inlet-source or phase refusal; the compile is cached), so a setpoint or UA loop never pays for
// a compile.
std::vector<LoopIssue> AppState::secondaryLoopIssues() const {
  if (!plate.loop.has_value()) return {};
  const PlateLoopUI& ui = *plate.loop;
  SecondaryLoopContext ctx;
  ctx.cycleSolved = cycleResult && cycleResult->ok && !cycleResult->loops.empty();
  if (ctx.cycleSolved && ui.sink.has_value() && ui.sink->kind == SinkKind::FromCycle) {
    const CompileOutput& compiled = compiledGraphForLoop();
    ctx.graphCompiles = compiled.spec.has_value();
    if (ctx.graphCompiles) {
      const std::vector<LoopSpec>& loops = compiled.spec->loops;
      ctx.thermalEvaporator = !loops.empty() && loops[0].evaporator.has_value() &&
                              std::holds_alternative<EvaporatorThermal>(*loops[0].evaporator);
    }
  }
  return cryo::app::secondaryLoopIssues(ui, ctx);
}

// loopRunBlocker: the advisory the Loop card shows and the reason the run refuses. Checked in
// authoring order (does the block exist ⇒ is it on ⇒ is there geometry ⇒ is the station shape
// supported ⇒ does the inlet resolve ⇒ do the channels resolve), so the FIRST thing the user has
// to fix is the thing named.
std::optional<std::string> AppState::loopRunBlocker() const {
  if (!plate.loop.has_value()) return std::string("no loop of plates configured");
  if (!plate.loop->enabled) return std::string("loop of plates is disabled");
  if (!plate.mesh) return std::string("no mesh loaded");
  if (plate.wettedMode == WettedMode::FloodedPool || plate.wettedMode == WettedMode::Bath) {
    return std::string(
        "loop stations must be uniform-h or channels plates — flooded pool and bath are not "
        "supported (P2b)");
  }
  // E15/M1 (D-E15-7/8/11/18): the secondary-loop admissions, in authoring order (sink ⇒ inlet
  // source ⇒ phase ⇒ sink kind ⇒ pump ⇒ lines), so the first thing named is the first thing to
  // fix. E18 2F.1: they live in the pure secondaryLoopIssues (plate_loop_config.cpp), which the
  // Loop card lists by section; the gate is its first issue, so the two cannot drift.
  if (loopHasSecondary(*plate.loop)) {
    const std::vector<LoopIssue> issues = secondaryLoopIssues();
    if (!issues.empty()) return issues.front().text;
  }
  if (plate.loop->source == LoopInletSource::FromCycle && !effectiveLoopInlet().has_value()) {
    return std::string(
        "loop inlet is from the cycle but no cycle result is available — solve the cycle first "
        "or pick manual");
  }
  if (plate.channels.enabled && !effectiveChannelSpec().has_value()) {
    return std::string(
        "channels are enabled but their inlet did not resolve — fix the channels card or "
        "disable channels");
  }
  return std::nullopt;
}

// beginRunPlateLoop: phase 1 of the loop run. Claims the SAME EngineJobKind::Plate slot and
// captures the SAME `activePlateInputRevision_` gate as beginRunPlate — the two paths are
// mutually exclusive by construction, so a loop run and a plate run can never both be live.
std::optional<PlateLoopRunRequest> AppState::beginRunPlateLoop() {
  if (loopRunBlocker().has_value()) return std::nullopt;
  const std::optional<PlateLoopInlet> inlet = effectiveLoopInlet();
  if (!inlet.has_value()) return std::nullopt;
  std::optional<PlateSimInput> input = plateInput();
  if (!input.has_value()) return std::nullopt;
  const auto started = startEngineJob(engineCoordinator, EngineJobKind::Plate);
  if (!started.has_value()) return std::nullopt;
  if (refuseHostMemoryAtRun(*this, *input)) return std::nullopt;  // E19: no claim
  if (refuseGeneratedVoidsAtRun(*this)) return std::nullopt;  // E18 2A.4: the claim is not taken
  engineCoordinator = started->coordinator;
  plate.running = true;
  plate.progress = PlateProgress{std::nullopt, "starting"};
  activePlateInputRevision_ = plateInputRevision;
  activePlateBackendToken_ = PlateBackendJobToken{started->token.generation, std::to_string(plateInputRevision)};
  (void)plateBackendJob.begin(*activePlateBackendToken_);

  PlateLoopSpec spec;
  spec.inlet = *inlet;
  spec.branches = instantiateLoopStations(*input, *plate.loop);
  spec.e0Reference = plate.loop->e0Reference;
  // E15/M1 (D-E15-1): the secondary block rides IFF a sink is authored (absent ⇒ the shipped
  // spec, byte for byte).
  if (loopHasSecondary(*plate.loop)) {
    SecondaryLoopSpec sec;
    sec.fluid = plate.loop->fluid;
    sec.lines = plate.loop->lines;
    sec.pump = plate.loop->pump;
    sec.sink = *plate.loop->sink;
    spec.secondary = std::move(sec);
  }
  // E15/M3 (D-E15-10): a fromCycle sink carries the compiled graph (ambient attached, exactly
  // beginRunCycle's spec) — loopRunBlocker already proved it compiles to a thermal evaporator.
  // E18 2E.8: taken from cycleRunInputs, the one ambient attach, not from the cached compile.
  std::optional<SystemSpec> cycleSpec;
  if (spec.secondary.has_value() && spec.secondary->sink.kind == SinkKind::FromCycle) {
    CompileOutput compiled = cycleRunInputs();
    if (compiled.spec.has_value()) cycleSpec = std::move(*compiled.spec);
  }

  // Per-station presentation provenance: the station's OWN scaled rects, so the junction/contact
  // rows print the powers that station ran — never the template's (the D-E13-17 rule).
  std::vector<PlateResultPresentationProvenance> stationProvenance;
  std::optional<BoilingCorrelation> channelsCorrelation;
  std::optional<PlateChannelCycleContext> channelCycleContext;
  if (input->channels.has_value()) {
    channelsCorrelation = input->channels->correlation.value_or(BoilingCorrelation::GungorWinterton);
    if (plate.channels.source == ChannelsSource::FromCycle) {
      channelCycleContext = selectPlateChannelCycleContext(nodes, edges, cycleResult.get());
    }
  }
  for (const PlateLoopBranchSpec& branch : spec.branches) {
    for (const PlateLoopStationSpec& station : branch.stations) {
      PlateResultPresentationProvenance provenance;
      provenance.loadSources = station.input.load.sources;
      provenance.channelsCorrelation = channelsCorrelation;
      provenance.channelCycleContext = channelCycleContext;
      // A loop station is never a bath, never a flooded pool and never carries a jet (the
      // validate step refuses those shapes), so the pool-side provenance stays default-false.
      stationProvenance.push_back(std::move(provenance));
    }
  }
  activeLoopStationProvenance_ = stationProvenance;
  // The plain-plate provenance still tracks the SELECTED station, so every existing results-card
  // reader keeps working unchanged through the alias.
  activePlatePresentationProvenance_ =
      stationProvenance.empty() ? PlateResultPresentationProvenance{} : stationProvenance.front();

  return PlateLoopRunRequest{std::move(spec), started->token, std::move(stationProvenance),
                             std::move(cycleSpec)};
}

// finishRunPlateLoop: publish, select the HOTTEST station and ALIAS plate.result into it (the
// shared_ptr aliasing constructor keeps the whole PlateLoopResult alive, so the alias can never
// dangle and the N full fields are never copied).
bool AppState::finishRunPlateLoop(const EngineJobToken& token,
                                  std::shared_ptr<const PlateLoopResult> result) {
  if (!ownsEngineJob(engineCoordinator, token)) return false;
  const bool currentInput = plateInputRevision == activePlateInputRevision_;
  completePlateBackendPublication(token, result && result->ok && loopStationAt(*result, 0) ?
      &loopStationAt(*result, 0)->plate : nullptr);
  if (currentInput) {
    plate.loopResultInputRevision = activePlateInputRevision_;
    if (result && result->ok) {
      plate.lastCompletedLoopResult = result;
      plate.lastCompletedLoopInputRevision = activePlateInputRevision_;
    }
    plate.loopResult = std::move(result);
    plate.loopStationProvenance = activeLoopStationProvenance_;
    plate.loopStationSelected =
        plate.loopResult ? hottestLoopStation(*plate.loopResult) : 0;
    aliasSelectedLoopStation();
    if (plate.result && plate.result->ok) {
      plate.lastCompletedResult = plate.result;
      plate.lastCompletedProvenance = plate.resultPresentationProvenance;
      plate.lastCompletedInputRevision = activePlateInputRevision_;
    }
  }
  plate.running = false;
  plate.progress = std::nullopt;
  engineCoordinator = finishEngineJob(engineCoordinator, token);
  activePlatePresentationProvenance_.reset();
  activeLoopStationProvenance_.clear();
  return currentInput;
}

// failRunPlateLoop: the failRunPlate shape one level up — an error-shaped PlateLoopResult (no
// branches, ok=false, the message) published only for a current input revision.
void AppState::failRunPlateLoop(const EngineJobToken& token, const std::string& message) {
  if (!ownsEngineJob(engineCoordinator, token)) return;
  completePlateBackendPublication(token, nullptr);
  const bool currentInput = plateInputRevision == activePlateInputRevision_;
  if (currentInput) {
    auto r = std::make_shared<PlateLoopResult>();
    r->ok = false;
    r->error = message;
    plate.loopResult = std::move(r);
    plate.loopResultInputRevision = activePlateInputRevision_;
    plate.resultInputRevision.reset();
    plate.loopStationProvenance.clear();
    plate.loopStationSelected = 0;
    plate.result.reset();
    plate.resultPresentationProvenance.reset();
  }
  plate.running = false;
  plate.progress = std::nullopt;
  engineCoordinator = finishEngineJob(engineCoordinator, token);
  activePlatePresentationProvenance_.reset();
  activeLoopStationProvenance_.clear();
}

// selectLoopStation: re-point the alias. No re-solve, no revision bump — the selection is pure
// presentation state over a result that is already published.
void AppState::selectLoopStation(int flatIndex) {
  if (!plate.loopResult) return;
  const int count = loopStationCount(*plate.loopResult);
  if (count <= 0) {
    plate.loopStationSelected = 0;
    return;
  }
  plate.loopStationSelected = std::min(count - 1, std::max(0, flatIndex));
  aliasSelectedLoopStation();
}

// The one place the alias is formed (finishRunPlateLoop and selectLoopStation share it).
void AppState::aliasSelectedLoopStation() {
  if (!plate.loopResult) {
    plate.result.reset();
    plate.resultPresentationProvenance.reset();
    return;
  }
  const PlateLoopStationResult* station =
      loopStationAt(*plate.loopResult, plate.loopStationSelected);
  if (!station) {
    plate.result.reset();
    plate.resultPresentationProvenance.reset();
    return;
  }
  plate.result = std::shared_ptr<const PlateSimResult>(plate.loopResult, &station->plate);
  plate.resultInputRevision = plate.loopResultInputRevision;
  const std::size_t sel = static_cast<std::size_t>(plate.loopStationSelected);
  if (sel < plate.loopStationProvenance.size()) {
    plate.resultPresentationProvenance = plate.loopStationProvenance[sel];
  } else {
    plate.resultPresentationProvenance.reset();
  }
  if (plate.loopResult == plate.lastCompletedLoopResult && plate.result->ok) {
    plate.lastCompletedResult = plate.result;
    plate.lastCompletedProvenance = plate.resultPresentationProvenance;
    plate.lastCompletedInputRevision = plate.lastCompletedLoopInputRevision;
  }
}

// applyPlateLoopToLoop: the whole loop's duty + the COMMON manifold ΔP into the single cold-plate
// node. A separate function from applyPlateToLoop (which stays textually untouched); the
// cold-plate refusal strings are byte-verbatim from it.
AppState::ApplyResult AppState::applyPlateLoopToLoop() {
  markUserEdit("Apply plate loop to loop");  // E17 1B.1: first, so this label wins
  if (plate.loopResult && plate.loopResult->ok && !plateLoopResultCurrent()) return {false, "Retained plate result is stale or has no publication revision — run again before applying."};
  if (!(plate.loopResult && plate.loopResult->ok)) {
    return {false, "No loop-of-plates result to apply — run the loop first."};
  }
  std::vector<PartNode*> plates;
  for (PartNode& n : nodes) {
    if (kindOf(n.data) == PartKind::Coldplate) plates.push_back(&n);
  }
  if (plates.size() != 1) {
    return {false, plates.empty()
                       ? "The graph has no cold-plate part to receive the plate results."
                       : "Multiple cold-plate parts in the graph — apply the values manually."};
  }
  ColdPlateData patched = std::get<ColdPlateData>(plates[0]->data);
  patched.Q = plate.loopResult->totalDuty;
  patched.evapDP = plate.loopResult->dPCommon;
  patched.linkedToPlateLab = false;
  updateNodeData(plates[0]->id, PartData{patched});
  return {true, {}};
}

// E15/M3 (D-E15-10): applySecondaryLoopToEvaporator — the secondary loop's return state into the
// single thermal Evaporator part: mediumInletT = T_ret, mediumFlowCapacity = C = ṁ c̄p (the
// engine's sinkCapacityRate, EXACTLY). The part's UA stays authored; the cycle's evapDP is NOT
// written (a refrigerant-side ΔP — the coolant ΔP belongs to the pump). A separate function from
// the two DX apply paths above (textually untouched); the refusal strings follow their shape.
AppState::ApplyResult AppState::applySecondaryLoopToEvaporator() {
  markUserEdit("Apply secondary loop to evaporator");  // E17 1B.1: first, so this label wins
  if (plate.loopResult && plate.loopResult->ok && !plateLoopResultCurrent()) return {false, "Retained plate result is stale or has no publication revision — run again before applying."};
  if (!(plate.loopResult && plate.loopResult->ok && plate.loopResult->secondary.has_value())) {
    return {false, "No secondary-loop result to apply — run the loop with a sink first."};
  }
  const SecondaryLoopResult& s = *plate.loopResult->secondary;
  if (!s.sinkCapacityRate.has_value() || !s.closureConverged) {
    return {false,
            "The secondary-loop result carries no evaporator capacity rate — run the loop with an "
            "evaporator-UA or from-cycle sink to convergence first."};
  }
  std::vector<PartNode*> evaporators;
  for (PartNode& n : nodes) {
    if (kindOf(n.data) == PartKind::Evaporator) evaporators.push_back(&n);
  }
  if (evaporators.size() != 1) {
    return {false, evaporators.empty()
                       ? "The graph has no evaporator part to receive the loop results."
                       : "Multiple evaporator parts in the graph — apply the values manually."};
  }
  EvaporatorData patched = std::get<EvaporatorData>(evaporators[0]->data);
  patched.mediumInletT = s.ret.temperature;
  patched.mediumFlowCapacity = *s.sinkCapacityRate;
  updateNodeData(evaporators[0]->id, PartData{patched});
  return {true, {}};
}

// --------------------------------------------------------------------------------------------
// Persistence
// --------------------------------------------------------------------------------------------

// serializeDesign (designFile.ts serializer; native document-preserving variant): patch graph/ambient
// (graph_io) + the plate section
// (here, in serializeDesign's key order) + the workshop section (graph_io::patchWorkshop,
// N8) into the backing document, then save(). Untouched sections (unknown node/top-level
// keys, a workshop subtree whose sanitized reification still equals the state) are
// byte-preserved; an unedited store reproduces the opened file's save() text byte-for-byte
// (the round-trip gate).
namespace {
// The body of every serialize: patch `file` (the backing document or a copy of it) toward the
// state and return its save() text. E17 1B.7 split it out so a serialize can run on a copy.
std::string patchDesignDocument(const AppState& st, DesignFile& file) {
  graph_io::patchGraph(file, st.nodes, st.edges);
  graph_io::patchAmbient(file, st.ambient.T, st.ambient.relHumidity);

  // Plate section: patch only this store's owned keys. Unknown plate/load/source fields are
  // preserved for design-file compatibility, while known optional fields retain their canonical
  // erase-on-absence behavior.
  ojson& doc = file.mutableDocument();
  if (!doc.contains("plate") || !doc["plate"].is_object()) doc["plate"] = ojson::object();
  patchPlateDocumentSection(doc["plate"], plateSectionToOjson(st.plate));

  // Workshop section (N8): two-step guard — sanitize-compare first (designs whose workshop
  // state never changed keep their subtree byte-identical, malformed junk included), else
  // compare-then-write the desired {transforms, routes} subtree. See workshop_state.hpp.
  graph_io::patchWorkshop(file, WorkshopFileSection{st.workshop.transforms, st.workshop.routes},
                          st.nodes, st.edges);

  return file.save();
}
}  // namespace

std::string AppState::serializeDesign() const {
  ++docGeneration_;  // E17 1B.2: doc_ is patched below; the history recopies its subtrees lazily
  return patchDesignDocument(*this, *doc_);
}

std::string AppState::serializeDesignCopy() const {
  DesignFile copy = *doc_;  // doc_ and docGeneration_ stay as they are
  return patchDesignDocument(*this, copy);
}

bool AppState::writeDesignWith(const std::function<bool(const std::string& bytes)>& write) const {
  DesignFile copy = *doc_;
  const std::string bytes = patchDesignDocument(*this, copy);
  if (!write(bytes)) return false;  // a failed write (or a throw) leaves doc_ as it was
  *doc_ = std::move(copy);           // adopted: doc_ is now what serializeDesign would have left
  ++docGeneration_;                  // E17 1B.2's rule: doc_ moved
  return true;
}

// advanceNodeCounter (graphActions.ts allocator.observe): regex /-(\d+)$/ on ids;
// counter = max(counter,n+1) for suffixes <= 1,000,000,000; larger/overflow runs are ignored.
void AppState::advanceNodeCounter() {
  for (const PartNode& n : nodes) {
    const std::string& id = n.id;
    // Match a trailing "-<digits>" (at least one digit, preceded by '-').
    std::size_t i = id.size();
    while (i > 0 && id[i - 1] >= '0' && id[i - 1] <= '9') --i;
    if (i == id.size()) continue;              // no trailing digit run
    if (i == 0 || id[i - 1] != '-') continue;  // digits not immediately after a '-'
    // Parse the digit run (guard against overflow — ids are small, but stay safe).
    constexpr long kMaxNodeSuffix = 1000000000L;
    long value = 0;
    bool overflow = false;
    for (std::size_t k = i; k < id.size(); ++k) {
      const long digit = id[k] - '0';
      if (value > (kMaxNodeSuffix - digit) / 10) {
        overflow = true;
        break;
      }
      value = value * 10 + digit;
    }
    if (overflow) continue;
    const int next = static_cast<int>(value) + 1;
    if (next > nodeCounter_) nodeCounter_ = next;
  }
}

// loadDesign (designFile.ts + designAdoption.ts; native document-preserving variant):
// DesignFile::open (error pass-through) + graph reification
// (graph_io) + the load rules (ambient plausibility, sanitized persisted plate-field presence +
// sanitized channels, expectedMeshName hint, counter advance, result/stale/compileErrors/
// selection reset). The opened document becomes the new backing document.
AppState::LoadResult AppState::loadDesign(const std::string& json) {
  if (json.size() > kMaxGeometryFileBytes) return {false, "Project file exceeds the 512 MiB safety limit."};
  auto df = std::make_unique<DesignFile>();
  DesignOpenResult opened = df->open(json);
  if (!opened.ok) return {false, opened.error};

  graph_io::ReadResult g = graph_io::readGraph(*df);
  if (!g.ok) return {false, g.error};
  std::optional<ParsedProjectGeometry> embedded;
  if (df->document().contains("plate") && df->document()["plate"].is_object() &&
      df->document()["plate"].contains("geometry")) {
    ParsedProjectGeometry parsed;
    std::string error;
    if (!parseProjectGeometry(df->document()["plate"]["geometry"], parsed, error)) return {false, error};
    embedded = std::move(parsed);
  }
  // E18 / spec 2A (2A.2): the plate.generator block, read with the parser lowering shares. A
  // block that cannot be read as version 1 yields no spec and is kept verbatim. A readable block
  // is generated here even when geometry is embedded: the mesh is the regenerated plate when the
  // design embeds none, and the mismatch check's reference when it does. Nothing here can fail
  // the load (an invalid spec never replaces a plate and never refuses the file).
  std::optional<cryo::plate::ColdPlateSpecParse> generatorParse;
  std::optional<cryo::plate::GeneratedColdPlate> generated;
  if (df->document().contains("plate") && df->document()["plate"].is_object() &&
      df->document()["plate"].contains("generator")) {
    generatorParse = cryo::plate::parseColdPlateSpec(df->document()["plate"]["generator"]);
    if (generatorParse->spec.has_value()) generated = cryo::plate::generateColdPlate(*generatorParse->spec);
  }
  // A generator design without embedded geometry takes its plate from its parameters (or has no
  // plate when they cannot be generated); the session's previous mesh is never kept for it. The
  // one exception is a design whose meshName is the procedural sample's sentinel: lowerDesign
  // takes the sample branch before the generator branch (spec 2A places it there), so the app
  // follows the same precedence and the sample is the plate both solve (only a hand-edited file
  // can carry both). E18 [F] ruling 35 (2A.4): one rule for every path. The app stages the sample
  // itself, so a mesh left from the session is never kept; the block is adopted and written back
  // on save; the notice says the sample is used; and the shell's sample staging
  // (stageSamplePlate) leaves that plate and its block alone.
  const bool sampleSentinel = !embedded && df->plate().meshName.has_value() &&
                              *df->plate().meshName == cryo::plate::kSampleMeshName;
  const bool plateFromGenerator = generatorParse.has_value() && !embedded && !sampleSentinel;
  const bool plateIsNamedSample = generatorParse.has_value() && !embedded && sampleSentinel;

  // Ambient (v2.1+): finite plausible values or keep the current setting.
  double newT = ambient.T;
  if (g.ambient.T.has_value()) {
    const double t = *g.ambient.T;
    if (std::isfinite(t) && t > 200 && t < 350) newT = t;
  }
  double newRH = ambient.relHumidity;
  if (g.ambient.relHumidity.has_value()) {
    const double rh = *g.ambient.relHumidity;
    if (rh >= 0 && rh <= 1) newRH = rh;
  }

  // Plate patch per designFile.ts ParsedPlateSection.values presence
  // (material/hCoolant/TcoolantMode/TcoolantManual/wettedMode/voxelSize/load), sanitized
  // channels, and the meshName hint. The DesignFile
  // PlateView carries exactly the keys present in the file (optionals absent ⇒ key was absent),
  // so a present optional means "the file had this key" (mirrors `key in plateIn`).
  const DesignFile::PlateView& pv = df->plate();
  if (pv.material.has_value()) plate.material = *pv.material;
  if (pv.hCoolant.has_value()) plate.hCoolant = *pv.hCoolant;
  if (pv.tcoolantMode.has_value()) {
    plate.tcoolantMode =
        (*pv.tcoolantMode == "manual") ? TcoolantMode::Manual : TcoolantMode::FromCycle;
  }
  if (pv.tcoolantManual.has_value()) plate.tcoolantManual = *pv.tcoolantManual;
  if (pv.wettedMode.has_value()) plate.wettedMode = *pv.wettedMode;
  if (pv.floodLevel.has_value()) plate.floodLevel = *pv.floodLevel;  // v5 (E4/P1)
  // v5 amendment (E4/P2): UNLIKE floodLevel, always set — absent/invalid ⇒ 0.0. Absence is
  // the CANONICAL serialized form of 0 (adiabatic), not a pre-schema file; keep-session here
  // would silently override an adiabatic design with stale session state (web parity).
  plate.floodVaporH = pv.floodVaporH.value_or(0.0);
  if (pv.voxelSize.has_value()) plate.voxelSize = *pv.voxelSize;
  plate.discretization = pv.discretization;  // absence clears stale adaptive state
  plate.creationMethodNotice.reset();
  if (pv.load.has_value()) plate.load = *pv.load;
  // E8/α (D-E8-8): ihsBlock is a MODELED optional — the load is authoritative both ways (a
  // design without a slab CLEARS a stale one, mirror of the web designAdoption explicit assign).
  plate.ihsBlock = pv.ihsBlock;
  // E13/P0 (D-E13-9): bodies + interfaces are MODELED arrays — load-authoritative both ways (a
  // design without them CLEARS stale ones).
  plate.sourceBodies = pv.sourceBodies;
  // E14/M4 (F50, the load door): a design that names a DIFFERENT mesh than the live import carries
  // split indices into THAT mesh. They name nothing here, so release them (a body keeps its saved
  // CAD bounds as an analytic box) instead of re-binding to whichever live part has the index.
  // Without a live import the tags are kept and resolve, or clear, at the next import.
  plate.interfaces = pv.interfaces;
  // D-V4-2: maxTotalCells is likewise a MODELED optional — load is authoritative both ways (a
  // design without an override CLEARS a stale one; mirror of the web designAdoption explicit assign).
  plate.maxTotalCells = pv.maxTotalCells;
  // D-V4-7: maxSolidCells is a MODELED optional too — same clear-stale rule (load authoritative).
  plate.maxSolidCells = pv.maxSolidCells;
  // E9/α (D-E9-7/12): the transient spec block + per-source powerProfile are NATIVE-ONLY app-layer
  // state, read STRAIGHT OFF the document (the meshImport precedent below — cryo_core's PlateView /
  // design_lower never model cryo::plate config, and cryo_core cannot include cryo_plate). Both are
  // load-authoritative (a design without them CLEARS stale session state). The typed config is
  // lowered to cryo::plate::TransientInput at the cryostudio seam (transient_cli / the view-model).
  // E12β (D-E12-3): `plate.jet` is app-layer state on the SAME app seam — cryo_core's PlateView
  // does not model it and cryo::plate::lowerDesign does not consume it (recorded deferral). Load
  // is authoritative both ways: a design without the block CLEARS a stale session jet.
  // E13/P2 (D-E13-17): `plate.loop` rides the SAME app seam and the same load-authoritative rule
  // — a design without the key CLEARS a stale session loop.
  plate.transient = std::nullopt;
  plate.transientProfiles.clear();
  plate.jet = std::nullopt;
  plate.loop = std::nullopt;
  // E18 / spec 2A: the generator block is load-authoritative too (absent CLEARS it), and its
  // notice belongs to the document it was raised for.
  plate.generator = std::nullopt;
  plate.generatorNotice = std::nullopt;
  plate.geometryUnresolvedBindings.clear();
  plate.geometryImportNotice.clear();
  if (!embedded && !plateFromGenerator && !plateIsNamedSample && plate.mesh) {
    // A legacy document has no geometry evidence, even when its filename matches.
    for (auto& body : plate.sourceBodies) if (body.component) {
      plate.geometryUnresolvedBindings.push_back({body.id, "legacy-unverified", "Legacy component mapping needs confirmation against the current geometry."});
      body.component.reset();
    }
  }
  if (embedded) {
    plate.rawImport = embedded->imported ? embedded->mesh : nullptr;
    plate.mesh = embedded->mesh;
    plate.meshName = embedded->sourceName.empty() ? pv.meshName : std::optional(embedded->sourceName);
    plate.geometryComponentNames = embedded->names;
    plate.geometryUnresolvedBindings = embedded->unresolved;
    plate.bodies.clear();
    plate.meshTriangles = static_cast<int>(embedded->mesh->positions.size() / 9);
    plate.meshBounds = meshBoundsOf(*embedded->mesh);
    if (embedded->imported) {
      const auto componentCount = cryo::plate::splitComponents(*embedded->mesh).size();
      for (auto& body : plate.sourceBodies) if (body.component &&
          (*body.component < 0 || static_cast<std::size_t>(*body.component) >= componentCount)) {
        plate.geometryUnresolvedBindings.push_back({body.id, "invalid-saved-index", "Saved component is missing. Remap this source body."});
        body.component.reset();
      }
    } else {
      for (auto& body : plate.sourceBodies) if (body.component) {
        plate.geometryUnresolvedBindings.push_back({body.id, "direct-mesh-component", "Saved direct geometry has no imported component mapping. Review this source body."});
        body.component.reset();
      }
    }
  }
  // E18 2A.7 (F1-gen-ports-stored): the port bands the plate's parameters derive, set when the
  // plate this design opens on is the one its readable block builds (regenerated here, or
  // embedded and byte-equal to it). Spec 2A: a generated plate's ports are derived from the roles,
  // never stored as coordinates, so those are the ports, whatever the file says (applied after
  // the channels are adopted below). cryo::plate::lowerDesign applies the same rule.
  std::optional<std::pair<cryo::PortBox, cryo::PortBox>> derivedPorts;
  if (generatorParse.has_value()) {
    ColdPlateGeneratorBlock block;
    block.spec = generatorParse->spec;
    if (!block.spec.has_value()) block.verbatim = generatorParse->verbatim;
    plate.generator = std::move(block);
    const bool canGenerate = generated.has_value() && generated->ok();
    if (canGenerate && (embedded ? !embedded->imported &&
                                       embedded->mesh->positions == generated->mesh.positions
                                 : plateFromGenerator))
      derivedPorts = std::make_pair(generated->inlet, generated->outlet);
    if (embedded) {
      // Embedded geometry wins. A plate that differs from its parameters solves as embedded and
      // the notice offers Regenerate (spec 2A, "Control flow").
      if (!generatorParse->spec.has_value()) {
        plate.generatorNotice = generatorParse->error;
      } else if (!canGenerate) {
        plate.generatorNotice = generated->error->message + " The embedded plate is used.";
      } else if (embedded->imported || embedded->mesh->positions != generated->mesh.positions) {
        plate.generatorNotice = "The embedded plate differs from its cold plate parameters. The "
                                "embedded plate is used; Regenerate rebuilds it from the parameters.";
      }
    } else if (sampleSentinel) {
      // The sample sentinel wins, as in lowerDesign: the sample is the plate (direct geometry,
      // so a saved component tag has nothing to bind to), never the session's mesh, and the
      // parameters are kept for Regenerate. meshName is the sentinel, so no re-import hint.
      plate.rawImport.reset();
      plate.bodies.clear();
      plate.geometryComponentNames.clear();
      plate.mesh = std::make_shared<const TriangleMesh>(cryo::plate::generateSamplePlate());
      plate.meshName = std::string(cryo::plate::kSampleMeshName);
      plate.meshTriangles = static_cast<int>(plate.mesh->positions.size() / 9);
      plate.meshBounds = meshBoundsOf(*plate.mesh);
      for (auto& body : plate.sourceBodies) if (body.component) {
        plate.geometryUnresolvedBindings.push_back({body.id, "direct-mesh-component", "Saved direct geometry has no imported component mapping. Review this source body."});
        body.component.reset();
      }
      // Regenerate is promised only where it can act: a readable block whose parameters
      // generate a plate (E18 ruling 39 (ii)).
      const std::string sampleUsed = "The design names the procedural sample plate and embeds no "
                                     "plate geometry, so the sample plate is used, not its cold "
                                     "plate parameters";
      if (!generatorParse->spec.has_value())
        plate.generatorNotice = sampleUsed + ". The parameters cannot be read by this build; they "
                                "are kept unchanged and written back on save.";
      else if (!canGenerate)
        plate.generatorNotice = sampleUsed + ". " + generated->error->message;
      else
        plate.generatorNotice = sampleUsed + "; Regenerate rebuilds the plate from the parameters.";
    } else {
      // No embedded geometry: regenerate, as lowerDesign does. A generated plate is direct
      // geometry, so a saved component tag has nothing to bind to (the embedded direct rule).
      plate.rawImport.reset();
      plate.bodies.clear();
      plate.geometryComponentNames.clear();
      plate.meshName = pv.meshName;
      if (canGenerate) {
        plate.mesh = std::make_shared<const TriangleMesh>(std::move(generated->mesh));
        plate.meshTriangles = static_cast<int>(plate.mesh->positions.size() / 9);
        plate.meshBounds = meshBoundsOf(*plate.mesh);
        for (auto& body : plate.sourceBodies) if (body.component) {
          plate.geometryUnresolvedBindings.push_back({body.id, "direct-mesh-component", "Saved direct geometry has no imported component mapping. Review this source body."});
          body.component.reset();
        }
      } else {
        plate.mesh.reset();
        plate.meshTriangles = 0;
        plate.meshBounds = std::nullopt;
        plate.generatorNotice = !generatorParse->spec.has_value()
            ? "These cold plate parameters cannot be read by this build and the design embeds no "
              "plate geometry, so there is no plate to solve. The parameters are kept unchanged; "
              "import an STL or open the design in a build that reads them."
            : generated->error->message + " The design embeds no plate geometry, so there is no "
              "plate to solve until the parameters are corrected.";
      }
    }
  }
  if (pv.present && df->document().contains("plate") && df->document()["plate"].is_object()) {
    const auto& pobj = df->document()["plate"];
    if (pobj.contains("transient")) plate.transient = parseTransientConfig(pobj["transient"]);
    plate.transientProfiles = parseSourceProfiles(pobj);
    if (pobj.contains("jet")) plate.jet = parseJetConfig(pobj["jet"]);
    if (pobj.contains("loop")) plate.loop = parseLoopConfig(pobj["loop"]);
  }

  // meshImport: v5 (E4/P1) — sanitized field-by-field like the web sanitizeMeshImport
  // (unknown/malformed values fall back to identity defaults; only adopt when the key is
  // present, mirroring `'meshImport' in plateIn`). Read straight off the document — the
  // params are app-layer state design_lower never consumes.
  bool importChanged = false;
  if (pv.present && df->document().contains("plate") && df->document()["plate"].is_object() &&
      df->document()["plate"].contains("meshImport")) {
    const auto& mi = df->document()["plate"]["meshImport"];
    MeshImportSettings s;  // identity defaults
    if (mi.is_object()) {
      if (mi.contains("loadFace") && mi["loadFace"].is_string()) {
        if (auto f = loadFaceFromString(mi["loadFace"].get<std::string>()); f.has_value())
          s.loadFace = *f;
      }
      s.center = mi.contains("center") && mi["center"].is_boolean() && mi["center"].get<bool>();
      if (mi.contains("hiddenBodies") && mi["hiddenBodies"].is_array()) {
        for (const auto& v : mi["hiddenBodies"]) {
          // Web rule is Number.isInteger on the VALUE: a float-token integer ("3.0") counts
          // (JSON numbers are all doubles to JS). is_number_integer() would reject the token
          // and silently unhide the body the web hides — value-integrality, not token type.
          if (v.is_number()) {
            const double d = v.get<double>();
            if (std::isfinite(d) && d == std::floor(d) && d >= 0 && d < 10000) {
              s.hiddenBodies.push_back(static_cast<int>(d));
            }
          }
        }
      }
    }
    // Live import pipeline (E4/P1): when the adopted settings differ and an import is live,
    // re-derive so bodies/mesh reflect the file's settings, not the pre-load derivation
    // (web loadDesign parity; geometry itself stays session state).
    importChanged =
        !(s.loadFace == plate.meshImport.loadFace && s.center == plate.meshImport.center &&
          s.hiddenBodies == plate.meshImport.hiddenBodies);
    if (!embedded && plate.rawImport && !s.hiddenBodies.empty()) {
      plate.geometryUnresolvedBindings.push_back({"", "legacy-unverified", "Legacy hidden component indices require visibility review."});
      s.hiddenBodies.clear();
      importChanged = true;
    }
    plate.meshImport = std::move(s);
    if (importChanged) rederivePlateImport(plate);
  }

  // Component tags can change on document load even when the import settings did not (the
  // re-derive above already separated with the adopted tags when they did). Re-derive the
  // plate-only split from rawImport with the unchanged settings; that reproduces the same
  // components, so every index and world transform stays put.
  if (plate.rawImport && !importChanged) refreshSourceBodyGeometry();
  if (embedded && embedded->imported) {
    // Saved indices address the saved triangle ordering. Invalid indices are unresolved,
    // never silently converted into runnable analytic source bodies.
    for (auto& body : plate.sourceBodies) if (body.component &&
        (*body.component < 0 || static_cast<std::size_t>(*body.component) >= plate.bodies.size())) {
      plate.geometryUnresolvedBindings.push_back({body.id, "invalid-saved-index", "Saved component is missing. Remap this source body."});
      body.component.reset();
    }
    rederivePlateImport(plate);
    plate.geometryComponentNames.resize(plate.bodies.size());
    for (std::size_t i = 0; i < plate.bodies.size(); ++i)
      if (plate.geometryComponentNames[i].empty()) plate.geometryComponentNames[i] = "Body " + std::to_string(i + 1);
  }

  // channels: v3 (E1) — the DesignFile ChannelsUIView is the sanitized field-by-field result
  // (always populated to defaults when the file omitted/malformed them). Web only writes
  // platePatch.channels when 'channels' in plateIn; when absent, the store keeps its current
  // channels. Mirror that: only adopt when the file's plate section actually carried channels.
  // The ports the file itself states (none without a channels key), for the notice below.
  std::optional<PortRegion> fileInlet;
  std::optional<PortRegion> fileOutlet;
  if (pv.present && df->document().contains("plate") && df->document()["plate"].is_object() &&
      df->document()["plate"].contains("channels")) {
    const DesignFile::ChannelsUIView& cv = df->channelsUI();
    PlateChannelsUI ui;
    ui.enabled = cv.enabled;
    ui.source = (cv.source == "manual") ? ChannelsSource::Manual : ChannelsSource::FromCycle;
    ui.refrigerantManual = cv.refrigerantManual;
    ui.mdotManual = cv.mdotManual;
    ui.inletPressureManual = cv.inletPressureManual;
    ui.inletQualityManual = cv.inletQualityManual;
    ui.inlet = cv.inlet;
    ui.outlet = cv.outlet;
    fileInlet = cv.inlet;
    fileOutlet = cv.outlet;
    ui.correlation = cv.correlation;
    ui.phase = cv.phase;                    // E7β single-phase waterblock keys
    ui.inletTemperature = cv.inletTemperature;
    ui.bathLoop = cv.bathLoop;             // E7ε bath vapor-loop discriminant
    ui.bathFamily = cv.bathFamily;         // E7δ bath UI keys
    ui.bathFluid = cv.bathFluid;
    ui.bathPressure = cv.bathPressure;
    ui.bathTemp = cv.bathTemp;
    ui.bathPouredBasis = cv.bathPouredBasis;
    ui.bathPouredValue = cv.bathPouredValue;
    ui.bathSeal = cv.bathSeal;
    ui.fluid = cv.fluid;                   // E15/M0 coolant fluid (absent ⇒ Water)
    plate.channels = std::move(ui);
  }
  // E18 2A.7 (F1-gen-ports-stored): a generated plate's ports are the derived bands. A file whose
  // stored ports are the derived ones (every native save writes them) opens unchanged, so its
  // save stays byte-identical; a file that states other ports opens on the derived bands, and the
  // notice says so. A file that states no port (no channels key, or no inlet or outlet in it)
  // follows spec 2A to the letter: nothing was overridden, so the ports are derived silently
  // ([F] amendment C1). The notice compares what the FILE states, not the session channels the
  // adoption above keeps when the file has no channels key. Only the plate its parameters build:
  // an embedded plate that differs from them, or the sample a design names, keeps its stored
  // ports (Regenerate derives them).
  if (derivedPorts.has_value()) {
    const std::optional<PortRegion> inlet = PortRegion{derivedPorts->first};
    const std::optional<PortRegion> outlet = PortRegion{derivedPorts->second};
    const bool overridden = (fileInlet.has_value() && !samePortRegion(fileInlet, inlet)) ||
                            (fileOutlet.has_value() && !samePortRegion(fileOutlet, outlet));
    plate.channels.inlet = inlet;
    plate.channels.outlet = outlet;
    if (overridden) {
      plate.generatorNotice =
          "The inlet and outlet stored in the design are not the ones its cold plate parameters "
          "derive. The derived ports are used; a save writes them.";
    }
  }

  // meshName hint: surface the file's meshName when it differs from the current session mesh.
  const std::optional<std::string> fileMeshName = pv.meshName;

  // Workshop section (N8): reify via sanitizeWorkshop (workshopState.ts — orphans and
  // malformed entries drop silently; v1 files yield the empty section). syncToGraph
  // deliberately does NOT run here — mount-only rule (workshop_state.hpp): defaults seed when
  // the Workshop view next mounts, exactly like the web's subscription.
  WorkshopFileSection ws = graph_io::sanitizeWorkshop(*df, g.nodes, g.edges);

  // Commit graph + ambient (designAdoption.ts app patch). The resets that belong to every
  // document replace follow in resetForDocumentReplace.
  nodes = std::move(g.nodes);
  edges = std::move(g.edges);
  ambient.T = newT;
  ambient.relHumidity = newRH;

  // Workshop mirror (designAdoption.ts workshop patch): adopt the sanitized section. The web
  // leaves the stale collision list for the next routeSync pass to replace; natively it is
  // cleared (resetForDocumentReplace) so stale cross-design collisions never paint tubes
  // (recorded deviation, pinned by the workshop_state.hpp coupling contract).
  workshop.transforms = std::move(ws.transforms);
  workshop.routes = std::move(ws.routes);

  // Mesh stays session state (geometry not serialized): keep current mesh/name/tris/bounds;
  // surface the file's meshName as a hint when it differs.
  if (fileMeshName.has_value() && fileMeshName != plate.meshName) {
    plate.expectedMeshName = fileMeshName;
  } else {
    plate.expectedMeshName = std::nullopt;
  }

  resetForDocumentReplace();

  // keep node id counter ahead of loaded ids.
  advanceNodeCounter();

  // Adopt the opened document as the backing document.
  doc_ = std::move(df);
  ++docGeneration_;  // E17 1B.2 (the history was cleared above; this keeps the rule exact)
  markDocumentSaved();  // the baseline is taken after the adoption rules above (spec 1A)
  return {true, {}};
}

// resetForDocumentReplace (E17 1A.1): the reset lines of loadDesign's tail, factored out so
// newDesign runs the same ones. Resets only; the callers adopt the new document first.
void AppState::resetForDocumentReplace() {
  plateDatumCarry = PlateDatumCarryMemo{};  // E18 2A.7: a design opened or a new design
  cycleResult.reset();
  cycleStale = false;
  compileErrors.clear();
  selectedNodeId = std::nullopt;
  invalidateGraphInputs();

  workshop.selected = std::nullopt;
  workshop.collisions.clear();

  plate.result.reset();
  plate.resultPresentationProvenance.reset();
  resetLoopResult();  // E13/P2: a loop readout must never outlive the plate it was solved on

  plate.resultInputRevision.reset(); plate.loopResultInputRevision.reset();
  plate.lastCompletedResult.reset(); plate.lastCompletedProvenance.reset();
  plate.lastCompletedInputRevision.reset(); plate.lastCompletedLoopResult.reset();
  plate.lastCompletedLoopInputRevision.reset();
  plateBackendJob = PlateBackendJobModel{}; activePlateBackendToken_.reset();
  plate.preparing=false;plate.preparationReport.reset();plate.preparationInputRevision.reset();

  history_->clear();  // replacing the document is an authoritative history boundary (1B)
}

// --------------------------------------------------------------------------------------------
// Document state (E17 1A.1): a value key of what serializeDesign writes, and newDesign.
// --------------------------------------------------------------------------------------------
std::string AppState::documentKey() const {
  ojson amb = ojson::object();
  amb["T"] = ambient.T;
  amb["relHumidity"] = ambient.relHumidity;
  std::string key = "{\"graph\":";
  key += graph_io::graphKey(nodes, edges, /*includePositions=*/true);
  key += ",\"ambient\":";
  key += amb.dump();
  key += ",\"workshop\":";
  key += graph_io::workshopSectionToOjson(WorkshopFileSection{workshop.transforms, workshop.routes}).dump();
  key += ",\"plate\":";
  key += plateDocumentKey(plate).dump();
  key += "}";
  return key;
}

void AppState::markDocumentSaved() {
  savedKey_ = documentKey();
  const std::shared_ptr<const TriangleMesh>& geometry = plate.rawImport ? plate.rawImport : plate.mesh;
  savedHadGeometry_ = static_cast<bool>(geometry);
  savedGeometry_ = geometry;
}

void AppState::markDocumentUnsaved() {
  savedKey_.reset();
  savedGeometry_.reset();
  savedHadGeometry_ = false;
}

bool AppState::documentDirty() const {
  if (!savedKey_) return true;
  // The key names geometry by address. If the saved object is gone its address may have been
  // recycled by a different mesh, so equal strings prove nothing: read dirty.
  if (savedHadGeometry_ && savedGeometry_.expired()) return true;
  return documentKey() != *savedKey_;
}

void AppState::newDesign(PlateCreationPolicy creationPolicy) {
  AppState fresh(creationPolicy);
  nodes = std::move(fresh.nodes);
  edges = std::move(fresh.edges);
  ambient = fresh.ambient;
  workshop = std::move(fresh.workshop);
  // copyPlateAuthoring leaves derived plate state alone: drop the old document's split bodies.
  copyPlateAuthoring(plate, fresh.plate);
  plate.bodies.clear();
  doc_ = std::move(fresh.doc_);
  ++docGeneration_;  // E17 1B.2
  resetForDocumentReplace();
  nodeCounter_ = 1;  // loadDesign only ever raises it; a new design starts over
  markDocumentSaved();
}

}  // namespace cryo::app

