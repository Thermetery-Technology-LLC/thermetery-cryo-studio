#include "cryo/plate/adaptive_plate.hpp"
#include "cryo/plate/sample.hpp"
#include <iostream>
#include <limits>
namespace {
int failures=0;void check(bool ok,const char* message){if(!ok){++failures;std::cerr<<"FAIL: "<<message<<'\n';}}
bool refused(const cryo::PlateSimResult& result){return !result.ok&&!result.adaptive&&result.T.empty()&&!result.warnings.empty()&&result.warnings[0].code=="E16_FIELD_INVALID";}
}
int main() {
  cryo::PlateSimInput input;input.mesh=cryo::plate::makeBoxMesh({0,0,0},{.008,.008,.008});
  input.material={"test",10,1000,1000};input.Tcoolant=300;input.hCoolant=1000;input.wettedMode=cryo::WettedMode::AllExceptBase;
  input.load.sources.push_back({0,0,.008,.008,1,"die",100});
  cryo::AdaptiveDiscretizationPolicy policy{.002,.004,50000,2,.2};
  input.discretization=cryo::DiscretizationSpec{1,cryo::DiscretizationMode::Adaptive,policy};
  const auto prep=cryo::plate::prepareAdaptivePlate(input,policy);check(prep.ok(),"publication fixture prepares");
  if(!prep.ok())return 1;
  const auto solved=cryo::conduction::adaptive::solveDiffusion(prep.diffusion);check(solved.ok(),"publication fixture solves");
  if(!solved.ok())return 1;
  check(cryo::plate::publishAdaptivePlate(prep,solved).ok,"normal finite publication remains accepted");
  auto hostile=prep;hostile.input.load.sources[0].contactResistance=1e308;
  check(refused(cryo::plate::publishAdaptivePlate(hostile,solved)),"finite contact resistance cannot publish overflowed junction observables");
  hostile=prep;hostile.diffusion.cellConductivity.assign(solved.cellTemperature.size(),1e308);
  check(refused(cryo::plate::publishAdaptivePlate(hostile,solved)),"finite conductivity cannot publish overflowed reconstructed heat flux");
  auto field=solved;field.traceA[0]=std::numeric_limits<double>::infinity();
  check(refused(cryo::plate::publishAdaptivePlate(prep,field)),"nonfinite trace refuses before deriving observables");
  field=solved;for(auto& value:field.cellTemperature)value=1e308;
  for(auto& value:field.traceA)value=1e308;
  for(auto& value:field.traceB)value=1e308;
  hostile=prep;hostile.input.Tcoolant=-1e308;
  check(refused(cryo::plate::publishAdaptivePlate(hostile,field)),"finite temperatures cannot publish overflowed thermal resistance");
  hostile=prep;hostile.sourcePatchAreas[0].clear();
  check(refused(cryo::plate::publishAdaptivePlate(hostile,solved)),"missing assigned footprint cannot publish NaN source mean");
  return failures?1:0;
}
