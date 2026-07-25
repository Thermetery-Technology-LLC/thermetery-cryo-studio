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
#include "cryo/plate/simulate.hpp"
#include "cryo/types.hpp"
#include "design_file.hpp"  // cryo::DesignFile (core/src on cryo_core's PUBLIC include path)
#include "json_adapters.hpp"  // ADL to_json(HeatSourceRect/TecStageSpec) (persist F2 cross-check)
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

// E7ε (D-E7-22): a closed-loop nucleatePool bath lowers with BathSpec.loop = Closed, matching the
// interactive path. Absent loop (open) is covered by the four assertBathLowerMatchesApp cases above.
void assertClosedLoopBathLowerMatchesApp() {
  cryo::app::AppState app;
  app.setPlateMesh(std::make_shared<cryo::TriangleMesh>(cryo::plate::generateSamplePlate()),
                   std::string(cryo::plate::kSampleMeshName));
  app.plate.wettedMode = cryo::WettedMode::Bath;
  app.plate.channels.bathFamily = cryo::BathFamily::NucleatePool;
  app.plate.channels.bathFluid = "Water";
  app.plate.channels.bathPressure = 5000;  // sub-ambient water pool
  app.plate.channels.bathLoop = cryo::BathLoop::Closed;
  app.plate.channels.bathPouredBasis = "volume";
  app.plate.channels.bathPouredValue = 1.5e-5;
  app.plate.channels.bathSeal =
      cryo::PortRegion{cryo::PortBox{{0.006, 0.006, 0.0225}, {0.034, 0.034, 0.05}}};

  const std::optional<cryo::PlateSimInput> appInput = app.plateInput();
  check(appInput.has_value() && appInput->bath.has_value(), "closed-loop app path carries a bath");
  if (!appInput.has_value()) return;
  check(appInput->bath->loop.has_value() && *appInput->bath->loop == cryo::BathLoop::Closed,
        "app path carries loop=Closed");

  const std::string designBytes = app.serializeDesign();
  cryo::DesignFile design;
  check(design.open(designBytes).ok, "closed-loop bath design re-opens");
  const cryo::plate::DesignLowerResult lowered = cryo::plate::lowerDesign(design);
  check(lowered.ok && lowered.input.bath.has_value(), "closed-loop bath design lowers", lowered.error);
  if (!lowered.ok) return;
  check(lowered.input.bath->loop.has_value() && *lowered.input.bath->loop == cryo::BathLoop::Closed,
        "lowered input carries loop=Closed (re-derived)");
  const nlohmann::json appJson = cryostudio::canonicalPlateInputJson(*appInput);
  const nlohmann::json lowJson = cryostudio::canonicalPlateInputJson(lowered.input);
  check(appJson == lowJson, "closed-loop bath: app-path input == lowerDesign input",
        appJson == lowJson ? "" : nlohmann::json::diff(lowJson, appJson).dump());
}

