// ============================================================================================
// design_lower_jet_test.cpp — E12β fence exception (a): the native design-lowering path carries
// the app-owned `plate.jet` block, so a saved jet design solves the SAME problem on the legacy
// CLI as it does in the app.
//
//   AppState (runnable R404A pool + a jet array, sample mesh)
//       → plateInput()                                          [interactive / app path]
//       → serializeDesign() → DesignFile::open → lowerDesign()   [CLI / standalone path]
//   assert canonicalPlateInputJson(app) == canonicalPlateInputJson(lowered), byte-for-byte
//
// This is the production --check-input-vs-lower comparison (plate_e2e_cli.cpp) exercised on a jet
// design, INPUT-ONLY (no solve): CoolProp-free and mesh-independent (both paths rebuild the same
// procedural sample plate via the kSampleMeshName sentinel). It is the design_lower_bath_test
// pattern applied to the jet block.
//
// WHAT IT PROTECTS. Before the carry, a design AUTHORING a jet lowered jet-ABSENT — the CLI
// silently solved a different physical problem (a plain Zuber ceiling instead of a jet-informed
// one) with no warning anywhere, because "no jet in the input" is a perfectly valid input. The
// gates here are therefore in BOTH directions:
//   (1) JET-ABSENT lowering is byte-identical to a jet-less app path — the carry cannot have
//       invented anything for the designs that shipped before it existed;
//   (2) JET-PRESENT lowering reproduces the app path field-for-field, including the drive XOR all
//       THREE ways (E12γ R7 added the from-cycle drive to the app's authoring surface) and the
//       escape hatch;
//   (3) MALFORMED blocks stay ABSENT on both paths identically — the two readers (the app's
//       parseJetConfig and design_lower's carryJetSpec) are pinned EQUAL, which is what keeps a
//       one-sided edit to either from going unnoticed;
//   (4) E12ε: STRUCTURALLY SOUND but ENGINE-INVALID values (a zero override, a zero-extent
//       target, a sole zero drive) are PRESERVED on both paths identically, and the ENGINE is
//       the one that refuses them. That is the complement of (3), and the two together are the
//       whole reader contract: structure is the reader's, VALUE is the engine's.
// ============================================================================================
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/app/app_state.hpp"
#include "cryo/plate/channels/jetChf.hpp"  // E12ε F5/F6/F7 — the ENGINE verdict on a lowered spec
#include "cryo/plate/design_lower.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/types.hpp"
#include "design_file.hpp"  // cryo::DesignFile (core/src on cryo_core's PUBLIC include path)
#include "plate_cli_json.hpp"

namespace {

int failures = 0;

void check(bool condition, const std::string& message, const std::string& detail = {}) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s%s%s\n", message.c_str(), detail.empty() ? "" : " — ",
               detail.c_str());
  ++failures;
}

// A runnable R404A pool on the SENTINEL sample plate (the one mesh both paths rebuild), with the
// 253 W centred die of the shipped pool preset so the rig is the arc's own demo.
void configurePool(cryo::app::AppState& app) {
  app.setPlateMesh(std::make_shared<cryo::TriangleMesh>(cryo::plate::generateSamplePlate()),
                   std::string(cryo::plate::kSampleMeshName));
  app.plate.wettedMode = cryo::WettedMode::FloodedPool;
  app.plate.channels.source = cryo::app::ChannelsSource::Manual;
  app.plate.channels.refrigerantManual = std::string("R404A");
  app.plate.channels.inletPressureManual = 1.2e5;
  app.plate.floodLevel = 0.5;
  app.plate.floodVaporH = 40;
  app.plate.load.sources = {cryo::HeatSourceRect{0.024, 0.018, 0.012, 0.024, 253, "die"}};
}

// The shipped preset's array (A-2 well-posed on the full top face).
cryo::app::PlateJetUI referenceJet() {
  cryo::app::PlateJetUI jet;
  jet.jets = 36;
  jet.nozzleDiameter = 2e-3;
  jet.pitch = 10e-3;
  jet.standoff = 8e-3;
  jet.target = cryo::FloodedJetTarget{0.0, 0.0, 0.06, 0.06};
  jet.drive = cryo::app::JetDrive::Velocity;
  jet.nozzleVelocity = 1.0;
  return jet;
}

