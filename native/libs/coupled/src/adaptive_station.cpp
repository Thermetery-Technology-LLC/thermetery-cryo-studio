#include "cryo/coupled/adaptive_station.hpp"

#include "cryo/plate/adaptive_channels.hpp"
#include "cryo/plate/adaptive_rebind.hpp"
#include "cryo/plate/simulate.hpp"

#include <memory>
#include <new>
#include <optional>
#include <stdexcept>
#include <utility>

namespace cryo::coupled {
namespace {
PlateSimResult refusal(const char* code,const char* error) {
  PlateSimResult r;r.error=error;r.warnings.push_back({code,WarningSeverity::Critical,error});return r;
}
struct Entry {
  std::string stationId;
  PlateSimInput authored;
  std::optional<plate::AdaptivePlatePreparation> prepared;
};
struct Cache {
  std::vector<Entry> entries;
  conduction::ConductionBackend* backend{nullptr};
  PlateLoopCancelFn cancelled;
  std::shared_ptr<AdaptiveStationCacheStats> stats;
  PlateSimResult evaluate(const PlateSimInput& input,const PlateLoopTables& tables) {
    if(cancelled && cancelled())return refusal("E16_CANCELLED","Fixed-mesh adaptive station evaluation cancelled.");
    if(!input.discretization || input.discretization->mode!=DiscretizationMode::Adaptive)
      return plate::simulatePlate(input,tables.sat,backend,{},tables.liquid);
    if(validateDiscretization(*input.discretization))return refusal("E16_DISCRETIZATION_INVALID","Invalid fixed-mesh station discretization.");
    if(input.wettedMode==WettedMode::FloodedPool || input.wettedMode==WettedMode::Bath || input.flooded || input.bath || input.solveFor)
      return refusal("E16_ADAPTIVE_UNAVAILABLE","Plate-loop stations do not support pool, bath or solve-for closures; the fixed-mesh evaluator cannot substitute a scalar Robin solve.");
    if(stats)++stats->evaluations;
    for(auto& entry:entries) {
      if(!plate::canRebindAdaptivePlate(entry.authored,input))continue;
      if(!entry.prepared) {
        entry.prepared=plate::prepareAdaptivePlate(entry.authored,*entry.authored.discretization->adaptive,cancelled);
        if(entry.prepared->ok())entry.prepared->diffusion.execution=backend?backend->adaptiveExecution():nullptr;
        if(stats){++stats->preparations;if(entry.prepared->diffusion.mesh)stats->meshes.emplace_back(entry.stationId,entry.prepared->diffusion.mesh->fingerprint);}
      }
      if(!entry.prepared->ok())return entry.prepared->refusal.value_or(refusal("E16_PREPARATION_INVALID","Fixed-mesh station preparation failed."));
      auto rebound=plate::rebindAdaptivePlate(*entry.prepared,input);
      if(!rebound.ok())return rebound.refusal.value_or(refusal("E16_ASSIGNMENT_INVALID","Station physical model cannot be rebound on this mesh."));
      PlateSimResult result;
      if(input.channels)result=plate::solveAdaptiveChannels(rebound,tables.sat,tables.liquid,{},cancelled);
      else result=plate::publishAdaptivePlate(rebound,conduction::adaptive::solveDiffusion(rebound.diffusion,cancelled));
      if(result.adaptive) {
        auto field=std::make_shared<AdaptivePlateField>(*result.adaptive);field->resolution=AdaptiveResolutionState::NotChecked;field->levels.clear();
        result.adaptive=std::move(field);
      }
      return result;
    }
    return refusal("E16_ASSIGNMENT_INVALID","No authored station matches this physical model; an active loop cannot replace its mesh or bindings.");
  }
};
}

PlateLoopStationEvaluator makeFixedMeshPlateStationEvaluator(const PlateLoopSpec& spec,
    conduction::ConductionBackend* backend,const PlateLoopCancelFn& cancelled,
    std::shared_ptr<AdaptiveStationCacheStats> stats) {
  try {
    auto state=std::make_shared<Cache>();state->backend=backend;state->cancelled=cancelled;state->stats=std::move(stats);
    for(const auto& branch:spec.branches)for(const auto& station:branch.stations)
      if(station.input.discretization && station.input.discretization->mode==DiscretizationMode::Adaptive) {
        Entry entry;entry.stationId=station.id;entry.authored=station.input;
        if(entry.authored.channels) {
          auto& channels=*entry.authored.channels;channels.refrigerant=spec.inlet.fluid;
          if(spec.inlet.phase==LoopPhase::TwoPhase){channels.phase.reset();channels.inletTemperature.reset();}
          else {channels.phase=ChannelPhase::SinglePhase;channels.inletTemperature=spec.inlet.temperature;}
        }
        state->entries.push_back(std::move(entry));
      }
    return [state](const PlateSimInput& input,const PlateLoopTables& tables) {
      try{return state->evaluate(input,tables);}
      catch(const std::bad_alloc&){return refusal("E16_RESOURCE_LIMIT","Fixed-mesh station allocation failed.");}
      catch(const std::length_error&){return refusal("E16_RESOURCE_LIMIT","Fixed-mesh station allocation limit exceeded.");}
    };
  } catch(const std::bad_alloc&){return [](const PlateSimInput&,const PlateLoopTables&){return refusal("E16_RESOURCE_LIMIT","Fixed-mesh station snapshot allocation failed.");};}
  catch(const std::length_error&){return [](const PlateSimInput&,const PlateLoopTables&){return refusal("E16_RESOURCE_LIMIT","Fixed-mesh station snapshot limit exceeded.");};}
}
} // namespace cryo::coupled