// E7β (D-E7-8): a single-phase waterblock design lowers to the SAME fixed-Water ChannelFlowSpec
// (phase=SinglePhase + inletTemperature) the interactive path assembles — no cycle/manual source.
void assertSinglePhaseLowerMatchesApp() {
  cryo::app::AppState app;
  app.setPlateMesh(std::make_shared<cryo::TriangleMesh>(cryo::plate::generateSamplePlate()),
                   std::string(cryo::plate::kSampleMeshName));
  app.plate.wettedMode = cryo::WettedMode::InternalChannels;
  app.plate.channels.enabled = true;
  app.plate.channels.phase = cryo::ChannelPhase::SinglePhase;
  app.plate.channels.inletTemperature = 293.15;
  app.plate.channels.mdotManual = 0.02;
  app.plate.channels.inletPressureManual = 2e5;
  app.plate.channels.inlet = cryo::PortRegion{cryo::PortBox{{0.0015, 0, 0}, {0.004, 0.06, 0.008}}};
  app.plate.channels.outlet = cryo::PortRegion{cryo::PortBox{{0.056, 0, 0}, {0.0585, 0.06, 0.008}}};

  const std::optional<cryo::PlateSimInput> appInput = app.plateInput();
  check(appInput.has_value() && appInput->channels.has_value(),
        "single-phase app path carries a channel spec");
  if (!appInput.has_value() || !appInput->channels.has_value()) return;
  check(appInput->channels->phase.has_value() &&
            *appInput->channels->phase == cryo::ChannelPhase::SinglePhase,
        "app path channel spec is single-phase");
  check(appInput->channels->refrigerant == "Water", "single-phase fluid is fixed Water");

  const std::string designBytes = app.serializeDesign();
  cryo::DesignFile design;
  check(design.open(designBytes).ok, "single-phase design re-opens");
  const cryo::plate::DesignLowerResult lowered = cryo::plate::lowerDesign(design);
  check(lowered.ok && lowered.input.channels.has_value(),
        "single-phase design lowers with a channel spec", lowered.error);
  if (!lowered.ok || !lowered.input.channels.has_value()) return;
  check(lowered.input.channels->phase.has_value() &&
            *lowered.input.channels->phase == cryo::ChannelPhase::SinglePhase,
        "lowered channel spec is single-phase (re-derived)");
  // Single-phase resolves off a LiquidPropTable, not a SatTable.
  check(!lowered.needsSatTable, "single-phase lowering does not request a SatTable");
  const nlohmann::json appJson = cryostudio::canonicalPlateInputJson(*appInput);
  const nlohmann::json lowJson = cryostudio::canonicalPlateInputJson(lowered.input);
  check(appJson == lowJson, "single-phase: app-path input == lowerDesign input",
        appJson == lowJson ? "" : nlohmann::json::diff(lowJson, appJson).dump());
}

// E7γ (D-E7-11): a TEC-staged heat source rides the raw load section — loadMapToOjson must write the
// nested tec sub-object and the DesignFile load reader (get<LoadMap> ADL) must read it back, so a
// saved TEC design round-trips through AppState::serializeDesign → DesignFile → lowerDesign untouched.
void assertTecRoundTrips() {
  cryo::app::AppState app;
  app.setPlateMesh(std::make_shared<cryo::TriangleMesh>(cryo::plate::generateSamplePlate()),
                   std::string(cryo::plate::kSampleMeshName));
  app.plate.wettedMode = cryo::WettedMode::InternalChannels;
  cryo::HeatSourceRect die;
  die.x = 0.015;
  die.y = 0.015;
  die.w = 0.03;
  die.d = 0.03;
  die.power = 20;
  die.label = "die";
  die.tec = cryo::TecStageSpec{57, 66, 6.4, 14.4, 300, 3, 2};  // TEC1-12706 ×2 @ 3 A
  app.plate.load.sources = {die};

  const std::optional<cryo::PlateSimInput> appInput = app.plateInput();
  check(appInput.has_value(), "TEC app path produces an input");
  if (!appInput.has_value()) return;

  const std::string designBytes = app.serializeDesign();
  check(designBytes.find("\"tec\"") != std::string::npos,
        "serializeDesign emits the nested tec sub-object (loadMapToOjson writer)");
  cryo::DesignFile design;
  check(design.open(designBytes).ok, "TEC design re-opens");
  const cryo::plate::DesignLowerResult lowered = cryo::plate::lowerDesign(design);
  check(lowered.ok, "TEC design lowers", lowered.error);
  if (!lowered.ok) return;
  check(!lowered.input.load.sources.empty() && lowered.input.load.sources[0].tec.has_value(),
        "lowered load source carries the tec sub-object (read back)");
  if (lowered.input.load.sources.empty() || !lowered.input.load.sources[0].tec.has_value()) return;
  const cryo::TecStageSpec& t = *lowered.input.load.sources[0].tec;
  check(t.qMax == 57 && t.dtMax == 66 && t.iMax == 6.4 && t.vMax == 14.4 && t.thRef == 300 &&
            t.current == 3 && t.modules.has_value() && *t.modules == 2,
        "tec fields round-trip byte-for-byte (incl. modules)");
  const nlohmann::json appJson = cryostudio::canonicalPlateInputJson(*appInput);
  const nlohmann::json lowJson = cryostudio::canonicalPlateInputJson(lowered.input);
  check(appJson == lowJson, "TEC: app-path input == lowerDesign input (tec byte-identical)",
        appJson == lowJson ? "" : nlohmann::json::diff(lowJson, appJson).dump());
}

