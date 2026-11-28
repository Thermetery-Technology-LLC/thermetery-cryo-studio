#include "cryo/plate/adaptive_channels.hpp"

#include "double_double.hpp"

#include "cryo/plate/channels/flowSplit.hpp"
#include "cryo/plate/channels/hField.hpp"
#include "cryo/plate/channels/label.hpp"
#include "cryo/plate/channels/march.hpp"
#include "cryo/plate/channels/singlePhase/couple.hpp"  // E7_SP_ENGINE_VERSION_NATIVE (E18 2D.4)
#include "cryo/plate/channels/singlePhase/duct.hpp"    // DuctShape, ductShapeFromSection (E18 2D.4, 2D.8)
#include "cryo/plate/channels/singlePhase/flowSplit.hpp"
#include "cryo/plate/channels/singlePhase/hField.hpp"
#include "cryo/plate/channels/singlePhase/warnings.hpp"
#include "cryo/plate/channels/supercritical/flowSplit.hpp"
#include "cryo/plate/channels/supercritical/hField.hpp"
#include "cryo/plate/channels/supercritical/warnings.hpp"
#include "cryo/plate/channels/warnings.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <new>
#include <numeric>
#include <set>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace cryo::plate {
namespace {
using Box=conduction::adaptive::Box;
using Face=conduction::adaptive::Face;
// CAD shell volumes and curved-channel sections are evaluated in portable
// double-double, never long double, so they are bit-identical on every
// platform (E17 P2, D-E17-12, docs/design/e17-long-double-audit.md).
using Real=detail::DoubleDouble;
constexpr size_t maxChannels=128,maxSegments=2'000'000,maxPartitionCells=1'000'000;
struct Refusal {AdaptiveChannelStatus status;std::string message;};
[[noreturn]] void reject(AdaptiveChannelStatus status,const char* message){throw Refusal{status,message};}
void checkpoint(const std::function<bool()>& cancel){if(cancel && cancel())reject(AdaptiveChannelStatus::Cancelled,"Adaptive channel solve cancelled.");}
std::array<double,3> center(const Box& b){std::array<double,3> p{};for(size_t d=0;d<3;++d)p[d]=b.min[d]+(b.max[d]-b.min[d])*0.5;return p;}
bool close(double a,double b){return std::abs(a-b)<=64*std::numeric_limits<double>::epsilon()*std::max(std::abs(a),std::abs(b));}
bool inBounds(const std::array<double,3>& p,const Box& b){for(size_t d=0;d<3;++d)if(p[d]<b.min[d] || p[d]>b.max[d])return false;return true;}
Box plateBounds(const TriangleMesh& mesh) {
  if(mesh.positions.empty() || mesh.positions.size()%9)reject(AdaptiveChannelStatus::Invalid,"Original plate mesh is required for physical port coordinates.");
  Box b;for(size_t d=0;d<3;++d)b.min[d]=b.max[d]=mesh.positions[d];
  for(size_t p=0;p<mesh.positions.size();++p){if(!std::isfinite(mesh.positions[p]))reject(AdaptiveChannelStatus::Invalid,"Nonfinite plate mesh.");b.min[p%3]=std::min(b.min[p%3],static_cast<double>(mesh.positions[p]));b.max[p%3]=std::max(b.max[p%3],static_cast<double>(mesh.positions[p]));}
  return b;
}
bool validPort(const PortRegion& region) {
  return std::visit([](const auto& p){using T=std::decay_t<decltype(p)>;
    if constexpr(std::is_same_v<T,PortBox>) {for(size_t d=0;d<3;++d)if(!std::isfinite(p.min[d]) || !std::isfinite(p.max[d]) || !(p.max[d]>p.min[d]))return false;return true;}
    else return std::isfinite(p.radius)&&p.radius>0&&std::all_of(p.center.begin(),p.center.end(),[](double x){return std::isfinite(x);});
  },region);
}
bool inPort(const PortRegion& region,const std::array<double,3>& world,const Box& plate) {
  return pointInRegion(region,world[0]-plate.min[0],world[1]-plate.min[1],world[2]-plate.min[2]);
}
double axialOverlap(const Box& cell,const AdaptiveChannelGeometry& channel,size_t bin) {
  const size_t axis=channel.axis;
  const double lo=channel.axialEdges[bin],hi=channel.axialEdges[bin+1];
  return std::max(0.0,std::min(cell.max[axis],hi)-std::max(cell.min[axis],lo));
}
struct CadShell {std::vector<std::array<size_t,3>> triangles;Box bounds;double volume{0};};
struct Section {std::array<double,3> center;double area;};
void curvedCenterline(AdaptiveChannelGeometry& channel,const TriangleMesh& mesh,double tolerance,
                      const std::function<bool()>& cancel) {
  if(mesh.positions.empty() || mesh.positions.size()%9 || mesh.positions.size()/9>200000)
    reject(AdaptiveChannelStatus::BudgetExceeded,"Physical CAD channel surface exceeds its triangle budget or is incomplete.");
  // Extract an independently closed inward shell from the original CAD. The
  // centreline uses physical triangle/plane sections, NOT shortest paths through
  // leaf centres (whose stair-step metric can retain a nonvanishing length bias).
  std::map<std::array<float,3>,size_t> vertexIds;std::vector<std::array<double,3>> vertices;
  const auto origin=plateBounds(mesh).min;
  std::vector<std::array<size_t,3>> triangles;std::map<std::pair<size_t,size_t>,std::vector<size_t>> edgeTriangles;
  for(size_t t=0;t<mesh.positions.size()/9;++t) {
    checkpoint(cancel);std::array<size_t,3> ids{};
    for(size_t v=0;v<3;++v){std::array<float,3> p{};for(size_t d=0;d<3;++d)p[d]=mesh.positions[t*9+v*3+d];const auto [it,inserted]=vertexIds.emplace(p,vertices.size());if(inserted)vertices.push_back({p[0],p[1],p[2]});ids[v]=it->second;}
    triangles.push_back(ids);for(size_t e=0;e<3;++e){const size_t a=ids[e],b=ids[(e+1)%3];edgeTriangles[{std::min(a,b),std::max(a,b)}].push_back(t);}
  }
  std::vector<std::vector<size_t>> adjacent(triangles.size());std::vector<uint8_t> closed(triangles.size(),1),visited(triangles.size(),0);
  for(const auto& [edge,list]:edgeTriangles){(void)edge;if(list.size()!=2){for(size_t t:list)closed[t]=0;}else{adjacent[list[0]].push_back(list[1]);adjacent[list[1]].push_back(list[0]);}}
  std::vector<CadShell> matches;
  for(size_t start=0;start<triangles.size();++start)if(!visited[start]) {
    CadShell shell;std::vector<size_t> stack{start};bool manifold=true;Real signedVolume=0;
    bool first=true;
    while(!stack.empty()){checkpoint(cancel);const size_t t=stack.back();stack.pop_back();if(visited[t])continue;visited[t]=1;manifold=manifold&&closed[t];shell.triangles.push_back(triangles[t]);
      auto a=vertices[triangles[t][0]],b=vertices[triangles[t][1]],c=vertices[triangles[t][2]];
      for(size_t d=0;d<3;++d){a[d]-=origin[d];b[d]-=origin[d];c[d]-=origin[d];}
      signedVolume+=(static_cast<Real>(a[0])*(static_cast<Real>(b[1])*c[2]-static_cast<Real>(b[2])*c[1])+static_cast<Real>(a[1])*(static_cast<Real>(b[2])*c[0]-static_cast<Real>(b[0])*c[2])+static_cast<Real>(a[2])*(static_cast<Real>(b[0])*c[1]-static_cast<Real>(b[1])*c[0]))/6;
      for(size_t v:triangles[t]){if(first){shell.bounds.min=shell.bounds.max=vertices[v];first=false;}else for(size_t d=0;d<3;++d){shell.bounds.min[d]=std::min(shell.bounds.min[d],vertices[v][d]);shell.bounds.max[d]=std::max(shell.bounds.max[d],vertices[v][d]);}}
      for(size_t next:adjacent[t])if(!visited[next])stack.push_back(next);
    }
    if(!manifold||!(signedVolume<0))continue;
    shell.volume=static_cast<double>(-signedVolume);
    bool same=true;for(size_t d=0;d<3;++d)same=same&&std::abs(shell.bounds.min[d]-channel.bounds.min[d])<=tolerance&&std::abs(shell.bounds.max[d]-channel.bounds.max[d])<=tolerance;
    if(same)matches.push_back(std::move(shell));
  }
  if(matches.size()!=1)reject(AdaptiveChannelStatus::UnsupportedTopology,"Curved channels require one unambiguous closed inward CAD shell matching the physical void path.");
  const auto& shell=matches.front();const size_t axis=channel.axis,u=(axis+1)%3,v=(axis+2)%3;
  channel.cadVolume=shell.volume;double cadLateralArea=0;
  for(const auto& ids:shell.triangles) {
    AdaptiveChannelCadTriangle tri;for(size_t p=0;p<3;++p)tri.vertices[p]=vertices[ids[p]];
    std::array<double,3> a{},b{};for(size_t d=0;d<3;++d){a[d]=tri.vertices[1][d]-tri.vertices[0][d];b[d]=tri.vertices[2][d]-tri.vertices[0][d];}
    tri.normal={a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};
    double magnitude=0;for(double n:tri.normal)magnitude=std::hypot(magnitude,n);
    if(!(magnitude>0))reject(AdaptiveChannelStatus::Invalid,"Degenerate physical channel wall triangle.");
    tri.area=magnitude*0.5;for(double& n:tri.normal)n/=magnitude;channel.cadSurface.push_back(tri);
    const bool cap=(tri.vertices[0][axis]==shell.bounds.min[axis] && tri.vertices[1][axis]==shell.bounds.min[axis] && tri.vertices[2][axis]==shell.bounds.min[axis])||
      (tri.vertices[0][axis]==shell.bounds.max[axis] && tri.vertices[1][axis]==shell.bounds.max[axis] && tri.vertices[2][axis]==shell.bounds.max[axis]);
    if(!cap)cadLateralArea+=tri.area;
  }
  size_t triangleQueries=0;
  const auto sectionAt=[&](double coordinate)->Section {
    std::map<std::pair<size_t,size_t>,size_t> crossing;std::vector<std::array<Real,2>> points;
    std::vector<std::vector<size_t>> links;Real pointScale=0; // max |u|,|v| over endpoints of crossed edges
    // Avoid an exact vertex section while keeping displacement at one double ULP.
    for(const auto& tri:shell.triangles)for(size_t id:tri)if(vertices[id][axis]==coordinate)coordinate=std::nextafter(coordinate,shell.bounds.max[axis]);
    for(const auto& tri:shell.triangles) {
      checkpoint(cancel);if(++triangleQueries>5'000'000)reject(AdaptiveChannelStatus::BudgetExceeded,"Physical curved-channel section query budget exceeded.");
      std::vector<size_t> cut;
      for(size_t edge=0;edge<3;++edge) {
        // Orient every crossed edge from its lower axial end (vertex id only
        // breaks ties, and an edge with equal axial ends never crosses). The
        // crossing is interpolated from endpoint a, so edges whose endpoint
        // coordinates coincide (the rungs and diagonals of one ruled wall
        // quad) evaluate the identical expression and give bit-identical
        // points. Ordering by id alone interpolated
        // some of them from the opposite end: equal in exact arithmetic, one
        // ulp apart after rounding, which the turn test below read as a real
        // concave corner (aarch64 binary128 failed plate::adaptive_channels;
        // x87 passed by luck). The orientation is a function of the unordered
        // pair, so the (a,b) crossing key stays unique per edge.
        size_t a=tri[edge],b=tri[(edge+1)%3];
        if(vertices[a][axis]>vertices[b][axis]||(vertices[a][axis]==vertices[b][axis]&&a>b))std::swap(a,b);
        const double xa=vertices[a][axis],xb=vertices[b][axis];
        if(!((xa<coordinate&&xb>coordinate)||(xb<coordinate&&xa>coordinate)))continue;
        const auto key=std::pair{a,b};auto it=crossing.find(key);
        if(it==crossing.end()) {
          const Real fraction=(static_cast<Real>(coordinate)-xa)/(static_cast<Real>(xb)-xa);
          const std::array<Real,2> p{vertices[a][u]+fraction*(static_cast<Real>(vertices[b][u])-vertices[a][u]),vertices[a][v]+fraction*(static_cast<Real>(vertices[b][v])-vertices[a][v])};
          pointScale=std::max({pointScale,detail::abs(static_cast<Real>(vertices[a][u])),detail::abs(static_cast<Real>(vertices[b][u])),
                               detail::abs(static_cast<Real>(vertices[a][v])),detail::abs(static_cast<Real>(vertices[b][v]))});
          const size_t id=points.size();points.push_back(p);links.emplace_back();it=crossing.emplace(key,id).first;
        }
        cut.push_back(it->second);
      }
      if(cut.empty())continue;
      if(cut.size()!=2 || cut[0]==cut[1])reject(AdaptiveChannelStatus::UnsupportedTopology,"Degenerate CAD cross section in curved channel.");
      links[cut[0]].push_back(cut[1]);links[cut[1]].push_back(cut[0]);
    }
    if(points.size()<3)reject(AdaptiveChannelStatus::UnsupportedTopology,"Curved channel has an empty physical section.");
    for(const auto& list:links)if(list.size()!=2)reject(AdaptiveChannelStatus::UnsupportedTopology,"Curved channel section is not a closed simple contour.");
    std::vector<size_t> loop;size_t current=0,previous=std::numeric_limits<size_t>::max();
    do {if(loop.size()>=points.size())reject(AdaptiveChannelStatus::UnsupportedTopology,"Curved channel section contour repeats before closing.");loop.push_back(current);const auto& list=links[current];const size_t next=list[0]==previous?list[1]:list[0];previous=current;current=next;}while(current!=0);
    if(loop.size()!=points.size())reject(AdaptiveChannelStatus::UnsupportedTopology,"Curved channel forks or contains multiple section contours.");
    Real twiceArea=0,cx=0,cy=0,turnSign=0;
    for(size_t i=0;i<loop.size();++i){const auto& a=points[loop[i]];const auto& b=points[loop[(i+1)%loop.size()]];const auto& c=points[loop[(i+2)%loop.size()]];const Real cross=a[0]*b[1]-b[0]*a[1];twiceArea+=cross;cx+=(a[0]+b[0])*cross;cy+=(a[1]+b[1])*cross;
      const Real turn=(b[0]-a[0])*(c[1]-b[1])-(b[1]-a[1])*(c[0]-b[0]);
      const Real roundoff=512*Real::relativeError*(detail::abs((b[0]-a[0])*(c[1]-b[1]))+detail::abs((b[1]-a[1])*(c[0]-b[0])));
      // roundoff covers rounding inside the turn only; pointError covers the
      // error already in the points. eps=Real::relativeError bounds the
      // relative error of one DoubleDouble operation. Each coordinate
      // p=pa+f*(pb-pa) takes six roundings (pb-pa, coordinate-xa, xb-xa, the
      // quotient, the product, the sum), so |p'-p| <= eps*(|p|+5|f*(pb-pa)|)
      // <= 11*eps*S to first order, with S=pointScale (|p|<=S, |pb-pa|<=2S).
      // Moving a, b and c by at most d per coordinate moves the exact turn by
      // at most 2d*(|b-a|_1+|c-b|_1)+8d^2, i.e. 22*eps*S*(|b-a|_1+|c-b|_1). 64
      // leaves about 3x margin. This matters where orientation alone cannot
      // make collinear points bit-identical: a tilted but exactly coplanar wall
      // measured up to 0.034*eps*S*(...) in DoubleDouble on the repo's swept
      // ducts (P1 measured up to 0.48 in binary128 and double over 60 diamond
      // variants) and was refused until the term was added. A real reflex corner turns by about the product of its two
      // section edges (2.5e-7 to 5.6e-7 m^2 in L-shaped ducts with 1 to 1.5 mm
      // arms): over 1e27 times roundoff+pointError, so real concavity is still
      // refused. Both constants are the same on every platform (E17 P2).
      const Real pointError=64*Real::relativeError*pointScale*
        (detail::abs(b[0]-a[0])+detail::abs(b[1]-a[1])+detail::abs(c[0]-b[0])+detail::abs(c[1]-b[1]));
      if(detail::abs(turn)>roundoff+pointError){if(turnSign!=0 && turn*turnSign<0)reject(AdaptiveChannelStatus::UnsupportedTopology,"Curved channel section is nonconvex; branch/pocket topology is unqualified.");turnSign=turn;}}
    if(twiceArea==0)reject(AdaptiveChannelStatus::UnsupportedTopology,"Zero-area curved channel section.");
    Section out;out.center[axis]=coordinate;out.center[u]=static_cast<double>(cx/(3*twiceArea));out.center[v]=static_cast<double>(cy/(3*twiceArea));out.area=static_cast<double>(detail::abs(twiceArea)*0.5);return out;
  };
  // Topology cannot change between consecutive triangle-vertex axial events;
  // inspect every event interval, not only a few regularly spaced samples.
  std::vector<double> events;for(const auto& tri:shell.triangles)for(size_t id:tri)events.push_back(vertices[id][axis]);
  std::sort(events.begin(),events.end());events.erase(std::unique(events.begin(),events.end()),events.end());
  if(events.size()>2048)reject(AdaptiveChannelStatus::BudgetExceeded,"Curved channel axial event budget exceeded.");
  double minArea=std::numeric_limits<double>::infinity(),maxArea=0;
  for(size_t i=1;i<events.size();++i){const auto section=sectionAt(events[i-1]+(events[i]-events[i-1])*0.5);minArea=std::min(minArea,section.area);maxArea=std::max(maxArea,section.area);}
  if(maxArea>1.5*minArea)reject(AdaptiveChannelStatus::UnsupportedTopology,"Curved channel area changes exceed the qualified swept-duct range.");
  const double start=shell.bounds.min[axis],end=shell.bounds.max[axis];
  constexpr size_t samples=256;
  std::vector<std::array<double,3>> points;points.reserve(samples+2);
  for(size_t j=0;j<samples;++j)points.push_back(sectionAt(start+(static_cast<double>(j)+0.5)*(end-start)/samples).center);
  auto first=points.front(),last=points.back();first[axis]=start;last[axis]=end;
  // Linear end extrapolation avoids an artificial axial tail on an oblique duct.
  for(size_t d=0;d<3;++d)if(d!=axis){first[d]=points[0][d]-0.5*(points[1][d]-points[0][d]);last[d]=points.back()[d]+0.5*(points.back()[d]-points[points.size()-2][d]);}
  points.insert(points.begin(),first);points.push_back(last);
  std::vector<double> distance(points.size(),0);
  for(size_t i=1;i<points.size();++i){const double dx=points[i][axis]-points[i-1][axis];double tangent=0,length=0;for(size_t d=0;d<3;++d){const double delta=points[i][d]-points[i-1][d];length=std::hypot(length,delta);if(d!=axis)tangent=std::hypot(tangent,delta);}if(!(dx>0)||tangent>dx)reject(AdaptiveChannelStatus::UnsupportedTopology,"Curved path is not monotone with a qualified at-most-45-degree axial tangent.");distance[i]=distance[i-1]+length;}
  channel.centerline=points;channel.curved=distance.back()>(end-start)*(1+256*std::numeric_limits<double>::epsilon());
  channel.bins.L=distance.back();
  const double hydraulicDiameter=4*channel.cadVolume/cadLateralArea;
  if(!(hydraulicDiameter>0)||!std::isfinite(hydraulicDiameter))reject(AdaptiveChannelStatus::Invalid,"Physical CAD hydraulic lengthscale is invalid.");
  // Physical fluid stations remain fixed when only the solid mesh is refined.
  // This prevents one-cell-long bins retaining staircase-area noise forever.
  channel.bins.nBins=static_cast<int64_t>(std::clamp(std::ceil(channel.bins.L/(0.5*hydraulicDiameter)),10.0,200.0));
  channel.bins.ds=channel.bins.L/static_cast<double>(channel.bins.nBins);
  channel.axialEdges.resize(static_cast<size_t>(channel.bins.nBins)+1);
  for(size_t j=0;j<channel.axialEdges.size();++j){const double s=static_cast<double>(j)*channel.bins.ds;const auto upper=std::upper_bound(distance.begin(),distance.end(),s);const size_t i=std::min(distance.size()-2,static_cast<size_t>(upper-distance.begin())-(upper==distance.begin()?0:1));const double fraction=(s-distance[i])/(distance[i+1]-distance[i]);channel.axialEdges[j]=points[i][axis]+fraction*(points[i+1][axis]-points[i][axis]);}
  channel.axialEdges.front()=channel.bounds.min[axis];channel.axialEdges.back()=channel.bounds.max[axis];
}
double wallProjection(const Face& face,const AdaptiveChannelGeometry& channel,size_t& queries,
                      const std::function<bool()>& cancel) {
  double best=std::numeric_limits<double>::infinity(),projection=0;
  for(const auto& tri:channel.cadSurface) {
    checkpoint(cancel);if(++queries>10'000'000)reject(AdaptiveChannelStatus::BudgetExceeded,"CAD wall-normal projection query budget exceeded.");
    // Closest distance to the triangle: orthogonal projection when inside,
    // otherwise the closest of its three closed segments.
    std::array<double,3> offset{},foot{};
    double height=0;for(size_t d=0;d<3;++d){offset[d]=face.center[d]-tri.vertices[0][d];height+=offset[d]*tri.normal[d];}
    for(size_t d=0;d<3;++d)foot[d]=face.center[d]-height*tri.normal[d];
    bool inside=true;
    for(size_t p=0;p<3;++p) {
      std::array<double,3> a{},b{};for(size_t d=0;d<3;++d){a[d]=tri.vertices[(p+1)%3][d]-tri.vertices[p][d];b[d]=foot[d]-tri.vertices[p][d];}
      const std::array<double,3> c{a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};
      double signedSide=0;for(size_t d=0;d<3;++d)signedSide+=c[d]*tri.normal[d];
      if(signedSide<0)inside=false;
    }
    double distance=inside?height*height:std::numeric_limits<double>::infinity();
    if(!inside)for(size_t p=0;p<3;++p) {
      std::array<double,3> edge{},relative{};double length=0,numerator=0;
      for(size_t d=0;d<3;++d){edge[d]=tri.vertices[(p+1)%3][d]-tri.vertices[p][d];relative[d]=face.center[d]-tri.vertices[p][d];length+=edge[d]*edge[d];numerator+=edge[d]*relative[d];}
      const double t=std::clamp(numerator/length,0.0,1.0);double squared=0;
      for(size_t d=0;d<3;++d){const double v=relative[d]-t*edge[d];squared+=v*v;}
      distance=std::min(distance,squared);
    }
    if(distance<best){best=distance;projection=std::abs(tri.normal[face.axis]);}
  }
  if(!std::isfinite(best))reject(AdaptiveChannelStatus::Invalid,"No finite CAD wall normal could be reconstructed.");
  return projection;
}
size_t orderedBin(const AdaptiveChannelGeometry& g,size_t physicalBin) {
  return g.direction>0?physicalBin:static_cast<size_t>(g.bins.nBins)-1-physicalBin;
}
AdaptiveVoidClassification classify(const AdaptivePlatePreparation& prep,const std::vector<PortRegion>& seals,
                                    const std::function<bool()>& cancel) {
  checkpoint(cancel);
  if(!prep.partition || !prep.partition->completeDomain || prep.solid.size()!=prep.partition->cells.size())
    reject(AdaptiveChannelStatus::Invalid,"A complete physical void partition is required.");
  const auto& mesh=*prep.partition;const size_t n=mesh.cells.size();
  if(n>maxPartitionCells || seals.size()>1024)reject(AdaptiveChannelStatus::BudgetExceeded,"Void/physical-seal resource limit exceeded.");
  for(const auto& seal:seals)if(!validPort(seal))reject(AdaptiveChannelStatus::Invalid,"Invalid physical void seal.");
  const Box plate=plateBounds(prep.input.mesh);
  AdaptiveVoidClassification out;out.adjacency.resize(n);out.sealed.assign(n,0);out.outside.assign(n,0);out.component.assign(n,-1);
  std::vector<uint8_t> boundary(n,0);
  for(size_t c=0;c<n;++c) {
    checkpoint(cancel);if(prep.solid[c]>1)reject(AdaptiveChannelStatus::Invalid,"Invalid solid occupancy mask.");
    if(prep.solid[c])continue;
    const auto p=center(mesh.cells[c].bounds);if(!inBounds(p,plate))continue;
    for(const auto& seal:seals)if(inPort(seal,p,plate)){out.sealed[c]=1;break;}
  }
  for(const auto& f:mesh.faces) {
    checkpoint(cancel);
    if(f.a>=n || f.b< -1 || (f.b>=0 && static_cast<uint64_t>(f.b)>=n))reject(AdaptiveChannelStatus::Invalid,"Invalid partition face graph.");
    if(f.b<0){if(!prep.solid[f.a])boundary[f.a]=1;}
    else {const auto b=static_cast<size_t>(f.b);if(!prep.solid[f.a]&&!prep.solid[b]){out.adjacency[f.a].push_back(b);out.adjacency[b].push_back(f.a);}}
  }
  std::vector<size_t> stack;
  for(size_t c=0;c<n;++c)if(boundary[c]&&!out.sealed[c]){out.outside[c]=1;stack.push_back(c);}
  while(!stack.empty()){checkpoint(cancel);const size_t c=stack.back();stack.pop_back();for(size_t b:out.adjacency[c])if(!out.outside[b]&&!out.sealed[b]){out.outside[b]=1;stack.push_back(b);}}
  for(size_t start=0;start<n;++start)if(!prep.solid[start]&&!out.outside[start]&&out.component[start]<0) {
    if(out.components.size()==4096)reject(AdaptiveChannelStatus::BudgetExceeded,"Too many sealed void components.");
    const int32_t id=static_cast<int32_t>(out.components.size());out.components.emplace_back();stack.push_back(start);out.component[start]=id;
    while(!stack.empty()){checkpoint(cancel);const size_t c=stack.back();stack.pop_back();out.components.back().push_back(c);for(size_t b:out.adjacency[c])if(!out.outside[b]&&out.component[b]<0){out.component[b]=id;stack.push_back(b);}}
    std::sort(out.components.back().begin(),out.components.back().end());
  }
  out.status=AdaptiveChannelStatus::Complete;return out;
}
AdaptiveChannelPreparation prepare(const AdaptivePlatePreparation& prep,const std::function<bool()>& cancel) {
  checkpoint(cancel);
  if(!prep.ok() || !prep.input.channels || !prep.partition || !prep.partition->completeDomain ||
      prep.solid.size()!=prep.partition->cells.size() || prep.faceVoid.size()!=prep.diffusion.mesh->faces.size())
    reject(AdaptiveChannelStatus::Invalid,"Incomplete adaptive physical preparation or missing channels.");
  if(prep.input.wettedMode!=WettedMode::InternalChannels)
    reject(AdaptiveChannelStatus::Invalid,"Adaptive channels require internalChannels cooling.");
  const auto& mesh=*prep.partition;const auto& spec=*prep.input.channels;
  if(mesh.cells.size()>maxPartitionCells)reject(AdaptiveChannelStatus::BudgetExceeded,"Adaptive void partition exceeds the channel resource limit.");
  if(!validPort(spec.inlet) || !validPort(spec.outlet))reject(AdaptiveChannelStatus::Invalid,"Invalid physical channel port region.");
  const Box plate=plateBounds(prep.input.mesh);
  const size_t n=mesh.cells.size();
  auto classified=classify(prep,{spec.inlet,spec.outlet},cancel);
  const auto& adjacent=classified.adjacency;const auto& outside=classified.outside;
  const auto& sealed=classified.sealed;const auto& component=classified.component;const auto& components=classified.components;
  if(components.size()>maxChannels)reject(AdaptiveChannelStatus::BudgetExceeded,"Too many internal channel components.");
  std::vector<uint8_t> inlet(n),outlet(n);
  for(size_t c=0;c<n;++c)if(!prep.solid[c]) {
    checkpoint(cancel);const auto p=center(mesh.cells[c].bounds);
    if(!inBounds(p,plate))continue;
    inlet[c]=inPort(spec.inlet,p,plate);outlet[c]=inPort(spec.outlet,p,plate);
    if(inlet[c]&&outlet[c])reject(AdaptiveChannelStatus::Invalid,"Inlet and outlet select the same adaptive void centre.");
  }
  // A physical port may seal the exterior mouth, but cannot seal an unrelated
  // leak into room air inside the original plate's physical bounds.
  for(size_t c=0;c<n;++c)if(sealed[c])for(size_t b:adjacent[c])if(outside[b] && inBounds(center(mesh.cells[b].bounds),plate))
    reject(AdaptiveChannelStatus::UnsupportedTopology,"A port region leaks to exterior void within the plate bounds.");
  AdaptiveChannelPreparation out;out.coolantFace.assign(prep.diffusion.mesh->faces.size(),0);out.exchangeArea.assign(out.coolantFace.size(),0);
  std::vector<int32_t> componentChannel(components.size(),-1);
  for(size_t id=0;id<components.size();++id) {
    const auto& cells=components[id];bool hasInlet=false,hasOutlet=false;
    for(size_t c:cells){hasInlet=hasInlet||inlet[c];hasOutlet=hasOutlet||outlet[c];}
    if(!hasInlet || !hasOutlet)reject(AdaptiveChannelStatus::UnsupportedTopology,"An internal cavity is not fed by both physical ports; no uniform-h substitution is permitted.");
    AdaptiveChannelGeometry g;g.partitionCells=cells;g.bounds=mesh.cells[cells.front()].bounds;
    std::array<double,3> inletMean{},outletMean{};double vi=0,vo=0,totalVolume=0,minAxial=std::numeric_limits<double>::infinity();
    for(size_t c:cells) {
      checkpoint(cancel);const auto& cell=mesh.cells[c];const auto p=center(cell.bounds);totalVolume+=cell.volume;
      for(size_t d=0;d<3;++d){g.bounds.min[d]=std::min(g.bounds.min[d],cell.bounds.min[d]);g.bounds.max[d]=std::max(g.bounds.max[d],cell.bounds.max[d]);if(inlet[c])inletMean[d]+=cell.volume*p[d];if(outlet[c])outletMean[d]+=cell.volume*p[d];}
      if(inlet[c])vi+=cell.volume;
      if(outlet[c])vo+=cell.volume;
    }
    for(size_t d=0;d<3;++d){inletMean[d]/=vi;outletMean[d]/=vo;}
    size_t axis=0;for(size_t d=1;d<3;++d)if(std::abs(outletMean[d]-inletMean[d])>std::abs(outletMean[axis]-inletMean[axis]))axis=d;
    if(outletMean[axis]==inletMean[axis])reject(AdaptiveChannelStatus::UnsupportedTopology,"Port mouths have no ordered axial separation.");
    g.axis=static_cast<uint8_t>(axis);g.direction=outletMean[axis]>inletMean[axis]?1:-1;
    for(size_t c:cells)minAxial=std::min(minAxial,mesh.cells[c].bounds.max[axis]-mesh.cells[c].bounds.min[axis]);
    const double length=g.bounds.max[axis]-g.bounds.min[axis];
    size_t bins=static_cast<size_t>(std::clamp(std::ceil(length/minAxial-1e-10),10.0,200.0));
    g.bins.nBins=static_cast<int64_t>(bins);g.bins.L=length;g.bins.ds=length/static_cast<double>(bins);
    g.axialEdges.resize(bins+1);for(size_t j=0;j<=bins;++j)g.axialEdges[j]=g.bounds.min[axis]+static_cast<double>(j)*g.bins.ds;
    g.axialEdges.back()=g.bounds.max[axis];
    curvedCenterline(g,prep.input.mesh,minAxial,cancel);
    bins=static_cast<size_t>(g.bins.nBins);
    g.bins.volume=totalVolume;g.bins.A.assign(bins,0);g.bins.Pw.assign(bins,0);g.bins.Dh.assign(bins,0);g.binWallArea.assign(bins,0);
    g.bins.sOfCell.reserve(cells.size());g.bins.binOfCell.reserve(cells.size());
    double inletArea=0,outletArea=0,fullInletArea=0,fullOutletArea=0;
    for(size_t c:cells) {
      const auto& cell=mesh.cells[c];const auto p=center(cell.bounds);
      const auto upper=std::upper_bound(g.axialEdges.begin(),g.axialEdges.end(),p[axis]);
      const size_t physicalBin=std::min(bins-1,static_cast<size_t>(upper-g.axialEdges.begin()-1));
      const double fraction=(p[axis]-g.axialEdges[physicalBin])/(g.axialEdges[physicalBin+1]-g.axialEdges[physicalBin]);
      const double forward=(static_cast<double>(physicalBin)+fraction)*g.bins.ds;
      const double distance=g.direction>0?forward:g.bins.L-forward;
      g.bins.sOfCell.push_back(distance);g.bins.binOfCell.push_back(static_cast<int16_t>(std::min(bins-1,static_cast<size_t>(distance/g.bins.ds))));
      const double axial=cell.bounds.max[axis]-cell.bounds.min[axis],crossArea=cell.volume/axial;
      const bool atMin=cell.bounds.min[axis]==g.bounds.min[axis],atMax=cell.bounds.max[axis]==g.bounds.max[axis];
      if(g.direction>0?atMin:atMax)fullInletArea+=crossArea;
      if(g.direction>0?atMax:atMin)fullOutletArea+=crossArea;
      if((g.direction>0?atMin:atMax)&&inlet[c])inletArea+=crossArea;
      if((g.direction>0?atMax:atMin)&&outlet[c])outletArea+=crossArea;
      for(size_t j=0;j<bins;++j)g.bins.A[orderedBin(g,j)]+=crossArea*axialOverlap(cell.bounds,g,j)/g.bins.ds;
    }
    if(!close(inletArea,fullInletArea)||!close(outletArea,fullOutletArea))
      reject(AdaptiveChannelStatus::UnsupportedTopology,"Physical ports must cover the two full opposite channel mouths in this qualified subset.");
    componentChannel[id]=static_cast<int32_t>(out.channels.size());out.channels.push_back(std::move(g));
  }
  if(out.channels.empty())reject(AdaptiveChannelStatus::UnsupportedTopology,"No adaptive channel is fed by both ports.");
  size_t segmentCount=0,normalQueries=0;
  for(size_t f=0;f<prep.diffusion.mesh->faces.size();++f) {
    checkpoint(cancel);const auto& face=prep.diffusion.mesh->faces[f];if(face.b>=0 || prep.faceVoid[f]<0)continue;
    const auto vc=static_cast<size_t>(prep.faceVoid[f]);if(vc>=n)reject(AdaptiveChannelStatus::Invalid,"Boundary-to-void mapping is invalid.");
    if(component[vc]<0)continue;
    if(!prep.owner.empty() && prep.owner[face.a]!=1)continue; // source bodies retain their declared adiabatic surface restriction
    auto& g=out.channels[static_cast<size_t>(componentChannel[static_cast<size_t>(component[vc])])];
    // Prefer the geometry-owned BVH reconstruction propagated through physical
    // subpatches. The bounded local fallback supports explicit prepared fixtures
    // carrying older metadata, and never changes the HMM rectangle measure.
    const auto existing=f<prep.geometryField->patches.size()?prep.geometryField->patches[f].exchangeArea:std::optional<double>{};
    const double projectedArea=existing?*existing:face.area*wallProjection(face,g,normalQueries,cancel);
    if(!std::isfinite(projectedArea)||projectedArea<0 || projectedArea>face.area*(1+64*std::numeric_limits<double>::epsilon()))
      reject(AdaptiveChannelStatus::Invalid,"Invalid geometry-owned modeled exchange area.");
    if(projectedArea==0)continue; // artificial staircase face carries no CAD exchange measure
    out.coolantFace[f]=1;out.exchangeArea[f]=projectedArea;
    const size_t count=static_cast<size_t>(g.bins.nBins),axis=g.axis;
    const double axial=face.bounds.max[axis]-face.bounds.min[axis];
    for(size_t j=0;j<count;++j) {
      double area=0;
      if(face.axis==axis) {
        const auto upper=std::upper_bound(g.axialEdges.begin(),g.axialEdges.end(),face.center[axis]);
        const size_t physicalBin=std::min(count-1,static_cast<size_t>(upper-g.axialEdges.begin()-(upper==g.axialEdges.begin()?0:1)));
        const size_t endpoint=orderedBin(g,physicalBin);
        if(j==endpoint)area=projectedArea;
      } else {
        if(!(axial>0))reject(AdaptiveChannelStatus::Invalid,"Channel wall patch has zero axial span.");
        const size_t physical=g.direction>0?j:count-1-j;
        area=projectedArea*axialOverlap(face.bounds,g,physical)/axial;
      }
      if(area<=0)continue;
      if(segmentCount==maxSegments)reject(AdaptiveChannelStatus::BudgetExceeded,"Adaptive wall segment budget exceeded.");
      ++segmentCount;g.walls.push_back({f,static_cast<int16_t>(j),area});g.binWallArea[j]+=area;
      g.bins.binOfFace.push_back(static_cast<int16_t>(j));
      const bool axialCap=face.axis==axis && (face.center[axis]==g.bounds.min[axis] || face.center[axis]==g.bounds.max[axis]);
      if(!axialCap)g.bins.Pw[j]+=area/g.bins.ds;
    }
  }
  for(auto& g:out.channels) {
    double weightedDh=0;
    for(size_t j=0;j<static_cast<size_t>(g.bins.nBins);++j) {
      if(!(g.bins.A[j]>0)||!(g.bins.Pw[j]>0)||!(g.binWallArea[j]>0))reject(AdaptiveChannelStatus::UnsupportedTopology,"A channel bin has no resolved cross section or wetted perimeter.");
      g.bins.Dh[j]=4*g.bins.A[j]/g.bins.Pw[j];weightedDh+=g.bins.Dh[j]*g.bins.A[j]*g.bins.ds;
    }
    g.bins.avgDh=weightedDh/g.bins.volume;
  }
  out.status=AdaptiveChannelStatus::Complete;return out;
}
} // namespace

