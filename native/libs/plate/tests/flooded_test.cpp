// ============================================================================================
// flooded_test.cpp (labels cpu;plate) — E4/P2 flooded-pool closure integration tests, driven
// through simulatePlate (which also pins the dispatch: the E4/P1 FLOODED_POOL_UNAVAILABLE
// guard is gone). 1:1 transliteration of src/engine/plate/flooded/flooded.test.ts: a
// synthetic constant-property SatTable exactly the way the couple tests build theirs; the
// pool state it encodes (pr = 3e5/4e6 = 0.075, M = 102 g/mol, Tsat = Tdew = 250 K) sits
// inside the Cooper envelope. Warning MESSAGES are asserted byte-for-byte where the web test
// pins them (the native flooded warnings are byte-copies). Self-contained (no module-golden
// consumer — the orchestrator wires that at the gate).
// ============================================================================================
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "cryo/plate/design_lower.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "design_file.hpp"  // cryo::DesignFile (core/src on cryo_core's PUBLIC include path)
#include "flooded.hpp"      // warning factories (formatter byte pins)
#include "golden.hpp"

namespace cp = cryo::plate;
using cryo::PlateSimInput;
using cryo::PlateSimResult;
using cryo::SatTable;
using cryo::SimWarning;
using cryo::WarningSeverity;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

constexpr double TSAT = 250;
constexpr double POOL_P = 3e5;

SatTable syntheticTable() {
  const int n = 16;
  SatTable t;
  t.fluid = "TESTFLUID";
  t.Pcrit = 4e6;
  t.Tcrit = 374;
  t.molarMass = 0.102;
  t.P.resize(n);
  const double pLo = 5e4;
  const double pHi = 5e5;
  for (int i = 0; i < n; ++i)
    t.P[static_cast<std::size_t>(i)] =
        std::exp(std::log(pLo) + ((std::log(pHi) - std::log(pLo)) * i) / (n - 1));
  const auto c = [n](double v) { return std::vector<double>(static_cast<std::size_t>(n), v); };
  t.Tbubble = c(TSAT);
  t.Tdew = c(TSAT);
  t.hF = c(200000);
  t.hG = c(400000);
  t.rhoF = c(1200);
  t.rhoG = c(10);
  t.muF = c(2e-4);
  t.muG = c(1e-5);
  t.kF = c(0.09);
  t.kG = c(0.012);
  t.cpF = c(1400);
  t.cpG = c(900);
  t.sigma = c(0.01);
  return t;
}

/// Base flooded input on a 20×20×10 mm solid box. hCoolant/Tcoolant are set to INVALID values
/// on purpose: floodedPool must not read (or validate) them.
PlateSimInput boxInput() {
  PlateSimInput in;
  in.mesh = cp::makeBoxMesh({0, 0, 0}, {0.02, 0.02, 0.01});
  in.voxelSize = 1e-3;
  in.material = {"copper", 390};
  in.hCoolant = 0;
  in.Tcoolant = std::numeric_limits<double>::quiet_NaN();
  in.wettedMode = cryo::WettedMode::FloodedPool;
  in.floodLevel = 0.5;
  in.floodVaporH = 40;
  in.flooded = cryo::FloodedPoolSpec{"TESTFLUID", POOL_P, std::nullopt};
  in.load.sources.push_back({0.005, 0.005, 0.01, 0.01, 100, std::nullopt});
  return in;
}

bool hasCode(const PlateSimResult& r, const std::string& code) {
  for (const SimWarning& w : r.warnings)
    if (w.code == code) return true;
  return false;
}

const SimWarning* findCode(const PlateSimResult& r, const std::string& code) {
  for (const SimWarning& w : r.warnings)
    if (w.code == code) return &w;
  return nullptr;
}

// --- sample plate closure ---------------------------------------------------------------------
void samplePlateClosure() {
  PlateSimInput input = boxInput();
  input.mesh = cp::generateSamplePlate();
  input.load.sources.clear();
  input.load.sources.push_back({0.01, 0.01, 0.04, 0.04, 200, std::nullopt});
  const PlateSimResult result = cp::simulatePlate(input, syntheticTable());

  check(result.ok, "sample plate: ok", result.error.value_or(""));
  check(!result.error.has_value(), "sample plate: no error");
  // Converged: the best-iterate fallback warning must NOT be present.
  check(!hasCode(result, "FLOODED_OUTER_NOT_CONVERGED"),
        "sample plate: converged within the outer cap");
  // The E4/P1 guard is gone and the invalid hCoolant/Tcoolant were ignored.
  check(!hasCode(result, "FLOODED_POOL_UNAVAILABLE"), "sample plate: E4/P1 guard is gone");
  check(!hasCode(result, "BAD_COOLANT_BC"), "sample plate: invalid hCoolant/Tcoolant ignored");
  // Pool state is inside the Cooper envelope.
  check(!hasCode(result, "COOPER_RANGE"), "sample plate: inside the Cooper envelope");

  // Physics sanity: the plate runs above Tsat and heat leaves at Tsat.
  check(result.Tmax > TSAT, "sample plate: Tmax above Tsat");
  check(result.TbaseAvg > TSAT, "sample plate: TbaseAvg above Tsat");
  check(std::abs(result.totalPower - 200) < 0.5e-6, "sample plate: totalPower ~ 200 W");
  check(result.energyBalance.relError < 0.05, "sample plate: energy balance closes < 5%",
        std::to_string(result.energyBalance.relError));
  // Rjc is referenced to the pool Tsat (NOT the NaN Tcoolant).
  check(std::isfinite(result.Rjc), "sample plate: Rjc finite (referenced to Tsat)");
  check(result.Rjc > 0, "sample plate: Rjc positive");
}