// persist F2 / regress NOTE 5: the design-file TEC writer (loadMapToOjson, insertion-order ojson)
// and the ADL to_json(TecStageSpec) (sorted-key json) are two hand-rolled tec serializers. They
// must agree on field NAMES, PRESENCE, and VALUES for a maximal TecStageSpec (all optionals set);
// they differ ONLY in key ORDER by design (each matches its own web consumer). assertTecRoundTrips
// above pins writer→reader; nothing pinned the two WRITERS against each other. This cross-check
// does: (1) the two encodings are byte-identical after canonical (sorted) ordering — a name typo /
// missing field / value drift in either writer fails loudly; (2) loadMapToOjson keeps the web
// serializeDesignFile INSERTION order (not alphabetized to match the sorted ADL writer), so the
// exact regression persist F2 warned about — a silent reorder diverging the native design file from
// the web's — is caught.
void assertTecWritersCrossCheck() {
  cryo::app::AppState app;
  app.setPlateMesh(std::make_shared<cryo::TriangleMesh>(cryo::plate::generateSamplePlate()),
                   std::string(cryo::plate::kSampleMeshName));
  cryo::HeatSourceRect die;
  die.x = 0.02;
  die.y = 0.015;
  die.w = 0.03;
  die.d = 0.03;
  die.power = 20;
  die.label = "die";
  die.tec = cryo::TecStageSpec{57, 66, 6.4, 14.4, 300, 3, 4};  // maximal: modules (the only optional) set
  app.plate.load.sources = {die};

  // (A) design-file bytes via loadMapToOjson (reached through serializeDesign; an ordered_json parse
  //     preserves the serialized insertion order).
  const std::string designBytes = app.serializeDesign();
  const nlohmann::ordered_json doc = nlohmann::ordered_json::parse(designBytes);
  const std::string appTec = doc["plate"]["load"]["sources"][0]["tec"].dump();

  // (B) ADL bytes via to_json(HeatSourceRect) → nested tec (sorted-key json).
  const nlohmann::json adl = die;
  const std::string adlTec = adl["tec"].dump();

  // (1) content cross-check: parse both into sorted-key json and compare bytes — order-insensitive,
  //     so the intentional order divergence is tolerated; content drift is not.
  check(nlohmann::json::parse(appTec).dump() == nlohmann::json::parse(adlTec).dump(),
        "loadMapToOjson tec == ADL to_json(tec) content (byte-identical after canonical sort)",
        appTec + " vs " + adlTec);

  // (2) insertion-order pin: loadMapToOjson keeps the web serializeDesignFile field order and is NOT
  //     alphabetized (which would collide with the sorted ADL writer and silently diverge the bytes).
  const std::size_t pQ = appTec.find("qMax");
  const std::size_t pD = appTec.find("dtMax");
  const std::size_t pI = appTec.find("iMax");
  const std::size_t pV = appTec.find("vMax");
  const std::size_t pT = appTec.find("thRef");
  const std::size_t pC = appTec.find("current");
  const std::size_t pM = appTec.find("modules");
  check(pQ < pD && pD < pI && pI < pV && pV < pT && pT < pC && pC < pM,
        "loadMapToOjson tec keeps web insertion order (qMax<dtMax<iMax<vMax<thRef<current<modules)",
        appTec);
}