// Round-trip an AppState through serializeDesign → DesignFile::open → lowerDesign and return the
// two canonical input dumps (app path, lowered path). Empty optionals ⇒ a step failed loudly.
struct RoundTrip {
  std::optional<nlohmann::json> appJson;
  std::optional<nlohmann::json> lowJson;
  std::optional<cryo::PlateSimInput> appInput;
  std::optional<cryo::PlateSimInput> lowInput;
};

RoundTrip roundTrip(cryo::app::AppState& app, const std::string& label) {
  RoundTrip rt;
  rt.appInput = app.plateInput();
  check(rt.appInput.has_value(), label + ": app path produces an input");
  if (!rt.appInput.has_value()) return rt;
  const std::string designBytes = app.serializeDesign();
  cryo::DesignFile design;
  const cryo::DesignOpenResult opened = design.open(designBytes);
  check(opened.ok, label + ": design re-opens", opened.error);
  if (!opened.ok) return rt;
  const cryo::plate::DesignLowerResult lowered = cryo::plate::lowerDesign(design);
  check(lowered.ok, label + ": design lowers", lowered.error);
  if (!lowered.ok) return rt;
  rt.lowInput = lowered.input;
  rt.appJson = cryostudio::canonicalPlateInputJson(*rt.appInput);
  rt.lowJson = cryostudio::canonicalPlateInputJson(lowered.input);
  return rt;
}

void assertPathsAgree(const RoundTrip& rt, const std::string& label) {
  if (!rt.appJson.has_value() || !rt.lowJson.has_value()) return;
  const bool same = *rt.appJson == *rt.lowJson;
  check(same, label + ": app-path input == lowerDesign input (byte-identical)",
        same ? "" : nlohmann::json::diff(*rt.lowJson, *rt.appJson).dump());
}

// (1) A jet-LESS pool design lowers exactly as it always did: no jet, and not one byte of the
// canonical dump moved by the carry's existence.
void assertJetAbsentUnchanged() {
  cryo::app::AppState app;
  configurePool(app);
  const RoundTrip rt = roundTrip(app, "jet-absent");
  assertPathsAgree(rt, "jet-absent");
  check(rt.lowInput.has_value() && rt.lowInput->flooded.has_value() &&
            !rt.lowInput->flooded->jet.has_value(),
        "jet-absent: the lowered pool carries NO jet");
  check(rt.appJson.has_value() && rt.appJson->contains("flooded") &&
            !(*rt.appJson)["flooded"].contains("jet"),
        "jet-absent: the canonical dump has no `jet` key at all (pre-E12 bytes)");
  // …and the serialized DESIGN has no plate.jet block either, so a pre-E12β file and a jet-less
  // E12β file are the same bytes.
  const nlohmann::json doc = nlohmann::json::parse(app.serializeDesign());
  check(doc.contains("plate") && !doc["plate"].contains("jet"),
        "jet-absent: the saved design carries no `plate.jet` block");
}

// (2) THE CARRY. A jet design lowers to the app path's input field-for-field — the pin that fails
// if lowerDesign stops carrying the block (silent feature loss on every legacy-CLI path).
void assertJetCarried() {
  cryo::app::AppState app;
  configurePool(app);
  app.plate.jet = referenceJet();
  const RoundTrip rt = roundTrip(app, "jet-velocity");
  assertPathsAgree(rt, "jet-velocity");
  check(rt.appInput.has_value() && rt.appInput->flooded.has_value() &&
            rt.appInput->flooded->jet.has_value(),
        "jet-velocity: the app path carries a jet (the counterfactual this is stated against)");
  check(rt.lowInput.has_value() && rt.lowInput->flooded.has_value() &&
            rt.lowInput->flooded->jet.has_value(),
        "THE CARRY: a saved jet design lowers WITH its jet (not silently jet-absent)");
  if (!rt.lowInput.has_value() || !rt.lowInput->flooded.has_value() ||
      !rt.lowInput->flooded->jet.has_value()) {
    return;
  }
  const cryo::FloodedJetSpec& jet = *rt.lowInput->flooded->jet;
  check(jet.jets == 36 && jet.nozzleDiameter == 2e-3 && jet.pitch == 10e-3 && jet.standoff == 8e-3,
        "the carry is VERBATIM: N / D_n / pitch / standoff");
  check(jet.target.x == 0.0 && jet.target.y == 0.0 && jet.target.w == 0.06 &&
            jet.target.d == 0.06,
        "the carry is VERBATIM: the target rect");
  check(jet.nozzleVelocity.has_value() && *jet.nozzleVelocity == 1.0 &&
            !jet.volumetricFlow.has_value(),
        "the carry is VERBATIM: the velocity drive, and ONLY that drive");
  check(!jet.chfMultiplier.has_value(), "no escape hatch was invented");
}

