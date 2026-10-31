#include "cryo/adaptive_diffusion.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <new>
#include <numeric>
#include <set>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace cryo::conduction::adaptive {
namespace {
constexpr size_t absent = std::numeric_limits<size_t>::max();
DiffusionResult fail(DiffusionStatus status, const char* message) {
  DiffusionResult result;result.status=status;result.message=message;return result;
}
struct Incidence { size_t face;size_t dof;int sign; };
struct Local {
  std::vector<size_t> dofs;
  std::vector<double> matrix; // row-major Hessian, cell first then incident traces
};
bool finitePoint(const std::array<double,3>& p) {
  return std::all_of(p.begin(),p.end(),[](double x){return std::isfinite(x);});
}
double dot(const std::vector<double>& a,const std::vector<double>& b) {
  double sum=0;for(size_t i=0;i<a.size();++i) sum+=a[i]*b[i];return sum;
}
double norm2(const std::vector<double>& a) {
  double norm=0;for(double value:a)norm=std::hypot(norm,value);return norm;
}
std::vector<double> multiply(const DiffusionCsr& a,const std::vector<double>& x) {
  std::vector<double> y(x.size(),0);
  for(size_t i=0;i<x.size();++i)
    for(size_t e=a.rowOffsets[i];e<a.rowOffsets[i+1];++e) y[i]+=a.values[e]*x[a.columns[e]];
  return y;
}
DiffusionResult solve(const DiffusionInput& in,const std::function<bool()>& cancel,
                      const DiffusionObserver& observe) {
  const auto stopped=[&]{return cancel && cancel();};
  if(stopped()) return fail(DiffusionStatus::Cancelled,"Diffusion cancelled before validation.");
  if(!in.mesh || in.mesh->cells.empty() || in.mesh->faces.empty() || in.mesh->fingerprint.empty())
    return fail(DiffusionStatus::Invalid,"A completed box partition is required.");
  const auto& mesh=*in.mesh;
  const size_t nc=mesh.cells.size(),nf=mesh.faces.size();
  const auto& limits=in.limits;
  if(!limits.maxDofs || !limits.maxNonzeros || !limits.maxIterations ||
      !std::isfinite(limits.relativeTolerance) || limits.relativeTolerance<0 || limits.relativeTolerance>=1 ||
      !std::isfinite(limits.absoluteTolerance) || limits.absoluteTolerance<=0)
    return fail(DiffusionStatus::Invalid,"Invalid deterministic solver limits.");
  if(nc>limits.maxDofs || nf>limits.maxDofs-nc)
    return fail(DiffusionStatus::BudgetExceeded,"Cell/trace DOF budget exceeded.");
  if((!in.cellConductivity.empty() && in.cellConductivity.size()!=nc) ||
      (!in.cellPower.empty() && in.cellPower.size()!=nc) ||
      (!in.boundary.empty() && in.boundary.size()!=nf) ||
      (!in.contactResistance.empty() && in.contactResistance.size()!=nf))
    return fail(DiffusionStatus::Invalid,"Field/boundary arrays have the wrong size.");
  const bool transient = in.cellCapacity.has_value() || in.dt.has_value() ||
                         in.previousCellTemperature.has_value();
  if (transient && (!in.cellCapacity || !in.dt || !in.previousCellTemperature ||
      in.cellCapacity->size() != nc || in.previousCellTemperature->size() != nc ||
      !std::isfinite(*in.dt) || !(*in.dt > 0)))
    return fail(DiffusionStatus::Invalid,"Backward Euler requires complete finite cell capacity, step and previous field.");
  if(in.cellConductivity.empty() && (!(in.conductivity>0) || !std::isfinite(in.conductivity)))
    return fail(DiffusionStatus::Invalid,"Conductivity must be finite and positive.");
  size_t ndofs=nc+nf;
  std::vector<size_t> fa(nf),fb(nf),parent(nc);
  std::iota(parent.begin(),parent.end(),0);
  const auto find=[&](size_t a){while(parent[a]!=a){parent[a]=parent[parent[a]];a=parent[a];}return a;};
  const auto unite=[&](size_t a,size_t b){a=find(a);b=find(b);if(a!=b)parent[std::max(a,b)]=std::min(a,b);};
  std::vector<std::vector<Incidence>> incidence(nc);
  std::vector<bool> anchored(nc,false);
  std::vector<double> k(nc),power(nc,0);
  using NodeKey=std::tuple<uint32_t,uint32_t,uint32_t,uint32_t>;
  std::set<NodeKey> leaves;
  uint64_t latticeVolume=0;
  for(size_t c=0;c<nc;++c) {
    if(stopped())return fail(DiffusionStatus::Cancelled,"Diffusion validation cancelled.");
    const auto& cell=mesh.cells[c];
    if(cell.level>20)return fail(DiffusionStatus::Invalid,"Unsupported dyadic cell level.");
    const uint32_t span=1U<<(20-cell.level),dimension=1U<<cell.level;
    if(!leaves.emplace(cell.level,cell.coordinate[0],cell.coordinate[1],cell.coordinate[2]).second)
      return fail(DiffusionStatus::Invalid,"Duplicate dyadic cell.");
    const uint64_t cellMeasure=static_cast<uint64_t>(span)*span*span;
    if(cellMeasure>(1ULL<<60)-latticeVolume)
      return fail(DiffusionStatus::Invalid,"Dyadic leaves exceed the domain volume.");
    latticeVolume+=cellMeasure;
    k[c]=in.cellConductivity.empty()?in.conductivity:in.cellConductivity[c];
    power[c]=in.cellPower.empty()?0:in.cellPower[c];
    if (transient) {
      if (!std::isfinite((*in.cellCapacity)[c]) || !((*in.cellCapacity)[c] > 0) ||
          !std::isfinite((*in.previousCellTemperature)[c]))
        return fail(DiffusionStatus::Invalid,"Invalid transient capacity or previous temperature.");
      anchored[c] = true;
    }
    if(!(k[c]>0) || !std::isfinite(k[c]) || !std::isfinite(power[c]) ||
        !finitePoint(cell.bounds.min) || !finitePoint(cell.bounds.max) || !(cell.volume>0) || !std::isfinite(cell.volume))
      return fail(DiffusionStatus::Invalid,"Invalid cell conductivity, power or geometry.");
    double volume=1;
    for(size_t d=0;d<3;++d) {
      if(cell.coordinate[d]>=dimension)return fail(DiffusionStatus::Invalid,"Invalid dyadic coordinate.");
      const double extent=mesh.domain.max[d]-mesh.domain.min[d];
      if(!std::isfinite(extent) || !(extent>0))return fail(DiffusionStatus::Invalid,"Invalid mesh domain.");
      const uint32_t lo=cell.coordinate[d]*span,hi=lo+span;
      const double expectedMin=lo==0?mesh.domain.min[d]:mesh.domain.min[d]+extent*(static_cast<double>(lo)/(1U<<20));
      const double expectedMax=hi==(1U<<20)?mesh.domain.max[d]:mesh.domain.min[d]+extent*(static_cast<double>(hi)/(1U<<20));
      if(cell.bounds.min[d]!=expectedMin || cell.bounds.max[d]!=expectedMax)
        return fail(DiffusionStatus::Invalid,"Cell does not match its dyadic physical bounds.");
      if(!(cell.bounds.max[d]>cell.bounds.min[d]) || cell.bounds.min[d]<mesh.domain.min[d] ||
          cell.bounds.max[d]>mesh.domain.max[d]) return fail(DiffusionStatus::Invalid,"Cell outside box domain.");
      volume*=cell.bounds.max[d]-cell.bounds.min[d];
    }
    if(volume!=cell.volume)return fail(DiffusionStatus::Invalid,"Cell volume disagrees with geometry.");
  }
  for(const auto& key:leaves) {
    const auto [level,x,y,z]=key;
    for(uint32_t ancestor=0;ancestor<level;++ancestor) {
      const uint32_t shift=level-ancestor;
      if(leaves.contains({ancestor,x>>shift,y>>shift,z>>shift}))
        return fail(DiffusionStatus::Invalid,"Overlapping ancestor/descendant cells.");
    }
  }
  if((mesh.completeDomain && latticeVolume!=(1ULL<<60)) || latticeVolume>(1ULL<<60))
    return fail(DiffusionStatus::Invalid,"Dyadic leaves do not match the declared domain coverage.");
  std::set<std::tuple<uint32_t,int64_t,uint8_t,int8_t,std::array<double,3>,std::array<double,3>>> unique;
  for(size_t f=0;f<nf;++f) {
    if(stopped())return fail(DiffusionStatus::Cancelled,"Diffusion face validation cancelled.");
    const auto& face=mesh.faces[f];
    if(face.a>=nc || face.b< -1 || (face.b>=0 && static_cast<uint64_t>(face.b)>=nc) ||
        face.axis>=3 || (face.direction!=1 && face.direction!=-1) || !(face.area>0) ||
        !std::isfinite(face.area) || !finitePoint(face.center) ||
        !finitePoint(face.bounds.min) || !finitePoint(face.bounds.max) ||
        !unique.emplace(face.a,face.b,face.axis,face.direction,face.bounds.min,face.bounds.max).second)
      return fail(DiffusionStatus::Invalid,"Invalid or duplicate physical patch.");
    const auto boundary=in.boundary.empty()?DiffusionBoundary{}:in.boundary[f];
    const double resistance=in.contactResistance.empty()?0:in.contactResistance[f];
    if(!std::isfinite(resistance) || resistance<0 ||
        (boundary.kind!=DiffusionBoundaryKind::Adiabatic && boundary.kind!=DiffusionBoundaryKind::Dirichlet &&
         boundary.kind!=DiffusionBoundaryKind::Robin && boundary.kind!=DiffusionBoundaryKind::Neumann))
      return fail(DiffusionStatus::Invalid,"Invalid boundary/contact kind.");
    const auto& a=mesh.cells[face.a].bounds;
    const size_t axis=face.axis;
    const double plane=face.direction<0?a.min[axis]:a.max[axis];
    if(face.center[axis]!=plane)return fail(DiffusionStatus::Invalid,"Patch is not on its cell plane.");
    if (face.bounds.min[axis] != plane || face.bounds.max[axis] != plane)
      return fail(DiffusionStatus::Invalid,"Patch bounds do not lie on its plane.");
    double area=1;
    fa[f]=nc+f;fb[f]=fa[f];
    if(face.b>=0) {
      const size_t bidx=static_cast<size_t>(face.b);
      const auto& b=mesh.cells[bidx].bounds;
      if(mesh.cells[face.a].level>mesh.cells[bidx].level+1 || mesh.cells[bidx].level>mesh.cells[face.a].level+1)
        return fail(DiffusionStatus::Invalid,"Face neighbours exceed the supported balance ratio.");
      if(face.direction!=1 || plane!=b.min[axis] || boundary.kind!=DiffusionBoundaryKind::Adiabatic)
        return fail(DiffusionStatus::Invalid,"Interior patch incidence/boundary invalid.");
      for(size_t d=0;d<3;++d)if(d!=axis) {
        const double lo=std::max(a.min[d],b.min[d]),hi=std::min(a.max[d],b.max[d]);
        if(!(hi>lo) || face.center[d]!=lo+(hi-lo)*0.5)
          return fail(DiffusionStatus::Invalid,"Interior patch centre is not the overlap centre.");
        area*=hi-lo;
        if (face.bounds.min[d] != lo || face.bounds.max[d] != hi)
          return fail(DiffusionStatus::Invalid,"Interior patch bounds disagree with overlap.");
      }
      if(resistance>0) {
        if(ndofs==limits.maxDofs)return fail(DiffusionStatus::BudgetExceeded,"Contact trace DOF budget exceeded.");
        fb[f]=ndofs++;
      }
      unite(face.a,bidx);
      incidence[bidx].push_back({f,fb[f],-1});
    } else {
      if(resistance!=0 || (mesh.completeDomain &&
          plane!=(face.direction<0?mesh.domain.min[axis]:mesh.domain.max[axis])))
        return fail(DiffusionStatus::Invalid,"Boundary patch does not match the domain.");
      for(size_t d=0;d<3;++d)if(d!=axis) {
        const double lo=face.bounds.min[d],hi=face.bounds.max[d];
        if(!(hi>lo) || lo<a.min[d] || hi>a.max[d] || face.center[d]!=lo+(hi-lo)*0.5)
          return fail(DiffusionStatus::Invalid,"Boundary centre is invalid.");
        area*=hi-lo;
      }
      if(boundary.kind==DiffusionBoundaryKind::Dirichlet) {
        if(!std::isfinite(boundary.temperature))return fail(DiffusionStatus::Invalid,"Nonfinite Dirichlet temperature.");
        anchored[face.a]=true;
      } else if(boundary.kind==DiffusionBoundaryKind::Robin) {
        if(!std::isfinite(boundary.temperature) || !std::isfinite(boundary.h) || boundary.h<0)
          return fail(DiffusionStatus::Invalid,"Robin coefficient/reservoir invalid.");
        if(boundary.h>0)anchored[face.a]=true;
      } else if(boundary.kind==DiffusionBoundaryKind::Neumann && !std::isfinite(boundary.power)) {
        return fail(DiffusionStatus::Invalid,"Neumann power is not finite.");
      }
    }
    if(area!=face.area)return fail(DiffusionStatus::Invalid,"Patch area disagrees with geometry.");
    incidence[face.a].push_back({f,fa[f],face.direction});
    if(incidence[face.a].size()>24 || (face.b>=0 && incidence[static_cast<size_t>(face.b)].size()>24))
      return fail(DiffusionStatus::Invalid,"Patch count exceeds face-balanced brick capability.");
  }
  for(size_t c=0;c<nc;++c)if(anchored[c])anchored[find(c)]=true;
  for(size_t c=0;c<nc;++c)if(!anchored[find(c)])
    return fail(DiffusionStatus::Unanchored,"An insulated component has no Dirichlet/positive Robin anchor.");
  if(observe)observe(DiffusionStage::Assembly);
  std::vector<bool> fixed(ndofs,false);
  std::vector<double> prescribed(ndofs,0);
  for(size_t f=0;f<nf;++f)if(mesh.faces[f].b<0 && !in.boundary.empty() &&
      in.boundary[f].kind==DiffusionBoundaryKind::Dirichlet) {
    fixed[fa[f]]=true;prescribed[fa[f]]=in.boundary[f].temperature;
  }
  std::vector<size_t> equation(ndofs,absent);
  DiffusionResult out;
  for(size_t d=0;d<ndofs;++d)if(!fixed[d]) {equation[d]=out.system.dofs.size();out.system.dofs.push_back(d);}
  const size_t ne=out.system.dofs.size();
  std::vector<std::map<size_t,double>> rows(ne);
  out.system.rhs.assign(ne,0);
  for(size_t c=0;c<nc;++c)out.system.rhs[equation[c]]=power[c];
  size_t nonzeros=0;
  bool badEntry=false,overBudget=false;
  const auto add=[&](size_t a,size_t b,double value) {
    if(!std::isfinite(value)){badEntry=true;return;}
    if(fixed[a] || value==0)return;
    const size_t i=equation[a];
    if(fixed[b]) {out.system.rhs[i]-=value*prescribed[b];return;}
    const size_t j=equation[b];
    auto found=rows[i].find(j);
    if(found==rows[i].end()) {
      if(nonzeros==limits.maxNonzeros){overBudget=true;return;}
      rows[i].emplace(j,value);++nonzeros;
    } else {found->second+=value;if(!std::isfinite(found->second))badEntry=true;}
  };
  if (transient) for (size_t c=0;c<nc;++c) {
    const double mass=(*in.cellCapacity)[c] / *in.dt;
    if (!(mass>0) || !std::isfinite(mass))
      return fail(DiffusionStatus::Invalid,"Transient mass coefficient is not representable.");
    add(c,c,mass);
    out.system.rhs[equation[c]]+=mass*(*in.previousCellTemperature)[c];
  }
  // Local Hessians are recomputed for publication, avoiding a second stored
  // per-cell matrix population. Only one bounded (<=25)^2 dense matrix exists.
  const auto localMatrix=[&](size_t c,Local& local)->bool {
    const auto& cell=mesh.cells[c];
    const auto& inc=incidence[c];
    const size_t n=inc.size()+1;
    if(inc.size()<6)return false;
    // Equal total area and first moments alone can hide overlapping rectangles
    // balanced by holes elsewhere on the same side. Incidences are bounded by 24,
    // so reject strict tangential overlap pairwise before using those identities.
    // No epsilon may erase a real thin patch or authorize double-counted area.
    for(size_t i=0;i<inc.size();++i)for(size_t j=i+1;j<inc.size();++j) {
      const auto& a=mesh.faces[inc[i].face];const auto& b=mesh.faces[inc[j].face];
      if(a.axis!=b.axis || inc[i].sign!=inc[j].sign)continue;
      bool overlaps=true;
      for(size_t d=0;d<3;++d)if(d!=a.axis &&
          !(std::min(a.bounds.max[d],b.bounds.max[d])>std::max(a.bounds.min[d],b.bounds.min[d])))
        overlaps=false;
      if(overlaps)return false;
    }
    local.dofs.clear();local.dofs.push_back(c);
    for(const auto& entry:inc)local.dofs.push_back(entry.dof);
    local.matrix.assign(n*n,0);
    std::array<double,3> center{};
    for(size_t d=0;d<3;++d)center[d]=cell.bounds.min[d]+(cell.bounds.max[d]-cell.bounds.min[d])*0.5;
    std::vector<std::array<double,3>> grad(n);
    std::array<std::array<double,2>,3> areas{};
    std::array<std::array<double,3>,3> moment{};
    for(size_t p=0;p<inc.size();++p) {
      const auto& f=mesh.faces[inc[p].face];const size_t a=f.axis;
      grad[p+1][a]=inc[p].sign*f.area/cell.volume;
      grad[0][a]-=grad[p+1][a];
      areas[a][inc[p].sign>0?1:0]+=f.area;
      for(size_t d=0;d<3;++d)moment[a][d]+=inc[p].sign*f.area*(f.center[d]-center[d]);
    }
    for(size_t a=0;a<3;++a) {
      double area=1;for(size_t d=0;d<3;++d)if(d!=a)area*=cell.bounds.max[d]-cell.bounds.min[d];
      if(std::abs(areas[a][0]-area)>area*1e-11 || std::abs(areas[a][1]-area)>area*1e-11)return false;
      for(size_t d=0;d<3;++d)
        if(std::abs(moment[a][d]-(a==d?cell.volume:0))>cell.volume*1e-11)return false;
    }
    for(size_t i=0;i<n;++i)for(size_t j=i;j<n;++j) {
      double value=0;for(size_t d=0;d<3;++d)value+=k[c]*cell.volume*grad[i][d]*grad[j][d];
      local.matrix[i*n+j]=value;local.matrix[j*n+i]=value;
    }
    std::vector<double> residual(n);
    for(size_t p=0;p<inc.size();++p) {
      const auto& f=mesh.faces[inc[p].face];
      const double distance=std::abs(f.center[f.axis]-center[f.axis]);
      if(!(distance>0) || !std::isfinite(distance))return false;
      const double weight=k[c]*f.area/distance;
      if(!(weight>0) || !std::isfinite(weight))return false;
      for(size_t i=0;i<n;++i) {
        residual[i]=(i==p+1?1:0)-(i==0?1:0);
        for(size_t d=0;d<3;++d)residual[i]-=grad[i][d]*(f.center[d]-center[d]);
      }
      for(size_t i=0;i<n;++i)for(size_t j=i;j<n;++j) {
        const double value=weight*residual[i]*residual[j];
        local.matrix[i*n+j]+=value;
        if(i!=j)local.matrix[j*n+i]+=value;
      }
    }
    return std::all_of(local.matrix.begin(),local.matrix.end(),[](double v){return std::isfinite(v);});
  };
  Local local;
  for(size_t c=0;c<nc;++c) {
    if(stopped())return fail(DiffusionStatus::Cancelled,"Diffusion assembly cancelled.");
    if(!localMatrix(c,local))return fail(DiffusionStatus::Invalid,"Invalid brick coverage, moment identity or local HMM energy.");
    const size_t n=local.dofs.size();
    for(size_t i=0;i<n;++i)for(size_t j=0;j<n;++j)add(local.dofs[i],local.dofs[j],local.matrix[i*n+j]);
    if(overBudget)return fail(DiffusionStatus::BudgetExceeded,"Sparse nonzero budget exceeded.");
    if(badEntry)return fail(DiffusionStatus::Invalid,"Nonrepresentable HMM matrix coefficient.");
  }
  for(size_t f=0;f<nf;++f) {
    if(stopped())return fail(DiffusionStatus::Cancelled,"Diffusion interface assembly cancelled.");
    const auto& face=mesh.faces[f];
    if(fa[f]!=fb[f]) {
      const double g=face.area/in.contactResistance[f];
      if(!(g>0) || !std::isfinite(g))return fail(DiffusionStatus::Invalid,"Contact conductance not representable.");
      add(fa[f],fa[f],g);add(fb[f],fb[f],g);add(fa[f],fb[f],-g);add(fb[f],fa[f],-g);
    } else if(face.b<0 && !in.boundary.empty() && in.boundary[f].kind==DiffusionBoundaryKind::Robin) {
      const double g=face.area*in.boundary[f].h;
      if(in.boundary[f].h>0 && (!(g>0) || !std::isfinite(g)))
        return fail(DiffusionStatus::Invalid,"Robin conductance not representable.");
      add(fa[f],fa[f],g);
      out.system.rhs[equation[fa[f]]]+=g*in.boundary[f].temperature;
    } else if(face.b<0 && !in.boundary.empty() && in.boundary[f].kind==DiffusionBoundaryKind::Neumann) {
      out.system.rhs[equation[fa[f]]]+=in.boundary[f].power;
    }
    if(overBudget)return fail(DiffusionStatus::BudgetExceeded,"Sparse interface nonzero budget exceeded.");
    if(badEntry)return fail(DiffusionStatus::Invalid,"Nonrepresentable boundary/interface matrix coefficient.");
  }
  out.system.rowOffsets.push_back(0);
  std::vector<double> diagonal(ne);
  for(size_t i=0;i<ne;++i) {
    if(!std::isfinite(out.system.rhs[i]))return fail(DiffusionStatus::Invalid,"Nonfinite assembled right-hand side.");
    for(const auto& [j,v]:rows[i]) {
      if(j==i)diagonal[i]=v;
      if(v!=0){out.system.columns.push_back(j);out.system.values.push_back(v);}
    }
    if(!(diagonal[i]>0) || !std::isfinite(diagonal[i]))return fail(DiffusionStatus::Invalid,"Nonpositive Jacobi diagonal.");
    out.system.rowOffsets.push_back(out.system.values.size());
  }
  if(observe)observe(DiffusionStage::Setup);
  // Release map nodes before allocating Krylov vectors.
  rows.clear();rows.shrink_to_fit();
  std::vector<double> x(ne,0),r=out.system.rhs,z(ne),direction(ne);
  const double rhsNorm=norm2(r);
  const double tolerance=std::max(limits.absoluteTolerance,limits.relativeTolerance*rhsNorm);
  if(!std::isfinite(rhsNorm) || !std::isfinite(tolerance))return fail(DiffusionStatus::Invalid,"Residual scaling not representable.");
  bool deviceComplete=false;
  if(in.execution) {
    if(observe)observe(DiffusionStage::Solve);
    const auto candidate=in.execution->solve(out.system,limits,tolerance,cancel);
    if(stopped() || candidate.status==DiffusionStatus::Cancelled)
      return fail(DiffusionStatus::Cancelled,"Adaptive GPU execution cancelled.");
    if(candidate.status==DiffusionStatus::Complete) {
      if(candidate.freeTemperature.size()!=ne || candidate.iterations>limits.maxIterations ||
          !std::all_of(candidate.freeTemperature.begin(),candidate.freeTemperature.end(),[](double value){return std::isfinite(value);}))
        return fail(DiffusionStatus::Invalid,"Adaptive GPU returned an invalid free-temperature field.");
      auto residual=multiply(out.system,candidate.freeTemperature);
      for(size_t i=0;i<ne;++i)residual[i]=out.system.rhs[i]-residual[i];
      const double checked=norm2(residual);
      if(std::isfinite(checked) && checked<=tolerance) {
        x=candidate.freeTemperature;out.iterations=candidate.iterations;out.residual=checked;
        out.executionBackend="gpu";out.executionDevice=candidate.deviceName;deviceComplete=true;
      } else out.executionFallbackReason="Adaptive GPU candidate did not meet the independently checked true residual; retried on CPU.";
    } else out.executionFallbackReason=candidate.message.empty()?"Adaptive GPU execution unavailable; retried on CPU.":candidate.message;
  }
  if(!deviceComplete) {
  for(size_t i=0;i<ne;++i)z[i]=r[i]/diagonal[i];
  direction=z;
  double rz=dot(r,z);
  double norm=rhsNorm;
  if(observe)observe(DiffusionStage::Solve);
  for(;;) {
  while(norm>tolerance && out.iterations<limits.maxIterations) {
    if(stopped())return fail(DiffusionStatus::Cancelled,"Diffusion PCG cancelled.");
    auto ap=multiply(out.system,direction);
    const double curvature=dot(direction,ap);
    if(!(curvature>0) || !(rz>0) || !std::isfinite(curvature) || !std::isfinite(rz))
      return fail(DiffusionStatus::NotConverged,"PCG lost positive finite curvature.");
    const double alpha=rz/curvature;
    for(size_t i=0;i<ne;++i){x[i]+=alpha*direction[i];r[i]-=alpha*ap[i];}
    ++out.iterations;
    norm=norm2(r);
    if(!std::isfinite(norm))return fail(DiffusionStatus::NotConverged,"PCG residual is nonfinite.");
    if(norm<=tolerance)break;
    for(size_t i=0;i<ne;++i)z[i]=r[i]/diagonal[i];
    const double next=dot(r,z),beta=next/rz;
    for(size_t i=0;i<ne;++i)direction[i]=z[i]+beta*direction[i];
    rz=next;
  }
  auto ax=multiply(out.system,x);
  for(size_t i=0;i<ne;++i)ax[i]=out.system.rhs[i]-ax[i];
  out.residual=norm2(ax);
  if(!std::isfinite(out.residual))
    return fail(DiffusionStatus::NotConverged,"True residual is nonfinite.");
  if(out.residual<=tolerance)break;
  if(out.iterations>=limits.maxIterations)
    return fail(DiffusionStatus::NotConverged,"True residual did not meet the requested tolerance.");
  // Recursive CG residuals drift in finite precision. A small recursive norm
  // alone never certifies this solve: restart from the independently evaluated
  // true residual, spending the same bounded iteration budget and tolerances.
  r=std::move(ax);norm=out.residual;
  for(size_t i=0;i<ne;++i)z[i]=r[i]/diagonal[i];
  direction=z;rz=dot(r,z);
  }
  }
  if(observe)observe(DiffusionStage::Publication);
  std::vector<double> temperatures=prescribed;
  for(size_t i=0;i<ne;++i)temperatures[out.system.dofs[i]]=x[i];
  if(!std::all_of(temperatures.begin(),temperatures.end(),[](double t){return std::isfinite(t);}))
    return fail(DiffusionStatus::NotConverged,"Nonfinite computed temperature.");
  out.cellTemperature.assign(temperatures.begin(),temperatures.begin()+static_cast<std::ptrdiff_t>(nc));
  out.traceA.resize(nf);out.traceB.resize(nf);out.fluxA.assign(nf,0);out.fluxB.assign(nf,0);
  for(size_t f=0;f<nf;++f){out.traceA[f]=temperatures[fa[f]];out.traceB[f]=temperatures[fb[f]];}
  for(size_t c=0;c<nc;++c) {
    if(stopped())return fail(DiffusionStatus::Cancelled,"Diffusion flux publication cancelled.");
    if(!localMatrix(c,local))return fail(DiffusionStatus::Invalid,"Local flux energy validation failed.");
    const size_t n=local.dofs.size();
    for(size_t p=0;p<incidence[c].size();++p) {
      double flux=0;
      for(size_t j=0;j<n;++j)flux-=local.matrix[(p+1)*n+j]*temperatures[local.dofs[j]];
      if(!std::isfinite(flux))return fail(DiffusionStatus::Invalid,"Nonfinite derived patch flux.");
      const auto& inc=incidence[c][p];
      if(mesh.faces[inc.face].a==c)out.fluxA[inc.face]=flux;else out.fluxB[inc.face]=flux;
    }
  }
  if(stopped())return fail(DiffusionStatus::Cancelled,"Diffusion cancelled before publication.");
  out.status=DiffusionStatus::Complete;out.meshFingerprint=mesh.fingerprint;
  return out;
}
} // namespace

DiffusionResult solveDiffusion(const DiffusionInput& input,const std::function<bool()>& cancelled,
                              const DiffusionObserver& observer) {
  if(observer)observer(DiffusionStage::Validation);
  DiffusionResult result;
  try {result=solve(input,cancelled,observer);}
  catch(const std::bad_alloc&) {result=fail(DiffusionStatus::AllocationFailed,"Diffusion allocation failed.");}
  catch(const std::length_error&) {result=fail(DiffusionStatus::AllocationFailed,"Diffusion container limit exceeded.");}
  if(observer)observer(DiffusionStage::Complete);
  return result;
}
} // namespace cryo::conduction::adaptive
