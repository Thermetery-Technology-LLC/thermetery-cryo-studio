// ============================================================================================
// export_stamp_test.cpp — E17 1C.1 acceptance tests 1 and 2 (spec 1C):
//   1. Stamp and envelope hash: FNV vectors, the submission fingerprint over a fixture
//      PlateRunRequest, MeshEncoding Full/Omit, mesh descriptors, the compiled build identity.
//   2. Engine stamp covers provenance: the ResultProvenance member-count pin, sentinels for every
//      optional version, the no-provenance and SystemResult stamps, knownEngineVersions().
// ============================================================================================
#include <cstddef>
#include <cstdio>
#include <exception>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "build_info.hpp"
#include "cryo/adaptive_field.hpp"
#include "cryo/app/app_state.hpp"
#include "cryo/cycle/constants.hpp"
#include "cryo/plate/adaptive_plate_transient.hpp"
#include "cryo/plate/channels/couple.hpp"
#include "cryo/plate/channels/singlePhase/couple.hpp"
#include "cryo/plate/transient.hpp"
#include "cryo/plate_loop.hpp"
#include "cryo/types.hpp"
#include "export_stamp.hpp"
#include "fnv1a64.hpp"
#include "plate_cli_json.hpp"
#include "submission_fingerprint.hpp"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}

// ---- brace-initialization member-count probe ------------------------------------------------
// The largest N for which T{AnyInit, ..., AnyInit} (N initializers) is well-formed is the number
// of aggregate members (none of ResultProvenance's members is an aggregate, so brace elision
// cannot inflate the count).
struct AnyInit {
  template <class T>
  constexpr operator T&() const&& noexcept;  // declared only; used in unevaluated context
};

template <class T, std::size_t... I>
constexpr bool braceInitializableWith(std::index_sequence<I...>) {
  return requires { T{(void(I), AnyInit{})...}; };
}

template <class T, std::size_t N = 0>
constexpr std::size_t aggregateMemberCount() {
  if constexpr (!braceInitializableWith<T>(std::make_index_sequence<N + 1>{})) {
    return N;
  } else {
    return aggregateMemberCount<T, N + 1>();
  }
}

std::vector<std::string> stampComponents(const std::string& stamp) {
  std::vector<std::string> out;
  std::size_t start = 0;
  while (true) {
    const std::size_t semi = stamp.find(';', start);
    std::string part = stamp.substr(start, semi == std::string::npos ? std::string::npos
                                                                     : semi - start);
    const std::size_t eq = part.find('=');
    if (eq != std::string::npos) part = part.substr(eq + 1);
    out.push_back(part);
    if (semi == std::string::npos) break;
    start = semi + 1;
  }
  return out;
}

bool contains(const std::vector<std::string>& values, const std::string& wanted) {
  for (const std::string& v : values) {
    if (v == wanted) return true;
  }
  return false;
}

bool isLowerHex(const std::string& s) {
  for (char c : s) {
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  }
  return true;
}

cryo::app::PlateRunRequest fixtureRequest() {
  cryo::app::PlateRunRequest request;
  request.input.mesh.positions = {0.f, 0.f, 0.f, 0.01f, 0.f, 0.f, 0.f, 0.01f, 0.f};
  cryo::TriangleMesh component;
  component.positions = {0.f, 0.f, 0.001f, 0.002f, 0.f, 0.001f, 0.f, 0.002f, 0.001f};
  request.input.sourceBodyComponents = {std::nullopt, component};
  request.token = cryo::app::EngineJobToken{cryo::app::EngineJobKind::Plate, 7};
  return request;
}

// ---- acceptance test 1 -------------------------------------------------------------------

void fnvVectors() {
  check(cryostudio::fnv1a64("") == 0xcbf29ce484222325ULL, "fnv1a64(\"\") == cbf29ce484222325");
  check(cryostudio::fnv1a64("a") == 0xaf63dc4c8601ec8cULL, "fnv1a64(\"a\") == af63dc4c8601ec8c");
  check(cryostudio::fnv1a64Hex("", 0) == "cbf29ce484222325", "empty hex is 16 lowercase digits");
  check(cryostudio::fnv1a64Hex("a", 1) == "af63dc4c8601ec8c", "\"a\" hex is 16 lowercase digits");
  cryostudio::Fnv1a64 streamed;
  streamed.update("fo");
  streamed.update("obar");
  check(streamed.value() == cryostudio::fnv1a64("foobar"),
        "streaming update equals the one-shot hash over the concatenation");
}

