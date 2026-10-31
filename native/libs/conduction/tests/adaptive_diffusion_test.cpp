// Candidate box-operator verification only: no CAD topology or production claim.
#include "cryo/adaptive_diffusion.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <memory>
#include <vector>

using namespace cryo::conduction::adaptive;
namespace {
int failures=0;
void check(bool good,const char* text){if(!good){++failures;std::cerr<<"FAIL: "<<text<<'\n';}}
bool near(double x,double y,double tolerance=2e-9){return std::abs(x-y)<=tolerance*std::max({1.0,std::abs(x),std::abs(y)});}
std::shared_ptr<Mesh> mesh(bool refined=true) {
  MeshPolicy p{{{0,0,0},{1,1,1}},0.5,0.125,1000,{}};
  if(refined)p.regions={{"corner",{{0,0,0},{0.125,0.125,0.125}},0.125}};
  auto built=buildMesh(p);check(built.ok(),"mesh fixture builds");
  return std::make_shared<Mesh>(std::move(built.mesh));
}
std::array<double,3> center(const Cell& c){std::array<double,3> x{};for(size_t a=0;a<3;++a)x[a]=c.bounds.min[a]+(c.bounds.max[a]-c.bounds.min[a])*0.5;return x;}
double affine(const std::array<double,3>& x,const std::array<double,3>& g){return 2+x[0]*g[0]+x[1]*g[1]+x[2]*g[2];}
DiffusionInput affineInput(std::shared_ptr<const Mesh> m,const std::array<double,3>& gradient) {
  DiffusionInput in;in.mesh=std::move(m);in.conductivity=3;
  in.boundary.resize(in.mesh->faces.size());
  for(size_t f=0;f<in.mesh->faces.size();++f)if(in.mesh->faces[f].b<0)
    in.boundary[f]={DiffusionBoundaryKind::Dirichlet,affine(in.mesh->faces[f].center,gradient),0};
  return in;
}
void balance(const DiffusionInput& in,const DiffusionResult& r) {
  // Reconstruct free unknowns from published physical results, independently
  // checking that the reported residual belongs to the returned field.
  const size_t nc=in.mesh->cells.size(),nf=in.mesh->faces.size();
  const size_t split=static_cast<size_t>(std::count_if(in.contactResistance.begin(),
      in.contactResistance.end(),[](double v){return v>0;}));
  std::vector<double> published(nc+nf+split);
  std::copy(r.cellTemperature.begin(),r.cellTemperature.end(),published.begin());
  size_t next=nc+nf;
  for(size_t f=0;f<nf;++f) {
    published[nc+f]=r.traceA[f];
    if(!in.contactResistance.empty() && in.contactResistance[f]>0)published[next++]=r.traceB[f];
  }
  const auto& system=r.system;
  double trueResidual=0,rhsNorm=0;
  for(size_t row=0;row<system.rhs.size();++row) {
    double ax=0;
    for(size_t e=system.rowOffsets[row];e<system.rowOffsets[row+1];++e)
      ax+=system.values[e]*published[system.dofs[system.columns[e]]];
    trueResidual=std::hypot(trueResidual,system.rhs[row]-ax);
    rhsNorm=std::hypot(rhsNorm,system.rhs[row]);
  }
  check(trueResidual<=std::max(in.limits.absoluteTolerance,in.limits.relativeTolerance*rhsNorm),
        "published field independently satisfies free equations");
  check(near(trueResidual,r.residual,1e-12),"reported residual matches independently reconstructed field");
  std::vector<double> outflow(in.mesh->cells.size(),0);
  double boundaryFlow=0,input=0,maxInterface=0,maxCell=0;
  for(size_t f=0;f<in.mesh->faces.size();++f) {
    const auto& face=in.mesh->faces[f];outflow[face.a]+=r.fluxA[f];
    if(face.b>=0) {
      outflow[static_cast<size_t>(face.b)]+=r.fluxB[f];
      maxInterface=std::max(maxInterface,std::abs(r.fluxA[f]+r.fluxB[f]));
      check(near(r.fluxA[f]+r.fluxB[f],0),"interior flux equal/opposite from same energy");
    } else boundaryFlow+=r.fluxA[f];
  }
  for(size_t c=0;c<outflow.size();++c){const double p=in.cellPower.empty()?0:in.cellPower[c];input+=p;maxCell=std::max(maxCell,std::abs(outflow[c]-p));check(near(outflow[c],p),"each cell heat balance");}
  check(near(boundaryFlow,input),"global input equals exterior heat");
  std::cout<<"balance: max independent patch imbalance="<<maxInterface<<" W, max cell residual="
           <<maxCell<<" W, global="<<std::abs(boundaryFlow-input)<<" W\n";
}
void symmetric(const DiffusionResult& r) {
  const auto& a=r.system;const size_t n=a.rhs.size();
  for(size_t i=0;i<n;++i)for(size_t e=a.rowOffsets[i];e<a.rowOffsets[i+1];++e) {
    const size_t j=a.columns[e];double opposite=0;
    for(size_t k=a.rowOffsets[j];k<a.rowOffsets[j+1];++k)if(a.columns[k]==i)opposite=a.values[k];
    check(a.values[e]==opposite,"assembled reduced operator bit-symmetric");
  }
  std::vector<double> x(n);for(size_t i=0;i<n;++i)x[i]=std::sin(static_cast<double>(i)+0.5);
  double energy=0;
  for(size_t i=0;i<n;++i)for(size_t e=a.rowOffsets[i];e<a.rowOffsets[i+1];++e)energy+=x[i]*a.values[e]*x[a.columns[e]];
  check(energy>0,"nonconstant trial has positive quadratic energy");
  // Independent dense Cholesky on these small fixtures verifies every pivot,
  // rather than relying on one positive trial energy or PCG's sampled directions.
  std::vector<double> factor(n*n,0);
  for(size_t i=0;i<n;++i)for(size_t e=a.rowOffsets[i];e<a.rowOffsets[i+1];++e)
    factor[i*n+a.columns[e]]=a.values[e];
  for(size_t i=0;i<n;++i)for(size_t j=0;j<=i;++j) {
    double value=factor[i*n+j];for(size_t k=0;k<j;++k)value-=factor[i*n+k]*factor[j*n+k];
    if(i==j) {
      check(value>0 && std::isfinite(value),"anchored operator has positive Cholesky pivots");
      if(!(value>0))return;
      factor[i*n+j]=std::sqrt(value);
    } else factor[i*n+j]=value/factor[j*n+j];
  }
}
void failed(const DiffusionResult& r,DiffusionStatus s) {
  check(r.status==s && !r.ok(),"failure status is explicit");
  check(r.cellTemperature.empty() && r.fluxA.empty() && r.traceA.empty() && r.system.values.empty() &&
        r.meshFingerprint.empty(),"failure/cancel publishes no partial field or matrix");
}
}
int main() {
  const auto adaptive=mesh();
  for(const std::array<double,3> gradient: {std::array<double,3>{0.7,-0.4,0.2},std::array<double,3>{0,1,0}}) {
    auto in=affineInput(adaptive,gradient);const auto r=solveDiffusion(in);
    check(r.ok(),"adaptive affine patch converges");
    if(!r.ok()){std::cerr<<r.message<<'\n';continue;}
    symmetric(r);balance(in,r);
    bool transition=false;
    for(size_t c=0;c<adaptive->cells.size();++c)
      check(near(r.cellTemperature[c],affine(center(adaptive->cells[c]),gradient)),"cell-centred affine field reproduced");
    for(size_t f=0;f<adaptive->faces.size();++f) {
      const auto& face=adaptive->faces[f];
      check(near(r.traceA[f],affine(face.center,gradient)),"affine face trace reproduced");
      check(near(r.fluxA[f],-in.conductivity*face.area*gradient[face.axis]*face.direction),"affine physical patch flux exact");
      if(face.b>=0 && adaptive->cells[face.a].level!=adaptive->cells[static_cast<size_t>(face.b)].level) {
        transition=true;
        if(gradient[0]==0 && face.axis==0)check(near(r.fluxA[f],0),"tangential-only field has zero coarse/fine normal flux");
      }
    }
    check(transition,"affine fixture exercises coarse/fine patches");
    const auto replay=solveDiffusion(in);
    check(replay.ok() && replay.cellTemperature==r.cellTemperature && replay.fluxA==r.fluxA &&
          replay.system.values==r.system.values && replay.iterations==r.iterations,"serial solve bit-replays");
  }
  // Aligned two-material slab with a contact jump, lateral insulation and exact
  // imposed face temperatures. Bulk and contact resistances must not be counted twice.
  auto uniformSlab=mesh(false);
  MeshPolicy contactPolicy{{{0,0,0},{1,1,1}},0.5,0.125,1000,
    {{"contact-side",{{0.375,0,0},{0.5,0.25,0.25}},0.125}}};
  const auto contactMesh=buildMesh(contactPolicy);
  check(contactMesh.ok(),"coarse/fine contact mesh builds");
  auto refinedSlab=std::make_shared<Mesh>(contactMesh.mesh);
  bool splitTransition=false;
  for(const auto& f:refinedSlab->faces)if(f.b>=0 && f.axis==0 && f.center[0]==0.5 &&
      refinedSlab->cells[f.a].level!=refinedSlab->cells[static_cast<size_t>(f.b)].level)splitTransition=true;
  check(splitTransition,"contact fixture includes nonconforming interface patches");
  for(const auto& slab:{uniformSlab,refinedSlab}) for(double resistance:{0.0,0.25}) {
    DiffusionInput in;in.mesh=slab;in.cellConductivity.resize(slab->cells.size());
    in.boundary.resize(slab->faces.size());in.contactResistance.assign(slab->faces.size(),0);
    for(size_t c=0;c<slab->cells.size();++c)in.cellConductivity[c]=center(slab->cells[c])[0]<0.5?2:4;
    for(size_t f=0;f<slab->faces.size();++f) {
      const auto& face=slab->faces[f];
      if(face.axis==0 && face.b<0)in.boundary[f]={DiffusionBoundaryKind::Dirichlet,face.direction<0?10.0:0.0,0};
      if(face.axis==0 && face.b>=0 && face.center[0]==0.5)in.contactResistance[f]=resistance;
    }
    const auto r=solveDiffusion(in);check(r.ok(),"two-material/contact slab converges");
    if(!r.ok()){std::cerr<<r.message<<'\n';continue;}
    balance(in,r);symmetric(r);
    const double flux=10/(0.5/2+resistance+0.5/4);
    for(size_t c=0;c<slab->cells.size();++c) {
      const double x=center(slab->cells[c])[0];
      const double expected=x<0.5?10-flux*x/2:flux*(1-x)/4;
      check(near(r.cellTemperature[c],expected),"analytic layered resistance temperature");
    }
    for(size_t f=0;f<slab->faces.size();++f) {
      const auto& face=slab->faces[f];
      check(near(r.fluxA[f],face.axis==0?flux*face.area*face.direction:0),"analytic slab normal heat flux");
      if(in.contactResistance[f]>0)
        check(near(r.traceA[f]-r.traceB[f],flux*resistance),"contact jump follows area-specific resistance law");
    }
  }
  DiffusionInput robin;robin.mesh=adaptive;robin.cellPower.assign(adaptive->cells.size(),0);
  robin.cellPower[0]=1;robin.boundary.resize(adaptive->faces.size());
  for(size_t f=0;f<adaptive->faces.size();++f)if(adaptive->faces[f].b<0)
    robin.boundary[f]={DiffusionBoundaryKind::Robin,2,3};
  const auto cooled=solveDiffusion(robin);check(cooled.ok(),"positive Robin source solve converges");
  if(cooled.ok()) {
    balance(robin,cooled);symmetric(cooled);
    for(size_t f=0;f<adaptive->faces.size();++f)if(adaptive->faces[f].b<0)
      check(near(cooled.fluxA[f],3*adaptive->faces[f].area*(cooled.traceA[f]-2)),"Robin flux from trace matches reservoir exchange");
  }
  // Cavity boundaries and heat-input patches use the same physical-face contract.
  const auto full=mesh(false);
  std::vector<uint8_t> occupied(full->cells.size(),1);occupied.front()=0;
  const auto extracted=extractActiveMesh(*full,occupied);
  check(extracted.ok(),"active solid subset builds");
  if(extracted.ok()) {
    auto cavity=affineInput(std::make_shared<const Mesh>(extracted.mesh),{.3,-.2,.5});
    const auto solved=solveDiffusion(cavity);
    check(solved.ok(),"affine solid with exposed cavity solves");
    if(solved.ok()) {
      balance(cavity,solved);
      for(size_t c=0;c<cavity.mesh->cells.size();++c)
        check(near(solved.cellTemperature[c],affine(center(cavity.mesh->cells[c]),{.3,-.2,.5})),
              "cavity faces retain affine consistency");
    }
  }
  auto neumann=affineInput(mesh(false),{0,0,0});
  for(size_t f=0;f<neumann.mesh->faces.size();++f) {
    const auto& face=neumann.mesh->faces[f];
    if(face.b<0 && face.axis==0 && face.direction<0)
      neumann.boundary[f]={DiffusionBoundaryKind::Neumann,0,0,face.area};
  }
  const auto heatedBoundary=solveDiffusion(neumann);
  check(heatedBoundary.ok(),"inward Neumann patch power with independent cooling anchor solves");
  if(heatedBoundary.ok()) {
    balance(neumann,heatedBoundary);
    for(size_t f=0;f<neumann.mesh->faces.size();++f)
      if(neumann.boundary[f].kind==DiffusionBoundaryKind::Neumann)
        check(near(heatedBoundary.fluxA[f],-neumann.boundary[f].power),"Neumann sign is outward minus input");
  }
  // Non-affine, asymmetric manufactured field. These three candidate runs are
  // a convergence sanity check, not a qualified error estimator or gamma gate.
  const auto manufactured=[](const std::array<double,3>& x){
    return 2+x[0]*x[0]+x[0]*x[1]+0.3*x[1]*x[1]+0.2*x[2];
  };
  std::vector<double> errors;
  for(double h:{0.5,0.25,0.125}) {
    MeshPolicy policy{{{0,0,0},{1,1,1}},h,h/2,10000,
      {{"asymmetric-patch",{{0.125,0.25,0.125},{0.375,0.5,0.375}},h/2}}};
    const auto built=buildMesh(policy);check(built.ok(),"manufactured refinement mesh builds");
    if(!built.ok())continue;
    DiffusionInput in;in.mesh=std::make_shared<Mesh>(built.mesh);in.conductivity=2;
    in.cellPower.resize(in.mesh->cells.size());in.boundary.resize(in.mesh->faces.size());
    for(size_t c=0;c<in.mesh->cells.size();++c)in.cellPower[c]=-2.6*in.conductivity*in.mesh->cells[c].volume;
    for(size_t f=0;f<in.mesh->faces.size();++f)if(in.mesh->faces[f].b<0)
      in.boundary[f]={DiffusionBoundaryKind::Dirichlet,manufactured(in.mesh->faces[f].center),0};
    const auto r=solveDiffusion(in);check(r.ok(),"manufactured non-affine solve converges");
    if(!r.ok()){std::cerr<<r.message<<'\n';continue;}
    balance(in,r);
    double squared=0;
    for(size_t c=0;c<in.mesh->cells.size();++c){
      const double difference=r.cellTemperature[c]-manufactured(center(in.mesh->cells[c]));
      squared+=in.mesh->cells[c].volume*difference*difference;
    }
    errors.push_back(std::sqrt(squared));
    std::cout<<"manufactured h="<<h<<" m, cells="<<in.mesh->cells.size()
             <<", volume-weighted L2="<<errors.back()<<" K, free residual="<<r.residual<<" W\n";
  }
  check(errors.size()==3,"three manufactured refinement levels completed");
  if(errors.size()==3)check(errors[1]<0.8*errors[0] && errors[2]<0.8*errors[1],
                           "asymmetric non-affine field error decreases materially under refinement");
  DiffusionInput unanchored;unanchored.mesh=adaptive;
  failed(solveDiffusion(unanchored),DiffusionStatus::Unanchored);
  unanchored.boundary.resize(adaptive->faces.size());
  for(size_t f=0;f<adaptive->faces.size();++f)if(adaptive->faces[f].b<0)
    unanchored.boundary[f]={DiffusionBoundaryKind::Robin,2,0};
  failed(solveDiffusion(unanchored),DiffusionStatus::Unanchored);
  auto invalid=robin;invalid.conductivity=0;failed(solveDiffusion(invalid),DiffusionStatus::Invalid);
  invalid=robin;invalid.cellPower[0]=NAN;failed(solveDiffusion(invalid),DiffusionStatus::Invalid);
  invalid=robin;invalid.contactResistance.assign(adaptive->faces.size(),0);
  invalid.contactResistance[0]=-1;failed(solveDiffusion(invalid),DiffusionStatus::Invalid);
  invalid=robin;invalid.boundary[0].kind=static_cast<DiffusionBoundaryKind>(99);
  failed(solveDiffusion(invalid),DiffusionStatus::Invalid);
  auto budget=robin;budget.limits.maxDofs=1;failed(solveDiffusion(budget),DiffusionStatus::BudgetExceeded);
  budget=robin;budget.limits.maxNonzeros=1;failed(solveDiffusion(budget),DiffusionStatus::BudgetExceeded);
  budget=robin;budget.limits.maxDofs=adaptive->cells.size()+adaptive->faces.size();
  budget.contactResistance.assign(adaptive->faces.size(),0);
  for(size_t f=0;f<adaptive->faces.size();++f)if(adaptive->faces[f].b>=0){budget.contactResistance[f]=1;break;}
  failed(solveDiffusion(budget),DiffusionStatus::BudgetExceeded);
  budget=robin;budget.limits.maxIterations=1;failed(solveDiffusion(budget),DiffusionStatus::NotConverged);
  failed(solveDiffusion(robin,[]{return true;}),DiffusionStatus::Cancelled);
  int checkpoints=0;
  const auto counted=solveDiffusion(robin,[&]{++checkpoints;return false;});
  check(counted.ok(),"noncancelling control callback preserves completion");
  int seen=0;failed(solveDiffusion(robin,[&]{return ++seen==checkpoints-1;}),DiffusionStatus::Cancelled);
  check(seen==checkpoints-1,"cancellation after solving rejects publication");
  auto malformed=std::make_shared<Mesh>(*adaptive);malformed->faces.front().a=static_cast<uint32_t>(malformed->cells.size());
  invalid=robin;invalid.mesh=malformed;failed(solveDiffusion(invalid),DiffusionStatus::Invalid);
  malformed=std::make_shared<Mesh>(*adaptive);malformed->cells.push_back(malformed->cells[0]);
  invalid=robin;invalid.mesh=malformed;invalid.cellPower.clear();failed(solveDiffusion(invalid),DiffusionStatus::Invalid);
  malformed=std::make_shared<Mesh>(*adaptive);malformed->faces.front().center[0]+=0.01;
  invalid=robin;invalid.mesh=malformed;failed(solveDiffusion(invalid),DiffusionStatus::Invalid);
  // Counterexample: matching area and first moment do not certify a face tiling.
  // Two central strips double-cover part of x=0 while omitting the top/bottom strips.
  // They have total area 1 and centroid (y,z)=(.5,.5), so the old moment-only
  // admission accepted them as a full cube side.
  const auto cube=buildMesh({{{0,0,0},{1,1,1}},1,1,10,{}});
  check(cube.ok(),"overlap counterexample cube builds");
  auto overlapMesh=std::make_shared<Mesh>(cube.mesh);
  auto left=std::find_if(overlapMesh->faces.begin(),overlapMesh->faces.end(),
      [](const Face& face){return face.axis==0 && face.direction<0;});
  if(left!=overlapMesh->faces.end()) {
    Face first=*left;
    first.bounds.min={0,0,1.0/6};first.bounds.max={0,.75,5.0/6};
    first.center={0,.375,.5};first.area=.75*(5.0/6-1.0/6);
    Face second=first;second.bounds.min[1]=.25;second.bounds.max[1]=1;second.center[1]=.625;
    *left=first;overlapMesh->faces.push_back(second);
    DiffusionInput overlapping;overlapping.mesh=overlapMesh;
    overlapping.boundary.assign(overlapMesh->faces.size(),{DiffusionBoundaryKind::Dirichlet,2,0});
    failed(solveDiffusion(overlapping),DiffusionStatus::Invalid);
  } else check(false,"counterexample has its x-negative side");
  const auto plain=solveDiffusion(robin);
  std::vector<DiffusionStage> stages;
  const auto observed=solveDiffusion(robin,{},[&](DiffusionStage stage){stages.push_back(stage);});
  check(stages==std::vector<DiffusionStage>{DiffusionStage::Validation,DiffusionStage::Assembly,
        DiffusionStage::Setup,DiffusionStage::Solve,DiffusionStage::Publication,DiffusionStage::Complete},
        "observer reports entered execution stages in order");
  check(plain.status==observed.status && plain.cellTemperature==observed.cellTemperature &&
        plain.traceA==observed.traceA && plain.traceB==observed.traceB && plain.fluxA==observed.fluxA &&
        plain.fluxB==observed.fluxB && plain.iterations==observed.iterations && plain.residual==observed.residual &&
        plain.system.values==observed.system.values && plain.system.rhs==observed.system.rhs &&
        plain.system.columns==observed.system.columns && plain.system.rowOffsets==observed.system.rowOffsets &&
        plain.system.dofs==observed.system.dofs && plain.meshFingerprint==observed.meshFingerprint,
        "execution observation leaves every published field and assembled system byte-identical");
  stages.clear();
  const auto stopped=solveDiffusion(robin,[]{return true;},[&](DiffusionStage stage){stages.push_back(stage);});
  check(stopped.status==DiffusionStatus::Cancelled &&
        stages==std::vector<DiffusionStage>{DiffusionStage::Validation,DiffusionStage::Complete},
        "early refusal observes no unentered assembly or solve stage");
  return failures?1:0;
}
