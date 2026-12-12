// ============================================================================================
// cryo/plate/simulate.hpp — full cold-plate thermal solve (1:1 port of runPlateSim, index.ts).
//
// mesh → voxelize → classify voids → wetted/ambient faces → heat loads → (E1: runCoupledChannels
// when `channels` + a SatTable are present | E0: uniform-h conduction) → finalize (Tmax /
// TmaxLocation / TbaseAvg / Rjc / energyBalance / warnings) → PlateSimResult. The single "solve a
// design" entry the native app (N3.3 solver thread) drives.
//
// COOLPROP-FREE: the caller passes the SatTable for the E1 path (nullopt ⇒ E0); the app builds it
// via cryo_props (buildSatTable) — the plate lab never links CoolProp. `backend` null ⇒ a fresh
// CPU-f64 conduction backend; the app passes a GPU-f64 backend to run the whole solve on device.
// ============================================================================================
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

#include "cryo/conduction.hpp"  // ConductionBackend
#include "cryo/types.hpp"       // PlateSimInput, PlateSimResult, SatTable, LiquidPropTable

namespace cryo::plate {

class ThinFeatureMeasurementCache;  // cryo/plate/thin_features.hpp (step 2C.5b)

/// E18 2A.7 (frame-and-ports F1-2B-03): the body-layer arguments a channel couple passes to
/// resolveChannelPorts (its `addedLayers` and `plateTopLayer`), the one rule simulatePlate and the
/// native port check (checkPorts in the Plate Lab port placement model) both apply. Fed only when
/// source bodies were placed (`bodiesActive`): an IHS slab also augments the grid, and the couples
/// run it at zero layers. Then `addedLayers` is the body augment below the plate and
/// `plateTopLayer` = addedLayers + `plateGridNz`, the layer count of the plate-only voxel grid
/// (voxelize's own nz, voxelGridEstimate of the plate mesh's extents). Without bodies both are
/// the defaults: 0 and absent.
struct ChannelPortLayers {
  std::int64_t addedLayers{0};
  std::optional<std::int64_t> plateTopLayer;
};
ChannelPortLayers channelPortLayers(bool bodiesActive, std::int64_t addedLayers,
                                    std::int64_t plateGridNz);

/// Method/schema refusal before geometry or property work; absent/explicit Uniform returns nullopt.
std::optional<cryo::PlateSimResult> plateDiscretizationRefusal(const cryo::PlateSimInput& input);

/// E19 no-cap: stage A of the host memory admission alone, for a caller that must refuse before
/// its own work on the grid (the app's Run). The refusal preparePlate gives before voxelize, or
/// nullopt: no budget, an invalid size or box, a grid past the structural ceiling, or a lower
/// bound that fits. Uniform only: an Adaptive caller does not ask.
std::optional<cryo::PlateSimResult> hostMemoryStageARefusal(const cryo::PlateSimInput& input);

/// E19 run window: the progress note that means "one conduction solve follows and it is the only
/// one". Inside simulatePlate only the plain Uniform forward path reports this note before its
/// first conduction solve; a caller that runs simulatePlate as a probe (the coupled run cache, the
/// cycle heat-transfer probe) reports it once per probe. The run window draws a measured bar for
/// a job whose first solve starts right after this note.
inline constexpr const char* kSingleSolveProgressNote = "solving conduction (CG)";

/// E19 run window: the progress note a plate forward solve reports last, once its result is
/// built ("done"); the coupled module reports it too when it ends on a replayed probe. A caller
/// that runs simulatePlate as a probe (the cycle-backed solve-for) reports it once per probe, so
/// it does not mean that the caller's job has ended: the app's coupled and loop lanes do not
/// publish it (lead ruling 50).
inline constexpr const char* kDoneProgressNote = "done";

/// `liquidTable` (E7β) is present-IFF the input carries `channels.phase == 'singlePhase'`; the
/// single-phase branch consumes it (mirror of runPlateSim's 4th arg). `scTable` (E7ζ) is
/// present-IFF `channels.phase == 'supercritical'` AND the caller's prep validated P > Pcrit and
/// built the CO2 table (mirror of runPlateSim's 5th arg; a null scTable on a supercritical input
/// falls through to the bare E0 result — the prep already emitted the honest cause). Absent ⇒
/// the E1/E0 paths.
///
/// `thinFeatureCache` (step 2C.5b): a caller that solves one mesh many times (the cycle-coupled
/// search) passes one cache to every call, so the thin-feature measurement is taken once. Null
/// keeps the behaviour before the cache for a forward solve; a solve-for always shares one
/// measurement across its probes, through this cache when given, else through its own. Results,
/// warnings included, are the same bytes with or without it.
///
/// A cryo::conduction::SolveCancelled thrown by `onProgress` or by the backend's solve monitor
/// propagates out of simulatePlate: no result is built and the caller owns the catch. And when
/// `cancelled` turns true during the preparation of a Uniform run (voxelize, void
/// classification, between those phases; E19 P9), simulatePlate throws SolveCancelled. Empty, or
/// never true there: the result is the same bytes as without it.
cryo::PlateSimResult simulatePlate(
    const cryo::PlateSimInput& input,
    const std::optional<cryo::SatTable>& table,
    cryo::conduction::ConductionBackend* backend = nullptr,
    const std::function<void(std::optional<double>, const std::string&)>& onProgress = {},
    const std::optional<cryo::LiquidPropTable>& liquidTable = std::nullopt,
    const std::optional<cryo::SupercriticalPropTable>& scTable = std::nullopt,
    const std::function<bool()>& cancelled = {},
    ThinFeatureMeasurementCache* thinFeatureCache = nullptr);

}  // namespace cryo::plate
