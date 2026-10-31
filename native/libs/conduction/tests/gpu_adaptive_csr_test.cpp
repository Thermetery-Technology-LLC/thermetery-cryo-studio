#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "cryo/adaptive_gpu.hpp"
#include "cryo/adaptive_transient.hpp"
#include "vk/context.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numeric>
#ifdef _WIN32
#include <windows.h>
#endif
namespace ad=cryo::conduction::adaptive;
namespace {
int failures=0;
void check(bool ok,const char* text){if(!ok){++failures;std::cerr<<"FAIL: "<<text<<'\n';}}
ad::DiffusionCsr matrix() {
  ad::DiffusionCsr m;constexpr size_t n=257;std::vector<double> exact(n);
  for(size_t i=0;i<n;++i)exact[i]=2+std::sin(static_cast<double>(i)*.07);
  m.rowOffsets.push_back(0);
  for(size_t i=0;i<n;++i) {
    if(i){m.columns.push_back(i-1);m.values.push_back(-1);}
    m.columns.push_back(i);m.values.push_back(2.1);
    if(i+1<n){m.columns.push_back(i+1);m.values.push_back(-1);}
    m.rowOffsets.push_back(m.values.size());m.rhs.push_back(2.1*exact[i]-(i?exact[i-1]:0)-(i+1<n?exact[i+1]:0));
  }
  return m;
}
std::vector<char> bytes(const std::filesystem::path& p){std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
int child(const char* executable,const std::filesystem::path& output) {
#ifdef _WIN32
  const auto exe=std::filesystem::path(executable).wstring();
  std::wstring command=L"\""+exe+L"\" --emit \""+output.wstring()+L"\"";
  STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION process{};
  if(!CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&process))return -1;
  WaitForSingleObject(process.hProcess,INFINITE);DWORD code=1;GetExitCodeProcess(process.hProcess,&code);
  CloseHandle(process.hThread);CloseHandle(process.hProcess);return static_cast<int>(code);
#else
  const std::string command="\""+std::string(executable)+"\" --emit \""+output.string()+"\"";
  return std::system(command.c_str());
#endif
}
ad::DiffusionInput physical() {
  ad::DiffusionInput input;const auto built=ad::buildMesh({{{0,0,0},{1,1,1}},.25,.25,10000,{}});
  input.mesh=std::make_shared<const ad::Mesh>(built.mesh);const size_t n=input.mesh->cells.size();
  input.cellPower.assign(n,.1);input.cellConductivity.resize(n);input.cellCapacity=std::vector<double>(n);
  input.previousCellTemperature=std::vector<double>(n,7);input.dt=.05;
  for(size_t c=0;c<n;++c){input.cellConductivity[c]=input.mesh->cells[c].bounds.min[0]<.5?2:5;input.cellCapacity->at(c)=input.mesh->cells[c].volume;}
  input.boundary.resize(input.mesh->faces.size());input.contactResistance.assign(input.mesh->faces.size(),0);
  for(size_t f=0;f<input.mesh->faces.size();++f) {
    const auto& face=input.mesh->faces[f];
    if(face.b<0&&face.axis==0)input.boundary[f]=face.direction<0?
        ad::DiffusionBoundary{ad::DiffusionBoundaryKind::Dirichlet,10,0}:
        ad::DiffusionBoundary{ad::DiffusionBoundaryKind::Robin,20,5};
    if(face.b>=0&&face.axis==0&&face.center[0]==.5)input.contactResistance[f]=.01;
  }
  return input;
}
}
int main(int argc,char** argv) {
  std::string reason;const auto device=cryo::conduction::vk::CgContext::create(reason);
  if(!device){std::cout<<"SKIP: "<<reason<<'\n';return 125;}
  auto gpu=ad::makeAdaptiveGpuExecutionBackend();auto m=matrix();ad::DiffusionLimits limits;
  limits.maxIterations=2000;const double target=1e-9;
  const auto first=gpu->solve(m,limits,target,{});
  check(first.status==ad::DiffusionStatus::Complete&&!first.deviceName.empty(),"real GPU CSR/Jacobi solve completes without CPU fallback");
  if(first.status!=ad::DiffusionStatus::Complete){std::cerr<<first.message<<'\n';return 1;}
  double worst=0;
  for(size_t i=0;i<first.freeTemperature.size();++i)worst=std::max(worst,std::abs(first.freeTemperature[i]-(2+std::sin(static_cast<double>(i)*.07))));
  check(worst<1e-7&&first.residual<=target,"manufactured SPD solution and independently audited true residual meet targets");
  const auto repeated=gpu->solve(m,limits,target,{});
  check(first.freeTemperature==repeated.freeTemperature&&first.iterations==repeated.iterations&&first.residual==repeated.residual,
        "repeated device solve is byte deterministic with reusable buffers");
  if(argc==3&&std::string(argv[1])=="--emit") {
    std::ofstream out(argv[2],std::ios::binary);out.write(reinterpret_cast<const char*>(first.freeTemperature.data()),static_cast<std::streamsize>(first.freeTemperature.size()*sizeof(double)));
    return out&&failures==0?0:1;
  }
  const auto path=std::filesystem::temp_directory_path()/"cryo-adaptive-csr-device-replay.bin";
  check(child(argv[0],path)==0,"fresh process executes actual GPU CSR solve");
  const auto saved=bytes(path);check(saved.size()==first.freeTemperature.size()*sizeof(double)&&
      std::memcmp(saved.data(),first.freeTemperature.data(),saved.size())==0,"fresh-process device temperatures match exact bytes");
  std::error_code ignored;std::filesystem::remove(path,ignored);
  auto changed=m;for(double& value:changed.values)value*=2;
  for(double& value:changed.rhs)value*=2;
  const auto rebound=gpu->solve(changed,limits,target,{});
  check(rebound.status==ad::DiffusionStatus::Complete,"same-size changed CSR coefficients/RHS are uploaded instead of stale arena data");
  const auto restored=gpu->solve(m,limits,target,{});check(restored.freeTemperature==first.freeTemperature,"original CSR restores original exact device bytes");
  auto invalid=m;invalid.values[0]=0;
  check(gpu->solve(invalid,limits,target,{}).status==ad::DiffusionStatus::Invalid,"nonpositive Jacobi diagonal refuses");
  invalid=m;invalid.values[1]*=2;
  check(gpu->solve(invalid,limits,target,{}).status==ad::DiffusionStatus::Invalid,"asymmetric CSR refuses");
  auto small=limits;small.maxNonzeros=1;
  check(gpu->solve(m,small,target,{}).status==ad::DiffusionStatus::BudgetExceeded,"explicit nonzero resource admission refuses before allocation");
  check(gpu->solve(m,limits,target,[]{return true;}).status==ad::DiffusionStatus::Cancelled,"pre-cancelled GPU job refuses");
  size_t polls=0;const auto cancelled=gpu->solve(m,limits,target,[&]{return ++polls>=m.rhs.size()+4;});
  check(cancelled.status==ad::DiffusionStatus::Cancelled&&cancelled.freeTemperature.empty()&&cancelled.iterations==10,
        "cooperative cancellation after an actual fixed10 GPU chunk publishes no partial field");
  check(gpu->solve(m,limits,target,{}).freeTemperature==first.freeTemperature,"cancelled/resource-refused work cannot poison a later GPU job");
  {
    // Caller-owned valid diagonal CSR fits 32-bit indices but exceeds the GPU's
    // complete working-buffer budget. Refuse before a host diagonal or device context.
    ad::DiffusionCsr large;constexpr size_t n=4500000;
    large.rhs.assign(n,0);large.values.assign(n,1);large.columns.resize(n);large.rowOffsets.resize(n+1);
    std::iota(large.columns.begin(),large.columns.end(),size_t{0});
    std::iota(large.rowOffsets.begin(),large.rowOffsets.end(),size_t{0});
    auto wide=limits;wide.maxDofs=n;wide.maxNonzeros=n;
    const auto admitted=ad::makeAdaptiveGpuExecutionBackend()->solve(large,wide,target,{});
    check(admitted.status==ad::DiffusionStatus::AllocationFailed&&admitted.freeTemperature.empty()&&admitted.deviceName.empty(),
          "oversized working-buffer request refuses before diagonal allocation or Vulkan context creation");
  }
  ad::DiffusionCsr tiny;tiny.rowOffsets={0,1};tiny.columns={0};tiny.values={1};tiny.rhs={1e-200};
  const auto underflow=gpu->solve(tiny,limits,1e-210,{});
  check(underflow.status==ad::DiffusionStatus::NotConverged&&underflow.freeTemperature.empty()&&underflow.iterations==0&&underflow.residual==1e-200,
        "squared device reduction underflow cannot manufacture zero host residual or consume restart budget");
  ad::DiffusionCsr indefinite;indefinite.rowOffsets={0,2,4};indefinite.columns={0,1,0,1};indefinite.values={1,2,2,1};indefinite.rhs={1,-1};
  check(gpu->solve(indefinite,limits,target,{}).status==ad::DiffusionStatus::NotConverged,"symmetric indefinite matrix loses positive curvature and cannot claim success");
  auto input=physical();const auto cpu=ad::solveDiffusion(input);input.execution=gpu;const auto field=ad::solveDiffusion(input);
  check(cpu.ok()&&field.ok()&&field.executionBackend=="gpu"&&field.executionFallbackReason.empty(),"physical HMM material/contact/source/mass uses GPU CSR executor");
  if(cpu.ok()&&field.ok()) {
    double error=0;for(size_t c=0;c<cpu.cellTemperature.size();++c)error=std::max(error,std::abs(cpu.cellTemperature[c]-field.cellTemperature[c]));
    check(error<1e-7,"physical GPU field agrees with CPU to1e-7 K");
  }
  ad::DiffusionTransientInput march;march.base=input;march.cellCapacity=*input.cellCapacity;
  march.base.cellCapacity.reset();march.base.dt.reset();march.base.previousCellTemperature.reset();
  march.initialCellTemperature=std::vector<double>(march.cellCapacity.size(),7);march.steps.assign(3,ad::DiffusionTimeStep{.1,{},{}});march.keyframeEvery=2;
  const auto transient=ad::runDiffusionTransient(march);const auto replay=ad::replayDiffusionTransient(transient,3);
  check(transient.ok()&&transient.lastStep&&transient.lastStep->executionBackend=="gpu"&&replay.field&&replay.field->executionBackend=="gpu"&&
        replay.cellTemperature==transient.lastStep->cellTemperature,"GPU fixed-mesh transient and exact replay retain executor and device bytes");
  std::cout<<"device="<<first.deviceName<<" iterations="<<first.iterations<<" residual="<<first.residual<<" maxError="<<worst<<'\n';
  return failures?1:0;
}