// --- box cases ----------------------------------------------------------------------------------
void boxCases() {
  // deterministic: two identical runs give identical fields.
  {
    const PlateSimResult a = cp::simulatePlate(boxInput(), syntheticTable());
    const PlateSimResult b = cp::simulatePlate(boxInput(), syntheticTable());
    check(a.ok, "determinism: run ok", a.error.value_or(""));
    const bool tmaxSame = std::memcmp(&a.Tmax, &b.Tmax, sizeof(double)) == 0;
    check(tmaxSame, "determinism: Tmax byte-identical");
    const bool fieldSame =
        a.T.size() == b.T.size() &&
        (a.T.empty() ||
         std::memcmp(a.T.data(), b.T.data(), a.T.size() * sizeof(float)) == 0);
    check(fieldSame, "determinism: T field byte-identical");
  }

  // monotone sanity: a higher flood level lowers the peak temperature at the same load.
  {
    PlateSimInput lowIn = boxInput();
    lowIn.floodLevel = 0.3;
    lowIn.floodVaporH = 0;
    PlateSimInput highIn = boxInput();
    highIn.floodLevel = 0.9;
    highIn.floodVaporH = 0;
    const PlateSimResult low = cp::simulatePlate(lowIn, syntheticTable());
    const PlateSimResult high = cp::simulatePlate(highIn, syntheticTable());
    check(low.ok, "monotone: low-level run ok", low.error.value_or(""));
    check(high.ok, "monotone: high-level run ok", high.error.value_or(""));
    check(high.Tmax < low.Tmax, "monotone: higher level → lower Tmax",
          std::to_string(high.Tmax) + " vs " + std::to_string(low.Tmax));
  }

  // out-of-range floodLevel is clamped (warning + same field as the clamped value).
  {
    PlateSimInput clampedIn = boxInput();
    clampedIn.floodLevel = 1.5;
    PlateSimInput unitIn = boxInput();
    unitIn.floodLevel = 1;
    const PlateSimResult clamped = cp::simulatePlate(clampedIn, syntheticTable());
    const PlateSimResult unit = cp::simulatePlate(unitIn, syntheticTable());
    check(clamped.ok, "clamp: run ok", clamped.error.value_or(""));
    const SimWarning* w = findCode(clamped, "FLOOD_LEVEL_CLAMPED");
    check(w != nullptr, "clamp: FLOOD_LEVEL_CLAMPED present");
    if (w) {
      check(w->severity == WarningSeverity::Warning, "clamp: severity warning");
      check(w->message == "flood level 1.50 is outside 0..1 — clamped to 1.00",
            "clamp: message byte-matches the web", w->message);
    }
    check(!hasCode(unit, "FLOOD_LEVEL_CLAMPED"), "clamp: level 1 does not warn");
    const bool same = std::memcmp(&clamped.Tmax, &unit.Tmax, sizeof(double)) == 0;
    check(same, "clamp: clamped field equals the level-1 field");
  }

  // level 0 + adiabatic vapor space → critical FLOODED_NO_WETTED, no solve.
  {
    PlateSimInput in = boxInput();
    in.floodLevel = 0;
    in.floodVaporH = 0;
    const PlateSimResult result = cp::simulatePlate(in, syntheticTable());
    check(!result.ok, "no-wetted: ok is false");
    const SimWarning* w = findCode(result, "FLOODED_NO_WETTED");
    check(w != nullptr, "no-wetted: FLOODED_NO_WETTED present");
    if (w) {
      check(w->severity == WarningSeverity::Critical, "no-wetted: severity critical");
      check(w->message ==
                "flood level leaves no submerged faces and the vapor space is adiabatic "
                "(floodVaporH = 0) — nothing to solve",
            "no-wetted: message byte-matches the web", w->message);
      check(result.error == std::optional<std::string>(w->message),
            "no-wetted: result.error is the warning message");
    }
  }

  // level 0 + vaporH > 0 → vapor-only solve with FLOODED_NO_SUBMERGED warning.
  {
    PlateSimInput in = boxInput();
    in.floodLevel = 0;
    in.floodVaporH = 50;
    const PlateSimResult result = cp::simulatePlate(in, syntheticTable());
    check(result.ok, "vapor-only: ok", result.error.value_or(""));
    const SimWarning* w = findCode(result, "FLOODED_NO_SUBMERGED");
    check(w != nullptr, "vapor-only: FLOODED_NO_SUBMERGED present");
    if (w) {
      check(w->severity == WarningSeverity::Warning, "vapor-only: severity warning");
      check(w->message ==
                "flood level leaves no submerged faces — solving vapor-space convection only",
            "vapor-only: message byte-matches the web", w->message);
    }
    check(result.Tmax > TSAT, "vapor-only: Tmax above Tsat");
    // No Picard loop ran, so it can never report a non-converged outer loop.
    check(!hasCode(result, "FLOODED_OUTER_NOT_CONVERGED"),
          "vapor-only: no outer-loop warning possible");
  }

  // missing flooded spec → critical FLOODED_SOURCE_MISSING (even with a table supplied).
  {
    PlateSimInput in = boxInput();
    in.flooded.reset();
    const PlateSimResult result = cp::simulatePlate(in, syntheticTable());
    check(!result.ok, "source-missing: ok is false");
    const SimWarning* w = findCode(result, "FLOODED_SOURCE_MISSING");
    check(w != nullptr, "source-missing: FLOODED_SOURCE_MISSING present");
    if (w) {
      check(w->severity == WarningSeverity::Critical, "source-missing: severity critical");
      check(w->message ==
                "floodedPool pool source unresolved — set manual refrigerant + pressure or "
                "solve the cycle first",
            "source-missing: message byte-matches the web", w->message);
    }
  }

  // missing saturation table → critical FLOODED_TABLE_MISSING.
  {
    const PlateSimResult result = cp::simulatePlate(boxInput(), std::nullopt);
    check(!result.ok, "table-missing: ok is false");
    const SimWarning* w = findCode(result, "FLOODED_TABLE_MISSING");
    check(w != nullptr, "table-missing: FLOODED_TABLE_MISSING present");
    if (w) {
      check(w->severity == WarningSeverity::Critical, "table-missing: severity critical");
      check(w->message ==
                "floodedPool needs a pool refrigerant and pressure — saturation table "
                "unavailable",
            "table-missing: message byte-matches the web", w->message);
    }
  }

  // a load far above Zuber CHF fires a critical FLOODED_CHF_MARGIN.
  {
    // Fully flooded box, 2 kW on a 4 cm² footprint: average pool flux ≈ 1.7 MW/m² vs
    // q_CHF ≈ 0.27 MW/m² for the synthetic fluid — ratio far above 1.
    PlateSimInput in = boxInput();
    in.floodLevel = 1;
    in.floodVaporH = 0;
    in.load.sources.clear();
    in.load.sources.push_back({0.005, 0.005, 0.01, 0.01, 2000, std::nullopt});
    const PlateSimResult result = cp::simulatePlate(in, syntheticTable());
    const SimWarning* w = findCode(result, "FLOODED_CHF_MARGIN");
    check(w != nullptr, "chf: FLOODED_CHF_MARGIN present");
    if (w) {
      check(w->severity == WarningSeverity::Critical, "chf: severity critical");
      check(w->message.find(
                "% of Zuber CHF — fin-tip dryout risk (threshold check, not a prediction)") !=
                std::string::npos,
            "chf: message carries the pinned suffix", w->message);
    }
  }

  // pool state outside the Cooper envelope → COOPER_RANGE info, once.
  {
    // molarMass 0.001 kg/mol → 1 g/mol, below the M ∈ [2, 200] envelope.
    SatTable table = syntheticTable();
    table.molarMass = 0.001;
    const PlateSimResult result = cp::simulatePlate(boxInput(), table);
    int hits = 0;
    const SimWarning* w = nullptr;
    for (const SimWarning& x : result.warnings) {
      if (x.code == "COOPER_RANGE") {
        hits++;
        w = &x;
      }
    }
    check(hits == 1, "cooper-range: emitted exactly once", std::to_string(hits));
    if (w) {
      check(w->severity == WarningSeverity::Info, "cooper-range: severity info");
      check(w->message ==
                "pool state outside the Cooper envelope (pr 0.001-0.9, M 2-200 g/mol) — "
                "extrapolated",
            "cooper-range: message byte-matches the web", w->message);
    }
  }
}

