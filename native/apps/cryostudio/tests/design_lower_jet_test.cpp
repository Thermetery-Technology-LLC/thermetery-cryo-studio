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
//   (2) JET-PRESENT lowering reproduces the app path field-for-field, including the drive XOR
//       both ways and the escape hatch;
//   (3) MALFORMED blocks stay ABSENT on both paths identically — the two readers (the app's
//       parseJetConfig and design_lower's carryJetSpec) are pinned EQUAL, which is what keeps a
//       one-sided edit to either from going unnoticed.
// ============================================================================================
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/app/app_state.hpp"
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

// (3) MALFORMED blocks: the two readers must agree, and both must leave the jet ABSENT rather than
// lower a spec the solve is guaranteed to refuse. Each case patches the SAVED design's plate.jet
// directly (the app's own writer can never emit these), then re-opens and lowers.
void assertMalformedBlocksStayAbsent() {
  struct Case {
    const char* label;
    const char* patch;  // the `plate.jet` object to splice in
  };
  const std::vector<Case> cases = {
      {"both drives",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"nozzleVelocity":1,"volumetricFlow":1e-4})"},
      {"neither drive",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06}})"},
      {"zero jets",
       R"({"jets":0,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"nozzleVelocity":1})"},
      {"negative standoff",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":-0.008,
           "target":{"x":0,"y":0,"w":0.06,"d":0.06},"nozzleVelocity":1})"},
      {"zero-extent target",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
           "target":{"x":0,"y":0,"w":0,"d":0.06},"nozzleVelocity":1})"},
      {"missing target",
       R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,"nozzleVelocity":1})"},
      {"not an object", R"("nope")"},
      // E12γ rows that BOTH readers reject, so they belong in the parity table. Each one leaves the
      // block with NO usable drive: the lowering reader refuses the malformed circulationRatio (and
      // therefore the whole block), while the app reader — which does not model the from-cycle
      // drive yet (R7) — sees neither nozzleVelocity nor volumetricFlow and refuses on the XOR.
      // Same verdict, and it stays the same verdict once R7 teaches the app reader the drive.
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

// (4) E12γ — THE FROM-CYCLE DRIVE ON THE LOWERING READER.
//
// WHY THIS IS ITS OWN FUNCTION, AND NOT ROWS IN (3). Every case here is one the two readers do NOT
// yet agree on, and pretending otherwise is exactly the vacuity this file exists to prevent. The
// from-cycle drive is the ENGINE half of E12γ (rulings R1-R3): the lowering reader learns it now
// because the legacy CLI is where an unresolved from-cycle spec must reach the engine and hard-drop
// VISIBLY (JET_CHF_DROPPED / fromCycleUnresolved) instead of vanishing. The app-side reader
// (cryo::app::parseJetConfig) and the authoring surface are R7 and land with the UI half; until
// they do, the app leaves a from-cycle block absent while this path carries it. That divergence is
// stated here rather than hidden by a weaker assertion, and these pins are the ones that will fail
// loudly if R7 lands a reader that disagrees on the RULES (range, XOR) rather than merely on
// whether it knows the drive at all.
// Lower a design whose `plate.jet` block is the from-cycle base with `tail` spliced in before the
// closing brace, writing the lowered input into `out`. Returns false when the design failed to
// re-open or lower at all (a louder failure than a refused jet block, and reported as one).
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

  // (c) The rejections this reader owns alone. Out-of-range CR is MALFORMED for the whole block,
  // not a dropped key like chfMultiplier: the engine never sees CR (resolution is the coupled
  // layer's), so there is no downstream guard behind this one — a wrong CR is a wrong FLOW.
  struct BadCase {
    const char* tail;
    const char* what;
  };
  const std::vector<BadCase> bad = {
      {R"(,"circulationRatio":10.0001)", "CR just past the ceiling"},
      {R"(,"circulationRatio":0.999)", "CR just under the floor"},
      {R"(,"circulationRatio":0)", "CR zero"},
      {R"(,"circulationRatio":-2)", "CR negative"},
      {R"(,"nozzleVelocity":1)", "fromCycle + velocity (two drives)"},
      {R"(,"volumetricFlow":0.0001)", "fromCycle + flow (two drives)"},
      {R"(,"nozzleVelocity":1,"volumetricFlow":0.0001)", "all three drives"},
  };
  for (const BadCase& c : bad) {
    check(!lowerWith(c.tail, c.what).has_value(),
          std::string("fromCycle/") + c.what + ": the block stays ABSENT (never a refused spec)");
  }

  // (d) circulationRatio WITHOUT the from-cycle drive is refused too — on a velocity-driven block
  // it can only ever be a misunderstanding, and silently ignoring it would let a user believe they
  // had scaled a flow they had not.
  {
    nlohmann::ordered_json doc = nlohmann::ordered_json::parse(baseBytes);
    doc["plate"]["jet"] = nlohmann::ordered_json::parse(
        R"({"jets":36,"nozzleDiameter":0.002,"pitch":0.01,"standoff":0.008,
            "target":{"x":0,"y":0,"w":0.06,"d":0.06},"nozzleVelocity":1,"circulationRatio":2})");
    cryo::DesignFile design;
    const cryo::DesignOpenResult opened = design.open(doc.dump(2));
    check(opened.ok, "fromCycle/CR-on-velocity: design re-opens", opened.error);
    if (opened.ok) {
      const cryo::plate::DesignLowerResult lowered = cryo::plate::lowerDesign(design);
      check(lowered.ok && lowered.input.flooded.has_value() &&
                !lowered.input.flooded->jet.has_value(),
            "fromCycle/CR-on-velocity: circulationRatio on a NON-from-cycle drive is malformed");
    }
  }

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

}  // namespace

int main() {
  assertJetAbsentUnchanged();
  assertJetCarried();
  assertFlowDriveAndOverrideCarried();
  assertMalformedBlocksStayAbsent();
  assertFromCycleLowersOnTheCliPath();
  if (failures == 0) std::printf("design_lower_jet: OK\n");
  return failures == 0 ? 0 : 1;
}
