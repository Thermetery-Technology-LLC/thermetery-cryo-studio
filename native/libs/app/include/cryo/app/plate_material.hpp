// ============================================================================================
// plate_material.hpp — mirror of src/domain/plate/materialPresets.ts.
// ============================================================================================
#pragma once

#include <cstdint>

#include "cryo/types.hpp"

namespace cryo::app {

enum class PlateMaterialKind : std::uint8_t { Copper, Aluminum, Custom };

/// Presets match by name and conductivity; edited values are intentionally custom.
PlateMaterialKind plateMaterialKind(const cryo::PlateMaterial& material);

cryo::PlateMaterial plateMaterialForKind(PlateMaterialKind kind, double currentConductivity);

/// E9/α (D-E9-6) CATALOG RESOLUTION. A material that IDENTIFIES as a preset (`plateMaterialKind`
/// — name AND k) but carries NEITHER density nor cp adopts that preset's 300 K catalog values;
/// everything else is returned verbatim. That covers the store default and every pre-E9 design
/// referencing a preset: D-E9-6 keeps store defaults `{name:"Copper", k:390}` density/cp-free so
/// new-design documents stay byte-identical to pre-E9, which left a preset pick made anywhere
/// EXCEPT the material combo (app start, design load, design presets) non-transient-capable.
/// Resolving the catalog reference here is the same lookup the combo does through
/// `plateMaterialForKind` — it is NOT the silent defaulting D-E9-6 forbids: a material that does
/// not identify as a preset (a truly custom one) is untouched and the orchestrator still refuses
/// it with TRANSIENT_MATERIAL_INCAPABLE.
///
/// `name` and `k` are NEVER touched, and the steady solve reads ONLY `material.k` (every
/// `problem.k = input.material.k` in simulate/flooded/bath/channels), so steady results are
/// byte-unaffected. A HALF-set material (exactly one of density/cp) is also returned verbatim —
/// the user supplied one value deliberately; it stays incapable and the gate keeps naming it.
cryo::PlateMaterial materialWithPresetThermalMass(cryo::PlateMaterial material);

/// The transient run gate's predicate: can this material march, AFTER catalog resolution? Mirrors
/// buildMarchContext's own rule (density AND cp, both finite and > 0 — transient.cpp D-E9-6 seam).
bool materialTransientCapable(const cryo::PlateMaterial& material);

}  // namespace cryo::app
