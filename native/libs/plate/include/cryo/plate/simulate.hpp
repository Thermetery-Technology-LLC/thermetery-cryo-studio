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

#include <functional>
#include <optional>
#include <string>

#include "cryo/conduction.hpp"  // ConductionBackend
#include "cryo/types.hpp"       // PlateSimInput, PlateSimResult, SatTable, LiquidPropTable

namespace cryo::plate {

class ThinFeatureMeasurementCache;  // cryo/plate/thin_features.hpp (step 2C.5b)

/// Method/schema refusal before geometry or property work; absent/explicit Uniform returns nullopt.
std::optional<cryo::PlateSimResult> plateDiscretizationRefusal(const cryo::PlateSimInput& input);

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
