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

}  // namespace

int main() {
  samplePlateClosure();
  boxCases();
  formatterParity();
  floodedLoweringIgnoresChannels();
  return exitCode();
}