void envelopeHash() {
  const cryo::app::PlateRunRequest base = fixtureRequest();
  const std::string first = cryostudio::submissionFingerprint(base);
  const std::string again = cryostudio::submissionFingerprint(fixtureRequest());
  check(first == again, "repeat fingerprints of the same request are equal");
  check(first.rfind("fnv1a64:", 0) == 0 && first.size() == 8 + 16 && isLowerHex(first.substr(8)),
        "the fingerprint reads fnv1a64:<16 lowercase hex>");

  cryo::app::PlateRunRequest otherToken = fixtureRequest();
  otherToken.token.generation = 99;
  check(cryostudio::submissionFingerprint(otherToken) == first, "the token is not an input");

  cryo::app::PlateRunRequest withFluid = fixtureRequest();
  withFluid.coolantFluid = cryo::CoolantFluidSpec{};
  withFluid.coolantFluid->name = "INCOMP::MEG";
  withFluid.coolantFluid->massFraction = 0.3;
  check(cryostudio::submissionFingerprint(withFluid) != first, "coolantFluid changes the hash");

  cryo::app::PlateRunRequest meshEdit = fixtureRequest();
  meshEdit.input.mesh.positions[4] = 0.5f;
  check(cryostudio::submissionFingerprint(meshEdit) != first, "one mesh float changes the hash");

  cryo::app::PlateRunRequest componentEdit = fixtureRequest();
  componentEdit.input.sourceBodyComponents[1]->positions[2] = 0.25f;
  check(cryostudio::submissionFingerprint(componentEdit) != first,
        "one component-mesh float changes the hash");

  check(cryostudio::submissionFingerprint(base.input, base.coupledCycleSpec,
                                          base.commandedChargeKg, base.coolantFluid) == first,
        "the PlateRunRequest overload forwards to the field overload");

  cryo::app::PlateRunRequest charged = fixtureRequest();
  charged.commandedChargeKg = 0.2;
  check(cryostudio::submissionFingerprint(charged) != first, "commandedChargeKg changes the hash");
}

/// A user string with invalid UTF-8 (a coolant label) must fingerprint without throwing: the
/// fingerprint runs at admission, after AppState has claimed the engine job.
void invalidUtf8Labels() {
  const std::string badLabel = "pump \xff loop";

  cryo::app::PlateRunRequest plate = fixtureRequest();
  plate.coolantFluid = cryo::CoolantFluidSpec{};
  plate.coolantFluid->label = badLabel;
  std::string plateFp;
  try {
    plateFp = cryostudio::submissionFingerprint(plate);
  } catch (const std::exception&) {
    check(false, "a PlateRunRequest coolantFluid label with invalid UTF-8 does not throw");
  }
  check(plateFp.rfind("fnv1a64:", 0) == 0,
        "a PlateRunRequest coolantFluid label with invalid UTF-8 still fingerprints");

  cryo::app::PlateLoopRunRequest loop;
  cryo::PlateLoopBranchSpec branch;
  branch.id = "b1";
  cryo::PlateLoopStationSpec station;
  station.id = "b1s1";
  station.input = fixtureRequest().input;
  branch.stations.push_back(station);
  loop.spec.branches.push_back(branch);
  loop.spec.secondary = cryo::SecondaryLoopSpec{};
  loop.spec.secondary->fluid = cryo::CoolantFluidSpec{};
  loop.spec.secondary->fluid->label = badLabel;
  std::string loopFp;
  try {
    loopFp = cryostudio::submissionFingerprint(loop);
  } catch (const std::exception&) {
    check(false, "a PlateLoopRunRequest secondary fluid label with invalid UTF-8 does not throw");
  }
  check(loopFp.rfind("fnv1a64:", 0) == 0,
        "a PlateLoopRunRequest secondary fluid label with invalid UTF-8 still fingerprints");

  // Valid UTF-8 keeps the strict dump's bytes, so the label still reaches the hash.
  cryo::app::PlateLoopRunRequest validLoop = loop;
  validLoop.spec.secondary->fluid->label = "pump loop";
  check(cryostudio::submissionFingerprint(validLoop) != loopFp,
        "the secondary fluid label is an input");
}

