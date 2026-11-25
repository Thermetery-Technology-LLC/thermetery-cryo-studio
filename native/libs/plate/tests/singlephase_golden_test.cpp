// ============================================================================================
// singlephase_golden_test — the native single-phase (waterblock) SELF-GOLDEN gate (E18 spec 2D,
// step 5; acceptance test 4) plus the remaining web tie-back. Delegated owner
// plate::singlephase_golden_test of the plate-sp-waterblock case.
//
// SELF-GOLDEN. Since 2D the native single-phase model (duct-shape friction, plenum ports, mid-flux
// acceleration, developing laminar h; since E18 2D.8 the section between the ports, one leg's
// shape and the channel flux on the voxel grid, and the developed h on the inlet port region's
// walls; engine E7_SP_ENGINE_VERSION) deliberately differs from the
// web oracle, so Tmax, TbaseAvg, Rjc, per-channel dP and h are no longer gated against
// validation/golden/expected/wasm-cpu/. They are gated BYTE-FOR-BYTE against the committed
// native canonical dump
//     validation/golden/expected/native-sp/<caseId>.json
// (the native-transient precedent, transient_cli.cpp): the whole result as canonical JSON (keys
// sorted, compact, NaN void voxels as null, optionals present-IFF-set, LF, trailing newline),
// warnings with their message text and the provenance with its engineVersion stamp included. A
// numeric change, a warning-text change or a version bump without regeneration therefore fails
// here. There is NO tolerance tier: the byte gate is applied on every machine. Whether a machine
// other than the one that minted the file reproduces the bytes is not known yet for Windows (see
// the per-environment note below).
//   * Missing expected file => FAIL, naming the generate command.
//   * `plate_singlephase_golden_test --gen` writes a MISSING expected file only. It never
//     overwrites: regeneration means deleting the stale file in the same commit that bumps
//     E7_SP_ENGINE_VERSION (types.hpp), then running --gen.
// Per-environment pin (E18 [F] rulings 8 and 30): the golden was first minted on Linux aarch64
// (GCC 13.3, glibc). std::cbrt and std::pow, which the duct correlations use, are not correctly
// rounded by every C library, and neither are the exp/log/pow inside CoolProp Water that seed the
// LiquidPropTable built below (the D-E9beta-libm precedent in transient_cli.cpp: CoolProp-seeded
// goldens differ by ULPs between machines). So the bytes are a per-environment promise until the
// Windows (w64devkit) build reproduces them; a mismatch there is an owner decision (per-platform
// golden or a tolerance tier), never a silent re-mint and never loosened here.
//
// WEB TIE-BACK (what 2D keeps of the old parity gate): the mixed exit temperature within the
// case's dTmaxK and per-channel mdot within mdotRelTol of the web oracle (energy closure and the
// flow split do not depend on the closure model), the warning-code multiset through
// compareWarningSets (which drops unexpected native-only THIN_FEATURE_* entries, spec 2C), and the
// structural single-phase signals (ok, channel count, phase, exitQuality null, superheat 0).
//
// Single-phase uses CoolProp WATER, so the whole test is CRYO_BUILD_COOLPROP-gated. The
// LiquidPropTable is built here from the case's liquidTableBuild band (the worker RANGE policy
// written out: n=64 linear T grid, tHi clamped below Tsat(P)) — a faithful mirror of
// buildLiquidPropTable — then inletEnthalpy is resolved off the low knot (prepareSinglePhaseRun's
// behavior). Registered UNCONDITIONALLY so the cryoparity delegated-owner→registered-ctest gate is
// satisfied; a CoolProp-off build skips.
// ============================================================================================
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/plate/channels/singlePhase/couple.hpp"  // E7_SP_ENGINE_VERSION_NATIVE
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#ifdef CRYO_BUILD_COOLPROP
#include "cryo/props.hpp"  // makeCoolPropBackend, PropsAPI
#endif
#include "golden.hpp"
#include "json_adapters.hpp"  // cryo_core to_json (SimWarning, PlateChannelsResult, provenance)

using nlohmann::json;
namespace ct = cryo::testing;
namespace cp = cryo::plate;
namespace fs = std::filesystem;

