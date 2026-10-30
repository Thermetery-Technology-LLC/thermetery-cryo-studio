// ============================================================================================
// secondary_loop_json.hpp — E15/M1 (D-E15-11): the ONE parser / writer for the persisted
// `plate.loop.{lines, pump, sink}` sub-objects (the coolant_fluid_json.hpp precedent — header-only
// templates in libs/core/src, reached by cryo_app and the app shell through the existing include
// path). `plate.loop.fluid` is coolant_fluid_json.hpp's parseCoolantFluidSpec verbatim.
//
// Key orders (the design-file emission order):
//   lines{supply{length, innerDiameter, bendCount?, totalBendAngle?, heatGain?, uaAmbient?,
//                tAmbient?}, return{...}}
//   pump{kind, mdot?, volumeFlow?, a0?, a1?, a2?, efficiency?, heatToFluid?}
//   sink{kind, supplyT?, UA?, Tsat?}
// Sanitizer rule (the ihsBlock all-or-nothing rule, D-E15-11): ONE malformed member ⇒ THAT
// sub-object absent (nullopt); the loop block otherwise loads. Numbers must be finite; `length`
// ≥ 0, `innerDiameter` > 0, `bendCount` ≥ 0; a line needs `length` AND `innerDiameter`;
// `uaAmbient` needs `tAmbient`; an unknown `kind` string is malformed. Every optional is written
// present-IFF set (`bendCount` present-IFF non-zero).
// ============================================================================================
#pragma once

#include <cmath>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

#include "cryo/plate_loop.hpp"

