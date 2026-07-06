// ============================================================================================
// design_lower.cpp — DesignFile → PlateSimInput (see design_lower.hpp for the porting contract).
// ============================================================================================
#include "cryo/plate/design_lower.hpp"

#include <algorithm>
#include <cmath>

#include "cryo/plate/sample.hpp"  // generateSamplePlate
#include "design_file.hpp"        // cryo::DesignFile (core/src is on cryo_core's PUBLIC include path)

namespace cryo::plate {

namespace {

// Web defaults from src/store/appStore.ts defaultPlate — applied when a design omits a key, so
// lowering matches "open this file in a fresh session" (loadDesign patches file keys over the
// session's plate state, which starts at these defaults).
constexpr double kDefaultHCoolant = 6000.0;      // W/(m²·K)
constexpr double kDefaultTcoolantK = 253.15;     // K (-20 °C), the TcoolantManual default
constexpr double kDefaultVoxelSize = 1e-3;       // m

}  // namespace

DesignLowerResult lowerDesign(const cryo::DesignFile& design) {
  DesignLowerResult out;
  const auto& plate = design.plate();
  if (!plate.present) {
    out.error = "Design file has no plate section to solve.";
    return out;
  }

  PlateSimInput input;

  // --- mesh: geometry is not serialized (only meshName). Rebuild the procedural sample; a named
  //     STL cannot be reconstructed from the design file alone (needs re-import). ---------------
  const std::string meshName = plate.meshName.value_or(std::string{});
  if (meshName.empty() || meshName == kSampleMeshName) {
    input.mesh = generateSamplePlate();
  } else {
    out.error = "Design references imported mesh \"" + meshName +
                "\"; re-import the STL to solve (native standalone rebuilds only the procedural "
                "sample plate).";
    return out;
  }

  // --- scalar plate fields (file value, else web default) ------------------------------------
  input.material = plate.material.value_or(PlateMaterial{"Copper", 390.0});
  input.hCoolant = plate.hCoolant.value_or(kDefaultHCoolant);
  input.wettedMode = plate.wettedMode.value_or(WettedMode::InternalChannels);
  input.voxelSize = plate.voxelSize.value_or(kDefaultVoxelSize);
  input.load = plate.load.value_or(LoadMap{});

  // Tcoolant: the native standalone has no cycle solve, so effectiveTcoolant() always falls back
  // to TcoolantManual — regardless of TcoolantMode ("fromCycle" degrades to it). appStore.ts:669.
  input.Tcoolant = plate.tcoolantManual.value_or(kDefaultTcoolantK);

  if (!(input.voxelSize > 0) || !std::isfinite(input.voxelSize)) {
    out.error = "Design plate.voxelSize must be a positive length in metres.";
    return out;
  }

  // --- channels (E1): mirror appStore.ts effectiveChannelSpec for a no-cycle context ----------
  const auto& ui = design.channelsUI();
  if (ui.enabled && ui.inlet.has_value() && ui.outlet.has_value()) {
    if (ui.source == "manual") {
      // refrigerant = refrigerantManual ?? compressor node's refrigerant. The native DesignFile
      // does not reify the builder graph, so only refrigerantManual is available here.
      const bool haveRefrigerant = ui.refrigerantManual.has_value() && !ui.refrigerantManual->empty();
      if (haveRefrigerant && ui.mdotManual > 0 && ui.inletPressureManual > 0) {
        ChannelFlowSpec spec;
        spec.refrigerant = *ui.refrigerantManual;
        spec.mdotTotal = ui.mdotManual;
        spec.inletPressure = ui.inletPressureManual;
        spec.inletEnthalpy = 0.0;  // caller resolves from inletQuality via the built sat table
        spec.inletQuality = std::min(1.0, std::max(0.0, ui.inletQualityManual));
        spec.inlet = *ui.inlet;
        spec.outlet = *ui.outlet;
        spec.correlation = ui.correlation;
        input.channels = std::move(spec);
        out.needsSatTable = true;
      }
      // else: effectiveChannelSpec returns null ⇒ E0 (channels left absent).
    }
    // source == "fromCycle": no low loop natively ⇒ effectiveChannelSpec returns null ⇒ E0.
  }

  out.input = std::move(input);
  out.ok = true;
  return out;
}

}  // namespace cryo::plate
