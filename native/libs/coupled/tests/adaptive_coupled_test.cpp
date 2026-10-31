#include "cryo/coupled/coupled.hpp"
#include "cryo/adaptive_diffusion.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/props.hpp"
#include <cmath>
#include <iostream>
using namespace cryo;
namespace {
int failures=0;void check(bool ok,const char* text){if(!ok){++failures;std::cerr<<"FAIL: "<<text<<'\n';}}
class RecordingExecution final:public conduction::adaptive::DiffusionExecutionBackend {
 public:
  size_t solves{0};
  conduction::adaptive::DiffusionLinearResult solve(const conduction::adaptive::DiffusionCsr& csr,
      const conduction::adaptive::DiffusionLimits&,double target,const std::function<bool()>&)override {
    ++solves;check(!csr.rhs.empty()&&target>0,"cycle pool executor receives actual assembled free equations");
    conduction::adaptive::DiffusionLinearResult result;result.status=conduction::adaptive::DiffusionStatus::NotConverged;
    result.message="Recording executor requests CPU fallback";return result;
  }
};
class RecordingBackend final:public conduction::ConductionBackend {
 public:
  size_t requests{0},uniformSolves{0};std::shared_ptr<RecordingExecution> execution=std::make_shared<RecordingExecution>();
  conduction::ConductionSolution solve(const conduction::ConductionProblem&,int)override {++uniformSolves;return {};}
  const char* kind()const override{return "gpu";}
  const std::string& fallbackReason()const override{return reason_;}
  std::shared_ptr<conduction::adaptive::DiffusionExecutionBackend> adaptiveExecution()override {++requests;return execution;}
 private:std::string reason_;
};
struct CountingDiscretizationProps final : cryo::PropsAPI {
  int calls{0};
  double props(const std::string&, const std::string&, double, const std::string&, double,
               const std::string&) override { ++calls; return 0; }
  double TdewAtP(const std::string&, double) override { ++calls; return 0; }
  double TbubbleAtP(const std::string&, double) override { ++calls; return 0; }
  double PdewAtT(const std::string&, double) override { ++calls; return 0; }
  double PbubbleAtT(const std::string&, double) override { ++calls; return 0; }
  double Tcrit(const std::string&) override { ++calls; return 0; }
  double Pcrit(const std::string&) override { ++calls; return 0; }
  double Tmin(const std::string&) override { ++calls; return 0; }
  double Pmin(const std::string&) override { ++calls; return 0; }
  cryo::SaturationDome saturationDome(const std::string&, int) override { ++calls; return {}; }
  std::vector<cryo::FluidInfo> fluids() override { ++calls; return {}; }
};

bool cancelledResult(const PlateSimResult& r) {
  return !r.ok&&!r.adaptive&&r.T.empty()&&r.warnings.size()==1&&r.warnings[0].code=="E16_CANCELLED";
}
SystemSpec cycle() {
  SystemSpec spec;spec.kind=SystemKind::Single;LoopSpec loop;loop.id="loop";loop.refrigerant="R134a";
  loop.compressor.displacement=1.5e-5;loop.compressor.speed=50;loop.compressor.etaVolumetric=.9;
  loop.compressor.etaVolSlope=0;loop.compressor.etaIsentropic=.7;loop.compressor.heatLossFraction=.1;
  loop.expansion=ExpansionTxv{5};CondenserParams condenser;condenser.UA=800;condenser.mediumInletT=300;
  condenser.mediumFlowCapacity=3000;condenser.subcooling=3;loop.condenser=condenser;
  EvaporatorImposedLoad evaporator;evaporator.Q=100;loop.evaporator=evaporator;spec.loops={loop};return spec;
}
coupled::CoupledPlateArgs args() {
  coupled::CoupledPlateArgs a;a.cycleSpec=cycle();auto& input=a.input;
  input.mesh=plate::makeBoxMesh({0,0,0},{.032,.032,.008});input.material={"Copper",390,8960,385};
  input.Tcoolant=250;input.hCoolant=1000;input.wettedMode=WettedMode::FloodedPool;input.floodLevel=1;
  input.flooded=FloodedPoolSpec{"R134a",2e5,{},{}};
  input.load.sources.push_back(HeatSourceRect{.008,.008,.016,.016,100,"die"});
  DiscretizationSpec method;method.mode=DiscretizationMode::Adaptive;
  method.adaptive=AdaptiveDiscretizationPolicy{.002,.008,10000,2,.2};input.discretization=method;return a;
}
bool fixedWarning(const PlateSimResult& r){for(const auto& w:r.warnings)if(w.code=="E16_ADAPTIVE_FIXED_MESH")return true;return false;}
}
int main() {
  CountingDiscretizationProps untouched;
  const auto early=coupled::runCoupledPlate(args(),untouched,nullptr,{},nullptr,[]{return true;});
  check(cancelledResult(early)&&untouched.calls==0,"pre-cancelled scoped job touches no properties or field");
  bool stopPreparation=false;
  const auto beforeMesh=coupled::runCoupledPlate(args(),untouched,nullptr,
    [&](std::optional<double>,const std::string& phase){if(phase=="preparing fixed adaptive mesh for cycle-coupled search")stopPreparation=true;},
    nullptr,[&]{return stopPreparation;});
  check(cancelledResult(beforeMesh)&&untouched.calls==0,"preparation cancellation precedes geometry and property work");
  auto properties=makeCoolPropBackend();auto input=args();size_t preparations=0;
  const auto progress=[&](std::optional<double>,const std::string& phase){if(phase=="preparing fixed adaptive mesh for cycle-coupled search")++preparations;};
  RecordingBackend executionBackend;
  const auto forward=coupled::runCoupledPlate(input,*properties,&executionBackend,progress);
  check(forward.ok&&forward.adaptive&&forward.forwardLoop&&forward.T.empty(),"real cycle-coupled forward uses physical adaptive pool field");
  if(!forward.ok){std::cerr<<forward.error.value_or("coupled forward")<<'\n';for(const auto& w:forward.warnings)std::cerr<<w.code<<": "<<w.message<<'\n';return 1;}
  check(preparations==1&&fixedWarning(forward)&&forward.adaptive->resolution==AdaptiveResolutionState::NotChecked,
        "whole coupled forward prepares once and makes no thermal resolution-convergence claim");
  check(executionBackend.requests==1&&executionBackend.execution->solves>0&&executionBackend.uniformSolves==0,
        "actual cycle-coupled pool forwards owned execution without uniform solver substitution");
  check(forward.solveForFloodedChf&&forward.solveForFloodedChf->evaluable,
        "coupled feasibility reads actual independently computed physical CHF ratio");
  bool cancelledOldJob=false;size_t completedPools=0;
  const auto cancelledSeed=coupled::runCoupledPlate(args(),*properties,nullptr,
    [&](std::optional<double>,const std::string& phase){if(phase=="cycle-coupled adaptive pool complete"){++completedPools;cancelledOldJob=true;}},
    nullptr,[&]{return cancelledOldJob;});
  check(cancelledResult(cancelledSeed)&&completedPools==1,"cancellation after real seed solve discards candidate field before later probes");
  const auto laterJob=coupled::runCoupledPlate(args(),*properties,nullptr,{},nullptr,[]{return false;});
  check(laterJob.ok&&laterJob.adaptive&&cancelledOldJob,"old cancellation cannot cancel a later independently scoped job");
  input.input.solveFor=SolveForSpec{"die",260};preparations=0;
  const size_t beforeInverse=executionBackend.execution->solves;
  const auto inverse=coupled::runCoupledPlate(input,*properties,&executionBackend,progress);
  check(inverse.ok&&inverse.adaptive&&inverse.solveForResult&&std::isfinite(inverse.Tmax),
        "real cycle-coupled inverse has an evaluable adaptive junction objective");
  if(!inverse.ok)std::cerr<<inverse.error.value_or("coupled inverse")<<'\n';
  check(preparations==1&&fixedWarning(inverse)&&inverse.adaptive&&
        inverse.adaptive->meshFingerprint==forward.adaptive->meshFingerprint,
        "inverse pressure/power probes reuse exactly one unchanged authored mesh");
  check(executionBackend.requests==2&&executionBackend.execution->solves>beforeInverse&&executionBackend.uniformSolves==0,
        "inverse search attaches executor once and retains it through all pool probes");
  auto unsupported=input;unsupported.commandedChargeKg=.1;
  const auto refused=coupled::runCoupledPlate(unsupported,*properties);
  check(!refused.ok&&!refused.adaptive,"unqualified charge-coupled mode still explicitly refuses");
  return failures?1:0;
}
