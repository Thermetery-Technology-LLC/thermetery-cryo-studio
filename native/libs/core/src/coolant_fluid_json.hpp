// ============================================================================================
// coolant_fluid_json.hpp — E15/M0 (D-E15-4/11): the ONE parser / writer for a persisted
// CoolantFluidSpec object (`plate.channels.fluid` at M0; `plate.loop.fluid` at M1; the
// --check-coolant-table input). Header-only templates (libs/core/src — reached by cryo_core,
// cryo_app and the app shell through the existing libs/core/src include path).
//
// Key order (the design-file emission order, D-E15-2): kind, name, massFraction?, T0?, rho0?,
// rhoSlope?, cp0?, cpSlope?, k0?, kSlope?, mu0?, muLogSlope?, freezeT?, label?. Every optional
// is written present-IFF set and read present-IFF finite (a string for `label`).
//
// Sanitizer rule (the ihsBlock all-or-nothing rule, D-E15-11): a malformed object ⇒ nullopt —
// `kind` missing/unknown, `name` missing/empty/over-long for kinds (a)–(c), a custom block missing
// any of T0/rho0/cp0/k0/mu0, or any numeric member present but non-finite. The channels block
// otherwise loads; absent ⇒ the shipped Water path byte for byte.
// ============================================================================================
#pragma once

#include <cmath>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

#include "cryo/plate_loop.hpp"  // CoolantFluidSpec

namespace cryo {

template <class Json>
std::optional<CoolantFluidSpec> parseCoolantFluidSpec(const Json& j) {
  if (!j.is_object()) return std::nullopt;
  if (!j.contains("kind") || !j["kind"].is_string()) return std::nullopt;
  CoolantFluidSpec s;
  const std::string kind = j["kind"].template get<std::string>();
  if (kind == "coolprop") s.kind = CoolantFluidKind::CoolProp;
  else if (kind == "incomp") s.kind = CoolantFluidKind::Incomp;
  else if (kind == "library") s.kind = CoolantFluidKind::Library;
  else if (kind == "custom") s.kind = CoolantFluidKind::Custom;
  else return std::nullopt;

  bool ok = true;
  auto num = [&](const char* key) -> std::optional<double> {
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
  };
  if (s.kind != CoolantFluidKind::Custom) {
    if (!j.contains("name") || !j["name"].is_string()) return std::nullopt;
    s.name = j["name"].template get<std::string>();
    if (s.name.empty() || s.name.size() >= 40) return std::nullopt;
  } else {
    s.name = "custom";
    if (j.contains("name") && j["name"].is_string()) {
      const std::string n = j["name"].template get<std::string>();
      if (!n.empty() && n.size() < 40) s.name = n;
    }
  }
  s.massFraction = num("massFraction");
  s.T0 = num("T0");
  s.rho0 = num("rho0");
  s.rhoSlope = num("rhoSlope");
  s.cp0 = num("cp0");
  s.cpSlope = num("cpSlope");
  s.k0 = num("k0");
  s.kSlope = num("kSlope");
  s.mu0 = num("mu0");
  s.muLogSlope = num("muLogSlope");
  s.freezeT = num("freezeT");
  if (!ok) return std::nullopt;
  if (j.contains("label")) {
    if (!j["label"].is_string()) return std::nullopt;
    const std::string l = j["label"].template get<std::string>();
    if (l.size() >= 80) return std::nullopt;
    s.label = l;
  }
  if (s.kind == CoolantFluidKind::Custom &&
      (!s.T0 || !s.rho0 || !s.cp0 || !s.k0 || !s.mu0)) {
    return std::nullopt;
  }
  return s;
}

inline nlohmann::ordered_json coolantFluidSpecToOjson(const CoolantFluidSpec& s) {
  nlohmann::ordered_json j = nlohmann::ordered_json::object();
  j["kind"] = std::string(toString(s.kind));
  j["name"] = s.name;
  auto put = [&j](const char* key, const std::optional<double>& v) {
    if (v.has_value()) j[key] = *v;
  };
  put("massFraction", s.massFraction);
  put("T0", s.T0);
  put("rho0", s.rho0);
  put("rhoSlope", s.rhoSlope);
  put("cp0", s.cp0);
  put("cpSlope", s.cpSlope);
  put("k0", s.k0);
  put("kSlope", s.kSlope);
  put("mu0", s.mu0);
  put("muLogSlope", s.muLogSlope);
  put("freezeT", s.freezeT);
  if (s.label.has_value()) j["label"] = *s.label;
  return j;
}

}  // namespace cryo
