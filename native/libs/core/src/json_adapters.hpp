// ============================================================================================
// json_adapters.hpp — nlohmann to_json/from_json for the cryo/types.hpp contract (N1.1).
//
// Conventions (from the cryo/types.hpp mirroring notes, binding):
//   - JSON keys are the C++ member names VERBATIM.
//   - std::optional<T> for a TS `field?: T`: ABSENT means the key is absent. from_json only
//     reads the key when present; to_json only emits the key when the optional has a value.
//     NEVER emits null for an absent optional.
//   - std::optional<T> for a TS `T | null` scalar (StatePoint.quality,
//     ChannelResult.exitQuality/dryoutS, LineProfilePoint.x): the key is present with a JSON
//     null when nullopt. These are handled by the per-type adapters below (writeNullable /
//     readNullable), NOT by the generic optional rule.
//   - Enums: serialize via the header's toString(); parse via the parseX() helpers here
//     (an unknown enum string throws std::runtime_error).
//   - Tagged unions dispatch on 'mode' / 'kind' / 'shape'.
//   - f64 arrays inside RESULTS may contain null == NaN. Result-array members route through
//     the golden.hpp loaders' convention (loadF64Array); the adapters here mirror that by
//     encoding NaN as null on write and null as NaN on read for those members.
//   - Key-scoped Infinity rule: CondenserParams.mediumFlowCapacity and
//     EvaporatorThermal.mediumFlowCapacity serialize as the STRING "Infinity" when +inf and
//     revive from it (exactly those keys; mirrors designFile.ts parse/serialize behavior).
//
// These adapters are intra-namespace free functions (found by ADL) rather than
// nlohmann::adl_serializer specializations, because several types are std::variant /
// std::optional-with-null that need bespoke dispatch. Every struct in cryo/types.hpp that
// appears in a design file or a golden fixture has a pair here.
// ============================================================================================
#pragma once

#include <nlohmann/json.hpp>

#include "cryo/types.hpp"

