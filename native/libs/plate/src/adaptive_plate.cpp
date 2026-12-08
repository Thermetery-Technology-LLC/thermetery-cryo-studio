#include "cryo/plate/adaptive_plate.hpp"
#include "cryo/plate/adaptive_geometry.hpp"
#include "cryo/plate/adaptive_channels.hpp"
#include "cryo/plate/adaptive_pool.hpp"
#include "cryo/plate/adaptive_resolution.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/stl.hpp"
#include "cryo/plate/thin_features.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <iomanip>
#include <limits>
#include <map>
#include <numeric>
#include <new>
#include <stdexcept>
#include <type_traits>
#include <set>
#include <sstream>

namespace cryo::plate {
namespace {
namespace ad = conduction::adaptive;
using Point = std::array<double,3>;
bool positive(double x) { return std::isfinite(x) && x>0; }
PlateSimResult refusal(const std::string& code,const std::string& message) {
  PlateSimResult r;
  r.error=message;
  r.Tmax=r.TbaseAvg=r.Rjc=r.residual=std::numeric_limits<double>::quiet_NaN();
  r.warnings.push_back({code,WarningSeverity::Critical,message});
  return r;
}
double overlap(const ad::Box& a,const ad::Box& b) {
  double v=1;
  for(size_t d=0;d<3;++d)v*=std::max(0.0,std::min(a.max[d],b.max[d])-std::max(a.min[d],b.min[d]));
  return v;
}
double patchArea(const ad::Face& f,const ad::Box& rect) {
  double a=1;
  for(size_t d=0;d<3;++d)if(d!=f.axis)
    a*=std::max(0.0,std::min(f.bounds.max[d],rect.max[d])-std::max(f.bounds.min[d],rect.min[d]));
  return a;
}
Point center(const ad::Box& b) {
  Point p{};for(size_t d=0;d<3;++d)p[d]=b.min[d]+(b.max[d]-b.min[d])*.5;return p;
}
std::optional<ad::RefinementRegion> bathSealTarget(const PlateSimInput& input,
    const AdaptiveDiscretizationPolicy& policy,const MeshBounds& bounds) {
  if(input.wettedMode!=WettedMode::Bath || !input.bath)return std::nullopt;
  ad::Box box=std::visit([&](const auto& seal) {
    ad::Box region;
    for(size_t d=0;d<3;++d) {
      if constexpr(std::is_same_v<std::decay_t<decltype(seal)>,PortBox>) {
        region.min[d]=bounds.min[d]+seal.min[d];region.max[d]=bounds.min[d]+seal.max[d];
      } else {
        region.min[d]=bounds.min[d]+seal.center[d]-seal.radius;
        region.max[d]=bounds.min[d]+seal.center[d]+seal.radius;
      }
    }
    return region;
  },input.bath->seal);
  double width=std::numeric_limits<double>::infinity();
  for(size_t d=0;d<3;++d) {
    if(!std::isfinite(box.min[d]) || !std::isfinite(box.max[d]) || !(box.max[d]>box.min[d]))return std::nullopt;
    box.min[d]=std::max(box.min[d],bounds.min[d]);box.max[d]=std::min(box.max[d],bounds.max[d]);
    if(!(box.max[d]>box.min[d]))return std::nullopt;
    width=std::min(width,box.max[d]-box.min[d]);
  }
  // A logical seal still uses the declared cell-centre mask. Resolve its
  // physical collar even when the surrounding flat CAD is already represented.
  // Clip to CAD bounds: padding above a tall authored seal needs no fine mesh.
  const double target=std::max(policy.minCellSize,.5*width);
  if(!(target<policy.maxCellSize))return std::nullopt;
  return ad::RefinementRegion{"bath-seal",box,target};
}
struct SourceSurface { uint8_t axis; int8_t direction; uint32_t owner; double plane; ad::Box footprint; };
SourceSurface sourceSurface(const HeatSourceRect& r,const PlateSimInput& input,
                            const MeshBounds& bounds,size_t ownerCount) {
  const int dir=static_cast<int>(r.face.value_or(LoadFaceDir::NegZ));
  SourceSurface s{};s.axis=static_cast<uint8_t>(dir/2);s.direction=dir%2?1:-1;s.owner=1;
  s.footprint={bounds.min,bounds.max};
  size_t at=0;std::array<size_t,2> tangent{};
  for(size_t d=0;d<3;++d)if(d!=s.axis)tangent[at++]=d;
  s.footprint.min[tangent[0]]=bounds.min[tangent[0]]+r.x;
  s.footprint.max[tangent[0]]=s.footprint.min[tangent[0]]+r.w;
  s.footprint.min[tangent[1]]=bounds.min[tangent[1]]+r.y;
  s.footprint.max[tangent[1]]=s.footprint.min[tangent[1]]+r.d;
  s.plane=s.direction<0?bounds.min[s.axis]:bounds.max[s.axis];
  if(input.ihsBlock && s.axis==2 && s.direction<0) {
    const auto& h=*input.ihsBlock;
    if(r.x>=h.x && r.y>=h.y && r.x+r.w<=h.x+h.w && r.y+r.d<=h.y+h.d) {
      s.owner=static_cast<uint32_t>(ownerCount);s.plane-=h.thicknessMm*1e-3;
    }
  }
  return s;
}
// F32 CAD boundary positions carry only their stored precision. A boundary plane
// comparison is limited to a few ULPs of those values, never a cell-sized gap.
bool cadPlane(double a,double b) {
  const float f=static_cast<float>(b);
  const double ulp=std::abs(static_cast<double>(std::nextafter(f,std::numeric_limits<float>::infinity()))-f);
  return std::abs(a-b)<=4*ulp+8*std::numeric_limits<double>::epsilon()*std::max(std::abs(a),std::abs(b));
}
// Boundary traces are partitioned at authored source edges. Neumann power is
// therefore imposed on its actual finite footprint, including subcell sources,
// rather than smeared across the uncut remainder of a leaf face.
enum class PatchSplitStatus {Complete, BudgetExceeded, Cancelled};
PatchSplitStatus splitSourcePatches(ad::Mesh& mesh,const std::vector<uint32_t>& owner,
    const PlateSimInput& input,const MeshBounds& bounds,size_t ownerCount,size_t faceBudget,
    const std::function<bool()>& cancel) {
  std::vector<ad::Face> split;
  for(const auto& face:mesh.faces) {
    if(cancel && cancel())return PatchSplitStatus::Cancelled;
    if(split.size()>=faceBudget)return PatchSplitStatus::BudgetExceeded;
    if(face.b>=0){split.push_back(face);continue;}
    std::array<size_t,2> tangent{};size_t at=0;for(size_t d=0;d<3;++d)if(d!=face.axis)tangent[at++]=d;
    std::array<std::vector<double>,2> cuts{{{face.bounds.min[tangent[0]],face.bounds.max[tangent[0]]},
                                         {face.bounds.min[tangent[1]],face.bounds.max[tangent[1]]}}};
    for(const auto& r:input.load.sources) {
      if(!std::isfinite(r.x) || !std::isfinite(r.y) || !positive(r.w) || !positive(r.d))continue;
      const auto source=sourceSurface(r,input,bounds,ownerCount);
      if(source.axis!=face.axis || source.direction!=face.direction || source.owner!=owner[face.a] ||
          !cadPlane(source.plane,face.center[face.axis]) || !(patchArea(face,source.footprint)>0))continue;
      for(size_t t=0;t<2;++t)for(double value:{source.footprint.min[tangent[t]],source.footprint.max[tangent[t]]})
        if(value>cuts[t].front() && value<cuts[t][1])cuts[t].push_back(value);
    }
    for(auto& values:cuts){std::sort(values.begin(),values.end());values.erase(std::unique(values.begin(),values.end()),values.end());}
    for(size_t j=1;j<cuts[1].size();++j)for(size_t i=1;i<cuts[0].size();++i) {
      if(split.size()>=faceBudget)return PatchSplitStatus::BudgetExceeded;
      auto patch=face;
      patch.bounds.min[tangent[0]]=cuts[0][i-1];patch.bounds.max[tangent[0]]=cuts[0][i];
      patch.bounds.min[tangent[1]]=cuts[1][j-1];patch.bounds.max[tangent[1]]=cuts[1][j];
      patch.area=(cuts[0][i]-cuts[0][i-1])*(cuts[1][j]-cuts[1][j-1]);patch.center=center(patch.bounds);
      split.push_back(patch);
    }
  }
  uint64_t hash=1469598103934665603ULL;
  for(const auto& f:split)for(size_t d=0;d<3;++d)for(double x:{f.bounds.min[d],f.bounds.max[d]}) {
    const uint64_t bits=std::bit_cast<uint64_t>(x==0?0.0:x);
    for(int i=0;i<8;++i){hash^=(bits>>(i*8))&255;hash*=1099511628211ULL;}
  }
  std::ostringstream name;name<<mesh.fingerprint<<"-patch-v1-"<<std::hex<<hash;
  mesh.fingerprint=name.str();mesh.faces=std::move(split);return PatchSplitStatus::Complete;
}
std::string physicalFingerprint(const AdaptivePlatePreparation& p) {
  uint64_t h=1469598103934665603ULL;
  const auto word=[&](uint64_t x){for(int i=0;i<8;++i){h^=(x>>(8*i))&255;h*=1099511628211ULL;}};
  const auto number=[&](double x){word(std::bit_cast<uint64_t>(x==0?0.0:x));};
  for(char c:p.diffusion.mesh->fingerprint){h^=static_cast<uint8_t>(c);h*=1099511628211ULL;}
  for(double x:p.diffusion.cellConductivity)number(x);
  for(double x:p.diffusion.cellPower)number(x);
  for(double x:p.diffusion.contactResistance)number(x);
  for(double x:p.cellCapacity)number(x);
  for(const auto& b:p.diffusion.boundary){word(static_cast<uint64_t>(b.kind));number(b.h);number(b.temperature);number(b.power);}
  const auto string=[&](const std::string& s){word(s.size());for(char c:s){h^=static_cast<uint8_t>(c);h*=1099511628211ULL;}};
  for(const auto& s:p.ownerIds)string(s);
  for(uint32_t owner:p.owner)word(owner);
  for(const auto& s:p.input.load.sources) {
    number(s.power);number(s.contactResistance.value_or(0));number(s.tim1R.value_or(0));number(s.tim2R.value_or(0));
    string(s.label.value_or(""));
  }
  const auto port=[&](const PortRegion& region) {
    word(region.index());
    std::visit([&](const auto& r) {
      if constexpr(std::is_same_v<std::decay_t<decltype(r)>,PortBox>) {
        for(double v:r.min)number(v);
        for(double v:r.max)number(v);
      } else {for(double v:r.center)number(v);number(r.radius);}
    },region);
  };
  number(p.input.floodLevel.value_or(.5));number(p.input.floodVaporH.value_or(0));
  if(p.input.flooded){word(1);string(p.input.flooded->refrigerant);number(p.input.flooded->pressure);}else word(0);
  if(p.input.bath) {
    word(1);const auto& b=*p.input.bath;word(static_cast<uint64_t>(b.family));string(b.fluid);
    word(static_cast<uint64_t>(b.loop.value_or(BathLoop::Open)));number(b.pressure.value_or(101325));number(b.bathTemp.value_or(194.7));
    number(b.poured.volumeM3.value_or(0));number(b.poured.massKg.value_or(0));port(b.seal);
  } else word(0);
  if(p.input.channels) {
    word(1);const auto& c=*p.input.channels;string(c.refrigerant);number(c.mdotTotal);number(c.inletPressure);number(c.inletEnthalpy);
    number(c.inletQuality.value_or(-1));number(c.inletTemperature.value_or(-1));word(static_cast<uint64_t>(c.phase.value_or(ChannelPhase::TwoPhase)));
    word(static_cast<uint64_t>(c.correlation.value_or(BoilingCorrelation::GungorWinterton)));port(c.inlet);port(c.outlet);
  } else word(0);
  for(const auto& b:p.input.sourceBodies) {
    string(b.id);number(b.x);number(b.y);number(b.w);number(b.d);number(b.h);number(b.power);
    for(const auto& region:b.regions){string(region.id);for(double value:{region.x,region.y,region.z,region.w,region.d,region.h,region.power})number(value);}
  }
  std::ostringstream out;out<<"physical-e16-v1-"<<std::hex<<std::setw(16)<<std::setfill('0')<<h;return out.str();
}

// ---- Spec 2C: thin features against the Adaptive partition ----------------------------------
// The plate mesh is measured once (thin_features.hpp) and classified against the partition a
// preparation actually built. A surviving feature is unresolved when the cell widths its probe
// segment spans, `S = \sum_i \ell_i / h_i`, plus the tolerance term, come to fewer than
// kMinCellsAcross ([F] ruling 21, amended 2026-11-23); on leaves of one size this is the Uniform
// rule t + tol < 2h. Midpoint occupancy still identifies lost features. Warnings are appended
// only after success; refusals keep their text as a prefix. Nothing here feeds the physical
// model or its fingerprint.

/// Leaves of a complete partition by (level, i, j, k): the dyadic index each leaf carries.
struct PartitionLeaves {
  using Key = std::array<uint32_t,4>;
  static constexpr double parameterRoundoff=16*std::numeric_limits<double>::epsilon();
  static constexpr double infinity=std::numeric_limits<double>::infinity();

