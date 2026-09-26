// ============================================================================================
// body_material.cpp — E13/P2 (D-E13-18) per-body material catalog. See body_material.hpp.
// ============================================================================================
#include "cryo/app/body_material.hpp"

#include <cstddef>

#include "cryo/app/plate_material.hpp"

namespace cryo::app {

namespace {

// Silicon's catalog row. The NAME is lowercase on purpose: it is the byte the P1 fixture
// (plate-e13-two-dies-p1.design.json) carries, and picking the preset must re-serialize it.
constexpr const char* kSiliconName = "silicon";
constexpr double kSiliconK = 150.0;

char lowerAscii(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

}  // namespace

bool iequals(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (lowerAscii(a[i]) != lowerAscii(b[i])) return false;
  }
  return true;
}

const char* bodyMaterialLabel(BodyMaterialKind kind) {
  // U+2014 EM DASH, U+00B7 MIDDLE DOT and U+2026 HORIZONTAL ELLIPSIS as explicit UTF-8 bytes
  // (the results_panel_model.cpp idiom — the literals must not depend on the host source
  // encoding).
  switch (kind) {
    case BodyMaterialKind::Inherit: return "Inherit plate material";
    case BodyMaterialKind::Copper: return "Copper \xE2\x80\x94 k = 390 W/(m\xC2\xB7K)";
    case BodyMaterialKind::Aluminum: return "Aluminum 6061 \xE2\x80\x94 k = 167 W/(m\xC2\xB7K)";
    case BodyMaterialKind::Silicon: return "Silicon \xE2\x80\x94 k = 150 W/(m\xC2\xB7K)";
    case BodyMaterialKind::Custom: return "Custom\xE2\x80\xA6";
  }
  return "Custom\xE2\x80\xA6";
}

BodyMaterialKind bodyMaterialKind(const std::optional<cryo::PlateMaterial>& material) {
  if (!material.has_value()) return BodyMaterialKind::Inherit;
  // Silicon first: it is the one arm the plate catalog does not know about.
  if (iequals(material->name, kSiliconName) && material->k == kSiliconK)
    return BodyMaterialKind::Silicon;
  switch (plateMaterialKind(*material)) {
    case PlateMaterialKind::Copper: return BodyMaterialKind::Copper;
    case PlateMaterialKind::Aluminum: return BodyMaterialKind::Aluminum;
    case PlateMaterialKind::Custom: return BodyMaterialKind::Custom;
  }
  return BodyMaterialKind::Custom;
}

std::optional<cryo::PlateMaterial> bodyMaterialForKind(BodyMaterialKind kind, double currentK) {
  switch (kind) {
    case BodyMaterialKind::Inherit: return std::nullopt;  // absent ⇒ the body solves at plate k
    case BodyMaterialKind::Copper:
      return plateMaterialForKind(PlateMaterialKind::Copper, currentK);
    case BodyMaterialKind::Aluminum:
      return plateMaterialForKind(PlateMaterialKind::Aluminum, currentK);
    case BodyMaterialKind::Silicon:
      // NOT through plateMaterialForKind: the fixture bytes carry name + k only.
      return cryo::PlateMaterial{kSiliconName, kSiliconK};
    case BodyMaterialKind::Custom:
      return plateMaterialForKind(PlateMaterialKind::Custom, currentK);
  }
  return std::nullopt;
}

}  // namespace cryo::app
