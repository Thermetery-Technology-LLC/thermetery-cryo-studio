#include "cryo/plate/adaptive_plate.hpp"
#include "cryo/plate/adaptive_resolution.hpp"
#include "cryo/plate/adaptive_pool.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "cryo/plate/stl.hpp"
#include "cryo/plate/thin_features.hpp"
#include <algorithm>
#include <array>
#include <memory>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <numeric>
#include <numbers>
#include <new>
#include <string>
#include <tuple>
#include <utility>
namespace {
void check(bool b,const char* m){if(!b){std::cerr<<m<<'\n';std::exit(1);}}
void close(double a,double b,double eps,const char* m){if(std::abs(a-b)>eps){std::cerr<<m<<": "<<a<<" vs "<<b<<'\n';std::exit(1);}}
cryo::PlateSimInput fixture() {
  cryo::PlateSimInput p;
  cryo::AdaptiveDiscretizationPolicy policy;
  policy.minCellSize=.002;policy.maxCellSize=.004;policy.maxCells=50000;policy.maxRefinementPasses=2;
  p.discretization=cryo::DiscretizationSpec{1,cryo::DiscretizationMode::Adaptive,policy};
  p.mesh=cryo::plate::makeBoxMesh({0,0,0},{.008,.008,.008});
  p.voxelSize=.003;p.material={"test",10,1000,1000};
  p.wettedMode=cryo::WettedMode::AllExceptBase;p.hCoolant=1000;p.Tcoolant=300;
  p.load.sources.push_back({0,0,.008,.008,1,"die",100});
  return p;
}
void resolutionEvidence() {
  const auto level=[](const char* mesh,double temperature,double area) {
    cryo::AdaptiveResolutionLevel l;l.meshFingerprint=mesh;l.topologyIdentity="solid:1;cavity:0";
    l.wettedArea=area;l.temperatures={{"source:die.mean",temperature},{"probe:physical",temperature+1}};
    return l;
  };
  const std::vector<cryo::AdaptiveResolutionLevel> stable{
    level("mesh0",300,1),level("mesh1",300.008,1.004),level("mesh2",300.012,1.006)};
  const auto assess=[](const auto& observations){return cryo::plate::assessAdaptiveResolution(observations,.01);};
  auto valid=assess(stable);
  check(valid.targetMet && valid.temperatureChange,"three distinct stable physical-observable levels establish empirical target");
  close(*valid.temperatureChange,.004,1e-12,"reported change uses actual physical observables");
  auto changed=stable;changed.resize(2);
  check(!assess(changed).targetMet,"two levels cannot establish resolution target");
  changed=stable;changed[2].meshFingerprint=changed[0].meshFingerprint;
  check(!assess(changed).targetMet,"return to an older mesh is not three distinct refinement levels");
  changed=stable;changed[2].meshFingerprint=changed[1].meshFingerprint;
  check(!assess(changed).targetMet,"repeated final mesh cannot manufacture refinement evidence");
  for(size_t i=0;i<3;++i) {
    changed=stable;changed[i].meshFingerprint.clear();
    check(!assess(changed).targetMet,"every compared mesh must have an identity");
    changed=stable;changed[i].topologyIdentity="solid:1;cavity:1";
    check(!assess(changed).targetMet,"topology must agree across both recent comparisons");
    changed=stable;changed[i].temperatures[0].first="different physical source";
    check(!assess(changed).targetMet,"physical observable IDs must agree across all three levels");
    changed=stable;changed[i].temperatures[0].first.clear();
    check(!assess(changed).targetMet,"empty observable IDs refuse evidence");
    changed=stable;changed[i].temperatures[1].first=changed[i].temperatures[0].first;
    check(!assess(changed).targetMet,"duplicate observable IDs refuse evidence");
    changed=stable;changed[i].temperatures[0].second=std::numeric_limits<double>::quiet_NaN();
    check(!assess(changed).targetMet,"nonfinite temperature cannot establish evidence");
  }
  changed=stable;changed[2].temperatures[0].second=300.004;
  check(!assess(changed).targetMet,"subtolerance temperature oscillation must not establish target");
  // E17 1D.8 ([F] ruling 51): the trend test's tie band is max(1e-8, 0.01*tolerance). A reversal
  // with one leg under 1% of the target (0.01 K here, so 1e-4 K) and both legs under the target
  // is a converged tie and meets it; one whose two legs both just exceed 1% still oscillates.
  changed=stable;changed[2].temperatures[0].second=300.008-5e-5;
  {
    const auto tie=assess(changed);
    check(tie.targetMet,"a reversal whose last leg is under 1% of the target meets it");
    close(*tie.temperatureChange,.004,1e-12,"a tied reversal still reports the largest observed change");
  }
  changed=stable;changed[1].temperatures[0].second=300+5e-5;changed[2].temperatures[0].second=300+5e-5-.009;
  check(assess(changed).targetMet,"a reversal whose first leg is under 1% of the target meets it");
  changed=stable;changed[1].temperatures[0].second=300+1.1e-4;changed[2].temperatures[0].second=300;
  check(!assess(changed).targetMet && assess(changed).reason=="Physical temperature observables are oscillating",
        "a reversal with both legs just over 1% of the target still oscillates");
  changed=stable;changed[1].temperatures[0].second=300+.0098;changed[2].temperatures[0].second=300+.0098-.0002;
  check(!assess(changed).targetMet,"a reversal with both legs over 1% of the target still oscillates");
  changed=stable;changed[0].temperatures[0].second=299.9;
  check(!assess(changed).targetMet,"older large temperature change cannot be hidden by latest small change");
  changed=stable;changed[2].wettedArea=1.002;
  check(!assess(changed).targetMet,"sub-one-percent exchange-area oscillation refuses target");
  changed=stable;changed[0].wettedArea=.9;
  check(!assess(changed).targetMet,"area stability is required across both comparisons");
  changed=stable;changed[2].wettedArea=-1;
  check(!assess(changed).targetMet,"negative exchange area refuses target");
  check(!cryo::plate::assessAdaptiveResolution(stable,0).targetMet,"invalid numerical target refuses evidence");
}
void retainedPhysicalTargets() {
  auto input=fixture();auto& policy=*input.discretization->adaptive;
  policy.minCellSize=.0005;policy.maxRefinementPasses=1;policy.temperatureTolerance=1e-8;
  input.load.sources={{.002,.002,.004,.004,10,"localized",0}};
  const auto earlier=cryo::plate::simulatePlate(input,std::nullopt);
  check(earlier.ok && earlier.adaptive && earlier.adaptive->levels.size()>=2,"earlier localized refinement has complete levels");
  policy.maxRefinementPasses=3;
  const auto later=cryo::plate::simulatePlate(input,std::nullopt);
  check(later.ok && later.adaptive && later.adaptive->meshFingerprint!=earlier.adaptive->meshFingerprint,
        "later localized refinement produces a distinct completed field");
  for(size_t i=1;i<later.adaptive->levels.size();++i)
    check(later.adaptive->levels[i].markedCells>=later.adaptive->levels[i-1].markedCells,
          "physical refinement request history is monotonic across passes");
  const auto& before=earlier.adaptive->cells;
  std::vector<double> activity(before.size(),0);
  for(const auto& face:earlier.adaptive->patches)if(face.b>=0) {
    const size_t a=face.a,b=static_cast<size_t>(face.b);
    if(before[a].bodyId!=before[b].bodyId)continue;
    double jump=0;
    for(size_t d=0;d<3;++d)jump=std::hypot(jump,(*before[a].heatFlux)[d]/input.material.k-(*before[b].heatFlux)[d]/input.material.k);
    for(size_t c:{a,b}) {
      double width=0;for(size_t d=0;d<3;++d)width=std::max(width,before[c].max[d]-before[c].min[d]);
      activity[c]=std::max(activity[c],jump*width);
    }
  }
  size_t checked=0;
  for(size_t c=0;c<before.size();++c)if(activity[c]>policy.markingFraction.value_or(1.0)*policy.temperatureTolerance) {
    double width=0;for(size_t d=0;d<3;++d)width=std::max(width,before[c].max[d]-before[c].min[d]);
    const double target=std::max(policy.minCellSize,width*.5);if(!(target<width))continue;
    ++checked;
    for(const auto& cell:later.adaptive->cells) {
      bool overlap=true;double realized=0;
      for(size_t d=0;d<3;++d) {
        overlap=overlap && std::min(before[c].max[d],cell.max[d])-std::max(before[c].min[d],cell.min[d])>1e-14;
        realized=std::max(realized,cell.max[d]-cell.min[d]);
      }
      if(overlap)check(realized<=target*(1+1e-10),"later leaves retain earlier physical-box maximum-size requests");
    }
  }
  check(checked>0,"retained-target regression exercises nonzero physical activity requests");
}
// E17 1D.8 ([F] ruling 51): a cell is marked when its indicator exceeds
// markingFraction*temperatureTolerance (absent means 1), and the levels are still assessed
// against temperatureTolerance. The tolerance is chosen from the first level's largest indicator
// so that marking at the whole tolerance marks nothing and marking at half of it marks cells.
void markingFractionThreshold() {
  auto input=fixture();auto& policy=*input.discretization->adaptive;
  policy.minCellSize=.0005;policy.maxRefinementPasses=3;
  input.load.sources={{.002,.002,.004,.004,10,"localized",0}};
  policy.temperatureTolerance=1e9;
  const auto probe=cryo::plate::simulatePlate(input,std::nullopt);
  check(probe.ok && probe.adaptive && !probe.adaptive->levels.empty() && probe.adaptive->levels.front().maxIndicator>0,
        "marking-fraction fixture has physical activity");
  const double peak=probe.adaptive->levels.front().maxIndicator;
  const double tolerance=1.5*peak;
  policy.temperatureTolerance=tolerance;
  const auto whole=cryo::plate::simulatePlate(input,std::nullopt);
  check(whole.ok && whole.adaptive && whole.adaptive->levels.front().markedCells==0,
        "with the key absent the tolerance is the marking threshold: nothing above it, nothing marked");
  policy.markingFraction=.5;
  const auto half=cryo::plate::simulatePlate(input,std::nullopt);
  check(half.ok && half.adaptive && half.adaptive->levels.front().maxIndicator==peak &&
        half.adaptive->levels.front().markedCells>0,
        "markingFraction 0.5 marks the cells above half the tolerance");
  check(half.adaptive->levels.size()>1 &&
        half.adaptive->levels[1].meshFingerprint!=(whole.adaptive->levels.size()>1?whole.adaptive->levels[1].meshFingerprint:std::string()),
        "the marked cells refine the next level");
  // Marking at 0.5 of T is marking at a tolerance of 0.5 T with the key absent ...
  policy.markingFraction.reset();policy.temperatureTolerance=.5*tolerance;
  const auto equivalent=cryo::plate::simulatePlate(input,std::nullopt);
  check(equivalent.ok && equivalent.adaptive,"equivalent marking run completes");
  const size_t common=std::min(half.adaptive->levels.size(),equivalent.adaptive->levels.size());
  check(common>=2,"both marking runs refine at least once");
  for(size_t i=0;i<common;++i) {
    const auto& a=half.adaptive->levels[i];const auto& b=equivalent.adaptive->levels[i];
    check(a.meshFingerprint==b.meshFingerprint && a.markedCells==b.markedCells && a.maxIndicator==b.maxIndicator,
          "markingFraction scales only the marking threshold");
  }
  // ... but the levels are assessed against the whole tolerance.
  const auto expected=cryo::plate::assessAdaptiveResolution(half.adaptive->levels,tolerance);
  check(half.adaptive->resolutionReason==expected.reason &&
        (half.adaptive->resolution==cryo::AdaptiveResolutionState::TargetMet)==expected.targetMet,
        "the levels are assessed against temperatureTolerance, not the marking threshold");
}
void ihsThermalComposition() {
  namespace ad=cryo::conduction::adaptive;
  auto input=fixture();input.ihsBlock=cryo::IhsBlockSpec{0,0,.008,.008,2};
  input.discretization->adaptive->minCellSize=.001;
  input.load.sources.front().contactResistance=999; // superseded by split TIMs on the IHS
  input.load.sources.front().tim1R=100;input.load.sources.front().tim2R=200;
  auto prep=cryo::plate::prepareAdaptivePlate(input,*input.discretization->adaptive);
  if(!prep.ok() && prep.refusal)std::cerr<<prep.refusal->error.value_or("IHS preparation failed")<<'\n';
  check(prep.ok(),"actual meshed IHS plus split TIM prepares");
  const auto& mesh=*prep.diffusion.mesh;
  double topArea=0,lowest=0,highest=0,interfaceArea=0;
  bool ihsOwner=false;
  for(size_t c=0;c<mesh.cells.size();++c) {
    lowest=std::min(lowest,mesh.cells[c].bounds.min[2]);highest=std::max(highest,mesh.cells[c].bounds.max[2]);
    ihsOwner=ihsOwner || prep.ownerIds[prep.owner[c]-1]=="ihs";
  }
  for(size_t f=0;f<mesh.faces.size();++f) {
    const auto& face=mesh.faces[f];
    if(face.b>=0 && prep.owner[face.a]!=prep.owner[static_cast<size_t>(face.b)])interfaceArea+=face.area;
    if(prep.diffusion.boundary[f].kind==ad::DiffusionBoundaryKind::Neumann) {
      check(prep.ownerIds[prep.owner[face.a]-1]=="ihs" && face.axis==2 && face.direction<0,
            "source power enters actual IHS underside rather than plate underside");
      continue;
    }
    prep.diffusion.boundary[f]={};
    if(face.b<0 && face.axis==2 && face.direction>0) {
      prep.diffusion.boundary[f]={ad::DiffusionBoundaryKind::Robin,300,1000,0};topArea+=face.area;
    }
  }
  check(ihsOwner && interfaceArea>0 && lowest<0,"IHS has solved volume and physical mating interface");
  close(interfaceArea,topArea,1e-12,"fullfootprint IHS physical contact covers plate cross section");
  const auto solved=ad::solveDiffusion(prep.diffusion);
  check(solved.ok(),solved.message.c_str());
  const auto result=cryo::plate::publishAdaptivePlate(prep,solved);
  check(result.ok && result.adaptive && result.contactSources && result.contactSources->size()==1,
        "actual IHS diffusion publishes contact observables");
  const double expectedBase=300+1/(1000*topArea)+(highest-lowest)/(input.material.k*topArea);
  close(result.TbaseAvg,expectedBase,2e-5,"IHS layer agrees with independent one-dimensional thermal resistance");
  const auto& source=result.contactSources->front();
  check(source.onIhs.value_or(false) && source.spreadRatio && source.tim1R && source.tim2R,
        "meshed IHS split-TIM metadata is present on the actually attached source");
  close(*source.spreadRatio,1,1e-6,"fullfootprint IHS spread ratio");
  close(source.contactResistance,0,0,"on-IHS split TIM supersedes lumped source contact resistance");
  close(source.junctionTemp,result.TbaseAvg+(100+200 / *source.spreadRatio)*1e-6/topArea,1e-8,
        "split TIM junction readout uses physical loaded and IHS areas");
  close(source.junctionTempPeak,source.junctionTemp,2e-5,"one-dimensional fullfootprint IHS peak equals mean");
  close(result.energyBalance.Qout,1,1e-6,"actual IHS solve preserves applied power");
  double outwardA=0,outwardB=0;
  for(size_t f=0;f<mesh.faces.size();++f)if(mesh.faces[f].b>=0 &&
      prep.owner[mesh.faces[f].a]!=prep.owner[static_cast<size_t>(mesh.faces[f].b)]) {
    outwardA+=solved.fluxA[f];outwardB+=solved.fluxB[f];
  }
  close(std::abs(outwardA),1,1e-6,"IHS interface carries independently evaluated one-watt transfer");
  close(outwardA+outwardB,0,1e-6,"IHS contact paired fluxes independently balance");
}
void proceduralBathSealMetrics() {
  for(const std::string fluid:{"IPA","Nitrogen","Novec649","Water"}) {
    const bool dry=fluid=="IPA";const double width=dry?.06:.04,height=dry?.016:.024,wall=.006,floor=.006;
    auto input=fixture();input.mesh=cryo::plate::generateBathPotMesh(width,width,height,wall,floor);
    input.wettedMode=cryo::WettedMode::Bath;input.load.sources={{dry?.02:.014,dry?.02:.014,dry?.02:.012,dry?.02:.012,dry?30.:40.,"die"}};
    cryo::BathSpec bath;bath.fluid=fluid;bath.family=dry?cryo::BathFamily::NaturalConvection:cryo::BathFamily::NucleatePool;
    bath.bathTemp=194.7;bath.pressure=101325;bath.poured.volumeM3=dry?15e-6:5e-6;
    bath.seal=cryo::PortBox{{wall,wall,height-.0015},{width-wall,width-wall,height+.026}};input.bath=bath;
    input.discretization->adaptive->minCellSize=.001;input.discretization->adaptive->maxCells=600000;
    const auto prepared=cryo::plate::prepareAdaptivePlate(input,*input.discretization->adaptive);
    if(!prepared.ok()&&prepared.refusal)std::cerr<<fluid<<": "<<prepared.refusal->error.value_or("")<<'\n';
    check(prepared.ok(),"shipped procedural bath physical seal prepares");
    double volume=0,z0=1,z1=-1;
    for(size_t c=0;c<prepared.solid.size();++c)if(!prepared.solid[c]&&!prepared.exteriorVoid[c]) {
      const auto& cell=prepared.partition->cells[c];volume+=cell.volume;z0=std::min(z0,cell.bounds.min[2]);z1=std::max(z1,cell.bounds.max[2]);
    }
    const double cavityWidth=width-2*wall,cavityHeight=height-floor;
    close(volume,cavityWidth*cavityWidth*cavityHeight,1e-11,"sealed cavity volume agrees with independent procedural dimensions");
    close(z0,floor,1e-9,"physical sealed cavity starts at actual six-millimetre floor");
    close(z1,height,1e-9,"logical seal retains cavity up to authored rim");
    const double level=floor+.5*cavityHeight;double area=0;
    for(size_t f=0;f<prepared.coolantFace.size();++f)if(prepared.coolantFace[f]) {
      const auto& face=prepared.diffusion.mesh->faces[f];const double fraction=face.axis==2?(face.center[2]<=level?1.:0.):
        std::clamp((level-face.bounds.min[2])/(face.bounds.max[2]-face.bounds.min[2]),0.,1.);
      area+=prepared.geometryField->patches[f].exchangeArea.value_or(face.area)*fraction;
    }
    close(area,cavityWidth*cavityWidth+4*cavityWidth*.5*cavityHeight,1e-9,
          "submerged CAD exchange area agrees with rectangular floor plus four wetted walls");
    if(dry) {
      const auto solved=cryo::plate::solveAdaptivePool(prepared,{});
      check(solved.ok,"actual dry-ice pot natural bath passes unchanged strict horizontal-floor admission");
      close(solved.state.levelHeight,floor+15e-6/(cavityWidth*cavityWidth),1e-9,
            "fifteen-millilitre dry-ice pot inventory gives analytical liquid level");
      for(const auto& warning:solved.warnings)check(warning.code!="BATH_OVERFILLED","valid dry-ice inventory is not falsely overfilled");
      std::vector<cryo::conduction::adaptive::RefinementRegion> requests(8192,
        {"existing",{{0,0,0},{width,width,height}},.002});
      const auto exhausted=cryo::plate::prepareAdaptivePlate(input,*input.discretization->adaptive,{},requests);
      check(!exhausted.ok() && exhausted.refusal && exhausted.refusal->warnings.front().code=="E16_RESOURCE_LIMIT",
            "seal collar consumes physical request budget instead of silently dropping existing targets");
    }
  }
}
// Separated cosine-series solution: insulated lateral faces, uniform Robin
// opposite a finite rectangular Neumann source. The observation is an
// independently averaged finite footprint, not a point-temperature maximum.
double referenceObservation(double lx,double ly,double height,double k,double h,
                     const cryo::HeatSourceRect& r,const cryo::HeatSourceRect& observation,int terms) {
  const auto average=[](int m,double x,double w,double length) {
    if(!m)return 1.0;
    const double a=m*std::numbers::pi/length;
    return (std::sin(a*(x+w))-std::sin(a*x))/(a*w);
  };
  double rise=0;
  for(int m=0;m<terms;++m)for(int n=0;n<terms;++n) {
    const double bx=average(m,r.x,r.w,lx),by=average(n,r.y,r.d,ly);
    const double ox=average(m,observation.x,observation.w,lx),oy=average(n,observation.y,observation.d,ly);
    const double a=m*std::numbers::pi/lx,b=n*std::numbers::pi/ly,lambda=std::hypot(a,b);
    const double resistance=lambda==0?height/k+1/h:
        (1+h/(k*lambda)*std::tanh(lambda*height))/(k*lambda*std::tanh(lambda*height)+h);
    rise+=r.power/(lx*ly)*(m?2:1)*(n?2:1)*bx*ox*by*oy*resistance;
  }
  return rise;
}
double referenceMean(double lx,double ly,double height,double k,double h,
                     const cryo::HeatSourceRect& r,int terms) {
  return referenceObservation(lx,ly,height,k,h,r,r,terms);
}
void localizedReference() {
  namespace ad=cryo::conduction::adaptive;
  for(double offset:{0.0,.00035}) {
    auto p=fixture();p.material.k=100;p.load.sources={{.003+offset,.004,.004,.005,10,"local",0}};
    p.mesh=cryo::plate::makeBoxMesh({0,0,0},{.016,.016,.004});
    const double lx=static_cast<float>(.016),height=static_cast<float>(.004);
    const auto& source=p.load.sources.front();
    const double reference=referenceMean(lx,lx,height,100,1000,source,384);
    close(reference,referenceMean(lx,lx,height,100,1000,source,256),reference*.0001,"independent series truncation");
    std::array<cryo::HeatSourceRect,9> observations;
    double referencePeak=0,peakTruncation=0;
    for(size_t y=0;y<3;++y)for(size_t x=0;x<3;++x) {
      auto& observation=observations[y*3+x];observation=source;
      observation.w=source.w/3;observation.d=source.d/3;
      observation.x=source.x+x*observation.w;observation.y=source.y+y*observation.d;
      const double fine=referenceObservation(lx,lx,height,100,1000,source,observation,384);
      const double coarse=referenceObservation(lx,lx,height,100,1000,source,observation,256);
      close(fine,coarse,fine*.0001,"finite-area observation independent series truncation below 0.01 percent rise");
      referencePeak=std::max(referencePeak,fine);peakTruncation=std::max(peakTruncation,std::abs(fine-coarse));
    }
    std::cout<<"localized finite-area reference offset="<<offset<<" peakRise="<<referencePeak
             <<" maxRelativeTruncation="<<peakTruncation/referencePeak<<'\n';
    double previousError=1e9;
    for(double size:{.002,.001,.0005}) {
      auto policy=*p.discretization->adaptive;policy.minCellSize=size;policy.maxCellSize=.004;
      p.discretization->adaptive=policy;
      const auto bounds=cryo::plate::meshBounds(p.mesh);
      auto prep=cryo::plate::prepareAdaptivePlate(p,policy,{},{{"verification",{bounds.min,bounds.max},size}});
      if(!prep.ok()){std::cerr<<prep.refusal->error.value_or("local prep")<<'\n';std::exit(1);}
      const auto& mesh=*prep.diffusion.mesh;
      for(size_t f=0;f<mesh.faces.size();++f) {
        const auto& face=mesh.faces[f];
        if(prep.diffusion.boundary[f].kind==ad::DiffusionBoundaryKind::Neumann)continue;
        prep.diffusion.boundary[f]={};
        if(face.b<0 && face.axis==2 && face.direction>0)
          prep.diffusion.boundary[f]={ad::DiffusionBoundaryKind::Robin,300,1000,0};
      }
      auto sol=ad::solveDiffusion(prep.diffusion);
      check(sol.ok(),sol.message.c_str());
      auto result=cryo::plate::publishAdaptivePlate(prep,sol);
      const double error=std::abs(result.TbaseAvg-300-reference)/reference;
      double observedPeak=-std::numeric_limits<double>::infinity();
      for(const auto& observation:observations) {
        double area=0,weighted=0;
        for(const auto& [f,sourceArea]:prep.sourcePatchAreas.front()) {
          (void)sourceArea;const auto& patch=mesh.faces[f];
          check(patch.axis==2 && patch.direction<0,"finite-area peak samples actual bottom source boundary traces");
          const double a=std::max(0.,std::min(patch.bounds.max[0],observation.x+observation.w)-std::max(patch.bounds.min[0],observation.x))*
              std::max(0.,std::min(patch.bounds.max[1],observation.y+observation.d)-std::max(patch.bounds.min[1],observation.y));
          area+=a;weighted+=a*sol.traceA[f];
        }
        close(area,observation.w*observation.d,1e-14,"physical patches completely cover each finite peak observation footprint");
        observedPeak=std::max(observedPeak,weighted/area-300);
      }
      const double peakError=std::abs(observedPeak-referencePeak)/referencePeak;
      std::cout<<"localized offset="<<offset<<" h="<<size<<" cells="<<mesh.cells.size()<<" relativeError="<<error
               <<" finiteAreaPeakRiseError="<<peakError<<'\n';
      if(size==.0005)check(peakError<.05,"finest localized finite-area peak rise within five percent independent analytic reference");
      check(error<previousError,"localized refinement reduces independent temperature-rise error");
      previousError=error;
      close(result.energyBalance.Qout,10,1e-5,"localized independent outward balance");
    }
    check(previousError<.02,"finest localized source mean within 2 percent analytical rise");
  }
}
cryo::TriangleMesh annulusMesh() {
  using P=std::array<double,3>;
  cryo::TriangleMesh mesh;
  std::vector<P> outer(64),inner(64);
  for(size_t i=0;i<64;++i) {
    const double theta=2*std::numbers::pi*static_cast<double>(i)/64;
    outer[i]={.004*std::cos(theta),.004*std::sin(theta),0};
    inner[i]={.002*std::cos(theta),.002*std::sin(theta),0};
  }
  const auto top=[](P p){p[2]=.008;return p;};
  const auto triangle=[&](const P& a,const P& b,const P& c) {
    for(const auto& p:{a,b,c})for(double v:p)mesh.positions.push_back(static_cast<float>(v));
  };
  const auto quad=[&](const P& a,const P& b,const P& c,const P& d){triangle(a,b,c);triangle(a,c,d);};
  for(size_t i=0;i<64;++i) {
    const size_t j=(i+1)%64;
    quad(outer[i],outer[j],top(outer[j]),top(outer[i]));
    quad(inner[i],top(inner[i]),top(inner[j]),inner[j]);
    quad(inner[i],inner[j],outer[j],outer[i]);
    quad(top(outer[i]),top(outer[j]),top(inner[j]),top(inner[i]));
  }
  return mesh;
}
void radialReference() {
  namespace ad=cryo::conduction::adaptive;
  // Independent radial solution: annulus with uniform volumetric generation,
  // inner Robin cooling and insulated outer wall/end caps. The 64-sided CAD
  // approximates the analytic circles with less than 0.2% volume/area error.
  auto input=fixture();input.mesh=annulusMesh();input.material.k=390;
  input.load.sources.clear();input.Tcoolant=300;input.hCoolant=1000;
  const double ri=.002,ro=.004,length=.008,power=1;
  const double generation=power/(std::numbers::pi*(ro*ro-ri*ri)*length);
  const double exactRise=power/(1000*2*std::numbers::pi*ri*length)+
      generation/(4*390)*(ri*ri-ro*ro+2*ro*ro*std::log(ro/ri));
  double firstError=0,lastError=0;
  for(double h:{.001,.0005,.00025}) {
    auto policy=*input.discretization->adaptive;policy.minCellSize=h;policy.maxCellSize=.002;policy.maxCells=300000;
    input.discretization->adaptive=policy;
    auto prep=cryo::plate::prepareAdaptivePlate(input,policy);
    if(!prep.ok()){std::cerr<<prep.refusal->error.value_or("radial geometry")<<'\n';std::exit(1);}
    const auto& mesh=*prep.diffusion.mesh;
    auto metadata=std::make_shared<cryo::AdaptivePlateField>(*prep.geometryField);
    prep.wettedArea=0;prep.appliedPower=power;
    double volume=0;for(const auto& c:mesh.cells)volume+=c.volume;
    for(size_t c=0;c<mesh.cells.size();++c)prep.diffusion.cellPower[c]=power*mesh.cells[c].volume/volume;
    for(size_t f=0;f<mesh.faces.size();++f) {
      prep.diffusion.boundary[f]={};prep.coolantFace[f]=0;
      const auto& face=mesh.faces[f];auto& patch=metadata->patches[f];
      const double area=patch.exchangeArea.value_or(face.area);
      const bool inner=face.b<0 && face.axis!=2 && std::hypot(face.center[0],face.center[1])<.003 && area>0;
      if(face.b<0)patch.kind=inner?cryo::AdaptivePatchKind::Coolant:cryo::AdaptivePatchKind::Adiabatic;
      if(inner) {
        prep.diffusion.boundary[f]={ad::DiffusionBoundaryKind::Robin,300,1000*area/face.area,0};
        prep.coolantFace[f]=1;prep.wettedArea+=area;
      }
    }
    prep.geometryField=metadata;
    auto solved=ad::solveDiffusion(prep.diffusion);
    check(solved.ok(),solved.message.c_str());
    auto result=cryo::plate::publishAdaptivePlate(prep,solved);
    const double error=std::abs(result.Tmax-300-exactRise)/exactRise;
    std::cout<<"radial annulus h="<<h<<" cells="<<mesh.cells.size()<<" relativePeakRiseError="<<error<<'\n';
    if(h==.001)firstError=error;
    lastError=error;
    close(result.energyBalance.Qout,power,1e-5,"curved annulus independent energy balance");
  }
  check(lastError<.02 && lastError<firstError,"curved radial finest peak rise meets 2 percent independent analytic target");
}
// ---- Spec 2C acceptance test 4: Adaptive straddle, in-leaf refusal, unresolved ---------------
// A 4 x 4 x 3 mm base with a 0.4 mm fin 2 mm tall (y 0-4 mm, z 3-5 mm), one watertight extruded
// shell, minCellSize = maxCellSize. The partition is anchored on the plate's minimum corner, so at
// 1 mm the leaf faces sit on whole millimetres.
cryo::TriangleMesh adaptiveFinMesh(double x0Mm,double x1Mm,const std::array<double,3>& origin={}) {
  const double a=x0Mm*1e-3,b=x1Mm*1e-3,w=.004,h=.003,top=.005;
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
  cryo::TriangleMesh m;
  // `origin` translates the whole shell before float32 rounding; the partition stays anchored
  // on the plate's minimum corner, so leaf faces keep their place relative to the fin.
  for(const auto& p:v)for(size_t d=0;d<3;++d)m.positions.push_back(static_cast<float>(p[d]+origin[d]));
  return m;
}
cryo::PlateSimInput adaptiveFinInput(double x0Mm,double x1Mm,double cell,const std::array<double,3>& origin={}) {
  cryo::PlateSimInput p;
  cryo::AdaptiveDiscretizationPolicy policy;
  policy.minCellSize=policy.maxCellSize=cell;policy.maxCells=200000;policy.maxRefinementPasses=2;
  p.discretization=cryo::DiscretizationSpec{1,cryo::DiscretizationMode::Adaptive,policy};
  p.mesh=adaptiveFinMesh(x0Mm,x1Mm,origin);p.material={"Copper",390,8960,385};
  p.wettedMode=cryo::WettedMode::AllExceptBase;p.hCoolant=1000;p.Tcoolant=300;
  p.load.sources.push_back({0,0,.004,.004,1,"die"});
  return p;
}
size_t countCode(const std::vector<cryo::SimWarning>& warnings,const char* code) {
  return static_cast<size_t>(std::count_if(warnings.begin(),warnings.end(),[&](const auto& w){return w.code==code;}));
}
const cryo::plate::AdaptivePreparationDiagnostic* findDiagnostic(const cryo::plate::AdaptivePlatePreparation& p,const char* code) {
  for(const auto& d:p.preparationDiagnostics)if(d.code==code)return &d;
  return nullptr;
}
void thinFeatureAdaptive() {
  using cryo::plate::kThinFeatureLostCode;using cryo::plate::kThinFeatureUnresolvedCode;
  {  // (a) fin x 1.8-2.2 mm at 1 mm: it straddles the leaf face x = 2 mm and vanishes.
    const auto input=adaptiveFinInput(1.8,2.2,.001);
    const auto prep=cryo::plate::prepareAdaptivePlate(input,*input.discretization->adaptive);
    if(!prep.ok() && prep.refusal)std::cerr<<prep.refusal->error.value_or("refused")<<'\n';
    check(prep.ok(),"2C (a): the straddling fin prepares (the fin vanishes silently from the partition)");
    check(countCode(prep.thinWarnings,kThinFeatureLostCode)==1 && countCode(prep.thinWarnings,kThinFeatureUnresolvedCode)==0,
          "2C (a): the preparation holds exactly one THIN_FEATURE_LOST");
    const auto* d=findDiagnostic(prep,kThinFeatureLostCode);
    check(d && d->severity==cryo::WarningSeverity::Warning && d->worldLocation &&
          (*d->worldLocation)[0]>=.0018 && (*d->worldLocation)[0]<=.0022,
          "2C (a): Warning THIN_FEATURE_LOST diagnostic located on the fin (x within 1.8-2.2 mm)");
    check(d && d->actions==std::vector<cryo::plate::AdaptivePreparationAction>{cryo::plate::AdaptivePreparationAction::RefineRegion},
          "2C (a): the diagnostic offers RefineRegion");
    check(d && d->message.find("0.4 mm wall")!=std::string::npos && d->message.find("0.2 mm")!=std::string::npos &&
          d->message.find("cell size of 1 mm")!=std::string::npos,
          "2C (a): the text names the 0.4 mm wall, the 1 mm cell and the 0.2 mm resolving cell size");
    std::cout<<"2C (a) "<<d->message<<'\n';
    const auto result=cryo::plate::simulatePlate(input,std::nullopt);
    check(result.ok && result.adaptive,"2C (a): the Adaptive solve completes");
    check(countCode(result.warnings,kThinFeatureLostCode)==1 && countCode(result.warnings,kThinFeatureUnresolvedCode)==0,
          "2C (a): the published result carries THIN_FEATURE_LOST once");
    // Measure-once parameter: a supplied measurement is used, never re-measured.
    auto supplied=std::make_shared<cryo::plate::ThinFeatureMeasurement>(cryo::plate::measureThinFeatures(input.mesh));
    const auto again=cryo::plate::prepareAdaptivePlate(input,*input.discretization->adaptive,{},{},supplied);
    check(again.ok() && again.thinWarnings.size()==prep.thinWarnings.size() &&
          again.thinWarnings.front().message==prep.thinWarnings.front().message,
          "2C (a): a supplied measurement classifies exactly as a measurement taken in place");
    auto skipped=std::make_shared<cryo::plate::ThinFeatureMeasurement>();skipped->skipped=true;skipped->triangleTests=7;
    const auto marked=cryo::plate::prepareAdaptivePlate(input,*input.discretization->adaptive,{},{},skipped);
    check(marked.ok() && marked.thinWarnings.size()==1 && marked.thinWarnings.front().code==cryo::plate::kThinFeatureCheckSkippedCode &&
          marked.thinWarnings.front().severity==cryo::WarningSeverity::Info,
          "2C (a): the supplied measurement is the one classified (a skipped one gives CHECK_SKIPPED only)");
    check(marked.diffusion.mesh->fingerprint==prep.diffusion.mesh->fingerprint &&
          marked.geometryField->physicalFingerprint==prep.geometryField->physicalFingerprint,
          "2C (a): the thin check never changes the physical model");
  }
  {  // (b) fin x 1.3-1.7 mm at 1 mm: both sheets cut one minimum leaf, so the geometry refuses.
    const auto input=adaptiveFinInput(1.3,1.7,.001);
    const auto prep=cryo::plate::prepareAdaptivePlate(input,*input.discretization->adaptive);
    check(!prep.ok() && prep.refusal && prep.refusal->warnings.front().code=="E16_GEOMETRY_UNRESOLVED",
          "2C (b): the in-leaf fin refuses with E16_GEOMETRY_UNRESOLVED");
    const std::string& message=prep.refusal->warnings.front().message;
    std::cout<<"2C (b) "<<message<<'\n';
    check(message.rfind("Adaptive geometry preparation refused. plate: ",0)==0,"2C (b): the refusal keeps its prefix");
    const auto suffix=message.find(" Nearest thin feature: a 0.4 mm wall at (1.5, ");
    check(suffix!=std::string::npos && message.find("a minimum cell size of 0.2 mm or finer",suffix)!=std::string::npos,
          "2C (b): the refusal ends with the measured 0.4 mm and a minimum cell size");
    check(prep.preparationDiagnostics.size()==1 && prep.preparationDiagnostics.front().message==message &&
          !findDiagnostic(prep,kThinFeatureLostCode),"2C (b): no thin diagnostic on a refusal; its diagnostic carries the suffix");
    const auto result=cryo::plate::simulatePlate(input,std::nullopt);
    check(!result.ok && result.warnings.front().code=="E16_GEOMETRY_UNRESOLVED" &&
          result.warnings.front().message.find("0.4 mm")!=std::string::npos,"2C (b): the solve refuses with the same suffix");
  }
  {  // (c) fin x 1.8-2.2 mm at 0.25 mm: two leaf centres inside the fin; it survives under-resolved.
    // [F] ruling 21: its probes cross two 0.25 mm leaves for 0.2 mm each, S = 1.6 cell widths.
    const auto input=adaptiveFinInput(1.8,2.2,.00025);
    const auto result=cryo::plate::simulatePlate(input,std::nullopt);
    check(result.ok && result.adaptive,"2C (c): the 0.25 mm Adaptive solve completes");
    check(countCode(result.warnings,kThinFeatureUnresolvedCode)==1 && countCode(result.warnings,kThinFeatureLostCode)==0,
          "2C (c): one THIN_FEATURE_UNRESOLVED and no LOST");
    for(const auto& w:result.warnings)if(w.code==kThinFeatureUnresolvedCode) {
      std::cout<<"2C (c) "<<w.message<<'\n';
      check(w.message.find("0.4 mm wall")!=std::string::npos &&
            w.message.find("spans fewer than 2 cells at a cell size of 0.25 mm")!=std::string::npos,
            "2C (c): the text names the 0.4 mm wall, two cells and the 0.25 mm cell");
    }
  }
  {  // The plain 8 mm box fixture has no thin feature.
    const auto input=fixture();
    const auto prep=cryo::plate::prepareAdaptivePlate(input,*input.discretization->adaptive);
    check(prep.ok() && prep.thinWarnings.empty(),"2C: the 8 mm box has no thin warning");
  }
}

// ---- Step 2C.5b ([F] ruling 18, items d and e) -------------------------------------------------
// (d) A simulate measures the plate mesh only where a result uses it: at the first pass that
// classifies a preparation or writes a refusal suffix. A run refused before geometry, or cancelled
// before its first pass, measures nothing; a run measures at most once; a caller's cache serves
// the measurement to a repeated run (an Adaptive solve-for's probes). (e) A geometry refusal
// naming a source body gets no plate thin-feature suffix.
void thinFeatureMeasureOrder() {
  namespace dt=cryo::plate::detail;
  const auto measured=[]{return dt::thinFeatureMeasurementCount();};
  using cryo::plate::kThinFeatureLostCode;
  {  // Refused before geometry: Adaptive TEC operation is not qualified.
    auto input=adaptiveFinInput(1.8,2.2,.001);
    input.load.sources.front().tec=cryo::TecStageSpec{};
    const auto c0=measured();
    const auto r=cryo::plate::simulateAdaptivePlate(input,std::nullopt);
    check(!r.ok && !r.warnings.empty() && r.warnings.front().code=="E16_ADAPTIVE_UNAVAILABLE",
          "2C.5b (d): a TEC design refuses before geometry");
    check(measured()==c0,"2C.5b (d): a run refused before geometry measures nothing");
  }
  {  // Cancelled before the first pass.
    const auto input=adaptiveFinInput(1.8,2.2,.001);
    const auto c0=measured();
    const auto r=cryo::plate::simulateAdaptivePlate(input,std::nullopt,{},std::nullopt,std::nullopt,[]{return true;});
    check(!r.ok && !r.warnings.empty() && r.warnings.front().code=="E16_CANCELLED","2C.5b (d): an at-once cancel refuses");
    check(measured()==c0,"2C.5b (d): a run cancelled before its first pass measures nothing");
  }
  {  // A completed run measures once and still carries its warning; a caller's cache serves a rerun.
    const auto input=adaptiveFinInput(1.8,2.2,.001);
    auto c0=measured();
    const auto first=cryo::plate::simulateAdaptivePlate(input,std::nullopt);
    check(first.ok && countCode(first.warnings,kThinFeatureLostCode)==1 && measured()-c0==1,
          "2C.5b (d): a completed run measures once and publishes THIN_FEATURE_LOST");
    cryo::plate::ThinFeatureMeasurementCache cache;
    c0=measured();
    const auto a=cryo::plate::simulateAdaptivePlate(input,std::nullopt,{},std::nullopt,std::nullopt,{},nullptr,&cache);
    const auto b=cryo::plate::simulateAdaptivePlate(input,std::nullopt,{},std::nullopt,std::nullopt,{},nullptr,&cache);
    check(measured()-c0==1 && cache.measurements()==1 && cache.reuses()==1,"2C.5b (d): a caller's cache serves the second run");
    bool same=a.warnings.size()==first.warnings.size() && b.warnings.size()==first.warnings.size();
    for(size_t i=0;same && i<first.warnings.size();++i)
      same=a.warnings[i].code==first.warnings[i].code && a.warnings[i].message==first.warnings[i].message &&
           b.warnings[i].code==first.warnings[i].code && b.warnings[i].message==first.warnings[i].message;
    check(same,"2C.5b (d): the warnings are the same with and without the cache");
  }
  {  // An Adaptive solve-for: every probe is a full run on one mesh, and the solve-for measures once.
    auto input=adaptiveFinInput(1.8,2.2,.001);
    input.solveFor=cryo::SolveForSpec{"die",330.0};
    const auto c0=measured();
    const auto r=cryo::plate::simulatePlate(input,std::nullopt);
    const int solves=r.solveForResult?r.solveForResult->solves:-1;
    std::cout<<"2C.5b Adaptive solve-for: solves="<<solves<<" measurements="<<measured()-c0<<'\n';
    check(r.ok && solves>=3 && measured()-c0==1 && countCode(r.warnings,kThinFeatureLostCode)==1,
          "2C.5b (d): an Adaptive solve-for with several probes measures once");
  }
  {  // The final in-leaf refusal still writes its suffix, measured once.
    const auto input=adaptiveFinInput(1.3,1.7,.001);
    const auto c0=measured();
    const auto r=cryo::plate::simulateAdaptivePlate(input,std::nullopt);
    check(!r.ok && r.warnings.front().code=="E16_GEOMETRY_UNRESOLVED" &&
          r.warnings.front().message.find(" Nearest thin feature: a 0.4 mm wall")!=std::string::npos && measured()-c0==1,
          "2C.5b (d): the published refusal keeps its suffix and measures once");
  }
  {  // (e) A refusal that names a source body: unchanged text, no plate suffix, nothing measured.
    auto input=adaptiveFinInput(1.3,1.7,.001);
    input.load.sources.clear();
    cryo::SourceBodySpec body;body.id="chip";body.power=1;body.component=0;
    input.sourceBodies.push_back(body);
    input.sourceBodyComponents.push_back(cryo::plate::makeBoxMesh({.001,.001,.001},{.003,.003,.002}));
    const auto c0=measured();
    const auto prep=cryo::plate::prepareAdaptivePlate(input,*input.discretization->adaptive);
    check(!prep.ok() && prep.refusal && prep.refusal->warnings.front().code=="E16_GEOMETRY_UNRESOLVED",
          "2C.5b (e): an overlapping source body refuses E16_GEOMETRY_UNRESOLVED");
    const std::string& message=prep.refusal->warnings.front().message;
    std::cout<<"2C.5b (e) "<<message<<'\n';
    check(message.rfind("Adaptive geometry preparation refused. chip: ",0)==0,"2C.5b (e): the refusal names the source body");
    check(message.find("Nearest thin feature")==std::string::npos,"2C.5b (e): no plate thin-feature suffix on a body refusal");
    check(measured()==c0,"2C.5b (e): nothing is measured for a refusal that writes no suffix");
  }
}

// [F] ruling 21 (amended 2026-11-23): on Adaptive a surviving feature is unresolved when the cell
// widths its probe spans, S = sum(length in leaf / leaf size), plus tol / h_min, come to fewer than
// kMinCellsAcross. Synthetic probes exercise the leaf walk; h_min ignores crossings under tol.
void adaptiveProbeCellWidths() {
  using cryo::plate::AdaptivePlatePreparation;
  using cryo::plate::kThinFeatureLostCode;
  using cryo::plate::kThinFeatureUnresolvedCode;
  using cryo::plate::ThinFeatureKind;
  using cryo::plate::ThinFeatureMeasurement;
  using cryo::plate::ThinFeatureProbe;
  namespace ad=cryo::conduction::adaptive;
  // The tolerance measureThinFeatures gives the 8 mm fixture: 4 FLT_EPSILON times its largest
  // coordinate, about 3.8e-9 m.
  const double tolerance=4.0*static_cast<double>(std::numeric_limits<float>::epsilon())*.008;
  const auto measureProbe=[tolerance](ThinFeatureProbe probe) {
    auto measured=std::make_shared<ThinFeatureMeasurement>();
    measured->tolerance=tolerance;
    measured->triangleCount=2;
    measured->triangleArea={16e-6,16e-6};
    probe.hit=1;
    measured->probes.push_back(probe);
    return measured;
  };
  const auto onlyUnresolved=[](const AdaptivePlatePreparation& p,const std::string& text) {
    const auto* diagnostic=findDiagnostic(p,kThinFeatureUnresolvedCode);
    return p.ok() && diagnostic && p.thinWarnings.size()==1 &&
        countCode(p.thinWarnings,kThinFeatureUnresolvedCode)==1 && diagnostic->message.find(text)!=std::string::npos;
  };
  {  // Supply a wall probe in a solid leaf to exercise the success classifier independently
    // of the geometry gate, which already refuses the actual one-leaf fin in case (b).
    auto input=fixture();
    auto& policy=*input.discretization->adaptive;
    policy.maxCellSize=policy.minCellSize;
    const auto base=cryo::plate::prepareAdaptivePlate(input,policy);
    check(base.ok() && base.partition,"2C ruling 21: solid-leaf fixture preparation");
    const auto solid=std::find(base.solid.begin(),base.solid.end(),1);
    check(solid!=base.solid.end(),"2C ruling 21: solid-leaf fixture has a solid leaf");
    const auto& box=base.partition->cells[static_cast<size_t>(solid-base.solid.begin())].bounds;
    ThinFeatureProbe probe;
    for(size_t axis=0;axis<3;++axis)probe.midpoint[axis]=std::midpoint(box.min[axis],box.max[axis]);
    probe.midpoint[1]=box.max[1];  // On a shared leaf face for the entire segment.
    probe.halfSegment[0]=.5*(box.max[0]-box.min[0]);  // Both endpoints touch leaf faces.
    probe.thickness=2*probe.halfSegment[0];
    auto measured=measureProbe(probe);
    const auto single=cryo::plate::prepareAdaptivePlate(input,policy,{},{},measured);
    check(onlyUnresolved(single,"spans fewer than 2 cells at a cell size of 2 mm"),
          "2C ruling 21: a probe one leaf long on a shared face spans one cell width");
    const std::string message=single.thinWarnings.front().message;
    measured->probes.front().halfSegment[0]*=-1;
    const auto reverse=cryo::plate::prepareAdaptivePlate(input,policy,{},{},measured);
    check(reverse.ok() && reverse.thinWarnings.size()==1 && reverse.thinWarnings.front().message==message,
          "2C ruling 21: reversing the wall probe preserves the verdict and readout");

    // A probe exactly one leaf long stays one cell width whatever float32 rounding does at the
    // far face: the leaf count of the first form of ruling 21 flipped on a 1e-10 m overshoot.
    const auto& domain=base.partition->domain;
    const auto inner=std::find_if(base.partition->cells.begin(),base.partition->cells.end(),[&](const ad::Cell& c) {
      return base.solid[static_cast<size_t>(&c-base.partition->cells.data())] && c.bounds.max[0]<domain.max[0]-1e-6;
    });
    check(inner!=base.partition->cells.end(),"2C ruling 21: solid leaf with a neighbour on +x");
    const auto& leaf=inner->bounds;
    for(const double overshoot:{0.0,1e-10,-1e-10,1e-12}) {
      ThinFeatureProbe exact;
      const double x0=leaf.min[0],x1=leaf.max[0]+overshoot;
      for(size_t d=0;d<3;++d)exact.midpoint[d]=std::midpoint(leaf.min[d],leaf.max[d]);
      exact.midpoint[0]=std::midpoint(x0,x1);
      exact.halfSegment[0]=.5*(x1-x0);
      exact.thickness=x1-x0;
      auto one=measureProbe(exact);
      const auto forward=cryo::plate::prepareAdaptivePlate(input,policy,{},{},one);
      check(onlyUnresolved(forward,"spans fewer than 2 cells at a cell size of 2 mm"),
            "2C ruling 21: a probe one leaf long is unresolved for overshoot 0, +1e-10, -1e-10 and +1e-12 m");
      one->probes.front().halfSegment[0]*=-1;
      const auto backward=cryo::plate::prepareAdaptivePlate(input,policy,{},{},one);
      check(backward.ok() && backward.thinWarnings.size()==1 &&
            backward.thinWarnings.front().message==forward.thinWarnings.front().message,
            "2C ruling 21: the reversed one-leaf probe gives the same verdict and text");
    }
  }
  {  // Use a coarse/fine interface in the solid interior: 2 mm leaves inside the refinement
    // region, 4 mm leaves outside it.
    const auto input=fixture();
    const auto& policy=*input.discretization->adaptive;
    const std::vector<ad::RefinementRegion> region{{"test",{{.001,.001,.001},{.003,.003,.003}},.002}};
    const AdaptivePlatePreparation base=cryo::plate::prepareAdaptivePlate(input,policy,{},region);
    check(base.ok() && base.partition,"2C ruling 21: graded fixture preparation");
    const auto& cells=base.partition->cells;
    const auto& faces=base.partition->faces;
    const auto interface=std::find_if(faces.begin(),faces.end(),[&](const ad::Face& face) {
      if(face.b<0 || !base.solid[face.a] || !base.solid[static_cast<size_t>(face.b)])return false;
      return cells[face.a].level!=cells[static_cast<size_t>(face.b)].level;
    });
    check(interface!=faces.end(),"2C ruling 21: graded fixture has an interior coarse/fine face");
    const auto& a=cells[interface->a];
    const auto& b=cells[static_cast<size_t>(interface->b)];
    const bool coarseOnA=a.level<b.level;
    const auto& fine=(coarseOnA?b:a).bounds;
    const auto& coarse=(coarseOnA?a:b).bounds;
    const size_t axis=interface->axis;
    const double fineSize=fine.max[axis]-fine.min[axis];
    const double coarseSize=coarse.max[axis]-coarse.min[axis];
    check(fineSize==.002 && coarseSize==.004,"2C ruling 21: the graded interface joins a 2 mm and a 4 mm leaf");
    const double towardCoarse=static_cast<double>(coarseOnA?-interface->direction:interface->direction);
    // A segment along `axis` from `fromFace` to `toFace`, signed distances from the interface
    // plane toward the coarse leaf, through the face centre.
    const auto segment=[&](ThinFeatureKind kind,double fromFace,double toFace) {
      ThinFeatureProbe probe;
      probe.kind=kind;
      const double x0=interface->center[axis]+fromFace*towardCoarse,x1=interface->center[axis]+toFace*towardCoarse;
      probe.midpoint=interface->center;
      probe.midpoint[axis]=std::midpoint(x0,x1);
      probe.halfSegment[axis]=.5*(x1-x0);
      probe.thickness=std::abs(x1-x0);
      return probe;
    };
    // 0.5 mm in the 2 mm leaf and 1.5 mm in the 4 mm leaf: S = 0.25 + 0.375 = 0.625.
    auto probe=segment(ThinFeatureKind::Gap,-.25*fineSize,.75*fineSize);  // midpoint in the coarse leaf
    const auto lost=cryo::plate::prepareAdaptivePlate(input,policy,{},region,measureProbe(probe));
    check(lost.ok() && lost.thinWarnings.size()==1 && lost.thinWarnings.front().code==kThinFeatureLostCode &&
          lost.thinWarnings.front().message.find("is mostly filled solid at a cell size of 2 mm")!=std::string::npos,
          "2C ruling 21: a lost gap reports the crossed fine leaf instead of its coarse midpoint leaf");
    probe.kind=ThinFeatureKind::Wall;
    const auto wall=cryo::plate::prepareAdaptivePlate(input,policy,{},region,measureProbe(probe));
    check(onlyUnresolved(wall,"a 2 mm wall")&&onlyUnresolved(wall,"spans fewer than 2 cells at a cell size of 2 mm"),
          "2C ruling 21: a 2 mm wall crossing a 2 mm leaf for 0.5 mm and a 4 mm leaf for 1.5 mm (S = 0.625) is unresolved");

    // 2 mm in the 2 mm leaf plus 4 mm in the 4 mm leaf: S = 2.0 exactly, resolved by the same
    // tie rule Uniform applies at t = 2h. This is the pool presets' 6 mm wall.
    for(const double sign:{1.0,-1.0}) {
      auto graded=segment(ThinFeatureKind::Wall,-fineSize,coarseSize);
      graded.halfSegment[axis]*=sign;
      const auto resolved=cryo::plate::prepareAdaptivePlate(input,policy,{},region,measureProbe(graded));
      check(resolved.ok() && resolved.thinWarnings.empty(),
            "2C ruling 21: a 6 mm wall spanning a 2 mm and a 4 mm leaf (S = 2.0) does not warn, either direction");
    }
    // The coarse leaf exactly, overshooting 1e-10 m into the fine leaf: S = 1 + 5e-8, and the
    // sliver, shorter than the tolerance, never names the 2 mm leaf as the cell size.
    std::string sliverText;
    for(const double sign:{1.0,-1.0}) {
      auto sliver=segment(ThinFeatureKind::Wall,-1e-10,coarseSize);
      sliver.halfSegment[axis]*=sign;
      const auto p=cryo::plate::prepareAdaptivePlate(input,policy,{},region,measureProbe(sliver));
      check(onlyUnresolved(p,"spans fewer than 2 cells at a cell size of 4 mm"),
            "2C ruling 21: a sub-tolerance sliver into a finer leaf does not set h_min");
      if(sign>0)sliverText=p.thinWarnings.front().message;
      else check(p.thinWarnings.front().message==sliverText,"2C ruling 21: the reversed sliver probe reads the same");
    }

    // Two probes preserve the feature in the old occupancy majority. A third probe whose
    // midpoint lands in void still belongs to a feature that survives the loss test. The two
    // solid-midpoint probes span S = 2.0 and are resolved, so the void-midpoint probe enters the
    // second pass alone: its group there is majority void, and must still be reported UNRESOLVED.
    probe=segment(ThinFeatureKind::Wall,-fineSize,coarseSize);
    const auto empty=std::find(base.solid.begin(),base.solid.end(),0);
    check(empty!=base.solid.end(),"2C ruling 21: graded fixture also has padding void");
    const auto& voidBox=cells[static_cast<size_t>(empty-base.solid.begin())].bounds;
    ThinFeatureProbe oneLeaf;
    for(size_t d=0;d<3;++d)oneLeaf.midpoint[d]=std::midpoint(voidBox.min[d],voidBox.max[d]);
    oneLeaf.halfSegment[axis]=.125*(voidBox.max[axis]-voidBox.min[axis]);
    oneLeaf.thickness=2*oneLeaf.halfSegment[axis];
    oneLeaf.hit=3;
    probe.source=1;
    probe.hit=3;
    auto mixed=std::make_shared<ThinFeatureMeasurement>();
    mixed->tolerance=tolerance;
    mixed->triangleCount=4;
    mixed->triangleArea={16e-6,16e-6,16e-6,16e-6};
    mixed->probes={oneLeaf,probe};
    probe.source=2;
    probe.halfSegment[axis]*=-1;
    mixed->probes.push_back(probe);
    const auto partial=cryo::plate::prepareAdaptivePlate(input,policy,{},region,mixed);
    check(partial.ok() && partial.thinWarnings.size()==1 &&
          partial.thinWarnings.front().code==kThinFeatureUnresolvedCode,
          "2C ruling 21: a feature that is not majority LOST warns UNRESOLVED once, though its "
          "only unresolved probe has a void midpoint");
  }
}

// The same fin geometry on both paths at the same cell size h (Adaptive minCellSize =
// maxCellSize = h, Uniform voxelSize = h): the thin-feature codes must agree.
void adaptiveUniformThinParity() {
  using cryo::plate::kThinFeatureLostCode;
  using cryo::plate::kThinFeatureUnresolvedCode;
  struct Codes {size_t lost{0},unresolved{0};std::string message;};
  const auto adaptive=[](double x0,double x1,double h,const std::array<double,3>& origin) {
    const auto input=adaptiveFinInput(x0,x1,h,origin);
    const auto prep=cryo::plate::prepareAdaptivePlate(input,*input.discretization->adaptive);
    if(!prep.ok() && prep.refusal)std::cerr<<prep.refusal->error.value_or("refused")<<'\n';
    check(prep.ok(),"2C ruling 21: the parity fin prepares on Adaptive");
    Codes c{countCode(prep.thinWarnings,kThinFeatureLostCode),countCode(prep.thinWarnings,kThinFeatureUnresolvedCode),{}};
    for(const auto& w:prep.thinWarnings)if(w.code==kThinFeatureUnresolvedCode)c.message=w.message;
    return c;
  };
  const auto uniform=[](double x0,double x1,double h,const std::array<double,3>& origin={}) {
    auto input=adaptiveFinInput(x0,x1,h,origin);
    input.discretization.reset();input.voxelSize=h;
    const auto result=cryo::plate::simulatePlate(input,std::nullopt);
    check(result.ok,"2C ruling 21: the parity fin solves on Uniform");
    return Codes{countCode(result.warnings,kThinFeatureLostCode),countCode(result.warnings,kThinFeatureUnresolvedCode),{}};
  };
  const std::array<double,3> zero{},offset{.0123,-.0047,.0311};
  // 1.1 cells thick, straddling a leaf face: S = 1.1 on Adaptive, t + tol < 2h on Uniform.
  for(const auto& [x0,x1,h,text]:{std::tuple{1.8625,2.1375,.00025,"a 0.275 mm wall"},std::tuple{1.45,2.55,.001,"a 1.1 mm wall"}}) {
    const auto a=adaptive(x0,x1,h,zero);
    const auto u=uniform(x0,x1,h);
    std::cout<<"2C ruling 21 straddle h="<<h<<": "<<a.message<<'\n';
    check(a.unresolved==1 && a.lost==0 && u.unresolved==1 && u.lost==0 && a.message.find(text)!=std::string::npos &&
          a.message.find(h==.001?"cell size of 1 mm":"cell size of 0.25 mm")!=std::string::npos,
          "2C ruling 21: a 1.1-cell wall straddling a leaf face warns UNRESOLVED on Adaptive exactly as on Uniform");
  }
  // Exactly one cell thick and aligned to leaf faces, moved by whole leaves and with a domain
  // origin that is not zero: the float32 position of the faces must not change the verdict.
  for(const auto& [x0,x1]:{std::pair{2.0,2.25},std::pair{2.25,2.5},std::pair{1.5,1.75}}) {
    for(const auto& origin:{zero,offset}) {
      const auto u=uniform(x0,x1,.00025,origin);
      check(u.unresolved==1 && u.lost==0,"2C ruling 21: a one-cell aligned wall warns on Uniform wherever it sits");
      const auto a=adaptive(x0,x1,.00025,origin);
      check(a.unresolved==1 && a.lost==0 && a.message.find("a 0.25 mm wall")!=std::string::npos &&
            a.message.find("spans fewer than 2 cells at a cell size of 0.25 mm")!=std::string::npos,
            "2C ruling 21: a one-cell aligned wall warns UNRESOLVED on Adaptive wherever it sits");
    }
  }
  // Exactly two cells thick and aligned: silent on both paths, also when moved by whole leaves.
  for(const auto& [x0,x1]:{std::pair{1.5,2.0},std::pair{2.0,2.5},std::pair{2.25,2.75}}) {
    for(const auto& origin:{zero,offset}) {
      const auto u=uniform(x0,x1,.00025,origin);
      check(u.unresolved==0 && u.lost==0,"2C ruling 21: a two-cell aligned wall is silent on Uniform wherever it sits");
      const auto a=adaptive(x0,x1,.00025,origin);
      check(a.unresolved==0 && a.lost==0,"2C ruling 21: a two-cell aligned wall is silent on Adaptive wherever it sits");
    }
  }
}
}
namespace cryo::plate::detail {
// E17 1D.12 test seam, defined in adaptive_plate.cpp and declared in no header: the level loop's
// request limit (the public entry point fixes it at 8,192, before the source and seal requests).
PlateSimResult simulateAdaptivePlateWithRequestLimit(const PlateSimInput& input,size_t requestLimit);
} // namespace cryo::plate::detail
namespace {
// E17 1D.12 ([F] ruling 61 (c); ruling 57 (d)). A 16 x 16 x 8 mm box at an origin that is not
// dyadic, so the widths of the floor cells, computed as box.max - box.min, come out a rounding step
// above or below the 1 mm floor. Three levels (4, 2, 1 mm); a 10 K target marks the cells around
// the 4 mm source, so the floor level holds marked floor cells and marked coarser cells.
cryo::PlateSimInput floorRequestFixture() {
  auto input=fixture();auto& policy=*input.discretization->adaptive;
  policy.maxCellSize=.004;policy.minCellSize=.001;policy.maxRefinementPasses=2;
  const std::array<double,3> origin{.0013,.0021,.0007};
  input.mesh=cryo::plate::makeBoxMesh(origin,{origin[0]+.016,origin[1]+.016,origin[2]+.008});
  input.load.sources={{.006,.006,.004,.004,10,"localized",0}};
  policy.temperatureTolerance=10;
  return input;
}
bool hasWarning(const cryo::PlateSimResult& r,const char* code) {
  return std::any_of(r.warnings.begin(),r.warnings.end(),[&](const auto& w){return w.code==code;});
}
void floorSizedRequests() {
  const auto input=floorRequestFixture();const auto& policy=*input.discretization->adaptive;
  const size_t sourceRequests=1;  // the source footprint request of the level loop's capacity
  const auto full=cryo::plate::detail::simulateAdaptivePlateWithRequestLimit(input,8192);
  const auto pub=cryo::plate::simulatePlate(input,std::nullopt);
  check(full.ok && full.adaptive && pub.ok && pub.adaptive &&
        full.adaptive->meshFingerprint==pub.adaptive->meshFingerprint && full.Tmax==pub.Tmax &&
        full.adaptive->levels.back().markedCells==pub.adaptive->levels.back().markedCells,
        "the request-limit seam at 8,192 is the public entry point");
  check(full.adaptive->levels.size()==3 && full.adaptive->minCellSize<=policy.minCellSize*(1+1e-12) &&
        full.adaptive->resolution!=cryo::AdaptiveResolutionState::TargetMet &&
        hasWarning(full,"E16_RESOLUTION_UNMET") && !hasWarning(full,"E16_RESOURCE_LIMIT"),
        "the floor-request fixture builds its 1 mm floor level and does not meet the target");
  // The defect needs marked floor cells whose computed width passes the old size test
  // max(floor, width/2) < width by a rounding step. Recompute the floor level's marking.
  const auto& cells=full.adaptive->cells;
  std::vector<double> activity(cells.size(),0);
  for(const auto& face:full.adaptive->patches)if(face.b>=0) {
    const size_t a=face.a,b=static_cast<size_t>(face.b);
    double jump=0;
    for(size_t d=0;d<3;++d)jump=std::hypot(jump,(*cells[a].heatFlux)[d]/input.material.k-(*cells[b].heatFlux)[d]/input.material.k);
    for(size_t c:{a,b}) {
      double width=0;for(size_t d=0;d<3;++d)width=std::max(width,cells[c].max[d]-cells[c].min[d]);
      activity[c]=std::max(activity[c],jump*width);
    }
  }
  size_t floorMarked=0,floorPassing=0,coarserMarked=0;
  for(size_t c=0;c<cells.size();++c)if(activity[c]>policy.temperatureTolerance) {
    double width=0;for(size_t d=0;d<3;++d)width=std::max(width,cells[c].max[d]-cells[c].min[d]);
    if(width>policy.minCellSize*(1+1e-9)){++coarserMarked;continue;}
    ++floorMarked;floorPassing+=std::max(policy.minCellSize,width*.5)<width;
  }
  const size_t requests=full.adaptive->levels.back().markedCells;
  std::cout<<"floor-sized requests: floor cells marked "<<floorMarked<<", passing the old size test "<<floorPassing<<
      ", coarser cells marked "<<coarserMarked<<", requests per level";
  for(const auto& level:full.adaptive->levels)std::cout<<' '<<level.markedCells;
  std::cout<<'\n';
  // Pin (E17 1D.12, ruling 63): the floor level stores 68 requests, the 64 of the earlier levels
  // and its 4 marked coarser cells. Before this step it stored 132, 64 of them floor-sized.
  check(full.adaptive->levels.back().markedCells==68,"the floor level of the fixture stores 68 requests");
  check(floorPassing>0,"the fixture marks floor cells whose width is a rounding step above the floor");
  check(coarserMarked>0,"the fixture marks cells coarser than the floor at the floor level");
  // A: those cells make no request. A cell marked and requested at an earlier level is refined at
  // the next one, so every marked coarser cell of the floor level is a new request, and nothing else is.
  check(requests==full.adaptive->levels[1].markedCells+coarserMarked,
        "the floor level's requests are its marked cells coarser than the floor; floor-sized cells make none");
  // The budget is exactly the real requests: the run ends with its assessment, as at 8,192.
  const auto exact=cryo::plate::detail::simulateAdaptivePlateWithRequestLimit(input,requests+sourceRequests);
  check(exact.ok && exact.adaptive && exact.adaptive->levels.size()==3 &&
        exact.adaptive->meshFingerprint==full.adaptive->meshFingerprint &&
        exact.adaptive->levels.back().markedCells==requests && !hasWarning(exact,"E16_RESOURCE_LIMIT") &&
        hasWarning(exact,"E16_RESOLUTION_UNMET") && exact.adaptive->resolutionReason==full.adaptive->resolutionReason &&
        exact.Tmax==full.Tmax,
        "a floor-sized cell makes no request: a budget of the real requests ends the floor level with its assessment");
  // B: a budget that real requests exhaust at the floor level still ends with the assessment,
  // because no level below the floor can use them.
  const size_t floorLevelRequests=requests-full.adaptive->levels[1].markedCells;
  check(floorLevelRequests>0,"the floor level makes real requests");
  const auto short1=cryo::plate::detail::simulateAdaptivePlateWithRequestLimit(input,requests+sourceRequests-1);
  const auto expected=cryo::plate::assessAdaptiveResolution(short1.adaptive?short1.adaptive->levels:
      std::vector<cryo::AdaptiveResolutionLevel>{},policy.temperatureTolerance);
  check(short1.ok && short1.adaptive && short1.adaptive->levels.size()==3 &&
        short1.adaptive->meshFingerprint==full.adaptive->meshFingerprint &&
        short1.adaptive->levels.back().markedCells==requests-1 && !hasWarning(short1,"E16_RESOURCE_LIMIT") &&
        hasWarning(short1,"E16_RESOLUTION_UNMET") && short1.adaptive->resolutionReason==expected.reason &&
        short1.adaptive->resolution==cryo::AdaptiveResolutionState::BudgetExhausted,
        "a budget exhausted at the floor level ends with the Resolution assessment, not E16_RESOURCE_LIMIT");
  // C: a budget exhausted above the floor still ends as a resource limit, with the latest
  // completed level retained.
  const size_t firstLevelRequests=full.adaptive->levels.front().markedCells;
  check(firstLevelRequests>1,"the first level makes more than one request");
  const auto above=cryo::plate::detail::simulateAdaptivePlateWithRequestLimit(input,firstLevelRequests+sourceRequests-1);
  bool resourceLimit=false;
  for(const auto& w:above.warnings)
    resourceLimit=resourceLimit || (w.code=="E16_RESOURCE_LIMIT" &&
        w.message=="Physical refinement request budget exhausted; all earlier requests and the latest completed level are retained.");
  check(above.ok && above.adaptive && above.adaptive->levels.size()==1 && resourceLimit &&
        above.adaptive->resolution==cryo::AdaptiveResolutionState::BudgetExhausted &&
        above.adaptive->levels.front().markedCells==firstLevelRequests-1,
        "a budget exhausted above the floor still ends E16_RESOURCE_LIMIT with the latest completed level");
}
} // namespace
int main() {
  namespace ad=cryo::conduction::adaptive;
  floorSizedRequests();
  thinFeatureAdaptive();
  thinFeatureMeasureOrder();
  adaptiveProbeCellWidths();
  adaptiveUniformThinParity();
  resolutionEvidence();
  retainedPhysicalTargets();
  markingFractionThreshold();
  ihsThermalComposition();
  proceduralBathSealMetrics();
  auto input=fixture();
  {
    cryo::IhsBlockSpec ihs{0,0,.008,.008,.5};
    const auto attachment=cryo::plate::describePlateSourceAttachment(input.load.sources[0],{0,0,0},{.008,.008,.008},ihs);
    check(attachment && attachment->surfaceId=="ihs" && attachment->min[2]==-.0005 && attachment->max[2]==-.0005,
          "authored source attachment uses exact IHS thickness independent of manual voxel size");
    auto side=input.load.sources[0];side.face=cryo::LoadFaceDir::PosX;
    const auto plateSide=cryo::plate::describePlateSourceAttachment(side,{0,0,0},{.008,.008,.008},ihs);
    check(plateSide && plateSide->surfaceId=="plate" && plateSide->min[0]==.008,
          "side source attachment keeps its actual plate-face coordinate");
    side.face=static_cast<cryo::LoadFaceDir>(-1);
    check(!cryo::plate::describePlateSourceAttachment(side,{0,0,0},{.008,.008,.008},ihs),
          "invalid uint8 face values refuse authored source attachment");
  }
  auto prep=cryo::plate::prepareAdaptivePlate(input,*input.discretization->adaptive);
  if(!prep.ok()){std::cerr<<prep.refusal->error.value_or("prep failed")<<'\n';return 1;}
  check(prep.cellCapacity.size()==prep.diffusion.mesh->cells.size(),"actual cell capacity");
  const auto& mesh=*prep.diffusion.mesh;
  close(std::accumulate(prep.cellCapacity.begin(),prep.cellCapacity.end(),0.0),.008*.008*.008*1e6,1e-7,"physical stored capacity");
  double topArea=0;
  for(size_t f=0;f<mesh.faces.size();++f) {
    const auto& face=mesh.faces[f];
    if(prep.diffusion.boundary[f].kind==ad::DiffusionBoundaryKind::Neumann)continue;
    prep.diffusion.boundary[f]={};
    if(face.b<0 && face.axis==2 && face.direction>0) {
      prep.diffusion.boundary[f]={ad::DiffusionBoundaryKind::Robin,300,1000,0};topArea+=face.area;
    }
  }
  const auto sol=ad::solveDiffusion(prep.diffusion);
  check(sol.ok(),sol.message.c_str());
  auto result=cryo::plate::publishAdaptivePlate(prep,sol);
  check(result.ok && result.adaptive && result.T.empty() && result.solid.empty() && result.grid.nx==0,"adaptive true field only");
  const double height=mesh.cells.back().bounds.max[2]-mesh.cells.front().bounds.min[2];
  close(result.TbaseAvg,300+1/(1000*topArea)+height/(10*topArea),2e-6,"slab bottom trace resistance");
  close(result.energyBalance.Qout,1,1e-7,"outward watts");
  check(result.contactSources && result.loadPlacements,"engine observables");
  close(result.contactSources->front().junctionTemp,result.TbaseAvg+100e-6/(.008*.008),1e-8,"lumped interface SI conversion");
  for(const auto& cell:result.adaptive->cells)check(cell.heatFlux.has_value(),"engine flux");
  auto publicResult=cryo::plate::simulatePlate(input,std::nullopt);
  check(publicResult.ok && publicResult.adaptive && publicResult.T.empty(),"public adaptive dispatch");
  auto replay=cryo::plate::simulatePlate(input,std::nullopt);
  check(replay.adaptive->meshFingerprint==publicResult.adaptive->meshFingerprint && replay.Tmax==publicResult.Tmax,"deterministic plate replay");
  {
    auto changed=prep;changed.input.load.sources[0].contactResistance=200;
    auto decorated=cryo::plate::publishAdaptivePlate(changed,sol);
    check(decorated.adaptive->physicalFingerprint!=result.adaptive->physicalFingerprint,
          "junction physics participates in physical result identity");
    for(bool duringSolve:{false,true}) {
      bool stopped=false;int preparing=0,solving=0;
      auto progress=[&](std::optional<double>,const std::string& note) {
        if(note=="adaptive geometry and physical assignments" && ++preparing==2 && !duringSolve)stopped=true;
        if(note=="adaptive solid diffusion" && ++solving==2 && duringSolve)stopped=true;
      };
      auto retained=cryo::plate::simulatePlate(input,std::nullopt,nullptr,progress,std::nullopt,std::nullopt,[&]{return stopped;});
      check(retained.ok && retained.adaptive && retained.adaptive->resolution==cryo::AdaptiveResolutionState::Cancelled,
            "mid-preparation/solve cancellation retains completed field with actual cancelled state");
      check(!retained.adaptive->levels.empty(),"cancel retained only a complete recorded level");
    }
    int geometryPasses=0;
    const auto allocateFailure=[&](std::optional<double>,const std::string& note) {
      if(note=="adaptive geometry and physical assignments" && ++geometryPasses==2)throw std::bad_alloc();
    };
    const auto retained=cryo::plate::simulatePlate(input,std::nullopt,nullptr,allocateFailure);
    check(geometryPasses==2 && retained.ok && retained.adaptive &&
          retained.adaptive->resolution==cryo::AdaptiveResolutionState::BudgetExhausted,
          "allocation failure at next-level preparation retains completed field with budget state");
    check(retained.adaptive->levels.size()==1 && !retained.adaptive->cells.empty(),
          "allocation failure retains only actually completed level and its solved leaves");
    bool resourceWarning=false;for(const auto& w:retained.warnings)resourceWarning=resourceWarning || w.code=="E16_RESOURCE_LIMIT";
    check(resourceWarning,"retained allocation failure exposes resource diagnostic");
    close(retained.energyBalance.Qout,1,1e-6,"allocation-retained completed field keeps physical energy ledger");
  }
  input.load.sources[0].x=.007;
  auto outside=cryo::plate::prepareAdaptivePlate(input,*input.discretization->adaptive);
  check(!outside.ok() && outside.refusal->warnings[0].code=="E16_ASSIGNMENT_UNRESOLVED","partial load never dropped");
  input=fixture();input.sourceBodies.push_back({"body",0,0,.008,.008,.004,2,cryo::PlateMaterial{"body",20,2000,500}});
  input.load.sources.clear();input.interfaces.push_back({"body","plate",100});
  auto body=cryo::plate::prepareAdaptivePlate(input,*input.discretization->adaptive);
  if(!body.ok()){std::cerr<<body.refusal->error.value_or("body prep")<<'\n';return 1;}
  auto bodySol=ad::solveDiffusion(body.diffusion);
  auto bodyResult=cryo::plate::publishAdaptivePlate(body,bodySol);
  check(bodyResult.ok && bodyResult.sourceBodies && bodyResult.sourceBodies->size()==1,"body result");
  close(bodyResult.totalPower,2,1e-12,"volumetric power preservation");
  close(bodyResult.energyBalance.Qout,2,1e-6,"body energy conservation");
  const auto& b=bodyResult.sourceBodies->front();
  close(b.interfaceDrop,2*100e-6/(.008*.008),1e-5,"independent contact flux times resistance");
  check(b.TpeakBody>b.TmatingAvg,"source body field and contact trace");
  {
    auto regional=input;
    regional.sourceBodies.front().regions.push_back({"hotspot",.002,.002,.001,.002,.002,.002,.5});
    auto regionPrep=cryo::plate::prepareAdaptivePlate(regional,*regional.discretization->adaptive);
    check(regionPrep.ok() && regionPrep.regionPlacements.size()==1,"physical volumetric source placement recorded");
    const auto regionalResult=cryo::plate::publishAdaptivePlate(regionPrep,ad::solveDiffusion(regionPrep.diffusion));
    check(regionalResult.ok && regionalResult.loadPlacements && regionalResult.loadPlacements->size()==1 &&
          regionalResult.loadPlacements->front().key=="body.hotspot" && regionalResult.loadPlacements->front().cellCount>0,
          "adaptive result publishes engine-owned body-region placement");
    close(regionalResult.loadPlacements->front().appliedPower,.5,1e-12,"regional watts preserved");
    close(regionalResult.energyBalance.Qout,2,1e-6,"regional plus residual body power fully conserved");
  }
  {
    auto contrast=input;contrast.material.k=400;contrast.sourceBodies[0].material->k=.1;
    auto layered=cryo::plate::prepareAdaptivePlate(contrast,*contrast.discretization->adaptive);
    check(layered.ok(),"high-contrast material preparation");
    const auto& cells=*layered.diffusion.mesh;
    double topArea=0;
    for(size_t f=0;f<cells.faces.size();++f) {
      layered.diffusion.boundary[f]={};
      if(cells.faces[f].b<0 && cells.faces[f].axis==2 && cells.faces[f].direction>0) {
        layered.diffusion.boundary[f]={ad::DiffusionBoundaryKind::Robin,300,1000,0};topArea+=cells.faces[f].area;
      }
    }
    auto solution=ad::solveDiffusion(layered.diffusion);
    check(solution.ok(),solution.message.c_str());
    auto r=cryo::plate::publishAdaptivePlate(layered,solution);
    close(r.energyBalance.Qout,2,1e-5,"4000-to-one material contrast energy balance");
    close(r.TbaseAvg,300+2/(1000*topArea)+2*static_cast<float>(.008)/(400*topArea),1e-4,
          "plate-side contact trace matches independent layered resistance");
    close(r.sourceBodies->front().interfaceDrop,2*100e-6/topArea,1e-4,"high-contrast independent contact resistance");
  }
  auto cancelled=cryo::plate::prepareAdaptivePlate(input,*input.discretization->adaptive,[]{return true;});
  check(!cancelled.ok() && !cancelled.geometryField,"no partial preparation on cancellation");
  input=fixture();input.discretization->adaptive->maxCells=1;
  auto budget=cryo::plate::simulatePlate(input,std::nullopt);
  check(!budget.ok && !budget.adaptive && budget.T.empty(),"deterministic mesh budget refusal");
  {
    auto multiple=fixture();multiple.discretization->adaptive->minCellSize=.0005;
    multiple.discretization->adaptive->maxRefinementPasses=3;
    multiple.load.sources={{.0004,.0004,.0005,.0005,1,"a"},
                           {.0015,.0015,.0004,.0004,1,"b"}};
    auto coarsePolicy=*multiple.discretization->adaptive;coarsePolicy.minCellSize=.004;
    auto coarse=cryo::plate::prepareAdaptivePlate(multiple,coarsePolicy);
    check(!coarse.ok() && coarse.refusal->warnings.front().code=="E16_GEOMETRY_UNRESOLVED",
          "source-induced trace overflow requests geometric refinement before advertising readiness");
    auto refined=cryo::plate::simulatePlate(multiple,std::nullopt);
    check(refined.ok && refined.adaptive,"automatic refinement resolves source-induced trace overflow");
  }
  localizedReference();
  radialReference();
  {
    auto sample=fixture();sample.mesh=cryo::plate::generateSamplePlate();
    sample.material.k=390;sample.hCoolant=5000;sample.Tcoolant=250;
    sample.wettedMode=cryo::WettedMode::InternalChannels;
    sample.load.sources={{.01,.01,.04,.04,200,"sample"}};
    sample.discretization->adaptive->minCellSize=.001;
    sample.discretization->adaptive->maxCells=600000;
    const auto automatic=cryo::plate::simulatePlate(sample,std::nullopt);
    check(automatic.ok && automatic.adaptive && automatic.adaptive->levels.size()>=2,
          "graded automatic sample reaches refined completed level with independently checked true residual");
    for(const auto& w:automatic.warnings)check(w.code!="E16_SOLVE_FAILED","valid graded sample does not stop on recursive/true residual drift");
  }
  std::cout<<"adaptive plate preparation, slab, sources/contact, dispatch and failure tests passed\n";
}