// Gate-P2 review fixes: byte-pin the formatter paths against Node ground truth (values below
// were produced by the repo Node, v24). toFixed decimal-TIE cases are the JS-vs-printf
// divergence the tie-aware native toFixed closes (1.125 → "1.13" where %.2f gives "1.12");
// false-ties (2.675, 1.005) must stay on the %.2f path; the OUTER template pins the
// wall-field-residual relabel + the toExponential zero-strip in one string.
void formatterParity() {
  using cryo::plate::floodedOuterNotConverged;
  using cryo::plate::floodLevelClamped;
  const auto msg = [](const SimWarning& w) { return w.message; };
  check(msg(floodLevelClamped(1.125, 1.0)) ==
            "flood level 1.13 is outside 0..1 — clamped to 1.00",
        "toFixed tie 1.125 → 1.13 (JS half-away-from-zero)", msg(floodLevelClamped(1.125, 1.0)));
  check(msg(floodLevelClamped(78.125, 1.0)) ==
            "flood level 78.13 is outside 0..1 — clamped to 1.00",
        "toFixed tie 78.125 → 78.13", msg(floodLevelClamped(78.125, 1.0)));
  check(msg(floodLevelClamped(-0.125, 0.0)) ==
            "flood level -0.13 is outside 0..1 — clamped to 0.00",
        "toFixed tie -0.125 → -0.13 (magnitude rule)", msg(floodLevelClamped(-0.125, 0.0)));
  check(msg(floodLevelClamped(1.375, 1.0)) ==
            "flood level 1.38 is outside 0..1 — clamped to 1.00",
        "toFixed tie 1.375 → 1.38 (even agrees)", msg(floodLevelClamped(1.375, 1.0)));
  check(msg(floodLevelClamped(2.675, 1.0)) ==
            "flood level 2.67 is outside 0..1 — clamped to 1.00",
        "toFixed false-tie 2.675 → 2.67 (true expansion below the tie)",
        msg(floodLevelClamped(2.675, 1.0)));
  check(msg(floodLevelClamped(1.005, 1.0)) ==
            "flood level 1.00 is outside 0..1 — clamped to 1.00",
        "toFixed false-tie 1.005 → 1.00", msg(floodLevelClamped(1.005, 1.0)));
  check(msg(floodedOuterNotConverged(0.23, 12)) ==
            "flooded pool: Outer CHT loop did not converge after 12 iterations (wall-field "
            "residual 2.30e-1 K) — reporting the best-iterate fallback rather than a converged "
            "solution.",
        "OUTER_NOT_CONVERGED template (relabel + exponent strip)",
        msg(floodedOuterNotConverged(0.23, 12)));
}

