#include "cryo/adaptive_transient.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
using namespace cryo::conduction::adaptive;
namespace {
int failures=0;
void check(bool ok,const char* message){if(!ok){++failures;std::cerr<<"FAIL: "<<message<<'\n';}}
bool near(double a,double b,double tolerance=2e-8){return std::abs(a-b)<=tolerance*std::max({1.0,std::abs(a),std::abs(b)});}
std::shared_ptr<const Mesh> box(double h) {
  const auto built=buildMesh({{{0,0,0},{1,1,1}},h,h,10000,{}});
  check(built.ok(),"fixed box mesh builds");return std::make_shared<const Mesh>(built.mesh);
}
DiffusionTransientInput lumped() {
  DiffusionTransientInput in;in.base.mesh=box(1);in.base.conductivity=2;
  in.base.boundary.assign(in.base.mesh->faces.size(),{DiffusionBoundaryKind::Robin,2,3});
  in.base.cellPower={1};in.cellCapacity={5};in.initialCellTemperature=std::vector<double>{10};
  in.steps.assign(6,DiffusionTimeStep{.1,{},{}});in.keyframeEvery=2;return in;
}
void ledgerCheck(const DiffusionTransientResult& r) {
  double source=0,boundary=0,stored=0;
  for(const auto& step:r.ledger){
    check(near(step.sourceEnergy-step.boundaryEnergy,step.storedEnergy),"each completed step closes independent energy ledger");
    source+=step.sourceEnergy;boundary+=step.boundaryEnergy;stored+=step.storedEnergy;
  }
  check(near(source,r.sourceEnergy) && near(boundary,r.boundaryEnergy) && near(stored,r.storedEnergy) &&
        near(r.imbalance,source-boundary-stored),"integrated ledger independently accumulates source, outward flux and storage");
}
}
int main() {
  auto in=lumped();std::vector<size_t> progress;
  const auto run=runDiffusionTransient(in,{},[&](size_t done,size_t total){check(total==6,"progress has exact step count");progress.push_back(done);});
  check(run.ok() && run.ledger.size()==6 && run.keyframes.size()==4 && run.lastStep,
        "lumped transient completes on fixed mesh with deterministic keyframes");
  if(run.ok()) {
    // One-cell HMM conduction has six half-cell resistances in series with Robin exchange.
    const double conductance=6/(.5/2+1.0/3);
    double expected=10;
    for(size_t i=0;i<6;++i)expected=(5/.1*expected+conductance*2+1)/(5/.1+conductance);
    check(near(run.lastStep->cellTemperature[0],expected),"one-cell Robin step matches exact backward-Euler lumped recurrence");
    check(progress==std::vector<size_t>({0,1,2,3,4,5,6}),"progress reports completed stages without invented percent");
    ledgerCheck(run);
    for(size_t step=0;step<=6;++step) {
      const auto replay=replayDiffusionTransient(run,step);
      check(replay.status==DiffusionTransientStatus::Complete && replay.completedSteps==step,
            "every completed step replays from deterministic keyframes");
      if(step==6)check(replay.cellTemperature==run.lastStep->cellTemperature &&
          replay.field && replay.field->fluxA==run.lastStep->fluxA,"replay reproduces solved field and physical flux bytes");
    }
    in.steps[0].dt=99;in.initialCellTemperature->at(0)=900;
    const auto replay=replayDiffusionTransient(run,6);
    check(replay.cellTemperature==run.lastStep->cellTemperature,"replay owns original schedule and initial state despite caller edits");
  }
  auto steady=lumped();steady.initialCellTemperature.reset();steady.base.cellPower={0};
  steady.steps[0].cellPower=std::vector<double>{10};
  const auto seeded=runDiffusionTransient(steady);
  check(seeded.ok() && near(seeded.keyframes.front().cellTemperature[0],2),"absent explicit initial state requests a real steady seed");
  if(seeded.ok())ledgerCheck(seeded);

  // Two overlapping source programs share one face; replay uses the same compact endpoint data.
  auto compact=lumped();compact.base.boundary[0]={DiffusionBoundaryKind::Neumann,0,0,99};
  compact.base.boundary[1]={DiffusionBoundaryKind::Neumann,0,0,88};
  compact.neumannPrograms={{{{0,.25},{1,.75}},{1,2,3,4,5,6}},{{{0,1}},{6,5,4,3,2,1}}};
  auto expanded=compact;expanded.neumannPrograms.clear();
  for(size_t i=0;i<expanded.steps.size();++i) {
    auto boundary=expanded.base.boundary;boundary[0].power=0;boundary[1].power=0;
    for(const auto& program:compact.neumannPrograms)
      for(const auto& [face,weight]:program.weights)boundary[face].power+=program.powers[i]*weight;
    expanded.steps[i].boundary=std::move(boundary);
  }
  const auto compactRun=runDiffusionTransient(compact),expandedRun=runDiffusionTransient(expanded);
  check(compactRun.ok()&&expandedRun.ok(),"compact overlapping Neumann programs execute");
  if(compactRun.ok()&&expandedRun.ok()) {
    check(compactRun.lastStep->cellTemperature==expandedRun.lastStep->cellTemperature &&
          compactRun.lastStep->fluxA==expandedRun.lastStep->fluxA && compactRun.boundaryEnergy==expandedRun.boundaryEnergy &&
          compactRun.storedEnergy==expandedRun.storedEnergy,"compact and expanded endpoint schedules preserve field, flux and integrated ledger bytes");
    const auto replay=replayDiffusionTransient(compactRun,5),reference=replayDiffusionTransient(expandedRun,5);
    check(replay.cellTemperature==reference.cellTemperature&&replay.field&&reference.field&&replay.field->fluxA==reference.field->fluxA,
          "compact replay reproduces expanded fixture bytes between keyframes");
  }
  auto invalidProgram=compact;invalidProgram.neumannPrograms[0].weights[0].second=.5;
  check(runDiffusionTransient(invalidProgram).status==DiffusionTransientStatus::Invalid,"unnormalized source program refuses");
  invalidProgram=compact;invalidProgram.neumannPrograms[0].weights[0].first=999999;
  check(runDiffusionTransient(invalidProgram).status==DiffusionTransientStatus::Invalid,"out-of-range program face refuses");
  invalidProgram=compact;invalidProgram.neumannPrograms[0].powers.pop_back();
  check(runDiffusionTransient(invalidProgram).status==DiffusionTransientStatus::Invalid,"incomplete endpoint program refuses");
  auto bounded=expanded;bounded.maxScheduleBytes=1;
  const auto budgetRefusal=runDiffusionTransient(bounded);
  check(budgetRefusal.status==DiffusionTransientStatus::BudgetExceeded&&!budgetRefusal.specification,
        "expanded boundary schedule budget refuses before owned snapshot allocation");
  // Moderate fixed mesh, many steps: owned source footprint remains O(faces + steps), not faces*steps.
  auto scaling=lumped();scaling.base.mesh=box(.125);const size_t cells=scaling.base.mesh->cells.size();
  scaling.cellCapacity.assign(cells,1);scaling.initialCellTemperature=std::vector<double>(cells,10);
  scaling.base.cellPower.clear();scaling.base.boundary.assign(scaling.base.mesh->faces.size(),{});
  size_t face=0;while(scaling.base.mesh->faces[face].b>=0)++face;
  scaling.base.boundary[face]={DiffusionBoundaryKind::Neumann,0,0,0};
  scaling.steps.assign(100,DiffusionTimeStep{.01,{},{}});scaling.neumannPrograms={{{{face,1}},std::vector<double>(100,1)}};
  scaling.maxScheduleBytes=100*sizeof(DiffusionTimeStep)+sizeof(DiffusionNeumannProgram)+sizeof(std::pair<size_t,double>)+100*sizeof(double);
  const auto scaled=runDiffusionTransient(scaling,{},[](size_t,size_t){},[](size_t,size_t,const DiffusionResult&,const DiffusionTimeLedger&){return false;});
  check(scaled.specification&&scaled.specification->neumannPrograms[0].weights.size()==1&&
        !scaled.specification->steps[0].boundary&&scaled.ledger.size()==1,
        "large mesh compact schedule fits exact linear payload cap and publishes complete cancelled step");

  // Heterogeneous capacities, insulated box and proportional powers yield exact uniform warming.
  DiffusionTransientInput warm;warm.base.mesh=box(.5);
  const size_t n=warm.base.mesh->cells.size();warm.cellCapacity.resize(n);warm.base.cellPower.resize(n);
  warm.initialCellTemperature=std::vector<double>(n,4);
  for(size_t c=0;c<n;++c){warm.cellCapacity[c]=1+static_cast<double>(c);warm.base.cellPower[c]=2*warm.cellCapacity[c];}
  warm.steps.assign(4,DiffusionTimeStep{.25,{},{}});
  const auto heated=runDiffusionTransient(warm);
  check(heated.ok(),"positive capacity anchors a fully insulated heterogeneous transient");
  if(heated.ok()){
    for(double temperature:heated.lastStep->cellTemperature)check(near(temperature,6),"heterogeneous capacity/source assignment preserves uniform exact warming");
    check(near(heated.boundaryEnergy,0),"adiabatic transient exports no boundary heat");ledgerCheck(heated);
  }

  // Prescribed inward patch heat is measured as negative outward boundary energy, never
  // silently added to the bulk-source ledger or inferred from the stored-energy difference.
  auto fluxDriven=lumped();fluxDriven.base.boundary.assign(fluxDriven.base.mesh->faces.size(),{});
  fluxDriven.base.boundary[0]={DiffusionBoundaryKind::Neumann,0,0,2};
  fluxDriven.base.cellPower.clear();fluxDriven.steps.assign(2,DiffusionTimeStep{.5,{},{}});
  const auto fluxRun=runDiffusionTransient(fluxDriven);
  check(fluxRun.ok(),"Neumann inward heating advances an otherwise insulated transient");
  if(fluxRun.ok()) {
    check(near(fluxRun.sourceEnergy,0) && near(fluxRun.boundaryEnergy,-2) &&
          near(fluxRun.storedEnergy,2) && near(fluxRun.lastStep->cellTemperature[0],10.4),
          "Neumann source/flux/storage signs match independently integrated imposed heat");
    ledgerCheck(fluxRun);
  }

  // Spatial grid stays fixed while ONLY dt is refined; compare the known semidiscrete slab mode.
  const double pi=std::acos(-1.0),h=.25,total=.1;
  const double lambda=4/(h*h)*std::pow(std::sin(pi*h/2),2);
  auto slabMesh=box(h);std::vector<double> errors;
  for(size_t count:{size_t{1},size_t{2},size_t{4}}) {
    DiffusionTransientInput slab;slab.base.mesh=slabMesh;slab.cellCapacity.resize(slabMesh->cells.size());
    slab.initialCellTemperature=std::vector<double>(slabMesh->cells.size());slab.base.boundary.resize(slabMesh->faces.size());
    for(size_t c=0;c<slabMesh->cells.size();++c){
      const auto& cell=slabMesh->cells[c];slab.cellCapacity[c]=cell.volume;
      slab.initialCellTemperature->at(c)=std::sin(pi*(cell.bounds.min[0]+cell.bounds.max[0])/2);
    }
    for(size_t f=0;f<slabMesh->faces.size();++f)if(slabMesh->faces[f].b<0 && slabMesh->faces[f].axis==0)
      slab.base.boundary[f]={DiffusionBoundaryKind::Dirichlet,0,0};
    const double dt=total/static_cast<double>(count);slab.steps.assign(count,DiffusionTimeStep{dt,{},{}});
    const auto result=runDiffusionTransient(slab);check(result.ok(),"one-dimensional slab step converges");
    if(!result.ok()){std::cerr<<result.message<<'\n';continue;}
    double error=0;
    for(size_t c=0;c<slabMesh->cells.size();++c){
      const double initial=slab.initialCellTemperature->at(c);
      const double be=initial/std::pow(1+lambda*dt,static_cast<double>(count));
      check(near(result.lastStep->cellTemperature[c],be),"slab step matches analytical spatial-mode backward Euler");
      error=std::max(error,std::abs(result.lastStep->cellTemperature[c]-initial*std::exp(-lambda*total)));
    }
    errors.push_back(error);ledgerCheck(result);
  }
  check(errors.size()==3 && errors[1]<.7*errors[0] && errors[2]<.7*errors[1],
        "isolated timestep refinement converges toward analytical semidiscrete slab decay");

  // Independently vary SPACE with the same small dt and continuous slab reference.
  // Fixed dt keeps backward-Euler time error below the finest spatial error.
  std::vector<double> spatialErrors;
  for(double dx:{.5,.25,.125}) {
    DiffusionTransientInput slab;slab.base.mesh=box(dx);
    const size_t count=slab.base.mesh->cells.size();slab.cellCapacity.resize(count);
    slab.initialCellTemperature=std::vector<double>(count);slab.base.boundary.resize(slab.base.mesh->faces.size());
    for(size_t c=0;c<count;++c) {
      const auto& cell=slab.base.mesh->cells[c];slab.cellCapacity[c]=cell.volume;
      slab.initialCellTemperature->at(c)=std::sin(pi*(cell.bounds.min[0]+cell.bounds.max[0])/2);
    }
    for(size_t f=0;f<slab.base.mesh->faces.size();++f)
      if(slab.base.mesh->faces[f].b<0&&slab.base.mesh->faces[f].axis==0)
        slab.base.boundary[f]={DiffusionBoundaryKind::Dirichlet,0,0};
    slab.steps.assign(40,DiffusionTimeStep{.00025,{},{}});
    const auto solution=runDiffusionTransient(slab);check(solution.ok(),"separate spatial transient slab study solves");
    if(!solution.ok())continue;
    double error=0;
    for(size_t c=0;c<count;++c)error=std::max(error,std::abs(solution.lastStep->cellTemperature[c]-
        slab.initialCellTemperature->at(c)*std::exp(-pi*pi*.01)));
    spatialErrors.push_back(error);ledgerCheck(solution);
  }
  check(spatialErrors.size()==3&&spatialErrors[1]<.4*spatialErrors[0]&&spatialErrors[2]<.4*spatialErrors[1]&&
        spatialErrors[2]<.0015,"space-only refinement approaches continuous slab decay with fixed small timestep");

  auto cancelledInput=lumped();bool stop=false;
  const auto cancelled=runDiffusionTransient(cancelledInput,[&]{return stop;},[&](size_t completed,size_t){if(completed==3)stop=true;});
  check(cancelled.status==DiffusionTransientStatus::Cancelled && cancelled.ledger.size()==3 &&
        cancelled.lastStep && cancelled.keyframes.back().completedSteps==3,
        "cancellation retains exactly the completed steps and final completed keyframe");
  const auto replayCancelled=replayDiffusionTransient(cancelled,3);
  check(replayCancelled.cellTemperature==cancelled.lastStep->cellTemperature,
        "last completed step of a cancelled run replays exactly");
  const auto replayStop=replayDiffusionTransient(run,3,[]{return true;});
  check(replayStop.status==DiffusionTransientStatus::Cancelled && replayStop.cellTemperature.empty() && !replayStop.field,
        "cancelled replay exposes no partial field");
  auto bad=lumped();bad.cellCapacity[0]=0;
  check(runDiffusionTransient(bad).status==DiffusionTransientStatus::Invalid,"zero capacity refuses before marching");
  bad=lumped();bad.steps[0].dt=std::numeric_limits<double>::quiet_NaN();
  check(runDiffusionTransient(bad).status==DiffusionTransientStatus::Invalid,"nonfinite dt refuses");
  bad=lumped();bad.maxStoredTemperatures=1;
  check(runDiffusionTransient(bad).status==DiffusionTransientStatus::BudgetExceeded,"keyframe allocation is deterministically budgeted");
  bad=lumped();bad.maxSteps=2;
  check(runDiffusionTransient(bad).status==DiffusionTransientStatus::BudgetExceeded,"step budget refuses before marching");
  bad=lumped();bad.steps[3].boundary=std::vector<DiffusionBoundary>(bad.base.mesh->faces.size(),
      {static_cast<DiffusionBoundaryKind>(99),0,0});
  const auto failed=runDiffusionTransient(bad);
  check(failed.status==DiffusionTransientStatus::Failed && failed.ledger.size()==3 && failed.lastStep &&
        failed.keyframes.back().completedSteps==3,"failed later boundary update preserves only completed physical steps");
  return failures?1:0;
}
