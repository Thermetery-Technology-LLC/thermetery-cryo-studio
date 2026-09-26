// ============================================================================================
// cryo/app/body_material.hpp — E13/P2 (D-E13-18) per-BODY material catalog.
//
// NATIVE-ONLY (no web twin: `sourceBodies` is preserved raw on the web, never authored there —
// D-E13-19). The plate's own catalog (plate_material.hpp PlateMaterialKind, web-mirrored and
// manifest-gated) stays UNTOUCHED: a body adds two arms the plate never needs — Inherit (absent
// material ⇒ the body solves at the plate k, the P0 rule, byte-identical) and Silicon (the die
// material every E13 design is actually made of). Copper/Aluminum resolve through
// plateMaterialForKind so the two catalogs cannot drift.
//
// Silicon's written form is `{"name":"silicon","k":150}` — byte-equal to the committed P1 fixture
// native/tests/fixtures/plate-e13-two-dies-p1.design.json, so picking "Silicon" in the editor
// re-serializes that fixture unchanged. Classification is case-INSENSITIVE on the name AND exact
// on k, the plateMaterialKind rule (an edited k is deliberately Custom).
// ============================================================================================
#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

#include "cryo/types.hpp"

namespace cryo::app {

enum class BodyMaterialKind : std::uint8_t { Inherit, Copper, Aluminum, Silicon, Custom };

/// ASCII case-insensitive equality (the catalog's only name rule — no locale, no unicode folding).
bool iequals(std::string_view a, std::string_view b);

/// Combo label for a kind. Byte-verbatim; non-ASCII as explicit UTF-8 escapes.
const char* bodyMaterialLabel(BodyMaterialKind kind);

/// nullopt ⇒ Inherit; name case-insensitively "silicon" AND k == 150 ⇒ Silicon; else
/// plateMaterialKind's rule (Copper / Aluminum 6061 by name AND k, everything else Custom).
BodyMaterialKind bodyMaterialKind(const std::optional<cryo::PlateMaterial>& material);

/// Inherit ⇒ nullopt; Silicon ⇒ {"silicon", 150} (the P1 fixture bytes); Copper/Aluminum through
/// plateMaterialForKind (density/cp included, the E9 catalog); Custom ⇒ {"Custom", currentK}.
std::optional<cryo::PlateMaterial> bodyMaterialForKind(BodyMaterialKind kind, double currentK);

}  // namespace cryo::app