// (2b) The other drive, and the labeled escape hatch — both round-trip and both lower.
void assertFlowDriveAndOverrideCarried() {
  cryo::app::AppState app;
  configurePool(app);
  cryo::app::PlateJetUI jet = referenceJet();
  jet.drive = cryo::app::JetDrive::VolumetricFlow;
  jet.volumetricFlow = 1.13e-4;  // ≈ the reference array's own throughput at 1 m/s
  jet.chfMultiplier = 2.5;       // the labeled override (bypasses the correlation, not the cap)
  app.plate.jet = jet;
  const RoundTrip rt = roundTrip(app, "jet-flow+override");
  assertPathsAgree(rt, "jet-flow+override");
  if (!rt.lowInput.has_value() || !rt.lowInput->flooded.has_value() ||
      !rt.lowInput->flooded->jet.has_value()) {
    check(false, "jet-flow+override: the lowered pool carries a jet");
    return;
  }
  const cryo::FloodedJetSpec& low = *rt.lowInput->flooded->jet;
  check(low.volumetricFlow.has_value() && *low.volumetricFlow == 1.13e-4 &&
            !low.nozzleVelocity.has_value(),
        "the volumetric-flow drive lowers EXCLUSIVE (the D-E12-5 XOR survives the round trip)");
  check(low.chfMultiplier.has_value() && *low.chfMultiplier == 2.5,
        "the labeled escape hatch lowers verbatim");
}

// The shared structural maximum is authorable by both readers. It is deliberately distinct from
// the correlation's smaller fitted-database threshold, which is enforced only when solving.
void assertJetCountUpperBoundCarried() {
  cryo::app::AppState app;
  configurePool(app);
  cryo::app::PlateJetUI jet = referenceJet();
  jet.jets = cryo::FLOODED_JET_COUNT_MAX;
  app.plate.jet = jet;
  const RoundTrip rt = roundTrip(app, "jet-count-max");
  assertPathsAgree(rt, "jet-count-max");
  check(rt.appInput.has_value() && rt.appInput->flooded.has_value() &&
            rt.appInput->flooded->jet.has_value() &&
            rt.appInput->flooded->jet->jets == cryo::FLOODED_JET_COUNT_MAX,
        "jet-count-max: the app reader accepts the inclusive structural maximum");
  check(rt.lowInput.has_value() && rt.lowInput->flooded.has_value() &&
            rt.lowInput->flooded->jet.has_value() &&
            rt.lowInput->flooded->jet->jets == cryo::FLOODED_JET_COUNT_MAX,
        "jet-count-max: the lowering reader accepts the inclusive structural maximum");
}