namespace cryo {

void to_json(nlohmann::json& j, const DiscretizationSpec& v);
void from_json(const nlohmann::json& j, DiscretizationSpec& v);

// ---- enum parsers (unknown string throws) --------------------------------------------------
WarningSeverity parseWarningSeverity(const std::string& s);
AccuracyClass parseAccuracyClass(const std::string& s);
AuditLevel parseAuditLevel(const std::string& s);
Backend parseBackend(const std::string& s);
ChargeSegment parseChargeSegment(const std::string& s);
SystemKind parseSystemKind(const std::string& s);
WettedMode parseWettedMode(const std::string& s);
BoilingCorrelation parseBoilingCorrelation(const std::string& s);
ChannelPhase parseChannelPhase(const std::string& s);

// ---- warnings / provenance -----------------------------------------------------------------
void to_json(nlohmann::json& j, const SimWarning& v);
void from_json(const nlohmann::json& j, SimWarning& v);
void to_json(nlohmann::json& j, const SolveAudit& v);
void from_json(const nlohmann::json& j, SolveAudit& v);
void to_json(nlohmann::json& j, const ResultProvenance& v);
void from_json(const nlohmann::json& j, ResultProvenance& v);

// ---- cycle: state points / components ------------------------------------------------------
void to_json(nlohmann::json& j, const StatePoint& v);
void from_json(const nlohmann::json& j, StatePoint& v);
void to_json(nlohmann::json& j, const CompressorParams& v);
void from_json(const nlohmann::json& j, CompressorParams& v);
void to_json(nlohmann::json& j, const CondenserParams& v);
void from_json(const nlohmann::json& j, CondenserParams& v);
void to_json(nlohmann::json& j, const EvaporatorThermal& v);
void from_json(const nlohmann::json& j, EvaporatorThermal& v);
void to_json(nlohmann::json& j, const EvaporatorImposedLoad& v);
void from_json(const nlohmann::json& j, EvaporatorImposedLoad& v);
void to_json(nlohmann::json& j, const EvaporatorSpec& v);
void from_json(const nlohmann::json& j, EvaporatorSpec& v);
void to_json(nlohmann::json& j, const ExpansionTxv& v);
void from_json(const nlohmann::json& j, ExpansionTxv& v);
void to_json(nlohmann::json& j, const ExpansionCapTube& v);
void from_json(const nlohmann::json& j, ExpansionCapTube& v);
void to_json(nlohmann::json& j, const ExpansionSpec& v);
void from_json(const nlohmann::json& j, ExpansionSpec& v);

// ---- refrigerant lines ---------------------------------------------------------------------
void to_json(nlohmann::json& j, const LineSegment& v);
void from_json(const nlohmann::json& j, LineSegment& v);
void to_json(nlohmann::json& j, const LineSpec& v);
void from_json(const nlohmann::json& j, LineSpec& v);
void to_json(nlohmann::json& j, const LoopLines& v);
void from_json(const nlohmann::json& j, LoopLines& v);
void to_json(nlohmann::json& j, const ComponentVolumes& v);
void from_json(const nlohmann::json& j, ComponentVolumes& v);
void to_json(nlohmann::json& j, const LineProfilePoint& v);
void from_json(const nlohmann::json& j, LineProfilePoint& v);
void to_json(nlohmann::json& j, const LineDrops::Profiles& v);
void from_json(const nlohmann::json& j, LineDrops::Profiles& v);
void to_json(nlohmann::json& j, const LineDrops& v);
void from_json(const nlohmann::json& j, LineDrops& v);
void to_json(nlohmann::json& j, const ChargeItem::SubSegment& v);
void from_json(const nlohmann::json& j, ChargeItem::SubSegment& v);
void to_json(nlohmann::json& j, const ChargeItem& v);
void from_json(const nlohmann::json& j, ChargeItem& v);

// ---- loop / system spec --------------------------------------------------------------------
void to_json(nlohmann::json& j, const CascadeHXSpec& v);
void from_json(const nlohmann::json& j, CascadeHXSpec& v);
void to_json(nlohmann::json& j, const AmbientConditions& v);
void from_json(const nlohmann::json& j, AmbientConditions& v);
void to_json(nlohmann::json& j, const LoopSpec& v);
void from_json(const nlohmann::json& j, LoopSpec& v);
void to_json(nlohmann::json& j, const SystemSpec& v);
void from_json(const nlohmann::json& j, SystemSpec& v);

// ---- cycle: results ------------------------------------------------------------------------
void to_json(nlohmann::json& j, const LoopResult::Charge& v);
void from_json(const nlohmann::json& j, LoopResult::Charge& v);
void to_json(nlohmann::json& j, const LoopResult& v);
void from_json(const nlohmann::json& j, LoopResult& v);
void to_json(nlohmann::json& j, const SystemResult::AmbientEcho& v);
void from_json(const nlohmann::json& j, SystemResult::AmbientEcho& v);
void to_json(nlohmann::json& j, const SystemResult& v);
void from_json(const nlohmann::json& j, SystemResult& v);

// ---- plate / channels: inputs --------------------------------------------------------------
void to_json(nlohmann::json& j, const TecStageSpec& v);  // E7γ (nested in HeatSourceRect.tec)
void from_json(const nlohmann::json& j, TecStageSpec& v);
void to_json(nlohmann::json& j, const HeatSourceRect& v);
void from_json(const nlohmann::json& j, HeatSourceRect& v);
void to_json(nlohmann::json& j, const IhsBlockSpec& v);  // E8/α (D-E8-1)
void from_json(const nlohmann::json& j, IhsBlockSpec& v);
void to_json(nlohmann::json& j, const LoadMap& v);
void from_json(const nlohmann::json& j, LoadMap& v);
void to_json(nlohmann::json& j, const PlateMaterial& v);
void from_json(const nlohmann::json& j, PlateMaterial& v);
void to_json(nlohmann::json& j, const PortBox& v);
void from_json(const nlohmann::json& j, PortBox& v);
void to_json(nlohmann::json& j, const PortSphere& v);
void from_json(const nlohmann::json& j, PortSphere& v);
void to_json(nlohmann::json& j, const PortRegion& v);
void from_json(const nlohmann::json& j, PortRegion& v);
void to_json(nlohmann::json& j, const ChannelFlowSpec& v);
void from_json(const nlohmann::json& j, ChannelFlowSpec& v);

// ---- plate / channels: results -------------------------------------------------------------
void to_json(nlohmann::json& j, const VoxelGridInfo& v);
void from_json(const nlohmann::json& j, VoxelGridInfo& v);
// E18 2D: the single-phase dP split ({friction, ports, acceleration}, Pa), written and read through
// ChannelResult's writeOpt/readOpt (absent ⇒ no key).
void to_json(nlohmann::json& j, const ChannelDpParts& v);
void from_json(const nlohmann::json& j, ChannelDpParts& v);
void to_json(nlohmann::json& j, const ChannelResult& v);
void from_json(const nlohmann::json& j, ChannelResult& v);
void to_json(nlohmann::json& j, const PlateChannelsResult& v);
void from_json(const nlohmann::json& j, PlateChannelsResult& v);

// ---- E1 saturation table -------------------------------------------------------------------
void to_json(nlohmann::json& j, const SatTable& v);
void from_json(const nlohmann::json& j, SatTable& v);

}  // namespace cryo
