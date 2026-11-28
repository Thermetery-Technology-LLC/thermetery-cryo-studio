#include "cryo/plate/adaptive_rebind.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/thin_features.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <vector>
using namespace cryo;using namespace cryo::plate;
namespace {int failures=0;void check(bool ok,const char* message){if(!ok){++failures;std::cerr<<"FAIL: "<<message<<'\n';}}
// Spec 2C acceptance test 5, case (a) of test 4: a 4 x 4 x 3 mm base with a 0.4 mm fin
// (x 1.8-2.2 mm, z 3-5 mm) at minCellSize = maxCellSize = 1 mm, where the fin straddles a leaf face.
TriangleMesh straddlingFin() {
  const double a=.0018,b=.0022,w=.004,h=.003,top=.005;
  const std::vector<std::array<double,2>> profile{{0,0},{a,0},{b,0},{w,0},{w,h},{b,h},{b,top},{a,top},{a,h},{0,h}};
  const std::vector<std::array<double,4>> caps{{0,0,a,h},{a,0,b,h},{b,0,w,h},{a,h,b,top}};
  std::vector<std::array<double,3>> v;
  const auto quad=[&](const std::array<double,3>& p0,const std::array<double,3>& p1,
                      const std::array<double,3>& p2,const std::array<double,3>& p3) {
    for(const auto* q:{&p0,&p1,&p2,&p0,&p2,&p3})v.push_back(*q);
  };
  for(size_t i=0;i<profile.size();++i) {
    const auto& p=profile[i];const auto& q=profile[(i+1)%profile.size()];
    quad({p[0],0,p[1]},{p[0],w,p[1]},{q[0],w,q[1]},{q[0],0,q[1]});
  }
  for(const auto& r:caps) {
    quad({r[0],0,r[1]},{r[2],0,r[1]},{r[2],0,r[3]},{r[0],0,r[3]});
    quad({r[0],w,r[1]},{r[0],w,r[3]},{r[2],w,r[3]},{r[2],w,r[1]});
  }
  TriangleMesh m;for(const auto& p:v)for(double x:p)m.positions.push_back(static_cast<float>(x));
  return m;
}
size_t countCode(const std::vector<SimWarning>& warnings,const char* code) {
  return static_cast<size_t>(std::count_if(warnings.begin(),warnings.end(),[&](const SimWarning& w){return w.code==code;}));
}
void reboundThinFeature() {
  PlateSimInput input;input.mesh=straddlingFin();input.material={"Copper",390,8960,385};
  input.Tcoolant=300;input.hCoolant=1000;input.wettedMode=WettedMode::AllExceptBase;
  input.load.sources.push_back(HeatSourceRect{0,0,.004,.004,1,"die"});
  DiscretizationSpec method;method.mode=DiscretizationMode::Adaptive;
  method.adaptive=AdaptiveDiscretizationPolicy{.001,.001,200000,2,.2};input.discretization=method;
  const auto prepared=prepareAdaptivePlate(input,*method.adaptive);
  check(prepared.ok() && countCode(prepared.thinWarnings,kThinFeatureLostCode)==1,"2C: the straddling fin prepares with one THIN_FEATURE_LOST");
  if(!prepared.ok())return;
  auto operating=input;operating.load.sources[0].power=5;operating.Tcoolant=290;
  const auto rebound=rebindAdaptivePlate(prepared,operating);
  const auto same=[](const std::vector<SimWarning>& a,const std::vector<SimWarning>& b) {
    return std::equal(a.begin(),a.end(),b.begin(),b.end(),[](const SimWarning& x,const SimWarning& y){
      return x.code==y.code && x.severity==y.severity && x.message==y.message;});
  };
  check(rebound.ok() && same(rebound.thinWarnings,prepared.thinWarnings),"2C: rebinding keeps the preparation's thin warnings (no new measurement)");
  if(!rebound.ok())return;
  const auto published=publishAdaptivePlate(rebound,conduction::adaptive::solveDiffusion(rebound.diffusion));
  check(published.ok && countCode(published.warnings,kThinFeatureLostCode)==1 &&
        countCode(published.warnings,kThinFeatureUnresolvedCode)==0,"2C: the rebound publish carries THIN_FEATURE_LOST once");
}
}
int main() {
  reboundThinFeature();
  PlateSimInput input;input.mesh=makeBoxMesh({0,0,0},{.008,.008,.004});input.material={"Copper",390,8960,385};
  input.Tcoolant=280;input.hCoolant=1000;input.wettedMode=WettedMode::AllExceptBase;
  input.load.sources.push_back(HeatSourceRect{.002,.002,.004,.004,1,"die"});
  DiscretizationSpec method;method.mode=DiscretizationMode::Adaptive;
  method.adaptive=AdaptiveDiscretizationPolicy{.001,.004,6000,2,.2};input.discretization=method;
  const auto prepared=prepareAdaptivePlate(input,*method.adaptive);check(prepared.ok(),"fixed authored model prepares");
  check(prepared.thinWarnings.empty(),"2C: the 8 mm box has no thin warning");
  if(!prepared.ok())return 1;
  auto operating=input;operating.load.sources[0].power=7;operating.Tcoolant=285;operating.hCoolant=2000;
  check(canRebindAdaptivePlate(input,operating),"powers and coolant state are structural-compatible");
  const auto rebound=rebindAdaptivePlate(prepared,operating);
  check(rebound.ok()&&rebound.diffusion.mesh==prepared.diffusion.mesh&&rebound.geometryField==prepared.geometryField&&
        rebound.partition==prepared.partition&&rebound.owner==prepared.owner&&rebound.diffusion.cellConductivity==prepared.diffusion.cellConductivity,
        "runtime cache shares only immutable mesh/geometry and preserves ownership/operator material");
  double power=0;for(const auto& bc:rebound.diffusion.boundary)
    if(bc.kind==conduction::adaptive::DiffusionBoundaryKind::Neumann)power+=bc.power;
  check(std::abs(power-7)<1e-12&&rebound.appliedPower==7,"actual prepared patch areas conservatively rebind full source watts");
  check(prepared.appliedPower==1&&prepared.input.Tcoolant==280,"original cached preparation remains immutable");
  const auto solution=conduction::adaptive::solveDiffusion(rebound.diffusion);
  check(solution.ok(),"rebound physical problem solves without geometry preparation");
  auto changed=operating;changed.mesh.positions[0]+=.001f;
  check(!canRebindAdaptivePlate(input,changed)&&!rebindAdaptivePlate(prepared,changed).ok(),"changed geometry refuses");
  changed=operating;changed.material.k=400;check(!rebindAdaptivePlate(prepared,changed).ok(),"changed material refuses");
  changed=operating;changed.load.sources[0].x+=.001;check(!rebindAdaptivePlate(prepared,changed).ok(),"changed physical source footprint refuses");
  changed=operating;changed.load.sources[0].contactResistance=1;check(!rebindAdaptivePlate(prepared,changed).ok(),"changed contact decoration refuses");
  changed=operating;changed.load.sources[0].label="renamed";check(!rebindAdaptivePlate(prepared,changed).ok(),"changed authored source identity refuses");
  auto channel=input;channel.channels=ChannelFlowSpec{};auto flow=channel;
  flow.channels->mdotTotal=.1;flow.channels->inletPressure=3e5;flow.channels->inletEnthalpy=2e5;flow.channels->refrigerant="R290";
  check(canRebindAdaptivePlate(channel,flow),"channel fluid/flow operating states retain physical port geometry");
  flow.channels->inlet=PortBox{{1,0,0},{2,1,1}};
  check(!canRebindAdaptivePlate(channel,flow),"changed physical port footprint refuses cache reuse");
  return failures?1:0;
}
