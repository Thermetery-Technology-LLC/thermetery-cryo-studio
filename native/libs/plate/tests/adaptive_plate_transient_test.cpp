#include "cryo/plate/adaptive_plate_transient.hpp"
#include "cryo/plate/sample.hpp"
#include <cmath>
#include <iostream>
using namespace cryo;
using namespace cryo::plate;
namespace {
int failures=0;
void check(bool ok,const char* message){if(!ok){++failures;std::cerr<<"FAIL: "<<message<<'\n';}}
struct ExecutionStats {size_t solves{0},requests{0},uniformSolves{0};};
class RecordingExecution final:public conduction::adaptive::DiffusionExecutionBackend {
 public:
  explicit RecordingExecution(std::shared_ptr<ExecutionStats> stats):stats_(std::move(stats)){}
  conduction::adaptive::DiffusionLinearResult solve(const conduction::adaptive::DiffusionCsr& csr,
      const conduction::adaptive::DiffusionLimits&,double target,const std::function<bool()>& cancel)override {
    ++stats_->solves;check(!csr.rhs.empty()&&target>0,"actual transient invokes executor with assembled free system and target");
    conduction::adaptive::DiffusionLinearResult result;
    result.status=cancel&&cancel()?conduction::adaptive::DiffusionStatus::Cancelled:conduction::adaptive::DiffusionStatus::NotConverged;
    result.message="Recording executor requests deterministic CPU fallback";return result;
  }
 private:std::shared_ptr<ExecutionStats> stats_;
};
class RecordingBackend final:public conduction::ConductionBackend {
 public:
  RecordingBackend(std::shared_ptr<ExecutionStats> stats,std::shared_ptr<RecordingExecution> execution)
      :stats_(std::move(stats)),execution_(std::move(execution)){}
  conduction::ConductionSolution solve(const conduction::ConductionProblem&,int)override {++stats_->uniformSolves;return {};}
  const char* kind()const override{return "gpu";}
  const std::string& fallbackReason()const override{return reason_;}
  std::shared_ptr<conduction::adaptive::DiffusionExecutionBackend> adaptiveExecution()override {++stats_->requests;return execution_;}
 private:std::shared_ptr<ExecutionStats> stats_;std::shared_ptr<RecordingExecution> execution_;std::string reason_;
};
TransientInput input() {
  TransientInput in;
  in.plate.mesh=makeBoxMesh({0,0,0},{.008,.008,.004});
  in.plate.voxelSize=.001;in.plate.material={"Copper",390,8960,385};
  in.plate.hCoolant=1000;in.plate.Tcoolant=280;in.plate.wettedMode=WettedMode::AllExceptBase;
  in.plate.load.sources.push_back(HeatSourceRect{.002,.002,.004,.004,1,"die"});
  DiscretizationSpec method;method.mode=DiscretizationMode::Adaptive;
  method.adaptive=AdaptiveDiscretizationPolicy{.001,.004,6000,2,.2};in.plate.discretization=method;
  in.profiles.push_back({"die",PowerProfile{{{0,1},{.1,1},{.1,4},{.3,4}}}});
  return in;
}
TransientSpec spec() {TransientSpec s;s.durationS=.3;s.step.dtMaxS=.05;s.frames.keyframeStride=2;return s;}
bool equal(const PlateSimResult& a,const PlateSimResult& b) {
  if(!a.adaptive || !b.adaptive || a.adaptive->meshFingerprint!=b.adaptive->meshFingerprint ||
      a.adaptive->cells.size()!=b.adaptive->cells.size() || a.adaptive->patches.size()!=b.adaptive->patches.size())return false;
  for(size_t c=0;c<a.adaptive->cells.size();++c)
    if(a.adaptive->cells[c].temperature!=b.adaptive->cells[c].temperature)return false;
  for(size_t f=0;f<a.adaptive->patches.size();++f)
    if(a.adaptive->patches[f].heatRateA!=b.adaptive->patches[f].heatRateA ||
       a.adaptive->patches[f].traceA!=b.adaptive->patches[f].traceA)return false;
  return a.Tmax==b.Tmax && a.TbaseAvg==b.TbaseAvg;
}
}
int main() {
  auto in=input();auto settings=spec();std::vector<int64_t> completed;
  const auto result=runTransient(in,settings,[&](int64_t index,int64_t total,double time,const TransientStepScalars& scalars){
    check(index<=total && time>0 && std::isfinite(scalars.TmaxK),"callback reports a real completed frame");
    completed.push_back(index);return true;
  });
  check(result.ok && !result.cancelled && result.adaptiveRun && result.lastStep.adaptive,
        "public transient dispatch returns an immutable physical adaptive run");
  if(!result.ok){std::cerr<<result.error.value_or("unknown")<<'\n';return 1;}
  {
    auto stats=std::make_shared<ExecutionStats>();TransientResult retained;
    std::weak_ptr<RecordingExecution> lifetime;
    {
      auto execution=std::make_shared<RecordingExecution>(stats);lifetime=execution;
      RecordingBackend backend(stats,execution);
      retained=runTransient(in,settings,{},std::nullopt,&backend);
      check(retained.ok&&retained.adaptiveRun&&stats->requests==1&&stats->uniformSolves==0,
            "legacy transient door attaches adaptive execution once without invoking uniform solver");
      check(stats->solves==retained.timeS.size(),"owned executor reaches actual steady seed and every backward-Euler step");
      check(equal(result.lastStep,retained.lastStep),"executor fallback retains CPU numeric transient result");
      check(retained.adaptiveRun->runFingerprint!=result.adaptiveRun->runFingerprint,
            "non-CPU execution opt-in binds actual execution/fallback identity without changing physical math");
    }
    check(!lifetime.expired(),"retained run owns executor after caller backend and handle are destroyed");
    const size_t before=stats->solves;
    const auto replayedSeed=replayAdaptivePlateTransient(retained,0);
    const auto replayedFinal=replayAdaptivePlateTransient(retained,static_cast<int64_t>(retained.timeS.size()-1));
    check(replayedSeed.ok&&replayedFinal.ok&&stats->solves>before+1&&equal(retained.lastStep,replayedFinal),
          "seed and between-keyframe replay use recorded owned executor and original numeric snapshot");
    retained=TransientResult{};
    check(lifetime.expired(),"executor lifetime ends when the original run snapshot is released");
  }
  check(result.lastStep.T.empty() && result.keyframes.empty(),"adaptive transient never creates uniform-grid surrogate vectors");
  check(result.timeS.size()==completed.size()+1 && result.energyLedger.size()==result.timeS.size() &&
        result.TjBySource.size()==1 && result.TjBySource[0].TjK.size()==result.timeS.size(),
        "series, source observables and energy rows align with completed physical frames");
  check(result.TmaxK.back()>result.TmaxK.front() && result.energyLedger.back().qInW==4,
        "source power step changes the evolving physical field");
  const auto& compact=*result.adaptiveRun->march.specification;
  bool onlyDt=true;for(const auto& step:compact.steps)onlyDt=onlyDt&&!step.boundary&&!step.cellPower;
  check(onlyDt&&compact.neumannPrograms.size()==1&&compact.neumannPrograms[0].powers.size()==compact.steps.size(),
        "actual plate replay owns one compact source program and dt-only steps rather than per-step face arrays");
  double inputJ=0,outJ=0,storedJ=0;
  for(size_t i=1;i<result.timeS.size();++i) {
    const auto& row=result.energyLedger[i];const double dt=result.timeS[i]-result.timeS[i-1];
    inputJ+=row.qInW*dt;outJ+=row.qOutW*dt;storedJ+=row.dStoredJ;
    check(row.relError<1e-5,"each adaptive step closes independent input/outward/storage energy");
  }
  check(std::abs(inputJ-outJ-storedJ)<1e-5,"integrated adaptive plate energy is conserved");
  check(result.lastStep.adaptive->transientFrame &&
        result.lastStep.adaptive->transientFrame->stepIndex==static_cast<int64_t>(result.timeS.size()-1) &&
        result.lastStep.adaptive->transientFrame->timeS==result.timeS.back() &&
        result.lastStep.adaptive->transientFrame->runFingerprint==result.adaptiveRun->runFingerprint,
        "published adaptive transient field carries actual run-content/frame identity");
  const auto final=replayAdaptivePlateTransient(result,static_cast<int64_t>(result.timeS.size()-1));
  check(final.ok && equal(result.lastStep,final),"final physical replay reproduces temperatures and independently derived fluxes byte-for-byte");
  check(final.adaptive&&final.adaptive->transientFrame&&
        final.adaptive->transientFrame->runFingerprint==result.adaptiveRun->runFingerprint&&
        final.adaptive->transientFrame->timeS==result.timeS.back(),
        "replay cannot masquerade as a different run or frame");
  const auto seed=replayAdaptivePlateTransient(result,0);
  check(seed.ok && seed.adaptive && seed.T.empty() && seed.Tmax==result.TmaxK.front(),
        "seed scrub is a real adaptive steady solve, never a grid surrogate");
  const auto stoppedReplay=replayAdaptivePlateTransient(result,1,[]{return true;});
  check(!stoppedReplay.ok&&!stoppedReplay.adaptive&&!stoppedReplay.warnings.empty()&&
        stoppedReplay.warnings[0].code=="E16_CANCELLED","cancelled physical replay preserves typed refusal and publishes no partial field");
  check(remarchFieldAtStep(in,settings,result,1).empty(),"uniform-vector replay explicitly refuses adaptive context");
  auto hostileContact=in;hostileContact.plate.load.sources[0].contactResistance=1e308;
  const auto unrepresentable=runTransient(hostileContact,settings);
  check(!unrepresentable.ok&&!unrepresentable.lastStep.adaptive&&!unrepresentable.warnings.empty()&&
        unrepresentable.warnings[0].code=="E16_FIELD_INVALID","transient seed publication refusal cannot become a successful march");
  const auto replayAgain=runTransient(in,settings);
  check(replayAgain.ok && equal(result.lastStep,replayAgain.lastStep),"adaptive fixed-mesh march deterministically repeats");
  check(replayAgain.adaptiveRun->runFingerprint==result.adaptiveRun->runFingerprint,
        "identical run content deterministically repeats its content identity");
  auto otherProgram=in;otherProgram.profiles[0].profile.breakpoints.back().powerW=5;
  const auto other=runTransient(otherProgram,settings);
  check(other.ok&&other.adaptiveRun->runFingerprint!=result.adaptiveRun->runFingerprint,
        "different power programs with the same seed cannot share transient run identity");
  const auto cancelled=runTransient(in,settings,[](int64_t index,int64_t,double,const TransientStepScalars&){return index<2;});
  check(cancelled.ok && cancelled.cancelled && cancelled.timeS.size()==3 && cancelled.lastStep.adaptive,
        "cancellation retains seed and exactly two completed physical steps");
  const auto retained=replayAdaptivePlateTransient(cancelled,2);
  check(retained.ok && equal(cancelled.lastStep,retained),"cancelled run retains replayable last-completed field");
  auto bad=in;bad.plate.channels=ChannelFlowSpec{};
  check(!runTransient(bad,settings).ok,"adaptive channel transient remains an explicit capability refusal");
  bad=in;bad.plate.sourceBodies.push_back(SourceBodySpec{});
  check(!runTransient(bad,settings).ok,"adaptive source-body transient remains an explicit refusal");
  auto dynamic=settings;dynamic.pool.posture=PoolPosture::Dynamic;
  check(!runTransient(in,dynamic).ok,"unported dynamic pool never silently becomes frozen");
  bad=in;bad.plate.material.cp.reset();
  check(!runTransient(bad,settings).ok,"missing material capacity never receives a silent default");
  auto budget=settings;budget.maxStepCellProduct=1;
  check(!runTransient(in,budget).ok,"fixed adaptive cell/step budget is enforced");
  bad=in;bad.plate.discretization.reset();
  const auto legacy=runTransient(bad,settings);
  check(legacy.ok && !legacy.adaptiveRun && !legacy.lastStep.adaptive && !legacy.lastStep.T.empty(),
        "absent policy retains existing E9 uniform execution and replay representation");
  return failures?1:0;
}
