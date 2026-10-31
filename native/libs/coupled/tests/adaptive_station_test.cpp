#include "cryo/coupled/adaptive_station.hpp"
#include "cryo/adaptive_diffusion.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/channels/singlePhase/liquidTable.hpp"

#include <cmath>
#include <iostream>
#include <memory>

using namespace cryo;
namespace {
int failures=0;
void check(bool good,const char* text){if(!good){++failures;std::cerr<<"FAIL: "<<text<<'\n';}}
struct ExecutionStats {size_t solves{0},requests{0},uniformSolves{0};};
class RecordingExecution final:public conduction::adaptive::DiffusionExecutionBackend {
 public:
  explicit RecordingExecution(std::shared_ptr<ExecutionStats> stats):stats_(std::move(stats)){}
  conduction::adaptive::DiffusionLinearResult solve(const conduction::adaptive::DiffusionCsr& csr,
      const conduction::adaptive::DiffusionLimits&,double target,const std::function<bool()>&)override {
    ++stats_->solves;check(!csr.rhs.empty()&&target>0,"station executor receives assembled physical free equations");
    conduction::adaptive::DiffusionLinearResult result;result.status=conduction::adaptive::DiffusionStatus::NotConverged;
    result.message="Recording executor requests CPU fallback";return result;
  }
 private:std::shared_ptr<ExecutionStats> stats_;
};
class RecordingBackend final:public conduction::ConductionBackend {
 public:
  std::shared_ptr<ExecutionStats> stats=std::make_shared<ExecutionStats>();
  std::shared_ptr<RecordingExecution> execution=std::make_shared<RecordingExecution>(stats);
  conduction::ConductionSolution solve(const conduction::ConductionProblem&,int)override {++stats->uniformSolves;return {};}
  const char* kind()const override{return "gpu";}
  const std::string& fallbackReason()const override{return reason_;}
  std::shared_ptr<conduction::adaptive::DiffusionExecutionBackend> adaptiveExecution()override {++stats->requests;return execution;}
 private:std::string reason_;
};
PlateSimInput plate() {
  PlateSimInput p;p.mesh=plate::makeBoxMesh({0,0,0},{0.008,0.008,0.008});p.material={"Copper",390};
  p.hCoolant=500;p.Tcoolant=300;p.wettedMode=WettedMode::AllExceptBase;
  HeatSourceRect source;source.w=source.d=0.008;source.power=0.2;p.load.sources={source};
  AdaptiveDiscretizationPolicy policy;policy.minCellSize=0.002;policy.maxCellSize=0.004;policy.maxCells=10000;
  DiscretizationSpec method;method.mode=DiscretizationMode::Adaptive;method.adaptive=policy;p.discretization=method;
  return p;
}
PlateLoopSpec loop() {
  PlateLoopSpec s;s.inlet.fluid="Water";s.inlet.phase=LoopPhase::SinglePhase;s.inlet.mdotTotal=0.005;
  s.inlet.pressure=300000;s.inlet.enthalpy=41800;s.inlet.temperature=300;
  s.branches={{"branch",{{"station",plate()}}}};return s;
}
PlateLoopTables tables() {
  LiquidPropTable t;t.fluid="Water";t.pressure=300000;t.Tsat=373;
  for(double T:{290.,300.,310.,330.}){t.T.push_back(T);t.h.push_back(4180*(T-290));t.rho.push_back(1000);t.mu.push_back(0.001);t.k.push_back(0.6);t.cp.push_back(4180);}
  PlateLoopTables out;out.liquid=t;return out;
}
PlateSimInput channelPlate() {
  auto p=plate();const auto cavity=plate::makeBoxMesh({0.001,0.003,0.003},{0.007,0.005,0.005});
  for(size_t t=0;t<cavity.positions.size();t+=9)for(size_t v=0;v<3;++v)for(size_t d=0;d<3;++d)p.mesh.positions.push_back(cavity.positions[t+(2-v)*3+d]);
  p.wettedMode=WettedMode::InternalChannels;p.discretization->adaptive->minCellSize=0.001;p.discretization->adaptive->maxCellSize=0.002;
  ChannelFlowSpec flow;flow.refrigerant="Water";flow.phase=ChannelPhase::SinglePhase;flow.mdotTotal=0.005;
  flow.inletPressure=300000;flow.inletTemperature=300;flow.maxOuterIterations=30;
  flow.inlet=PortBox{{0.0005,0.0025,0.0025},{0.002,0.0055,0.0055}};flow.outlet=PortBox{{0.006,0.0025,0.0025},{0.0075,0.0055,0.0055}};
  p.channels=flow;return p;
}
}
int main() {
  auto spec=loop();auto stats=std::make_shared<coupled::AdaptiveStationCacheStats>();
  RecordingBackend backend;
  const auto evaluate=coupled::makeFixedMeshPlateStationEvaluator(spec,&backend,{},stats);
  check(stats->preparations==0,"factory is lazy: loop validation precedes physical preparation");
  auto in=spec.branches[0].stations[0].input;const auto first=evaluate(in,tables());
  check(first.ok&&first.adaptive,"first fixed-mesh real station solves");
  if(!first.ok&&first.error)std::cerr<<*first.error<<'\n';
  in.Tcoolant=305;in.hCoolant=700;in.load.sources[0].power=0.4;
  const auto second=evaluate(in,tables());check(second.ok&&second.adaptive,"same physical station rebinds reservoir and rectangle power");
  if(!second.ok&&second.error)std::cerr<<*second.error<<'\n';
  check(stats->preparations==1&&stats->evaluations==2,"multiple operating points prepare exactly one immutable mesh");
  check(backend.stats->requests==1&&backend.stats->solves==2&&backend.stats->uniformSolves==0,
        "fixed station attaches owned executor once and rebinds it across operating points");
  if(first.adaptive&&second.adaptive){check(first.adaptive->meshFingerprint==second.adaptive->meshFingerprint,"operating-point probes retain frozen mesh identity");
    check(first.adaptive->physicalFingerprint!=second.adaptive->physicalFingerprint,"accepted boundary/power provenance changes while mesh stays fixed");
    check(second.adaptive->resolution==AdaptiveResolutionState::NotChecked&&second.adaptive->levels.empty(),"fixed station mesh never earns an unchecked resolution target badge");
    check(second.Tmax>first.Tmax&&std::abs(second.energyBalance.Qout-0.4)<1e-7,"rebound coolant/power reaches actual solve and heat ledger");}
  auto materialChange=in;materialChange.material.k=195;
  const auto rejected=evaluate(materialChange,tables());check(!rejected.ok&&!rejected.adaptive&&stats->preparations==1,"physical material change refuses rather than rebuilding mid-loop");
  auto footprintChange=in;footprintChange.load.sources[0].x=0.001;
  check(!evaluate(footprintChange,tables()).ok,"physical assignment footprint change cannot reuse a frozen mesh");
  auto bathBypass=in;bathBypass.wettedMode=WettedMode::Bath;
  check(!evaluate(bathBypass,tables()).ok,"direct fixed-mesh evaluator cannot bypass a bath closure with scalar Robin physics");
  auto cancelledStats=std::make_shared<coupled::AdaptiveStationCacheStats>();
  const auto cancelled=coupled::makeFixedMeshPlateStationEvaluator(spec,nullptr,[]{return true;},cancelledStats);
  check(!cancelled(spec.branches[0].stations[0].input,tables()).ok&&cancelledStats->preparations==0,"cancellation before evaluation allocates no station mesh");
  auto runStats=std::make_shared<coupled::AdaptiveStationCacheStats>();
  const auto actual=coupled::runPlateLoopWith(spec,tables(),coupled::makeFixedMeshPlateStationEvaluator(spec,nullptr,{},runStats));
  check(actual.ok&&actual.branches.size()==1&&actual.branches[0].stations.size()==1,"real runPlateLoopWith bookkeeping uses fixed-mesh evaluator");
  if(!actual.ok&&actual.error)std::cerr<<*actual.error<<'\n';
  check(runStats->preparations==1,"actual loop prepares physical station once");
  const auto production=coupled::runPlateLoop(spec,tables());check(production.ok,"production plate-loop door routes adaptive station through fixed mesh");
  auto series=loop();series.branches[0].stations={{"channel-first",channelPlate()},{"channel-second",channelPlate()}};
  auto seriesStats=std::make_shared<coupled::AdaptiveStationCacheStats>();
  RecordingBackend channelBackend;
  const auto channelSeries=coupled::runPlateLoopWith(series,tables(),coupled::makeFixedMeshPlateStationEvaluator(series,&channelBackend,{},seriesStats));
  check(channelSeries.ok,"real series-channel seam carries pressure/enthalpy through fixed adaptive station meshes");
  if(!channelSeries.ok&&channelSeries.error)std::cerr<<*channelSeries.error<<'\n';
  if(channelSeries.ok){const auto& stations=channelSeries.branches[0].stations;check(stations.size()==2&&stations[0].plate.adaptive&&stations[1].plate.adaptive,
      "both series stations publish physical adaptive fields");
    check(stations[1].inlet.pressure<stations[0].inlet.pressure&&stations[1].inlet.enthalpy>stations[0].inlet.enthalpy,
      "single fixed-pressure liquid table supports the existing pressure-loss / sensible-enthalpy station march");
    check(seriesStats->preparations==1,"structurally identical physical stations share immutable prepared geometry after full checks");}
  check(channelBackend.stats->requests==1&&channelBackend.stats->solves>2&&channelBackend.stats->uniformSolves==0,
        "every actual channel closure iteration inherits the station's owned executor");
  spec.secondary=SecondaryLoopSpec{};spec.secondary->sink.kind=SinkKind::EvaporatorUA;
  spec.secondary->sink.UA=20;spec.secondary->sink.Tsat=295;
  // A temperature-dependent capacity and finite load force actual repeated
  // nonlinear closure probes; a constant-property tiny-load rig closes from
  // the controller's analytic initial estimate in a single evaluation.
  auto nonlinear=tables();
  for(size_t i=0;i<nonlinear.liquid->T.size();++i){const double dt=nonlinear.liquid->T[i]-290;
    nonlinear.liquid->cp[i]=2000+100*dt;nonlinear.liquid->h[i]=2000*dt+50*dt*dt;}
  plate::LiquidInterp interp(*nonlinear.liquid);
  spec.inlet.temperature=295;spec.inlet.enthalpy=interp.hAtT(295);
  spec.branches[0].stations[0].input.load.sources[0].power=20;
  auto closureStats=std::make_shared<coupled::AdaptiveStationCacheStats>();
  const auto secondary=coupled::runSecondaryLoopWith(spec,nonlinear,coupled::makeFixedMeshPlateStationEvaluator(spec,nullptr,{},closureStats));
  check(secondary.ok&&secondary.secondary&&secondary.secondary->closureConverged,"secondary UA closure converges through real adaptive fixed-mesh station solves");
  if(!secondary.ok&&secondary.error)std::cerr<<*secondary.error<<'\n';
  check(closureStats->preparations==1&&closureStats->evaluations>1,"entire secondary nonlinear closure shares one station mesh");
  std::cout<<"fixed-mesh secondary: preparations="<<closureStats->preparations<<", evaluations="<<closureStats->evaluations<<'\n';
  return failures?1:0;
}