// E8/α (D-E8-8, review persistence MAJOR-2+3): a saved meshed-IHS design lowers to the SAME
// PlateSimInput the interactive app path assembles — lowerDesign must carry ihsBlock (it is
// PERSISTED, unlike the runtime-only solveFor), and canonicalPlateInputJson must EMIT it so the
// --check-input-vs-lower guard can actually see this drift class (before the fix, both paths
// omitted the slab and the guard false-MATCHed a genuinely diverged pair). Also pins the legacy
// direction: a slab-less input's canonical dump carries NO ihsBlock key (byte-identical dumps).
void assertIhsLowerMatchesApp() {
  cryo::app::AppState app;
  app.setPlateMesh(std::make_shared<cryo::TriangleMesh>(cryo::plate::generateSamplePlate()),
                   std::string(cryo::plate::kSampleMeshName));
  app.plate.wettedMode = cryo::WettedMode::InternalChannels;
  app.plate.ihsBlock = cryo::IhsBlockSpec{0.01, 0.01, 0.04, 0.04, 3.0};
  cryo::HeatSourceRect die;
  die.x = 0.025;
  die.y = 0.025;
  die.w = 0.01;
  die.d = 0.01;
  die.power = 200;
  die.label = "die";
  die.tim1R = 5.0;
  die.tim2R = 3.0;
  app.plate.load.sources = {die};

  const std::optional<cryo::PlateSimInput> appInput = app.plateInput();
  check(appInput.has_value() && appInput->ihsBlock.has_value(),
        "IHS app path carries the slab");
  if (!appInput.has_value()) return;

  const std::string designBytes = app.serializeDesign();
  cryo::DesignFile design;
  check(design.open(designBytes).ok, "IHS design re-opens");
  const cryo::plate::DesignLowerResult lowered = cryo::plate::lowerDesign(design);
  check(lowered.ok, "IHS design lowers", lowered.error);
  if (!lowered.ok) return;
  check(lowered.input.ihsBlock.has_value(), "lowered input carries the slab (MAJOR-2)");
  if (lowered.input.ihsBlock.has_value()) {
    const cryo::IhsBlockSpec& ib = *lowered.input.ihsBlock;
    check(ib.x == 0.01 && ib.y == 0.01 && ib.w == 0.04 && ib.d == 0.04 && ib.thicknessMm == 3.0,
          "lowered slab fields round-trip byte-for-byte");
  }
  check(!lowered.input.load.sources.empty() &&
            lowered.input.load.sources[0].tim1R.value_or(-1) == 5.0 &&
            lowered.input.load.sources[0].tim2R.value_or(-1) == 3.0,
        "lowered load source carries the tim splits (raw load subtree)");

  const nlohmann::json appJson = cryostudio::canonicalPlateInputJson(*appInput);
  const nlohmann::json lowJson = cryostudio::canonicalPlateInputJson(lowered.input);
  check(appJson.contains("ihsBlock"), "canonical input dump EMITS the slab (MAJOR-3)");
  check(appJson == lowJson, "IHS: app-path input == lowerDesign input (slab byte-identical)",
        appJson == lowJson ? "" : nlohmann::json::diff(lowJson, appJson).dump());

  // Legacy direction: a slab-less input dumps with NO ihsBlock key (absent stays absent — every
  // pre-E8 input-vs-lower byte pin is untouched; the four bath cases above re-verify it live).
  cryo::PlateSimInput bare = *appInput;
  bare.ihsBlock.reset();
  check(!cryostudio::canonicalPlateInputJson(bare).contains("ihsBlock"),
        "slab-less canonical dump has no ihsBlock key (legacy byte-identical)");

  // The MAJOR-2 failure class made observable: the LOWERED input genuinely solves the slab
  // (augmented grid + meshed decoration + e8 provenance) — before the fix it solved a FLAT plate.
  const cryo::PlateSimResult r = cryo::plate::simulatePlate(lowered.input, std::nullopt);
  check(r.ok, "lowered slab design solves");
  check(r.grid.nz == 11 && r.grid.origin[2] < -0.0029,
        "lowered solve ran the AUGMENTED grid (nz 8+3, origin.z shifted)");
  check(r.contactSources.has_value() && (*r.contactSources)[0].onIhs.value_or(false),
        "lowered solve carries the meshed decoration (onIhs)");
  check(r.provenance.has_value() &&
            r.provenance->engineVersion == std::string(cryo::E8_IHS_ENGINE_VERSION),
        "lowered solve stamps e8-ihs provenance");
}