AdaptiveChannelPreparation prepareAdaptiveChannels(const AdaptivePlatePreparation& prep,const std::function<bool()>& cancelled) {
  try{return prepare(prep,cancelled);}
  catch(const Refusal& refused){AdaptiveChannelPreparation result;result.status=refused.status;result.error=refused.message;return result;}
  catch(const std::bad_alloc&){AdaptiveChannelPreparation result;result.status=AdaptiveChannelStatus::AllocationFailed;result.error="Adaptive channel allocation failed.";return result;}
  catch(const std::length_error&){AdaptiveChannelPreparation result;result.status=AdaptiveChannelStatus::AllocationFailed;result.error="Adaptive channel allocation limit exceeded.";return result;}
}
AdaptiveVoidClassification classifyAdaptiveVoids(const AdaptivePlatePreparation& prep,const std::vector<PortRegion>& seals,const std::function<bool()>& cancelled) {
  try{return classify(prep,seals,cancelled);}
  catch(const Refusal& refused){AdaptiveVoidClassification result;result.status=refused.status;result.error=refused.message;return result;}
  catch(const std::bad_alloc&){AdaptiveVoidClassification result;result.status=AdaptiveChannelStatus::AllocationFailed;result.error="Adaptive void classification allocation failed.";return result;}
  catch(const std::length_error&){AdaptiveVoidClassification result;result.status=AdaptiveChannelStatus::AllocationFailed;result.error="Adaptive void classification allocation limit exceeded.";return result;}
}