// (2c) E12γ (R7): the THIRD drive, now that the app can author it. Before R7 a from-cycle block
// could only be hand-spliced into the bytes (see (4)); the app's own writer now emits it, so the
// strongest available statement is the same one the other two drives get — the app path and the
// lowering path assemble byte-identical canonical inputs.
void assertFromCycleDriveCarried() {
  for (const bool withCr : {false, true}) {
    const std::string label = withCr ? "jet-fromCycle+CR" : "jet-fromCycle";
    cryo::app::AppState app;
    configurePool(app);
    cryo::app::PlateJetUI jet = referenceJet();
    jet.drive = cryo::app::JetDrive::FromCycle;
    if (withCr) jet.circulationRatio = 2.5;
    app.plate.jet = jet;
    const RoundTrip rt = roundTrip(app, label);
    assertPathsAgree(rt, label);
    if (!rt.lowInput.has_value() || !rt.lowInput->flooded.has_value() ||
        !rt.lowInput->flooded->jet.has_value()) {
      check(false, label + ": the lowered pool carries a jet");
      continue;
    }
    const cryo::FloodedJetSpec& low = *rt.lowInput->flooded->jet;
    check(low.fromCycle && !low.nozzleVelocity.has_value() && !low.volumetricFlow.has_value(),
          label + ": the from-cycle drive lowers EXCLUSIVE (no authored drive is manufactured)");
    check(low.circulationRatio.has_value() == withCr &&
              (!withCr || *low.circulationRatio == 2.5),
          label + ": the circulation ratio rides present-IFF-authored (absent stays ABSENT — the "
                  "1.0 floor is the resolver's, not a value written into the spec)");
    // The saved DESIGN carries the drive too, or the app path is the only one that ever sees it.
    const nlohmann::json doc = nlohmann::json::parse(app.serializeDesign());
    check(doc["plate"]["jet"].contains("fromCycle") &&
              doc["plate"]["jet"]["fromCycle"].get<bool>() &&
              !doc["plate"]["jet"].contains("nozzleVelocity") &&
              !doc["plate"]["jet"].contains("volumetricFlow"),
          label + ": the saved design writes `fromCycle` and NO authored drive key");
    check(doc["plate"]["jet"].contains("circulationRatio") == withCr,
          label + ": …and `circulationRatio` present-IFF-authored");
  }
}