// D-V4-2 / D-V4-7: the cell-cap overrides are the SAME class as the E8α slab above — persisted
// PlateView optionals that lowerDesign must carry and that the canonical input dump must SEE. They
// were the only modeled PlateView fields lowerDesign dropped, and because canonicalPlateInputJson
// omitted them too, --check-input-vs-lower compared two dumps that were byte-identical regardless
// of the caps and printed MATCH — the exact MAJOR-2+3 pairing, one epic later.
void assertCellCapLowerMatchesApp() {
  cryo::app::AppState app;
  app.setPlateMesh(std::make_shared<cryo::TriangleMesh>(cryo::plate::generateSamplePlate()),
                   std::string(cryo::plate::kSampleMeshName));
  app.plate.wettedMode = cryo::WettedMode::InternalChannels;
  app.plate.maxTotalCells = 1200000;
  app.plate.maxSolidCells = 900000;

  const std::optional<cryo::PlateSimInput> appInput = app.plateInput();
  check(appInput.has_value(), "cap app path produces an input");
  if (!appInput.has_value()) return;
  check(appInput->maxTotalCells.value_or(-1) == 1200000 &&
            appInput->maxSolidCells.value_or(-1) == 900000,
        "cap app path carries both overrides");

  const std::string designBytes = app.serializeDesign();
  cryo::DesignFile design;
  check(design.open(designBytes).ok, "cap design re-opens");
  const cryo::plate::DesignLowerResult lowered = cryo::plate::lowerDesign(design);
  check(lowered.ok, "cap design lowers", lowered.error);
  if (!lowered.ok) return;
  check(lowered.input.maxTotalCells.value_or(-1) == 1200000,
        "lowered input carries maxTotalCells");
  check(lowered.input.maxSolidCells.value_or(-1) == 900000,
        "lowered input carries maxSolidCells");

  const nlohmann::json appJson = cryostudio::canonicalPlateInputJson(*appInput);
  const nlohmann::json lowJson = cryostudio::canonicalPlateInputJson(lowered.input);
  check(appJson.contains("maxTotalCells") && appJson.contains("maxSolidCells"),
        "canonical input dump EMITS both caps (so the guard can see a drop)");
  check(appJson == lowJson, "caps: app-path input == lowerDesign input",
        appJson == lowJson ? "" : nlohmann::json::diff(lowJson, appJson).dump());

  // Legacy direction: a cap-less input dumps with NO cap keys (absent stays absent — every
  // pre-D-V4-2 input-vs-lower byte pin is untouched).
  cryo::PlateSimInput bare = *appInput;
  bare.maxTotalCells.reset();
  bare.maxSolidCells.reset();
  const nlohmann::json bareJson = cryostudio::canonicalPlateInputJson(bare);
  check(!bareJson.contains("maxTotalCells") && !bareJson.contains("maxSolidCells"),
        "cap-less canonical dump has no cap keys (legacy byte-identical)");
}

}  // namespace

int main() {
  assertBathLowerMatchesApp("nucleatePool/volume", cryo::BathFamily::NucleatePool, "volume");
  assertBathLowerMatchesApp("nucleatePool/mass", cryo::BathFamily::NucleatePool, "mass");
  assertBathLowerMatchesApp("naturalConvection/volume", cryo::BathFamily::NaturalConvection,
                            "volume");
  assertBathLowerMatchesApp("naturalConvection/mass", cryo::BathFamily::NaturalConvection, "mass");
  assertClosedLoopBathLowerMatchesApp();  // E7ε loop
  assertSinglePhaseLowerMatchesApp();     // E7β single-phase
  assertTecRoundTrips();                  // E7γ TEC raw-load round-trip
  assertTecWritersCrossCheck();           // persist F2: loadMapToOjson vs ADL to_json cross-check
  assertIhsLowerMatchesApp();             // E8α: slab lowering + canonical-dump visibility (MAJOR-2+3)
  assertCellCapLowerMatchesApp();         // D-V4-2/7: cell-cap lowering + dump visibility (R-1)
  if (failures == 0) std::printf("design_lower_bath: OK\n");
  return failures == 0 ? 0 : 1;
}
