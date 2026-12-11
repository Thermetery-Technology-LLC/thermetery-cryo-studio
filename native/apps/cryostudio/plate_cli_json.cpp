// ============================================================================================
// plate_cli_json.cpp — deterministic app-owned Plate CLI dump schema.
// ============================================================================================
#include "plate_cli_json.hpp"

#include <string>
#include <utility>
#include <vector>

#include "coolant_fluid_json.hpp"   // E15/M1: coolantFluidSpecToOjson (the loop's fluid object)
#include "cryo/plate/simulate.hpp"
#include "cryo/plate_loop.hpp"
#include "json_adapters.hpp"
#include "secondary_loop_json.hpp"  // E15/M1: lines / pump / sink writers (the design-file order)

namespace cryostudio {

namespace {
// E17 1C.1: a mesh positions array under the requested encoding (Omit ⇒ []).
nlohmann::json positionsJson(const std::vector<float>& positions, MeshEncoding meshes) {
  return meshes == MeshEncoding::Full ? nlohmann::json(positions) : nlohmann::json::array();
}
}  // namespace

nlohmann::json canonicalPlateInputJson(const cryo::PlateSimInput& input, MeshEncoding meshes) {
  nlohmann::json json;
  json["mesh"] = {{"positions", positionsJson(input.mesh.positions, meshes)}};
  json["voxelSize"] = input.voxelSize;
  if (input.discretization) json["discretization"] = *input.discretization;
  json["material"] = input.material;
  json["hCoolant"] = input.hCoolant;
  json["Tcoolant"] = input.Tcoolant;
  json["wettedMode"] = std::string(cryo::toString(input.wettedMode));
  json["floodLevel"] =
      input.floodLevel.has_value() ? nlohmann::json(*input.floodLevel) : nlohmann::json(nullptr);
  json["floodVaporH"] = input.floodVaporH.has_value()
                            ? nlohmann::json(*input.floodVaporH)
                            : nlohmann::json(nullptr);
  if (input.flooded.has_value()) {
    nlohmann::json flooded{{"refrigerant", input.flooded->refrigerant},
                           {"pressure", input.flooded->pressure}};
    if (input.flooded->chargeInverse.has_value()) {
      const cryo::FloodedChargeInverse& inverse = *input.flooded->chargeInverse;
      flooded["chargeInverse"] = {{"commandedKg", inverse.commandedKg},
                                   {"externalInventoryKg", inverse.externalInventoryKg},
                                   {"mdotTotal", inverse.mdotTotal}};
    }
    // E12 (D-E12-3): the opt-in jet block. Present-IFF-set — a jet-less dump emits NO key, so
    // every pre-E12 dump stays byte-identical. The drive is nozzleVelocity XOR volumetricFlow,
    // and only the one that is set is written (the reader treats "both" as a spec error, so a
    // canonical dump must never manufacture the other half).
    if (input.flooded->jet.has_value()) {
      const cryo::FloodedJetSpec& j = *input.flooded->jet;
      nlohmann::json jet{{"jets", j.jets},
                         {"nozzleDiameter", j.nozzleDiameter},
                         {"pitch", j.pitch},
                         {"standoff", j.standoff},
                         {"target",
                          {{"x", j.target.x}, {"y", j.target.y}, {"w", j.target.w},
                           {"d", j.target.d}}}};
      if (j.nozzleVelocity.has_value()) jet["nozzleVelocity"] = *j.nozzleVelocity;
      if (j.volumetricFlow.has_value()) jet["volumetricFlow"] = *j.volumetricFlow;
      // E12γ: the third drive. Present-IFF-ENGAGED (`false` emits no key), so every velocity- and
      // flow-driven dump — and every pre-E12γ dump — is byte-identical. Note what a `fromCycle`
      // dump means: this is the canonical INPUT, so it is the spec AS AUTHORED. The coupled layer
      // rewrites the drive to a concrete `volumetricFlow` before the plate solve, and a dump taken
      // after that rewrite correctly shows the resolved flow rather than the flag.
      if (j.fromCycle) jet["fromCycle"] = true;
      if (j.circulationRatio.has_value()) jet["circulationRatio"] = *j.circulationRatio;
      if (j.chfMultiplier.has_value()) jet["chfMultiplier"] = *j.chfMultiplier;
      flooded["jet"] = std::move(jet);
    }
    json["flooded"] = std::move(flooded);
  } else {
    json["flooded"] = nullptr;
  }
  json["load"] = input.load;
  // E8/α (D-E8-8, review persistence MAJOR-3): the canonical INPUT dump must see the slab, or the
  // --check-input-vs-lower guard is blind to exactly the lowering-drift class MAJOR-2 was (both
  // sides omitted it ⇒ false MATCH). Present-IFF-set, the plateSectionToOjson field order —
  // absent emits NO key, so every slab-less legacy dump stays byte-identical.
  if (input.ihsBlock.has_value()) {
    json["ihsBlock"] = {{"x", input.ihsBlock->x},
                        {"y", input.ihsBlock->y},
                        {"w", input.ihsBlock->w},
                        {"d", input.ihsBlock->d},
                        {"thicknessMm", input.ihsBlock->thicknessMm}};
  }
  // E13/P0 (D-E13-9): the canonical INPUT dump must see bodies + interfaces too, or
  // --check-input-vs-lower is blind to a lowering that drops them. Present-IFF-non-empty.
  if (!input.sourceBodies.empty()) {
    nlohmann::json arr = nlohmann::json::array();
    for (const cryo::SourceBodySpec& b : input.sourceBodies) {
      nlohmann::json e{{"id", b.id}, {"x", b.x}, {"y", b.y}, {"w", b.w},
                       {"d", b.d},   {"h", b.h}, {"power", b.power}};
      if (b.material.has_value()) e["material"] = *b.material;  // E13/P1, present-IFF-set
      // E14/M1 (D-E14-3): heat regions must ride the canonical INPUT dump too, or
      // --check-input-vs-lower is blind to a lowering that drops them (the D-E13-9 argument,
      // one level down). Present-IFF-non-empty, the serializer's key order.
      if (!b.regions.empty()) {
        nlohmann::json regions = nlohmann::json::array();
        for (const cryo::HeatRegionSpec& g : b.regions)
          regions.push_back({{"id", g.id}, {"x", g.x}, {"y", g.y}, {"z", g.z},
                             {"w", g.w},   {"d", g.d}, {"h", g.h}, {"power", g.power}});
        e["regions"] = std::move(regions);
      }
      // E14/M4 (D-E14-12): the component index, present-IFF-set, last like the serializer's
      // key (the dump is a sorted nlohmann::json, so the order here is for the reader only).
      if (b.component.has_value()) e["component"] = *b.component;
      arr.push_back(std::move(e));
    }
    json["sourceBodies"] = std::move(arr);
  }
  // E14/M4: the resolved component meshes, present-IFF some body is tagged (the resolver leaves
  // the vector empty otherwise), one slot per ORIGINAL split index — a hidden or untagged slot is
  // null, so the indices --check-input-vs-lower compares stay the persisted ones.
  if (!input.sourceBodyComponents.empty()) {
    nlohmann::json components = nlohmann::json::array();
    for (const auto& c : input.sourceBodyComponents)
      components.push_back(c ? nlohmann::json{{"positions", positionsJson(c->positions, meshes)}}
                            : nlohmann::json(nullptr));
    json["sourceBodyComponents"] = std::move(components);
  }
  if (!input.interfaces.empty()) {
    nlohmann::json arr = nlohmann::json::array();
    for (const cryo::InterfaceSpec& itf : input.interfaces) {
      nlohmann::json e{{"a", itf.a}, {"b", itf.b}, {"resistance", itf.resistance}};
      if (itf.timThicknessMm.has_value()) e["timThicknessMm"] = *itf.timThicknessMm;
      if (itf.timK.has_value()) e["timK"] = *itf.timK;
      arr.push_back(std::move(e));
    }
    json["interfaces"] = std::move(arr);
  }
  // D-V4-2 / D-V4-7: same argument for the cell-cap overrides — omitting them here made
  // --check-input-vs-lower structurally unable to see that lowerDesign dropped both (two dumps
  // byte-identical regardless of the caps ⇒ false MATCH, in BOTH directions: a raised cap that
  // the legacy path refuses, and a lowered cap it ignores). Present-IFF-set, so every dump from
  // a design without caps stays byte-identical.
  if (input.maxTotalCells.has_value()) json["maxTotalCells"] = *input.maxTotalCells;
  if (input.maxSolidCells.has_value()) json["maxSolidCells"] = *input.maxSolidCells;
  json["hAmbient"] =
      input.hAmbient.has_value() ? nlohmann::json(*input.hAmbient) : nlohmann::json(nullptr);
  json["Tambient"] =
      input.Tambient.has_value() ? nlohmann::json(*input.Tambient) : nlohmann::json(nullptr);
  json["maxIterations"] = input.maxIterations.has_value()
                              ? nlohmann::json(*input.maxIterations)
                              : nlohmann::json(nullptr);
  json["tolerance"] =
      input.tolerance.has_value() ? nlohmann::json(*input.tolerance) : nlohmann::json(nullptr);
  json["channels"] =
      input.channels.has_value() ? nlohmann::json(*input.channels) : nlohmann::json(nullptr);
  if (input.bath.has_value()) {
    const cryo::BathSpec& bath = *input.bath;
    nlohmann::json bathJson{{"family", std::string(cryo::toString(bath.family))},
                            {"fluid", bath.fluid},
                            {"seal", bath.seal}};
    // E7ε: echo `loop` only when present (absent ⇔ nullopt ⇔ 'open', byte-identical).
    if (bath.loop.has_value()) bathJson["loop"] = std::string(cryo::toString(*bath.loop));
    if (bath.pressure.has_value()) bathJson["pressure"] = *bath.pressure;
    if (bath.bathTemp.has_value()) bathJson["bathTemp"] = *bath.bathTemp;
    nlohmann::json poured = nlohmann::json::object();
    if (bath.poured.volumeM3.has_value()) poured["volumeM3"] = *bath.poured.volumeM3;
    if (bath.poured.massKg.has_value()) poured["massKg"] = *bath.poured.massKg;
    bathJson["poured"] = std::move(poured);
    json["bath"] = std::move(bathJson);
  } else {
    json["bath"] = nullptr;
  }
  return json;
}

nlohmann::json canonicalPlateResultJson(const cryo::PlateSimResult& result) {
  nlohmann::json json;
  json["ok"] = result.ok;
  if (result.adaptive) {
    const auto& field = *result.adaptive;
    const auto resolutionName = [](cryo::AdaptiveResolutionState state) {
      switch (state) {
        case cryo::AdaptiveResolutionState::NotChecked: return "notChecked";
        case cryo::AdaptiveResolutionState::TargetMet: return "targetMet";
        case cryo::AdaptiveResolutionState::BudgetExhausted: return "budgetExhausted";
        case cryo::AdaptiveResolutionState::Unresolved: return "unresolved";
        case cryo::AdaptiveResolutionState::Cancelled: return "cancelled";
      }
      return "unresolved";
    };
    const auto patchName = [](cryo::AdaptivePatchKind kind) {
      switch (kind) {
        case cryo::AdaptivePatchKind::Adiabatic: return "adiabatic";
        case cryo::AdaptivePatchKind::Coolant: return "coolant";
        case cryo::AdaptivePatchKind::Ambient: return "ambient";
        case cryo::AdaptivePatchKind::Source: return "source";
        case cryo::AdaptivePatchKind::Contact: return "contact";
      }
      return "adiabatic";
    };
    const auto& policy = field.requestedPolicy;
    nlohmann::json adaptive{{"version", field.version}, {"algorithmVersion", field.algorithmVersion},
        {"domainMin", field.domainMin}, {"domainMax", field.domainMax},
        {"meshFingerprint", field.meshFingerprint}, {"physicalFingerprint", field.physicalFingerprint},
        {"minCellSize", field.minCellSize}, {"maxCellSize", field.maxCellSize}, {"dofs", field.dofs},
        {"resolution", resolutionName(field.resolution)},
        {"resolutionReason", field.resolutionReason}, {"executionBackend",field.executionBackend},
        {"requestedPolicy", {{"minCellSize", policy.minCellSize}, {"maxCellSize", policy.maxCellSize},
            {"maxCells", policy.maxCells}, {"maxRefinementPasses", policy.maxRefinementPasses},
            {"temperatureTolerance", policy.temperatureTolerance}}}};
    if(policy.markingFraction)adaptive["requestedPolicy"]["markingFraction"]=*policy.markingFraction;  // E17 1D.8: present only when set
    if(field.executionDevice)adaptive["executionDevice"]=*field.executionDevice;
    if(field.executionFallbackReason)adaptive["executionFallbackReason"]=*field.executionFallbackReason;
    adaptive["cells"] = nlohmann::json::array();
    for (const auto& cell : field.cells) {
      nlohmann::json entry{{"min", cell.min}, {"max", cell.max}, {"temperature", cell.temperature},
                          {"excluded", cell.excluded}, {"bodyId", cell.bodyId}};
      if (cell.heatFlux) entry["heatFlux"] = *cell.heatFlux;
      adaptive["cells"].push_back(std::move(entry));
    }
    adaptive["patches"] = nlohmann::json::array();
    for (const auto& patch : field.patches) {
      nlohmann::json entry{{"a", patch.a}, {"b", patch.b}, {"axis", patch.axis},
          {"direction", patch.direction}, {"min", patch.min}, {"max", patch.max}, {"area", patch.area},
          {"traceA", patch.traceA}, {"traceB", patch.traceB}, {"heatRateA", patch.heatRateA},
          {"heatRateB", patch.heatRateB}, {"kind", patchName(patch.kind)}, {"entityId", patch.entityId},
          {"channel", patch.channel}, {"bin", patch.bin}};
      if(patch.exchangeArea)entry["exchangeArea"]=*patch.exchangeArea;
      adaptive["patches"].push_back(std::move(entry));
    }
    adaptive["levels"] = nlohmann::json::array();
    if(field.transientFrame) {
      const auto& frame=*field.transientFrame;
      adaptive["transientFrame"]={{"runFingerprint",frame.runFingerprint},
          {"stepIndex",frame.stepIndex},{"timeS",frame.timeS}};
    }
    for (const auto& level : field.levels) {
      nlohmann::json entry{{"pass", level.pass}, {"cells", level.cells}, {"dofs", level.dofs},
          {"Tmax", level.Tmax}, {"TbaseAvg", level.TbaseAvg}, {"Qout", level.Qout},
          {"meshFingerprint", level.meshFingerprint}, {"maxIndicator", level.maxIndicator},
          {"markedCells", level.markedCells}, {"topologyIdentity",level.topologyIdentity},
          {"wettedArea",level.wettedArea}, {"temperatures",level.temperatures}};
      if (level.temperatureChange) entry["temperatureChange"] = *level.temperatureChange;
      adaptive["levels"].push_back(std::move(entry));
    }
    json["adaptive"] = std::move(adaptive);
  }
  json["grid"] = result.grid;
  json["solid"] = result.solid;
  json["T"] = result.T;
  json["Tmax"] = result.Tmax;
  json["TmaxLocation"] = result.TmaxLocation;
  json["TbaseAvg"] = result.TbaseAvg;
  json["Rjc"] = result.Rjc;
  json["totalPower"] = result.totalPower;
  json["wettedArea"] = result.wettedArea;
  json["energyBalance"] = {{"Qin", result.energyBalance.Qin},
                            {"Qout", result.energyBalance.Qout},
                            {"relError", result.energyBalance.relError}};
  json["iterations"] = result.iterations;
  json["residual"] = result.residual;
  json["warnings"] = result.warnings;
  json["error"] =
      result.error.has_value() ? nlohmann::json(*result.error) : nlohmann::json(nullptr);
  json["channels"] =
      result.channels.has_value() ? nlohmann::json(*result.channels) : nlohmann::json(nullptr);
  if (result.flooded.has_value()) {
    const cryo::FloodedChargeResult& flooded = *result.flooded;
    json["flooded"] = {{"levelFraction", flooded.levelFraction},
                        {"levelHeightM", flooded.levelHeightM},
                        {"swellFraction", flooded.swellFraction},
                        {"liquidMassKg", flooded.liquidMassKg},
                        {"vaporMassKg", flooded.vaporMassKg},
                        {"chfRatio", flooded.chfRatio},
                        {"outerIterations", flooded.outerIterations},
                        {"converged", flooded.converged}};
  }
  if (result.contactSources.has_value()) {
    nlohmann::json contacts = nlohmann::json::array();
    for (const cryo::ContactSourceResult& contact : *result.contactSources) {
      nlohmann::json entry{{"TbaseAvg", contact.TbaseAvg},
                           {"appliedPower", contact.appliedPower},
                           {"contactResistance", contact.contactResistance},
                           {"junctionTemp", contact.junctionTemp},
                           {"junctionTempPeak", contact.junctionTempPeak}};  // D-V4-1
      if (contact.label.has_value()) entry["label"] = *contact.label;
      // E8/α (D-E8-4): meshed-IHS extras, present IFF this source is on-slab (post-assigned, the
      // presence rule — absent on every lumped/off-slab source so pre-E8 results stay byte-identical).
      if (contact.onIhs.has_value()) entry["onIhs"] = *contact.onIhs;
      if (contact.spreadRatio.has_value()) entry["spreadRatio"] = *contact.spreadRatio;
      if (contact.tim1R.has_value()) entry["tim1R"] = *contact.tim1R;
      if (contact.tim2R.has_value()) entry["tim2R"] = *contact.tim2R;
      contacts.push_back(std::move(entry));
    }
    json["contactSources"] = std::move(contacts);
  }
  // E13/P0 (D-E13-5): per-body readouts — present IFF the input carried sourceBodies (the
  // contactSources presence rule); interfaceR only when an interface applied.
  if (result.sourceBodies.has_value()) {
    nlohmann::json bodies = nlohmann::json::array();
    for (const cryo::SourceBodyResult& b : *result.sourceBodies) {
      nlohmann::json entry{{"id", b.id},
                           {"appliedPower", b.appliedPower},
                           {"cellCount", b.cellCount},
                           {"TmeanBody", b.TmeanBody},
                           {"TpeakBody", b.TpeakBody},
                           {"TmatingAvg", b.TmatingAvg},
                           {"interfaceDrop", b.interfaceDrop},
                           {"junctionTemp", b.junctionTemp},
                           {"fidelity", b.fidelity}};
      if (b.interfaceR.has_value()) entry["interfaceR"] = *b.interfaceR;
      bodies.push_back(std::move(entry));
    }
    json["sourceBodies"] = std::move(bodies);
  }
  // E14 (D-E14-11): what each load ACTUALLY landed on — heat REGION rows (M1) and face-directed
  // RECT rows (M2) in one array. Present-IFF-PLACED (the sourceBodies rule): a design with no
  // heat region and no face load emits no key, so every pre-E14 dump stays byte-identical.
  // This is the readout that makes the authored-vs-landed flux gap visible: `junctionTemp`
  // computes q″ from the AUTHORED w·d while the field is charged over the LANDED cells (a 4.5 K
  // gap on the reference fixture).
  if (result.loadPlacements.has_value()) {
    nlohmann::json placements = nlohmann::json::array();
    for (const cryo::LoadPlacementResult& lp : *result.loadPlacements) {
      placements.push_back(nlohmann::json{{"key", lp.key},
                                          {"kind", lp.kind},
                                          {"appliedPower", lp.appliedPower},
                                          {"cellCount", lp.cellCount},
                                          {"landedArea", lp.landedArea},
                                          {"fluxDensity", lp.fluxDensity},
                                          {"depthSpanCells", lp.depthSpanCells}});
    }
    json["loadPlacements"] = std::move(placements);
  }
  // E7α bath readouts — present IFF a bath solve produced a result (post-assigned, the
  // flooded/contactSources presence rule). Optional scalars added only when set (D-E7-21).
  if (result.bath.has_value()) {
    const cryo::BathResult& bath = *result.bath;
    nlohmann::json entry{{"family", std::string(cryo::toString(bath.family))},
                         {"levelFraction", bath.levelFraction},
                         {"levelHeightM", bath.levelHeightM},
                         {"submergedArea", bath.submergedArea},
                         {"poolDuty", bath.poolDuty}};
    if (bath.boiloffKgS.has_value()) entry["boiloffKgS"] = *bath.boiloffKgS;
    if (bath.boiloffLh.has_value()) entry["boiloffLh"] = *bath.boiloffLh;
    if (bath.timeToDryS.has_value()) entry["timeToDryS"] = *bath.timeToDryS;
    if (bath.chfRatio.has_value()) entry["chfRatio"] = *bath.chfRatio;
    if (bath.Tbath.has_value()) entry["Tbath"] = *bath.Tbath;
    if (bath.peakWallSuperheat.has_value()) entry["peakWallSuperheat"] = *bath.peakWallSuperheat;
    json["bath"] = std::move(entry);
  }
  // E5γ solve-for-power readout — present IFF the input carried solveFor with a uniquely
  // matched label (the flooded/contactSources presence rule). allowablePower /
  // achievedJunctionTemp added only when set (finite-guarded, D-E7-21).
  if (result.solveForResult.has_value()) {
    const cryo::SolveForResult& s = *result.solveForResult;
    nlohmann::json entry{{"label", s.label},
                         {"method", s.method},
                         {"solves", s.solves},
                         {"converged", s.converged}};
    if (s.allowablePower.has_value()) entry["allowablePower"] = *s.allowablePower;
    if (s.achievedJunctionTemp.has_value()) entry["achievedJunctionTemp"] = *s.achievedJunctionTemp;
    // D-V4-8: pool-boiling binding constraint, present-IFF a pool mode ran solve-for (post-assigned,
    // the presence rule — absent on every non-pool solve-for so the frozen E0/E1 goldens gain no key).
    if (s.bindingConstraint.has_value()) entry["bindingConstraint"] = *s.bindingConstraint;
    // D-V5-4: coupled loop readout, present-IFF the coupled module produced the result (the presence
    // rule — absent on every plate-local solve-for so the frozen goldens gain no key). Mirror of the
    // web SolveForResult.loop shape (the canonicalizer sorts keys, so field order is not load-bearing).
    if (s.loop.has_value()) {
      nlohmann::json loopJson{{"poolPressure", s.loop->poolPressure},
                              {"poolTemp", s.loop->poolTemp},
                              {"cycleResidual", s.loop->cycleResidual},
                              {"cycleConverged", s.loop->cycleConverged}};
      // D-V6-2: loop capacity `x` + turndown floor, each present-IFF resolved (the canonicalizer
      // drops undefined; native writes the key only when set — mirror of the web post-assign rule).
      if (s.loop->capacity.has_value()) loopJson["capacity"] = *s.loop->capacity;
      if (s.loop->turndownFloor.has_value()) loopJson["turndownFloor"] = *s.loop->turndownFloor;
      entry["loop"] = std::move(loopJson);
    }
    json["solveForResult"] = std::move(entry);
  }
  // D-V6-2/D-V6-3: coupled-FORWARD loop readout — present IFF a From-cycle flooded FORWARD run was
  // routed through the coupled module and the cycle was feasible (post-assigned, the presence rule —
  // absent on every plate-local / solve-for path so existing results stay byte-identical).
  if (result.forwardLoop.has_value()) {
    const cryo::CoupledForwardLoop& fl = *result.forwardLoop;
    nlohmann::json flJson{{"poolPressure", fl.poolPressure},
                          {"poolTemp", fl.poolTemp},
                          {"cycleResidual", fl.cycleResidual},
                          {"cycleConverged", fl.cycleConverged}};
    if (fl.capacity.has_value()) flJson["capacity"] = *fl.capacity;
    json["forwardLoop"] = std::move(flJson);
  }
  // E7γ TEC stage readouts — present IFF any rect carries `tec` (post-assigned, the
  // flooded/contactSources presence rule). COP added only when set (finite-guarded, D-E7-21).
  if (result.tecStages) json["tecStages"] = tecStagesJson(*result.tecStages);
  return json;
}

nlohmann::json tecStagesJson(const std::vector<cryo::TecStageResult>& stages) {
  nlohmann::json rows = nlohmann::json::array();
  for (const cryo::TecStageResult& s : stages) {
    nlohmann::json entry{{"current", s.current}, {"alpha", s.alpha}, {"R", s.R},
                         {"K", s.K},             {"Tc", s.Tc},       {"Th", s.Th},
                         {"Qc", s.Qc},           {"Qh", s.Qh},       {"powerElec", s.powerElec}};
    if (s.label.has_value()) entry["label"] = *s.label;
    if (s.COP.has_value()) entry["COP"] = *s.COP;
    rows.push_back(std::move(entry));
  }
  return rows;
}

namespace {
// E13/P2: the CoolantState carrier, shared by the inlet/outlet/mixedExit sites. `quality` is
// present-IFF-set (absent on a single-phase loop), never manufactured.
nlohmann::json coolantStateJson(const cryo::CoolantState& s) {
  nlohmann::json j{{"pressure", s.pressure},
                   {"enthalpy", s.enthalpy},
                   {"temperature", s.temperature},
                   {"clamped", s.clamped}};
  if (s.quality.has_value()) j["quality"] = *s.quality;
  return j;
}
}  // namespace

nlohmann::json canonicalPlateLoopSpecJson(const cryo::PlateLoopSpec& spec, MeshEncoding meshes) {
  nlohmann::json json;
  nlohmann::json inlet{{"fluid", spec.inlet.fluid},
                       {"phase", spec.inlet.phase == cryo::LoopPhase::SinglePhase ? "singlePhase"
                                                                                  : "twoPhase"},
                       {"mdotTotal", spec.inlet.mdotTotal},
                       {"pressure", spec.inlet.pressure},
                       {"enthalpy", spec.inlet.enthalpy}};
  if (spec.inlet.quality.has_value()) inlet["quality"] = *spec.inlet.quality;
  if (spec.inlet.temperature.has_value()) inlet["temperature"] = *spec.inlet.temperature;
  json["inlet"] = std::move(inlet);
  // E15/M1 (D-E15-11/13): the secondary block, present-IFF authored, in the design-file order
  // (the ordered_json writers re-parsed into the sorted canonical form — key ORDER inside the
  // canonical dump is alphabetical like every other object here; the design file keeps the
  // authored order).
  // The replace handler keeps a user string with invalid UTF-8 (a fluid name or label) from
  // throwing here, which the E17 1C.1 admission fingerprint relies on; for valid UTF-8 the bytes
  // equal the default strict dump(), so every --dump output is unchanged.
  if (spec.secondary.has_value()) {
    const cryo::SecondaryLoopSpec& sec = *spec.secondary;
    const auto reparse = [](const nlohmann::ordered_json& o) {
      return nlohmann::json::parse(
          o.dump(-1, ' ', false, nlohmann::ordered_json::error_handler_t::replace));
    };
    nlohmann::json secJson;
    if (sec.fluid.has_value()) {
      secJson["fluid"] = reparse(cryo::coolantFluidSpecToOjson(*sec.fluid));
    }
    if (sec.lines.has_value()) {
      secJson["lines"] = reparse(cryo::secondaryLinesSpecToOjson(*sec.lines));
    }
    if (sec.pump.has_value()) {
      secJson["pump"] = reparse(cryo::pumpSpecToOjson(*sec.pump));
    }
    secJson["sink"] = reparse(cryo::sinkSpecToOjson(sec.sink));
    json["secondary"] = std::move(secJson);
  }
  json["e0Reference"] =
      spec.e0Reference == cryo::E0Reference::Mean ? "mean" : "inlet";
  nlohmann::json branches = nlohmann::json::array();
  for (const cryo::PlateLoopBranchSpec& branch : spec.branches) {
    nlohmann::json stations = nlohmann::json::array();
    for (const cryo::PlateLoopStationSpec& station : branch.stations) {
      stations.push_back(
          {{"id", station.id}, {"input", canonicalPlateInputJson(station.input, meshes)}});
    }
    branches.push_back({{"id", branch.id}, {"stations", std::move(stations)}});
  }
  json["branches"] = std::move(branches);
  return json;
}

nlohmann::json canonicalPlateLoopResultJson(const cryo::PlateLoopResult& result) {
  nlohmann::json json;
  json["ok"] = result.ok;
  json["error"] =
      result.error.has_value() ? nlohmann::json(*result.error) : nlohmann::json(nullptr);
  json["cancelled"] = result.cancelled;
  // D-E13-16: the engine version is stamped HERE and nowhere else, so a future ledger move of
  // the lane is visible in every dump.
  json["engineVersion"] = result.engineVersion;
  json["plateSolves"] = result.plateSolves;
  json["splitIterations"] = result.splitIterations;
  json["splitConverged"] = result.splitConverged;
  json["ledinegg"] = result.ledinegg;
  json["ratio"] = result.ratio;
  json["spread"] = result.spread;
  json["dPCommon"] = result.dPCommon;
  json["totalDuty"] = result.totalDuty;
  json["mixedExit"] = coolantStateJson(result.mixedExit);
  json["warnings"] = result.warnings;
  nlohmann::json branches = nlohmann::json::array();
  for (const cryo::PlateLoopBranchResult& branch : result.branches) {
    nlohmann::json stations = nlohmann::json::array();
    for (const cryo::PlateLoopStationResult& station : branch.stations) {
      stations.push_back({{"id", station.id},
                          {"inlet", coolantStateJson(station.inlet)},
                          {"outlet", coolantStateJson(station.outlet)},
                          {"Tref", station.Tref},
                          {"powerRequested", station.powerRequested},
                          {"duty", station.duty},
                          {"dP", station.dP},
                          {"plate", canonicalPlateResultJson(station.plate)}});
    }
    branches.push_back({{"id", branch.id},
                        {"mdot", branch.mdot},
                        {"dP", branch.dP},
                        {"duty", branch.duty},
                        {"stations", std::move(stations)}});
  }
  json["branches"] = std::move(branches);
  // E15/M1 (D-E15-13): the secondary result block, present-IFF the engine produced it. The
  // supply / return / chillerOut states use the same carrier as the station states.
  if (result.secondary.has_value()) {
    const cryo::SecondaryLoopResult& s = *result.secondary;
    const auto pair = [](const cryo::SecondaryLinePair& p) {
      return nlohmann::json{{"supply", p.supply}, {"return", p.ret}};
    };
    nlohmann::json sec;
    sec["supply"] = coolantStateJson(s.supply);
    sec["return"] = coolantStateJson(s.ret);
    sec["chillerOut"] = coolantStateJson(s.chillerOut);
    sec["mdot"] = s.mdot;
    sec["sinkDuty"] = s.sinkDuty;
    sec["lineDrops"] = pair(s.lineDrops);
    sec["lineHeatGain"] = pair(s.lineHeatGain);
    sec["lineMeanTemperature"] = pair(s.lineMeanTemperature);
    sec["reynolds"] = pair(s.reynolds);
    sec["laminar"] = nlohmann::json{{"supply", s.laminar.supply}, {"return", s.laminar.ret}};
    sec["pumpDischargeP"] = s.pumpDischargeP;
    sec["pumpDP"] = s.pumpDP;
    sec["pumpHydraulicW"] = s.pumpHydraulicW;
    sec["pumpShaftW"] = s.pumpShaftW;
    sec["inventory"] = nlohmann::json{{"lineVolume", s.inventory.lineVolume},
                                      {"plateVolume", s.inventory.plateVolume},
                                      {"totalMass", s.inventory.totalMass}};
    if (s.freezeT.has_value()) sec["freezeT"] = *s.freezeT;
    if (s.freezeMarginK.has_value()) sec["freezeMarginK"] = *s.freezeMarginK;
    sec["closureIterations"] = s.closureIterations;
    sec["closureConverged"] = s.closureConverged;
    sec["tableHash"] = s.tableHash;
    // E15/M2: the evaporatorUA sink's numbers, present IFF the engine set them (the setpoint
    // block keeps its M1 keys).
    if (s.sinkCapacityRate.has_value()) sec["sinkCapacityRate"] = *s.sinkCapacityRate;
    if (s.sinkEffectiveness.has_value()) sec["sinkEffectiveness"] = *s.sinkEffectiveness;
    if (s.closureResidualK.has_value()) sec["closureResidualK"] = *s.closureResidualK;
    // E15/M3: the fromCycle sink's cycle readout, present IFF the engine set it.
    if (s.cycle.has_value()) {
      sec["cycle"] = nlohmann::json{{"Te", s.cycle->Te},       {"Qevap", s.cycle->Qevap},
                                    {"Qcond", s.cycle->Qcond}, {"Wcomp", s.cycle->Wcomp},
                                    {"COP", s.cycle->COP},     {"massFlow", s.cycle->massFlow},
                                    {"cycleSolves", s.cycle->cycleSolves}};
    }
    // E15/M4: pump heat (IFF heatToFluid) and the curve pump's operating point (IFF curve).
    if (s.pumpOutlet.has_value()) sec["pumpOutlet"] = coolantStateJson(*s.pumpOutlet);
    if (s.pumpHeatW.has_value()) sec["pumpHeatW"] = *s.pumpHeatW;
    if (s.pumpCurveDP.has_value()) sec["pumpCurveDP"] = *s.pumpCurveDP;
    if (s.pumpCurveResidual.has_value()) sec["pumpCurveResidual"] = *s.pumpCurveResidual;
    if (s.pumpCurveIterations.has_value()) sec["pumpCurveIterations"] = *s.pumpCurveIterations;
    json["secondary"] = std::move(sec);
  }
  return json;
}

}  // namespace cryostudio