// (3) MALFORMED blocks: the two readers must agree, and both must leave the jet ABSENT rather than
// lower a spec the solve is guaranteed to refuse. Each case patches the SAVED design's plate.jet
// directly (the app's own writer can never emit these), then re-opens and lowers.
void assertMalformedBlocksStayAbsent() {
  struct Case {
    const char* label;
    const char* patch;  // the `plate.jet` object to splice in
  };
  // CROSS-NUMBERING: rows 1-11 are the SHARED malformed set, in this order, in all three reader
  // tables (this one, app_state_test.cpp's parseJetConfig table, and the web designFile.test.ts
  // table). E12ε moved the old zero-extent row OUT — a zero-extent target is now PRESERVED
  // (finding 7, pinned in assertEngineInvalidValuesArePreserved below) — and added rows 3, 10, 11.
  // Row 12 is native-only: C++'s typing gives the web its "not an object" case for free.
  const std::vector<Case> cases = {
      {"1. both drives",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"nozzleVelocity":1,"volumetricFlow":1e-4})"},
      {"2. neither drive",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06}})"},
      // E12ε F6: a ZERO velocity is still a SUPPLIED velocity — the engine's own XOR
      // (resolveDrive) is on has_value(), so this is the same violation as row 1. The old
      // positivity test laundered it into a single valid flow drive.
      {"3. a zero velocity AND a flow — still TWO supplied drives",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"nozzleVelocity":0,"volumetricFlow":1e-4})"},
      {"4. zero jets",
       R"({"jets":0,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"nozzleVelocity":1})"},
      {"5. fractional jets",
       R"({"jets":1.5,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"nozzleVelocity":1})"},
      {"6. jets above structural maximum",
       R"({"jets":2147483648,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"nozzleVelocity":1})"},
      {"7. non-positive nozzleDiameter",
       R"({"jets":36,"nozzleDiameter":0,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"nozzleVelocity":1})"},
      {"8. negative standoff",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":-0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"nozzleVelocity":1})"},
      {"9. missing target",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,"nozzleVelocity":1})"},
      // E12ε: present-but-NOT-A-NUMBER cannot be preserved (there is no double for the optional to
      // hold), so it takes the spec's reject arm and drops the whole block rather than reading as
      // an absent key and letting some other key become the authority.
      {"10. a drive present but not a number",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"nozzleVelocity":"1"})"},
      {"11. an escape hatch present but not a number",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"nozzleVelocity":1,"chfMultiplier":"2.5"})"},
      {"12. not an object", R"("nope")"},
      // E12γ (R7): the from-cycle rows, now that BOTH readers model the drive and reject these for
      // the SAME reason. They were pinned against the lowering reader alone while the app reader
      // was drive-blind (it refused them on the two-way XOR, the right verdict for the wrong
      // reason); with parseJetConfig taught the drive they belong in the shared table, where a
      // one-sided edit to either reader's RULES — the range, the exclusivity — fails loudly.
      {"fromCycle + CR above 10",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"fromCycle":true,"circulationRatio":20})"},
      {"fromCycle + CR below 1",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"fromCycle":true,"circulationRatio":0.5})"},
      {"fromCycle + non-numeric CR",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"fromCycle":true,"circulationRatio":"lots"})"},
      {"fromCycle false is not a drive",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"fromCycle":false})"},
      {"fromCycle non-boolean is not a drive",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"fromCycle":"yes"})"},
      // MOVED HERE BY R7 from the lowering-reader-only function below — the rows that pin the
      // range and the exclusivity rather than mere knowledge of the drive.
      {"fromCycle + CR just past the ceiling",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"fromCycle":true,"circulationRatio":10.0001})"},
      {"fromCycle + CR just under the floor",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"fromCycle":true,"circulationRatio":0.999})"},
      {"fromCycle + CR zero",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"fromCycle":true,"circulationRatio":0})"},
      {"fromCycle + CR negative",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"fromCycle":true,"circulationRatio":-2})"},
      {"fromCycle + velocity (two drives)",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"fromCycle":true,"nozzleVelocity":1})"},
      {"fromCycle + flow (two drives)",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"fromCycle":true,"volumetricFlow":0.0001})"},
      {"all three drives",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"fromCycle":true,"nozzleVelocity":1,
           "volumetricFlow":0.0001})"},
      // CR without the from-cycle drive: on a velocity-driven block it can only ever be a
      // misunderstanding, and silently ignoring it would let a user believe they had scaled a flow
      // they had not.
      {"CR on a velocity drive",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"nozzleVelocity":1,"circulationRatio":2})"},
  };
  cryo::app::AppState base;
  configurePool(base);
  const std::string baseBytes = base.serializeDesign();
  for (const Case& c : cases) {
    nlohmann::ordered_json doc = nlohmann::ordered_json::parse(baseBytes);
    doc["plate"]["jet"] = nlohmann::ordered_json::parse(c.patch);
    const std::string bytes = doc.dump(2);

    // The LOWERING reader.
    cryo::DesignFile design;
    const cryo::DesignOpenResult opened = design.open(bytes);
    check(opened.ok, std::string("malformed/") + c.label + ": design re-opens", opened.error);
    if (!opened.ok) continue;
    const cryo::plate::DesignLowerResult lowered = cryo::plate::lowerDesign(design);
    check(lowered.ok, std::string("malformed/") + c.label + ": design lowers", lowered.error);
    if (!lowered.ok) continue;
    const bool loweredHasJet =
        lowered.input.flooded.has_value() && lowered.input.flooded->jet.has_value();
    check(!loweredHasJet, std::string("malformed/") + c.label +
                              ": lowering leaves the jet ABSENT (never a refused spec)");

    // The APP reader, on the same bytes — the two must reach the same verdict.
    cryo::app::AppState app;
    app.setPlateMesh(std::make_shared<cryo::TriangleMesh>(cryo::plate::generateSamplePlate()),
                     std::string(cryo::plate::kSampleMeshName));
    const cryo::app::AppState::LoadResult load = app.loadDesign(bytes);
    check(load.ok, std::string("malformed/") + c.label + ": the app loads it", load.error);
    const std::optional<cryo::PlateSimInput> appInput = app.plateInput();
    const bool appHasJet =
        appInput.has_value() && appInput->flooded.has_value() && appInput->flooded->jet.has_value();
    check(appHasJet == loweredHasJet,
          std::string("malformed/") + c.label +
              ": the app reader and the lowering reader agree (both absent)");
  }
}