namespace {

#ifdef CRYO_BUILD_COOLPROP

cryo::PortRegion parsePortRegion(const json& r) {
  cryo::PortBox b;
  b.min = {r.at("min")[0].get<double>(), r.at("min")[1].get<double>(), r.at("min")[2].get<double>()};
  b.max = {r.at("max")[0].get<double>(), r.at("max")[1].get<double>(), r.at("max")[2].get<double>()};
  return b;
}

cryo::PlateSimInput buildInput(const json& in) {
  cryo::PlateSimInput input;
  input.mesh = cp::generateSamplePlate();  // case generator: "samplePlate"
  input.voxelSize = in.at("voxelSize").get<double>();
  input.material.k = in.at("material").at("k").get<double>();
  input.material.name = in.at("material").value("name", std::string());
  input.hCoolant = in.at("hCoolant").get<double>();
  input.Tcoolant = in.at("Tcoolant").get<double>();
  input.wettedMode = cryo::WettedMode::InternalChannels;
  const json& jc = in.at("channels");
  cryo::ChannelFlowSpec spec;
  spec.refrigerant = jc.at("refrigerant").get<std::string>();
  spec.mdotTotal = jc.at("mdotTotal").get<double>();
  spec.inletPressure = jc.at("inletPressure").get<double>();
  spec.inletEnthalpy = jc.at("inletEnthalpy").get<double>();  // resolved from the table below
  spec.phase = cryo::ChannelPhase::SinglePhase;
  spec.inletTemperature = jc.at("inletTemperature").get<double>();
  spec.inlet = parsePortRegion(jc.at("inlet"));
  spec.outlet = parsePortRegion(jc.at("outlet"));
  if (jc.contains("maxOuterIterations")) spec.maxOuterIterations = jc.at("maxOuterIterations").get<int>();
  input.channels = spec;
  for (const json& src : in.at("load").at("sources")) {
    cryo::HeatSourceRect r;
    r.x = src.at("x").get<double>();
    r.y = src.at("y").get<double>();
    r.w = src.at("w").get<double>();
    r.d = src.at("d").get<double>();
    r.power = src.at("power").get<double>();
    if (src.contains("label")) r.label = src.at("label").get<std::string>();
    input.load.sources.push_back(r);
  }
  return input;
}

// Mirror of buildLiquidPropTable (liquidTable.ts): n=64 linear T grid over [tLo, min(tHi, Tsat−0.5)],
// sampling H/D/V/L/C at (T, pressure) via CoolProp. LOSSY vs the source (review parity#3, recorded):
// it omits the lo>0 && hi>lo guard, the per-point PropsError row-drop, and the MIN_VALID_POINTS=4
// floor, and it consumes the case's `tHi` directly instead of re-deriving the worker RANGE policy.
// None of these can diverge on plate-sp-waterblock: Water over [300,310] at 2 bar has all 64 points
// valid (no PropsError), Tsat−0.5 = 392.5 K > 310 K (no clamp trim), and the case tHi is pinned to
// the worker policy by the guard in runSpCase — so this stays byte-equivalent on the shipped fixture.
cryo::LiquidPropTable buildLiquidTable(cryo::PropsAPI& props, const json& ltb) {
  const std::string fluid = ltb.at("fluid").get<std::string>();
  const double tLo = ltb.at("tLo").get<double>();
  const double tHi = ltb.at("tHi").get<double>();
  const double pressure = ltb.at("pressure").get<double>();
  const int n = 64;  // DEFAULT_N
  const double Tsat = props.props("T", "P", pressure, "Q", 0, fluid);
  const double lo = tLo;
  const double hi = std::min(tHi, Tsat - 0.5);
  cryo::LiquidPropTable t;
  t.fluid = fluid;
  t.pressure = pressure;
  t.Tsat = Tsat;
  for (int i = 0; i < n; ++i) {
    const double Ti = lo + (hi - lo) * i / (n - 1);
    t.T.push_back(Ti);
    t.h.push_back(props.props("H", "T", Ti, "P", pressure, fluid));
    t.rho.push_back(props.props("D", "T", Ti, "P", pressure, fluid));
    t.mu.push_back(props.props("V", "T", Ti, "P", pressure, fluid));
    t.k.push_back(props.props("L", "T", Ti, "P", pressure, fluid));
    t.cp.push_back(props.props("C", "T", Ti, "P", pressure, fluid));
  }
  return t;
}

bool relOk(double a, double e, double tol) { return std::abs(a - e) <= tol * std::max(1.0, std::abs(e)); }

// The self-golden's canonical form: every PlateSimResult member a Uniform single-phase solve
// produces, under the same keys and conventions as the web expected `result` block and the app's
// canonicalPlateResultJson (kept test-local: the lane rule forbids PlateSimResult adapters in
// cryo_core, and a libs/plate test cannot link the app). nlohmann::json's default object is a
// std::map, so keys are sorted at every depth; NaN array entries dump as null.
json canonicalSpResultJson(const cryo::PlateSimResult& r) {
  json j;
  j["ok"] = r.ok;
  j["grid"] = r.grid;
  j["solid"] = r.solid;
  j["T"] = r.T;
  j["Tmax"] = r.Tmax;
  j["TmaxLocation"] = r.TmaxLocation;
  j["TbaseAvg"] = r.TbaseAvg;
  j["Rjc"] = r.Rjc;
  j["totalPower"] = r.totalPower;
  j["wettedArea"] = r.wettedArea;
  j["energyBalance"] = {{"Qin", r.energyBalance.Qin},
                        {"Qout", r.energyBalance.Qout},
                        {"relError", r.energyBalance.relError}};
  j["iterations"] = r.iterations;
  j["residual"] = r.residual;
  j["warnings"] = r.warnings;
  if (r.error.has_value()) j["error"] = *r.error;
  if (r.channels.has_value()) j["channels"] = *r.channels;
  if (r.provenance.has_value()) j["provenance"] = *r.provenance;
  return j;
}

// The canonical form above covers only what this path produces. Any other result member showing
// up would be invisible to the byte gate, so it fails loudly instead.
void checkNoUncoveredMembers(const std::string& caseId, const cryo::PlateSimResult& r) {
  ct::check(!r.adaptive, caseId + ": no adaptive field (Uniform case)");
  ct::check(!r.flooded.has_value() && !r.contactSources.has_value() && !r.sourceBodies.has_value() &&
                !r.loadPlacements.has_value() && !r.bath.has_value() && !r.tecStages.has_value() &&
                !r.solveForResult.has_value() && !r.forwardLoop.has_value() &&
                !r.solveForFloodedChf.has_value(),
            caseId + ": no result member outside the self-golden's canonical form");
}

void byteGateSelfGolden(const std::string& caseId, const std::string& dump, bool gen) {
  const fs::path expDir = ct::validationRoot() / "golden" / "expected" / "native-sp";
  const fs::path expPath = expDir / (caseId + ".json");
  std::error_code ec;
  if (!fs::exists(expPath, ec)) {
    if (!gen) {
      ct::fail(caseId, "missing committed native self-golden " + expPath.string() +
                           " (generate it with `plate_singlephase_golden_test --gen` and commit it)");
      return;
    }
    fs::create_directories(expDir, ec);
    std::ofstream out(expPath, std::ios::binary);
    out << dump;
    out.close();
    if (!out) {
      ct::fail(caseId, "cannot write missing native self-golden " + expPath.string());
      return;
    }
    std::printf("  native-sp: %s: WROTE missing expected (%zu bytes) %s\n", caseId.c_str(),
                dump.size(), expPath.string().c_str());
  } else if (gen) {
    std::printf("  native-sp: %s: --gen refuses to overwrite the existing %s (delete it in the "
                "commit that bumps E7_SP_ENGINE_VERSION, then regenerate); byte-checking it\n",
                caseId.c_str(), expPath.string().c_str());
  }

  std::ifstream in(expPath, std::ios::binary);
  std::ostringstream committed;
  committed << in.rdbuf();
  const std::string committedStr = committed.str();
  if (committedStr == dump) {
    std::printf("  native-sp: %s: byte-match (%zu bytes)\n", caseId.c_str(), dump.size());
    return;
  }
  std::size_t i = 0;
  while (i < committedStr.size() && i < dump.size() && committedStr[i] == dump[i]) ++i;
  ct::fail(caseId, "canonical dump differs from the committed native self-golden at byte " +
                       std::to_string(i) + " of " + std::to_string(committedStr.size()) + "/" +
                       std::to_string(dump.size()) + " (committed ..." +
                       committedStr.substr(i > 40 ? i - 40 : 0, 80) + "... vs actual ..." +
                       dump.substr(i > 40 ? i - 40 : 0, 80) + "...)");
}

void runSpCase(const std::string& caseId, bool gen) {
  const json caseDoc = ct::loadSystemCase(caseId);
  const json& in = caseDoc.at("input");
  const json gates = caseDoc.at("toleranceGates").at("plate");
  const double dTmaxK = gates.at("dTmaxK").get<double>();
  const double mdotRelTol = gates.at("mdotRelTol").get<double>();

  const json exWrap = ct::loadSystemExpected(caseId);
  const json& ex = exWrap.at("result");

  cryo::PlateSimInput input = buildInput(in);
  std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
  cryo::LiquidPropTable table = buildLiquidTable(*props, in.at("liquidTableBuild"));
  // Resolve inletTemperature → inletEnthalpy off the table's low knot (the worker prep behavior).
  input.channels->inletEnthalpy = table.h.front();

  // parity#3 guard: pin that the case's liquidTableBuild band = the worker RANGE policy
  // (channelsPrep.ts:237) tHi = Tin + max(SP_MIN_SPAN_K=10, SP_RANGE_MARGIN=1.5·ΔT_adiabatic), so the
  // lossy re-derivation above cannot silently couple to a hand-tuned tHi. On this fixture the 10 K
  // floor dominates (1.5·2.39 ≈ 3.6 < 10) and the full 64-point band computes with no clamp trim.
  {
    const json& ltb = in.at("liquidTableBuild");
    const double tLo = ltb.at("tLo").get<double>();
    const double tHiCase = ltb.at("tHi").get<double>();
    const double pressure = ltb.at("pressure").get<double>();
    const std::string fluid = ltb.at("fluid").get<std::string>();
    double totalPower = 0;
    for (const cryo::HeatSourceRect& s : input.load.sources)
      if (s.power > 0) totalPower += s.power;
    const double cpIn = props->props("C", "T", tLo, "P", pressure, fluid);
    const double dTest =
        (input.channels->mdotTotal > 0 && cpIn > 0) ? totalPower / (input.channels->mdotTotal * cpIn) : 0.0;
    const double tHiPolicy = tLo + std::max(10.0, 1.5 * dTest);
    ct::check(std::abs(tHiCase - tHiPolicy) < 1e-9,
              caseId + ": liquidTableBuild band = worker RANGE policy",
              "case tHi=" + std::to_string(tHiCase) + " policy=" + std::to_string(tHiPolicy));
    ct::check(table.T.size() == 64 && std::abs(table.T.back() - std::min(tHiCase, table.Tsat - 0.5)) < 1e-9,
              caseId + ": full 64-point band, no clamp trim");
  }

  const cryo::PlateSimResult r = cp::simulatePlate(input, std::nullopt, nullptr, {}, table);

  // --- Self-golden (spec 2D acceptance test 4) ----------------------------------------------------
  ct::check(r.provenance.has_value() &&
                r.provenance->engineVersion == std::string(cp::E7_SP_ENGINE_VERSION_NATIVE),
            caseId + ": provenance stamps E7_SP_ENGINE_VERSION_NATIVE",
            r.provenance.has_value() ? r.provenance->engineVersion : "(absent)");
  checkNoUncoveredMembers(caseId, r);
  const std::string dump = canonicalSpResultJson(r).dump() + "\n";
  byteGateSelfGolden(caseId, dump, gen);
  if (r.channels.has_value() && !r.channels->channels.empty()) {
    const cryo::ChannelResult& c0 = r.channels->channels.front();
    std::printf("  native-sp: %s: engine %s, Tmax %.17g K, TbaseAvg %.17g K, Rjc %.17g K/W, "
                "ch0 dP %.17g Pa, ch0 hMean %.17g W/m2K, %zu warning(s)\n",
                caseId.c_str(), r.provenance.has_value() ? r.provenance->engineVersion.c_str() : "-",
                r.Tmax, r.TbaseAvg, r.Rjc, c0.dP, c0.hMean, r.warnings.size());
  }

  // --- Web tie-back (what 2D keeps) ----------------------------------------------------------------
  ct::check(r.ok == ex.at("ok").get<bool>(), caseId + ": ok");

  // Warning-code multiset (codes only; message text excluded; unexpected THIN_FEATURE_* dropped).
  std::vector<std::pair<std::string, std::string>> actW, expW;
  for (const cryo::SimWarning& w : r.warnings) actW.emplace_back(w.code, std::string());
  for (const json& c : exWrap.at("warningCodes")) expW.emplace_back(c.get<std::string>(), std::string());
  const ct::WarningSetReport wr = ct::compareWarningSets(expW, actW);
  ct::check(wr.pass, caseId + ": warning codes", wr.describe());

  ct::check(r.channels.has_value(), caseId + ": channels present");
  ct::check(ex.contains("channels") && !ex.at("channels").is_null(), caseId + ": web carries channels");
  if (r.channels.has_value() && ex.contains("channels")) {
    const cryo::PlateChannelsResult& ch = *r.channels;
    const json& ec = ex.at("channels");
    ct::check(ch.phase.has_value() && *ch.phase == cryo::ChannelPhase::SinglePhase,
              caseId + ": channels.phase == singlePhase");
    ct::check(ec.value("phase", std::string()) == "singlePhase", caseId + ": web channels.phase");
    // The energy-closure output: mixed exit temperature (temperature scale ⇒ dTmaxK).
    ct::check(ch.mixedExitTemperature.has_value(), caseId + ": mixedExitTemperature present");
    if (ch.mixedExitTemperature.has_value() && ec.contains("mixedExitTemperature")) {
      const double e = ec.at("mixedExitTemperature").get<double>();
      ct::check(std::abs(*ch.mixedExitTemperature - e) <= dTmaxK, caseId + ": mixedExitTemperature",
                "native=" + std::to_string(*ch.mixedExitTemperature) + " web=" + std::to_string(e));
    }
    ct::check(std::abs(ch.mixedExitSuperheat - ec.at("mixedExitSuperheat").get<double>()) <= 1e-9,
              caseId + ": mixedExitSuperheat == 0");
    // Per-channel ṁ (mdotRelTol) + exitQuality null (single-phase signal).
    const json& ecc = ec.at("channels");
    ct::check(ch.channels.size() == ecc.size(), caseId + ": channel count");
    for (std::size_t i = 0; i < ch.channels.size() && i < ecc.size(); ++i) {
      const cryo::ChannelResult& c = ch.channels[i];
      const json& e = ecc[i];
      ct::check(relOk(c.mdot, e.at("mdot").get<double>(), mdotRelTol),
                caseId + ": ch" + std::to_string(i) + ".mdot",
                "native=" + std::to_string(c.mdot) + " web=" + std::to_string(e.at("mdot").get<double>()));
      ct::check(!c.exitQuality.has_value() && e.at("exitQuality").is_null(),
                caseId + ": ch" + std::to_string(i) + ".exitQuality null");
      ct::check(c.phase.has_value() && *c.phase == cryo::ChannelPhase::SinglePhase,
                caseId + ": ch" + std::to_string(i) + ".phase singlePhase");
    }
  }
}

#endif  // CRYO_BUILD_COOLPROP

}  // namespace

int main(int argc, char** argv) {
  bool gen = false;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--gen") {
      gen = true;
    } else {
      std::fprintf(stderr, "plate::singlephase_golden_test: unknown argument '%s' (only --gen)\n",
                   arg.c_str());
      return 2;
    }
  }
#ifdef CRYO_BUILD_COOLPROP
  const std::vector<std::string> cases = ct::systemCaseIdsForGate("plate::singlephase_golden_test");
  ct::check(!cases.empty(), "native ownership assigns plate::singlephase_golden_test at least one case");
  for (const std::string& caseId : cases) runSpCase(caseId, gen);
  return ct::exitCode();
#else
  (void)gen;
  std::printf("  plate::singlephase_golden_test: skipping (single-phase needs a CoolProp Water "
              "table; CoolProp-off build)\n");
  return 0;
#endif
}