  /// What a probe segment crosses. `cells` is S, accumulated leaf by leaf in ascending order
  /// along the (canonically oriented) segment. `minSize` is h_min: the smallest leaf crossed over
  /// a length greater than the measurement tolerance, so a float32 sliver past a leaf face adds
  /// its tiny share to S but never names the cell size. `anySize` is the smallest leaf crossed
  /// at all, the readout only when no crossing is longer than the tolerance.
  struct ProbeSpan {
    bool crossed{false};
    double cells{0};
    double minSize{infinity};
    double anySize{infinity};
    double cellSize() const {return std::isfinite(minSize)?minSize:anySize;}
  };

  const ad::Mesh& mesh;
  const std::vector<uint8_t>& solid;
  std::map<Key,size_t> index;
  uint32_t maxLevel{0};
  PartitionLeaves(const ad::Mesh& m,const std::vector<uint8_t>& s):mesh(m),solid(s) {
    for(size_t c=0;c<m.cells.size();++c) {
      const auto& cell=m.cells[c];
      index.emplace(Key{cell.level,cell.coordinate[0],cell.coordinate[1],cell.coordinate[2]},c);
      maxLevel=std::max(maxLevel,cell.level);
    }
  }
  double cellSize(size_t leaf) const {
    const auto& box=mesh.cells[leaf].bounds;
    return std::max({box.max[0]-box.min[0],box.max[1]-box.min[1],box.max[2]-box.min[2]});
  }

  std::optional<ThinFeatureCell> operator()(const Point& p) const {
    Point fraction{};
    for(size_t d=0;d<3;++d) {
      const double span=mesh.domain.max[d]-mesh.domain.min[d];
      if(!(span>0))return std::nullopt;
      fraction[d]=(p[d]-mesh.domain.min[d])/span;
      // A point on the domain's outer face (to rounding) belongs to the boundary leaf.
      if(!(fraction[d]>=-1e-12 && fraction[d]<=1+1e-12))return std::nullopt;
    }
    for(uint32_t level=0;level<=maxLevel;++level) {
      const double n=std::ldexp(1.0,static_cast<int>(level));
      Key key{level,0,0,0};
      for(size_t d=0;d<3;++d)key[d+1]=static_cast<uint32_t>(std::clamp(std::floor(fraction[d]*n),0.0,n-1));
      const auto found=index.find(key);
      if(found==index.end())continue;
      return ThinFeatureCell{cellSize(found->second),solid[found->second]!=0};
    }
    return std::nullopt;
  }

  // Measured endpoints are on the CAD inside the root partition. At each octree node, split
  // their parameter interval by its three dyadic child planes and visit only the children
  // traversed for positive length, in ascending parameter order. A probe parallel to a plane
  // uses the same normalized coordinate and tie convention as point lookup. Intervals caused
  // only by roundoff at a shared edge/corner do not count. At a leaf the segment adds
  // (length inside the leaf) / (leaf size) to S. The walk stops once S reaches `stopAt`: the
  // probe is then resolved whatever else it crosses.
  void cross(const ThinFeatureProbe& probe,const Key& key,double begin,double end,double length,
             double tolerance,double stopAt,ProbeSpan& span) const {
    if(const auto leaf=index.find(key);leaf!=index.end()) {
      const double h=cellSize(leaf->second);
      const double inside=(end-begin)*length;
      span.crossed=true;
      span.cells+=inside/h;
      span.anySize=std::min(span.anySize,h);
      if(inside>tolerance)span.minSize=std::min(span.minSize,h);
      return;
    }
    if(key[0]>=maxLevel)return;

    std::array<double,5> cuts{begin,end,end,end,end};
    Point splitParameters{};
    for(size_t d=0;d<3;++d) {
      const double fraction=std::ldexp(static_cast<double>(key[d+1])+.5,-static_cast<int>(key[0]));
      const double width=mesh.domain.max[d]-mesh.domain.min[d];
      if(probe.halfSegment[d]==0) {
        const double position=(probe.midpoint[d]-mesh.domain.min[d])/width;
        splitParameters[d]=position>=fraction?-infinity:infinity;
        continue;
      }
      const double plane=mesh.domain.min[d]+width*fraction;
      splitParameters[d]=(plane-probe.midpoint[d])/probe.halfSegment[d];
      cuts[d+1]=std::clamp(splitParameters[d],begin,end);
    }
    std::sort(cuts.begin(),cuts.end());
    for(size_t i=1;i<cuts.size() && span.cells<stopAt;++i) {
      if(cuts[i]-cuts[i-1]<=parameterRoundoff)continue;
      const double parameter=std::midpoint(cuts[i-1],cuts[i]);
      Key child{key[0]+1,0,0,0};
      for(size_t d=0;d<3;++d) {
        const bool high=probe.halfSegment[d]>=0?parameter>=splitParameters[d]:parameter<splitParameters[d];
        child[d+1]=2*key[d+1]+static_cast<uint32_t>(high);
      }
      cross(probe,child,cuts[i-1],cuts[i],length,tolerance,stopAt,span);
    }
  }