// (4) E12γ — THE FROM-CYCLE DRIVE ON A HAND-AUTHORED DESIGN FILE.
//
// WHY THIS IS STILL ITS OWN FUNCTION. (2c) covers the drive as the APP writes it; this one covers
// the drive as a HUMAN or a generator writes it — the realized circulation ratios at both ends of
// the closed range, which the app's own writer would never produce in one session, and the
// canonical dump the CLI's --check-input-vs-lower guard compares.
//
// R7 CLOSED THE DIVERGENCE THIS FUNCTION WAS BORN WITH. When the lowering reader learned the drive
// (E12γ R1) the app-side reader did not, so every case here was pinned against ONE reader and said
// so. `cryo::app::parseJetConfig` now models the drive, the range and the exclusivity, so the
// helper below asserts BOTH readers on the same bytes, and the malformed rows moved up into the
// shared parity table in (3) where they belong.
// Lower a design whose `plate.jet` block is the from-cycle base with `tail` spliced in before the
// closing brace, writing the lowered input into `out`. Returns false when the design failed to
// re-open or lower at all (a louder failure than a refused jet block, and reported as one).
// R7: the app reader runs on the SAME bytes and its lowered jet is pinned equal to this path's,
// so the two readers agree on the from-cycle rules, not merely on the drive's existence.
bool lowerFromCycleJet(const std::string& baseBytes, const std::string& tail,
                       const std::string& label, cryo::plate::DesignLowerResult& out) {
  std::string patch =
      R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
          "target":{"x":0,"y":0,"w":0.06,"d":0.06},"fromCycle":true)" +
      tail + "}";
  nlohmann::ordered_json doc = nlohmann::ordered_json::parse(baseBytes);
  doc["plate"]["jet"] = nlohmann::ordered_json::parse(patch);
  const std::string bytes = doc.dump(2);
  cryo::DesignFile design;
  const cryo::DesignOpenResult opened = design.open(bytes);
  check(opened.ok, "fromCycle/" + label + ": design re-opens", opened.error);
  if (!opened.ok) return false;
  out = cryo::plate::lowerDesign(design);
  check(out.ok, "fromCycle/" + label + ": design lowers", out.error);
  if (!out.ok) return false;

  cryo::app::AppState app;
  app.setPlateMesh(std::make_shared<cryo::TriangleMesh>(cryo::plate::generateSamplePlate()),
                   std::string(cryo::plate::kSampleMeshName));
  const cryo::app::AppState::LoadResult load = app.loadDesign(bytes);
  check(load.ok, "fromCycle/" + label + ": the app loads it", load.error);
  const std::optional<cryo::PlateSimInput> appInput = app.plateInput();
  const bool appHasJet =
      appInput.has_value() && appInput->flooded.has_value() && appInput->flooded->jet.has_value();
  const bool lowHasJet = out.input.flooded.has_value() && out.input.flooded->jet.has_value();
  check(appHasJet == lowHasJet,
        "fromCycle/" + label + ": the app reader and the lowering reader reach the same verdict");
  if (appHasJet && lowHasJet) {
    const nlohmann::json appJson = cryostudio::canonicalPlateInputJson(*appInput);
    const nlohmann::json lowJson = cryostudio::canonicalPlateInputJson(out.input);
    const bool same = appJson["flooded"]["jet"] == lowJson["flooded"]["jet"];
    check(same, "fromCycle/" + label + ": …and the SAME jet block, key for key",
          same ? "" : nlohmann::json::diff(lowJson["flooded"]["jet"], appJson["flooded"]["jet"]).dump());
  }
  return out.ok;
}

