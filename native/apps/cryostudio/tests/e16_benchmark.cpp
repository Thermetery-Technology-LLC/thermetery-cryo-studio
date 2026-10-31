// E16 eta measurement harness. Clocks and process resources belong to this app tier.
// This executable creates no window, Vulkan context or property backend.
#include "cryo/plate/adaptive_plate.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "cryo/app/plate_field_view.hpp"
#include "plate_cli_json.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <numbers>
#include <sstream>
#include <string>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#endif
using Json=nlohmann::json;
namespace ad=cryo::conduction::adaptive;
namespace {
using Clock=std::chrono::steady_clock;
double ms(Clock::time_point a,Clock::time_point b){return std::chrono::duration<double,std::milli>(b-a).count();}
std::string fnv(const std::string& bytes) {
  uint64_t hash=14695981039346656037ULL;
  for(unsigned char byte:bytes){hash^=byte;hash*=1099511628211ULL;}
  std::ostringstream out;out<<std::hex<<std::setfill('0')<<std::setw(16)<<hash;return out.str();
}
std::string fileHash(const char* path){
  std::ifstream file(path,std::ios::binary);
  if(!file)throw std::runtime_error("could not open benchmark binary for identity");
  std::string bytes(std::istreambuf_iterator<char>(file),{});
  if(file.bad() || bytes.empty())throw std::runtime_error("could not read benchmark binary for identity");
  return fnv(bytes);
}
Json resources() {
  Json result;
#ifdef _WIN32
  PROCESS_MEMORY_COUNTERS_EX memory{};memory.cb=sizeof(memory);
  if(GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),sizeof(memory))) {
    result["peakWorkingSetBytes"]=memory.PeakWorkingSetSize;
    result["workingSetBytesAtRead"]=memory.WorkingSetSize;
    result["privateBytesAtRead"]=memory.PrivateUsage;
    result["peakPagefileUsageBytes"]=memory.PeakPagefileUsage;
  }
#endif
  result["scope"]="whole process high-water counters, including fixtures/serialization; not solver-only allocations";
  return result;
}
Json environment() {
#ifdef __VERSION__
  const std::string compiler=__VERSION__;
#elif defined(_MSC_VER)
  const std::string compiler="MSVC "+std::to_string(_MSC_VER);
#else
  const std::string compiler="C++20 compiler";
#endif
  Json result={{"compiler",compiler},{"pointerBits",8*sizeof(void*)},{"cpuThreadsRequested",1}};
  for(const auto* key:{"PROCESSOR_IDENTIFIER","PROCESSOR_ARCHITECTURE","NUMBER_OF_PROCESSORS","OS","COMPUTERNAME"})
    if(const auto* value=std::getenv(key))result[key]=value;
#ifdef _WIN32
  MEMORYSTATUSEX memory{};memory.dwLength=sizeof(memory);
  if(GlobalMemoryStatusEx(&memory))result["physicalMemoryBytes"]=memory.ullTotalPhys;
#endif
  return result;
}
cryo::PlateSimInput channelBase() {
  cryo::PlateSimInput in;in.material={"Copper",390};in.hCoolant=1000;in.Tcoolant=300;
  in.wettedMode=cryo::WettedMode::InternalChannels;
  in.load.sources={{0,0,.008,.008,.2,"full-base"}};
  cryo::ChannelFlowSpec channel;in.channels=channel;
  return in;
}
cryo::PlateSimInput curvedInput(double& length) {
  auto in=channelBase();in.mesh=cryo::plate::makeBoxMesh({0,0,0},{0.016,0.016,0.016});in.load.sources[0].w=in.load.sources[0].d=0.016;
  using Point=std::array<float,3>;std::vector<std::array<Point,4>> rings;length=0;std::array<double,3> previous{};
  constexpr size_t steps=8;
  for(size_t i=0;i<=steps;++i) {
    const double t=static_cast<double>(i)/steps,x=0.002+0.012*t,y=0.008+0.0015*std::sin(std::numbers::pi*t);
    if(i)length+=std::hypot(x-previous[0],y-previous[1]);
    previous={x,y,0.008};
    rings.push_back({Point{static_cast<float>(x),static_cast<float>(y-0.001),0.007f},Point{static_cast<float>(x),static_cast<float>(y+0.001),0.007f},
      Point{static_cast<float>(x),static_cast<float>(y+0.001),0.009f},Point{static_cast<float>(x),static_cast<float>(y-0.001),0.009f}});
  }
  const auto tri=[&](const Point& a,const Point& b,const Point& c){for(const auto& p:{a,c,b})for(float value:p)in.mesh.positions.push_back(value);}; // inward cavity
  const auto quad=[&](const Point& a,const Point& b,const Point& c,const Point& d){tri(a,b,c);tri(a,c,d);};
  for(size_t i=0;i<steps;++i)for(size_t k=0;k<4;++k)quad(rings[i][k],rings[i][(k+1)%4],rings[i+1][(k+1)%4],rings[i+1][k]);
  quad(rings.front()[0],rings.front()[3],rings.front()[2],rings.front()[1]);quad(rings.back()[0],rings.back()[1],rings.back()[2],rings.back()[3]);
  in.channels->inlet=cryo::PortBox{{0.0015,0.005,0.006},{0.003,0.011,0.010}};
  in.channels->outlet=cryo::PortBox{{0.013,0.005,0.006},{0.0145,0.011,0.010}};
  return in;
}

