// ============================================================================================
// design_lower_bath_test.cpp — E7δ persist#1 / regress#2: the native design-lowering path
// re-derives the bath spec, so a saved bath design lowers to the SAME PlateSimInput the
// interactive app path (AppState::plateInput → effectiveBathSpec) assembles.
//
//   AppState (runnable bath config + sample mesh)
//       → plateInput()                          [interactive / app path]
//       → serializeDesign() → DesignFile::open → lowerDesign()   [CLI / standalone path]
//   assert canonicalPlateInputJson(app) == canonicalPlateInputJson(lowered), byte-for-byte
//
// This is the production --check-input-vs-lower comparison (plate_e2e_cli.cpp) exercised on a
// bath design, but INPUT-ONLY (no solve): CoolProp-free and mesh-independent (both paths rebuild
// the same procedural sample plate via the kSampleMeshName sentinel). Covers both closures
// (nucleatePool ⇒ pressure; naturalConvection ⇒ bathTemp) and both poured bases (volume/mass), so
// a divergence between design_lower's bath block and effectiveBathSpec fails loudly here.
// ============================================================================================
#include <cstdio>
#include <memory>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

#include "cryo/app/app_state.hpp"
#include "cryo/plate/design_lower.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/types.hpp"
#include "design_file.hpp"  // cryo::DesignFile (core/src on cryo_core's PUBLIC include path)
#include "plate_cli_json.hpp"

namespace {

int failures = 0;

void check(bool condition, const char* message, const std::string& detail = {}) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s%s%s\n", message, detail.empty() ? "" : " — ", detail.c_str());
  ++failures;
}

// Build an AppState carrying a runnable bath on the procedural sample plate (the sentinel mesh
// both paths rebuild), assemble the app-path input, then round-trip through serializeDesign →
// DesignFile::open → lowerDesign and assert the two canonical input JSONs are byte-identical.
void assertBathLowerMatchesApp(const char* label, cryo::BathFamily family,
                               const std::string& pouredBasis) {
  cryo::app::AppState app;
  app.setPlateMesh(std::make_shared<cryo::TriangleMesh>(cryo::plate::generateSamplePlate()),
                   std::string(cryo::plate::kSampleMeshName));
  app.plate.wettedMode = cryo::WettedMode::Bath;
  app.plate.channels.bathFamily = family;
  app.plate.channels.bathFluid = (family == cryo::BathFamily::NucleatePool) ? "Nitrogen" : "IPA";
  app.plate.channels.bathPressure = 101325;  // NucleatePool open-pot pressure
  app.plate.channels.bathTemp = 210.0;       // NaturalConvection bath temperature
  app.plate.channels.bathPouredBasis = pouredBasis;
  app.plate.channels.bathPouredValue = (pouredBasis == "mass") ? 0.006 : 1.5e-5;
  // A runnable bath carries a non-default top-seal (VOID_INTERNAL classification, D-E7-18); it is
  // also what makes the config non-default so serializeDesign persists the bath keys.
  app.plate.channels.bathSeal =
      cryo::PortRegion{cryo::PortBox{{0.006, 0.006, 0.0225}, {0.034, 0.034, 0.05}}};

  // App / interactive path.
  const std::optional<cryo::PlateSimInput> appInput = app.plateInput();
  check(appInput.has_value(), "app path produces an input", label);
  if (!appInput.has_value()) return;
  check(appInput->bath.has_value(), "app path carries a bath spec", label);

  // CLI / standalone lowering path.
  const std::string designBytes = app.serializeDesign();
  cryo::DesignFile design;
  const cryo::DesignOpenResult opened = design.open(designBytes);
  check(opened.ok, "bath design re-opens", opened.error);
  if (!opened.ok) return;
  const cryo::plate::DesignLowerResult lowered = cryo::plate::lowerDesign(design);
  check(lowered.ok, "bath design lowers", lowered.error);
  if (!lowered.ok) return;
  check(lowered.input.bath.has_value(), "lowered input carries a bath spec (re-derived)", label);
  // NucleatePool needs the Nitrogen saturation table; naturalConvection (IPA) is internal.
  check(lowered.needsSatTable == (family == cryo::BathFamily::NucleatePool),
        "lowered needsSatTable tracks the bath family", label);
  // A bath excludes the E1 channel march (stale enabled channels must NOT ride through).
  check(!lowered.input.channels.has_value(), "bath lowering attaches no stale channels", label);

  // The load-bearing assertion: field-for-field the SAME input on both paths.
  const nlohmann::json appJson = cryostudio::canonicalPlateInputJson(*appInput);
  const nlohmann::json lowJson = cryostudio::canonicalPlateInputJson(lowered.input);
  check(appJson == lowJson, "app-path input == lowerDesign input (bath byte-identical)",
        appJson == lowJson ? std::string(label)
                           : std::string(label) + ": " +
                                 nlohmann::json::diff(lowJson, appJson).dump());
}

}  // namespace

int main() {
  assertBathLowerMatchesApp("nucleatePool/volume", cryo::BathFamily::NucleatePool, "volume");
  assertBathLowerMatchesApp("nucleatePool/mass", cryo::BathFamily::NucleatePool, "mass");
  assertBathLowerMatchesApp("naturalConvection/volume", cryo::BathFamily::NaturalConvection,
                            "volume");
  assertBathLowerMatchesApp("naturalConvection/mass", cryo::BathFamily::NaturalConvection, "mass");
  if (failures == 0) std::printf("design_lower_bath: OK\n");
  return failures == 0 ? 0 : 1;
}