namespace {
bool column(const std::vector<double>& x,size_t n,bool positive=false,bool ascending=false) {
  if(x.size()!=n)return false;
  for(size_t i=0;i<n;++i)if(!std::isfinite(x[i]) || (positive && !(x[i]>0)) || (ascending && i && !(x[i]>x[i-1])))return false;
  return true;
}
template<class Table> bool sensibleTable(const Table& t) {
  const size_t n=t.T.size();return n>=2 && column(t.T,n,true,true)&&column(t.h,n,false,true)&&
    column(t.rho,n,true)&&column(t.mu,n,true)&&column(t.k,n,true)&&column(t.cp,n,true);
}
bool saturationTable(const SatTable& t) {
  const size_t n=t.P.size();
  if(n<2 || !column(t.P,n,true,true) || !(t.Pcrit>0) || !std::isfinite(t.Pcrit) ||
      !(t.molarMass>0) || !std::isfinite(t.molarMass) || t.transportValid==false)return false;
  for(const auto* values:{&t.Tbubble,&t.Tdew,&t.rhoF,&t.rhoG,&t.muF,&t.muG,&t.kF,&t.kG,&t.cpF,&t.cpG,&t.sigma})if(!column(*values,n,true))return false;
  if(!column(t.hF,n)||!column(t.hG,n))return false;
  for(size_t i=0;i<n;++i)if(!(t.hG[i]>t.hF[i]) || !std::isfinite(t.hG[i]-t.hF[i]))return false;
  return true;
}
struct FluidChannel {
  std::vector<double> P,h,T,G,x;
  double exitH{0},exitP{0},exitT{0},exitSuperheat{0},dP{0},charge{0};
  // E18 2D.4: the single-phase march's dP parts as charged (0 on the two-phase and supercritical
  // marches, which have no split).
  double dpFriction{0},dpPorts{0},dpAccel{0};
  std::optional<double> exitQuality;
  bool pressureFloored{false};
};
struct Closure {
  std::vector<FluidChannel> fluid;
  std::vector<std::vector<double>> h,Tf;
  std::vector<ChannelDryout> dryout;
  std::vector<double> mdot;
  double commonDP{0},spread{0},ratio{1};
  bool splitConverged{false},ledinegg{false},correlationRange{false},kandFallback{false},lowRe{false};
  double reMin{0};
};
template<class March> FluidChannel fluidState(const March& m) {
  FluidChannel c;c.P=m.P;c.h=m.h;c.G=m.G;c.exitH=m.exit.h;c.exitP=m.exit.P;c.dP=m.dP;c.charge=m.charge;c.pressureFloored=m.pressureFloored;
  if constexpr(std::is_same_v<March,MarchResult>){c.T=m.Tf;c.x=m.x;c.exitSuperheat=m.exit.superheat;c.exitQuality=m.exit.quality;c.exitT=c.T.empty()?0:c.T.back();}
  else {c.T=m.T;c.exitT=m.exit.T;}
  if constexpr(std::is_same_v<March,SinglePhaseMarchResult>){c.dpFriction=m.dpFriction;c.dpPorts=m.dpPorts;c.dpAccel=m.dpAccel;}
  return c;
}
template<class Split> void copySplit(Closure& closure,const Split& split) {
  closure.mdot=split.mdot;closure.commonDP=split.dPCommon;closure.spread=split.spread;closure.ratio=split.ratio;
  closure.splitConverged=split.converged;closure.ledinegg=split.ledinegg;
  for(const auto& march:split.results)closure.fluid.push_back(fluidState(march));
}
PlateSimResult refusalResult(const std::string& error,const char* code="E16_ADAPTIVE_UNAVAILABLE") {
  PlateSimResult r;r.error=error;r.warnings.push_back({code,WarningSeverity::Critical,error});return r;
}

PlateSimResult solveChannels(const AdaptivePlatePreparation& prep,const std::optional<SatTable>& sat,
    const std::optional<LiquidPropTable>& liquid,const std::optional<SupercriticalPropTable>& sc,
    const std::function<bool()>& cancel,const std::function<void(std::optional<double>,const std::string&)>& progress) {
  checkpoint(cancel);auto geometry=prepare(prep,cancel);
  const auto& spec=*prep.input.channels;const auto phase=spec.phase.value_or(ChannelPhase::TwoPhase);
  if(!(spec.mdotTotal>0)||!std::isfinite(spec.mdotTotal)||!(spec.inletPressure>0)||!std::isfinite(spec.inletPressure)||!std::isfinite(spec.inletEnthalpy))
    reject(AdaptiveChannelStatus::Invalid,"Channel flow and inlet state must be finite with positive flow/pressure.");
  std::unique_ptr<SatInterp> satInterp;std::unique_ptr<LiquidInterp> liquidInterp;std::unique_ptr<SupercriticalInterp> scInterp;
  double inletH=spec.inletEnthalpy,inletTemperature=prep.input.Tcoolant,pFloor=0;
  if(phase==ChannelPhase::TwoPhase) {
    if(!sat || !saturationTable(*sat) || !(spec.inletPressure<sat->Pcrit))reject(AdaptiveChannelStatus::Invalid,"Two-phase adaptive channels require a complete positive-transport saturation table and subcritical pressure.");
    satInterp=std::make_unique<SatInterp>(*sat);pFloor=sat->P.front();const auto sample=satInterp->at(spec.inletPressure);inletTemperature=sample.Tbubble;
    if(spec.inletQuality){if(!std::isfinite(*spec.inletQuality)||*spec.inletQuality<0||*spec.inletQuality>1)reject(AdaptiveChannelStatus::Invalid,"Invalid inlet quality.");inletH=sample.hF+*spec.inletQuality*sample.hfg;}
  } else if(phase==ChannelPhase::SinglePhase) {
    if(!liquid || !sensibleTable(*liquid) || !std::isfinite(liquid->Tsat) || !(liquid->pressure>0) || !std::isfinite(liquid->pressure) ||
        !spec.inletTemperature || !std::isfinite(*spec.inletTemperature))
      reject(AdaptiveChannelStatus::Invalid,"Single-phase adaptive channels require a complete liquid table and inlet temperature.");
    liquidInterp=std::make_unique<LiquidInterp>(*liquid);inletTemperature=*spec.inletTemperature;inletH=liquidInterp->hAtT(inletTemperature);pFloor=0.5*spec.inletPressure;
  } else if(phase==ChannelPhase::Supercritical) {
    if(!sc || !sensibleTable(*sc) || !(spec.inletPressure>sc->Pcrit) || !(sc->Pcrit>0) || !std::isfinite(sc->Tpc) ||
        !std::isfinite(sc->ipc) || sc->ipc==0 || !std::isfinite(sc->pressure) || std::abs(sc->pressure-spec.inletPressure)>1e-6*spec.inletPressure ||
        (sc->fluid!="CO2" && sc->fluid!="CarbonDioxide" && sc->fluid!="R744"))
      reject(AdaptiveChannelStatus::Invalid,"Supercritical adaptive channels require a valid above-critical property table.");
    scInterp=std::make_unique<SupercriticalInterp>(*sc);pFloor=0.5*spec.inletPressure;
    if(spec.inletTemperature){if(!std::isfinite(*spec.inletTemperature))reject(AdaptiveChannelStatus::Invalid,"Invalid supercritical inlet temperature.");inletH=scInterp->hAtT(*spec.inletTemperature);}
    inletTemperature=scInterp->TfromH(inletH);
  } else reject(AdaptiveChannelStatus::Invalid,"Unknown adaptive channel phase.");
  const size_t count=geometry.channels.size(),nf=prep.diffusion.mesh->faces.size();
  std::vector<std::vector<int32_t>> faceCell(count);std::vector<std::vector<int16_t>> faceBin(count);
  std::vector<std::vector<double>> Q(count),wall(count);std::vector<double> areas(count);
  double wallArea=0;
  for(const auto& g:geometry.channels)for(double a:g.binWallArea)wallArea+=a;
  if(!(wallArea>0))reject(AdaptiveChannelStatus::Invalid,"No resolved channel exchange area.");
  for(size_t i=0;i<count;++i) {
    const auto& g=geometry.channels[i];const size_t nb=static_cast<size_t>(g.bins.nBins);
    Q[i].resize(nb);wall[i].assign(g.walls.size(),inletTemperature+1);
    for(size_t j=0;j<nb;++j)Q[i][j]=prep.appliedPower*g.binWallArea[j]/wallArea;
    for(const auto& segment:g.walls){const auto cell=prep.diffusion.mesh->faces[segment.face].a;
      if(cell>static_cast<uint32_t>(std::numeric_limits<int32_t>::max()))reject(AdaptiveChannelStatus::BudgetExceeded,"Channel correlation index limit exceeded.");
      faceCell[i].push_back(static_cast<int32_t>(cell));faceBin[i].push_back(segment.bin);}
    areas[i]=g.bins.volume/g.bins.L;
  }
  // E18 2D.4 (spec 2D "Duct shape"): one duct shape per channel, extraLength 0 (the cut-cell L
  // already spans the channel), borrowed by the single-phase march and h field.
  // E18 2D.8 ([F] ruling 44, point iv): the section and the leg count, by the rule that fits the
  // cut-cell data. Section: A_c = V/L. L is the CAD length between the two port mouths, which the
  // ports must cover in full (prepare), and no port cell is a geodesic seed, so the depth of a port
  // box cannot move A_c; V/L is the mean CAD section. Legs: N = 1. curvedCenterline refuses a
  // channel with more than one section contour anywhere along it ("forks or contains multiple
  // section contours", checked between every pair of CAD vertex planes), so every channel that
  // reaches this line is one leg; a headered manifold is refused, never run at a flat-duct shape.
  // The per-bin flux stays: the bin areas are CAD sections (the march's channelFlux stays false).
  std::vector<DuctShape> ducts;
  if(phase==ChannelPhase::SinglePhase)for(const auto& g:geometry.channels){
    DuctSection section;section.areaC=g.bins.volume/g.bins.L;section.legs=1;section.stations=g.bins.nBins;section.measured=true;
    ducts.push_back(ductShapeFromSection(g.bins,0.0,section));}
  std::vector<double> lastMdot;
  const auto closureAt=[&]()->Closure {
    checkpoint(cancel);Closure out;SplitOptions options;if(!lastMdot.empty())options.initialMdot=lastMdot;
    if(phase==ChannelPhase::TwoPhase) {
      auto split=splitFlow(spec.mdotTotal,areas,[&](int channel,double mdot){checkpoint(cancel);const size_t i=static_cast<size_t>(channel);return marchChannel({mdot,&geometry.channels[i].bins,spec.inletPressure,inletH,Q[i],satInterp.get(),pFloor});},options);
      copySplit(out,split);std::vector<ChannelFieldPack> packs;
      for(size_t i=0;i<count;++i){ChannelFieldPack p;p.bins=&geometry.channels[i].bins;p.march=&split.results[i];p.faceSolidCell=&faceCell[i];p.binOfFace=&faceBin[i];p.TwFace=wall[i].data();p.TwFaceLen=wall[i].size();p.qppBin.resize(Q[i].size());for(size_t j=0;j<Q[i].size();++j)p.qppBin[j]=Q[i][j]/geometry.channels[i].binWallArea[j];packs.push_back(std::move(p));}
      HFieldOptions opts;opts.interp=satInterp.get();opts.Pcrit=sat->Pcrit;opts.molarMassGPerMol=sat->molarMass*1000;opts.fluid=spec.refrigerant;opts.correlation=spec.correlation.value_or(BoilingCorrelation::GungorWinterton);
      const auto hf=evaluateHField(packs,opts);out.correlationRange=hf.correlationRangeHit;out.kandFallback=hf.kandlikarFallback;
      for(const auto& c:hf.channels){out.h.push_back(c.h);out.Tf.push_back(c.Tf);out.dryout.push_back(c.dryout);}
    } else if(phase==ChannelPhase::SinglePhase) {
      auto split=splitFlowSinglePhase(spec.mdotTotal,areas,[&](int channel,double mdot){checkpoint(cancel);const size_t i=static_cast<size_t>(channel);return marchSinglePhaseChannel({mdot,&geometry.channels[i].bins,spec.inletPressure,inletH,Q[i],liquidInterp.get(),pFloor,&ducts[i]});},options);
      copySplit(out,split);std::vector<SinglePhaseFieldPack> packs;
      for(size_t i=0;i<count;++i)packs.push_back({&geometry.channels[i].bins,&split.results[i],&faceCell[i],&faceBin[i],&ducts[i]});
      const auto hf=evaluateSinglePhaseHField(packs,{liquidInterp.get()});for(const auto& c:hf.channels){out.h.push_back(c.h);out.Tf.push_back(c.Tf);}
    } else {
      auto split=splitFlowSupercritical(spec.mdotTotal,areas,[&](int channel,double mdot){checkpoint(cancel);const size_t i=static_cast<size_t>(channel);return marchSupercriticalChannel({mdot,&geometry.channels[i].bins,spec.inletPressure,inletH,Q[i],scInterp.get(),pFloor});},options);
      copySplit(out,split);std::vector<SupercriticalFieldPack> packs;
      for(size_t i=0;i<count;++i)packs.push_back({&geometry.channels[i].bins,&split.results[i],&faceCell[i],&faceBin[i],&wall[i]});
      const auto hf=evaluateSupercriticalHField(packs,{scInterp.get(),sc->Tpc});out.lowRe=hf.lowRe;out.reMin=hf.reMin;
      for(const auto& c:hf.channels){out.h.push_back(c.h);out.Tf.push_back(c.Tf);}
    }
    if(out.fluid.size()!=count || out.mdot.size()!=count)reject(AdaptiveChannelStatus::Invalid,"Flow split returned incomplete channels.");
    for(size_t i=0;i<count;++i) {
      const auto& c=out.fluid[i];const size_t nb=static_cast<size_t>(geometry.channels[i].bins.nBins);
      if(!(out.mdot[i]>0)||!std::isfinite(out.mdot[i])||!column(c.P,nb,true)||!column(c.h,nb)||!column(c.T,nb,true)||!column(c.G,nb,true)||
          !std::isfinite(c.exitH)||!(c.exitP>0)||!std::isfinite(c.exitP)||!std::isfinite(c.exitT)||!std::isfinite(c.exitSuperheat)||
          !(c.dP>=0)||!std::isfinite(c.dP)||!(c.charge>=0)||!std::isfinite(c.charge))
        reject(AdaptiveChannelStatus::Invalid,"Channel march produced a nonfinite or invalid thermodynamic state.");
    }
    lastMdot=out.mdot;return out;
  };
  AdaptivePlatePreparation physical=prep;physical.coolantFace=geometry.coolantFace;physical.wettedArea=wallArea;
  physical.geometryField=std::make_shared<AdaptivePlateField>(*prep.geometryField);
  auto geometryField=std::const_pointer_cast<AdaptivePlateField>(physical.geometryField);
  if(physical.diffusion.boundary.empty())physical.diffusion.boundary.resize(nf);
  // Do not retain the preparation's provisional uniform-h coolant closure on an
  // unowned face. All declared exchange now comes from the channel adapter.
  for(size_t f=0;f<nf;++f)if((f<prep.coolantFace.size()&&prep.coolantFace[f])||geometry.coolantFace[f])
  {
    physical.diffusion.boundary[f]={conduction::adaptive::DiffusionBoundaryKind::Adiabatic,0,0};
    if(f<geometryField->patches.size()){geometryField->patches[f].kind=AdaptivePatchKind::Adiabatic;geometryField->patches[f].exchangeArea=geometry.exchangeArea[f];}
  }
  for(size_t i=0;i<count;++i)for(const auto& segment:geometry.channels[i].walls) {
    if(segment.face<geometryField->patches.size()) {
      auto& patch=geometryField->patches[segment.face];patch.kind=AdaptivePatchKind::Coolant;patch.channel=static_cast<int32_t>(i);
      // A patch spanning several fluid bins has no single bin identity.
      if(patch.bin==-1)patch.bin=segment.bin;else if(patch.bin!=-2 && patch.bin!=segment.bin)patch.bin=-2;
    }
  }
  Closure accepted;conduction::adaptive::DiffusionResult solidResult;
  std::vector<std::vector<double>> raw;double qResidual=std::numeric_limits<double>::infinity(),wallResidual=qResidual;
  bool converged=false;int iterations=0;
  const int maxOuter=std::clamp(spec.maxOuterIterations.value_or(30),2,30);
  for(int outer=0;outer<maxOuter;++outer) {
    checkpoint(cancel);if(progress)progress(std::nullopt,"Adaptive fixed-mesh channel coupling, iteration "+std::to_string(outer+1));
    auto closure=closureAt();
    std::vector<double> conductance(nf,0),reservoir(nf,0);
    for(size_t i=0;i<count;++i)for(size_t s=0;s<geometry.channels[i].walls.size();++s) {
      const auto& segment=geometry.channels[i].walls[s];const double h=closure.h[i][s],Tf=closure.Tf[i][s];
      if(!(h>0)||!std::isfinite(h)||!std::isfinite(Tf))reject(AdaptiveChannelStatus::Invalid,"Channel closure returned an invalid film coefficient or fluid state.");
      conductance[segment.face]+=h*segment.area;reservoir[segment.face]+=h*segment.area*Tf;
    }
    for(size_t f=0;f<nf;++f)if(geometry.coolantFace[f]) {
      const double area=physical.diffusion.mesh->faces[f].area;
      if(!(conductance[f]>0)||!std::isfinite(conductance[f])||!std::isfinite(reservoir[f]))reject(AdaptiveChannelStatus::Invalid,"Channel exchange conductance is not representable.");
      physical.diffusion.boundary[f]={conduction::adaptive::DiffusionBoundaryKind::Robin,reservoir[f]/conductance[f],conductance[f]/area};
    }
    auto solved=conduction::adaptive::solveDiffusion(physical.diffusion,cancel);
    if(!solved.ok()) {
      using S=conduction::adaptive::DiffusionStatus;
      const char* code=solved.status==S::Cancelled?"E16_CANCELLED":
          solved.status==S::BudgetExceeded || solved.status==S::AllocationFailed?"E16_RESOURCE_LIMIT":
          solved.status==S::Invalid?"E16_PREPARATION_INVALID":"E16_SOLVE_FAILED";
      return refusalResult(solved.message,code);
    }
    std::vector<std::vector<double>> nextRaw(count);wallResidual=0;qResidual=0;
    for(size_t i=0;i<count;++i) {
      const auto& g=geometry.channels[i];nextRaw[i].assign(Q[i].size(),0);
      for(size_t s=0;s<g.walls.size();++s) {
        const auto& segment=g.walls[s];const double Tw=solved.traceA[segment.face];
        const double duty=closure.h[i][s]*segment.area*(Tw-closure.Tf[i][s]);
        if(!std::isfinite(duty))reject(AdaptiveChannelStatus::Invalid,"Channel patch heat transfer is not representable.");
        nextRaw[i][static_cast<size_t>(segment.bin)]+=duty;
        wallResidual=std::max(wallResidual,std::abs(Tw-wall[i][s]));
      }
      for(size_t j=0;j<Q[i].size();++j)qResidual=std::max(qResidual,std::abs(nextRaw[i][j]-Q[i][j])/std::max({std::abs(nextRaw[i][j]),std::abs(Q[i][j]),std::abs(prep.appliedPower)*1e-6,1e-12}));
    }
    accepted=std::move(closure);solidResult=std::move(solved);raw=std::move(nextRaw);iterations=outer+1;
    if(qResidual<1e-5 && wallResidual<1e-5 && accepted.splitConverged){converged=true;break;}
    const double damping=phase==ChannelPhase::SinglePhase?0.75:0.5;
    for(size_t i=0;i<count;++i) {
      for(size_t j=0;j<Q[i].size();++j)Q[i][j]+=damping*(raw[i][j]-Q[i][j]);
      for(size_t s=0;s<geometry.channels[i].walls.size();++s){const double Tw=solidResult.traceA[geometry.channels[i].walls[s].face];wall[i][s]+=0.5*(Tw-wall[i][s]);}
    }
  }
  checkpoint(cancel);
  PlateSimResult result=publishAdaptivePlate(physical,solidResult);
  if(!result.ok)return result;
  if(!std::isfinite(accepted.commonDP)||!std::isfinite(accepted.spread)||!std::isfinite(accepted.ratio)||
      !std::isfinite(qResidual)||(accepted.lowRe && !std::isfinite(accepted.reMin)))
    return refusalResult("Derived adaptive channel convergence diagnostics are not representable; no field was published.","E16_FIELD_INVALID");
  PlateChannelsResult channels;channels.outerIterations=iterations;channels.converged=converged;channels.totalDP=accepted.commonDP;
  double mixedH=0,mixedT=0,mixedSuperheat=0,totalDuty=0,marchedDuty=0,peakWall=-std::numeric_limits<double>::infinity(),peakSbo=0;
  if(!converged) {
    auto warning=outerNotConverged(qResidual,iterations);
    warning.message="Adaptive channel coupling did not converge after "+std::to_string(iterations)+
        " iterations (relative heat-duty change "+std::to_string(qResidual)+
        ", wall-temperature change "+std::to_string(wallResidual)+" K). The completed solid iterate is retained.";
    result.warnings.push_back(std::move(warning));
  }
  if(!accepted.splitConverged)result.warnings.push_back(splitNotConverged(accepted.spread));
  if(accepted.ratio>1.5)result.warnings.push_back(flowMaldistribution(accepted.ratio));
  if(accepted.ledinegg)result.warnings.push_back(ledineggRisk(0));
  for(size_t i=0;i<count;++i) {
    const auto& g=geometry.channels[i];const auto& fluid=accepted.fluid[i];
    ChannelResult c;c.id=static_cast<int>(i);c.cellCount=static_cast<int>(g.partitionCells.size());c.length=g.bins.L;c.volume=g.bins.volume;c.avgHydraulicDiameter=g.bins.avgDh;
    c.mdot=accepted.mdot[i];c.dP=fluid.dP;c.charge=fluid.charge;c.exitQuality=fluid.exitQuality;c.exitSuperheat=fluid.exitSuperheat;
    c.P=fluid.P;c.Tf=fluid.T;c.x=fluid.x;const size_t nb=static_cast<size_t>(g.bins.nBins);c.s.resize(nb);c.h.assign(nb,0);c.qpp.resize(nb);
    double weightedH=0;
    for(size_t j=0;j<nb;++j){c.s[j]=(static_cast<double>(j)+0.5)*g.bins.ds;c.qpp[j]=raw[i][j]/g.binWallArea[j];totalDuty+=raw[i][j];}
    for(size_t s=0;s<g.walls.size();++s) {
      const auto& segment=g.walls[s];const size_t j=static_cast<size_t>(segment.bin);c.h[j]+=accepted.h[i][s]*segment.area;weightedH+=accepted.h[i][s]*segment.area;
      const double Tw=solidResult.traceA[segment.face];peakWall=std::max(peakWall,Tw);
      if(phase==ChannelPhase::Supercritical && fluid.G[j]>0 && sc->ipc!=0) {
        const double sbo=accepted.h[i][s]*(Tw-accepted.Tf[i][s])/(fluid.G[j]*sc->ipc);
        if(!std::isfinite(sbo))return refusalResult("Derived adaptive channel deterioration diagnostic is not representable; no field was published.","E16_FIELD_INVALID");
        peakSbo=std::max(peakSbo,sbo);
      }
    }
    const double chArea=std::accumulate(g.binWallArea.begin(),g.binWallArea.end(),0.0);c.hMean=weightedH/chArea;
    for(size_t j=0;j<nb;++j)c.h[j]/=g.binWallArea[j];
    if(phase==ChannelPhase::TwoPhase) {
      const auto& d=accepted.dryout[i];c.dryout=d.flag;c.dryoutS=d.onsetS;c.dryoutMarginK=d.marginK;
      if(d.flag)result.warnings.push_back(dryoutRisk(static_cast<int>(i),d.onsetS,d.exitOnly,d.marginK));
    } else c.phase=phase;
    // E18 2D.4 ([F] ruling 30(c)): the single-phase dP split, post-assigned only where the floor did
    // not act and the drop was not clamped at zero, so the three parts sum to c.dP.
    if(phase==ChannelPhase::SinglePhase && !fluid.pressureFloored && spec.inletPressure-fluid.exitP>=0)
      c.dPParts=ChannelDpParts{fluid.dpFriction,fluid.dpPorts,fluid.dpAccel};
    if(fluid.pressureFloored)result.warnings.push_back(marchPressureFloor(static_cast<int>(i)));
    mixedH+=c.mdot*fluid.exitH;mixedT+=c.mdot*fluid.exitT;mixedSuperheat+=c.mdot*fluid.exitSuperheat;
    marchedDuty+=c.mdot*(fluid.exitH-inletH);
    channels.nBins=std::max(channels.nBins,static_cast<int>(nb));channels.channels.push_back(std::move(c));
  }
  channels.mixedExitEnthalpy=mixedH/spec.mdotTotal;channels.mixedExitSuperheat=mixedSuperheat/spec.mdotTotal;channels.duty=totalDuty;
  if(!std::isfinite(mixedH)||!std::isfinite(mixedT)||!std::isfinite(mixedSuperheat)||!std::isfinite(totalDuty)||!std::isfinite(marchedDuty))
    reject(AdaptiveChannelStatus::Invalid,"Channel mixed state or energy ledger is not representable.");
  if(phase!=ChannelPhase::TwoPhase){channels.phase=phase;channels.mixedExitTemperature=mixedT/spec.mdotTotal;}
  // The published solid result and fluid march must represent the same transfer.
  // A completed linear solve alone is not a coupled-convergence certificate.
  const double discrepancy=std::abs(totalDuty-marchedDuty)/std::max({std::abs(totalDuty),std::abs(marchedDuty),1e-9});
  if(discrepancy>1e-3) {result.ok=false;result.error="Adaptive channel solid/fluid transfer did not converge within 0.1%; retained field is a completed solid iterate, not a converged coupled result.";}
  if(phase==ChannelPhase::TwoPhase) {
    if(accepted.correlationRange){double minDh=std::numeric_limits<double>::infinity(),maxG=0;for(size_t i=0;i<count;++i){for(double d:geometry.channels[i].bins.Dh)minDh=std::min(minDh,d);for(double G:accepted.fluid[i].G)maxG=std::max(maxG,G);}result.warnings.push_back(correlationRange(maxG,minDh));}
    if(accepted.kandFallback)result.warnings.push_back(kandlikarFflFallback(spec.refrigerant));
    if(satInterp->clampedLow()||satInterp->clampedHigh())result.warnings.push_back(propsTableClamp(sat->fluid));
  } else if(phase==ChannelPhase::SinglePhase) {
    if(peakWall>liquid->Tsat)result.warnings.push_back(spBoilingOnset(peakWall,liquid->Tsat));
    const double subcool=liquid->Tsat-inletTemperature,exitRise=mixedT/spec.mdotTotal-inletTemperature;
    if(!std::isfinite(subcool)||!std::isfinite(exitRise))
      return refusalResult("Derived adaptive channel subcooling diagnostics are not representable; no field was published.","E16_FIELD_INVALID");
    if(subcool>0 && exitRise>=0.5*subcool)result.warnings.push_back(spHighExitDt(exitRise,subcool));
    if(liquidInterp->clampedLow()||liquidInterp->clampedHigh())result.warnings.push_back(spPropsRangeClamp(liquid->fluid));
  } else {
    result.warnings.push_back(scExperimental());bool crossed=false;
    for(const auto& c:accepted.fluid){double lo=c.exitT,hi=c.exitT;for(double T:c.T){lo=std::min(lo,T);hi=std::max(hi,T);}crossed=crossed||(lo<=sc->Tpc&&sc->Tpc<=hi);
      if(c.exitP<=sc->Pcrit){result.warnings.push_back(scSubcriticalPressure(c.exitP,sc->Pcrit));result.ok=false;result.error="Channel pressure dropped below critical; supercritical property closure is no longer applicable.";}}
    if(crossed)result.warnings.push_back(scPseudocriticalCrossed(sc->Tpc));
    constexpr double onset=5.126e-4; // existing CO2 Zhu et al. SBO criterion, same as supercritical/couple.cpp
    if(peakSbo>onset)result.warnings.push_back(scDeteriorationRisk(peakSbo,onset));
    if(accepted.lowRe)result.warnings.push_back(scLowRe(accepted.reMin));
    if(scInterp->clampedLow()||scInterp->clampedHigh())result.warnings.push_back(scPropsRangeClamp(sc->fluid));
  }
  // Publication above validates the solid field. Coolant metrics are derived
  // afterwards and require their own check, including quotients/accumulations
  // whose finite inputs do not imply a representable result.
  const auto finiteOptional=[](const std::optional<double>& value){return !value || std::isfinite(*value);};
  const auto finiteVector=[](const auto& values){return std::all_of(values.begin(),values.end(),[](double value){return std::isfinite(value);});};
  bool finite=std::isfinite(channels.totalDP)&&std::isfinite(channels.mixedExitEnthalpy)&&
      std::isfinite(channels.mixedExitSuperheat)&&std::isfinite(channels.duty)&&finiteOptional(channels.mixedExitTemperature)&&
      std::isfinite(discrepancy)&&std::isfinite(peakSbo);
  for(const auto& c:channels.channels)
    finite=finite&&std::isfinite(c.length)&&std::isfinite(c.volume)&&std::isfinite(c.avgHydraulicDiameter)&&
        std::isfinite(c.mdot)&&std::isfinite(c.dP)&&finiteOptional(c.exitQuality)&&std::isfinite(c.exitSuperheat)&&
        finiteOptional(c.dryoutS)&&std::isfinite(c.dryoutMarginK)&&std::isfinite(c.hMean)&&std::isfinite(c.charge)&&
        finiteVector(c.s)&&finiteVector(c.h)&&finiteVector(c.x)&&finiteVector(c.P)&&finiteVector(c.Tf)&&finiteVector(c.qpp)&&
        (!c.dPParts||(std::isfinite(c.dPParts->friction)&&std::isfinite(c.dPParts->ports)&&std::isfinite(c.dPParts->acceleration)));
  if(!finite)return refusalResult("Derived adaptive channel observables are not representable; no field was published.","E16_FIELD_INVALID");
  result.channels=std::move(channels);
  // E18 2D.4 (spec 2D "Placement and versioning"): Adaptive keeps its algorithmVersion in
  // engineVersion and names the single-phase closure beside it, present IFF single-phase channels
  // ran (the tecEngineVersion precedent). Stamped here, not in adaptive_plate.cpp, so the fixed-mesh
  // loop-station evaluator (libs/coupled adaptive_station.cpp) stamps it as well.
  if(phase==ChannelPhase::SinglePhase && result.provenance)result.provenance->channelsEngineVersion=E7_SP_ENGINE_VERSION_NATIVE;
  return result;
}
} // namespace

