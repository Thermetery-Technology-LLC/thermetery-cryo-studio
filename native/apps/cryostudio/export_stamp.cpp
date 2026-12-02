// ============================================================================================
// export_stamp.cpp — ExportStamp lines, engine stamps, known versions and mesh descriptors.
// ============================================================================================
#include "export_stamp.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "build_info.hpp"
#include "cryo/adaptive_field.hpp"
#include "cryo/coupled_htc_version.hpp"
#include "cryo/cycle/constants.hpp"                     // CYCLE_ENGINE_VERSION
#include "cryo/plate/adaptive_plate_transient.hpp"      // E16_TRANSIENT_ENGINE_VERSION
#include "cryo/plate/channels/couple.hpp"               // E1_ENGINE_VERSION
#include "cryo/plate/channels/singlePhase/couple.hpp"   // E7_SP_ENGINE_VERSION_NATIVE
#include "cryo/plate/transient.hpp"                     // E9_ENGINE_VERSION
#include "cryo/plate_loop.hpp"                          // PLATE_LOOP_ENGINE_VERSION
#include "cryo/types.hpp"

namespace cryostudio {

namespace {

std::string fmt6g(double v) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.6g", v);
  return std::string(buf);
}

const char* resolutionName(cryo::AdaptiveResolutionState state) {
  switch (state) {
    case cryo::AdaptiveResolutionState::NotChecked: return "notChecked";
    case cryo::AdaptiveResolutionState::TargetMet: return "targetMet";
    case cryo::AdaptiveResolutionState::BudgetExhausted: return "budgetExhausted";
    case cryo::AdaptiveResolutionState::Unresolved: return "unresolved";
    case cryo::AdaptiveResolutionState::Cancelled: return "cancelled";
  }
  return "notChecked";
}

}  // namespace

ExportStamp buildIdentityStamp() {
  ExportStamp stamp;
  stamp.appVersion = appVersion();
  stamp.commit = gitCommit();
  return stamp;
}

std::vector<std::pair<std::string, std::string>> stampLines(const ExportStamp& stamp,
                                                            const std::string& tableId) {
  std::vector<std::pair<std::string, std::string>> lines;
  lines.emplace_back("format", kExportFormatId);
  lines.emplace_back("table", tableId);
  lines.emplace_back("app_version", stamp.appVersion);
  lines.emplace_back("commit", stamp.commit);
  lines.emplace_back("engine_version", stamp.engineVersion);
  lines.emplace_back("input_hash", stamp.inputHash);
  lines.emplace_back("inputs_current", stamp.inputsCurrent ? "true" : "false");
  lines.emplace_back("mesh", stamp.mesh);
  if (stamp.station.has_value()) lines.emplace_back("station", *stamp.station);
  lines.emplace_back("exported_utc", stamp.exportedUtc);
  return lines;
}

std::string engineStamp(const cryo::SystemResult& /*result*/) {
  return std::string(cryo::cycle::CYCLE_ENGINE_VERSION);
}

namespace {

/// The plate rule: no provenance (E0) stamps NATIVE_ENGINE_VERSION; otherwise the provenance's
/// engineVersion plus a suffix for each optional version, and the adaptive algorithmVersion.
std::string plateRuleStamp(const std::optional<cryo::ResultProvenance>& provenance,
                           const cryo::AdaptivePlateField* adaptive) {
  if (!provenance.has_value()) return std::string(cryo::NATIVE_ENGINE_VERSION);
  const cryo::ResultProvenance& p = *provenance;
  std::string stamp = p.engineVersion;
  if (p.tecEngineVersion.has_value()) stamp += ";tec=" + *p.tecEngineVersion;
  if (p.ihsEngineVersion.has_value()) stamp += ";ihs=" + *p.ihsEngineVersion;
  if (p.coupledEngineVersion.has_value()) stamp += ";coupled=" + *p.coupledEngineVersion;
  // E18 spec 2D: the Adaptive single-phase channel closure, after ;coupled= and before ;adaptive=.
  if (p.channelsEngineVersion.has_value()) stamp += ";channels=" + *p.channelsEngineVersion;
  if (adaptive != nullptr) stamp += ";adaptive=" + adaptive->algorithmVersion;
  return stamp;
}

}  // namespace

std::string engineStamp(const cryo::PlateSimResult& result) {
  return plateRuleStamp(result.provenance, result.adaptive.get());
}

std::string engineStamp(const cryo::plate::TransientResult& result) {
  // The transient's own provenance (E9_ENGINE_VERSION or E16_TRANSIENT_ENGINE_VERSION), not
  // lastStep's; the adaptive suffix comes from the last step's field, as for a plate result.
  return plateRuleStamp(result.provenance, result.lastStep.adaptive.get());
}

std::string engineStamp(const cryo::PlateLoopResult& result) {
  return result.engineVersion;
}

std::string engineStamp(const cryo::PlateLoopResult& loop, const cryo::PlateSimResult& station) {
  return "plate-loop=" + loop.engineVersion + ";" + engineStamp(station);
}

std::vector<std::string> knownEngineVersions() {
  // Listed by NAME (other sessions bump these constants); export_stamp_test pins "no duplicates".
  return {
      cryo::NATIVE_ENGINE_VERSION,
      cryo::plate::E1_ENGINE_VERSION,
      cryo::E7_BATH_ENGINE_VERSION,
      cryo::plate::E7_SP_ENGINE_VERSION_NATIVE,
      cryo::E7_SP_TEC_ENGINE_VERSION,
      cryo::E7_SC_ENGINE_VERSION,
      cryo::E7_TEC_ENGINE_VERSION,
      cryo::E8_IHS_ENGINE_VERSION,
      cryo::COUPLED_ENGINE_VERSION,
        cryo::COUPLED_HTC_ENGINE_VERSION,
      cryo::plate::E9_ENGINE_VERSION,
      cryo::plate::E9_WATER_ENGINE_VERSION,
      cryo::plate::E16_TRANSIENT_ENGINE_VERSION,
      cryo::AdaptivePlateField{}.algorithmVersion,
      cryo::PLATE_LOOP_ENGINE_VERSION,
      std::string(cryo::cycle::CYCLE_ENGINE_VERSION),
  };
}

bool fingerprintInputsCurrent(const std::optional<std::string>& resultFingerprint,
                              const std::optional<std::string>& currentFingerprint) {
  return resultFingerprint.has_value() && currentFingerprint.has_value() &&
         !resultFingerprint->empty() && *resultFingerprint == *currentFingerprint;
}

std::string meshDescriptor(const cryo::PlateSimResult& result) {
  if (result.adaptive) {
    const cryo::AdaptivePlateField& f = *result.adaptive;
    return "adaptive leaves=" + std::to_string(f.cells.size()) +
           " min_cell_mm=" + fmt6g(f.minCellSize * 1e3) +
           " max_cell_mm=" + fmt6g(f.maxCellSize * 1e3) +
           " resolution=" + resolutionName(f.resolution);
  }
  std::size_t solidCells = 0;
  for (uint8_t s : result.solid) solidCells += s == 1 ? 1 : 0;
  return "uniform nx=" + std::to_string(result.grid.nx) + " ny=" + std::to_string(result.grid.ny) +
         " nz=" + std::to_string(result.grid.nz) + " dx_mm=" + fmt6g(result.grid.dx * 1e3) +
         " solid_cells=" + std::to_string(solidCells);
}

}  // namespace cryostudio