// Gate-P2 review fix (MAJOR): design lowering ignores the channels config in floodedPool mode
// (web-parity — effectiveChannelSpec is null in flooded mode; the E1 march never runs). A
// flooded design carrying a stale ENABLED channels config must (a) lower with channels ABSENT
// and the pool spec set, and (b) when the pool source itself is unresolvable, fail with the
// FLOODED diagnosis — never the channels one the web would not produce.
void floodedLoweringIgnoresChannels() {
  const auto designJson = [](const char* refrigerantField) {
    // R"json(...)json" delimiter: the mesh name contains the sequence `)"`.
    return std::string(R"json({"version": 5, "app": "cryo-studio", "nodes": [], "edges": [],
      "plate": {"wettedMode": "floodedPool", "floodLevel": 0.5,
        "meshName": "Sample cold plate (procedural)",
        "channels": {"enabled": true, "source": "manual",)json") +
           refrigerantField +
           R"json( "mdotManual": 0.005, "inletPressureManual": 300000,
             "inletQualityManual": 0.2,
             "inlet": {"shape": "box", "min": [0,0,0], "max": [0.01,0.01,0.01]},
             "outlet": {"shape": "box", "min": [0.05,0,0], "max": [0.06,0.01,0.01]}}}})json";
  };
  {
    cryo::DesignFile d;
    const auto opened = d.open(designJson(R"("refrigerantManual": "R134a",)"));
    check(opened.ok, "flooded-lowering: enabled-channels design opens", opened.error);
    const cp::DesignLowerResult low = cp::lowerDesign(d, std::nullopt);
    check(low.ok, "flooded-lowering: lowers despite enabled channels", low.error);
    check(!low.input.channels.has_value(),
          "flooded-lowering: channels ABSENT (flooded replaces the E1 march)");
    check(low.input.flooded.has_value() && low.input.flooded->refrigerant == "R134a" &&
              low.input.flooded->pressure == 300000.0,
          "flooded-lowering: pool spec assembled from the manual source keys");
    check(low.needsSatTable, "flooded-lowering: needsSatTable for the pool");
  }
  {
    cryo::DesignFile d;
    const auto opened = d.open(designJson(""));  // refrigerantManual unset
    check(opened.ok, "flooded-lowering: no-refrigerant design opens", opened.error);
    const cp::DesignLowerResult low = cp::lowerDesign(d, std::nullopt);
    check(!low.ok, "flooded-lowering: unresolvable pool source fails loudly");
    check(low.error.find("floodedPool wetted mode") != std::string::npos,
          "flooded-lowering: the error is the FLOODED diagnosis, not the channels one",
          low.error);
  }
}

// ---------------------------------------------------------------------------------------------
// E4/P3 M2 — level-from-charge inverse (flooded.chargeInverse); transliteration of the
// flooded.test.ts 'level-from-charge inverse via runPlateSim' describe.
// ---------------------------------------------------------------------------------------------

/// Composite "finned" geometry with real free volume in its bounding box: a 20×20×2 mm base
/// plate plus an 8×8×8 mm pillar. At voxelSize 1 mm the grid is 20×20×10; layers k = 0..1 are
/// fully solid (zero free volume) and layers k = 2..9 hold (400 − 64)·1e-9 = 3.36e-7 m³ each
/// ⇒ V_total = 2.688e-6 m³. With ρf = 1200 / ρg = 10 the interior-level target window is
/// roughly (2.7e-5, 1.4e-3) kg depending on the swell.
cryo::TriangleMesh makeFinMesh() {
  const cryo::TriangleMesh base = cp::makeBoxMesh({0, 0, 0}, {0.02, 0.02, 0.002});
  const cryo::TriangleMesh pillar = cp::makeBoxMesh({0.006, 0.006, 0.002}, {0.014, 0.014, 0.01});
  cryo::TriangleMesh mesh;
  mesh.positions.reserve(base.positions.size() + pillar.positions.size());
  mesh.positions.insert(mesh.positions.end(), base.positions.begin(), base.positions.end());
  mesh.positions.insert(mesh.positions.end(), pillar.positions.begin(), pillar.positions.end());
  return mesh;
}

/// External inventory used by every charge case, kg.
constexpr double EXTERNAL_KG = 1e-3;

/// chargeInverse input on the finned geometry. floodVaporH 0 keeps the pool duty equal to the
/// applied load (no vapor-space leak), and floodLevel is set to a decoy value the inverse
/// must IGNORE.
PlateSimInput chargeInput(double commandedKg, double power) {
  PlateSimInput in = boxInput();
  in.mesh = makeFinMesh();
  in.floodLevel = 0.2;
  in.floodVaporH = 0;
  in.load.sources.clear();
  in.load.sources.push_back({0.005, 0.005, 0.01, 0.01, power, std::nullopt});
  in.flooded = cryo::FloodedPoolSpec{
      "TESTFLUID", POOL_P, cryo::FloodedChargeInverse{commandedKg, EXTERNAL_KG, 0.005}};
  return in;
}

int countCode(const PlateSimResult& r, const std::string& code) {
  int hits = 0;
  for (const SimWarning& w : r.warnings)
    if (w.code == code) hits++;
  return hits;
}