void assertFromCycleLowersOnTheCliPath() {
  cryo::app::AppState base;
  configurePool(base);
  const std::string baseBytes = base.serializeDesign();

  // The lowered jet spec for one tail, or nullopt when the reader refused the block.
  auto lowerWith = [&](const std::string& tail,
                       const std::string& label) -> std::optional<cryo::FloodedJetSpec> {
    cryo::plate::DesignLowerResult lowered;
    if (!lowerFromCycleJet(baseBytes, tail, label, lowered)) return std::nullopt;
    if (!lowered.input.flooded.has_value() || !lowered.input.flooded->jet.has_value())
      return std::nullopt;
    return *lowered.input.flooded->jet;
  };

  // (a) The bare drive: carried, with NEITHER authored drive invented alongside it, and no CR.
  const std::optional<cryo::FloodedJetSpec> bare = lowerWith("", "bare");
  check(bare.has_value(), "fromCycle/bare: the block is CARRIED (the CLI must see the drive)");
  if (bare.has_value()) {
    check(bare->fromCycle, "fromCycle/bare: the drive flag lowers true");
    check(!bare->nozzleVelocity.has_value() && !bare->volumetricFlow.has_value(),
          "fromCycle/bare: no authored drive is manufactured alongside it");
    check(!bare->circulationRatio.has_value(),
          "fromCycle/bare: absent circulationRatio stays ABSENT (the 1.0 floor is the resolver's, "
          "not a value written into the spec)");
    check(bare->jets == 36 && bare->nozzleDiameter == 2e-3 && bare->pitch == 10e-3 &&
              bare->standoff == 8e-3,
          "fromCycle/bare: the rest of the array is carried VERBATIM");
  }

  // (b) circulationRatio at both ends of the closed range [1, 10], and just inside — realized
  // values, so a reader that silently clamped or defaulted would fail here rather than pass.
  struct CrCase {
    const char* tail;
    double expect;
    const char* what;
  };
  const std::vector<CrCase> crOk = {{R"(,"circulationRatio":1)", 1.0, "CR at the 1.0 floor"},
                                    {R"(,"circulationRatio":3.5)", 3.5, "CR 3.5"},
                                    {R"(,"circulationRatio":10)", 10.0, "CR at the 10.0 ceiling"}};
  for (const CrCase& c : crOk) {
    const std::optional<cryo::FloodedJetSpec> s = lowerWith(c.tail, c.what);
    check(s.has_value() && s->fromCycle && s->circulationRatio.has_value() &&
              *s->circulationRatio == c.expect,
          std::string("fromCycle/") + c.what + ": lowers VERBATIM (never clamped, never defaulted)");
  }

  // (c) The malformed from-cycle rows — CR out of range, CR on another drive, two or three drives
  // at once — now live in (3)'s SHARED parity table, because both readers reject them for the same
  // reason. Out-of-range CR is MALFORMED for the whole block, not a dropped key like
  // chfMultiplier: the engine never sees CR (resolution is the coupled layer's), so there is no
  // downstream guard behind those rows — a wrong CR is a wrong FLOW.

  // (e) THE CANONICAL DUMP carries the drive, so --check-input-vs-lower can still see it. A dump
  // that silently omitted `fromCycle` would make a from-cycle input and a drive-less one compare
  // EQUAL — the false-MATCH class the ihsBlock note in plate_cli_json.cpp records.
  cryo::plate::DesignLowerResult forDump;
  if (lowerFromCycleJet(baseBytes, R"(,"circulationRatio":2.5)", "dump", forDump) &&
      forDump.input.flooded.has_value() && forDump.input.flooded->jet.has_value()) {
    cryo::PlateSimInput& in = forDump.input;
    const nlohmann::json dumped = cryostudio::canonicalPlateInputJson(in);
    const nlohmann::json& jt = dumped["flooded"]["jet"];
    check(jt.contains("fromCycle") && jt["fromCycle"].get<bool>() == true,
          "fromCycle/dump: the canonical input dump carries `fromCycle`");
    check(jt.contains("circulationRatio") && jt["circulationRatio"].get<double>() == 2.5,
          "fromCycle/dump: …and the realized circulationRatio 2.5");
    check(!jt.contains("nozzleVelocity") && !jt.contains("volumetricFlow"),
          "fromCycle/dump: no authored drive key is emitted alongside it");
    // Present-IFF-ENGAGED: a velocity-driven spec emits NO fromCycle key at all, which is what
    // keeps every pre-E12γ dump byte-identical.
    cryo::PlateSimInput vel = in;
    vel.flooded->jet->fromCycle = false;
    vel.flooded->jet->circulationRatio.reset();
    vel.flooded->jet->nozzleVelocity = 1.0;
    const nlohmann::json velDump = cryostudio::canonicalPlateInputJson(vel);
    check(!velDump["flooded"]["jet"].contains("fromCycle") &&
              !velDump["flooded"]["jet"].contains("circulationRatio"),
          "fromCycle/dump: a velocity-driven spec emits NEITHER key (pre-E12γ bytes)");
  }
}

