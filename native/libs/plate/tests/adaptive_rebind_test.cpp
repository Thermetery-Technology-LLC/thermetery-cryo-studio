#include "cryo/plate/adaptive_rebind.hpp"
#include "cryo/plate/sample.hpp"
#include <cmath>
#include <iostream>
using namespace cryo;using namespace cryo::plate;
namespace {int failures=0;void check(bool ok,const char* message){if(!ok){++failures;std::cerr<<"FAIL: "<<message<<'\n';}}}
int main() {
  PlateSimInput input;input.mesh=makeBoxMesh({0,0,0},{.008,.008,.004});input.material={"Copper",390,8960,385};
  input.Tcoolant=280;input.hCoolant=1000;input.wettedMode=WettedMode::AllExceptBase;
  input.load.sources.push_back(HeatSourceRect{.002,.002,.004,.004,1,"die"});
  DiscretizationSpec method;method.mode=DiscretizationMode::Adaptive;
  method.adaptive=AdaptiveDiscretizationPolicy{.001,.004,6000,2,.2};input.discretization=method;
  const auto prepared=prepareAdaptivePlate(input,*method.adaptive);check(prepared.ok(),"fixed authored model prepares");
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