void meshEncoding() {
  const cryo::app::PlateRunRequest request = fixtureRequest();
  const std::string noArg = cryostudio::canonicalPlateInputJson(request.input).dump();
  const std::string full =
      cryostudio::canonicalPlateInputJson(request.input, cryostudio::MeshEncoding::Full).dump();
  check(noArg == full, "no MeshEncoding argument and Full dump byte-equal");
  const nlohmann::json omit =
      cryostudio::canonicalPlateInputJson(request.input, cryostudio::MeshEncoding::Omit);
  check(omit["mesh"]["positions"] == nlohmann::json::array(), "Omit writes mesh.positions as []");
  check(omit["sourceBodyComponents"][0].is_null(), "Omit keeps a null component slot null");
  check(omit["sourceBodyComponents"][1]["positions"] == nlohmann::json::array(),
        "Omit writes every component positions array as []");
  check(nlohmann::json::parse(full)["mesh"]["positions"].size() == 9,
        "Full keeps every mesh float");

  cryo::PlateLoopSpec loop;
  cryo::PlateLoopBranchSpec branch;
  branch.id = "b1";
  cryo::PlateLoopStationSpec station;
  station.id = "b1s1";
  station.input = request.input;
  branch.stations.push_back(station);
  loop.branches.push_back(branch);
  check(cryostudio::canonicalPlateLoopSpecJson(loop).dump() ==
            cryostudio::canonicalPlateLoopSpecJson(loop, cryostudio::MeshEncoding::Full).dump(),
        "loop spec: no argument and Full dump byte-equal");
  const nlohmann::json loopOmit =
      cryostudio::canonicalPlateLoopSpecJson(loop, cryostudio::MeshEncoding::Omit);
  check(loopOmit["branches"][0]["stations"][0]["input"]["mesh"]["positions"] ==
            nlohmann::json::array(),
        "loop spec: Omit reaches every station input");
}

void meshDescriptors() {
  cryo::PlateSimResult uniform;
  uniform.ok = true;
  uniform.grid = cryo::VoxelGridInfo{40, 30, 6, 0.0005, {0, 0, 0}};
  uniform.solid.assign(40 * 30 * 6, 0);
  for (std::size_t i = 0; i < 7000; ++i) uniform.solid[i] = 1;
  check(cryostudio::meshDescriptor(uniform) ==
            "uniform nx=40 ny=30 nz=6 dx_mm=0.5 solid_cells=7000",
        "uniform mesh descriptor");

  cryo::PlateSimResult adaptive;
  adaptive.ok = true;
  auto field = std::make_shared<cryo::AdaptivePlateField>();
  field->minCellSize = 0.001;
  field->maxCellSize = 0.001;
  field->cells.resize(1);
  adaptive.adaptive = field;
  check(cryostudio::meshDescriptor(adaptive) ==
            "adaptive leaves=1 min_cell_mm=1 max_cell_mm=1 resolution=notChecked",
        "adaptive mesh descriptor");
}

void buildIdentity() {
  const std::string commit = cryostudio::gitCommit();
  check(!commit.empty(), "the compiled commit is never empty");
  check(commit == "unknown" || (commit.size() == 40 && isLowerHex(commit)),
        "the compiled commit is 40 hex characters or 'unknown'");
  const std::string line = cryostudio::releaseLine();
  check(line.rfind("Cryo Studio ", 0) == 0, "releaseLine() starts with 'Cryo Studio '");
  check(!cryostudio::appVersion().empty(), "the compiled app version is never empty");
  std::printf("build identity: %s (commit %s)\n", line.c_str(), commit.c_str());
}

void stampLineOrder() {
  cryostudio::ExportStamp stamp = cryostudio::buildIdentityStamp();
  check(stamp.appVersion == cryostudio::appVersion() && stamp.commit == cryostudio::gitCommit(),
        "buildIdentityStamp carries the compiled identity");
  stamp.engineVersion = "e1-0.2.0";
  stamp.inputHash = "fnv1a64:0123456789abcdef";
  stamp.inputsCurrent = true;
  stamp.mesh = "uniform nx=1 ny=1 nz=1 dx_mm=1 solid_cells=1";
  stamp.exportedUtc = "2026-01-01T00:00:00Z";
  const auto lines = cryostudio::stampLines(stamp, "plate_summary");
  const std::vector<std::string> keys{"format",       "table", "app_version", "commit",
                                      "engine_version", "input_hash", "inputs_current", "mesh",
                                      "exported_utc"};
  check(lines.size() == keys.size(), "no station ⇒ nine stamp lines");
  for (std::size_t i = 0; i < lines.size() && i < keys.size(); ++i) {
    check(lines[i].first == keys[i], "stamp lines come in the contract order");
  }
  check(!lines.empty() && lines[0].second == "cryostudio-export-1", "format line value");
  check(lines.size() > 6 && lines[6].second == "true", "inputs_current prints true/false");
  stamp.station = "b1/b1s1";
  const auto withStation = cryostudio::stampLines(stamp, "plate_summary");
  check(withStation.size() == 10 && withStation[8].first == "station" &&
            withStation[8].second == "b1/b1s1" && withStation[9].first == "exported_utc",
        "station sits between mesh and exported_utc when set");
}