PlateSimResult solveAdaptiveChannels(const AdaptivePlatePreparation& prep,const std::optional<SatTable>& sat,
    const std::optional<LiquidPropTable>& liquid,const std::optional<SupercriticalPropTable>& sc,
    const std::function<bool()>& cancel,const std::function<void(std::optional<double>,const std::string&)>& progress) {
  try{return solveChannels(prep,sat,liquid,sc,cancel,progress);}
  catch(const Refusal& refused){
    const char* code=refused.status==AdaptiveChannelStatus::Cancelled?"E16_CANCELLED":
        refused.status==AdaptiveChannelStatus::BudgetExceeded || refused.status==AdaptiveChannelStatus::AllocationFailed?"E16_RESOURCE_LIMIT":
        refused.status==AdaptiveChannelStatus::Invalid?"E16_PREPARATION_INVALID":"E16_ADAPTIVE_UNAVAILABLE";
    return refusalResult(refused.message,code);
  }
  catch(const std::bad_alloc&){return refusalResult("Adaptive channel allocation failed; no method substitution.","E16_RESOURCE_LIMIT");}
  catch(const std::length_error&){return refusalResult("Adaptive channel allocation limit exceeded; no method substitution.","E16_RESOURCE_LIMIT");}
}
} // namespace cryo::plate
