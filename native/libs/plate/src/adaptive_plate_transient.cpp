#include "cryo/plate/adaptive_plate_transient.hpp"
#include "transient_profile_schedule.hpp"
#include "transient_frames.hpp"
#include <algorithm>
#include <bit>
#include <iomanip>
#include <sstream>
#include <cmath>
#include <limits>
#include <new>
#include <stdexcept>

namespace cryo::plate {
namespace ca=conduction::adaptive;
namespace {
PlateSimResult refusal(const char* code,const std::string& message) {
  PlateSimResult r;r.ok=false;r.error=message;r.Tmax=std::numeric_limits<double>::quiet_NaN();
  r.warnings.push_back({code,WarningSeverity::Critical,message});return r;
}
const char* failureCode(ca::DiffusionStatus status) {
  if(status==ca::DiffusionStatus::Cancelled)return "E16_CANCELLED";
  if(status==ca::DiffusionStatus::BudgetExceeded || status==ca::DiffusionStatus::AllocationFailed)return "E16_RESOURCE_LIMIT";
  if(status==ca::DiffusionStatus::Invalid)return "E16_PREPARATION_INVALID";
  return "E16_SOLVE_FAILED";
}
const char* failureCode(ca::DiffusionTransientStatus status) {
  if(status==ca::DiffusionTransientStatus::Cancelled)return "E16_CANCELLED";
  if(status==ca::DiffusionTransientStatus::BudgetExceeded || status==ca::DiffusionTransientStatus::AllocationFailed)return "E16_RESOURCE_LIMIT";
  if(status==ca::DiffusionTransientStatus::Invalid)return "E16_PREPARATION_INVALID";
  return "E16_SOLVE_FAILED";
}
TransientResult refused(PlateSimResult plate) {
  TransientResult r;r.error=plate.error;r.warnings=plate.warnings;r.lastStep=std::move(plate);return r;
}
std::vector<double> powersAt(const TransientInput& input,double time) {
  const auto binding=transient_detail::resolveProfileBindings(input);
  std::vector<double> powers(input.plate.load.sources.size());
  for(size_t i=0;i<powers.size();++i) powers[i]=binding.bySource[i]?
      evalProfileLeft(*binding.bySource[i],time):input.plate.load.sources[i].power;
  return powers;
}
std::vector<ca::DiffusionBoundary> boundaryAt(const AdaptivePlatePreparation& prep,
                                            const std::vector<double>& powers) {
  auto boundary=prep.diffusion.boundary;
  for(auto& b:boundary)if(b.kind==ca::DiffusionBoundaryKind::Neumann)b.power=0;
  for(size_t i=0;i<powers.size();++i) {
    double area=0;for(const auto& patch:prep.sourcePatchAreas[i])area+=patch.second;
    if(!(area>0))continue;
    for(const auto& [face,overlap]:prep.sourcePatchAreas[i]) {
      boundary[face].kind=ca::DiffusionBoundaryKind::Neumann;
      boundary[face].power+=powers[i]*(overlap/area);
    }
  }
  return boundary;
}
void setPublicationPower(AdaptivePlatePreparation& prep,const std::vector<double>& powers) {
  prep.appliedPower=0;
  for(size_t i=0;i<powers.size();++i) {
    prep.input.load.sources[i].power=powers[i];
    if(!prep.sourcePatchAreas[i].empty())prep.appliedPower+=powers[i];
  }
}
PlateSimResult publish(AdaptivePlatePreparation& prep,const ca::DiffusionResult& field,
                       const std::vector<double>& powers,const AdaptivePoolState* pool=nullptr) {
  setPublicationPower(prep,powers);
  // Publication/fingerprints must describe this completed step's actual Neumann
  // data, not the seed powers. Frozen Robin coefficients remain untouched.
  prep.diffusion.boundary=boundaryAt(prep,powers);
  auto result=pool?publishAdaptivePool(prep,field,*pool):publishAdaptivePlate(prep,field);
  std::erase_if(result.warnings,[](const SimWarning& w){return w.code=="ENERGY_IMBALANCE";});
  return result;
}
double junction(const AdaptivePlatePreparation& prep,const ca::DiffusionResult& field,size_t source) {
  double peak=-std::numeric_limits<double>::infinity(),assignedArea=0;
  for(const auto& [face,area]:prep.sourcePatchAreas[source])if(area>0){peak=std::max(peak,field.traceA[face]);assignedArea+=area;}
  if(!std::isfinite(peak))return std::numeric_limits<double>::quiet_NaN();
  const auto& rect=prep.input.load.sources[source];
  if(rect.contactResistance && rect.w>0 && rect.d>0)
    peak+=rect.power/assignedArea* *rect.contactResistance*1e-6;
  return peak;
}
std::string runFingerprint(const AdaptivePlateTransientRun& run,const AdaptivePlateField& seed) {
  uint64_t hash=1469598103934665603ULL;
  const auto word=[&](uint64_t value){for(int b=0;b<8;++b){hash^=(value>>(8*b))&255;hash*=1099511628211ULL;}};
  const auto number=[&](double value){word(std::bit_cast<uint64_t>(value==0?0.0:value));};
  const auto text=[&](const std::string& value){word(value.size());for(unsigned char c:value){hash^=c;hash*=1099511628211ULL;}};
  text(seed.physicalFingerprint);text(E16_TRANSIENT_ENGINE_VERSION);
  // Execution is runtime-only. Preserve the existing CPU-absence hash exactly,
  // while distinguishing GPU opt-in (including an honestly recorded fallback).
  if(run.preparation.diffusion.execution) {
    text("adaptive-execution-v1");text(seed.executionBackend);
    text(seed.executionDevice.value_or(""));text(seed.executionFallbackReason.value_or(""));
  }
  for(double time:run.schedule.timeS)number(time);
  for(const auto& profile:run.input.profiles) {
    text(profile.label);word(profile.profile.breakpoints.size());
    for(const auto& point:profile.profile.breakpoints){number(point.tS);number(point.powerW);}
  }
  const auto& limits=run.preparation.diffusion.limits;
  word(limits.maxDofs);word(limits.maxNonzeros);word(limits.maxIterations);
  number(limits.relativeTolerance);number(limits.absoluteTolerance);
  number(run.spec.junctionLimitK.value_or(0));
  word(static_cast<uint64_t>(run.spec.frames.budgetBytes.value_or(kTransientDefaultFrameBudgetBytes)));
  word(static_cast<uint64_t>(run.spec.frames.keyframeStride.value_or(0)));word(run.spec.frames.keepPeak?1:0);
  std::ostringstream output;output<<"adaptive-transient-v1-"<<std::hex<<std::setw(16)<<std::setfill('0')<<hash;
  return output.str();
}
PlateSimResult stampFrame(PlateSimResult result,const std::string& run,int64_t step,double time) {
  if(result.adaptive) {
    auto field=std::make_shared<AdaptivePlateField>(*result.adaptive);
    field->transientFrame=AdaptiveTransientFrameIdentity{run,step,time};result.adaptive=std::move(field);
  }
  return result;
}
TransientResult run(const TransientInput& input,const TransientSpec& spec,const TransientStepCallback& callback,
                    const std::function<bool()>& cancelled,const std::optional<SatTable>& table,TransientResult& result,
                    conduction::ConductionBackend* backend) {
  if(!input.plate.discretization || validateDiscretization(*input.plate.discretization) ||
      input.plate.discretization->mode!=DiscretizationMode::Adaptive || !input.plate.discretization->adaptive)
    return refused(refusal("E16_DISCRETIZATION_INVALID","Adaptive transient requires a valid explicit policy."));
  if(input.plate.channels || !input.plate.sourceBodies.empty() || input.plate.ihsBlock ||
      spec.pool.posture!=PoolPosture::Frozen || spec.gamma.enabled ||
      std::any_of(input.plate.load.sources.begin(),input.plate.load.sources.end(),[](const auto& s){return s.tec.has_value();}))
    return refused(refusal("TRANSIENT_UNSUPPORTED_MODE",
        "Adaptive transient currently supports fixed-mesh uniform-h or frozen pool/bath solids without channels, source bodies, IHS, TEC or pool dynamics."));
  const auto schedule=buildTransientSchedule(input,spec);
  if(!schedule.ok) {
    auto r=refusal("TRANSIENT_BAD_SPEC",schedule.error);r.warnings=schedule.warnings;return refused(std::move(r));
  }
  auto context=std::make_shared<AdaptivePlateTransientRun>();
  context->input=input;context->spec=spec;context->schedule=schedule;
  PlateSimInput seedInput=input.plate;
  const auto seedPower=powersAt(input,0);
  for(size_t i=0;i<seedPower.size();++i)seedInput.load.sources[i].power=seedPower[i];
  seedInput.solveFor.reset();
  context->preparation=prepareAdaptivePlate(seedInput,*seedInput.discretization->adaptive,cancelled);
  auto& prep=context->preparation;
  if(cancelled && cancelled()) {TransientResult stopped;stopped.ok=true;stopped.cancelled=true;return stopped;}
  if(!prep.ok())return refused(prep.refusal.value_or(refusal("TRANSIENT_STEP_FAILED","Adaptive preparation failed.")));
  prep.diffusion.execution=backend?backend->adaptiveExecution():nullptr;
  const size_t nc=prep.diffusion.mesh->cells.size();
  if(prep.cellCapacity.size()!=nc)
    return refused(refusal("TRANSIENT_MATERIAL_INCAPABLE","Adaptive transient requires actual positive material capacity in every cell."));
  const int64_t product=spec.maxStepCellProduct.value_or(kTransientDefaultMaxStepCellProduct);
  if(nc>static_cast<uint64_t>(product)/static_cast<uint64_t>(schedule.totalSteps))
    return refused(refusal("TRANSIENT_STEP_LIMIT","Adaptive transient step/cell product exceeds its deterministic budget."));
  const int64_t bytes=spec.frames.budgetBytes.value_or(kTransientDefaultFrameBudgetBytes);
  if(bytes<=0 || nc>static_cast<uint64_t>(bytes)/sizeof(double)/3)
    return refused(refusal("TRANSIENT_STEP_LIMIT","Adaptive transient frame budget must hold seed, final and one retained peak frame."));
  // Bound the owned schedule before allocating it; frame and program payload share the budget.
  size_t remaining=static_cast<size_t>(bytes),scheduleBytes=0;
  const auto consume=[&](size_t count,size_t width) {
    if(count>remaining/width)return false;
    const size_t used=count*width;remaining-=used;scheduleBytes+=used;return true;
  };
  const size_t steps=static_cast<size_t>(schedule.totalSteps);
  bool scheduleFits=consume(steps,sizeof(ca::DiffusionTimeStep));
  for(const auto& footprint:prep.sourcePatchAreas)if(!footprint.empty())
    scheduleFits=scheduleFits && consume(1,sizeof(ca::DiffusionNeumannProgram)) &&
        consume(footprint.size(),sizeof(std::pair<size_t,double>)) && consume(steps,sizeof(double));
  if(!scheduleFits || nc>remaining/sizeof(double)/3)
    return refused(refusal("TRANSIENT_STEP_LIMIT","Adaptive transient schedule, programs and retained frames exceed the storage budget."));
  const size_t maxFrames=remaining/sizeof(double)/nc;
  std::optional<ca::DiffusionResult> poolSeed;
  std::vector<SimWarning> poolWarnings;
  if(input.plate.wettedMode==WettedMode::FloodedPool || input.plate.wettedMode==WettedMode::Bath) {
    auto pool=solveAdaptivePool(std::move(prep),table,cancelled);
    if(!pool.ok) {
      if(cancelled && cancelled()){TransientResult stopped;stopped.ok=true;stopped.cancelled=true;return stopped;}
      auto failed=refusal("TRANSIENT_STEP_FAILED",pool.error);failed.warnings=pool.warnings;return refused(std::move(failed));
    }
    prep=std::move(pool.preparation);context->pool=std::move(pool.state);
    poolSeed=std::move(pool.solution);poolWarnings=std::move(pool.warnings);
  }
  ca::DiffusionTransientInput march;
  march.base=prep.diffusion;march.cellCapacity=prep.cellCapacity;
  march.maxSteps=static_cast<size_t>(spec.step.maxSteps.value_or(kTransientDefaultMaxSteps));
  march.maxStoredTemperatures=(maxFrames-1)*nc; // reserve one distinct peak frame
  march.maxScheduleBytes=scheduleBytes;
  march.keyframeEvery=static_cast<size_t>(std::max<int64_t>(1,spec.frames.keyframeStride.value_or(1)));
  while(1+steps/march.keyframeEvery+(steps%march.keyframeEvery?1:0)>maxFrames-1)
    march.keyframeEvery=std::max(march.keyframeEvery+1,march.keyframeEvery*2);
  std::vector<size_t> sourceIndices;
  for(size_t i=0;i<prep.sourcePatchAreas.size();++i) {
    const auto& footprint=prep.sourcePatchAreas[i];if(footprint.empty())continue;
    double area=0;for(const auto& patch:footprint)area+=patch.second;
    ca::DiffusionNeumannProgram program;
    for(const auto& [face,overlap]:footprint)program.weights.emplace_back(face,overlap/area);
    program.powers.reserve(steps);march.neumannPrograms.push_back(std::move(program));sourceIndices.push_back(i);
  }
  march.steps.reserve(steps);double previousTime=0;
  for(double time:schedule.timeS) {
    march.steps.push_back({time-previousTime,{},{}});previousTime=time;
    const auto powers=powersAt(input,time);
    for(size_t i=0;i<sourceIndices.size();++i)march.neumannPrograms[i].powers.push_back(powers[sourceIndices[i]]);
  }
  const auto seed=poolSeed?std::move(*poolSeed):ca::solveDiffusion(prep.diffusion,cancelled);
  if(!seed.ok()) {
    if(seed.status==ca::DiffusionStatus::Cancelled) {TransientResult stopped;stopped.ok=true;stopped.cancelled=true;return stopped;}
    return refused(refusal(failureCode(seed.status),seed.message));
  }
  march.initialCellTemperature=seed.cellTemperature;
  result.adaptiveRun=context;
  result.peakTjK=std::numeric_limits<double>::quiet_NaN();result.warnings=schedule.warnings;
  result.warnings.insert(result.warnings.end(),poolWarnings.begin(),poolWarnings.end());
  if(input.plate.solveFor)result.warnings.push_back({"TRANSIENT_SOLVEFOR_IGNORED",WarningSeverity::Info,
      "Adaptive transient is a forward march; the authored solve-for designation is ignored."});
  if(context->pool && context->pool->qCHF>0)result.warnings.push_back({"TRANSIENT_CHF_APPROX",WarningSeverity::Info,
      "Adaptive transient CHF ratios use the frozen seed pool closure, not a re-equilibrated boiling law."});
  result.warnings.push_back({"TRANSIENT_CP_CONSTANT",WarningSeverity::Info,
      "Adaptive transient uses constant authored material density and heat capacity on one fixed mesh."});
  std::vector<size_t> labeled;
  for(size_t i=0;i<input.plate.load.sources.size();++i)if(input.plate.load.sources[i].label) {
    labeled.push_back(i);result.TjBySource.push_back({*input.plate.load.sources[i].label,{}});
  }
  const size_t rows=steps+1;
  result.timeS.reserve(rows);result.TmaxK.reserve(rows);result.TbaseAvgK.reserve(rows);
  result.residual.reserve(rows);result.chfRatio.reserve(rows);result.energyLedger.reserve(rows);
  for(auto& source:result.TjBySource)source.TjK.reserve(rows);
  std::vector<double> peaks;peaks.reserve(rows);
  std::optional<ca::DiffusionTimeKeyframe> peakFrame;
  std::optional<PlateSimResult> publicationFailure;
  const auto row=[&](size_t index,const ca::DiffusionResult& field,const ca::DiffusionTimeLedger* energy) {
    const double time=index?schedule.timeS[index-1]:0;
    auto plate=publish(prep,field,powersAt(input,time),context->pool?&*context->pool:nullptr);
    if(!plate.ok){publicationFailure=std::move(plate);return false;}
    if(context->runFingerprint.empty() && plate.adaptive)
      context->runFingerprint=runFingerprint(*context,*plate.adaptive);
    plate=stampFrame(std::move(plate),context->runFingerprint,static_cast<int64_t>(index),time);
    double peak=std::numeric_limits<double>::quiet_NaN();
    for(size_t i=0;i<prep.input.load.sources.size();++i) {
      const double value=junction(prep,field,i);
      if(std::isfinite(value) && (!std::isfinite(peak) || value>peak))peak=value;
    }
    const bool newPeak=std::isfinite(peak) && (!std::isfinite(result.peakTjK) || peak>result.peakTjK);
    // Allocate a peak snapshot before publishing any scalar row.
    std::optional<ca::DiffusionTimeKeyframe> candidatePeak;
    if(newPeak && spec.frames.keepPeak)candidatePeak=ca::DiffusionTimeKeyframe{index,field.cellTemperature};
    for(size_t j=0;j<labeled.size();++j)result.TjBySource[j].TjK.push_back(junction(prep,field,labeled[j]));
    if(newPeak) {
      result.peakTjK=peak;result.peakTjStepIndex=static_cast<int64_t>(index);
      if(candidatePeak)peakFrame=std::move(candidatePeak);
    }
    double outward=0;
    for(size_t f=0;f<prep.diffusion.mesh->faces.size();++f)
      if(prep.diffusion.mesh->faces[f].b<0 && prep.diffusion.boundary[f].kind!=ca::DiffusionBoundaryKind::Neumann)
        outward+=field.fluxA[f];
    TransientLedgerStep ledger;
    ledger.qInW=prep.appliedPower;ledger.qOutW=energy?outward:0;ledger.dStoredJ=energy?energy->storedEnergy:0;
    if(energy) {
      const double dt=march.steps[index-1].dt;
      const double defect=ledger.qInW*dt-ledger.qOutW*dt-ledger.dStoredJ;
      ledger.relError=std::abs(defect)/std::max({std::abs(ledger.qInW*dt),std::abs(ledger.qOutW*dt),std::abs(ledger.dStoredJ),1e-9});
    }
    result.timeS.push_back(time);result.TmaxK.push_back(plate.Tmax);result.TbaseAvgK.push_back(plate.TbaseAvg);
    result.residual.push_back(field.residual);
    double chf=std::numeric_limits<double>::quiet_NaN();
    if(context->pool && context->pool->qCHF>0) {
      chf=0;
      for(size_t f=0;f<context->pool->wetFraction.size();++f)if(context->pool->wetFraction[f]>0)
        chf=std::max(chf,context->pool->liquidH[f]*(field.traceA[f]-context->pool->TfluidRef)/context->pool->qCHF);
    }
    result.chfRatio.push_back(chf);
    result.energyLedger.push_back(ledger);peaks.push_back(peak);result.lastStep=std::move(plate);
    TransientStepScalars scalars{result.TmaxK.back(),result.TbaseAvgK.back(),peak,field.residual,
                               prep.appliedPower,chf};
    return index==0 || !callback || callback(static_cast<int64_t>(index),schedule.totalSteps,time,scalars);
  };
  if(!row(0,seed,nullptr))return refused(std::move(*publicationFailure));
  context->march=ca::runDiffusionTransient(march,cancelled,{},
      [&](size_t index,size_t,const ca::DiffusionResult& field,const ca::DiffusionTimeLedger& ledger) {
        return row(index,field,&ledger);
      });
  if(peakFrame && std::none_of(context->march.keyframes.begin(),context->march.keyframes.end(),
      [&](const auto& frame){return frame.completedSteps==peakFrame->completedSteps;})) {
    context->march.keyframes.push_back(std::move(*peakFrame));
    std::sort(context->march.keyframes.begin(),context->march.keyframes.end(),[](const auto& a,const auto& b){return a.completedSteps<b.completedSteps;});
  }
  result.cancelled=!publicationFailure && context->march.status==ca::DiffusionTransientStatus::Cancelled;
  result.ok=!publicationFailure && (context->march.ok() || result.cancelled);
  if(publicationFailure) {
    result.error=publicationFailure->error;
    result.warnings.insert(result.warnings.end(),publicationFailure->warnings.begin(),publicationFailure->warnings.end());
  } else if(!result.ok) {result.error=context->march.message;result.warnings.push_back({failureCode(context->march.status),WarningSeverity::Critical,context->march.message});}
  if(spec.junctionLimitK) {
    result.timeToLimitS=transient_detail::firstCrossing(result.timeS,peaks,*spec.junctionLimitK);
    result.timeAboveLimitS=transient_detail::timeAbove(result.timeS,peaks,*spec.junctionLimitK);
  }
  result.timeToCHFS=transient_detail::firstCrossing(result.timeS,result.chfRatio,1);
  for(const auto& warning:result.warnings)result.lastStep.warnings.push_back(warning);
  result.warnings=result.lastStep.warnings;
  result.provenance=result.lastStep.provenance.value_or(ResultProvenance{});
  result.provenance->backend=Backend::Native;result.provenance->precisionF64=true;
  result.provenance->deterministicByte=true;result.provenance->engineVersion=E16_TRANSIENT_ENGINE_VERSION;
  result.adaptiveRun=std::move(context);
  return result;
}
} // namespace
TransientResult runAdaptivePlateTransient(const TransientInput& input,const TransientSpec& spec,
    const TransientStepCallback& callback,const std::function<bool()>& cancelled,const std::optional<SatTable>& table,
    conduction::ConductionBackend* backend) {
  TransientResult result;
  try{return run(input,spec,callback,cancelled,table,result,backend);}
  catch(const std::bad_alloc&){result.ok=false;result.error="Adaptive transient allocation failed.";result.warnings.push_back({"E16_RESOURCE_LIMIT",WarningSeverity::Critical,*result.error});return result;}
  catch(const std::length_error&){result.ok=false;result.error="Adaptive transient resource limit exceeded.";result.warnings.push_back({"E16_RESOURCE_LIMIT",WarningSeverity::Critical,*result.error});return result;}
}
static PlateSimResult replayAdaptivePlateTransientImpl(const TransientResult& result,int64_t index,
    const std::function<bool()>& cancelled) {
  if(!result.adaptiveRun || index<0 || static_cast<size_t>(index)>=result.timeS.size())
    return refusal("TRANSIENT_STEP_FAILED","Adaptive replay requires a completed frame from this run.");
  const auto& run=*result.adaptiveRun;
  if(!run.preparation.ok() || run.input.plate.load.sources.size()!=run.preparation.sourcePatchAreas.size() ||
      (index>0 && static_cast<size_t>(index)>run.schedule.timeS.size()))
    return refusal("TRANSIENT_STEP_FAILED","Adaptive replay context is incomplete or mismatched.");
  auto prep=run.preparation;
  const double time=index?run.schedule.timeS[static_cast<size_t>(index)-1]:0;
  if(index==0) {
    auto seedInput=prep.diffusion;seedInput.boundary=boundaryAt(prep,powersAt(run.input,0));
    const auto seed=ca::solveDiffusion(seedInput,cancelled);
    if(!seed.ok())return refusal(failureCode(seed.status),seed.message);
    return stampFrame(publish(prep,seed,powersAt(run.input,0),run.pool?&*run.pool:nullptr),run.runFingerprint,0,0);
  }
  const auto replay=ca::replayDiffusionTransient(run.march,static_cast<size_t>(index),cancelled);
  if(replay.status!=ca::DiffusionTransientStatus::Complete || !replay.field)
    return refusal(failureCode(replay.status),replay.message.empty()?"Adaptive replay cancelled or incomplete.":replay.message);
  return stampFrame(publish(prep,*replay.field,powersAt(run.input,time),run.pool?&*run.pool:nullptr),
                    run.runFingerprint,index,time);
}
PlateSimResult replayAdaptivePlateTransient(const TransientResult& result,int64_t index,
    const std::function<bool()>& cancelled) {
  try{return replayAdaptivePlateTransientImpl(result,index,cancelled);}
  catch(const std::bad_alloc&){return refusal("E16_RESOURCE_LIMIT","Adaptive replay allocation failed; retained fields are unchanged.");}
  catch(const std::length_error&){return refusal("E16_RESOURCE_LIMIT","Adaptive replay resource limit exceeded; retained fields are unchanged.");}
}
} // namespace cryo::plate