// (5) E12ε findings 5/6/7 — the complement of (3). Values that are STRUCTURALLY sound but
// ENGINE-invalid are PRESERVED by both readers, identically, and the engine is left to refuse
// them. THE DECISION, ONCE, FOR ALL THREE READERS: PRESERVE. Structure is the reader's, value is
// the engine's. Dropping an authored value is not "no opinion" — it is a different and MORE
// GENEROUS one: a dropped `chfMultiplier` promotes the spec off the override path and onto the
// CORRELATION path (up to the full 3.00x cap), a dropped zero drive hands authority to the other
// drive, and a dropped zero-extent target deletes an array the panel itself authors and warns
// about. Both readers must AGREE here too, or the CLI and the app solve different problems again.
void assertEngineInvalidValuesArePreserved() {
  struct Case {
    const char* label;
    const char* patch;
  };
  const std::vector<Case> cases = {
      {"F5 zero override",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"nozzleVelocity":1,"chfMultiplier":0})"},
      {"F5 negative override",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"nozzleVelocity":1,"chfMultiplier":-1})"},
      {"F7 zero-extent target",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0,"d":0.06},"nozzleVelocity":1})"},
      {"F7 fully empty target",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0,"d":0},"nozzleVelocity":1})"},
      {"F6 sole zero velocity",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"nozzleVelocity":0})"},
      {"F6 sole zero flow",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"volumetricFlow":0})"},
  };
  cryo::app::AppState base;
  configurePool(base);
  const std::string baseBytes = base.serializeDesign();
  for (const Case& c : cases) {
    nlohmann::ordered_json doc = nlohmann::ordered_json::parse(baseBytes);
    doc["plate"]["jet"] = nlohmann::ordered_json::parse(c.patch);
    const std::string bytes = doc.dump(2);

    cryo::DesignFile design;
    const cryo::DesignOpenResult opened = design.open(bytes);
    check(opened.ok, std::string("preserved/") + c.label + ": design re-opens", opened.error);
    if (!opened.ok) continue;
    const cryo::plate::DesignLowerResult lowered = cryo::plate::lowerDesign(design);
    check(lowered.ok, std::string("preserved/") + c.label + ": design lowers", lowered.error);
    if (!lowered.ok) continue;
    const bool loweredHasJet =
        lowered.input.flooded.has_value() && lowered.input.flooded->jet.has_value();
    check(loweredHasJet, std::string("preserved/") + c.label +
                             ": lowering KEEPS the array (the engine, not the reader, refuses)");

    cryo::app::AppState app;
    app.setPlateMesh(std::make_shared<cryo::TriangleMesh>(cryo::plate::generateSamplePlate()),
                     std::string(cryo::plate::kSampleMeshName));
    const cryo::app::AppState::LoadResult load = app.loadDesign(bytes);
    check(load.ok, std::string("preserved/") + c.label + ": the app loads it", load.error);
    const std::optional<cryo::PlateSimInput> appInput = app.plateInput();
    const bool appHasJet =
        appInput.has_value() && appInput->flooded.has_value() && appInput->flooded->jet.has_value();
    check(appHasJet == loweredHasJet,
          std::string("preserved/") + c.label +
              ": the app reader and the lowering reader agree (both PRESENT)");
    if (!appHasJet || !loweredHasJet) continue;
    // The two paths must carry the SAME authored value, not merely both carry something.
    check(cryostudio::canonicalPlateInputJson(*appInput) ==
              cryostudio::canonicalPlateInputJson(lowered.input),
          std::string("preserved/") + c.label + ": the two canonical inputs are byte-identical");
    // ... and the ENGINE is the one that refuses.
    const cryo::plate::JetChfResult verdict = cryo::plate::jetChfMultiplier(
        *lowered.input.flooded->jet, cryo::plate::JetChfSat{1205.8, 32.58, 177600, 0.008});
    check(!verdict.applied && verdict.multiplier == 1.0,
          std::string("preserved/") + c.label + ": the ENGINE hard-drops it — no credit");
  }
}

}  // namespace

int main() {
  assertJetAbsentUnchanged();
  assertJetCarried();
  assertFlowDriveAndOverrideCarried();
  assertJetCountUpperBoundCarried();
  assertFromCycleDriveCarried();
  assertMalformedBlocksStayAbsent();
  assertFromCycleLowersOnTheCliPath();
  assertEngineInvalidValuesArePreserved();
  if (failures == 0) std::printf("design_lower_jet: OK\n");
  return failures == 0 ? 0 : 1;
}
