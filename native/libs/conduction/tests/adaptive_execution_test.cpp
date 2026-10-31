// CPU-only adversarial coverage of the optional linear execution boundary.
#include "cryo/adaptive_diffusion.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <memory>

using namespace cryo::conduction::adaptive;
namespace {
int failures=0;
void check(bool ok,const char* message){if(!ok){++failures;std::cerr<<"FAIL: "<<message<<'\n';}}
bool bytes(const std::vector<double>& a,const std::vector<double>& b) {
  return a.size()==b.size()&&(a.empty()||std::memcmp(a.data(),b.data(),a.size()*sizeof(double))==0);
}
bool sameSystem(const DiffusionCsr& a,const DiffusionCsr& b) {
  return a.rowOffsets==b.rowOffsets&&a.columns==b.columns&&a.dofs==b.dofs&&bytes(a.values,b.values)&&bytes(a.rhs,b.rhs);
}
bool samePhysical(const DiffusionResult& a,const DiffusionResult& b) {
  return a.ok()&&b.ok()&&a.meshFingerprint==b.meshFingerprint&&bytes(a.cellTemperature,b.cellTemperature)&&
    bytes(a.traceA,b.traceA)&&bytes(a.traceB,b.traceB)&&bytes(a.fluxA,b.fluxA)&&bytes(a.fluxB,b.fluxB)&&sameSystem(a.system,b.system);
}
void noPublication(const DiffusionResult& result) {
  check(!result.ok()&&result.cellTemperature.empty()&&result.traceA.empty()&&result.traceB.empty()&&
        result.fluxA.empty()&&result.fluxB.empty()&&result.system.rowOffsets.empty()&&result.meshFingerprint.empty(),
        "failed executor attempt publishes no partial physical field or matrix");
}
DiffusionInput fixture() {
  MeshPolicy policy{{{0,0,0},{1,1,1}},.5,.25,1000,{{"corner",{{0,0,0},{.25,.25,.25}},.25}}};
  auto built=buildMesh(policy);check(built.ok(),"execution fixture hierarchy prepares");
  DiffusionInput input;input.mesh=std::make_shared<Mesh>(std::move(built.mesh));
  const size_t cells=input.mesh->cells.size(),faces=input.mesh->faces.size();
  input.boundary.resize(faces);input.contactResistance.assign(faces,0);
  input.cellConductivity.resize(cells);input.cellPower.resize(cells);
  input.cellCapacity=std::vector<double>(cells);input.previousCellTemperature=std::vector<double>(cells,290);input.dt=.2;
  for(size_t c=0;c<cells;++c) {
    input.cellConductivity[c]=input.mesh->cells[c].bounds.min[0]<.5?2:7;
    input.cellPower[c]=.01*static_cast<double>(c+1);
    (*input.cellCapacity)[c]=1.3*input.mesh->cells[c].volume;
  }
  bool neumann=false,contact=false;
  for(size_t f=0;f<faces;++f) {
    const auto& face=input.mesh->faces[f];
    if(face.b>=0) {
      if(face.axis==0&&face.center[0]==.5){input.contactResistance[f]=.05;contact=true;}
    } else if(face.axis==0&&face.direction<0)input.boundary[f]={DiffusionBoundaryKind::Dirichlet,300,0,0};
    else if(face.axis==0)input.boundary[f]={DiffusionBoundaryKind::Robin,280,20,0};
    else if(!neumann){input.boundary[f]={DiffusionBoundaryKind::Neumann,0,0,.3};neumann=true;}
  }
  check(neumann&&contact,"execution fixture includes source and split-contact energies with mass");return input;
}
std::vector<double> freeVector(const DiffusionInput& input,const DiffusionResult& reference) {
  const size_t cells=input.mesh->cells.size(),faces=input.mesh->faces.size();
  std::vector<double> full=reference.cellTemperature;full.insert(full.end(),reference.traceA.begin(),reference.traceA.end());
  for(size_t f=0;f<faces;++f)if(input.contactResistance[f]>0)full.push_back(reference.traceB[f]);
  check(full.size()>cells+faces,"captured reference includes split side traces");
  std::vector<double> free;for(size_t dof:reference.system.dofs)free.push_back(full[dof]);return free;
}
enum class Behavior { Exact, Short, Nonfinite, FalseResidual, TooManyIterations, Unavailable, Cancelled, CancelAtReturn };
class Stub final:public DiffusionExecutionBackend {
 public:
  Stub(const DiffusionResult& reference,std::vector<double> free,Behavior behavior,bool* cancelled=nullptr)
      :reference_(reference),free_(std::move(free)),behavior_(behavior),cancelled_(cancelled){}
  size_t calls{0};
  DiffusionLinearResult solve(const DiffusionCsr& system,const DiffusionLimits& limits,double target,
      const std::function<bool()>& cancelled)override {
    ++calls;check(sameSystem(system,reference_.system),"executor receives exact host-eliminated contact/mass/source CSR");
    check(std::isfinite(target)&&target>0&&(!cancelled||!cancelled()),"executor receives actual positive target and live cancellation predicate");
    DiffusionLinearResult result;result.status=DiffusionStatus::Complete;result.freeTemperature=free_;
    result.iterations=reference_.iterations;result.deviceName="recording GPU";result.residual=1e300;
    switch(behavior_) {
      case Behavior::Exact:break;
      case Behavior::Short:result.freeTemperature.pop_back();break;
      case Behavior::Nonfinite:result.freeTemperature[0]=std::numeric_limits<double>::quiet_NaN();break;
      case Behavior::FalseResidual:std::fill(result.freeTemperature.begin(),result.freeTemperature.end(),0);result.residual=0;break;
      case Behavior::TooManyIterations:result.iterations=limits.maxIterations+1;break;
      case Behavior::Cancelled:result.status=DiffusionStatus::Cancelled;result.freeTemperature.clear();break;
      case Behavior::CancelAtReturn:*cancelled_=true;[[fallthrough]];
      case Behavior::Unavailable:result.status=DiffusionStatus::NotConverged;result.message="Deliberate device unavailability";result.freeTemperature.clear();break;
    }
    return result;
  }
 private:DiffusionResult reference_;std::vector<double> free_;Behavior behavior_;bool* cancelled_;
};
}
int main() {
  auto input=fixture();const auto reference=solveDiffusion(input);
  check(reference.ok(),"CPU reference solves without optional executor");if(!reference.ok()){std::cerr<<reference.message<<'\n';return 1;}
  check(reference.executionBackend=="cpu"&&reference.executionDevice.empty()&&reference.executionFallbackReason.empty(),
        "CPU absence has no device or fallback provenance");
  const auto free=freeVector(input,reference);const auto repeated=solveDiffusion(input);
  check(samePhysical(reference,repeated)&&reference.residual==repeated.residual&&reference.iterations==repeated.iterations,
        "absent executor retains byte-exact CPU result and iteration decisions");
  for(Behavior behavior:{Behavior::Exact,Behavior::Short,Behavior::Nonfinite,Behavior::FalseResidual,
      Behavior::TooManyIterations,Behavior::Unavailable,Behavior::Cancelled,Behavior::CancelAtReturn}) {
    bool cancelled=false;auto execution=std::make_shared<Stub>(reference,free,behavior,&cancelled);input.execution=execution;
    const auto result=solveDiffusion(input,[&]{return cancelled;});check(execution->calls==1,"one synchronous device attempt per physical solve");
    if(behavior==Behavior::Exact) {
      check(samePhysical(reference,result)&&result.executionBackend=="gpu"&&result.executionDevice=="recording GPU"&&
            result.executionFallbackReason.empty()&&result.residual==reference.residual,
            "certified device field shares host reconstruction and independently recomputed residual");
    } else if(behavior==Behavior::Unavailable||behavior==Behavior::FalseResidual) {
      check(samePhysical(reference,result)&&result.executionBackend=="cpu"&&!result.executionFallbackReason.empty()&&
            result.iterations==reference.iterations&&result.residual==reference.residual,
            "device failure or falsely claimed zero residual retries unchanged CPU arithmetic");
      if(behavior==Behavior::FalseResidual)check(result.executionFallbackReason.find("true residual")!=std::string::npos,
                                               "host certification catches a false device convergence claim");
    } else {
      noPublication(result);
      check(result.status==(behavior==Behavior::Cancelled||behavior==Behavior::CancelAtReturn?DiffusionStatus::Cancelled:DiffusionStatus::Invalid),
            "malformed device results and cancellation have distinct typed refusals without CPU retry");
    }
  }
  auto notCalled=std::make_shared<Stub>(reference,free,Behavior::Exact);input.execution=notCalled;
  const auto stopped=solveDiffusion(input,[]{return true;});noPublication(stopped);
  check(stopped.status==DiffusionStatus::Cancelled&&notCalled->calls==0,"pre-cancelled attempt does not invoke a device");
  return failures?1:0;
}
