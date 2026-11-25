// ============================================================================================
// contact_materials.hpp — E5β TIM/IHS contact-stack materials + analytic slab composition
// (1:1 port of src/engine/plate/contactMaterials.ts; D-E5-2/D-E5-3).
//
// A SMALL provenanced table (~7 common TIM classes), NOT a general TIM database: every entry
// carries mandatory provenance (the Parts-DB §M5 shape) and no number ships without a cited
// public source. NOT a persisted contract — per D-E5-2 the single
// HeatSourceRect::contactResistance (R″, K·mm²/W) stays the only persisted/solver-facing
// field; this module feeds the β stack calculator and the preset default stacks (which is why
// it lives in cryo_plate beside presets.cpp, deliberately NOT in cryo/types.hpp — no
// cross-module contract is added).
//
// GATE: plate::contact_materials compares this compiled table field-for-field against the
// native-owned manifest native/tests/fixtures/contactMaterials.json (copied from the frozen web
// file on 2026-11-24 and no longer shared with it), so an edit to the table without the manifest
// cannot ship green. A deliberate table change re-baselines that file.
//
// UNITS: thickness in mm, k in W/(m·K); a slab contributes R″ = t/k·1e3 K·mm²/W
// (3 mm copper @ 390 ⇒ 7.69…). Same arithmetic expressions as the web source (FP parity):
// the total is the Σ of per-layer t/k·1e3 values, NOT Σ(t/k)·1e3.
// ============================================================================================
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cryo::plate {

/// Mirror of the Parts-DB provenance shape (PLAN-v2 §M5). `confidence` is one of
/// "datasheet" | "derived" | "estimated" (kept a string — it is gate-compared, never branched on).
struct ContactProvenance {
  std::string sourceUrl;
  std::string datasheetTitle;
  std::string retrievedAt;
  std::string license;
  std::string confidence;
};

/// One TIM table entry (D-E5-3: {name, kWmK, provenance}).
struct ContactMaterial {
  std::string id;    ///< Stable id (our own key).
  std::string name;  ///< Display name — renders in both UIs byte-identical.
  double kWmK{0};    ///< Through-stack thermal conductivity, W/(m·K).
  ContactProvenance provenance;
};

/// Analytic IHS slab spec (β schema): contributes R″_IHS = thicknessMm/kWmK·1e3 K·mm²/W.
struct IhsSpec {
  double thicknessMm{0};
  double kWmK{0};
};

/// One layer of a contact stack (a TIM bond line or the IHS slab).
struct ContactLayer {
  double thicknessMm{0};
  double kWmK{0};
};

/// The provenanced TIM table, entry order VERBATIM from contactMaterials.ts (the parity gate
/// compares index-matched). Function-local static (no global-init order hazards).
const std::vector<ContactMaterial>& contactMaterials();

/// Default analytic IHS slab: 3 mm copper at k = 390 (the repo's plate-material constant).
IhsSpec defaultIhs();

/// Table lookup by stable id; nullptr when absent (callers decide the fallback).
const ContactMaterial* contactMaterialById(std::string_view id);

/// One slab's areal resistance: t/k·1e3 (mm and W/(m·K) → K·mm²/W). Web-identical expression.
double contactLayerResistance(const ContactLayer& layer);

/// Compose the single R″ (K·mm²/W) the calculator writes into contactResistance (D-E5-2):
/// Σᵢ tᵢ/kᵢ·1e3 over the stack's layers, summed in layer order.
double composeContactResistance(const std::vector<ContactLayer>& layers);

// --- E5β stack-calculator model (1:1 of contactMaterials.ts; placement recorded there) -------

/// Calculator inputs: TIM1 pick + bond line, optional IHS slab, optional TIM2 pick + bond line.
struct ContactStackInputs {
  std::string tim1Id;
  double tim1BltMm{0};
  bool ihsOn{false};
  double ihsThicknessMm{0};
  double ihsKWmK{0};
  bool tim2On{false};
  std::string tim2Id;
  double tim2BltMm{0};
};

/// One breakdown row: the layer, its inputs, and its own t/k·1e3 term (K·mm²/W).
struct ContactStackRow {
  std::string label;
  double thicknessMm{0};
  double kWmK{0};
  double rKmm2W{0};
};

struct ContactStackBreakdown {
  std::vector<ContactStackRow> rows;
  /// Σ of rows[].rKmm2W in order — identical to composeContactResistance over the layers.
  double totalKmm2W{0};
};

/// Per-layer breakdown + total for the stack calculator (risks table: every figure carries
/// its unit in the UIs). nullopt when a material id is unknown (the UI renders nothing).
std::optional<ContactStackBreakdown> contactStackBreakdown(const ContactStackInputs& inputs);

/// E8β (D-E8-3) MESHED-mode output of the same calculator inputs: the two TIM bond lines become
/// the per-source split resistances tim1R/tim2R (K·mm²/W) and the IHS thickness feeds the mesh
/// slab ihsBlock.thicknessMm (the IHS is SOLVED in the mesh, single-material plate k — not a
/// lumped term). tim2R is 0 when TIM2 is off (canonical-absent-at-0 on apply). nullopt on an
/// unknown material id. Mirror of contactStackMeshed in contactMaterials.ts.
struct ContactStackMeshed {
  double tim1R{0};
  double tim2R{0};
  double thicknessMm{0};
};
std::optional<ContactStackMeshed> contactStackMeshed(const ContactStackInputs& inputs);

}  // namespace cryo::plate