  /// The cell widths `given` spans (see ProbeSpan). `stopAt` ends the walk early once S reaches
  /// it; pass infinity for a full walk (the readout of a lost feature). A segment and its
  /// reverse are walked in one orientation (first non-zero component of halfSegment positive),
  /// so both accumulate S in the same order and give the same bits. That bit identity holds
  /// under exact negation (same midpoint, halfSegment negated); a reverse measured from the
  /// other face carries its own rounding, and the tolerance term, not bit identity, keeps its
  /// verdict.
  ProbeSpan crossedBy(const ThinFeatureProbe& given,double tolerance,double stopAt) const {
    if(given.halfSegment==Point{})return {};
    ThinFeatureProbe probe=given;
    for(const double component:probe.halfSegment) {
      if(component==0)continue;
      if(component<0)for(double& c:probe.halfSegment)c=-c;
      break;
    }
    const auto& half=probe.halfSegment;
    const double length=std::sqrt(half[0]*half[0]+half[1]*half[1]+half[2]*half[2]);
    if(!(length>0) || !std::isfinite(length))return {};
    // Clip endpoint roundoff at the outer box before assigning intervals to leaves.
    double begin=-1,end=1;
    for(size_t d=0;d<3;++d) {
      const double middle=probe.midpoint[d],half=probe.halfSegment[d];
      if(!std::isfinite(middle) || !std::isfinite(half))return {};
      if(half==0) {
        if(middle<mesh.domain.min[d] || middle>mesh.domain.max[d])return {};
        continue;
      }
      const double a=(mesh.domain.min[d]-middle)/half;
      const double b=(mesh.domain.max[d]-middle)/half;
      begin=std::max(begin,std::min(a,b));
      end=std::min(end,std::max(a,b));
    }
    ProbeSpan span;
    if(end-begin>parameterRoundoff)cross(probe,Key{},begin,end,length,tolerance,stopAt,span);
    return span;
  }
};

/// Metres as millimetres for message text: the one formatter the Uniform text uses too
/// (thin_features.hpp; no exponent form, 2C.5b).
std::string thinMm(double metres,int sigFigs) {return thinFeatureMmText(metres,sigFigs);}
std::string thinLocation(const Point& p) {return thinFeatureLocationText(p);}
const char* thinKind(ThinFeatureKind k) {return k==ThinFeatureKind::Wall?"wall":"gap";}
std::string thinResolves(const ThinFeatureGroup& g) {
  return thinMm(g.recommendedCellSize,3)+" mm or finer resolves it ("+std::to_string(kMinCellsAcross)+" cells across).";
}

/// One warning for the thinnest of `groups` (all Lost or all Unresolved, thinnest first).
SimWarning adaptiveThinWarning(const std::vector<ThinFeatureGroup>& groups,bool lost) {
  const ThinFeatureGroup& g=groups.front();
  const std::string kind=thinKind(g.kind);
  std::string msg=lost?
      "Thin "+kind+" lost by the adaptive mesh: a "+thinMm(g.thickness,3)+" mm "+kind+" at "+thinLocation(g.location)+
          (g.kind==ThinFeatureKind::Wall?" is mostly missing from the adaptive mesh":" is mostly filled solid")+
          " at a cell size of "+thinMm(g.cellSize,3)+" mm.":
      "Thin "+kind+" under-resolved: a "+thinMm(g.thickness,3)+" mm "+kind+" at "+thinLocation(g.location)+
          " spans fewer than "+std::to_string(kMinCellsAcross)+" cells at a cell size of "+thinMm(g.cellSize,3)+" mm.";
  // h is h_min, the smallest leaf the thinnest probe crosses over more than the tolerance. The
  // maximum cell size, the refinement regions or a coarse pass may set it as well as the
  // minimum cell size: name the local size only.
  msg+=" A cell size of "+thinResolves(g);
  const size_t others=groups.size()-1;
  if(others>0)
    msg+=" "+std::to_string(others)+(others==1?" other thin feature is":" other thin features are")+
        (lost?" also lost":" also under-resolved")+"; the same cell size resolves "+(others==1?"it.":"them.");
  return {lost?kThinFeatureLostCode:kThinFeatureUnresolvedCode,WarningSeverity::Warning,std::move(msg)};
}

/// Classify a successful preparation: thinWarnings (at most one per code) and one diagnostic
/// per warning, located on the thinnest group of its code, with the RefineRegion action.
void classifyAdaptiveThinFeatures(AdaptivePlatePreparation& p,const ThinFeatureMeasurement& m) {
  if(m.skipped) {
    SimWarning w{kThinFeatureCheckSkippedCode,WarningSeverity::Info,
        "Thin-feature check skipped: the mesh needs more than "+std::to_string(m.triangleTests)+
        " ray-triangle tests. Walls, fins and gaps under "+std::to_string(kMinCellsAcross)+
        " cells across are not reported."};
    AdaptivePreparationDiagnostic diagnostic;diagnostic.code=w.code;diagnostic.message=w.message;
    diagnostic.severity=w.severity;diagnostic.entityId="plate";
    p.preparationDiagnostics.push_back(std::move(diagnostic));p.thinWarnings.push_back(std::move(w));
    return;
  }
  if(m.probes.empty())return;
  const PartitionLeaves leaves(*p.partition,p.solid);
  // The cell-width sum only changes the under-resolution rule. A fin can still vanish across two
  // void leaves, so retain the existing midpoint-occupancy and grouping test for loss.
  auto midpointGroups=classifyThinFeatures(m,[&leaves](const Point& x){return leaves(x);});
  std::vector<ThinFeatureGroup> lost;
  std::vector<uint8_t> lostKinds(m.triangleCount,0);
  const auto kindBit=[](ThinFeatureKind kind){return uint8_t{1}<<static_cast<unsigned>(kind);};
  for(auto& group:midpointGroups) {
    if(!group.lost)continue;
    for(size_t triangle:group.triangles)lostKinds[triangle]|=kindBit(group.kind);
    lost.push_back(std::move(group));
  }
  if(!lost.empty()) {
    auto& first=lost.front();
    // The group keeps the first thinnest probe in measurement order. Find the same probe
    // to report h_min, the smallest leaf it crossed, rather than the leaf at its midpoint.
    for(const auto& probe:m.probes) {
      if(probe.kind!=first.kind || probe.thickness!=first.thickness || probe.midpoint!=first.location ||
          !std::binary_search(first.triangles.begin(),first.triangles.end(),probe.source))continue;
      const auto span=leaves.crossedBy(probe,m.tolerance,PartitionLeaves::infinity);
      if(span.crossed)first.cellSize=span.cellSize();
      break;
    }
  }
  // [F] ruling 21: unresolved when S + tol / h_min < kMinCellsAcross. On leaves of one size h,
  // S = t / h and this is the Uniform rule t + tol < kMinCellsAcross * h.
  constexpr double cellsAcross=static_cast<double>(kMinCellsAcross);
  const auto unresolved=classifyThinFeatureProbes(m,[&](const ThinFeatureProbe& probe)
      ->std::optional<ThinFeatureCell> {
    const auto cell=leaves(probe.midpoint);
    const auto bit=kindBit(probe.kind);
    if(!cell || ((lostKinds[probe.source]|lostKinds[probe.hit])&bit))return std::nullopt;
    const auto span=leaves.crossedBy(probe,m.tolerance,cellsAcross);
    if(!span.crossed || !(span.cells<cellsAcross))return std::nullopt;
    const double h=span.cellSize();
    if(!(span.cells+m.tolerance/h<cellsAcross))return std::nullopt;
    return ThinFeatureCell{h,cell->solid};
  });
  // The second pass keeps only the probes under two cell widths, a different denominator. Its
  // midpoint majority cannot turn a feature into LOST after the original grouping says it survives.
  for(const bool isLost:{true,false}) {
    const auto& set=isLost?lost:unresolved;
    if(set.empty())continue;
    auto w=adaptiveThinWarning(set,isLost);
    AdaptivePreparationDiagnostic diagnostic;diagnostic.code=w.code;diagnostic.message=w.message;
    diagnostic.severity=w.severity;diagnostic.entityId="plate";diagnostic.worldLocation=set.front().location;
    diagnostic.actions={AdaptivePreparationAction::RefineRegion};
    p.preparationDiagnostics.push_back(std::move(diagnostic));p.thinWarnings.push_back(std::move(w));
  }
}

/// The geometry refusal's suffix: the thin feature nearest the refused region (thinnest first
/// on a tie, or with no region), kept against the minimum cell size. Empty when none is thin.
std::string thinRefusalSuffix(const ThinFeatureMeasurement& m,double minCellSize,const std::optional<ad::Box>& region) {
  if(m.skipped || !positive(minCellSize))return {};
  const auto groups=classifyThinFeatures(m,[minCellSize](const Point&){return std::optional<ThinFeatureCell>(ThinFeatureCell{minCellSize,true});});
  if(groups.empty())return {};
  const auto distance=[&](const Point& x) {
    double s=0;
    for(size_t d=0;d<3;++d){const double e=std::max({region->min[d]-x[d],0.0,x[d]-region->max[d]});s+=e*e;}
    return s;
  };
  const ThinFeatureGroup* nearest=&groups.front();
  if(region) {
    double best=std::numeric_limits<double>::infinity();
    for(const auto& g:groups) {
      double closest=std::numeric_limits<double>::infinity();
      for(const auto& probe:m.probes)
        if(probe.kind==g.kind && std::binary_search(g.triangles.begin(),g.triangles.end(),probe.source))
          closest=std::min(closest,distance(probe.midpoint));
      if(closest<best){best=closest;nearest=&g;}
    }
  }
  const auto& g=*nearest;
  return " Nearest thin feature: a "+thinMm(g.thickness,3)+" mm "+thinKind(g.kind)+" at "+thinLocation(g.location)+"; a minimum cell size of "+thinResolves(g);
}
// E17 1D.12 ([F] ruling 61 (c)): the tree level at which buildMesh stops refining for a target of
// minCellSize in this domain. buildMesh splits a leaf for a region target when its own exact test
// (exceedsTarget, private to libs/conduction) holds, and that test depends on the domain, the
// leaf's level and the target only, never on the leaf's position. So the mesher itself is asked:
// a region at one corner of the same domain, with the floor as its target, is refined down to
// the first level the test refuses, and every cell at that level or deeper cannot be refined by a
// request whose target is the floor. No tolerance is chosen here. Nullopt when the probe cannot
// be built; then no cell counts as being at the floor, as before this step.
std::optional<uint32_t> meshFloorLevel(const ad::Box& domain,double minCellSize) {
  ad::MeshPolicy probe;probe.domain=domain;probe.minCellSize=minCellSize;probe.maxCellSize=minCellSize;
  for(size_t d=0;d<3;++d)probe.maxCellSize=std::max(probe.maxCellSize,domain.max[d]-domain.min[d]);
  probe.maxCells=int64_t{1}<<20;
  ad::Box corner{domain.min,domain.min};
  for(size_t d=0;d<3;++d)corner.max[d]=std::nextafter(domain.min[d],std::numeric_limits<double>::infinity());
  probe.regions={{"floor-probe",corner,minCellSize}};
  const auto built=ad::buildMesh(probe);
  if(!built.ok())return std::nullopt;
  uint32_t level=0;
  for(const auto& cell:built.mesh.cells)level=std::max(level,cell.level);
  return level;
}
} // namespace

std::optional<PlateSourceAttachment> describePlateSourceAttachment(const HeatSourceRect& source,
    const Point& plateMin,const Point& plateMax,const std::optional<IhsBlockSpec>& ihs) {
  if((source.face && static_cast<int>(*source.face)>5) || !std::isfinite(source.x) ||
      !std::isfinite(source.y) || !positive(source.w) || !positive(source.d))return std::nullopt;
  for(size_t d=0;d<3;++d)if(!std::isfinite(plateMin[d]) || !std::isfinite(plateMax[d]) || !(plateMax[d]>plateMin[d]))return std::nullopt;
  if(ihs && (!positive(ihs->thicknessMm) || !positive(ihs->w) || !positive(ihs->d) ||
      !std::isfinite(ihs->x) || !std::isfinite(ihs->y)))return std::nullopt;
  PlateSimInput model;model.ihsBlock=ihs;
  const auto attachment=sourceSurface(source,model,MeshBounds{plateMin,plateMax},ihs?2:1);
  PlateSourceAttachment result;result.axis=attachment.axis;result.direction=attachment.direction;
  result.min=attachment.footprint.min;result.max=attachment.footprint.max;
  result.min[result.axis]=result.max[result.axis]=attachment.plane;
  if(attachment.owner==2)result.surfaceId="ihs";
  return result;
}

std::optional<std::string> adaptivePlateCapabilityIssue(const PlateSimInput& input) {
  if(std::any_of(input.load.sources.begin(),input.load.sources.end(),[](const auto& source){return source.tec.has_value();}))
    return "Adaptive TEC operation is not qualified. Select Uniform/manual explicitly.";
  const bool pool=input.wettedMode==WettedMode::FloodedPool || input.wettedMode==WettedMode::Bath;
  if(!input.sourceBodies.empty() && (pool || input.solveFor || input.ihsBlock))
    return "Adaptive source bodies support steady prescribed cooling and channels without inverse solves or an IHS slab. Select Uniform/manual for this composition.";
  if(input.ihsBlock && pool)
    return "Adaptive IHS pool/bath composition is not qualified. Select Uniform/manual explicitly.";
  if(input.flooded && (input.flooded->chargeInverse || input.flooded->jet))
    return "Adaptive flooded pools currently require prescribed level without charge inverse or jet credit. Select Uniform/manual explicitly.";
  return std::nullopt;
}

/// How a preparation gets the plate mesh's thin-feature measurement (spec 2C, step 2C.5b).
struct ThinFeatureSource {
  /// The measurement, filled on first use and then shared: the caller's holder, so a simulate's
  /// later passes reuse what an earlier pass measured.
  std::shared_ptr<const ThinFeatureMeasurement>& held;
  /// Where a missing measurement comes from: this cache when given, else measureThinFeatures.
  ThinFeatureMeasurementCache* cache{nullptr};
  /// False when the caller discards an E16_GEOMETRY_UNRESOLVED refusal unread (a simulate pass
  /// that will retry finer): the suffix is then not built, and nothing is measured for it.
  bool refusalSuffix{true};
};

static AdaptivePlatePreparation prepareAdaptivePlateImpl(const PlateSimInput& input,
    const AdaptiveDiscretizationPolicy& policy,const std::function<bool()>& cancel,
    const std::vector<ad::RefinementRegion>& solutionRegions,const ThinFeatureSource& thin) {
  AdaptivePlatePreparation p;p.input=input;
  // Spec 2C: measured on first use only, where its result is written: the classification of a
  // successful preparation, or the suffix of a geometry refusal about the plate that the caller
  // keeps. Every earlier refusal, and a cancel, returns before anything is measured (2C.5b).
  const auto thinFeatures=[&]()->const ThinFeatureMeasurement& {
    if(!thin.held)thin.held=thin.cache?thin.cache->measure(input.mesh):
        std::make_shared<const ThinFeatureMeasurement>(measureThinFeatures(input.mesh));
    return *thin.held;
  };
  const auto fail=[&](const std::string& code,const std::string& message,const std::string& entity="") {
    p.refusal=refusal(code,message);
    AdaptivePreparationDiagnostic diagnostic;diagnostic.code=code;diagnostic.message=message;
    if(!entity.empty())diagnostic.entityId=entity;
    using A=AdaptivePreparationAction;
    if(code=="E16_GEOMETRY_UNRESOLVED")diagnostic.actions={A::RefineRegion,A::RepairGeometry,A::SelectUniform};
    else if(code=="E16_GEOMETRY_INVALID")diagnostic.actions={A::RepairGeometry,A::SelectUniform};
    else if(code=="E16_RESOURCE_LIMIT")diagnostic.actions={A::IncreaseBudget,A::SelectUniform};
    else if(code=="E16_ASSIGNMENT_INVALID" || code=="E16_ASSIGNMENT_UNRESOLVED")diagnostic.actions={A::ReviewAssignment,A::RefineRegion};
    else if(code!="E16_CANCELLED")diagnostic.actions={A::ReviewPhysics,A::SelectUniform};
    p.preparationDiagnostics.push_back(std::move(diagnostic));
  };
  if(!input.discretization || input.discretization->mode!=DiscretizationMode::Adaptive ||
      validateDiscretization(*input.discretization)) {
    fail("E16_DISCRETIZATION_INVALID","A valid explicit Adaptive specification is required.");return p;
  }
  if(input.wettedMode!=WettedMode::InternalChannels && input.wettedMode!=WettedMode::AllExceptBase &&
      input.wettedMode!=WettedMode::FloodedPool && input.wettedMode!=WettedMode::Bath) {
    fail("E16_PREPARATION_INVALID","Unknown cooling mode; no boundary model substitution is permitted.");return p;
  }
  size_t assignments=input.load.sources.size()+input.interfaces.size();
  for(const auto& body:input.sourceBodies) {
    if(body.regions.size()>8192 || assignments>8192-body.regions.size()) {
      fail("E16_RESOURCE_LIMIT","Physical assignment count exceeds this algorithm's supported budget.");return p;
    }
    assignments+=body.regions.size();
  }
  if(assignments>8192 || input.sourceBodies.size()>255) {
    fail("E16_RESOURCE_LIMIT","Physical assignment/body count exceeds this algorithm's supported budget.");return p;
  }
  for(const auto& r:input.load.sources) {
    const auto validOptional=[](const std::optional<double>& x){return !x || (std::isfinite(*x) && *x>=0);};
    if((r.face && static_cast<int>(*r.face)>5) ||
        !std::isfinite(r.x) || !std::isfinite(r.y) || !positive(r.w) || !positive(r.d) ||
        !std::isfinite(r.power) || r.power<0 || !validOptional(r.contactResistance) ||
        !validOptional(r.tim1R) || !validOptional(r.tim2R)) {
      fail("E16_ASSIGNMENT_INVALID","Source dimensions, power, face or interface resistance are invalid.");return p;
    }
  }
  if(!positive(input.material.k) || !std::isfinite(input.hCoolant) || input.hCoolant<0 ||
      !std::isfinite(input.Tcoolant) || (input.hAmbient && (!std::isfinite(*input.hAmbient) || *input.hAmbient<0)) ||
      (input.Tambient && !std::isfinite(*input.Tambient))) {
    fail("E16_PREPARATION_INVALID","Material conductivity and cooling data must be finite and physically valid.");return p;
  }
  if(const auto issue=adaptivePlateCapabilityIssue(input)) {fail("E16_ADAPTIVE_UNAVAILABLE",*issue);return p;}
  if(input.wettedMode==WettedMode::Bath && !input.bath) {
    fail("E16_PREPARATION_INVALID","Bath mode requires explicit bath conditions and a physical top seal.");return p;
  }
  if(input.mesh.positions.empty()) {fail("E16_GEOMETRY_INVALID","Plate geometry is empty.");return p;}
  const auto plateBounds=meshBounds(input.mesh);
  std::vector<GeometrySolid> solids{{"plate",input.mesh}};
  std::vector<PlateMaterial> materials{input.material};
  std::vector<ad::Box> bodyBounds;
  std::set<std::string> ids{"plate"};
  for(const auto& b:input.sourceBodies) {
    if(b.id.empty() || !ids.insert(b.id).second || !std::isfinite(b.power) || b.power<0) {
      fail("E16_ASSIGNMENT_INVALID","Source body identities must be unique and power finite and nonnegative.");return p;
    }
    TriangleMesh mesh;
    if(b.component) {
      if(*b.component<0 || static_cast<size_t>(*b.component)>=input.sourceBodyComponents.size() ||
          !input.sourceBodyComponents[static_cast<size_t>(*b.component)]) {
        fail("E16_ASSIGNMENT_INVALID","Source body "+b.id+" has no resolved component geometry.",b.id);return p;
      }
      mesh=*input.sourceBodyComponents[static_cast<size_t>(*b.component)];
    } else {
      if(!std::isfinite(b.x) || !std::isfinite(b.y) || !positive(b.w) || !positive(b.d) || !positive(b.h)) {
        fail("E16_ASSIGNMENT_INVALID","Source body "+b.id+" has invalid dimensions.",b.id);return p;
      }
      const Point lo{plateBounds.min[0]+b.x,plateBounds.min[1]+b.y,plateBounds.min[2]-b.h};
      const Point hi{lo[0]+b.w,lo[1]+b.d,plateBounds.min[2]};
      mesh=makeBoxMesh(lo,hi);
    }
    const auto bounds=meshBounds(mesh);bodyBounds.push_back({bounds.min,bounds.max});
    const auto material=b.material.value_or(input.material);
    if(!positive(material.k)){fail("E16_ASSIGNMENT_INVALID","Source body "+b.id+" has invalid conductivity.",b.id);return p;}
    solids.push_back({b.id,std::move(mesh)});materials.push_back(material);
  }
  if(input.ihsBlock) {
    const auto& s=*input.ihsBlock;
    if(!input.sourceBodies.empty() || !positive(s.w) || !positive(s.d) || !positive(s.thicknessMm) ||
        !std::isfinite(s.x) || !std::isfinite(s.y)) {
      fail("E16_ADAPTIVE_UNAVAILABLE","Adaptive IHS requires a valid slab without source bodies.");return p;
    }
    const Point lo{plateBounds.min[0]+s.x,plateBounds.min[1]+s.y,plateBounds.min[2]-s.thicknessMm*1e-3};
    const Point hi{lo[0]+s.w,lo[1]+s.d,plateBounds.min[2]};
    solids.push_back({"ihs",makeBoxMesh(lo,hi)});materials.push_back(input.material);
  }
  auto physicalRegions=solutionRegions;
  if(const auto seal=bathSealTarget(input,policy,plateBounds))physicalRegions.push_back(*seal);
  for(size_t s=0;s<input.load.sources.size();++s) {
    const auto& r=input.load.sources[s];
    const auto surface=sourceSurface(r,input,plateBounds,solids.size());
    const double target=std::min(policy.maxCellSize,std::max(policy.minCellSize,.5*std::min(r.w,r.d)));
    if(target>=policy.maxCellSize)continue;
    auto box=surface.footprint;
    box.min[surface.axis]=surface.plane-policy.maxCellSize;
    box.max[surface.axis]=surface.plane+policy.maxCellSize;
    physicalRegions.push_back({"source:"+std::to_string(s),box,target});
  }
  if(physicalRegions.size()>8192) {fail("E16_RESOURCE_LIMIT","Physical/solution refinement request budget exceeded.");return p;}
  auto g=prepareAdaptiveGeometry(solids,policy,physicalRegions,cancel);
  if(!g.ok()) {
    std::string message="Adaptive geometry preparation refused.";
    if(!g.diagnostics.empty())message+=" "+g.diagnostics.front().solidId+": "+g.diagnostics.front().message;
    // The suffix names a feature of the plate mesh, so it is added only when the refusal is about
    // the plate's own geometry: its diagnostic names the plate, or names no solid while the plate
    // is the only solid. A refusal that names a source body or the IHS slab, or that cannot be
    // attributed among several solids, keeps its text unchanged (2C.5b, [F] ruling 18).
    const bool aboutPlate=g.diagnostics.empty()?solids.size()==1:
        g.diagnostics.front().solidId=="plate" || (g.diagnostics.front().solidId.empty() && solids.size()==1);
    if(g.status==GeometryStatus::Unresolved && aboutPlate && thin.refusalSuffix)
      message+=thinRefusalSuffix(thinFeatures(),policy.minCellSize,
          g.diagnostics.empty()?std::nullopt:g.diagnostics.front().region);
    fail(g.status==GeometryStatus::BudgetExceeded || g.status==GeometryStatus::AllocationFailed?"E16_RESOURCE_LIMIT":
         g.status==GeometryStatus::Cancelled?"E16_CANCELLED":
         g.status==GeometryStatus::Unresolved?"E16_GEOMETRY_UNRESOLVED":"E16_GEOMETRY_INVALID",message);
    if(!g.diagnostics.empty()) {
      auto& diagnostic=p.preparationDiagnostics.back();
      if(!g.diagnostics.front().solidId.empty())diagnostic.entityId=g.diagnostics.front().solidId;
      if(g.diagnostics.front().region)diagnostic.worldLocation=center(*g.diagnostics.front().region);
    }
    return p;
  }
  auto extracted=ad::extractActiveMesh(g.partition,g.solid,cancel);
  if(!extracted.ok()) {
    fail(extracted.status==ad::BuildStatus::Cancelled?"E16_CANCELLED":
         extracted.status==ad::BuildStatus::AllocationFailed || extracted.status==ad::BuildStatus::BudgetExceeded?"E16_RESOURCE_LIMIT":
         "E16_GEOMETRY_UNRESOLVED",extracted.message);return p;
  }
  p.partition=std::make_shared<const ad::Mesh>(std::move(g.partition));
  p.solid=std::move(g.solid);p.ownerIds=std::move(g.ownerIds);
  p.topologyIdentity="owners:";
  for(size_t owner=0;owner<p.ownerIds.size();++owner) {
    p.topologyIdentity+=std::to_string(p.ownerIds[owner].size())+":"+p.ownerIds[owner]+":"+
        std::to_string(g.ownerEulerCharacteristic[owner])+";";
  }
  p.topologyIdentity+="components:"+std::to_string(g.solidComponents)+":"+
      std::to_string(g.surfaceComponents)+":"+std::to_string(g.enclosedVoidComponents);
  const size_t np=p.partition->cells.size();
  std::vector<int64_t> partitionToActive(np,-1);
  for(size_t c=0;c<np;++c)if(p.solid[c]) {
    partitionToActive[c]=static_cast<int64_t>(p.activeToPartition.size());
    p.activeToPartition.push_back(c);p.owner.push_back(g.owner[c]);
  }
  const auto split=splitSourcePatches(extracted.mesh,p.owner,input,plateBounds,p.ownerIds.size(),2000000,cancel);
  if(split!=PatchSplitStatus::Complete) {
    fail(split==PatchSplitStatus::Cancelled?"E16_CANCELLED":"E16_RESOURCE_LIMIT",
        split==PatchSplitStatus::Cancelled?"Physical source-patch preparation cancelled.":"Physical source-patch subdivision exceeds the face budget.");return p;
  }
  p.diffusion.mesh=std::make_shared<const ad::Mesh>(std::move(extracted.mesh));
  const auto& mesh=*p.diffusion.mesh;
  const size_t nc=mesh.cells.size(),nf=mesh.faces.size();
  std::vector<uint8_t> incidence(nc,0);
  for(const auto& face:mesh.faces) {
    const auto exceeded=[&](size_t cell) {
      if(++incidence[cell]<=24)return false;
      fail("E16_GEOMETRY_UNRESOLVED","Physical source edges create too many patches on one leaf. Refine the source region or reduce the minimum cell size.");
      p.preparationDiagnostics.back().worldLocation=center(mesh.cells[cell].bounds);return true;
    };
    if(exceeded(face.a) || (face.b>=0 && exceeded(static_cast<size_t>(face.b))))return p;
  }
  p.diffusion.cellConductivity.resize(nc);p.diffusion.cellPower.assign(nc,0);
  p.diffusion.boundary.resize(nf);p.diffusion.contactResistance.assign(nf,0);
  p.coolantFace.assign(nf,0);p.faceVoid.assign(nf,-1);
  p.cellCapacity.resize(nc);
  bool capacityValid=true;
  for(size_t c=0;c<nc;++c) {
    const auto& mat=materials[p.owner[c]-1];p.diffusion.cellConductivity[c]=mat.k;
    if(mat.density && mat.cp && positive(*mat.density) && positive(*mat.cp))
      p.cellCapacity[c]=*mat.density * *mat.cp * mesh.cells[c].volume;
    else capacityValid=false;
  }
  if(!capacityValid)p.cellCapacity.clear();
  // Connectivity and exterior classification are made on the complete adaptive
  // void graph. Padding cannot turn an enclosed cavity into an external sink.
  std::vector<std::vector<size_t>> adjacency(np);
  p.exteriorVoid.assign(np,0);std::vector<size_t> stack;
  for(const auto& f:p.partition->faces) {
    if(f.b>=0) {
      const auto b=static_cast<size_t>(f.b);
      if(!p.solid[f.a] && !p.solid[b]) {adjacency[f.a].push_back(b);adjacency[b].push_back(f.a);}
    } else if(!p.solid[f.a] && !p.exteriorVoid[f.a]) {p.exteriorVoid[f.a]=1;stack.push_back(f.a);}
  }
  while(!stack.empty()) {
    const auto c=stack.back();stack.pop_back();
    for(size_t b:adjacency[c])if(!p.exteriorVoid[b]){p.exteriorVoid[b]=1;stack.push_back(b);}
  }
  if(input.wettedMode==WettedMode::Bath) {
    const auto classification=classifyAdaptiveVoids(p,{input.bath->seal},cancel);
    if(!classification.ok()) {
      fail(classification.status==AdaptiveChannelStatus::Cancelled?"E16_CANCELLED":
           classification.status==AdaptiveChannelStatus::AllocationFailed || classification.status==AdaptiveChannelStatus::BudgetExceeded?"E16_RESOURCE_LIMIT":
           "E16_GEOMETRY_UNRESOLVED",classification.error);return p;
    }
    // A partial collar can isolate only a few rim cells while the actual pot
    // remains open to room air. That is not a smaller valid reservoir. Apply
    // the same physical-bounds leak check as channel port preparation before
    // any coolant area, fill volume or thermal field is published.
    for(size_t c=0;c<classification.sealed.size();++c)if(classification.sealed[c])
      for(size_t b:classification.adjacency[c])if(classification.outside[b]) {
        const auto point=center(p.partition->cells[b].bounds);bool inside=true;
        for(size_t d=0;d<3;++d)inside=inside && point[d]>=plateBounds.min[d] && point[d]<=plateBounds.max[d];
        if(inside){fail("E16_GEOMETRY_UNRESOLVED","Bath seal collar is not fully resolved across the cavity mouth; refine its physical region.");return p;}
      }
    if(classification.components.size()!=1) {
      fail("E16_GEOMETRY_UNRESOLVED","Adaptive bath requires one connected sealed reservoir; review the seal and cavity geometry.");return p;
    }
    p.exteriorVoid=classification.outside;
  }
  using PatchSide=std::tuple<size_t,uint8_t,int8_t>;
  struct BoundaryLink {ad::Box bounds;int64_t voidCell;std::optional<Point> normal;};
  std::map<PatchSide,std::vector<BoundaryLink>> voidByPatch;
  if(g.boundaryNormal.size()!=p.partition->faces.size()) {
    fail("E16_GEOMETRY_INVALID","Physical boundary normal metadata is incomplete.");return p;
  }
  for(size_t fi=0;fi<p.partition->faces.size();++fi) {
    const auto& f=p.partition->faces[fi];
    if(f.b>=0) {
      const auto b=static_cast<size_t>(f.b);
      if(p.solid[f.a] && !p.solid[b])voidByPatch[{static_cast<size_t>(partitionToActive[f.a]),f.axis,f.direction}].push_back({f.bounds,f.b,g.boundaryNormal[fi]});
      if(!p.solid[f.a] && p.solid[b])voidByPatch[{static_cast<size_t>(partitionToActive[b]),f.axis,static_cast<int8_t>(-f.direction)}].push_back({f.bounds,f.a,g.boundaryNormal[fi]});
    } else if(p.solid[f.a])
      voidByPatch[{static_cast<size_t>(partitionToActive[f.a]),f.axis,f.direction}].push_back({f.bounds,-1,g.boundaryNormal[fi]});
  }
  auto field=std::make_shared<AdaptivePlateField>();
  field->domainMin=mesh.domain.min;field->domainMax=mesh.domain.max;
  field->requestedPolicy=*input.discretization->adaptive;field->meshFingerprint=mesh.fingerprint;
  field->minCellSize=std::numeric_limits<double>::infinity();field->maxCellSize=0;
  field->cells.reserve(nc);field->patches.resize(nf);
  for(size_t c=0;c<nc;++c) {
    const auto& cell=mesh.cells[c];AdaptivePlateCell physical;
    physical.min=cell.bounds.min;physical.max=cell.bounds.max;
    physical.bodyId=p.owner[c]==1?"":p.ownerIds[p.owner[c]-1];field->cells.push_back(physical);
    for(size_t d=0;d<3;++d) {
      const double h=cell.bounds.max[d]-cell.bounds.min[d];
      field->minCellSize=std::min(field->minCellSize,h);field->maxCellSize=std::max(field->maxCellSize,h);
    }
  }
  std::map<std::pair<std::string,std::string>,double> resistance;
  std::set<std::pair<std::string,std::string>> usedInterfaces;
  for(const auto& i:input.interfaces) {
    if(!ids.contains(i.a) || !ids.contains(i.b) || i.a==i.b || !std::isfinite(i.resistance) || i.resistance<0 ||
        i.timThicknessMm.has_value()!=i.timK.has_value() ||
        (i.timThicknessMm && (!positive(*i.timThicknessMm) || !positive(*i.timK)))) {
      fail("E16_ASSIGNMENT_INVALID","A contact names missing bodies or has invalid resistance/TIM data.");return p;
    }
    auto pair=std::minmax(i.a,i.b);
    if(resistance.contains(pair)){fail("E16_ASSIGNMENT_INVALID","Duplicate physical contact assignment.");return p;}
    resistance[pair]=(i.resistance+(i.timThicknessMm?*i.timThicknessMm / *i.timK * 1e3:0))*1e-6;
  }
  for(size_t f=0;f<nf;++f) {
    const auto& face=mesh.faces[f];auto& patch=field->patches[f];
    patch.a=face.a;patch.b=face.b;patch.axis=face.axis;patch.direction=face.direction;
    patch.min=face.bounds.min;patch.max=face.bounds.max;patch.area=face.area;
    if(face.b>=0) {
      const size_t b=static_cast<size_t>(face.b);
      if(p.owner[face.a]!=p.owner[b]) {
        const auto pair=std::minmax(p.ownerIds[p.owner[face.a]-1],p.ownerIds[p.owner[b]-1]);
        const auto found=resistance.find(pair);
        if(found!=resistance.end()){p.diffusion.contactResistance[f]=found->second;usedInterfaces.insert(pair);}
        patch.kind=AdaptivePatchKind::Contact;
        patch.entityId="contact:"+std::to_string(pair.first.size())+":"+pair.first+":"+
            std::to_string(pair.second.size())+":"+pair.second;
      }
      continue;
    }
    const auto found=voidByPatch.find({face.a,face.axis,face.direction});
    std::optional<Point> normal;
    if(found!=voidByPatch.end())for(const auto& [bounds,voidCell,physicalNormal]:found->second) {
      bool contains=true;for(size_t d=0;d<3;++d)if(bounds.min[d]>face.bounds.min[d] || bounds.max[d]<face.bounds.max[d])contains=false;
      if(contains){p.faceVoid[f]=voidCell;normal=physicalNormal;break;}
    }
    if(!normal) {fail("E16_GEOMETRY_UNRESOLVED","An exposed thermal patch has no unambiguous physical CAD normal.");return p;}
    const double exchangeArea=face.area*std::abs((*normal)[face.axis]);
    patch.exchangeArea=exchangeArea;
    const bool exterior=p.faceVoid[f]<0 || p.exteriorVoid[static_cast<size_t>(p.faceVoid[f])];
    const bool base=(face.axis==2 && face.direction<0 && cadPlane(face.center[2],plateBounds.min[2]));
    const bool plate=p.owner[face.a]==1;
    const bool internal=input.wettedMode==WettedMode::InternalChannels || input.wettedMode==WettedMode::Bath;
    const bool wet=plate && !base && (internal?!exterior:exterior);
    if(wet && exchangeArea>0) {
      p.coolantFace[f]=1;p.wettedArea+=exchangeArea;patch.kind=AdaptivePatchKind::Coolant;patch.entityId="coolant";
      p.diffusion.boundary[f]={ad::DiffusionBoundaryKind::Robin,input.Tcoolant,input.hCoolant*exchangeArea/face.area,0};
    } else if(plate && !base && exterior && exchangeArea>0 && input.hAmbient.value_or(0)>0) {
      patch.kind=AdaptivePatchKind::Ambient;patch.entityId="ambient";
      p.diffusion.boundary[f]={ad::DiffusionBoundaryKind::Robin,input.Tambient.value_or(input.Tcoolant),*input.hAmbient*exchangeArea/face.area,0};
    }
  }
  if(usedInterfaces.size()!=resistance.size()){fail("E16_ASSIGNMENT_UNRESOLVED","A physical contact has no resolved mating area. Refine or review the named bodies.");return p;}
  // Authored rectangles intersect true physical patches in their two world
  // tangent coordinates. Every watt is accounted; missing/partial footprints
  // refuse rather than migrating to another body or dropping power.
  p.sourcePatchAreas.resize(input.load.sources.size());
  for(size_t s=0;s<input.load.sources.size();++s) {
    if(cancel && cancel()){fail("E16_CANCELLED","Physical source placement cancelled.");return p;}
    const auto& r=input.load.sources[s];
    if(!std::isfinite(r.x) || !std::isfinite(r.y) || !positive(r.w) || !positive(r.d) ||
        !std::isfinite(r.power) || r.power<0 || (r.contactResistance && (!std::isfinite(*r.contactResistance) || *r.contactResistance<0))) {
      fail("E16_ASSIGNMENT_INVALID","A source rectangle has invalid dimensions, power or contact resistance.");return p;
    }
    const auto source=sourceSurface(r,input,plateBounds,p.ownerIds.size());
    const size_t axis=source.axis;const int sign=source.direction;
    const auto& footprint=source.footprint;const auto plane=source.plane;const auto targetOwner=source.owner;
    double area=0;
    for(size_t f=0;f<nf;++f) {
      const auto& face=mesh.faces[f];
      if(face.b>=0 || face.axis!=axis || face.direction!=sign || p.owner[face.a]!=targetOwner || !cadPlane(face.center[axis],plane))continue;
      const double a=patchArea(face,footprint);if(a>0){p.sourcePatchAreas[s].push_back({f,a});area+=a;}
    }
    if(!(area>0) || std::abs(area-r.w*r.d)>1e-5*r.w*r.d) {
      fail("E16_ASSIGNMENT_UNRESOLVED","Source "+r.label.value_or(std::to_string(s+1))+" has a missing or partial physical footprint. Review its face and dimensions.","source:"+std::to_string(s));return p;
    }
    for(const auto& [f,a]:p.sourcePatchAreas[s]) {
      if(p.diffusion.boundary[f].kind!=ad::DiffusionBoundaryKind::Neumann) {
        if(p.coolantFace[f]){p.wettedArea-=field->patches[f].exchangeArea.value_or(mesh.faces[f].area);p.coolantFace[f]=0;}
        p.diffusion.boundary[f]={ad::DiffusionBoundaryKind::Neumann,0,0,0};
      }
      p.diffusion.boundary[f].power+=r.power*a/area;
      field->patches[f].kind=AdaptivePatchKind::Source;field->patches[f].entityId="source:"+std::to_string(s);
    }
    p.appliedPower+=r.power;
  }
  for(size_t s=0;s<input.sourceBodies.size();++s) {
    if(cancel && cancel()){fail("E16_CANCELLED","Physical body/source preparation cancelled.");return p;}
    const auto& b=input.sourceBodies[s];const uint32_t owner=static_cast<uint32_t>(s+2);
    std::vector<double> residualVolume(nc,0);
    for(size_t c=0;c<nc;++c)if(p.owner[c]==owner)residualVolume[c]=mesh.cells[c].volume;
    double regionPower=0;std::vector<ad::Box> regionBoxes;
    for(const auto& r:b.regions) {
      if(!std::isfinite(r.x) || !std::isfinite(r.y) || !std::isfinite(r.z) || !positive(r.w) || !positive(r.d) || !positive(r.h) || !std::isfinite(r.power) || r.power<0) {
        fail("E16_ASSIGNMENT_INVALID","Source region has invalid bounds or power.");return p;
      }
      const auto& bb=bodyBounds[s];ad::Box box;
      box.min={bb.min[0]+r.x,bb.min[1]+r.y,bb.max[2]-r.z-r.h};box.max={box.min[0]+r.w,box.min[1]+r.d,bb.max[2]-r.z};
      for(const auto& other:regionBoxes)if(overlap(box,other)>0){fail("E16_ASSIGNMENT_INVALID","Source regions overlap in physical space.");return p;}
      regionBoxes.push_back(box);regionPower+=r.power;double volume=0;int64_t intersected=0;
      for(size_t c=0;c<nc;++c)if(p.owner[c]==owner) {
        const double v=overlap(mesh.cells[c].bounds,box);volume+=v;if(v>0)++intersected;
      }
      const double authored=r.w*r.d*r.h;
      if(!(volume>0) || std::abs(volume-authored)>1e-5*authored){fail("E16_ASSIGNMENT_UNRESOLVED","A body heat region is not fully resolved inside its named body.");return p;}
      for(size_t c=0;c<nc;++c)if(p.owner[c]==owner) {
        const double v=overlap(mesh.cells[c].bounds,box);
        p.diffusion.cellPower[c]+=r.power*v/volume;residualVolume[c]=std::max(0.0,residualVolume[c]-v);
      }
      p.regionPlacements.push_back({b.id+"."+(r.id.empty()?"region"+std::to_string(regionBoxes.size()):r.id),
          "region",r.power,intersected,r.w*r.d,r.power/(r.w*r.d),0});
    }
    if(regionPower>b.power){fail("E16_ASSIGNMENT_INVALID","Body heat regions exceed the body's total power.");return p;}
    const double remaining=b.power-regionPower;
    const double volume=std::accumulate(residualVolume.begin(),residualVolume.end(),0.0);
    if(remaining>0 && !(volume>0)){fail("E16_ASSIGNMENT_INVALID","No unassigned body volume remains for its residual power.");return p;}
    if(volume>0)for(size_t c=0;c<nc;++c)p.diffusion.cellPower[c]+=remaining*residualVolume[c]/volume;
    p.appliedPower+=b.power;
  }
  // Budget all cell and trace unknowns explicitly. A cell budget is not an
  // assertion that the much larger matrix allocation will fit.
  p.diffusion.limits.maxDofs=std::min<size_t>(2000000,static_cast<size_t>(policy.maxCells)*6);
  p.diffusion.limits.maxNonzeros=std::min<size_t>(40000000,p.diffusion.limits.maxDofs*32);
  p.estimatedDofs=nc+nf+static_cast<size_t>(std::count_if(p.diffusion.contactResistance.begin(),
      p.diffusion.contactResistance.end(),[](double resistance){return resistance>0;}));
  field->dofs=p.estimatedDofs;
  p.diffusion.limits.maxIterations=static_cast<size_t>(std::max(1,input.maxIterations.value_or(10000)));
  p.diffusion.limits.relativeTolerance=1e-11;p.diffusion.limits.absoluteTolerance=1e-9;
  field->physicalFingerprint=physicalFingerprint(p);p.geometryField=std::move(field);
  classifyAdaptiveThinFeatures(p,thinFeatures());
  return p;
}

static AdaptivePlatePreparation prepareAdaptivePlateGuarded(const PlateSimInput& input,
    const AdaptiveDiscretizationPolicy& policy,const std::function<bool()>& cancel,
    const std::vector<ad::RefinementRegion>& solutionRegions,const ThinFeatureSource& thin) {
  try {return prepareAdaptivePlateImpl(input,policy,cancel,solutionRegions,thin);}
  catch(const std::bad_alloc&) {
    AdaptivePlatePreparation p;p.refusal=refusal("E16_RESOURCE_LIMIT","Adaptive physical preparation allocation failed; no partial model was published.");return p;
  } catch(const std::length_error&) {
    AdaptivePlatePreparation p;p.refusal=refusal("E16_RESOURCE_LIMIT","Adaptive physical preparation exceeded an allocation limit; no partial model was published.");return p;
  }
}

AdaptivePlatePreparation prepareAdaptivePlate(const PlateSimInput& input,
    const AdaptiveDiscretizationPolicy& policy,const std::function<bool()>& cancel,
    const std::vector<ad::RefinementRegion>& solutionRegions,std::shared_ptr<const ThinFeatureMeasurement> thinFeatures) {
  return prepareAdaptivePlateGuarded(input,policy,cancel,solutionRegions,ThinFeatureSource{thinFeatures,nullptr,true});
}

PlateSimResult publishAdaptivePlate(const AdaptivePlatePreparation& p,const ad::DiffusionResult& sol) {
  if(!sol.ok())return refusal(sol.status==ad::DiffusionStatus::BudgetExceeded || sol.status==ad::DiffusionStatus::AllocationFailed?"E16_RESOURCE_LIMIT":
      sol.status==ad::DiffusionStatus::Cancelled?"E16_CANCELLED":"E16_SOLVE_FAILED",sol.message);
  const auto finiteValues=[](const auto& values){return std::all_of(values.begin(),values.end(),[](double x){return std::isfinite(x);});};
  if(!p.ok() || sol.meshFingerprint!=p.diffusion.mesh->fingerprint || sol.cellTemperature.size()!=p.diffusion.mesh->cells.size() ||
      sol.traceA.size()!=p.diffusion.mesh->faces.size() || sol.traceB.size()!=sol.traceA.size() ||
      sol.fluxA.size()!=sol.traceA.size() || sol.fluxB.size()!=sol.traceA.size() ||
      p.geometryField->cells.size()!=sol.cellTemperature.size() || p.geometryField->patches.size()!=sol.traceA.size() ||
      p.owner.size()!=sol.cellTemperature.size() || p.diffusion.cellConductivity.size()!=sol.cellTemperature.size() ||
      p.diffusion.boundary.size()!=sol.traceA.size() || p.diffusion.contactResistance.size()!=sol.traceA.size() ||
      p.sourcePatchAreas.size()!=p.input.load.sources.size() ||
      !finiteValues(sol.cellTemperature) || !finiteValues(sol.traceA) || !finiteValues(sol.traceB) ||
      !finiteValues(sol.fluxA) || !finiteValues(sol.fluxB) || !std::isfinite(sol.residual) || sol.residual<0 ||
      sol.iterations>static_cast<size_t>(std::numeric_limits<int>::max()) ||
      !std::isfinite(p.appliedPower) || !std::isfinite(p.wettedArea))
    return refusal("E16_FIELD_INVALID","Diffusion field does not match its prepared physical model.");
  PlateSimResult r;r.ok=true;r.totalPower=p.appliedPower;r.wettedArea=p.wettedArea;
  r.iterations=static_cast<int>(sol.iterations);r.residual=sol.residual;
  auto field=std::make_shared<AdaptivePlateField>(*p.geometryField);
  field->executionBackend=sol.executionBackend;
  if(!sol.executionDevice.empty())field->executionDevice=sol.executionDevice;
  if(!sol.executionFallbackReason.empty()) {
    field->executionFallbackReason=sol.executionFallbackReason;
    r.warnings.push_back({"E16_GPU_CPU_FALLBACK",WarningSeverity::Warning,sol.executionFallbackReason});
  }
  field->physicalFingerprint=physicalFingerprint(p);
  field->dofs=sol.system.dofs.size();
  r.provenance=ResultProvenance{};
  r.provenance->engineVersion=field->algorithmVersion;
  r.provenance->audits.push_back({AuditLevel::Cg,static_cast<int>(sol.iterations),
      static_cast<int>(p.diffusion.limits.maxIterations),sol.residual,true});
  const auto& mesh=*p.diffusion.mesh;
  r.Tmax=-std::numeric_limits<double>::infinity();
  std::vector<Point> gradient(mesh.cells.size());
  for(size_t c=0;c<mesh.cells.size();++c) {
    field->cells[c].temperature=sol.cellTemperature[c];
    if(sol.cellTemperature[c]>r.Tmax){r.Tmax=sol.cellTemperature[c];r.TmaxLocation=center(mesh.cells[c].bounds);}
  }
  double qout=0;
  for(size_t f=0;f<mesh.faces.size();++f) {
    auto& patch=field->patches[f];const auto& face=mesh.faces[f];
    patch.traceA=sol.traceA[f];patch.traceB=sol.traceB[f];patch.heatRateA=sol.fluxA[f];patch.heatRateB=sol.fluxB[f];
    gradient[face.a][face.axis]+=face.area*face.direction*(sol.traceA[f]-sol.cellTemperature[face.a])/mesh.cells[face.a].volume;
    if(face.b>=0) {
      const auto b=static_cast<size_t>(face.b);
      gradient[b][face.axis]-=face.area*(sol.traceB[f]-sol.cellTemperature[b])/mesh.cells[b].volume;
    } else if(p.diffusion.boundary[f].kind!=ad::DiffusionBoundaryKind::Neumann)qout+=sol.fluxA[f];
  }
  for(size_t c=0;c<mesh.cells.size();++c) {
    for(double& g:gradient[c])g*=-p.diffusion.cellConductivity[c];
    field->cells[c].heatFlux=gradient[c];
  }
  double baseSum=0,baseArea=0;
  std::vector<ContactSourceResult> contacts;std::vector<LoadPlacementResult> placements;
  for(size_t s=0;s<p.input.load.sources.size();++s) {
    const auto& source=p.input.load.sources[s];double sum=0,area=0,peak=-std::numeric_limits<double>::infinity();
    for(const auto& [f,a]:p.sourcePatchAreas[s]) {
      if(f>=sol.traceA.size() || !std::isfinite(a) || !(a>0))return refusal("E16_FIELD_INVALID","Source patch accounting is invalid.");
      sum+=a*sol.traceA[f];area+=a;peak=std::max(peak,sol.traceA[f]);
    }
    baseSum+=sum;baseArea+=area;
    const double mean=sum/area;
    placements.push_back({source.label.value_or("rect#"+std::to_string(s+1)),"rect",source.power,
        static_cast<int64_t>(p.sourcePatchAreas[s].size()),area,source.power/area,1});
    { // Adaptive publishes every source's engine-owned mean and peak observable.
      ContactSourceResult contact;contact.label=source.label;contact.TbaseAvg=mean;
      contact.appliedPower=source.power;contact.contactResistance=source.contactResistance.value_or(0);
      double drop=source.power/area*contact.contactResistance*1e-6;
      if(p.input.ihsBlock) {
        const auto& h=*p.input.ihsBlock;
        const bool on=source.x>=h.x && source.y>=h.y && source.x+source.w<=h.x+h.w && source.y+source.d<=h.y+h.d;
        if(on){contact.onIhs=true;contact.spreadRatio=h.w*h.d/area;contact.tim1R=source.tim1R.value_or(0);contact.tim2R=source.tim2R.value_or(0);contact.contactResistance=0;
          drop=source.power/area*(*contact.tim1R+*contact.tim2R / *contact.spreadRatio)*1e-6;}
      }
      contact.junctionTemp=mean+drop;contact.junctionTempPeak=peak+drop;contacts.push_back(contact);
    }
  }
  if(!contacts.empty())r.contactSources=std::move(contacts);
  placements.insert(placements.end(),p.regionPlacements.begin(),p.regionPlacements.end());
  if(!placements.empty())r.loadPlacements=std::move(placements);
  if(!p.input.sourceBodies.empty()) {
    std::vector<SourceBodyResult> bodies;
    for(size_t s=0;s<p.input.sourceBodies.size();++s) {
      const auto& body=p.input.sourceBodies[s];const auto owner=static_cast<uint32_t>(s+2);
      SourceBodyResult b;b.id=body.id;b.appliedPower=body.power;b.TpeakBody=-std::numeric_limits<double>::infinity();
      double volume=0,matingArea=0,matingSum=0,drop=0;
      for(size_t c=0;c<mesh.cells.size();++c)if(p.owner[c]==owner) {
        ++b.cellCount;volume+=mesh.cells[c].volume;b.TmeanBody+=mesh.cells[c].volume*sol.cellTemperature[c];b.TpeakBody=std::max(b.TpeakBody,sol.cellTemperature[c]);
      }
      for(size_t f=0;f<mesh.faces.size();++f) {
        const auto& face=mesh.faces[f];if(face.b<0)continue;const size_t other=static_cast<size_t>(face.b);
        const bool a=p.owner[face.a]==owner,bb=p.owner[other]==owner;
        if(a==bb)continue;
        matingArea+=face.area;matingSum+=face.area*(a?sol.traceA[f]:sol.traceB[f]);
        baseArea+=face.area;baseSum+=face.area*(a?sol.traceB[f]:sol.traceA[f]);
        drop+=face.area*(a?sol.traceA[f]-sol.traceB[f]:sol.traceB[f]-sol.traceA[f]);
        if(p.diffusion.contactResistance[f]>0)b.interfaceR=p.diffusion.contactResistance[f]*1e6;
      }
      b.TmeanBody/=volume;b.TmatingAvg=matingArea>0?matingSum/matingArea:b.TmeanBody;b.interfaceDrop=matingArea>0?drop/matingArea:0;
      b.junctionTemp=b.TpeakBody;b.fidelity="p1-in-matrix";bodies.push_back(b);
    }
    r.sourceBodies=std::move(bodies);
  }
  r.TbaseAvg=baseArea>0?baseSum/baseArea:r.Tmax;
  r.Rjc=p.appliedPower>0?(r.TbaseAvg-p.input.Tcoolant)/p.appliedPower:0;
  r.energyBalance={p.appliedPower,qout,std::abs(p.appliedPower-qout)/std::max(1e-9,std::abs(p.appliedPower))};
  const auto finiteOptional=[](const std::optional<double>& value){return !value || std::isfinite(*value);};
  bool valid=std::isfinite(r.Tmax)&&std::isfinite(r.TbaseAvg)&&std::isfinite(r.Rjc)&&
      std::isfinite(r.energyBalance.Qin)&&std::isfinite(r.energyBalance.Qout)&&std::isfinite(r.energyBalance.relError);
  for(const auto& cell:field->cells)valid=valid&&(!cell.heatFlux || finiteValues(*cell.heatFlux));
  if(r.contactSources)for(const auto& source:*r.contactSources)
    valid=valid&&std::isfinite(source.TbaseAvg)&&std::isfinite(source.appliedPower)&&
        std::isfinite(source.contactResistance)&&std::isfinite(source.junctionTemp)&&std::isfinite(source.junctionTempPeak)&&
        finiteOptional(source.spreadRatio)&&finiteOptional(source.tim1R)&&finiteOptional(source.tim2R);
  if(r.sourceBodies)for(const auto& body:*r.sourceBodies)
    valid=valid&&std::isfinite(body.appliedPower)&&std::isfinite(body.TmeanBody)&&std::isfinite(body.TpeakBody)&&
        std::isfinite(body.TmatingAvg)&&std::isfinite(body.interfaceDrop)&&std::isfinite(body.junctionTemp)&&finiteOptional(body.interfaceR);
  if(r.loadPlacements)for(const auto& placement:*r.loadPlacements)
    valid=valid&&std::isfinite(placement.appliedPower)&&std::isfinite(placement.landedArea)&&std::isfinite(placement.fluxDensity);
  if(!valid)return refusal("E16_FIELD_INVALID","Derived adaptive physical observables are not representable; no field was published.");
  r.warnings.insert(r.warnings.end(),p.thinWarnings.begin(),p.thinWarnings.end()); // spec 2C, success only
  r.adaptive=std::move(field);return r;
}

// Newly published fields have no external readers until simulatePlate returns.
// Amend only uniquely owned fields; retained/shared application publications are
// copied before metadata changes.
static std::shared_ptr<AdaptivePlateField> ownedField(PlateSimResult& result) {
  if(result.adaptive.use_count()==1)return std::const_pointer_cast<AdaptivePlateField>(result.adaptive);
  return std::make_shared<AdaptivePlateField>(*result.adaptive);
}

static PlateSimResult retainAdaptiveFailure(std::optional<PlateSimResult>& last,const PlateSimResult& failure) {
  auto f=ownedField(*last);
  f->resolution=AdaptiveResolutionState::Unresolved;
  for(const auto& w:failure.warnings) {
    if(w.code=="E16_CANCELLED"){f->resolution=AdaptiveResolutionState::Cancelled;break;}
    if(w.code=="E16_RESOURCE_LIMIT")f->resolution=AdaptiveResolutionState::BudgetExhausted;
  }
  f->resolutionReason=failure.error.value_or("Refinement stopped after the last complete level");
  last->adaptive=std::move(f);
  last->warnings.insert(last->warnings.end(),failure.warnings.begin(),failure.warnings.end());
  if(failure.warnings.empty() && failure.error)
    last->warnings.push_back({"E16_SOLVE_FAILED",WarningSeverity::Critical,*failure.error});
  return std::move(*last);
}

static PlateSimResult simulateAdaptivePlateImpl(const PlateSimInput& input,const std::optional<SatTable>& table,
    const std::function<void(std::optional<double>,const std::string&)>& progress,
    const std::optional<LiquidPropTable>& liquidTable,const std::optional<SupercriticalPropTable>& scTable,
    const std::function<bool()>& cancel,std::optional<PlateSimResult>& last,conduction::ConductionBackend* backend,
    ThinFeatureMeasurementCache* thinFeatureCache,size_t requestLimit) {
  if(!input.discretization || validateDiscretization(*input.discretization) ||
      input.discretization->mode!=DiscretizationMode::Adaptive)
    return refusal("E16_DISCRETIZATION_INVALID","Adaptive execution requires a valid explicit policy.");
  const auto policy=*input.discretization->adaptive;
  const auto execution=backend?backend->adaptiveExecution():nullptr;
  if(policy.maxRefinementPasses>20)
    return refusal("E16_RESOURCE_LIMIT","This algorithm supports at most 20 refinement passes. Reduce the explicit pass budget.");
  std::vector<AdaptiveResolutionLevel> levels;
  using RegionKey=std::pair<Point,Point>;
  std::map<RegionKey,double> refinementTargets;
  const size_t sourceRequests=static_cast<size_t>(std::count_if(input.load.sources.begin(),input.load.sources.end(),
      [&](const auto& source){return policy.minCellSize<policy.maxCellSize && .5*std::min(source.w,source.d)<policy.maxCellSize;}));
  const size_t sealRequests=input.mesh.positions.size()%9==0 &&
      bathSealTarget(input,policy,meshBounds(input.mesh)).has_value()?1:0;
  const size_t requestCapacity=requestLimit-std::min<size_t>(requestLimit,sourceRequests+sealRequests);
  const auto retainFailure=[&](const PlateSimResult& failure) {return retainAdaptiveFailure(last,failure);};
  // Spec 2C: the plate mesh is fixed for the whole run, so it is measured at most once. Not here:
  // the first pass that classifies a preparation or writes a refusal suffix measures, and every
  // later pass reuses it, so a run refused early or cancelled pays nothing (2C.5b).
  std::shared_ptr<const ThinFeatureMeasurement> thinFeatures;
  for(uint32_t pass=0;pass<=policy.maxRefinementPasses;++pass) {
    if(cancel && cancel()) {
      if(last)return retainFailure(refusal("E16_CANCELLED","Adaptive refinement cancelled; the last completed level is retained."));
      return refusal("E16_CANCELLED","Adaptive preparation cancelled.");
    }
    AdaptiveDiscretizationPolicy current=policy;
    current.minCellSize=std::max(policy.minCellSize,std::ldexp(policy.maxCellSize,-static_cast<int>(pass)));
    std::vector<ad::RefinementRegion> solutionRegions;
    for(const auto& [bounds,target]:refinementTargets)
      solutionRegions.push_back({"solution:"+std::to_string(solutionRegions.size()),{bounds.first,bounds.second},std::max(current.minCellSize,target)});
    if(progress)progress(5.0+85.0*pass/(policy.maxRefinementPasses+1),"adaptive geometry and physical assignments");
    // A geometry refusal at a level that can still refine is retried finer and never read.
    const bool retryFiner=current.minCellSize>policy.minCellSize && pass<policy.maxRefinementPasses;
    auto prep=prepareAdaptivePlateGuarded(input,current,cancel,solutionRegions,
        ThinFeatureSource{thinFeatures,thinFeatureCache,!retryFiner});
    if(!prep.ok()) {
      if(prep.refusal && prep.refusal->warnings.front().code=="E16_GEOMETRY_UNRESOLVED" && retryFiner)continue;
      if(last)return retainFailure(*prep.refusal);
      return *prep.refusal;
    }
    prep.diffusion.execution=execution;
    if(last && last->adaptive->meshFingerprint==prep.diffusion.mesh->fingerprint)break;
    if(progress)progress(10.0+85.0*pass/(policy.maxRefinementPasses+1),"adaptive solid diffusion");
    PlateSimResult completed;
    if(input.channels)completed=solveAdaptiveChannels(prep,table,liquidTable,scTable,cancel,progress);
    else if(input.wettedMode==WettedMode::FloodedPool || input.wettedMode==WettedMode::Bath) {
      auto pool=solveAdaptivePool(prep,table,cancel);
      if(pool.ok)completed=publishAdaptivePool(pool.preparation,pool.solution,pool.state,pool.warnings);
      else {
        completed=refusal("E16_SOLVE_FAILED",pool.error);
        if(!pool.warnings.empty())completed.warnings=std::move(pool.warnings);
      }
    } else completed=publishAdaptivePlate(prep,ad::solveDiffusion(prep.diffusion,cancel));
    if(!completed.ok) {
      // Some physical adapters can assess representability only after void or
      // wetted-patch preparation. Give those geometry failures the same bounded
      // finer-level recovery as geometry preparation itself.
      if(current.minCellSize>policy.minCellSize && pass<policy.maxRefinementPasses &&
          std::any_of(completed.warnings.begin(),completed.warnings.end(),[](const auto& warning){return warning.code=="E16_GEOMETRY_UNRESOLVED";}))continue;
      if(!last)return completed;
      return retainFailure(completed);
    }
    // Preserve the newest complete field before any refinement-history or
    // indicator allocation. Allocation failure must not discard this solve.
    last=std::move(completed);
    auto& result=*last;
    AdaptiveResolutionLevel level;
    level.pass=pass;level.cells=result.adaptive->cells.size();level.dofs=result.adaptive->dofs;
    level.Tmax=result.Tmax;level.TbaseAvg=result.TbaseAvg;level.Qout=result.energyBalance.Qout;level.meshFingerprint=result.adaptive->meshFingerprint;
    level.topologyIdentity=prep.topologyIdentity;level.wettedArea=result.wettedArea;
    level.temperatures={{"plate.maximum",result.Tmax},{"plate.sourceMean",result.TbaseAvg}};
    if(result.contactSources)for(size_t source=0;source<result.contactSources->size();++source) {
      const auto& q=(*result.contactSources)[source];const auto key="source:"+std::to_string(source);
      level.temperatures.push_back({key+".mean",q.junctionTemp});level.temperatures.push_back({key+".peak",q.junctionTempPeak});
    }
    if(result.sourceBodies)for(const auto& body:*result.sourceBodies) {
      const auto key="body:"+std::to_string(body.id.size())+":"+body.id;
      level.temperatures.push_back({key+".mean",body.TmeanBody});level.temperatures.push_back({key+".peak",body.TpeakBody});
      level.temperatures.push_back({key+".mating",body.TmatingAvg});
    }
    // Cell-gradient variation marks interior physical boxes in addition to the
    // geometry targets. Constant affine gradients do not request refinement.
    // This is an activity indicator, qualified through independent refinement
    // studies; it is deliberately not presented as an a-posteriori error bound.
    std::vector<double> indicator(prep.diffusion.mesh->cells.size(),0);
    const auto& solvedMesh=*prep.diffusion.mesh;
    for(const auto& face:solvedMesh.faces)if(face.b>=0) {
      const size_t b=static_cast<size_t>(face.b),a=face.a;
      if(prep.owner[a]!=prep.owner[b])continue;
      double jump=0;
      for(size_t d=0;d<3;++d)jump=std::hypot(jump,
          (*result.adaptive->cells[a].heatFlux)[d]/prep.diffusion.cellConductivity[a]-
          (*result.adaptive->cells[b].heatFlux)[d]/prep.diffusion.cellConductivity[b]);
      for(size_t c:{a,b}) {
        const auto& box=solvedMesh.cells[c].bounds;double width=0;
        for(size_t d=0;d<3;++d)width=std::max(width,box.max[d]-box.min[d]);
        indicator[c]=std::max(indicator[c],jump*width);
      }
    }
    std::vector<size_t> marks(indicator.size());std::iota(marks.begin(),marks.end(),0);
    std::stable_sort(marks.begin(),marks.end(),[&](size_t a,size_t b){return indicator[a]>indicator[b];});
    level.maxIndicator=indicator.empty()?0:indicator[marks.front()];
    bool requestBudgetExhausted=false;
    // E17 1D.8: marking may sit below the assessed target (markingFraction,
    // absent means 1); the levels are still assessed against the tolerance.
    const double markingThreshold=policy.markingFraction.value_or(1.0)*policy.temperatureTolerance;
    // E17 1D.12 ([F] ruling 61 (c)): a cell at the floor makes no request. Its width, a subtraction
    // of two reconstructed faces, can come out a rounding step above the floor and pass the size
    // test, but the mesher would not split it, so the request would refine nothing and only use
    // up the budget. Whether a floor target refines a cell is the mesher's decision (meshFloorLevel),
    // asked only when a marked cell's target is the floor.
    std::optional<std::optional<uint32_t>> floorLevel;
    const auto refinable=[&](size_t c,double target) {
      if(target>policy.minCellSize)return true;
      if(!floorLevel)floorLevel=meshFloorLevel(solvedMesh.domain,policy.minCellSize);
      return !*floorLevel || solvedMesh.cells[c].level<**floorLevel;
    };
    for(size_t c:marks) {
      if(indicator[c]<=markingThreshold)break;
      const auto& box=solvedMesh.cells[c].bounds;double width=0;
      for(size_t d=0;d<3;++d)width=std::max(width,box.max[d]-box.min[d]);
      const double target=std::max(policy.minCellSize,width*.5);
      if(target<width && refinable(c,target)) {
        const RegionKey key{box.min,box.max};const auto found=refinementTargets.find(key);
        if(found!=refinementTargets.end())found->second=std::min(found->second,target);
        else {
          if(refinementTargets.size()>=requestCapacity){requestBudgetExhausted=true;break;}
          refinementTargets.emplace(key,target);
        }
      }
    }
    level.markedCells=refinementTargets.size();
    levels.push_back(level);
    const auto assessment=assessAdaptiveResolution(levels,policy.temperatureTolerance);
    levels.back().temperatureChange=assessment.temperatureChange;
    auto f=ownedField(result);f->levels=levels;
    // This is a reproducible inter-level target, never an error-bound certificate.
    const bool target=assessment.targetMet;
    f->resolution=target?AdaptiveResolutionState::TargetMet:AdaptiveResolutionState::BudgetExhausted;
    f->resolutionReason=assessment.reason;
    result.adaptive=std::move(f);
    // E17 1D.12 ([F] ruling 61 (c)): the floor level ends with its assessment. Requests it could
    // not store were for a level below the floor, which no pass builds.
    if(target || current.minCellSize==policy.minCellSize)break;
    if(requestBudgetExhausted)
      return retainFailure(refusal("E16_RESOURCE_LIMIT","Physical refinement request budget exhausted; all earlier requests and the latest completed level are retained."));
  }
  if(!last)return refusal("E16_GEOMETRY_UNRESOLVED","No complete adaptive level could be prepared within the requested limits.");
  if(last->adaptive->resolution!=AdaptiveResolutionState::TargetMet)
    last->warnings.push_back({"E16_RESOLUTION_UNMET",WarningSeverity::Warning,"A complete field is available, but the requested inter-level temperature target was not established."});
  if(progress)progress(100.0,"adaptive result complete");
  return std::move(*last);
}

// The level loop's request capacity before the source and seal requests are taken from it. The
// preparation (physicalRegions) and AdaptiveGeometryLimits::maxPhysicalRegions hold the same 8,192.
constexpr size_t kAdaptiveRequestLimit=8192;

static PlateSimResult simulateAdaptivePlateLimited(const PlateSimInput& input,const std::optional<SatTable>& table,
    const std::function<void(std::optional<double>,const std::string&)>& progress,
    const std::optional<LiquidPropTable>& liquidTable,const std::optional<SupercriticalPropTable>& scTable,
    const std::function<bool()>& cancel,conduction::ConductionBackend* backend,
    ThinFeatureMeasurementCache* thinFeatureCache,size_t requestLimit) {
  std::optional<PlateSimResult> last;
  try {return simulateAdaptivePlateImpl(input,table,progress,liquidTable,scTable,cancel,last,backend,thinFeatureCache,requestLimit);}
  catch(const std::bad_alloc&) {
    auto failure=refusal("E16_RESOURCE_LIMIT","Adaptive solve allocation failed; any last complete level is retained.");
    if(last)return retainAdaptiveFailure(last,failure);
    return failure;
  } catch(const std::length_error&) {
    auto failure=refusal("E16_RESOURCE_LIMIT","Adaptive solve exceeded an allocation limit; any last complete level is retained.");
    if(last)return retainAdaptiveFailure(last,failure);
    return failure;
  }
}

PlateSimResult simulateAdaptivePlate(const PlateSimInput& input,const std::optional<SatTable>& table,
    const std::function<void(std::optional<double>,const std::string&)>& progress,
    const std::optional<LiquidPropTable>& liquidTable,const std::optional<SupercriticalPropTable>& scTable,
    const std::function<bool()>& cancel,conduction::ConductionBackend* backend,
    ThinFeatureMeasurementCache* thinFeatureCache) {
  return simulateAdaptivePlateLimited(input,table,progress,liquidTable,scTable,cancel,backend,thinFeatureCache,
                                      kAdaptiveRequestLimit);
}

namespace detail {
// Test seam (E17 1D.12), in no header: the level loop's request limit, which the public entry
// point fixes at kAdaptiveRequestLimit. Only adaptive_plate_test.cpp declares and calls it, to
// reach the budget with a small case. It does not raise the two preparation limits of 8,192.
PlateSimResult simulateAdaptivePlateWithRequestLimit(const PlateSimInput& input,size_t requestLimit);
PlateSimResult simulateAdaptivePlateWithRequestLimit(const PlateSimInput& input,size_t requestLimit) {
  return simulateAdaptivePlateLimited(input,std::nullopt,{},std::nullopt,std::nullopt,{},nullptr,nullptr,requestLimit);
}
} // namespace detail
} // namespace cryo::plate