namespace cryo {

namespace secondary_json_detail {
/// Reads an optional finite number; sets `ok = false` when the key is present but not a finite
/// number (present-and-wrong is malformed, absent is absent).
template <class Json>
std::optional<double> optNum(const Json& j, const char* key, bool& ok) {
  if (!j.contains(key)) return std::nullopt;
  const auto& v = j[key];
  if (!v.is_number()) {
    ok = false;
    return std::nullopt;
  }
  const double x = v.template get<double>();
  if (!std::isfinite(x)) {
    ok = false;
    return std::nullopt;
  }
  return x;
}
}  // namespace secondary_json_detail

template <class Json>
std::optional<SecondaryLineSpec> parseSecondaryLineSpec(const Json& j) {
  using secondary_json_detail::optNum;
  if (!j.is_object()) return std::nullopt;
  bool ok = true;
  SecondaryLineSpec s;
  const std::optional<double> length = optNum(j, "length", ok);
  const std::optional<double> diameter = optNum(j, "innerDiameter", ok);
  const std::optional<double> bends = optNum(j, "bendCount", ok);
  s.line.totalBendAngle = optNum(j, "totalBendAngle", ok);
  s.line.heatGain = optNum(j, "heatGain", ok);
  s.uaAmbient = optNum(j, "uaAmbient", ok);
  s.tAmbient = optNum(j, "tAmbient", ok);
  if (!ok || !length.has_value() || !diameter.has_value()) return std::nullopt;
  if (*length < 0.0 || !(*diameter > 0.0)) return std::nullopt;
  if (bends.has_value() && *bends < 0.0) return std::nullopt;
  if (s.uaAmbient.has_value() && !s.tAmbient.has_value()) return std::nullopt;
  s.line.length = *length;
  s.line.innerDiameter = *diameter;
  s.line.bendCount = bends.value_or(0.0);
  return s;
}

template <class Json>
std::optional<SecondaryLinesSpec> parseSecondaryLinesSpec(const Json& j) {
  if (!j.is_object()) return std::nullopt;
  SecondaryLinesSpec s;
  if (j.contains("supply")) {
    s.supply = parseSecondaryLineSpec(j["supply"]);
    if (!s.supply.has_value()) return std::nullopt;
  }
  if (j.contains("return")) {
    s.ret = parseSecondaryLineSpec(j["return"]);
    if (!s.ret.has_value()) return std::nullopt;
  }
  return s;
}

template <class Json>
std::optional<PumpSpec> parsePumpSpec(const Json& j) {
  using secondary_json_detail::optNum;
  if (!j.is_object()) return std::nullopt;
  if (!j.contains("kind") || !j["kind"].is_string()) return std::nullopt;
  PumpSpec p;
  const std::string kind = j["kind"].template get<std::string>();
  if (kind == "fixedFlow") {
    p.kind = PumpKind::FixedFlow;
  } else if (kind == "curve") {
    p.kind = PumpKind::Curve;
  } else {
    return std::nullopt;
  }
  bool ok = true;
  p.mdot = optNum(j, "mdot", ok);
  p.volumeFlow = optNum(j, "volumeFlow", ok);
  p.a0 = optNum(j, "a0", ok);
  p.a1 = optNum(j, "a1", ok);
  p.a2 = optNum(j, "a2", ok);
  p.efficiency = optNum(j, "efficiency", ok);
  if (!ok) return std::nullopt;
  if (j.contains("heatToFluid")) {
    if (!j["heatToFluid"].is_boolean()) return std::nullopt;
    p.heatToFluid = j["heatToFluid"].template get<bool>();
  }
  return p;
}

template <class Json>
std::optional<SinkSpec> parseSinkSpec(const Json& j) {
  using secondary_json_detail::optNum;
  if (!j.is_object()) return std::nullopt;
  if (!j.contains("kind") || !j["kind"].is_string()) return std::nullopt;
  SinkSpec s;
  const std::string kind = j["kind"].template get<std::string>();
  if (kind == "setpoint") {
    s.kind = SinkKind::Setpoint;
  } else if (kind == "evaporatorUA") {
    s.kind = SinkKind::EvaporatorUA;
  } else if (kind == "fromCycle") {
    s.kind = SinkKind::FromCycle;
  } else {
    return std::nullopt;
  }
  bool ok = true;
  s.supplyT = optNum(j, "supplyT", ok);
  s.UA = optNum(j, "UA", ok);
  s.Tsat = optNum(j, "Tsat", ok);
  if (!ok) return std::nullopt;
  return s;
}

inline nlohmann::ordered_json secondaryLineSpecToOjson(const SecondaryLineSpec& s) {
  nlohmann::ordered_json j = nlohmann::ordered_json::object();
  j["length"] = s.line.length;
  j["innerDiameter"] = s.line.innerDiameter;
  if (s.line.bendCount != 0.0) j["bendCount"] = s.line.bendCount;
  if (s.line.totalBendAngle.has_value()) j["totalBendAngle"] = *s.line.totalBendAngle;
  if (s.line.heatGain.has_value()) j["heatGain"] = *s.line.heatGain;
  if (s.uaAmbient.has_value()) j["uaAmbient"] = *s.uaAmbient;
  if (s.tAmbient.has_value()) j["tAmbient"] = *s.tAmbient;
  return j;
}

inline nlohmann::ordered_json secondaryLinesSpecToOjson(const SecondaryLinesSpec& s) {
  nlohmann::ordered_json j = nlohmann::ordered_json::object();
  if (s.supply.has_value()) j["supply"] = secondaryLineSpecToOjson(*s.supply);
  if (s.ret.has_value()) j["return"] = secondaryLineSpecToOjson(*s.ret);
  return j;
}

inline nlohmann::ordered_json pumpSpecToOjson(const PumpSpec& p) {
  nlohmann::ordered_json j = nlohmann::ordered_json::object();
  j["kind"] = std::string(toString(p.kind));
  auto put = [&j](const char* key, const std::optional<double>& v) {
    if (v.has_value()) j[key] = *v;
  };
  put("mdot", p.mdot);
  put("volumeFlow", p.volumeFlow);
  put("a0", p.a0);
  put("a1", p.a1);
  put("a2", p.a2);
  put("efficiency", p.efficiency);
  if (p.heatToFluid.has_value()) j["heatToFluid"] = *p.heatToFluid;
  return j;
}

inline nlohmann::ordered_json sinkSpecToOjson(const SinkSpec& s) {
  nlohmann::ordered_json j = nlohmann::ordered_json::object();
  j["kind"] = std::string(toString(s.kind));
  if (s.supplyT.has_value()) j["supplyT"] = *s.supplyT;
  if (s.UA.has_value()) j["UA"] = *s.UA;
  if (s.Tsat.has_value()) j["Tsat"] = *s.Tsat;
  return j;
}

}  // namespace cryo
