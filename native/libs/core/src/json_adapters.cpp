// ============================================================================================
// json_adapters.cpp — nlohmann to_json/from_json for cryo/types.hpp (N1.1). See the header for
// the binding conventions; the notable rules implemented here:
//   - absent optional  <-> key absent (writeOpt / readOpt: never emit null for absent)
//   - nullable scalar  <-> key present with null (writeNullable / readNullable)
//   - result f64 arrays <-> null encodes NaN (writeF64ArrayNaN / readF64ArrayNaN)
//   - mediumFlowCapacity <-> "Infinity" string (readWKcap / writeWKcap, key-scoped)
//   - enums via toString()/parseX() with unknown-string-throws parsers
// ============================================================================================
#include "json_adapters.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>

namespace cryo {

using nlohmann::json;

namespace {

// --- optional (absent) helpers: emit/read a key only when the value is present --------------
template <typename T>
void writeOpt(json& j, const char* key, const std::optional<T>& v) {
  if (v.has_value()) j[key] = *v;
}
template <typename T>
void readOpt(const json& j, const char* key, std::optional<T>& v) {
  auto it = j.find(key);
  if (it != j.end() && !it->is_null()) v = it->get<T>();
  else v.reset();
}

// --- nullable-scalar helpers: key present, null <-> nullopt ---------------------------------
void writeNullableD(json& j, const char* key, const std::optional<double>& v) {
  if (v.has_value()) j[key] = *v;
  else j[key] = nullptr;
}
void readNullableD(const json& j, const char* key, std::optional<double>& v) {
  auto it = j.find(key);
  if (it == j.end() || it->is_null()) v.reset();
  else v = it->get<double>();
}

// --- result f64 arrays: null encodes NaN ----------------------------------------------------
json writeF64ArrayNaN(const std::vector<double>& a) {
  json arr = json::array();
  for (double x : a) {
    if (std::isnan(x)) arr.push_back(nullptr);
    else arr.push_back(x);
  }
  return arr;
}
void readF64ArrayNaN(const json& j, const char* key, std::vector<double>& out) {
  out.clear();
  auto it = j.find(key);
  if (it == j.end() || !it->is_array()) return;
  out.reserve(it->size());
  for (const auto& e : *it) {
    if (e.is_null()) out.push_back(std::numeric_limits<double>::quiet_NaN());
    else out.push_back(e.get<double>());
  }
}

// --- mediumFlowCapacity: +Infinity <-> the string "Infinity" (key-scoped) -------------------
double readWKcap(const json& j) {
  if (j.is_string()) {
    if (j.get<std::string>() == "Infinity") return std::numeric_limits<double>::infinity();
    throw std::runtime_error("mediumFlowCapacity string must be \"Infinity\"");
  }
  return j.get<double>();
}
json writeWKcap(double v) {
  if (std::isinf(v) && v > 0) return json("Infinity");
  return json(v);
}

}  // namespace

// ============================================================================================
// enum parsers
// ============================================================================================
WarningSeverity parseWarningSeverity(const std::string& s) {
  if (s == "info") return WarningSeverity::Info;
  if (s == "warning") return WarningSeverity::Warning;
  if (s == "critical") return WarningSeverity::Critical;
  throw std::runtime_error("unknown WarningSeverity: " + s);
}
AccuracyClass parseAccuracyClass(const std::string& s) {
  if (s == "exact") return AccuracyClass::Exact;
  if (s == "discretization") return AccuracyClass::Discretization;
  if (s == "correlation20") return AccuracyClass::Correlation20;
  if (s == "correlation30") return AccuracyClass::Correlation30;
  throw std::runtime_error("unknown AccuracyClass: " + s);
}
AuditLevel parseAuditLevel(const std::string& s) {
  if (s == "outerCHT") return AuditLevel::OuterCHT;
  if (s == "flowSplit") return AuditLevel::FlowSplit;
  if (s == "channelMarch") return AuditLevel::ChannelMarch;
  if (s == "wallFlux") return AuditLevel::WallFlux;
  if (s == "cg") return AuditLevel::Cg;
  throw std::runtime_error("unknown AuditLevel: " + s);
}
Backend parseBackend(const std::string& s) {
  if (s == "wasm-cpu") return Backend::WasmCpu;
  if (s == "webgpu-preview") return Backend::WebGpuPreview;
  if (s == "native") return Backend::Native;
  throw std::runtime_error("unknown Backend: " + s);
}
ChargeSegment parseChargeSegment(const std::string& s) {
  if (s == "suctionLine") return ChargeSegment::SuctionLine;
  if (s == "dischargeLine") return ChargeSegment::DischargeLine;
  if (s == "liquidLine") return ChargeSegment::LiquidLine;
  if (s == "twoPhaseLine") return ChargeSegment::TwoPhaseLine;
  if (s == "condenser") return ChargeSegment::Condenser;
  if (s == "evaporator") return ChargeSegment::Evaporator;
  throw std::runtime_error("unknown ChargeSegment: " + s);
}
SystemKind parseSystemKind(const std::string& s) {
  if (s == "single") return SystemKind::Single;
  if (s == "cascade") return SystemKind::Cascade;
  throw std::runtime_error("unknown SystemKind: " + s);
}
WettedMode parseWettedMode(const std::string& s) {
  if (s == "internalChannels") return WettedMode::InternalChannels;
  if (s == "allExceptBase") return WettedMode::AllExceptBase;
  if (s == "floodedPool") return WettedMode::FloodedPool;  // design v5 (E4/P1)
  if (s == "bath") return WettedMode::Bath;                // E7α (D-E7-1)
  throw std::runtime_error("unknown WettedMode: " + s);
}
BoilingCorrelation parseBoilingCorrelation(const std::string& s) {
  if (s == "gungorWinterton") return BoilingCorrelation::GungorWinterton;
  if (s == "kandlikar") return BoilingCorrelation::Kandlikar;
  throw std::runtime_error("unknown BoilingCorrelation: " + s);
}
ChannelPhase parseChannelPhase(const std::string& s) {
  if (s == "twoPhase") return ChannelPhase::TwoPhase;
  if (s == "singlePhase") return ChannelPhase::SinglePhase;
  if (s == "supercritical") return ChannelPhase::Supercritical;  // E7ζ (D-E7-25)
  throw std::runtime_error("unknown ChannelPhase: " + s);
}

// ============================================================================================
// warnings / provenance
// ============================================================================================
void to_json(json& j, const SimWarning& v) {
  j = json{{"code", v.code}, {"severity", toString(v.severity)}, {"message", v.message}};
}
void from_json(const json& j, SimWarning& v) {
  v.code = j.at("code").get<std::string>();
  v.severity = parseWarningSeverity(j.at("severity").get<std::string>());
  v.message = j.value("message", std::string{});
}

void to_json(json& j, const SolveAudit& v) {
  j = json{{"level", toString(v.level)},
           {"iterations", v.iterations},
           {"cap", v.cap},
           {"residual", v.residual},
           {"converged", v.converged}};
}
void from_json(const json& j, SolveAudit& v) {
  v.level = parseAuditLevel(j.at("level").get<std::string>());
  v.iterations = j.value("iterations", 0);
  v.cap = j.value("cap", 0);
  v.residual = j.value("residual", 0.0);
  v.converged = j.value("converged", false);
}

void to_json(json& j, const ResultProvenance& v) {
  j = json{{"backend", toString(v.backend)},
           {"precision", v.precisionF64 ? "f64" : "f32"},
           {"deterministic", v.deterministicByte ? "byte" : "device-stable"},
           {"engineVersion", v.engineVersion},
           {"audits", v.audits}};
  writeOpt(j, "tecEngineVersion", v.tecEngineVersion);  // E7γ — absent ⇒ key absent
  writeOpt(j, "ihsEngineVersion", v.ihsEngineVersion);  // E8α — absent ⇒ key absent
  // E18 2D — absent ⇒ key absent (Adaptive single-phase channels only).
  writeOpt(j, "channelsEngineVersion", v.channelsEngineVersion);
}
void from_json(const json& j, ResultProvenance& v) {
  v.backend = parseBackend(j.at("backend").get<std::string>());
  v.precisionF64 = j.value("precision", std::string{"f64"}) == "f64";
  v.deterministicByte = j.value("deterministic", std::string{"byte"}) == "byte";
  v.engineVersion = j.value("engineVersion", std::string{});
  readOpt(j, "tecEngineVersion", v.tecEngineVersion);  // E7γ
  readOpt(j, "ihsEngineVersion", v.ihsEngineVersion);  // E8α
  readOpt(j, "channelsEngineVersion", v.channelsEngineVersion);  // E18 2D
  v.audits = j.value("audits", std::vector<SolveAudit>{});
}

// ============================================================================================
// cycle: state points / components
// ============================================================================================
void to_json(json& j, const StatePoint& v) {
  j = json{{"id", v.id}, {"label", v.label}, {"P", v.P}, {"T", v.T},
           {"h", v.h},   {"s", v.s},         {"rho", v.rho}};
  writeNullableD(j, "quality", v.quality);
}
void from_json(const json& j, StatePoint& v) {
  v.id = j.value("id", std::string{});
  v.label = j.value("label", std::string{});
  v.P = j.value("P", 0.0);
  v.T = j.value("T", 0.0);
  v.h = j.value("h", 0.0);
  v.s = j.value("s", 0.0);
  v.rho = j.value("rho", 0.0);
  readNullableD(j, "quality", v.quality);
}

void to_json(json& j, const CompressorParams& v) {
  j = json{{"displacement", v.displacement},
           {"speed", v.speed},
           {"etaVolumetric", v.etaVolumetric},
           {"etaIsentropic", v.etaIsentropic},
           {"heatLossFraction", v.heatLossFraction}};
  writeOpt(j, "etaVolSlope", v.etaVolSlope);
}
void from_json(const json& j, CompressorParams& v) {
  v.displacement = j.value("displacement", 0.0);
  v.speed = j.value("speed", 0.0);
  v.etaVolumetric = j.value("etaVolumetric", 0.0);
  readOpt(j, "etaVolSlope", v.etaVolSlope);
  v.etaIsentropic = j.value("etaIsentropic", 0.0);
  v.heatLossFraction = j.value("heatLossFraction", 0.0);
}

void to_json(json& j, const CondenserParams& v) {
  j = json{{"UA", v.UA},
           {"mediumInletT", v.mediumInletT},
           {"mediumFlowCapacity", writeWKcap(v.mediumFlowCapacity)},
           {"subcooling", v.subcooling}};
}
void from_json(const json& j, CondenserParams& v) {
  v.UA = j.value("UA", 0.0);
  v.mediumInletT = j.value("mediumInletT", 0.0);
  v.mediumFlowCapacity = j.contains("mediumFlowCapacity") ? readWKcap(j.at("mediumFlowCapacity")) : 0.0;
  v.subcooling = j.value("subcooling", 0.0);
}

void to_json(json& j, const EvaporatorThermal& v) {
  j = json{{"mode", "thermal"},
           {"UA", v.UA},
           {"mediumInletT", v.mediumInletT},
           {"mediumFlowCapacity", writeWKcap(v.mediumFlowCapacity)}};
}
void from_json(const json& j, EvaporatorThermal& v) {
  v.UA = j.value("UA", 0.0);
  v.mediumInletT = j.value("mediumInletT", 0.0);
  v.mediumFlowCapacity = j.contains("mediumFlowCapacity") ? readWKcap(j.at("mediumFlowCapacity")) : 0.0;
}

void to_json(json& j, const EvaporatorImposedLoad& v) {
  j = json{{"mode", "imposedLoad"}, {"Q", v.Q}};
  writeOpt(j, "flooded", v.flooded);  // E4/P4, iff set (compile sets iff true)
}
void from_json(const json& j, EvaporatorImposedLoad& v) {
  v.Q = j.value("Q", 0.0);
  readOpt(j, "flooded", v.flooded);  // E4/P4
}

void to_json(json& j, const EvaporatorSpec& v) {
  if (std::holds_alternative<EvaporatorThermal>(v)) j = std::get<EvaporatorThermal>(v);
  else j = std::get<EvaporatorImposedLoad>(v);
}
void from_json(const json& j, EvaporatorSpec& v) {
  const std::string mode = j.at("mode").get<std::string>();
  if (mode == "thermal") v = j.get<EvaporatorThermal>();
  else if (mode == "imposedLoad") v = j.get<EvaporatorImposedLoad>();
  else throw std::runtime_error("unknown EvaporatorSpec mode: " + mode);
}

void to_json(json& j, const ExpansionTxv& v) {
  j = json{{"kind", "txv"}, {"superheat", v.superheat}};
}
void from_json(const json& j, ExpansionTxv& v) {
  v.superheat = j.value("superheat", 0.0);
}
void to_json(json& j, const ExpansionCapTube& v) {
  j = json{{"kind", "captube"}, {"diameter", v.diameter}, {"length", v.length}};
  writeOpt(j, "lengthHX", v.lengthHX);  // native-only — absent ⇒ key absent
}
void from_json(const json& j, ExpansionCapTube& v) {
  v.diameter = j.value("diameter", 0.0);
  v.length = j.value("length", 0.0);
  readOpt(j, "lengthHX", v.lengthHX);
}
void to_json(json& j, const ExpansionSpec& v) {
  if (std::holds_alternative<ExpansionTxv>(v)) j = std::get<ExpansionTxv>(v);
  else j = std::get<ExpansionCapTube>(v);
}
void from_json(const json& j, ExpansionSpec& v) {
  const std::string kind = j.at("kind").get<std::string>();
  if (kind == "txv") v = j.get<ExpansionTxv>();
  else if (kind == "captube") v = j.get<ExpansionCapTube>();
  else throw std::runtime_error("unknown ExpansionSpec kind: " + kind);
}

// ============================================================================================
// refrigerant lines
// ============================================================================================
void to_json(json& j, const LineSegment& v) {
  j = json{{"length", v.length}, {"innerDiameter", v.innerDiameter}, {"bendCount", v.bendCount}};
  writeOpt(j, "totalBendAngle", v.totalBendAngle);
  writeOpt(j, "heatGain", v.heatGain);
}
void from_json(const json& j, LineSegment& v) {
  v.length = j.value("length", 0.0);
  v.innerDiameter = j.value("innerDiameter", 0.0);
  v.bendCount = j.value("bendCount", 0.0);
  readOpt(j, "totalBendAngle", v.totalBendAngle);
  readOpt(j, "heatGain", v.heatGain);
}

void to_json(json& j, const LineSpec& v) {
  j = json{{"length", v.length}, {"innerDiameter", v.innerDiameter}, {"bendCount", v.bendCount}};
  writeOpt(j, "totalBendAngle", v.totalBendAngle);
  writeOpt(j, "heatGain", v.heatGain);
  writeOpt(j, "segments", v.segments);
}
void from_json(const json& j, LineSpec& v) {
  v.length = j.value("length", 0.0);
  v.innerDiameter = j.value("innerDiameter", 0.0);
  v.bendCount = j.value("bendCount", 0.0);
  readOpt(j, "totalBendAngle", v.totalBendAngle);
  readOpt(j, "heatGain", v.heatGain);
  readOpt(j, "segments", v.segments);
}

void to_json(json& j, const LoopLines& v) {
  j = json::object();
  writeOpt(j, "suction", v.suction);
  writeOpt(j, "discharge", v.discharge);
  writeOpt(j, "liquid", v.liquid);
  writeOpt(j, "twoPhase", v.twoPhase);
}
void from_json(const json& j, LoopLines& v) {
  readOpt(j, "suction", v.suction);
  readOpt(j, "discharge", v.discharge);
  readOpt(j, "liquid", v.liquid);
  readOpt(j, "twoPhase", v.twoPhase);
}

void to_json(json& j, const ComponentVolumes& v) {
  j = json::object();
  writeOpt(j, "condenser", v.condenser);
  writeOpt(j, "evaporator", v.evaporator);
}
void from_json(const json& j, ComponentVolumes& v) {
  readOpt(j, "condenser", v.condenser);
  readOpt(j, "evaporator", v.evaporator);
}

void to_json(json& j, const LineProfilePoint& v) {
  j = json{{"s", v.s}, {"P", v.P}, {"h", v.h}, {"rho", v.rho}};
  writeNullableD(j, "x", v.x);
}
void from_json(const json& j, LineProfilePoint& v) {
  v.s = j.value("s", 0.0);
  v.P = j.value("P", 0.0);
  v.h = j.value("h", 0.0);
  v.rho = j.value("rho", 0.0);
  readNullableD(j, "x", v.x);
}

void to_json(json& j, const LineDrops::Profiles& v) {
  j = json::object();
  writeOpt(j, "suction", v.suction);
  writeOpt(j, "discharge", v.discharge);
  writeOpt(j, "liquid", v.liquid);
  writeOpt(j, "twoPhase", v.twoPhase);
}
void from_json(const json& j, LineDrops::Profiles& v) {
  readOpt(j, "suction", v.suction);
  readOpt(j, "discharge", v.discharge);
  readOpt(j, "liquid", v.liquid);
  readOpt(j, "twoPhase", v.twoPhase);
}

void to_json(json& j, const LineDrops& v) {
  j = json{{"suction", v.suction},
           {"discharge", v.discharge},
           {"liquid", v.liquid},
           {"twoPhase", v.twoPhase}};
  writeOpt(j, "profiles", v.profiles);
}
void from_json(const json& j, LineDrops& v) {
  v.suction = j.value("suction", 0.0);
  v.discharge = j.value("discharge", 0.0);
  v.liquid = j.value("liquid", 0.0);
  v.twoPhase = j.value("twoPhase", 0.0);
  readOpt(j, "profiles", v.profiles);
}

void to_json(json& j, const ChargeItem::SubSegment& v) {
  j = json{{"length", v.length}, {"volume", v.volume}, {"meanDensity", v.meanDensity},
           {"mass", v.mass}};
}
void from_json(const json& j, ChargeItem::SubSegment& v) {
  v.length = j.value("length", 0.0);
  v.volume = j.value("volume", 0.0);
  v.meanDensity = j.value("meanDensity", 0.0);
  v.mass = j.value("mass", 0.0);
}

void to_json(json& j, const ChargeItem& v) {
  j = json{{"segment", toString(v.segment)},
           {"volume", v.volume},
           {"meanDensity", v.meanDensity},
           {"mass", v.mass}};
  writeOpt(j, "model", v.model);
  writeOpt(j, "segments", v.segments);
}
void from_json(const json& j, ChargeItem& v) {
  v.segment = parseChargeSegment(j.at("segment").get<std::string>());
  v.volume = j.value("volume", 0.0);
  v.meanDensity = j.value("meanDensity", 0.0);
  v.mass = j.value("mass", 0.0);
  readOpt(j, "model", v.model);
  readOpt(j, "segments", v.segments);
}

// ============================================================================================
// loop / system spec
// ============================================================================================
void to_json(json& j, const CascadeHXSpec& v) { j = json{{"UA", v.UA}}; }
void from_json(const json& j, CascadeHXSpec& v) { v.UA = j.value("UA", 0.0); }

void to_json(json& j, const AmbientConditions& v) {
  j = json{{"T", v.T}};
  writeOpt(j, "relHumidity", v.relHumidity);
}
void from_json(const json& j, AmbientConditions& v) {
  v.T = j.value("T", 0.0);
  readOpt(j, "relHumidity", v.relHumidity);
}

void to_json(json& j, const LoopSpec& v) {
  j = json{{"id", v.id}, {"refrigerant", v.refrigerant}, {"compressor", v.compressor},
           {"expansion", v.expansion}};
  writeOpt(j, "condenser", v.condenser);
  writeOpt(j, "evaporator", v.evaporator);
  writeOpt(j, "cascadeSubcooling", v.cascadeSubcooling);
  writeOpt(j, "lines", v.lines);
  writeOpt(j, "volumes", v.volumes);
  writeOpt(j, "refrigerantCharge", v.refrigerantCharge);  // E4/P3 M2, kg
  writeOpt(j, "evapDP", v.evapDP);
}
void from_json(const json& j, LoopSpec& v) {
  v.id = j.value("id", std::string{});
  v.refrigerant = j.value("refrigerant", std::string{});
  v.compressor = j.at("compressor").get<CompressorParams>();
  readOpt(j, "condenser", v.condenser);
  readOpt(j, "evaporator", v.evaporator);
  if (j.contains("expansion")) v.expansion = j.at("expansion").get<ExpansionSpec>();
  else v.expansion = ExpansionTxv{};
  readOpt(j, "cascadeSubcooling", v.cascadeSubcooling);
  readOpt(j, "lines", v.lines);
  readOpt(j, "volumes", v.volumes);
  readOpt(j, "refrigerantCharge", v.refrigerantCharge);  // E4/P3 M2, kg
  readOpt(j, "evapDP", v.evapDP);
}

void to_json(json& j, const SystemSpec& v) {
  j = json{{"kind", toString(v.kind)}, {"loops", v.loops}};
  writeOpt(j, "cascadeHX", v.cascadeHX);
  writeOpt(j, "ambient", v.ambient);
}
void from_json(const json& j, SystemSpec& v) {
  v.kind = parseSystemKind(j.value("kind", std::string{"single"}));
  v.loops = j.value("loops", std::vector<LoopSpec>{});
  readOpt(j, "cascadeHX", v.cascadeHX);
  readOpt(j, "ambient", v.ambient);
}

// ============================================================================================
// cycle: results
// ============================================================================================
void to_json(json& j, const LoopResult::Charge& v) {
  j = json{{"total", v.total}, {"items", v.items}};
}
void from_json(const json& j, LoopResult::Charge& v) {
  v.total = j.value("total", 0.0);
  v.items = j.value("items", std::vector<ChargeItem>{});
}

void to_json(json& j, const LoopResult& v) {
  j = json{{"loopId", v.loopId},
           {"refrigerant", v.refrigerant},
           {"Pe", v.Pe},
           {"Pc", v.Pc},
           {"Te", v.Te},
           {"Tc", v.Tc},
           {"massFlow", v.massFlow},
           {"Qevap", v.Qevap},
           {"Qcond", v.Qcond},
           {"Wcomp", v.Wcomp},
           {"COP", v.COP},
           {"pressureRatio", v.pressureRatio},
           {"dischargeT", v.dischargeT},
           {"suctionSuperheat", v.suctionSuperheat},
           {"subcooling", v.subcooling},
           {"statePoints", v.statePoints},
           {"warnings", v.warnings}};
  writeOpt(j, "lineDrops", v.lineDrops);
  writeOpt(j, "charge", v.charge);
  writeOpt(j, "P1", v.P1);
  writeOpt(j, "P2", v.P2);
  writeOpt(j, "TevapOut", v.TevapOut);
  writeOpt(j, "qSuctionHX", v.qSuctionHX);
}
void from_json(const json& j, LoopResult& v) {
  v.loopId = j.value("loopId", std::string{});
  v.refrigerant = j.value("refrigerant", std::string{});
  v.Pe = j.value("Pe", 0.0);
  v.Pc = j.value("Pc", 0.0);
  v.Te = j.value("Te", 0.0);
  v.Tc = j.value("Tc", 0.0);
  v.massFlow = j.value("massFlow", 0.0);
  v.Qevap = j.value("Qevap", 0.0);
  v.Qcond = j.value("Qcond", 0.0);
  v.Wcomp = j.value("Wcomp", 0.0);
  v.COP = j.value("COP", 0.0);
  v.pressureRatio = j.value("pressureRatio", 0.0);
  v.dischargeT = j.value("dischargeT", 0.0);
  v.suctionSuperheat = j.value("suctionSuperheat", 0.0);
  v.subcooling = j.value("subcooling", 0.0);
  v.statePoints = j.value("statePoints", std::vector<StatePoint>{});
  v.warnings = j.value("warnings", std::vector<SimWarning>{});
  readOpt(j, "lineDrops", v.lineDrops);
  readOpt(j, "charge", v.charge);
  readOpt(j, "P1", v.P1);
  readOpt(j, "P2", v.P2);
  readOpt(j, "TevapOut", v.TevapOut);
  readOpt(j, "qSuctionHX", v.qSuctionHX);
}

void to_json(json& j, const SystemResult::AmbientEcho& v) {
  j = json{{"T", v.T}};
  writeOpt(j, "relHumidity", v.relHumidity);
  writeOpt(j, "dewPoint", v.dewPoint);
}
void from_json(const json& j, SystemResult::AmbientEcho& v) {
  v.T = j.value("T", 0.0);
  readOpt(j, "relHumidity", v.relHumidity);
  readOpt(j, "dewPoint", v.dewPoint);
}

void to_json(json& j, const SystemResult& v) {
  j = json{{"ok", v.ok},
           {"loops", v.loops},
           {"netCapacity", v.netCapacity},
           {"systemCOP", v.systemCOP},
           {"iterations", v.iterations},
           {"residual", v.residual},
           {"warnings", v.warnings}};
  writeOpt(j, "cascadeQ", v.cascadeQ);
  writeOpt(j, "error", v.error);
  writeOpt(j, "ambient", v.ambient);
}
void from_json(const json& j, SystemResult& v) {
  v.ok = j.value("ok", false);
  v.loops = j.value("loops", std::vector<LoopResult>{});
  v.netCapacity = j.value("netCapacity", 0.0);
  v.systemCOP = j.value("systemCOP", 0.0);
  readOpt(j, "cascadeQ", v.cascadeQ);
  v.iterations = j.value("iterations", 0);
  v.residual = j.value("residual", 0.0);
  v.warnings = j.value("warnings", std::vector<SimWarning>{});
  readOpt(j, "error", v.error);
  readOpt(j, "ambient", v.ambient);
}

// ============================================================================================
// plate / channels: inputs
// ============================================================================================
// E7γ (D-E7-11): TEC datasheet maxima + drive. Nested inside HeatSourceRect.tec; `modules` is the
// only optional field (absent ⇒ key absent ⇒ default 1 in the engine). Mirror of the TS shape.
void to_json(json& j, const TecStageSpec& v) {
  j = json{{"qMax", v.qMax}, {"dtMax", v.dtMax}, {"iMax", v.iMax},
           {"vMax", v.vMax}, {"thRef", v.thRef}, {"current", v.current}};
  writeOpt(j, "modules", v.modules);
}
void from_json(const json& j, TecStageSpec& v) {
  v.qMax = j.value("qMax", 0.0);
  v.dtMax = j.value("dtMax", 0.0);
  v.iMax = j.value("iMax", 0.0);
  v.vMax = j.value("vMax", 0.0);
  v.thRef = j.value("thRef", 0.0);
  v.current = j.value("current", 0.0);
  readOpt(j, "modules", v.modules);
}
void to_json(json& j, const HeatSourceRect& v) {
  j = json{{"x", v.x}, {"y", v.y}, {"w", v.w}, {"d", v.d}, {"power", v.power}};
  writeOpt(j, "label", v.label);
  writeOpt(j, "contactResistance", v.contactResistance);  // E5/α — absent ⇒ key absent
  writeOpt(j, "tec", v.tec);  // E7γ — nested TecStageSpec, absent ⇒ key absent
  writeOpt(j, "tim1R", v.tim1R);  // E8/α — split TIMs, absent ⇒ key absent
  writeOpt(j, "tim2R", v.tim2R);  // E8/α
  // E14 (D-E14-6): the face this load enters through, as the shipped "-x".."+z" spelling.
  // Present-IFF-set — an untagged rect emits no key, so every pre-E14 design round-trips
  // byte-identically. The web preserves the key for free through sanitizeLoadMap's spread
  // (designValidation.ts:79) and REFUSES to execute it (D-E14-20).
  if (v.face.has_value()) j["face"] = std::string(toString(*v.face));
}
void from_json(const json& j, HeatSourceRect& v) {
  v.x = j.value("x", 0.0);
  v.y = j.value("y", 0.0);
  v.w = j.value("w", 0.0);
  v.d = j.value("d", 0.0);
  v.power = j.value("power", 0.0);
  readOpt(j, "label", v.label);
  readOpt(j, "contactResistance", v.contactResistance);  // E5/α
  readOpt(j, "tec", v.tec);  // E7γ
  readOpt(j, "tim1R", v.tim1R);  // E8/α
  readOpt(j, "tim2R", v.tim2R);  // E8/α
  // E14 (D-E14-6): an unknown / malformed spelling leaves `face` ABSENT — the shipped
  // underside placement — rather than guessing a direction and solving the wrong geometry.
  if (j.contains("face") && j.at("face").is_string()) {
    const std::string f = j.at("face").get<std::string>();
    if (f == "-x") v.face = LoadFaceDir::NegX;
    else if (f == "+x") v.face = LoadFaceDir::PosX;
    else if (f == "-y") v.face = LoadFaceDir::NegY;
    else if (f == "+y") v.face = LoadFaceDir::PosY;
    else if (f == "-z") v.face = LoadFaceDir::NegZ;
    else if (f == "+z") v.face = LoadFaceDir::PosZ;
  }
}
void to_json(json& j, const IhsBlockSpec& v) {  // E8/α (D-E8-1)
  j = json{{"x", v.x}, {"y", v.y}, {"w", v.w}, {"d", v.d}, {"thicknessMm", v.thicknessMm}};
}
void from_json(const json& j, IhsBlockSpec& v) {
  v.x = j.value("x", 0.0);
  v.y = j.value("y", 0.0);
  v.w = j.value("w", 0.0);
  v.d = j.value("d", 0.0);
  v.thicknessMm = j.value("thicknessMm", 0.0);
}
void to_json(json& j, const LoadMap& v) { j = json{{"sources", v.sources}}; }
void from_json(const json& j, LoadMap& v) {
  v.sources = j.value("sources", std::vector<HeatSourceRect>{});
}
void to_json(json& j, const PlateMaterial& v) {
  j = json{{"name", v.name}, {"k", v.k}};
  writeOpt(j, "density", v.density);  // E9/α (D-E9-6) — absent ⇒ key absent
  writeOpt(j, "cp", v.cp);            // E9/α (D-E9-6)
}
void from_json(const json& j, PlateMaterial& v) {
  v.name = j.value("name", std::string{});
  v.k = j.value("k", 0.0);
  readOpt(j, "density", v.density);  // E9/α (D-E9-6) — null/absent ⇒ nullopt
  readOpt(j, "cp", v.cp);            // E9/α (D-E9-6)
}

void to_json(json& j, const PortBox& v) {
  j = json{{"shape", "box"}, {"min", v.min}, {"max", v.max}};
}
void from_json(const json& j, PortBox& v) {
  v.min = j.at("min").get<std::array<double, 3>>();
  v.max = j.at("max").get<std::array<double, 3>>();
}
void to_json(json& j, const PortSphere& v) {
  j = json{{"shape", "sphere"}, {"center", v.center}, {"radius", v.radius}};
}
void from_json(const json& j, PortSphere& v) {
  v.center = j.at("center").get<std::array<double, 3>>();
  v.radius = j.value("radius", 0.0);
}
void to_json(json& j, const PortRegion& v) {
  if (std::holds_alternative<PortBox>(v)) j = std::get<PortBox>(v);
  else j = std::get<PortSphere>(v);
}
void from_json(const json& j, PortRegion& v) {
  const std::string shape = j.at("shape").get<std::string>();
  if (shape == "box") v = j.get<PortBox>();
  else if (shape == "sphere") v = j.get<PortSphere>();
  else throw std::runtime_error("unknown PortRegion shape: " + shape);
}

void to_json(json& j, const ChannelFlowSpec& v) {
  j = json{{"refrigerant", v.refrigerant},
           {"mdotTotal", v.mdotTotal},
           {"inletPressure", v.inletPressure},
           {"inletEnthalpy", v.inletEnthalpy},
           {"inlet", v.inlet},
           {"outlet", v.outlet}};
  writeOpt(j, "inletQuality", v.inletQuality);
  if (v.correlation.has_value()) j["correlation"] = toString(*v.correlation);
  writeOpt(j, "maxOuterIterations", v.maxOuterIterations);
  if (v.phase.has_value()) j["phase"] = toString(*v.phase);
  writeOpt(j, "inletTemperature", v.inletTemperature);
}
void from_json(const json& j, ChannelFlowSpec& v) {
  v.refrigerant = j.value("refrigerant", std::string{});
  v.mdotTotal = j.value("mdotTotal", 0.0);
  v.inletPressure = j.value("inletPressure", 0.0);
  v.inletEnthalpy = j.value("inletEnthalpy", 0.0);
  readOpt(j, "inletQuality", v.inletQuality);
  v.inlet = j.at("inlet").get<PortRegion>();
  v.outlet = j.at("outlet").get<PortRegion>();
  auto it = j.find("correlation");
  if (it != j.end() && !it->is_null()) v.correlation = parseBoilingCorrelation(it->get<std::string>());
  else v.correlation.reset();
  readOpt(j, "maxOuterIterations", v.maxOuterIterations);
  auto pit = j.find("phase");
  if (pit != j.end() && !pit->is_null()) v.phase = parseChannelPhase(pit->get<std::string>());
  else v.phase.reset();
  readOpt(j, "inletTemperature", v.inletTemperature);
}

// ============================================================================================
// plate / channels: results
// ============================================================================================
void to_json(json& j, const VoxelGridInfo& v) {
  j = json{{"nx", v.nx}, {"ny", v.ny}, {"nz", v.nz}, {"dx", v.dx}, {"origin", v.origin}};
}
void from_json(const json& j, VoxelGridInfo& v) {
  v.nx = j.value("nx", 0);
  v.ny = j.value("ny", 0);
  v.nz = j.value("nz", 0);
  v.dx = j.value("dx", 0.0);
  v.origin = j.value("origin", std::array<double, 3>{});
}

// E18 2D: the single-phase dP split. Found by ADL from writeOpt/readOpt below (ChannelResult
// is its only container, so the pair stays local to this file).
void to_json(json& j, const ChannelDpParts& v) {
  j = json{{"friction", v.friction}, {"ports", v.ports}, {"acceleration", v.acceleration}};
}
void from_json(const json& j, ChannelDpParts& v) {
  v.friction = j.value("friction", 0.0);
  v.ports = j.value("ports", 0.0);
  v.acceleration = j.value("acceleration", 0.0);
}

void to_json(json& j, const ChannelResult& v) {
  j = json{{"id", v.id},
           {"cellCount", v.cellCount},
           {"length", v.length},
           {"volume", v.volume},
           {"avgHydraulicDiameter", v.avgHydraulicDiameter},
           {"mdot", v.mdot},
           {"dP", v.dP},
           {"exitSuperheat", v.exitSuperheat},
           {"dryout", v.dryout},
           {"dryoutMarginK", v.dryoutMarginK},
           {"hMean", v.hMean},
           {"charge", v.charge},
           {"s", writeF64ArrayNaN(v.s)},
           {"h", writeF64ArrayNaN(v.h)},
           {"x", writeF64ArrayNaN(v.x)},
           {"P", writeF64ArrayNaN(v.P)},
           {"Tf", writeF64ArrayNaN(v.Tf)},
           {"qpp", writeF64ArrayNaN(v.qpp)}};
  writeNullableD(j, "exitQuality", v.exitQuality);
  writeNullableD(j, "dryoutS", v.dryoutS);
  if (v.phase.has_value()) j["phase"] = toString(*v.phase);
  writeOpt(j, "dPParts", v.dPParts);  // E18 2D — absent ⇒ key absent (single-phase, unfloored)
}
void from_json(const json& j, ChannelResult& v) {
  v.id = j.value("id", 0);
  v.cellCount = j.value("cellCount", 0);
  v.length = j.value("length", 0.0);
  v.volume = j.value("volume", 0.0);
  v.avgHydraulicDiameter = j.value("avgHydraulicDiameter", 0.0);
  v.mdot = j.value("mdot", 0.0);
  v.dP = j.value("dP", 0.0);
  readNullableD(j, "exitQuality", v.exitQuality);
  v.exitSuperheat = j.value("exitSuperheat", 0.0);
  v.dryout = j.value("dryout", false);
  readNullableD(j, "dryoutS", v.dryoutS);
  v.dryoutMarginK = j.value("dryoutMarginK", 0.0);
  v.hMean = j.value("hMean", 0.0);
  v.charge = j.value("charge", 0.0);
  readF64ArrayNaN(j, "s", v.s);
  readF64ArrayNaN(j, "h", v.h);
  readF64ArrayNaN(j, "x", v.x);
  readF64ArrayNaN(j, "P", v.P);
  readF64ArrayNaN(j, "Tf", v.Tf);
  readF64ArrayNaN(j, "qpp", v.qpp);
  auto pit = j.find("phase");
  if (pit != j.end() && !pit->is_null()) v.phase = parseChannelPhase(pit->get<std::string>());
  else v.phase.reset();
  readOpt(j, "dPParts", v.dPParts);  // E18 2D
}

void to_json(json& j, const PlateChannelsResult& v) {
  j = json{{"channels", v.channels},
           {"nBins", v.nBins},
           {"totalDP", v.totalDP},
           {"mixedExitEnthalpy", v.mixedExitEnthalpy},
           {"mixedExitSuperheat", v.mixedExitSuperheat},
           {"duty", v.duty},
           {"outerIterations", v.outerIterations},
           {"converged", v.converged},
           {"channelId", v.channelId},
           {"sBin", v.sBin}};
  if (v.phase.has_value()) j["phase"] = toString(*v.phase);
  writeOpt(j, "mixedExitTemperature", v.mixedExitTemperature);
}
void from_json(const json& j, PlateChannelsResult& v) {
  v.channels = j.value("channels", std::vector<ChannelResult>{});
  v.nBins = j.value("nBins", 0);
  v.totalDP = j.value("totalDP", 0.0);
  v.mixedExitEnthalpy = j.value("mixedExitEnthalpy", 0.0);
  v.mixedExitSuperheat = j.value("mixedExitSuperheat", 0.0);
  v.duty = j.value("duty", 0.0);
  v.outerIterations = j.value("outerIterations", 0);
  v.converged = j.value("converged", false);
  v.channelId = j.value("channelId", std::vector<int32_t>{});
  v.sBin = j.value("sBin", std::vector<int16_t>{});
  auto pit = j.find("phase");
  if (pit != j.end() && !pit->is_null()) v.phase = parseChannelPhase(pit->get<std::string>());
  else v.phase.reset();
  readOpt(j, "mixedExitTemperature", v.mixedExitTemperature);
}

// ============================================================================================
// E1 saturation table
// ============================================================================================
void to_json(json& j, const SatTable& v) {
  j = json{{"fluid", v.fluid},
           {"Pcrit", v.Pcrit},
           {"Tcrit", v.Tcrit},
           {"molarMass", v.molarMass},
           {"P", v.P},
           {"Tbubble", v.Tbubble},
           {"Tdew", v.Tdew},
           {"hF", v.hF},
           {"hG", v.hG},
           {"rhoF", v.rhoF},
           {"rhoG", v.rhoG},
           {"muF", v.muF},
           {"muG", v.muG},
           {"kF", v.kF},
           {"kG", v.kG},
           {"cpF", v.cpF},
           {"cpG", v.cpG},
           {"sigma", v.sigma}};
  // E8γ (D-E8γ-4, γ-review lens2 NOTE-2): present-IFF-false, matching types.hpp/types.ts —
  // every embedded/serialized table today is Full (flag absent), so this emits no key for them.
  writeOpt(j, "transportValid", v.transportValid);
}
void from_json(const json& j, SatTable& v) {
  v.fluid = j.value("fluid", std::string{});
  v.Pcrit = j.value("Pcrit", 0.0);
  v.Tcrit = j.value("Tcrit", 0.0);
  v.molarMass = j.value("molarMass", 0.0);
  v.P = j.value("P", std::vector<double>{});
  v.Tbubble = j.value("Tbubble", std::vector<double>{});
  v.Tdew = j.value("Tdew", std::vector<double>{});
  v.hF = j.value("hF", std::vector<double>{});
  v.hG = j.value("hG", std::vector<double>{});
  v.rhoF = j.value("rhoF", std::vector<double>{});
  v.rhoG = j.value("rhoG", std::vector<double>{});
  v.muF = j.value("muF", std::vector<double>{});
  v.muG = j.value("muG", std::vector<double>{});
  v.kF = j.value("kF", std::vector<double>{});
  v.kG = j.value("kG", std::vector<double>{});
  v.cpF = j.value("cpF", std::vector<double>{});
  v.cpG = j.value("cpG", std::vector<double>{});
  v.sigma = j.value("sigma", std::vector<double>{});
  readOpt(j, "transportValid", v.transportValid);  // E8γ (D-E8γ-4) — absent ⇔ nullopt
}

}  // namespace cryo