// ---- acceptance test 2 -------------------------------------------------------------------

void provenanceMemberCountPin() {
  // Today's members at types.hpp ResultProvenance: backend, precisionF64, deterministicByte,
  // engineVersion, tecEngineVersion, ihsEngineVersion, coupledEngineVersion, audits. A new field
  // changes the count and fails here until engineStamp names it and this pin moves (spec 2D
  // moves it to 9 with channelsEngineVersion).
  static_assert(aggregateMemberCount<cryo::ResultProvenance>() == 8,
                "ResultProvenance gained a member: name it in engineStamp, then move this pin");
  check(aggregateMemberCount<cryo::ResultProvenance>() == 8, "ResultProvenance has 8 members");
}

void sentinelsAllAppear() {
  cryo::PlateSimResult r;
  r.provenance = cryo::ResultProvenance{};
  r.provenance->engineVersion = "sentinel-base";
  r.provenance->tecEngineVersion = "sentinel-tec";
  r.provenance->ihsEngineVersion = "sentinel-ihs";
  r.provenance->coupledEngineVersion = "sentinel-coupled";
  auto field = std::make_shared<cryo::AdaptivePlateField>();
  field->algorithmVersion = "sentinel-adaptive";
  r.adaptive = field;
  const std::string stamp = cryostudio::engineStamp(r);
  const std::vector<std::string> parts = stampComponents(stamp);
  for (const char* s : {"sentinel-base", "sentinel-tec", "sentinel-ihs", "sentinel-coupled",
                        "sentinel-adaptive"}) {
    check(contains(parts, s), "every provenance sentinel appears in the engine stamp");
  }
  check(stamp == "sentinel-base;tec=sentinel-tec;ihs=sentinel-ihs;coupled=sentinel-coupled;"
                 "adaptive=sentinel-adaptive",
        "the engine stamp follows the documented key order");
}

void fixedStamps() {
  cryo::PlateSimResult e0;
  check(cryostudio::engineStamp(e0) == std::string(cryo::NATIVE_ENGINE_VERSION),
        "a plate result with no provenance stamps NATIVE_ENGINE_VERSION");
  cryo::SystemResult cycle;
  check(cryostudio::engineStamp(cycle) == std::string(cryo::cycle::CYCLE_ENGINE_VERSION),
        "a SystemResult stamps CYCLE_ENGINE_VERSION");
}