void chargeInverseCases() {
  // result.flooded is ABSENT on the M1 user-set-level path (P2 byte-stability rule).
  {
    const PlateSimResult result = cp::simulatePlate(boxInput(), syntheticTable());
    check(result.ok, "charge M1: run ok", result.error.value_or(""));
    check(!result.flooded.has_value(), "charge M1: result.flooded absent");
  }

  // interior charge lands a level in (0, 1) with converged readouts and exact charge closure.
  {
    // Target ≈ 5.5e-4 kg ⇒ level ≈ 0.5 at the ~0.56 swell of a 100 W pool.
    const double commanded = EXTERNAL_KG + 5.5e-4;
    const PlateSimResult result = cp::simulatePlate(chargeInput(commanded, 100), syntheticTable());

    check(result.ok, "charge interior: ok", result.error.value_or(""));
    check(!result.error.has_value(), "charge interior: no error");
    check(result.flooded.has_value(), "charge interior: result.flooded present");
    if (!result.flooded.has_value()) return;
    const cryo::FloodedChargeResult& fl = *result.flooded;
    check(fl.converged, "charge interior: converged");
    check(!hasCode(result, "FLOODED_LEVEL_NOT_CONVERGED"), "charge interior: no cap warning");
    check(!hasCode(result, "FLOODED_CHARGE_INSUFFICIENT"), "charge interior: no insufficient");
    check(!hasCode(result, "FLOODED_OVERCHARGED"), "charge interior: no overcharged");

    check(fl.levelFraction > 0.35, "charge interior: level > 0.35",
          std::to_string(fl.levelFraction));
    check(fl.levelFraction < 0.65, "charge interior: level < 0.65",
          std::to_string(fl.levelFraction));
    check(fl.outerIterations >= 1, "charge interior: iterations >= 1");
    check(fl.outerIterations <= 6, "charge interior: iterations <= 6");
    check(fl.swellFraction > 0.3, "charge interior: swell > 0.3",
          std::to_string(fl.swellFraction));
    check(fl.swellFraction < 0.8, "charge interior: swell < 0.8",
          std::to_string(fl.swellFraction));

    // Charge balance closes exactly at the reported level (bisection resolution).
    check(std::abs(fl.liquidMassKg + fl.vaporMassKg - (commanded - EXTERNAL_KG)) < 1e-8,
          "charge interior: charge balance closes",
          std::to_string(fl.liquidMassKg + fl.vaporMassKg));
    check(fl.liquidMassKg > 0, "charge interior: liquid mass > 0");
    check(fl.vaporMassKg > 0, "charge interior: vapor mass > 0");

    // levelHeightM reference: kminSolid·dx + level·(solid z-extent); kminSolid = 0 here, so
    // it is levelFraction × 10 mm.
    check(std::abs(fl.levelHeightM - fl.levelFraction * 0.01) < 0.5e-12,
          "charge interior: levelHeightM = level × 10 mm", std::to_string(fl.levelHeightM));
    check(fl.chfRatio >= 0, "charge interior: chfRatio >= 0");
    check(std::isfinite(fl.chfRatio), "charge interior: chfRatio finite");

    // Physics sanity: the plate still runs above Tsat and closes the balance.
    check(result.Tmax > TSAT, "charge interior: Tmax above Tsat");
    check(result.energyBalance.relError < 0.05, "charge interior: energy balance < 5%",
          std::to_string(result.energyBalance.relError));
  }

  // IGNORES input.floodLevel when chargeInverse is present (the inverse owns the level).
  {
    const double commanded = EXTERNAL_KG + 5.5e-4;
    PlateSimInput inA = chargeInput(commanded, 100);
    inA.floodLevel = 0.05;
    PlateSimInput inB = chargeInput(commanded, 100);
    inB.floodLevel = 0.95;
    const PlateSimResult a = cp::simulatePlate(inA, syntheticTable());
    const PlateSimResult b = cp::simulatePlate(inB, syntheticTable());
    check(a.ok, "charge decoy: a ok", a.error.value_or(""));
    check(b.ok, "charge decoy: b ok", b.error.value_or(""));
    check(a.flooded.has_value() && b.flooded.has_value(), "charge decoy: readouts present");
    if (a.flooded && b.flooded) {
      check(b.flooded->levelFraction == a.flooded->levelFraction,
            "charge decoy: identical level regardless of floodLevel");
    }
    const bool tmaxSame = std::memcmp(&a.Tmax, &b.Tmax, sizeof(double)) == 0;
    check(tmaxSame, "charge decoy: identical Tmax");
    // And an out-of-range decoy level must NOT produce the clamp warning.
    PlateSimInput inC = chargeInput(commanded, 100);
    inC.floodLevel = 7;
    const PlateSimResult c = cp::simulatePlate(inC, syntheticTable());
    check(!hasCode(c, "FLOOD_LEVEL_CLAMPED"), "charge decoy: no clamp warning at level 7");
    check(c.flooded.has_value() && a.flooded.has_value() &&
              c.flooded->levelFraction == a.flooded->levelFraction,
          "charge decoy: out-of-range decoy still ignored");
  }

  // MONOTONICITY: commandedKg up ⇒ levelFraction up (3 charges, fixed load).
  {
    const double targets[] = {2e-4, 5.5e-4, 1e-3};
    double levels[3];
    for (int i = 0; i < 3; ++i) {
      const PlateSimResult r =
          cp::simulatePlate(chargeInput(EXTERNAL_KG + targets[i], 100), syntheticTable());
      check(r.ok, "charge monotone: run ok", r.error.value_or(""));
      check(r.flooded.has_value(), "charge monotone: readouts present");
      check(!hasCode(r, "FLOODED_OVERCHARGED"), "charge monotone: no overcharged");
      check(!hasCode(r, "FLOODED_CHARGE_INSUFFICIENT"), "charge monotone: no insufficient");
      levels[i] = r.flooded.has_value() ? r.flooded->levelFraction : -1;
    }
    check(levels[0] > 0, "charge monotone: first level > 0");
    check(levels[1] > levels[0], "charge monotone: level rises with charge (1)");
    check(levels[2] > levels[1], "charge monotone: level rises with charge (2)");
    check(levels[2] < 1, "charge monotone: last level < 1");
  }

  // MONOTONICITY: applied load up ⇒ levelFraction up at fixed charge (Zivi swell). More duty
  // → higher x_char → more void → lower ρ_mix → the same liquid mass needs a taller column.
  // Verified sign of THIS implementation.
  {
    const double commanded = EXTERNAL_KG + 5.5e-4;
    const double loads[] = {60, 150, 250};
    double levels[3];
    double swells[3];
    for (int i = 0; i < 3; ++i) {
      const PlateSimResult r =
          cp::simulatePlate(chargeInput(commanded, loads[i]), syntheticTable());
      check(r.ok, "duty monotone: run ok", r.error.value_or(""));
      check(r.flooded.has_value(), "duty monotone: readouts present");
      check(!hasCode(r, "FLOODED_OVERCHARGED"), "duty monotone: no overcharged");
      levels[i] = r.flooded.has_value() ? r.flooded->levelFraction : -1;
      swells[i] = r.flooded.has_value() ? r.flooded->swellFraction : -1;
    }
    check(levels[1] > levels[0], "duty monotone: level rises with load (1)");
    check(levels[2] > levels[1], "duty monotone: level rises with load (2)");
    // The driver is the swell itself — it must rise with the load too.
    check(swells[1] > swells[0], "duty monotone: swell rises with load (1)");
    check(swells[2] > swells[1], "duty monotone: swell rises with load (2)");
  }

  // insufficient charge + vapor-space h: level 0, pinned critical warning, vapor-only solve.
  {
    // external (1e-3) exceeds commanded (5e-4) ⇒ no liquid left for the pool.
    PlateSimInput in = chargeInput(5e-4, 100);
    in.floodVaporH = 40;
    const PlateSimResult result = cp::simulatePlate(in, syntheticTable());
    check(result.ok, "charge insufficient: ok", result.error.value_or(""));
    check(countCode(result, "FLOODED_CHARGE_INSUFFICIENT") == 1,
          "charge insufficient: warning exactly once");
    const SimWarning* w = findCode(result, "FLOODED_CHARGE_INSUFFICIENT");
    if (w) {
      check(w->severity == WarningSeverity::Critical, "charge insufficient: severity critical");
      check(w->message ==
                "commanded charge leaves no liquid in the evaporator (external inventory "
                "exceeds the commanded total) — flood level 0",
            "charge insufficient: message byte-matches the web", w->message);
    }
    // The P2 degenerate path took over (vapor-only conduction solve).
    check(hasCode(result, "FLOODED_NO_SUBMERGED"), "charge insufficient: vapor-only solve");
    check(result.flooded.has_value(), "charge insufficient: readouts present");
    if (result.flooded) {
      const cryo::FloodedChargeResult& fl = *result.flooded;
      check(fl.levelFraction == 0, "charge insufficient: level 0");
      check(fl.converged, "charge insufficient: converged");
      check(fl.liquidMassKg == 0, "charge insufficient: liquid 0");
      check(fl.vaporMassKg > 0, "charge insufficient: vapor > 0");
      check(fl.swellFraction == 0, "charge insufficient: swell 0");
      check(fl.chfRatio == 0, "charge insufficient: chfRatio 0");
    }
  }

  // insufficient charge + adiabatic vapor space: pinned warning then the P2 no-wetted failure.
  {
    const PlateSimResult result = cp::simulatePlate(chargeInput(5e-4, 100), syntheticTable());
    check(!result.ok, "charge insufficient adiabatic: ok is false");
    check(hasCode(result, "FLOODED_CHARGE_INSUFFICIENT"),
          "charge insufficient adiabatic: insufficient warning");
    check(hasCode(result, "FLOODED_NO_WETTED"),
          "charge insufficient adiabatic: no-wetted failure");
    check(result.error ==
              std::optional<std::string>(
                  "flood level leaves no submerged faces and the vapor space is adiabatic "
                  "(floodVaporH = 0) — nothing to solve"),
          "charge insufficient adiabatic: error is the no-wetted message",
          result.error.value_or(""));
    // No usable iterate ⇒ no charge readouts on the error result.
    check(!result.flooded.has_value(), "charge insufficient adiabatic: no readouts");
  }

  // overcharged: level pins to 1 with the pinned warning and a full liquid column.
  {
    const PlateSimResult result = cp::simulatePlate(chargeInput(0.05, 100), syntheticTable());
    check(result.ok, "charge overcharged: ok", result.error.value_or(""));
    check(countCode(result, "FLOODED_OVERCHARGED") == 1,
          "charge overcharged: warning exactly once");
    const SimWarning* w = findCode(result, "FLOODED_OVERCHARGED");
    if (w) {
      check(w->severity == WarningSeverity::Warning, "charge overcharged: severity warning");
      check(w->message ==
                "commanded charge exceeds the evaporator free volume — flood level 1 (liquid "
                "backing up the suction line is not modeled)",
            "charge overcharged: message byte-matches the web", w->message);
    }
    check(result.flooded.has_value(), "charge overcharged: readouts present");
    if (result.flooded) {
      const cryo::FloodedChargeResult& fl = *result.flooded;
      check(fl.levelFraction == 1, "charge overcharged: level 1");
      check(fl.converged, "charge overcharged: converged");
      check(fl.vaporMassKg == 0, "charge overcharged: vapor 0");
      check(fl.liquidMassKg > 0, "charge overcharged: liquid > 0");
      check(std::abs(fl.levelHeightM - 0.01) < 0.5e-12,
            "charge overcharged: levelHeightM = 10 mm", std::to_string(fl.levelHeightM));
    }
  }

  // is deterministic: two identical chargeInverse runs give identical readouts and fields.
  {
    const double commanded = EXTERNAL_KG + 5.5e-4;
    const PlateSimResult a = cp::simulatePlate(chargeInput(commanded, 100), syntheticTable());
    const PlateSimResult b = cp::simulatePlate(chargeInput(commanded, 100), syntheticTable());
    check(a.ok, "charge determinism: run ok", a.error.value_or(""));
    check(a.flooded.has_value() && b.flooded.has_value(),
          "charge determinism: readouts present");
    if (a.flooded && b.flooded) {
      const cryo::FloodedChargeResult& fa = *a.flooded;
      const cryo::FloodedChargeResult& fb = *b.flooded;
      const bool same = fa.levelFraction == fb.levelFraction &&
                        fa.levelHeightM == fb.levelHeightM &&
                        fa.swellFraction == fb.swellFraction &&
                        fa.liquidMassKg == fb.liquidMassKg &&
                        fa.vaporMassKg == fb.vaporMassKg && fa.chfRatio == fb.chfRatio &&
                        fa.outerIterations == fb.outerIterations &&
                        fa.converged == fb.converged;
      check(same, "charge determinism: identical readouts");
    }
    const bool tmaxSame = std::memcmp(&a.Tmax, &b.Tmax, sizeof(double)) == 0;
    check(tmaxSame, "charge determinism: Tmax byte-identical");
    const bool fieldSame =
        a.T.size() == b.T.size() &&
        (a.T.empty() || std::memcmp(a.T.data(), b.T.data(), a.T.size() * sizeof(float)) == 0);
    check(fieldSame, "charge determinism: T field byte-identical");
  }
}

