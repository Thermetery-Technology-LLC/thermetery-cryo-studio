#include "cryo/plate/adaptive_pool.hpp"
#include "cryo/plate/adaptive_plate_transient.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
using namespace cryo;
using namespace cryo::plate;
namespace {
int failures=0;
void check(bool ok,const char* message){if(!ok){++failures;std::cerr<<"FAIL: "<<message<<'\n';}}
bool near(double a,double b,double tolerance=1e-6){return std::abs(a-b)<=tolerance*std::max({1e-12,std::abs(a),std::abs(b)});}
SatTable table() {
  SatTable t;t.fluid="TESTFLUID";t.Pcrit=4e6;t.Tcrit=374;t.molarMass=.102;
  t.P={5e4,1e5,3e5,5e5};const auto values=[](double v){return std::vector<double>(4,v);};
  t.Tbubble=values(250);t.Tdew=values(250);t.hF=values(200000);t.hG=values(400000);
  t.rhoF=values(1200);t.rhoG=values(10);t.muF=values(2e-4);t.muG=values(1e-5);
  t.kF=values(.09);t.kG=values(.012);t.cpF=values(1400);t.cpG=values(900);t.sigma=values(.01);return t;
}
TriangleMesh closedPot() {
  TriangleMesh mesh;constexpr int count=4;constexpr double dx=.002;
  const auto solid=[](int x,int y,int z){return x>=0&&x<count&&y>=0&&y<count&&z>=0&&z<count&&
      (z==0||x==0||x==count-1||y==0||y==count-1);};
  for(int z=0;z<count;++z)for(int y=0;y<count;++y)for(int x=0;x<count;++x)if(solid(x,y,z)) {
    const std::array<int,3> cell{x,y,z};
    for(size_t axis=0;axis<3;++axis)for(int sign:{-1,1}) {
      auto neighbor=cell;neighbor[axis]+=sign;if(solid(neighbor[0],neighbor[1],neighbor[2]))continue;
      const size_t u=(axis+1)%3,v=(axis+2)%3;
      std::array<std::array<double,3>,4> points{};
      for(auto& point:points)for(size_t d=0;d<3;++d)point[d]=cell[d]*dx;
      for(auto& point:points)point[axis]+=(sign>0?dx:0);
      points[1][u]+=dx;points[2][u]+=dx;points[2][v]+=dx;points[3][v]+=dx;
      if(sign<0)std::swap(points[1],points[3]);
      for(int vertex:{0,1,2,0,2,3})for(double coordinate:points[static_cast<size_t>(vertex)])
        mesh.positions.push_back(static_cast<float>(coordinate));
    }
  }
  return mesh;
}
PlateSimInput input() {
  PlateSimInput in;in.mesh=makeBoxMesh({0,0,0},{.008,.008,.004});in.material={"Copper",390,8960,385};
  in.Tcoolant=250;in.hCoolant=1000;in.wettedMode=WettedMode::FloodedPool;in.floodLevel=.45;
  in.flooded=FloodedPoolSpec{"TESTFLUID",3e5,{},{}};
  in.load.sources.push_back(HeatSourceRect{.002,.002,.004,.004,1,"die"});
  DiscretizationSpec d;d.mode=DiscretizationMode::Adaptive;d.adaptive=AdaptiveDiscretizationPolicy{.001,.002,10000,2,.2};in.discretization=d;
  return in;
}
}
int main() {
  const auto source=input();const auto prep=prepareAdaptivePlate(source,*source.discretization->adaptive);
  check(prep.ok(),"flooded physical preparation resolves exterior non-base patches");
  if(!prep.ok()){std::cerr<<prep.refusal->error.value_or("prep")<<'\n';return 1;}
  const auto solved=solveAdaptivePool(prep,table());
  check(solved.ok,"prescribed-level fixed-pressure adaptive pool converges");
  if(!solved.ok){std::cerr<<solved.error<<'\n';return 1;}
  check(near(solved.state.submergedArea,.032*.0018),"submerged area clips actual physical vertical patches at liquid height");
  bool partial=false;double outward=0;
  for(size_t f=0;f<solved.preparation.diffusion.mesh->faces.size();++f) {
    const auto& face=solved.preparation.diffusion.mesh->faces[f];
    if(face.b<0)outward+=solved.solution.fluxA[f];
    if(solved.state.wetFraction[f]>0&&solved.state.wetFraction[f]<1)partial=true;
  }
  check(partial,"liquid height exercises partial wet patches rather than cell-centre classification");
  check(std::abs(outward)<1e-7,"independently summed source-inward and coolant-outward patch fluxes close");
  const auto published=publishAdaptivePool(solved.preparation,solved.solution,solved.state,solved.warnings);
  check(published.ok&&published.adaptive&&published.T.empty()&&published.Tmax>250,
        "pool publishes a physical adaptive field with reservoir-referenced observables");
  const auto production=simulatePlate(source,table());
  check(production.ok&&production.adaptive&&production.T.empty(),
        "public steady dispatch runs the physical pool closure without uniform fallback");
  const auto repeated=solveAdaptivePool(prep,table());
  check(repeated.ok&&repeated.solution.cellTemperature==solved.solution.cellTemperature&&
        repeated.state.liquidH==solved.state.liquidH,"pool closure deterministically repeats");
  TransientInput transient;transient.plate=source;
  transient.profiles.push_back({"die",PowerProfile{{{0,1},{.05,1},{.05,2},{.1,2}}}});
  TransientSpec time;time.durationS=.1;time.step.dtMaxS=.025;
  const auto frozen=runTransient(transient,time,{},table());
  check(frozen.ok&&frozen.adaptiveRun&&frozen.adaptiveRun->pool&&frozen.lastStep.adaptive,
        "fixed-mesh frozen flooded pool runs through public transient dispatch");
  if(frozen.ok) {
    for(size_t i=1;i<frozen.energyLedger.size();++i)
      check(frozen.energyLedger[i].relError<1e-5,"frozen pool transient keeps input/cooling/storage energy closure");
    const auto replay=replayAdaptivePlateTransient(frozen,static_cast<int64_t>(frozen.timeS.size()-1));
    check(replay.ok&&replay.adaptive&&replay.adaptive->cells.size()==frozen.lastStep.adaptive->cells.size(),
          "frozen flooded replay returns the actual physical adaptive field");
    if(replay.ok)for(size_t c=0;c<replay.adaptive->cells.size();++c)
      check(replay.adaptive->cells[c].temperature==frozen.lastStep.adaptive->cells[c].temperature,
            "frozen pool replay temperatures agree byte-for-byte");
  }
  auto bad=prep;bad.input.flooded->jet=FloodedJetSpec{};
  check(!solveAdaptivePool(bad,table()).ok,"unqualified jet credit explicitly refuses");
  bad=prep;bad.input.flooded->chargeInverse=FloodedChargeInverse{};
  check(!solveAdaptivePool(bad,table()).ok,"unqualified charge inverse explicitly refuses");
  check(!solveAdaptivePool(prep).ok,"missing saturation table never uses a uniform-h fallback");
  auto unavailableTransport=table();
  unavailableTransport.cpG.assign(unavailableTransport.P.size(),0);unavailableTransport.sigma.assign(unavailableTransport.P.size(),0);
  const auto noChf=solveAdaptivePool(prep,unavailableTransport);
  check(noChf.ok&&noChf.state.qCHF==0,"unconsumed unavailable vapor cp and surface tension support embedded bath tables without inventing CHF");
  auto malformed=table();malformed.P.clear();
  check(!solveAdaptivePool(prep,malformed).ok,"empty saturation grid refuses before interpolation");
  malformed=table();malformed.hF.clear();
  check(!solveAdaptivePool(prep,malformed).ok,"malformed property column refuses before interpolation");
  malformed=table();malformed.P[1]=malformed.P[0];
  check(!solveAdaptivePool(prep,malformed).ok,"nonmonotone property pressure grid refuses");
  malformed=table();malformed.rhoG[1]=-1;
  check(!solveAdaptivePool(prep,malformed).ok,"nonphysical saturation density refuses rather than merely losing its CHF diagnostic");
  malformed=table();
  for(size_t i=0;i<malformed.P.size();++i) {malformed.hG[i]=1e308;malformed.rhoG[i]=1e300;malformed.rhoF[i]=1e301;}
  check(!solveAdaptivePool(prep,malformed).ok,"finite hostile property columns cannot publish overflowed derived CHF");
  auto constrained=prep;constrained.diffusion.limits.maxDofs=1;
  const auto noMemory=solveAdaptivePool(constrained,table());
  check(!noMemory.ok&&!noMemory.warnings.empty()&&noMemory.warnings.back().code=="E16_RESOURCE_LIMIT",
        "pool preserves deterministic HMM resource failure type");
  check(!solveAdaptivePool(prep,table(),[]{return true;}).ok,"pool closure cancellation returns no claimed field");

  auto bathInput=input();bathInput.mesh=closedPot();
  bathInput.wettedMode=WettedMode::Bath;bathInput.flooded.reset();bathInput.load.sources[0].power=.1;
  BathSpec bath;bath.family=BathFamily::NaturalConvection;bath.fluid="IPA";bath.bathTemp=194.7;
  bath.poured.volumeM3=48e-9;bath.seal=PortBox{{.002,.002,.007},{.006,.006,.008}};bathInput.bath=bath;
  const auto bathPrep=prepareAdaptivePlate(bathInput,*bathInput.discretization->adaptive);
  check(bathPrep.ok(),"physical pot seal resolves cavity without a physical top wall");
  if(bathPrep.ok()) {
    const auto natural=solveAdaptivePool(bathPrep);
    check(natural.ok,"natural-convection adaptive bath solves with shared IPA/correlation sources");
    if(!natural.ok)std::cerr<<natural.error<<'\n';
    if(natural.ok) {
      check(near(natural.state.levelHeight,.005),"poured volume gives exact piecewise physical free-volume height");
      check(near(natural.state.submergedArea,64e-6),"bath wet area includes floor plus clipped walls");
      const auto result=publishAdaptivePool(natural.preparation,natural.solution,natural.state,natural.warnings);
      check(result.ok&&result.bath&&result.bath->family==BathFamily::NaturalConvection,
            "bath uses established result decoration and family warnings");
      TransientInput bathTime;bathTime.plate=bathInput;
      TransientSpec bathSpec;bathSpec.durationS=.05;bathSpec.step.dtMaxS=.025;
      const auto bathMarch=runTransient(bathTime,bathSpec);
      check(bathMarch.ok&&bathMarch.lastStep.bath&&bathMarch.lastStep.adaptive,
            "natural bath frozen seed remains a real bath-decorated transient field");
      if(bathMarch.ok) {
        const auto frame=replayAdaptivePlateTransient(bathMarch,2);
        check(frame.ok&&frame.bath&&frame.adaptive&&frame.Tmax==bathMarch.lastStep.Tmax,
              "frozen bath replay retains field and reservoir diagnostics");
      }
    }
    auto nucleate=bathPrep;nucleate.input.bath->family=BathFamily::NucleatePool;
    nucleate.input.bath->fluid="TESTFLUID";nucleate.input.bath->pressure=3e5;
    const auto boiled=solveAdaptivePool(nucleate,table());
    check(boiled.ok,"nucleate bath shares the actual Cooper/CHF property closure");
    if(boiled.ok) {
      const auto result=publishAdaptivePool(boiled.preparation,boiled.solution,boiled.state,boiled.warnings);
      check(result.ok&&result.bath&&result.bath->boiloffKgS&&
            near(*result.bath->boiloffKgS,.1/200000),
            "nucleate bath boiloff is anchored to independently integrated physical pool duty");
    }
    auto overflowInventory=bathPrep;overflowInventory.input.bath->poured.volumeM3=1e308;
    check(!solveAdaptivePool(overflowInventory).ok,"finite bath volume cannot overflow published inventory mass");
    auto nearRim=bathPrep;nearRim.input.bath->poured.volumeM3=88e-9;
    const auto fullInventory=solveAdaptivePool(nearRim);
    check(fullInventory.ok&&near(fullInventory.state.levelHeight,.0075),
          "logical seal retains actual below-rim cavity volume rather than removing a cap slab");
    auto tooCold=bathPrep;tooCold.input.bath->family=BathFamily::NucleatePool;
    tooCold.input.bath->fluid="Nitrogen";tooCold.input.bath->pressure=100;
    check(!solveAdaptivePool(tooCold,table()).ok,"bath fluid pressure floor refuses before closure");
    auto invalidLoop=bathPrep;invalidLoop.input.bath->loop=static_cast<BathLoop>(99);
    check(!solveAdaptivePool(invalidLoop).ok,"unknown typed bath loop never silently executes the open-loop model");
    auto empty=bathPrep;empty.input.bath->poured.volumeM3=0;
    check(!solveAdaptivePool(empty).ok,"empty cavity inventory never invents a coolant level");
  } else std::cerr<<bathPrep.refusal->error.value_or("bath prep")<<'\n';
  // Actual shipped dry-ice geometry and fractional rim collar: flat-surface optimization
  // must not leave a coarse mouth cell connected to exterior padding.
  auto shipped=input();shipped.mesh=generateBathPotMesh(.06,.06,.016,.006,.006);
  shipped.material={"Copper",390,8960,385};shipped.wettedMode=WettedMode::Bath;shipped.flooded.reset();
  shipped.load.sources={HeatSourceRect{.02,.02,.02,.02,30,"die"}};
  BathSpec ipa;ipa.family=BathFamily::NaturalConvection;ipa.fluid="IPA";ipa.bathTemp=194.7;
  ipa.poured.volumeM3=15e-6;ipa.seal=PortBox{{.006,.006,.0145},{.054,.054,.042}};shipped.bath=ipa;
  shipped.discretization->adaptive=AdaptiveDiscretizationPolicy{.002,.004,50000,4,.2};
  for(const auto family:{BathFamily::NaturalConvection,BathFamily::NucleatePool}) {
    auto coarse=shipped;coarse.bath->family=family;
    if(family==BathFamily::NucleatePool){coarse.bath->fluid="TESTFLUID";coarse.bath->pressure=3e5;}
    coarse.discretization->adaptive->minCellSize=.004;
    const auto unresolved=prepareAdaptivePlate(coarse,*coarse.discretization->adaptive);
    check(!unresolved.ok()&&unresolved.refusal&&!unresolved.refusal->warnings.empty()&&
          unresolved.refusal->warnings[0].code=="E16_GEOMETRY_UNRESOLVED",
          "coarse unresolved logical seal cannot claim ready for natural or nucleate bath");
    const auto noField=simulatePlate(coarse,table());
    check(!noField.ok&&!noField.adaptive,"coarse rim-only bath classification cannot publish a false physical field");
  }
  const auto shippedPrep=prepareAdaptivePlate(shipped,*shipped.discretization->adaptive);
  check(shippedPrep.ok(),"actual dry-ice pot with clipped physical seal collar prepares");
  if(shippedPrep.ok()) {
    double capacity=0;
    for(size_t c=0;c<shippedPrep.partition->cells.size();++c)
      if(!shippedPrep.solid[c]&&!shippedPrep.exteriorVoid[c])capacity+=shippedPrep.partition->cells[c].volume;
    check(near(capacity,.048*.048*.010),"physical seal retains the entire authored cavity rather than a thin rim-only component");
    std::vector<AdaptivePoolIteration> history;
    const auto physical=solveAdaptivePool(shippedPrep,{}, {},[&](const auto& row){history.push_back(row);});
    check(physical.ok&&physical.state.closureConverged&&near(physical.state.levelHeight,.006+15e-6/(.048*.048)),
          "actual shipped dry-ice natural bath resolves strict floor and physical poured level");
    check(!history.empty()&&history.size()<=24&&history.back().wallResidualK<.05&&history.back().relativeDutyChange<.01,
          "natural bath additional bounded iterations meet unchanged wall and duty tolerances");
    if(physical.ok) {
      const auto audited=publishAdaptivePool(physical.preparation,physical.solution,physical.state,physical.warnings);
      bool correctCap=false;if(audited.provenance)for(const auto& audit:audited.provenance->audits)
        if(audit.level==AuditLevel::OuterCHT)correctCap=audit.cap==24&&audit.converged;
      check(correctCap,"natural bath publishes actual fixed24cap and converged OuterCHT audit");
    }
  }
  return failures?1:0;
}
