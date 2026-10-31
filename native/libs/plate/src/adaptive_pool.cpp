#include "cryo/plate/adaptive_pool.hpp"
#include "cryo/plate/channels/correlations.hpp"
#include "cryo/plate/channels/satTable.hpp"
#include "bath.hpp"
#include "bath_fluids.hpp"
#include "bath_ipa_props.hpp"
#include "bath_sat_table.hpp"
#include "flooded.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <new>
#include <stdexcept>

namespace cryo::plate {
namespace ad=conduction::adaptive;
namespace {
// Same lagged-wall safeguards/tolerances as the shipped flooded/bath closures.
constexpr double wallTolerance=.05, dutyTolerance=.01, nucleateRelaxation=.4, safeguardRelaxation=.25;
constexpr int naturalOuterIterations=24; // healthy slow-contraction IPA fixed point; Uniform cap is unchanged
bool positive(double x){return std::isfinite(x)&&x>0;}
double exchangeArea(const AdaptivePlatePreparation& prep,size_t face) {
  return prep.geometryField->patches[face].exchangeArea.value_or(prep.diffusion.mesh->faces[face].area);
}
bool validTable(const SatTable& table) {
  const size_t n=table.P.size();if(n<2)return false;
  for(size_t i=0;i<n;++i)if(!positive(table.P[i]) || (i && !(table.P[i]>table.P[i-1])))return false;
  for(const auto* column:{&table.Tbubble,&table.Tdew,&table.hF,&table.hG,&table.rhoF,&table.rhoG,
                          &table.muF,&table.muG,&table.kF,&table.kG,&table.cpF,&table.cpG,&table.sigma}) {
    if(column->size()!=n || !std::all_of(column->begin(),column->end(),[](double value){return std::isfinite(value);}))return false;
  }
  for(size_t i=0;i<n;++i)if(!positive(table.Tbubble[i]) || !positive(table.Tdew[i]) ||
      !(table.hG[i]>table.hF[i]) || !positive(table.rhoG[i]) || !(table.rhoF[i]>table.rhoG[i]) ||
      !positive(table.cpF[i]) || table.cpG[i]<0 || table.sigma[i]<0 ||
      table.muF[i]<0 || table.muG[i]<0 || table.kF[i]<0 || table.kG[i]<0)return false;
  return true;
}
void fail(AdaptivePoolOutcome& out,const char* code,const std::string& message) {
  out.ok=false;out.error=message;out.warnings.push_back({code,WarningSeverity::Critical,message});
}
double wetFraction(const ad::Face& face,double level) {
  if(face.axis==2)return face.center[2]<=level?1:0;
  return std::clamp((level-face.bounds.min[2])/(face.bounds.max[2]-face.bounds.min[2]),0.0,1.0);
}
// Exact piecewise-linear volume below a world level on the sealed physical void cells.
double volumeBelow(const AdaptivePlatePreparation& prep,double level) {
  double volume=0;
  for(size_t c=0;c<prep.partition->cells.size();++c)if(!prep.solid[c]&&!prep.exteriorVoid[c]) {
    const auto& b=prep.partition->cells[c].bounds;
    volume+=(b.max[0]-b.min[0])*(b.max[1]-b.min[1])*std::clamp(level-b.min[2],0.0,b.max[2]-b.min[2]);
  }
  return volume;
}
// Qualified initial natural-convection geometry: one rectangular horizontal cavity floor.
// Refuse other geometries rather than substituting a bbox for actual A/P.
double horizontalLength(const AdaptivePlatePreparation& prep,const AdaptivePoolState& state,double floor) {
  double area=0,x0=std::numeric_limits<double>::infinity(),y0=x0,x1=-x0,y1=-x0;
  for(size_t f=0;f<prep.diffusion.mesh->faces.size();++f) {
    const auto& face=prep.diffusion.mesh->faces[f];
    if(!prep.coolantFace[f] || !(state.wetFraction[f]>0) || face.axis!=2)continue;
    if(face.direction!=1 || face.center[2]!=floor)return 0;
    area+=exchangeArea(prep,f);
    x0=std::min(x0,face.bounds.min[0]);y0=std::min(y0,face.bounds.min[1]);
    x1=std::max(x1,face.bounds.max[0]);y1=std::max(y1,face.bounds.max[1]);
  }
  const double box=(x1-x0)*(y1-y0),perimeter=2*((x1-x0)+(y1-y0));
  if(!positive(box)||!positive(perimeter)||std::abs(area-box)>1e-10*box)return 0;
  return area/perimeter;
}
AdaptivePoolOutcome solve(AdaptivePlatePreparation prep,const std::optional<SatTable>& supplied,
                         const std::function<bool()>& cancelled,const AdaptivePoolObserver& observe) {
  AdaptivePoolOutcome out;out.preparation=std::move(prep);
  auto& p=out.preparation;auto& state=out.state;
  const auto stop=[&]{return cancelled&&cancelled();};
  if(stop()){fail(out,"E16_CANCELLED","Adaptive pool preparation cancelled.");return out;}
  if(!p.ok() || !p.diffusion.mesh || p.coolantFace.size()!=p.diffusion.mesh->faces.size() ||
      p.geometryField->patches.size()!=p.diffusion.mesh->faces.size() ||
      p.diffusion.boundary.size()!=p.diffusion.mesh->faces.size()) {
    fail(out,"E16_PREPARATION_INVALID","Adaptive pool needs a prepared physical coolant mask.");return out;
  }
  for(size_t f=0;f<p.diffusion.mesh->faces.size();++f)
    if(!std::isfinite(exchangeArea(p,f)) || exchangeArea(p,f)<0) {
      fail(out,"E16_PREPARATION_INVALID","Physical pool exchange areas must be finite and nonnegative.");return out;
    }
  const auto& input=p.input;
  state.bath=input.wettedMode==WettedMode::Bath;
  if(!state.bath && input.wettedMode!=WettedMode::FloodedPool) {
    fail(out,"E16_PREPARATION_INVALID","Adaptive pool closure requires pool or bath mode.");return out;
  }
  if(input.channels || !input.sourceBodies.empty() || input.ihsBlock ||
      std::any_of(input.load.sources.begin(),input.load.sources.end(),[](const auto& source){return source.tec.has_value();})) {
    fail(out,"E16_ADAPTIVE_UNAVAILABLE","Adaptive pool/bath currently excludes channels, source bodies, IHS and TEC compositions.");return out;
  }
  std::optional<SatTable> table=supplied;
  double floor=std::numeric_limits<double>::infinity(),top=-floor;
  for(size_t c=0;c<p.diffusion.mesh->cells.size();++c) {
    floor=std::min(floor,p.diffusion.mesh->cells[c].bounds.min[2]);
    top=std::max(top,p.diffusion.mesh->cells[c].bounds.max[2]);
  }
  if(state.bath) {
    if(!input.bath){fail(out,"BATH_SOURCE_MISSING","Adaptive bath has no resolved physical reservoir.");return out;}
    const auto& bath=*input.bath;state.family=bath.family;state.fluid=bath.fluid;
    if(bath.loop && *bath.loop!=BathLoop::Open && *bath.loop!=BathLoop::Closed) {
      fail(out,"BATH_LOOP_INVALID","Unknown bath vapor-loop mode.");return out;
    }
    state.loopClosed=bath.loop.value_or(BathLoop::Open)==BathLoop::Closed;
    if(state.family==BathFamily::NaturalConvection && (state.loopClosed || state.fluid!="IPA")) {
      fail(out,"BATH_LOOP_INVALID","Adaptive natural-convection bath supports open IPA only.");return out;
    }
    if(state.family!=BathFamily::NaturalConvection && state.family!=BathFamily::NucleatePool) {
      fail(out,"E16_PREPARATION_INVALID","Unknown bath family.");return out;
    }
    state.pressure=bath.pressure.value_or(BATH_DEFAULT_PRESSURE);
    if(state.family==BathFamily::NucleatePool) {
      if(bathPressureFloorVerdict(state.fluid,state.pressure)==BathFloorVerdict::Below) {
        fail(out,"BATH_BELOW_FLUID_FLOOR","Bath pressure is below the fluid's supported liquid floor.");return out;
      }
      if(bathPressureFloorVerdict(state.fluid,state.pressure)==BathFloorVerdict::Near)
        out.warnings.push_back({"BATH_NEAR_FLUID_FLOOR",WarningSeverity::Info,"Bath pressure is near its supported liquid floor."});
      if(!table)table=bathSatTableFor(state.fluid);
    } else {
      state.TfluidRef=bath.bathTemp.value_or(BATH_DEFAULT_TBATH);
      if(!positive(state.TfluidRef)){fail(out,"E16_PREPARATION_INVALID","Bath temperature must be finite positive kelvin.");return out;}
      state.rhoLiquid=ipaLiquidStateAt(state.TfluidRef).rho;
    }
  } else {
    if(!input.flooded){out.warnings.push_back(floodedSourceMissing());out.error=out.warnings.back().message;return out;}
    if(input.flooded->chargeInverse || input.flooded->jet) {
      fail(out,"E16_ADAPTIVE_UNAVAILABLE","Adaptive flooded pool currently requires prescribed level without charge inverse or jet credit.");return out;
    }
    state.fluid=input.flooded->refrigerant;state.pressure=input.flooded->pressure;
  }
  if(state.fluid.empty()){fail(out,"E16_PREPARATION_INVALID","Pool/bath fluid identity is required.");return out;}
  if(state.family==BathFamily::NucleatePool) {
    if(!table || !validTable(*table) || !positive(state.pressure) || !positive(table->Pcrit) || !positive(table->molarMass)) {
      fail(out,state.bath?"BATH_TABLE_MISSING":"FLOODED_TABLE_MISSING","Adaptive pool requires a valid saturation table at its prescribed pressure.");return out;
    }
    SatInterp interp(*table);const auto sat=interp.at(state.pressure);
    if(interp.clampedLow()||interp.clampedHigh()) {
      fail(out,state.bath?"BATH_TABLE_MISSING":"FLOODED_TABLE_MISSING",
           "Prescribed pool pressure lies outside its saturation-table range; rebuild the property source.");return out;
    }
    state.TfluidRef=sat.Tdew;state.rhoLiquid=sat.rhoF;state.hfg=sat.hfg;state.pr=state.pressure/table->Pcrit;
    state.qCHF=zuberCHF(sat.rhoF,sat.rhoG,sat.hfg,sat.sigma);
    if(!positive(state.TfluidRef)||!positive(state.rhoLiquid)||!positive(state.hfg) || !std::isfinite(state.qCHF) || state.qCHF<0 || !(state.pr>0 && state.pr<1)) {
      fail(out,"E16_PREPARATION_INVALID","Pool saturation state is not finite and physical.");return out;
    }
    if(state.pr<COOPER_PR_FLOOR || state.pr>.9 || table->molarMass*1000<2 || table->molarMass*1000>200)
      out.warnings.push_back(cooperRange());
  }
  if(state.bath) {
    if(!p.partition || p.solid.size()!=p.partition->cells.size() || p.exteriorVoid.size()!=p.solid.size()) {
      fail(out,"BATH_NO_INTERIOR_VOID","Adaptive bath requires a sealed physical cavity partition.");return out;
    }
    floor=std::numeric_limits<double>::infinity();top=-floor;
    for(size_t c=0;c<p.partition->cells.size();++c)if(!p.solid[c]&&!p.exteriorVoid[c]) {
      floor=std::min(floor,p.partition->cells[c].bounds.min[2]);top=std::max(top,p.partition->cells[c].bounds.max[2]);
    }
    if(!std::isfinite(floor)||!(top>floor)){fail(out,"BATH_NO_INTERIOR_VOID","No sealed interior cavity is resolved.");return out;}
    const auto& poured=input.bath->poured;
    if((poured.volumeM3 && !std::isfinite(*poured.volumeM3)) || (poured.massKg && !std::isfinite(*poured.massKg))) {
      fail(out,"E16_PREPARATION_INVALID","Poured bath inventory must be finite.");return out;
    }
    const bool volume=poured.volumeM3&&*poured.volumeM3>0,mass=poured.massKg&&*poured.massKg>0;
    if(volume&&mass)out.warnings.push_back({"BATH_POURED_AMBIGUOUS",WarningSeverity::Info,"Both poured volume and mass are present; volume takes precedence."});
    const double target=volume?*poured.volumeM3:mass?*poured.massKg/state.rhoLiquid:0;
    state.mPoured=volume?target*state.rhoLiquid:mass?*poured.massKg:0;
    if(!std::isfinite(target) || !std::isfinite(state.mPoured)) {
      fail(out,"E16_PREPARATION_INVALID","Poured bath inventory is not representable.");return out;
    }
    if(!(target>0)){fail(out,"BATH_EMPTY","Poured bath inventory is empty.");return out;}
    const double capacity=volumeBelow(p,top);
    if(target>=capacity) {
      state.levelHeight=top;
      out.warnings.push_back({"BATH_OVERFILLED",WarningSeverity::Warning,"Poured inventory fills the resolved cavity; excess liquid is not represented."});
    } else {
      std::vector<double> nodes{floor,top};
      for(size_t c=0;c<p.partition->cells.size();++c)if(!p.solid[c]&&!p.exteriorVoid[c]) {
        nodes.push_back(p.partition->cells[c].bounds.min[2]);nodes.push_back(p.partition->cells[c].bounds.max[2]);
      }
      std::sort(nodes.begin(),nodes.end());nodes.erase(std::unique(nodes.begin(),nodes.end()),nodes.end());
      for(size_t i=1;i<nodes.size();++i) {
        const double before=volumeBelow(p,nodes[i-1]),after=volumeBelow(p,nodes[i]);
        if(target<=after && after>before) {
          state.levelHeight=nodes[i-1]+(nodes[i]-nodes[i-1])*(target-before)/(after-before);break;
        }
      }
    }
    state.levelFraction=(state.levelHeight-floor)/(top-floor);
  } else {
    const double raw=input.floodLevel.value_or(.5);state.levelFraction=clampFloodLevel(raw);
    if(state.levelFraction!=raw)out.warnings.push_back(floodLevelClamped(raw,state.levelFraction));
    state.levelHeight=floor+(top-floor)*state.levelFraction;
  }
  const size_t nf=p.diffusion.mesh->faces.size();state.wetFraction.assign(nf,0);state.liquidH.assign(nf,0);
  double candidateArea=0;
  for(size_t f=0;f<nf;++f)if(p.coolantFace[f]) {
    const auto& face=p.diffusion.mesh->faces[f];
    if(face.b>=0 || p.diffusion.boundary[f].kind==ad::DiffusionBoundaryKind::Neumann) {
      fail(out,"E16_PREPARATION_INVALID","Pool coolant mask overlaps an interior or loaded source patch.");return out;
    }
    candidateArea+=exchangeArea(p,f);state.wetFraction[f]=wetFraction(face,state.levelHeight);
    state.submergedArea+=exchangeArea(p,f)*state.wetFraction[f];
  }
  if(!(candidateArea>0)){out.warnings.push_back(floodedNoWetted());out.error=out.warnings.back().message;return out;}
  const double vaporH=state.bath?0:input.floodVaporH.value_or(0);
  if(!std::isfinite(vaporH)||vaporH<0){fail(out,"E16_PREPARATION_INVALID","Vapor coefficient must be finite and nonnegative.");return out;}
  if(!(state.submergedArea>0) && !(vaporH>0)){out.warnings.push_back(floodedNoWetted());out.error=out.warnings.back().message;return out;}
  if(!(state.submergedArea>0))out.warnings.push_back(floodedNoSubmerged());
  const bool natural=state.bath&&state.family==BathFamily::NaturalConvection;
  const double vertical=state.levelHeight-floor;
  const double horizontal=natural?horizontalLength(p,state,floor):0;
  if(natural && !positive(horizontal)){fail(out,"E16_GEOMETRY_UNRESOLVED","Natural-convection bath requires one resolved rectangular horizontal cavity floor.");return out;}
  const int outerLimit=natural?naturalOuterIterations:FLOODED_MAX_OUTER;
  const double prefactor=natural?0:cooperPoolH(state.pr,table->molarMass*1000,1);
  std::vector<double> wall(nf,state.TfluidRef+BATH_NAT_BOOTSTRAP_DT),bestH;
  ad::DiffusionResult best;std::vector<ad::DiffusionBoundary> bestBoundary;
  double bestNorm=std::numeric_limits<double>::infinity(),previousNorm=bestNorm,previousDuty=0;
  int growth=0;bool converged=false;
  for(int iteration=0;iteration<outerLimit;++iteration) {
    state.outerIterations=iteration+1;
    if(stop()){fail(out,"E16_CANCELLED","Adaptive pool closure cancelled.");return out;}
    auto h=state.liquidH;
    for(size_t f=0;f<nf;++f)if(p.coolantFace[f]) {
      const auto& face=p.diffusion.mesh->faces[f];const double dT=wall[f]-state.TfluidRef;
      if(state.wetFraction[f]>0) {
        if(natural && dT>0) {
          const auto props=ipaLiquidStateAt((wall[f]+state.TfluidRef)*.5);
          const double length=face.axis==2?horizontal:vertical;
          const double pr=props.mu*props.cp/props.k,nu=props.mu/props.rho;
          const double ra=rayleigh(props.beta,dT,length,pr,nu);
          h[f]=(face.axis==2?horizontalPlateNu(ra,face.direction>0):churchillChuVerticalNu(ra,pr))*props.k/length;
        } else if(!natural) {
          if(iteration==0)h[f]=cooperPoolH(state.pr,table->molarMass*1000,std::max(0.0,p.appliedPower)/state.submergedArea);
          else h[f]=dT>0?std::pow(prefactor*dT,1/.33)/dT:0;
        }
      }
      const double effective=(state.wetFraction[f]*h[f]+(1-state.wetFraction[f])*vaporH)*exchangeArea(p,f)/face.area;
      if(!std::isfinite(effective)||effective<0){fail(out,"E16_SOLVE_FAILED","Pool closure coefficient is not representable.");return out;}
      p.diffusion.boundary[f]={ad::DiffusionBoundaryKind::Robin,state.TfluidRef,effective,0};
    }
    auto field=ad::solveDiffusion(p.diffusion,cancelled);
    if(!field.ok()) {
      const char* code=field.status==ad::DiffusionStatus::Cancelled?"E16_CANCELLED":
          field.status==ad::DiffusionStatus::BudgetExceeded || field.status==ad::DiffusionStatus::AllocationFailed?"E16_RESOURCE_LIMIT":
          field.status==ad::DiffusionStatus::Invalid?"E16_PREPARATION_INVALID":"E16_SOLVE_FAILED";
      fail(out,code,field.message);return out;
    }
    double norm=0,duty=0;
    for(size_t f=0;f<nf;++f)if(p.coolantFace[f]&&state.wetFraction[f]>0) {
      norm=std::max(norm,std::abs(field.traceA[f]-wall[f]));
      duty+=h[f]*state.wetFraction[f]*exchangeArea(p,f)*(field.traceA[f]-state.TfluidRef);
    }
    if(!std::isfinite(norm)||!std::isfinite(duty)) {
      fail(out,"E16_SOLVE_FAILED","Pool wall exchange is not representable.");return out;
    }
    if(norm<bestNorm){bestNorm=norm;best=field;bestH=h;bestBoundary=p.diffusion.boundary;}
    const double dutyChange=std::abs(duty-previousDuty)/std::max(std::abs(duty),1e-12);
    if(observe)observe({iteration+1,norm,duty,dutyChange});
    if(iteration>0 && norm<wallTolerance && dutyChange<dutyTolerance) {
      converged=true;bestNorm=norm;best=std::move(field);bestH=std::move(h);bestBoundary=p.diffusion.boundary;break;
    }
    if(norm>previousNorm)++growth;else growth=0;
    const double relaxation=growth>=2?safeguardRelaxation:natural?1:nucleateRelaxation;
    for(size_t f=0;f<nf;++f)if(p.coolantFace[f])wall[f]+=relaxation*(field.traceA[f]-wall[f]);
    previousNorm=norm;previousDuty=duty;
  }
  if(!converged)out.warnings.push_back(state.bath?bathOuterNotConverged(bestNorm,outerLimit):floodedOuterNotConverged(bestNorm,outerLimit));
  state.closureConverged=converged;state.wallResidual=bestNorm;
  state.liquidH=std::move(bestH);p.diffusion.boundary=std::move(bestBoundary);p.input.Tcoolant=state.TfluidRef;
  for(size_t f=0;f<nf;++f)if(natural&&p.coolantFace[f]&&state.wetFraction[f]>0 &&
      !ipaInBand((best.traceA[f]+state.TfluidRef)*.5))state.ipaOutOfBand=true;
  out.solution=std::move(best);out.ok=out.solution.ok();return out;
}
} // namespace
AdaptivePoolOutcome solveAdaptivePool(AdaptivePlatePreparation prep,const std::optional<SatTable>& table,
                                      const std::function<bool()>& cancelled) {
  return solveAdaptivePool(std::move(prep),table,cancelled,{});
}
AdaptivePoolOutcome solveAdaptivePool(AdaptivePlatePreparation prep,const std::optional<SatTable>& table,
    const std::function<bool()>& cancelled,const AdaptivePoolObserver& observe) {
  try{return solve(std::move(prep),table,cancelled,observe);}
  catch(const std::bad_alloc&){AdaptivePoolOutcome out;fail(out,"E16_RESOURCE_LIMIT","Adaptive pool allocation failed.");return out;}
  catch(const std::exception& e){AdaptivePoolOutcome out;fail(out,"E16_PREPARATION_INVALID",e.what());return out;}
}
PlateSimResult publishAdaptivePool(const AdaptivePlatePreparation& prep,const ad::DiffusionResult& solution,
    const AdaptivePoolState& state,const std::vector<SimWarning>& warnings) {
  const auto invalid=[] {
    PlateSimResult failed;failed.error="Adaptive pool readouts are incomplete or not representable.";
    failed.Tmax=failed.TbaseAvg=failed.Rjc=std::numeric_limits<double>::quiet_NaN();
    failed.warnings.push_back({"E16_PREPARATION_INVALID",WarningSeverity::Critical,*failed.error});return failed;
  };
  if(!prep.ok() || prep.coolantFace.size()!=prep.diffusion.mesh->faces.size() ||
      state.wetFraction.size()!=prep.coolantFace.size() || state.liquidH.size()!=prep.coolantFace.size() ||
      solution.traceA.size()!=prep.coolantFace.size() || !std::isfinite(state.qCHF) ||
      !std::isfinite(state.mPoured))return invalid();
  auto result=publishAdaptivePlate(prep,solution);
  if(!result.ok)return result;
  if(result.provenance)result.provenance->audits.push_back({AuditLevel::OuterCHT,state.outerIterations,
      state.bath&&state.family==BathFamily::NaturalConvection?naturalOuterIterations:FLOODED_MAX_OUTER,state.wallResidual,state.closureConverged});
  result.warnings.insert(result.warnings.end(),warnings.begin(),warnings.end());
  double duty=0,peakFlux=0,peakSuperheat=0;
  for(size_t f=0;f<prep.diffusion.mesh->faces.size();++f)if(prep.coolantFace[f]&&state.wetFraction[f]>0) {
    const double dT=solution.traceA[f]-state.TfluidRef,q=state.liquidH[f]*dT;
    duty+=q*state.wetFraction[f]*exchangeArea(prep,f);
    peakFlux=std::max(peakFlux,q);peakSuperheat=std::max(peakSuperheat,dT);
  }
  if(!std::isfinite(duty)||!std::isfinite(peakFlux)||!std::isfinite(peakSuperheat))return invalid();
  if(state.bath) {
    BathSolveReadouts read;read.family=state.family;read.levelFraction=state.levelFraction;
    double solidMin=std::numeric_limits<double>::infinity();
    for(const auto& cell:prep.diffusion.mesh->cells)solidMin=std::min(solidMin,cell.bounds.min[2]);
    read.levelHeightM=state.levelHeight-solidMin;read.submergedArea=state.submergedArea;read.poolDuty=duty;
    read.mPoured=state.mPoured;read.rhoLiq=state.rhoLiquid;read.fluid=state.fluid;
    read.loopClosed=state.loopClosed;read.ipaFilmTOutOfBand=state.ipaOutOfBand;
    if(state.family==BathFamily::NaturalConvection)for(size_t f=0;f<state.wetFraction.size();++f)
      if(state.wetFraction[f]>0 && !ipaInBand((solution.traceA[f]+state.TfluidRef)*.5))read.ipaFilmTOutOfBand=true;
    if(state.family==BathFamily::NucleatePool) {
      read.Tsat=state.TfluidRef;read.hfg=state.hfg;read.peakWallSuperheat=peakSuperheat;
      read.peakQpp=peakFlux;read.qCHF=state.qCHF;read.pressurePa=state.pressure;read.pr=state.pr;
    } else read.Tbath=state.TfluidRef;
    auto decorated=decorateBathResult(read);result.bath=std::move(decorated.result);
    result.warnings.insert(result.warnings.end(),decorated.warnings.begin(),decorated.warnings.end());
  } else {
    const bool evaluable=positive(state.qCHF)&&state.submergedArea>0;
    result.solveForFloodedChf=PlateSimResult::SolveForFloodedChf{};
    result.solveForFloodedChf->evaluable=evaluable;
    result.solveForFloodedChf->ratio=evaluable?peakFlux/state.qCHF:0;
    if(evaluable&&peakFlux/state.qCHF>=.7)result.warnings.push_back(floodedChfMargin(peakFlux/state.qCHF,false,1));
  }
  return result;
}
} // namespace cryo::plate