// ---------------------------------------------------------------------------
// v0.7 cross-solve warm start (input.warmStart) — the Tsat-inversion singularity guard
// ---------------------------------------------------------------------------

/// A synthetic table pinned at an arbitrary Tsat, so a pair of solves can model two candidates
/// whose pools differ (the coupled search re-solves the cycle per candidate, so each candidate
/// carries its OWN pool pressure and therefore its own Tsat).
SatTable tableAtTsat(double Tsat) {
  SatTable t = syntheticTable();
  t.Tbubble.assign(t.Tbubble.size(), Tsat);
  t.Tdew.assign(t.Tdew.size(), Tsat);
  return t;
}

/// Exact field equality (the web test's `Array.from(a.T)).toEqual(Array.from(b.T))`).
bool fieldsEqual(const PlateSimResult& a, const PlateSimResult& b) {
  return a.T.size() == b.T.size() &&
         (a.T.empty() || std::memcmp(a.T.data(), b.T.data(), a.T.size() * sizeof(float)) == 0);
}

/// The v0.7 warm start widened back to f64 exactly as the coupled orchestrator does it
/// (PlateSimResult.T is f32 by the published-rounding contract).
cryo::PlateWarmStart warmFrom(const PlateSimResult& r) {
  return cryo::PlateWarmStart{std::vector<double>(r.T.begin(), r.T.end())};
}

