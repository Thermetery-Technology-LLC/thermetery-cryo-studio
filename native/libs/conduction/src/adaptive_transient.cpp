#include "cryo/adaptive_transient.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <new>
#include <stdexcept>
#include <utility>

namespace cryo::conduction::adaptive {
namespace {
bool finite(const std::vector<double>& values) {
  return std::all_of(values.begin(), values.end(), [](double value){ return std::isfinite(value); });
}
DiffusionTransientStatus failureStatus(DiffusionStatus status) {
  if (status == DiffusionStatus::Cancelled) return DiffusionTransientStatus::Cancelled;
  if (status == DiffusionStatus::BudgetExceeded) return DiffusionTransientStatus::BudgetExceeded;
  if (status == DiffusionStatus::AllocationFailed) return DiffusionTransientStatus::AllocationFailed;
  return DiffusionTransientStatus::Failed;
}
DiffusionInput stepInput(const DiffusionTransientInput& input, size_t index,
                         const std::vector<double>& previous) {
  DiffusionInput step = input.base;
  step.cellCapacity = input.cellCapacity;
  step.dt = input.steps[index].dt;
  step.previousCellTemperature = previous;
  if (input.steps[index].cellPower) step.cellPower = *input.steps[index].cellPower;
  if (input.steps[index].boundary) step.boundary = *input.steps[index].boundary;
  for(const auto& program:input.neumannPrograms)
    for(const auto& [face,weight]:program.weights) { (void)weight;step.boundary[face].power=0; }
  for(const auto& program:input.neumannPrograms)
    for(const auto& [face,weight]:program.weights) step.boundary[face].power+=program.powers[index]*weight;
  return step;
}
std::optional<std::string> validate(const DiffusionTransientInput& input) {
  if (!input.base.mesh || input.base.mesh->cells.empty()) return "A fixed nonempty mesh is required.";
  const size_t n = input.base.mesh->cells.size();
  if (input.base.cellCapacity || input.base.dt || input.base.previousCellTemperature)
    return "Transient orchestration owns the mass/time/history inputs.";
  if (input.cellCapacity.size() != n || !finite(input.cellCapacity) ||
      std::any_of(input.cellCapacity.begin(),input.cellCapacity.end(),[](double c){return c<=0;}))
    return "Every fixed-mesh cell requires a positive finite capacity in J/K.";
  if (input.initialCellTemperature && (input.initialCellTemperature->size()!=n || !finite(*input.initialCellTemperature)))
    return "Explicit initial temperatures must be finite and cell-sized.";
  if (!input.maxSteps || input.steps.empty() || !input.keyframeEvery)
    return "A nonempty time schedule and positive step/keyframe limits are required.";
  double time=0;
  for (const auto& step:input.steps) {
    const double next=time+step.dt;
    if (!std::isfinite(step.dt) || step.dt<=0 || !std::isfinite(next) || !(next>time))
      return "Time steps must be positive, finite and representable on the schedule.";
    if (step.cellPower && !step.cellPower->empty() &&
        (step.cellPower->size()!=n || !finite(*step.cellPower)))
      return "Step powers must be finite and cell-sized, or empty for zero power.";
    if (step.boundary && !step.boundary->empty() && step.boundary->size()!=input.base.mesh->faces.size())
      return "Step boundary replacement must be face-sized, or empty for insulation.";
    time=next;
  }
  for(const auto& program:input.neumannPrograms) {
    if(program.weights.empty() || program.powers.size()!=input.steps.size() || !finite(program.powers))
      return "Neumann programs require a nonempty footprint and one finite endpoint power per step.";
    double sum=0,correction=0;
    for(const auto& [face,weight]:program.weights) {
      if(face>=input.base.mesh->faces.size() || input.base.mesh->faces[face].b>=0 ||
          input.base.boundary.size()!=input.base.mesh->faces.size() ||
          input.base.boundary[face].kind!=DiffusionBoundaryKind::Neumann ||
          !std::isfinite(weight) || weight<0) return "Neumann program weights require exterior Neumann patches and finite nonnegative shares.";
      const double adjusted=weight-correction,next=sum+adjusted;correction=(next-sum)-adjusted;sum=next;
    }
    if(!std::isfinite(sum) || std::abs(sum-1)>1e-12) return "Neumann program weights must sum to one.";
    for(const auto& step:input.steps) if(step.boundary) return "Neumann programs cannot be combined with full boundary replacements.";
  }
  return std::nullopt;
}
bool scheduleFits(const DiffusionTransientInput& input) {
  size_t remaining=input.maxScheduleBytes;
  const auto consume=[&](size_t count,size_t width) {
    if(count>remaining/width)return false;
    remaining-=count*width;return true;
  };
  if(!consume(input.steps.size(),sizeof(DiffusionTimeStep)) ||
      !consume(input.neumannPrograms.size(),sizeof(DiffusionNeumannProgram)))return false;
  for(const auto& step:input.steps) {
    if(step.cellPower && !consume(step.cellPower->size(),sizeof(double)))return false;
    if(step.boundary && !consume(step.boundary->size(),sizeof(DiffusionBoundary)))return false;
  }
  for(const auto& program:input.neumannPrograms)
    if(!consume(program.weights.size(),sizeof(std::pair<size_t,double>)) ||
       !consume(program.powers.size(),sizeof(double)))return false;
  return true;
}
void saveKeyframe(DiffusionTransientResult& result, size_t step, const std::vector<double>& temperature) {
  if (!result.keyframes.empty() && result.keyframes.back().completedSteps==step) return;
  result.keyframes.push_back({step, temperature});
}
void run(const DiffusionTransientInput& input, DiffusionTransientResult& result,
         const std::function<bool()>& cancelled, const DiffusionTimeProgress& progress,
         const DiffusionTimeObserver& observer) {
  const auto stop=[&]{return cancelled && cancelled();};
  if (stop()) { result.status=DiffusionTransientStatus::Cancelled; return; }
  if (input.steps.size()>input.maxSteps) {result.status=DiffusionTransientStatus::BudgetExceeded;result.message="Time-step budget exceeded.";return;}
  if(!scheduleFits(input)) {result.status=DiffusionTransientStatus::BudgetExceeded;result.message="Transient schedule/program storage budget exceeded.";return;}
  if (const auto error=validate(input)) {result.message=*error;return;}
  const size_t n=input.base.mesh->cells.size(), count=input.steps.size();
  if (count>input.maxSteps) {result.status=DiffusionTransientStatus::BudgetExceeded;result.message="Time-step budget exceeded.";return;}
  const size_t regularFrames=count/input.keyframeEvery;
  const size_t extraFrames=count%input.keyframeEvery?2:1;
  const size_t maxFrames=input.maxStoredTemperatures/n;
  if (maxFrames<extraFrames || regularFrames>maxFrames-extraFrames) {
    result.status=DiffusionTransientStatus::BudgetExceeded;result.message="Keyframe temperature budget exceeded.";return;
  }
  const size_t frames=regularFrames+extraFrames;
  result.ledger.reserve(count);
  result.keyframes.reserve(frames);
  result.specification=std::make_shared<const DiffusionTransientInput>(input);
  const auto& spec=*result.specification;
  result.meshFingerprint=spec.base.mesh->fingerprint;
  std::vector<double> previous;
  if (spec.initialCellTemperature) previous=*spec.initialCellTemperature;
  else {
    auto seed=solveDiffusion(spec.base,cancelled);
    if (!seed.ok()) {result.status=failureStatus(seed.status);result.message=seed.message;return;}
    previous=seed.cellTemperature;result.lastStep=std::move(seed);
  }
  saveKeyframe(result,0,previous);
  if (progress) progress(0,count);
  for (size_t index=0;index<count;++index) {
    if (stop()) {result.status=DiffusionTransientStatus::Cancelled;break;}
    auto step=stepInput(spec,index,previous);
    auto solved=solveDiffusion(step,cancelled);
    if (!solved.ok()) {result.status=failureStatus(solved.status);result.message=solved.message;break;}
    DiffusionTimeLedger ledger;
    ledger.timeS=(result.ledger.empty()?0:result.ledger.back().timeS)+spec.steps[index].dt;
    double power=0, outward=0, stored=0;
    for (double value:step.cellPower) power+=value;
    for (size_t f=0;f<spec.base.mesh->faces.size();++f)
      if (spec.base.mesh->faces[f].b<0) outward+=solved.fluxA[f];
    for (size_t c=0;c<n;++c) stored+=spec.cellCapacity[c]*(solved.cellTemperature[c]-previous[c]);
    ledger.sourceEnergy=power*spec.steps[index].dt;
    ledger.boundaryEnergy=outward*spec.steps[index].dt;
    ledger.storedEnergy=stored;
    ledger.imbalance=ledger.sourceEnergy-ledger.boundaryEnergy-ledger.storedEnergy;
    if (!std::isfinite(ledger.imbalance) || !std::isfinite(result.sourceEnergy+ledger.sourceEnergy) ||
        !std::isfinite(result.boundaryEnergy+ledger.boundaryEnergy) || !std::isfinite(result.storedEnergy+stored) ||
        !std::isfinite((result.sourceEnergy+ledger.sourceEnergy)-(result.boundaryEnergy+ledger.boundaryEnergy)-
                      (result.storedEnergy+stored))) {
      result.status=DiffusionTransientStatus::Failed;result.message="Energy ledger is not representable.";break;
    }
    // Finish potentially allocating copies before changing completed-step publication.
    auto nextTemperature=solved.cellTemperature;
    std::optional<DiffusionTimeKeyframe> keyframe;
    if ((index+1)%spec.keyframeEvery==0) keyframe=DiffusionTimeKeyframe{index+1,nextTemperature};
    // Publish one atomic completed step only after independent flux/storage accounting.
    result.ledger.push_back(ledger);
    result.sourceEnergy+=ledger.sourceEnergy;result.boundaryEnergy+=ledger.boundaryEnergy;
    result.storedEnergy+=stored;result.imbalance=result.sourceEnergy-result.boundaryEnergy-result.storedEnergy;
    previous=std::move(nextTemperature);result.lastStep=std::move(solved);
    if (keyframe) result.keyframes.push_back(std::move(*keyframe));
    if (progress) progress(index+1,count);
    if (observer && !observer(index+1,count,*result.lastStep,ledger)) {
      result.status=DiffusionTransientStatus::Cancelled;break;
    }
    if (index+1==count) result.status=DiffusionTransientStatus::Complete;
  }
  saveKeyframe(result,result.ledger.size(),previous);
}
} // namespace

DiffusionTransientResult runDiffusionTransient(const DiffusionTransientInput& input,
    const std::function<bool()>& cancelled,const DiffusionTimeProgress& progress,
    const DiffusionTimeObserver& observer) {
  DiffusionTransientResult result;
  try {run(input,result,cancelled,progress,observer);}
  catch(const std::bad_alloc&) {result.status=DiffusionTransientStatus::AllocationFailed;result.message="Transient allocation failed.";}
  catch(const std::length_error&) {result.status=DiffusionTransientStatus::AllocationFailed;result.message="Transient container limit exceeded.";}
  return result;
}

DiffusionTransientReplay replayDiffusionTransient(const DiffusionTransientResult& result,size_t target,
    const std::function<bool()>& cancelled) {
  DiffusionTransientReplay replay;
  try {
    if (!result.specification || !result.specification->base.mesh || result.keyframes.empty() ||
        target>result.ledger.size() || target>result.specification->steps.size() ||
        result.meshFingerprint!=result.specification->base.mesh->fingerprint) {
      replay.message="Replay requires an original fixed-mesh run and a completed step.";return replay;
    }
    const auto& spec=*result.specification;
    const size_t n=spec.base.mesh->cells.size();
    size_t previousIndex=0;
    for (size_t i=0;i<result.keyframes.size();++i) {
      const auto& frame=result.keyframes[i];
      if ((i==0 && frame.completedSteps!=0) || (i>0 && frame.completedSteps<=previousIndex) ||
          frame.completedSteps>result.ledger.size() || frame.cellTemperature.size()!=n || !finite(frame.cellTemperature)) {
        replay.message="Malformed completed-keyframe sequence.";return replay;
      }
      previousIndex=frame.completedSteps;
    }
    const auto stop=[&]{return cancelled && cancelled();};
    if (stop()) {replay.status=DiffusionTransientStatus::Cancelled;return replay;}
    const DiffusionTimeKeyframe* seed=&result.keyframes.front();
    for (const auto& frame:result.keyframes) if (frame.completedSteps<target) seed=&frame;
    auto previous=seed->cellTemperature;
    if (target==0) {
      if (!spec.initialCellTemperature) {
        auto seedField=solveDiffusion(spec.base,cancelled);
        if (!seedField.ok()) {replay.status=failureStatus(seedField.status);replay.message=seedField.message;return replay;}
        replay.field=std::move(seedField);
      }
      replay.status=DiffusionTransientStatus::Complete;replay.cellTemperature=std::move(previous);return replay;
    }
    for (size_t index=seed->completedSteps;index<target;++index) {
      if (stop()) {replay.status=DiffusionTransientStatus::Cancelled;return replay;}
      auto field=solveDiffusion(stepInput(*result.specification,index,previous),cancelled);
      if (!field.ok()) {replay.status=failureStatus(field.status);replay.message=field.message;return replay;}
      previous=field.cellTemperature;
      if (index+1==target) replay.field=std::move(field);
    }
    replay.completedSteps=target;replay.cellTemperature=std::move(previous);
    replay.status=DiffusionTransientStatus::Complete;
  } catch(const std::bad_alloc&) {replay={};replay.status=DiffusionTransientStatus::AllocationFailed;}
    catch(const std::length_error&) {replay={};replay.status=DiffusionTransientStatus::AllocationFailed;}
  return replay;
}
} // namespace cryo::conduction::adaptive