cryo::PlateSimInput workload(const std::string& name) {
  cryo::PlateSimInput in;
  cryo::AdaptiveDiscretizationPolicy policy;policy.minCellSize=.001;policy.maxCellSize=.004;
  policy.maxCells=100000;policy.maxRefinementPasses=4;policy.temperatureTolerance=.2;
  in.material={"Copper",390,8960,385};in.Tcoolant=250;in.hCoolant=5000;
  if(name=="sample-e0") {
    in.mesh=cryo::plate::generateSamplePlate();in.wettedMode=cryo::WettedMode::InternalChannels;
    in.load.sources={{.01,.01,.04,.04,200,"die"}};
  } else if(name=="contact-assembly") {
    in.mesh=cryo::plate::makeBoxMesh({0,0,0},{.008,.008,.008});
    in.wettedMode=cryo::WettedMode::AllExceptBase;in.Tcoolant=300;in.hCoolant=1000;
    in.sourceBodies.push_back({"die",0,0,.008,.008,.004,2,cryo::PlateMaterial{"silicon",20,2000,500}});
    in.interfaces.push_back({"die","plate",100});
    policy.maxCellSize=.002;
  } else if(name=="curved-cavity") {
    double length=0;in=curvedInput(length);
    // Same authored curved cavity as the adapter candidate test. Prescribed wall h
    // isolates geometry/conduction cost; no fluid-property/marching claim is made.
    in.channels.reset();in.Tcoolant=300;in.hCoolant=1000;policy.maxCellSize=.002;
  } else throw std::runtime_error("unknown workload");
  in.voxelSize=.001;
  in.discretization=cryo::DiscretizationSpec{1,cryo::DiscretizationMode::Adaptive,policy};
  return in;
}
const char* stageName(ad::DiffusionStage stage) {
  switch(stage) {
    case ad::DiffusionStage::Validation:return "validation";
    case ad::DiffusionStage::Assembly:return "assembly";
    case ad::DiffusionStage::Setup:return "setup";
    case ad::DiffusionStage::Solve:return "solve";
    case ad::DiffusionStage::Publication:return "diffusionPublication";
    case ad::DiffusionStage::Complete:return "complete";
  }
  return "unknown";
}
class TimedCpu final:public cryo::conduction::ConductionBackend {
 public:
  std::unique_ptr<cryo::conduction::ConductionBackend> cpu=cryo::conduction::makeConductionBackend(cryo::conduction::BackendPreference::Cpu,1);
  double solveMs{0};size_t calls{0};
  cryo::conduction::ConductionSolution solve(const cryo::conduction::ConductionProblem& problem,int) override {
    const auto start=Clock::now();auto result=cpu->solve(problem,1);solveMs+=ms(start,Clock::now());++calls;return result;
  }
  const char* kind() const override{return "cpu";}
  const std::string& fallbackReason()const override{return cpu->fallbackReason();}
};
Json probes(const std::shared_ptr<const cryo::PlateSimResult>& result,const std::string& name) {
  using namespace cryo::app;
  PlateFieldIdentity identity{result->adaptive?PlateFieldMethod::Adaptive:PlateFieldMethod::Uniform,
      "benchmark-input",result->adaptive?result->adaptive->meshFingerprint:"uniform-grid","temperature","benchmark",{}, {}};
  auto view=result->adaptive?makeAdaptivePlateFieldView(result,identity).view:makeUniformPlateFieldView(result,identity).view;
  Json out=Json::array();
  std::vector<std::array<double,3>> points;
  if(name=="sample-e0")points={{.03,.03,.001},{.01,.01,.001},{.05,.05,.001}};
  else if(name=="contact-assembly")points={{.004,.004,.002},{.004,.004,-.002}};
  else points={{.008,.008,.003},{.004,.004,.003},{.012,.012,.003}};
  for(const auto& point:points){Json row={{"positionM",point}};if(view){auto s=view->probe({point,{}});row["validity"]=static_cast<int>(s.validity);if(s.temperature)row["temperatureK"]=*s.temperature;}out.push_back(row);}
  return out;
}
}
int main(int argc,char** argv) {
  try {
    const std::string name=argc>1?argv[1]:"sample-e0",method=argc>2?argv[2]:"adaptive";
    auto input=workload(name);
    const bool gpu=method=="gpu" || method=="gpu-auto";
    const bool automatic=method=="auto-default" || method=="auto-balanced" || method=="gpu-auto";
    if(automatic) {
      input.discretization->adaptive->minCellSize=method=="auto-balanced"?.0005:.00025;
      input.discretization->adaptive->maxCells=600000;
    }
    if(method=="uniform" || method=="reference") {input.discretization.reset();input.voxelSize=method=="reference"?.0005:.001;}
    else if(!automatic && !gpu && method!="adaptive" && method!="cancel" && method!="dof-budget" && method!="mesh-budget")throw std::runtime_error("unknown method");
    if(method=="mesh-budget")input.discretization->adaptive->maxCells=1;
    const auto inputJson=cryostudio::canonicalPlateInputJson(input);
    Json evidence={{"schema","e16-benchmark-1"},{"workload",name},{"method",method},
      {"input",inputJson},{"inputFnv1a64",fnv(inputJson.dump())},{"binaryFnv1a64",fileHash(argv[0])},
      {"environment",environment()},
      {"comparisonPolicy","Differences only. No equal-accuracy qualification or speedup acceptance is inferred from these runs."},
      {"executionScope",automatic?"public simulatePlate; actual outer adaptive refinement, completed levels and termination evidence":
          input.discretization?"public prepareAdaptivePlate + solveDiffusion + publishAdaptivePlate; one fixed mesh, no automatic resolution loop":"public simulatePlate; legacy Uniform, one CPU thread"}};
    const auto start=Clock::now();
    auto gpuBackend=gpu?cryo::conduction::makeConductionBackend(cryo::conduction::BackendPreference::Gpu,1):nullptr;
    auto result=std::make_shared<cryo::PlateSimResult>();
    Json times;
    if(automatic) {
      *result=cryo::plate::simulatePlate(input,std::nullopt,gpuBackend.get());
      evidence["adaptiveStageLimit"]="Only total automatic-path time is measured here; fixed-mesh stage profiles are separate runs.";
      if(result->adaptive)evidence["resources"]={{"solidLeaves",result->adaptive->cells.size()},
          {"dofs",result->adaptive->dofs},{"completedLevels",result->adaptive->levels.size()},
          {"realizedMinM",result->adaptive->minCellSize},{"realizedMaxM",result->adaptive->maxCellSize},
          {"iterationsLastLevel",result->iterations},{"residualW",result->residual}};
    } else if(input.discretization) {
      const auto preparing=Clock::now();auto prep=cryo::plate::prepareAdaptivePlate(input,*input.discretization->adaptive);
      times["prepareGeometryAndAssignments"]=ms(preparing,Clock::now());
      if(prep.ok()) {
        if(gpuBackend)prep.diffusion.execution=gpuBackend->adaptiveExecution();
        if(method=="dof-budget")prep.diffusion.limits.maxDofs=1;
        bool cancelled=false;std::vector<std::pair<ad::DiffusionStage,Clock::time_point>> stages;
        auto solved=ad::solveDiffusion(prep.diffusion,[&]{return cancelled;},[&](ad::DiffusionStage stage){stages.push_back({stage,Clock::now()});if(method=="cancel" && stage==ad::DiffusionStage::Assembly)cancelled=true;});
        for(size_t i=1;i<stages.size();++i) {
          const auto* key=stageName(stages[i-1].first);
          times[key]=(times.contains(key)?times[key].get<double>():0)+ms(stages[i-1].second,stages[i].second);
        }
        evidence["diffusionStatus"]=static_cast<int>(solved.status);
        evidence["resources"]={{"partitionLeaves",prep.partition?prep.partition->cells.size():0},
            {"solidLeaves",prep.diffusion.mesh->cells.size()},{"faces",prep.diffusion.mesh->faces.size()},
            {"estimatedDofs",prep.estimatedDofs},{"freeEquations",solved.system.rhs.size()},
            {"csrNonzeros",solved.system.values.size()},{"iterations",solved.iterations},{"residualW",solved.residual},
            {"maxDofs",prep.diffusion.limits.maxDofs},{"maxNonzeros",prep.diffusion.limits.maxNonzeros}};
        const auto publication=Clock::now();*result=cryo::plate::publishAdaptivePlate(prep,solved);
        times["platePublication"]=ms(publication,Clock::now());
      } else {if(prep.refusal)*result=*prep.refusal;}
    } else {
      TimedCpu cpu;*result=cryo::plate::simulatePlate(input,std::nullopt,&cpu);
      times["uniformBackendSolve"]=cpu.solveMs;
      evidence["uniformStageLimit"]="Other Uniform stages are not independently observable; no stage times are invented.";
      evidence["resources"]={{"solidUnknowns",std::count(result->solid.begin(),result->solid.end(),uint8_t{1})},
          {"grid",{result->grid.nx,result->grid.ny,result->grid.nz}},{"iterations",result->iterations},{"backendCalls",cpu.calls}};
    }
    times["totalSolvePath"]=ms(start,Clock::now());evidence["milliseconds"]=times;
    const auto output=cryostudio::canonicalPlateResultJson(*result);
    evidence["result"]=output;evidence["resultFnv1a64"]=fnv(output.dump());
    evidence["probes"]=probes(result,name);evidence["processMemory"]=resources();
    if(argc>3){std::ofstream file(argv[3]);file<<evidence.dump(2)<<'\n';if(!file)throw std::runtime_error("could not write evidence");}
    else std::cout<<evidence.dump(2)<<'\n';
    const bool expectedRefusal=method=="cancel"||method=="dof-budget"||method=="mesh-budget";
    if(gpu && (!result->adaptive || result->adaptive->executionBackend!="gpu"))return 3;
    return result->ok!=expectedRefusal?0:1;
  } catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 2;}
}