// The coupled orchestrator hands candidate N-1's temperature field to candidate N. Stepping
// low-load -> high-load raises Tsat ABOVE every wall temperature in the previous field, so the
// Cooper gate dT = w - Tsat > 0 is false at EVERY submerged face, no Robin entry is emitted, and
// (with an adiabatic vapor space) the conduction system is singular. The guard rejects such a
// field and runs the cold uniform-flux bootstrap instead.
void warmStartTsatInversionCases() {
  // ADIABATIC_VAPOR: floodVaporH 0 + floodLevel 0.6 (the coupled-1mm design's settings).
  const auto adiabaticVapor = []() {
    PlateSimInput in = boxInput();
    in.floodVaporH = 0;
    in.floodLevel = 0.6;
    return in;
  };

  // (1) a warm field entirely BELOW the new Tsat falls back to the cold bootstrap (was: singular).
  {
    // Candidate N-1 at a COLD pool (Tsat 250 K).
    const PlateSimResult low = cp::simulatePlate(adiabaticVapor(), tableAtTsat(250));
    check(low.ok, "warm-guard: cold-pool candidate ok", low.error.value_or(""));
    // Candidate N at a HOTTER pool (Tsat 300 K) — its Tsat is above low's entire wall field.
    const PlateSimResult cold = cp::simulatePlate(adiabaticVapor(), tableAtTsat(300));
    check(cold.ok, "warm-guard: hot-pool cold-bootstrap ok", cold.error.value_or(""));

    PlateSimInput warmIn = adiabaticVapor();
    warmIn.warmStart = warmFrom(low);
    const PlateSimResult warm = cp::simulatePlate(warmIn, tableAtTsat(300));
    // Pre-guard this returned ok:false with "No Robin faces: the conduction system is singular"
    // plus ISOLATED_SOLID / NO_CONVERGENCE / POWER_DROPPED.
    check(warm.ok, "warm-guard: inverted warm start solves ok", warm.error.value_or(""));
    check(!warm.error.has_value(), "warm-guard: inverted warm start has no error");
    check(!hasCode(warm, "NO_CONVERGENCE"), "warm-guard: no NO_CONVERGENCE");
    check(!hasCode(warm, "ISOLATED_SOLID"), "warm-guard: no ISOLATED_SOLID");
    // The fallback reduces to the cold bootstrap EXACTLY — same field, byte for byte.
    check(std::memcmp(&warm.Tmax, &cold.Tmax, sizeof(double)) == 0,
          "warm-guard: fallback Tmax byte-identical to cold");
    check(fieldsEqual(warm, cold), "warm-guard: fallback T field byte-identical to cold");
  }

  // (2) the guard also fires with a vapor-side h present (no singularity there, but zero pool faces).
  {
    // floodVaporH > 0 keeps the system non-singular, so this is not a crash — but the warm field
    // still seeds ZERO pool Robin entries, so the same one-line condition rejects it.
    const auto vapor = []() {
      PlateSimInput in = boxInput();
      in.floodVaporH = 40;
      in.floodLevel = 0.6;
      return in;
    };
    const PlateSimResult low = cp::simulatePlate(vapor(), tableAtTsat(250));
    const PlateSimResult cold = cp::simulatePlate(vapor(), tableAtTsat(300));
    PlateSimInput warmIn = vapor();
    warmIn.warmStart = warmFrom(low);
    const PlateSimResult warm = cp::simulatePlate(warmIn, tableAtTsat(300));
    check(warm.ok, "warm-guard vapor40: solves ok", warm.error.value_or(""));
    check(fieldsEqual(warm, cold), "warm-guard vapor40: T field byte-identical to cold");
  }

  // (3) a MARGINAL stale field can seed nonzero but grossly inadequate Cooper conductance.
  // The old boolean guard accepted this case and shipped Tmax around 4629 K after exhausting
  // the Picard cap; both adequacy layers must reduce it to the exact cold trajectory.
  {
    const PlateSimResult low = cp::simulatePlate(adiabaticVapor(), tableAtTsat(250));
    const PlateSimResult cold = cp::simulatePlate(adiabaticVapor(), tableAtTsat(266));
    PlateSimInput warmIn = adiabaticVapor();
    warmIn.warmStart = warmFrom(low);
    const PlateSimResult warm = cp::simulatePlate(warmIn, tableAtTsat(266));
    check(warm.ok, "warm-guard marginal: solves ok", warm.error.value_or(""));
    check(!hasCode(warm, "FLOODED_OUTER_NOT_CONVERGED"),
          "warm-guard marginal: no FLOODED_OUTER_NOT_CONVERGED");
    check(!hasCode(warm, "NO_CONVERGENCE"), "warm-guard marginal: no NO_CONVERGENCE");
    check(std::memcmp(&warm.Tmax, &cold.Tmax, sizeof(double)) == 0,
          "warm-guard marginal: fallback Tmax byte-identical to cold");
    check(fieldsEqual(warm, cold),
          "warm-guard marginal: fallback T field byte-identical to cold");
  }

  // (4) the BENIGN direction (hot field into a colder pool) KEEPS the warm start.
  {
    // Guard must not disarm the feature it protects: a field with faces above the new Tsat is used,
    // which shows up as a result that is NOT the cold-bootstrap field (a different accepted iterate).
    const PlateSimResult high = cp::simulatePlate(adiabaticVapor(), tableAtTsat(300));
    const PlateSimResult cold = cp::simulatePlate(adiabaticVapor(), tableAtTsat(250));
    PlateSimInput warmIn = adiabaticVapor();
    warmIn.warmStart = warmFrom(high);
    const PlateSimResult warm = cp::simulatePlate(warmIn, tableAtTsat(250));
    check(warm.ok, "warm-guard benign: solves ok", warm.error.value_or(""));
    // Same physics within the closure's 0.05 K wall tolerance, but a genuinely warm-started path.
    // vitest toBeCloseTo(x, 1) ⇒ |diff| < 0.5·10^-1.
    check(std::abs(warm.Tmax - cold.Tmax) < 0.05,
          "warm-guard benign: Tmax matches cold within the closure tolerance");
    check(!fieldsEqual(warm, cold), "warm-guard benign: warm start NOT disarmed (field differs)");
  }

  // (5) an ABSENT warm start is byte-identical to one whose field is the wrong length.
  {
    // The length guard and the absent case must be the same code path (both -> cold bootstrap).
    const PlateSimResult base = cp::simulatePlate(adiabaticVapor(), tableAtTsat(300));
    PlateSimInput mismatchedIn = adiabaticVapor();
    mismatchedIn.warmStart = cryo::PlateWarmStart{std::vector<double>(7, 0.0)};
    const PlateSimResult mismatched = cp::simulatePlate(mismatchedIn, tableAtTsat(300));
    check(mismatched.ok, "warm-guard length: solves ok", mismatched.error.value_or(""));
    check(fieldsEqual(mismatched, base),
          "warm-guard length: wrong-length warm start byte-identical to absent");
  }
}

}  // namespace

int main() {
  samplePlateClosure();
  boxCases();
  formatterParity();
  floodedLoweringIgnoresChannels();
  chargeInverseCases();
  warmStartTsatInversionCases();
  return exitCode();
}