void realStampsAreKnown() {
  const std::vector<std::string> known = cryostudio::knownEngineVersions();
  check(std::set<std::string>(known.begin(), known.end()).size() == known.size(),
        "knownEngineVersions() has no duplicates");

  std::vector<std::string> stamps;
  const auto plate = [](const std::string& base) {
    cryo::PlateSimResult r;
    r.provenance = cryo::ResultProvenance{};
    r.provenance->engineVersion = base;
    return r;
  };
  for (const std::string& base :
       {std::string(cryo::NATIVE_ENGINE_VERSION), std::string(cryo::plate::E1_ENGINE_VERSION),
        std::string(cryo::E7_BATH_ENGINE_VERSION),
        std::string(cryo::plate::E7_SP_ENGINE_VERSION_NATIVE),
        std::string(cryo::E7_SC_ENGINE_VERSION), std::string(cryo::E7_TEC_ENGINE_VERSION),
        std::string(cryo::E8_IHS_ENGINE_VERSION), std::string(cryo::COUPLED_ENGINE_VERSION),
        std::string(cryo::plate::E9_ENGINE_VERSION),
        std::string(cryo::plate::E16_TRANSIENT_ENGINE_VERSION)}) {
    stamps.push_back(cryostudio::engineStamp(plate(base)));
  }
  // Every optional version at once, on an adaptive result (adaptive copies its algorithmVersion
  // into engineVersion, adaptive_plate.cpp).
  cryo::PlateSimResult full = plate(cryo::AdaptivePlateField{}.algorithmVersion);
  full.provenance->tecEngineVersion = cryo::E7_TEC_ENGINE_VERSION;
  full.provenance->ihsEngineVersion = cryo::E8_IHS_ENGINE_VERSION;
  full.provenance->coupledEngineVersion = cryo::COUPLED_ENGINE_VERSION;
  full.adaptive = std::make_shared<cryo::AdaptivePlateField>();
  stamps.push_back(cryostudio::engineStamp(full));
  stamps.push_back(cryostudio::engineStamp(cryo::PlateSimResult{}));
  stamps.push_back(cryostudio::engineStamp(cryo::SystemResult{}));
  // [F] ruling 19: a transient result names the transient engine that ran. Uniform (E9) and
  // adaptive (E16, with the adaptive field on lastStep) results, and one with no provenance.
  cryo::plate::TransientResult uniformTransient;
  uniformTransient.provenance = cryo::ResultProvenance{};
  uniformTransient.provenance->engineVersion = cryo::plate::E9_ENGINE_VERSION;
  check(cryostudio::engineStamp(uniformTransient) == std::string(cryo::plate::E9_ENGINE_VERSION),
        "a uniform transient stamps E9_ENGINE_VERSION");
  cryo::plate::TransientResult adaptiveTransient;
  adaptiveTransient.provenance = cryo::ResultProvenance{};
  adaptiveTransient.provenance->engineVersion = cryo::plate::E16_TRANSIENT_ENGINE_VERSION;
  adaptiveTransient.lastStep.adaptive = std::make_shared<cryo::AdaptivePlateField>();
  check(cryostudio::engineStamp(adaptiveTransient) ==
            std::string(cryo::plate::E16_TRANSIENT_ENGINE_VERSION) + ";adaptive=" +
                cryo::AdaptivePlateField{}.algorithmVersion,
        "an adaptive transient stamps E16_TRANSIENT_ENGINE_VERSION and the adaptive version");
  check(cryostudio::engineStamp(cryo::plate::TransientResult{}) ==
            std::string(cryo::NATIVE_ENGINE_VERSION),
        "a transient with no provenance stamps NATIVE_ENGINE_VERSION");
  // lastStep's own provenance is not what a transient names.
  uniformTransient.lastStep.provenance = cryo::ResultProvenance{};
  uniformTransient.lastStep.provenance->engineVersion = cryo::plate::E1_ENGINE_VERSION;
  check(cryostudio::engineStamp(uniformTransient) == std::string(cryo::plate::E9_ENGINE_VERSION),
        "a transient stamp ignores lastStep's provenance");
  stamps.push_back(cryostudio::engineStamp(uniformTransient));
  stamps.push_back(cryostudio::engineStamp(adaptiveTransient));
  stamps.push_back(cryostudio::engineStamp(cryo::plate::TransientResult{}));
  cryo::PlateLoopResult loop;
  stamps.push_back(cryostudio::engineStamp(loop));
  stamps.push_back(cryostudio::engineStamp(loop, plate(cryo::plate::E1_ENGINE_VERSION)));
  check(cryostudio::engineStamp(loop, plate(cryo::plate::E1_ENGINE_VERSION)) ==
            "plate-loop=" + std::string(cryo::PLATE_LOOP_ENGINE_VERSION) + ";" +
                cryo::plate::E1_ENGINE_VERSION,
        "a loop station stamp prefixes plate-loop=<version>;");

  for (const std::string& stamp : stamps) {
    for (const std::string& part : stampComponents(stamp)) {
      if (!contains(known, part)) {
        std::fprintf(stderr, "unknown engine version component '%s' in '%s'\n", part.c_str(),
                     stamp.c_str());
      }
      check(contains(known, part), "every engine stamp component is in knownEngineVersions()");
    }
  }
}

}  // namespace

int main() {
  fnvVectors();
  envelopeHash();
  invalidUtf8Labels();
  meshEncoding();
  meshDescriptors();
  buildIdentity();
  stampLineOrder();
  provenanceMemberCountPin();
  sentinelsAllAppear();
  fixedStamps();
  realStampsAreKnown();
  return failures == 0 ? 0 : 1;
}
