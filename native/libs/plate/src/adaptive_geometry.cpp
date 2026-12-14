#include "open_bath_preparation.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <new>
#include <numeric>
#include <queue>
#include <set>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace cryo::plate {
namespace {
using Box=conduction::adaptive::Box;
using V=std::array<long double,3>;
constexpr size_t none=std::numeric_limits<size_t>::max();
constexpr long double eps=128*std::numeric_limits<long double>::epsilon();
V sub(const V& a,const V& b){return {a[0]-b[0],a[1]-b[1],a[2]-b[2]};}
V cross(const V& a,const V& b){return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};}
long double dot(const V& a,const V& b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
V point(const std::array<double,3>& p){return {p[0],p[1],p[2]};}
struct Triangle {std::array<V,3> p;std::array<size_t,3> v;std::array<size_t,3> adjacent{none,none,none};Box bounds;size_t shell{none};V normal{};};
struct Abort {
  GeometryStatus status;GeometryDiagnostic diagnostic;
};
[[noreturn]] void stop(GeometryStatus status,GeometryDiagnosticCode code,const char* message,
                       std::vector<size_t> triangles={},std::optional<Box> box={}) {
  throw Abort{status,{code,message,std::move(triangles),box,{}}};
}
bool overlaps(const Box& a,const Box& b) {
  for(size_t d=0;d<3;++d)if(a.min[d]>b.max[d] || b.min[d]>a.max[d])return false;
  return true;
}
Box uniteBox(Box a,const Box& b){for(size_t d=0;d<3;++d){a.min[d]=std::min(a.min[d],b.min[d]);a.max[d]=std::max(a.max[d],b.max[d]);}return a;}
bool triangleBox(const Triangle& t,const Box& box) {
  // Separating-axis theorem: box axes, triangle normal, nine edge/axis crosses.
  // Independent generic implementation; Akenine-Moller, JGT 2001:
  // https://fileadmin.cs.lth.se/cs/Personal/Tomas_Akenine-Moller/pubs/tribox.pdf
  V center{},half{};for(size_t d=0;d<3;++d){half[d]=(static_cast<long double>(box.max[d])-box.min[d])/2;center[d]=box.min[d]+half[d];}
  std::array<V,3> p;for(size_t i=0;i<3;++i)p[i]=sub(t.p[i],center);
  const auto separates=[&](const V& axis) {
    const long double radius=std::abs(axis[0])*half[0]+std::abs(axis[1])*half[1]+std::abs(axis[2])*half[2];
    const long double a=dot(axis,p[0]),b=dot(axis,p[1]),c=dot(axis,p[2]);
    const long double tolerance=eps*std::max({radius,std::abs(a),std::abs(b),std::abs(c)});
    return std::min({a,b,c})>radius+tolerance || std::max({a,b,c})< -radius-tolerance;
  };
  const std::array<V,3> axes{V{1,0,0},V{0,1,0},V{0,0,1}};
  for(const auto& axis:axes)if(separates(axis))return false;
  const std::array<V,3> edge{sub(p[1],p[0]),sub(p[2],p[1]),sub(p[0],p[2])};
  if(separates(cross(edge[0],edge[1])))return false;
  for(const auto& e:edge)for(const auto& axis:axes)if(separates(cross(e,axis)))return false;
  return true;
}
bool edgeBox(const V& a,const V& b,const Box& box) {
  long double lo=0,hi=1;
  long double scale=0;
  for(size_t d=0;d<3;++d)scale=std::max({scale,std::abs(b[d]-a[d]),static_cast<long double>(box.max[d])-box.min[d]});
  const long double tolerance=64*std::numeric_limits<double>::epsilon()*scale;
  for(size_t d=0;d<3;++d) {
    const long double delta=b[d]-a[d];
    if(delta==0){if(a[d]<box.min[d]-tolerance || a[d]>box.max[d]+tolerance)return false;continue;}
    long double u=(box.min[d]-tolerance-a[d])/delta,v=(box.max[d]+tolerance-a[d])/delta;
    if(u>v)std::swap(u,v);
    lo=std::max(lo,u);hi=std::min(hi,v);if(lo>hi)return false;
  }
  return true;
}
bool triangleTriangle(const Triangle& a,const Triangle& b) {
  std::array<V,3> p,q,e,f;
  for(size_t i=0;i<3;++i){p[i]=sub(a.p[i],a.p[0]);q[i]=sub(b.p[i],a.p[0]);}
  for(size_t i=0;i<3;++i){e[i]=sub(p[(i+1)%3],p[i]);f[i]=sub(q[(i+1)%3],q[i]);}
  const auto separates=[&](const V& axis) {
    long double pmin=dot(axis,p[0]),pmax=pmin,qmin=dot(axis,q[0]),qmax=qmin;
    for(size_t i=1;i<3;++i){const auto u=dot(axis,p[i]),v=dot(axis,q[i]);pmin=std::min(pmin,u);pmax=std::max(pmax,u);qmin=std::min(qmin,v);qmax=std::max(qmax,v);}
    const long double tolerance=eps*std::max({std::abs(pmin),std::abs(pmax),std::abs(qmin),std::abs(qmax)});
    return pmin>qmax+tolerance || qmin>pmax+tolerance;
  };
  const V n=cross(e[0],e[1]),m=cross(f[0],f[1]);
  if(separates(n)||separates(m))return false;
  for(const auto& x:e)for(const auto& y:f)if(separates(cross(x,y)))return false;
  // Coplanar triangles need the in-plane edge normals too.
  for(const auto& x:e)if(separates(cross(n,x)))return false;
  for(const auto& x:f)if(separates(cross(m,x)))return false;
  return true;
}
bool incidentOverlap(const Triangle& a,const Triangle& b) {
  std::vector<size_t> shared;
  for(size_t i=0;i<3;++i)for(size_t j=0;j<3;++j)if(a.v[i]==b.v[j])shared.push_back(i);
  if(shared.empty())return triangleTriangle(a,b);
  if(shared.size()==3)return true;
  const V n=cross(sub(a.p[1],a.p[0]),sub(a.p[2],a.p[0]));
  const auto coplanar=[&]{for(const auto& p:b.p){const auto delta=sub(p,a.p[0]);
    if(std::abs(dot(n,delta))>eps*std::sqrt(dot(n,n)*dot(delta,delta)))return false;}return true;}();
  if(shared.size()==2) {
    if(!coplanar)return false; // distinct planes intersect only on the shared edge
    const auto edge=sub(a.p[shared[1]],a.p[shared[0]]);V x{},y{};
    for(size_t i=0;i<3;++i)if(i!=shared[0] && i!=shared[1])x=sub(a.p[i],a.p[shared[0]]);
    for(size_t j=0;j<3;++j)if(b.v[j]!=a.v[shared[0]] && b.v[j]!=a.v[shared[1]])y=sub(b.p[j],a.p[shared[0]]);
    return dot(cross(edge,x),cross(edge,y))>0;
  }
  // Two triangles sharing one vertex must not share any other point. Check both
  // opposite edges against the other triangle for noncoplanar intersections.
  const auto crosses=[&](const Triangle& source,const Triangle& target) {
    const auto e=sub(target.p[1],target.p[0]),f=sub(target.p[2],target.p[0]);
    for(size_t i=0;i<3;++i) {
      // Distinct planes meet on a line through the shared vertex. Any
      // nontrivial overlap reaches an opposite edge of one triangle.
      // Re-solving for the known vertex on a nearly parallel incident
      // edge can displace the intersection by many ulps.
      if(source.v[i]==a.v[shared[0]] || source.v[(i+1)%3]==a.v[shared[0]])continue;
      const auto direction=sub(source.p[(i+1)%3],source.p[i]),offset=sub(source.p[i],target.p[0]);
      const auto p=cross(direction,f);const long double determinant=dot(e,p);
      if(determinant==0)continue;
      const auto q=cross(offset,e);
      const long double u=dot(offset,p)/determinant,v=dot(direction,q)/determinant,t=dot(f,q)/determinant;
      if(u< -eps || v< -eps || u+v>1+eps || t< -eps || t>1+eps)continue;
      return true;
    }
    return false;
  };
  if(!coplanar)return crosses(a,b)||crosses(b,a);
  // Coplanar vertex fans: a small cone immediately around the shared vertex
  // can overlap without crossing the opposite edge. Project to the dominant
  // plane and test nonshared vertices and proper segment intersections.
  size_t drop=0;for(size_t d=1;d<3;++d)if(std::abs(n[d])>std::abs(n[drop]))drop=d;
  const size_t u=(drop+1)%3,v=(drop+2)%3;
  const auto orient=[&](const V& p,const V& q,const V& r){return (q[u]-p[u])*(r[v]-p[v])-(q[v]-p[v])*(r[u]-p[u]);};
  const auto contains=[&](const V& p,const Triangle& t){const auto x=orient(t.p[0],t.p[1],p),y=orient(t.p[1],t.p[2],p),z=orient(t.p[2],t.p[0],p);return (x>=0&&y>=0&&z>=0)||(x<=0&&y<=0&&z<=0);};
  for(size_t i=0;i<3;++i)if(a.v[i]!=a.v[shared[0]] && contains(a.p[i],b))return true;
  for(size_t i=0;i<3;++i)if(b.v[i]!=a.v[shared[0]] && contains(b.p[i],a))return true;
  for(size_t i=0;i<3;++i)for(size_t j=0;j<3;++j) {
    const auto p=orient(a.p[i],a.p[(i+1)%3],b.p[j]),q=orient(a.p[i],a.p[(i+1)%3],b.p[(j+1)%3]);
    const auto r=orient(b.p[j],b.p[(j+1)%3],a.p[i]),s=orient(b.p[j],b.p[(j+1)%3],a.p[(i+1)%3]);
    if(p*q<0 && r*s<0)return true;
  }
  return false;
}
struct BvhNode {Box bounds;size_t begin,end,left{none},right{none};};
class Geometry {
 public:
  std::vector<Triangle> triangles;
  std::vector<V> vertices;
  std::vector<std::vector<size_t>> vertexTriangles;
  std::vector<BvhNode> tree;
  std::vector<size_t> order;
  std::vector<long double> shellVolume;
  std::vector<size_t> sourceIds;
  Box domain;
  size_t queries{0};
  size_t* sharedQueries{nullptr};
  GeometryPreparationLimits limits;
  std::function<bool()> cancelled;
  void checkpoint()const {if(cancelled && cancelled())stop(GeometryStatus::Cancelled,GeometryDiagnosticCode::UnsupportedComplexity,"Geometry preparation cancelled.");}
  void query() {
    checkpoint();size_t& total=sharedQueries?*sharedQueries:queries;
    if(total==limits.maxTriangleQueries)stop(GeometryStatus::BudgetExceeded,GeometryDiagnosticCode::UnsupportedComplexity,"Triangle query budget exhausted.");
    ++total;if(sharedQueries)++queries;
  }
  size_t build(size_t begin,size_t end) {
    checkpoint();Box bounds=triangles[order[begin]].bounds;
    for(size_t i=begin+1;i<end;++i)bounds=uniteBox(bounds,triangles[order[i]].bounds);
    const size_t id=tree.size();tree.push_back({bounds,begin,end});
    if(end-begin<=8)return id;
    size_t axis=0;for(size_t d=1;d<3;++d)if(bounds.max[d]-bounds.min[d]>bounds.max[axis]-bounds.min[axis])axis=d;
    std::stable_sort(order.begin()+static_cast<std::ptrdiff_t>(begin),order.begin()+static_cast<std::ptrdiff_t>(end),[&](size_t a,size_t b){
      const double x=triangles[a].bounds.min[axis]+(triangles[a].bounds.max[axis]-triangles[a].bounds.min[axis])*0.5;
      const double y=triangles[b].bounds.min[axis]+(triangles[b].bounds.max[axis]-triangles[b].bounds.min[axis])*0.5;
      return x==y?a<b:x<y;
    });
    const size_t mid=begin+(end-begin)/2;
    const size_t left=build(begin,mid),right=build(mid,end);tree[id].left=left;tree[id].right=right;return id;
  }
  void candidates(size_t id,const Box& box,std::vector<size_t>& out) {
    checkpoint();const auto& node=tree[id];if(!overlaps(node.bounds,box))return;
    if(node.left!=none){candidates(node.left,box,out);candidates(node.right,box,out);return;}
    for(size_t i=node.begin;i<node.end;++i)if(overlaps(triangles[order[i]].bounds,box))out.push_back(order[i]);
  }
  std::vector<size_t> intersections(const Box& box) {
    std::vector<size_t> list,result;candidates(0,box,list);
    for(size_t id:list){query();if(triangleBox(triangles[id],box))result.push_back(id);}
    std::sort(result.begin(),result.end());return result;
  }
  bool boundaryOnly(const Box& box,const std::vector<size_t>& list)const {
    for(size_t id:list) {
      const auto& triangle=triangles[id];bool onBoundary=false;
      for(size_t axis=0;axis<3;++axis) {
        const long double plane=triangle.p[0][axis];
        if(triangle.p[1][axis]!=plane || triangle.p[2][axis]!=plane)continue;
        const float cad=static_cast<float>(plane);
        const double cadUlp=std::abs(static_cast<double>(std::nextafter(cad,std::numeric_limits<float>::infinity()))-cad);
        const double width=box.max[axis]-box.min[axis];
        const double tolerance=std::min(4*cadUlp,64*std::numeric_limits<float>::epsilon()*width)+
          32*std::numeric_limits<double>::epsilon()*width;
        if(std::abs(plane-box.min[axis])<=tolerance || std::abs(plane-box.max[axis])<=tolerance){onBoundary=true;break;}
      }
      if(!onBoundary)return false;
    }
    return true;
  }
  long double boxDistance(const V& p,const Box& box)const {
    long double distance=0;for(size_t d=0;d<3;++d){const long double delta=std::max({static_cast<long double>(box.min[d])-p[d],p[d]-box.max[d],0.0L});distance+=delta*delta;}return distance;
  }
  long double triangleDistance(const V& p,const Triangle& triangle)const {
    const V offset=sub(p,triangle.p[0]);const long double height=dot(offset,triangle.normal);
    V foot{};for(size_t d=0;d<3;++d)foot[d]=p[d]-height*triangle.normal[d];
    bool inside=true;
    for(size_t edge=0;edge<3;++edge)
      if(dot(cross(sub(triangle.p[(edge+1)%3],triangle.p[edge]),sub(foot,triangle.p[edge])),triangle.normal)<0)inside=false;
    if(inside)return height*height;
    long double distance=std::numeric_limits<long double>::infinity();
    for(size_t edge=0;edge<3;++edge){const auto direction=sub(triangle.p[(edge+1)%3],triangle.p[edge]),relative=sub(p,triangle.p[edge]);
      const long double t=std::clamp(dot(relative,direction)/dot(direction,direction),0.0L,1.0L);V delta{};for(size_t d=0;d<3;++d)delta[d]=relative[d]-t*direction[d];distance=std::min(distance,dot(delta,delta));}
    return distance;
  }
  void nearest(size_t nodeId,const V& p,long double& best,size_t& found,size_t& ambiguous,size_t& tied) {
    checkpoint();const auto& node=tree[nodeId];
    if(std::isfinite(best) && boxDistance(p,node.bounds)>best+eps*best)return;
    if(node.left!=none) {
      const long double left=boxDistance(p,tree[node.left].bounds),right=boxDistance(p,tree[node.right].bounds);
      if(left<=right){nearest(node.left,p,best,found,ambiguous,tied);nearest(node.right,p,best,found,ambiguous,tied);}
      else {nearest(node.right,p,best,found,ambiguous,tied);nearest(node.left,p,best,found,ambiguous,tied);}return;
    }
    for(size_t i=node.begin;i<node.end;++i) {
      const size_t id=order[i];
      if(std::isfinite(best) && boxDistance(p,triangles[id].bounds)>best+eps*best)continue;
      query();const long double distance=triangleDistance(p,triangles[id]);
      const long double tolerance=eps*std::max(distance,best);
      if(found==none || distance<best-tolerance){best=distance;found=id;ambiguous=none;tied=1;}
      else if(std::abs(distance-best)<=tolerance) {
        ++tied;
        if(dot(triangles[id].normal,triangles[found].normal)<1-128*std::numeric_limits<double>::epsilon())ambiguous=id<found?found:id;
        if(id<found)found=id;
      }
    }
  }
  // Nearest-point projection can land on the edge shared by two facets.
  // Resolve only a single such seam and only by a unique, oriented hit
  // strictly inside a CAD triangle on the local grid-face normal segment.
  // Ties between distinct sheets, tangencies and edge hits still refuse.
  size_t seamHit(const std::array<double,3>& p,const Box& region,size_t axis,int sign,
                 size_t first,size_t second) {
    const auto& a=triangles[first];const auto& b=triangles[second];
    if(std::find(a.adjacent.begin(),a.adjacent.end(),second)==a.adjacent.end() ||
       dot(a.normal,b.normal)<=0)return none;
    const size_t u=(axis+1)%3,v=(axis+2)%3;
    const auto h=.5*std::min(region.max[u]-region.min[u],region.max[v]-region.min[v]);
    Box segment{p,p};segment.min[axis]-=h;segment.max[axis]+=h;
    std::vector<size_t> list;candidates(0,segment,list);
    size_t hit=none;
    V direction{};direction[axis]=1;
    for(size_t i:list) {
      query();const auto& t=triangles[i];
      const auto e=sub(t.p[1],t.p[0]),f=sub(t.p[2],t.p[0]),r=cross(direction,f),offset=sub(point(p),t.p[0]);
      const auto det=dot(e,r);
      if(std::abs(det)<=eps*std::sqrt(dot(e,e)*dot(f,f))) {
        if(std::abs(dot(offset,t.normal))<=eps*std::sqrt(dot(offset,offset)))return none;
        continue;
      }
      const auto q=cross(offset,e);
      const auto s=dot(offset,r)/det,w=dot(direction,q)/det,d=dot(f,q)/det;
      if(s< -eps || w< -eps || s+w>1+eps || std::abs(d)>h)continue;
      if(hit!=none || s<=eps || w<=eps || s+w>=1-eps || std::abs(d)>=h ||
         sign*t.normal[axis]<=0 || dot(a.normal,t.normal)<=0 || dot(b.normal,t.normal)<=0)return none;
      hit=i;
    }
    return hit;
  }
  std::array<double,3> normalAt(const std::array<double,3>& p,const Box& region,
                                size_t axis,int sign,PatchProjection projection) {
    long double best=std::numeric_limits<long double>::infinity();size_t found=none,ambiguous=none,tied=0;
    nearest(0,point(p),best,found,ambiguous,tied);
    if(found==none || !std::isfinite(best))stop(GeometryStatus::Unresolved,GeometryDiagnosticCode::AmbiguousClassification,"No finite owner-specific CAD boundary normal.",{},region);
    if(ambiguous!=none && tied==2 && projection==PatchProjection::OpenBath) {
      const auto hit=seamHit(p,region,axis,sign,found,ambiguous);
      if(hit!=none){found=hit;ambiguous=none;}
    }
    if(ambiguous!=none)stop(GeometryStatus::Unresolved,GeometryDiagnosticCode::AmbiguousClassification,"Nearest owner-specific CAD boundary normal is ambiguous at a physical edge/corner.",{found,ambiguous},region);
    const auto& n=triangles[found].normal;return {static_cast<double>(n[0]),static_cast<double>(n[1]),static_cast<double>(n[2])};
  }
  long double planarCoverage(const Box& patch,size_t axis,double plane) {
    Box search=patch;search.min[axis]=search.max[axis]=plane;
    std::vector<size_t> list;candidates(0,search,list);
    const size_t u=(axis+1)%3,v=(axis+2)%3;long double total=0;
    for(size_t id:list) {
      query();const auto& tri=triangles[id];
      if(tri.p[0][axis]!=plane || tri.p[1][axis]!=plane || tri.p[2][axis]!=plane)continue;
      std::vector<V> polygon(tri.p.begin(),tri.p.end());
      for(size_t tangent:{u,v})for(int side:{0,1}) {
        const long double limit=side==0?patch.min[tangent]:patch.max[tangent];std::vector<V> clipped;
        for(size_t p=0;p<polygon.size();++p) {
          const auto& a=polygon[p];const auto& b=polygon[(p+1)%polygon.size()];
          const bool ia=side==0?a[tangent]>=limit:a[tangent]<=limit,ib=side==0?b[tangent]>=limit:b[tangent]<=limit;
          if(ia)clipped.push_back(a);
          if(ia!=ib){const long double fraction=(limit-a[tangent])/(b[tangent]-a[tangent]);V point{};for(size_t d=0;d<3;++d)point[d]=a[d]+fraction*(b[d]-a[d]);clipped.push_back(point);}
        }
        polygon=std::move(clipped);
      }
      long double twice=0;
      for(size_t p=0;p<polygon.size();++p){const auto& a=polygon[p];const auto& b=polygon[(p+1)%polygon.size()];
        twice+=(a[u]-patch.min[u])*(b[v]-patch.min[v])-(b[u]-patch.min[u])*(a[v]-patch.min[v]);}
      total+=std::abs(twice)*0.5;
    }
    return total;
  }
  bool rayBox(const V& origin,const V& direction,const Box& box)const {
    long double lo=0,hi=std::numeric_limits<long double>::infinity();
    for(size_t d=0;d<3;++d){long double a=(box.min[d]-origin[d])/direction[d],b=(box.max[d]-origin[d])/direction[d];if(a>b)std::swap(a,b);lo=std::max(lo,a);hi=std::min(hi,b);if(lo>hi)return false;}
    return true;
  }
  void ray(size_t nodeId,const V& origin,const V& direction,int& winding,bool& ambiguous) {
    checkpoint();const auto& node=tree[nodeId];if(!rayBox(origin,direction,node.bounds))return;
    if(node.left!=none){ray(node.left,origin,direction,winding,ambiguous);ray(node.right,origin,direction,winding,ambiguous);return;}
    for(size_t i=node.begin;i<node.end;++i) {
      const auto& t=triangles[order[i]];if(!rayBox(origin,direction,t.bounds))continue;query();
      const auto e=sub(t.p[1],t.p[0]),f=sub(t.p[2],t.p[0]),p=cross(direction,f),offset=sub(origin,t.p[0]);
      const long double determinant=dot(e,p);
      const long double scale=std::sqrt(dot(e,e)*dot(f,f)*dot(direction,direction));
      if(std::abs(determinant)<=eps*scale)continue;
      const auto q=cross(offset,e);
      const long double u=dot(offset,p)/determinant,v=dot(direction,q)/determinant,distance=dot(f,q)/determinant;
      if(u< -eps || v< -eps || u+v>1+eps || distance<0)continue;
      if(u<=eps || v<=eps || 1-u-v<=eps || distance<=eps*std::sqrt(dot(offset,offset)+dot(e,e)+dot(f,f))) {ambiguous=true;continue;}
      winding+=determinant<0?1:-1;
    }
  }
  uint8_t inside(const std::array<double,3>& position) {
    // No point jitter: ambiguous edge/vertex rays try another direction while
    // preserving the requested physical position. Two valid casts must agree.
    const std::array<V,7> directions{V{1,0.3713906763541037L,0.6947465906068658L},V{0.219438L,1,0.597813L},
      V{0.751239L,0.321781L,1},V{-1,0.467139L,0.891731L},V{0.413789L,-1,0.671329L},V{0.531719L,0.819317L,-1},V{1,0.1415926535897932L,0.7182818284590452L}};
    int classification=-1,valid=0;
    for(const auto& direction:directions) {
      int winding=0;bool ambiguous=false;ray(0,point(position),direction,winding,ambiguous);
      if(ambiguous)continue;
      if(winding<0 || winding>1)stop(GeometryStatus::Invalid,GeometryDiagnosticCode::InconsistentOrientation,"Signed winding is not a single oriented solid (overlap or inverted shell).");
      if(classification!=-1 && classification!=winding)stop(GeometryStatus::Unresolved,GeometryDiagnosticCode::AmbiguousClassification,"Independent rays disagree at a physical cell centre.");
      classification=winding;if(++valid==2)return static_cast<uint8_t>(classification);
    }
    stop(GeometryStatus::Unresolved,GeometryDiagnosticCode::AmbiguousClassification,"Physical cell centre lies on or ambiguously near the triangle surface.");
  }
};

TriangleMesh conformEdges(Geometry& g,const TriangleMesh& input) {
  if(input.positions.empty() || input.positions.size()%9!=0)
    stop(GeometryStatus::Invalid,GeometryDiagnosticCode::InvalidTriangle,"Triangle soup must contain complete nonempty triangles.");
  const size_t nt=input.positions.size()/9;
  if(nt>g.limits.maxTriangles)stop(GeometryStatus::BudgetExceeded,GeometryDiagnosticCode::UnsupportedComplexity,"Triangle count exceeds normalization budget.");
  std::map<std::array<float,3>,size_t> unique;
  std::vector<V> points;std::vector<size_t> ids(input.positions.size()/3);
  for(size_t v=0;v<ids.size();++v) {
    g.checkpoint();std::array<float,3> key{};V p{};
    for(size_t d=0;d<3;++d){const float f=input.positions[v*3+d];if(!std::isfinite(f))stop(GeometryStatus::Invalid,GeometryDiagnosticCode::InvalidTriangle,"Nonfinite triangle vertex.",{v/3});key[d]=f==0?0:f;p[d]=f;}
    const auto [it,inserted]=unique.emplace(key,points.size());if(inserted)points.push_back(p);ids[v]=it->second;
  }
  std::array<std::vector<size_t>,3> sorted;
  for(size_t d=0;d<3;++d){sorted[d].resize(points.size());std::iota(sorted[d].begin(),sorted[d].end(),0);
    std::stable_sort(sorted[d].begin(),sorted[d].end(),[&](size_t a,size_t b){return points[a][d]==points[b][d]?a<b:points[a][d]<points[b][d];});}
  TriangleMesh normalized;normalized.positions.reserve(input.positions.size());
  const auto emit=[&](size_t a,size_t b,size_t c,size_t source) {
    if(g.sourceIds.size()==g.limits.maxTriangles)stop(GeometryStatus::BudgetExceeded,GeometryDiagnosticCode::UnsupportedComplexity,"Conforming triangle subdivision exceeds preparation budget.",{source});
    for(size_t id:{a,b,c})for(long double value:points[id])normalized.positions.push_back(static_cast<float>(value));
    g.sourceIds.push_back(source);
  };
  for(size_t t=0;t<nt;++t) {
    g.checkpoint();std::array<size_t,3> tri{ids[t*3],ids[t*3+1],ids[t*3+2]};
    const V normal=cross(sub(points[tri[1]],points[tri[0]]),sub(points[tri[2]],points[tri[0]]));
    if(dot(normal,normal)==0)stop(GeometryStatus::Invalid,GeometryDiagnosticCode::InvalidTriangle,"Degenerate triangle.",{t});
    std::vector<size_t> polygon;
    for(size_t edge=0;edge<3;++edge) {
      const size_t a=tri[edge],b=tri[(edge+1)%3];const V direction=sub(points[b],points[a]);
      // For each nonconstant coordinate an interior point lies strictly
      // between the endpoints. Query the shortest sorted range, still
      // charging each candidate against the same triangle-query budget.
      auto first=sorted[0].cbegin(),last=sorted[0].cend();
      for(size_t d=0;d<3;++d){
        const auto& order=sorted[d];
        const auto [lo,hi]=std::minmax(points[a][d],points[b][d]);
        const auto less=[&](size_t id,long double x){return points[id][d]<x;};
        const auto greater=[&](long double x,size_t id){return x<points[id][d];};
        const auto begin=lo==hi ? std::lower_bound(order.cbegin(),order.cend(),lo,less)
                                : std::upper_bound(order.cbegin(),order.cend(),lo,greater);
        const auto end=lo==hi ? std::upper_bound(begin,order.cend(),hi,greater)
                              : std::lower_bound(begin,order.cend(),hi,less);
        if(end-begin<last-first){first=begin;last=end;}
      }
      std::vector<std::pair<long double,size_t>> interior;
      for(auto it=first;it!=last;++it) {
        const size_t id=*it;if(id==a || id==b)continue;g.query();
        const V offset=sub(points[id],points[a]),orthogonal=cross(direction,offset);
        if(orthogonal[0]!=0 || orthogonal[1]!=0 || orthogonal[2]!=0)continue; // exact, never a heal tolerance
        const long double s=dot(offset,direction)/dot(direction,direction);
        if(s>0 && s<1)interior.emplace_back(s,id);
      }
      polygon.push_back(a);std::sort(interior.begin(),interior.end());for(const auto& [s,id]:interior){(void)s;polygon.push_back(id);}
    }
    while(polygon.size()>3) {
      bool emitted=false;
      for(size_t v=0;v<polygon.size();++v) {
        const size_t prev=polygon[(v+polygon.size()-1)%polygon.size()],current=polygon[v],next=polygon[(v+1)%polygon.size()];
        if(dot(cross(sub(points[current],points[prev]),sub(points[next],points[current])),normal)<=0)continue;
        bool containsOther=false;
        for(size_t other:polygon)if(other!=prev&&other!=current&&other!=next) {
          g.query();
          const auto& p=points[other];
          if(dot(cross(sub(points[current],points[prev]),sub(p,points[prev])),normal)>=0 &&
             dot(cross(sub(points[next],points[current]),sub(p,points[current])),normal)>=0 &&
             dot(cross(sub(points[prev],points[next]),sub(p,points[next])),normal)>=0){containsOther=true;break;}
        }
        if(containsOther)continue;
        emit(prev,current,next,t);polygon.erase(polygon.begin()+static_cast<std::ptrdiff_t>(v));emitted=true;break;
      }
      if(!emitted)stop(GeometryStatus::Invalid,GeometryDiagnosticCode::InvalidTriangle,"Exact edge conformity produced a degenerate polygon.",{t});
    }
    emit(polygon[0],polygon[1],polygon[2],t);
  }
  return normalized;
}

void originalTriangleIds(const Geometry& g,GeometryDiagnostic& diagnostic) {
  for(size_t& id:diagnostic.triangles)if(id<g.sourceIds.size())id=g.sourceIds[id];
  std::sort(diagnostic.triangles.begin(),diagnostic.triangles.end());
  diagnostic.triangles.erase(std::unique(diagnostic.triangles.begin(),diagnostic.triangles.end()),diagnostic.triangles.end());
}

void validate(Geometry& g,const TriangleMesh& input) {
  if(input.positions.empty() || input.positions.size()%9!=0)
    stop(GeometryStatus::Invalid,GeometryDiagnosticCode::InvalidTriangle,"Triangle soup must contain complete nonempty triangles.");
  const size_t count=input.positions.size()/9;
  if(count>g.limits.maxTriangles)stop(GeometryStatus::BudgetExceeded,GeometryDiagnosticCode::UnsupportedComplexity,"Triangle count exceeds preparation budget.");
  std::map<std::array<float,3>,size_t> weld;
  struct Use{size_t triangle,edge;bool forward;};
  std::map<std::pair<size_t,size_t>,std::vector<Use>> edges;
  g.triangles.reserve(count);
  for(size_t id=0;id<count;++id) {
    g.checkpoint();Triangle t;
    for(size_t v=0;v<3;++v) {
      std::array<float,3> key{};
      for(size_t d=0;d<3;++d){const float value=input.positions[id*9+v*3+d];if(!std::isfinite(value))stop(GeometryStatus::Invalid,GeometryDiagnosticCode::InvalidTriangle,"Nonfinite triangle vertex.",{id});key[d]=value==0?0:value;t.p[v][d]=value;}
      const auto [it,inserted]=weld.emplace(key,g.vertices.size());
      if(inserted){g.vertices.push_back(t.p[v]);g.vertexTriangles.emplace_back();}
      t.v[v]=it->second;g.vertexTriangles[t.v[v]].push_back(id);
    }
    const auto normal=cross(sub(t.p[1],t.p[0]),sub(t.p[2],t.p[0]));
    if(dot(normal,normal)==0 || t.v[0]==t.v[1] || t.v[1]==t.v[2] || t.v[0]==t.v[2])
      stop(GeometryStatus::Invalid,GeometryDiagnosticCode::InvalidTriangle,"Degenerate triangle.",{id});
    const long double magnitude=std::sqrt(dot(normal,normal));for(size_t d=0;d<3;++d)t.normal[d]=normal[d]/magnitude;
    for(size_t d=0;d<3;++d){t.bounds.min[d]=static_cast<double>(std::min({t.p[0][d],t.p[1][d],t.p[2][d]}));t.bounds.max[d]=static_cast<double>(std::max({t.p[0][d],t.p[1][d],t.p[2][d]}));}
    g.domain=id==0?t.bounds:uniteBox(g.domain,t.bounds);
    for(size_t edge=0;edge<3;++edge) {
      const size_t a=t.v[edge],b=t.v[(edge+1)%3];
      auto& uses=edges[{std::min(a,b),std::max(a,b)}];uses.push_back({id,edge,a<b});
      if(uses.size()>2)stop(GeometryStatus::Invalid,GeometryDiagnosticCode::OpenOrNonmanifold,"An edge has more than two incident triangles.",{uses.front().triangle,id});
    }
    g.triangles.push_back(t);
  }
  for(const auto& [edge,uses]:edges) {
    (void)edge;g.checkpoint();
    if(uses.size()!=2)stop(GeometryStatus::Invalid,GeometryDiagnosticCode::OpenOrNonmanifold,"An open edge has no paired triangle.",{uses.front().triangle});
    if(uses[0].forward==uses[1].forward)stop(GeometryStatus::Invalid,GeometryDiagnosticCode::InconsistentOrientation,"Paired edge triangles have inconsistent orientation.",{uses[0].triangle,uses[1].triangle});
    g.triangles[uses[0].triangle].adjacent[uses[0].edge]=uses[1].triangle;
    g.triangles[uses[1].triangle].adjacent[uses[1].edge]=uses[0].triangle;
  }
  for(size_t vertex=0;vertex<g.vertices.size();++vertex) {
    g.checkpoint();const auto& incident=g.vertexTriangles[vertex];std::set<size_t> visited;std::vector<size_t> stack{incident.front()};
    while(!stack.empty()){const size_t t=stack.back();stack.pop_back();if(!visited.insert(t).second)continue;
      for(size_t e=0;e<3;++e)if(g.triangles[t].v[e]==vertex || g.triangles[t].v[(e+1)%3]==vertex)stack.push_back(g.triangles[t].adjacent[e]);}
    if(visited.size()!=incident.size())stop(GeometryStatus::Invalid,GeometryDiagnosticCode::OpenOrNonmanifold,"Vertex has disconnected surface fans.",incident);
  }
  const V origin=point(g.domain.min);
  for(size_t id=0;id<count;++id)if(g.triangles[id].shell==none) {
    const size_t shell=g.shellVolume.size();g.shellVolume.push_back(0);std::vector<size_t> stack{id};
    while(!stack.empty()) {
      g.checkpoint();const size_t t=stack.back();stack.pop_back();if(g.triangles[t].shell!=none)continue;g.triangles[t].shell=shell;
      const auto& p=g.triangles[t].p;g.shellVolume[shell]+=dot(sub(p[0],origin),cross(sub(p[1],origin),sub(p[2],origin)))/6;
      for(size_t next:g.triangles[t].adjacent)stack.push_back(next);
    }
    if(g.shellVolume[shell]==0)stop(GeometryStatus::Invalid,GeometryDiagnosticCode::InconsistentOrientation,"Closed shell has zero signed volume.",{id});
  }
  if(std::none_of(g.shellVolume.begin(),g.shellVolume.end(),[](long double volume){return volume>0;}))
    stop(GeometryStatus::Invalid,GeometryDiagnosticCode::InconsistentOrientation,"No outward-oriented solid shell.");
  g.order.resize(count);std::iota(g.order.begin(),g.order.end(),0);g.build(0,count);
  // Reject intersections beyond the permitted shared vertex/edge. Extended
  // precision and conservative tolerance checks are not an exact CAD kernel.
  for(size_t id=0;id<count;++id) {
    std::vector<size_t> list;g.candidates(0,g.triangles[id].bounds,list);
    for(size_t other:list)if(other>id) {
      g.query();
      if(incidentOverlap(g.triangles[id],g.triangles[other]))
        stop(GeometryStatus::Invalid,GeometryDiagnosticCode::SelfIntersection,"Surface triangles intersect beyond their permitted shared edge/vertex.",{id,other});
    }
  }
}

void inspectSurfaceCell(Geometry& g,const Box& box,const std::vector<size_t>& list) {
  if(list.empty())return;
  // Opposite sheets exactly on opposite boundaries already represent a full
  // resolved wall/cavity cell; no surface cuts its interior. Global component,
  // cavity, conforming-boundary Euler and physical-contact tests still apply.
  if(g.boundaryOnly(box,list))return;
  std::set<size_t> remaining(list.begin(),list.end());size_t components=0;
  while(!remaining.empty()) {
    ++components;std::vector<size_t> stack{*remaining.begin()};std::vector<size_t> component;
    while(!stack.empty()) {
      const size_t id=stack.back();stack.pop_back();if(!remaining.erase(id))continue;component.push_back(id);
      const auto& t=g.triangles[id];
      for(size_t edge=0;edge<3;++edge)if(remaining.contains(t.adjacent[edge]) && edgeBox(t.p[edge],t.p[(edge+1)%3],box))stack.push_back(t.adjacent[edge]);
    }
    bool entirelyInside=true;
    for(size_t id:component)for(const auto& vertex:g.triangles[id].p)for(size_t d=0;d<3;++d)
      entirelyInside=entirelyInside && vertex[d]>box.min[d] && vertex[d]<box.max[d];
    if(entirelyInside)stop(GeometryStatus::Unresolved,GeometryDiagnosticCode::EnclosedSubcellSurface,"A closed/subcell surface component fits entirely inside a minimum-resolution leaf.",component,box);
    if(components>1)stop(GeometryStatus::Unresolved,GeometryDiagnosticCode::MultipleSurfaceSheets,"Disconnected surface sheets intersect one minimum-resolution leaf; refine to resolve the wall or gap.",list,box);
  }
}

int64_t boundaryEuler(Geometry& geometry,const conduction::adaptive::Mesh& mesh,
                      const std::vector<size_t>& faces,size_t& edgeVisits) {
  // Exact dyadic boundary CW complex. A global finest-grid raster is unnecessary:
  // split rectangle edges at collinear rectangle vertices, including hanging
  // coarse/fine vertices, then count the conforming V-E+F characteristic.
  using Vertex=std::array<uint32_t,3>;
  struct Rectangle{std::array<Vertex,4> corner;};
  std::vector<Rectangle> rectangles;rectangles.reserve(faces.size());std::set<Vertex> vertices;
  const auto latticeBounds=[&](size_t cell) {
    const auto& c=mesh.cells[cell];if(c.level>20)stop(GeometryStatus::Invalid,GeometryDiagnosticCode::LostTopology,"Unsupported dyadic topology level.");
    const uint32_t span=1U<<(20-c.level);std::array<Vertex,2> bounds{};
    for(size_t d=0;d<3;++d){bounds[0][d]=c.coordinate[d]*span;bounds[1][d]=bounds[0][d]+span;}return bounds;
  };
  for(size_t f:faces) {
    geometry.checkpoint();const auto& face=mesh.faces[f];const auto a=latticeBounds(face.a);
    const auto b=face.b<0?a:latticeBounds(static_cast<size_t>(face.b));const size_t axis=face.axis,u=(axis+1)%3,v=(axis+2)%3;
    const uint32_t plane=face.direction<0?a[0][axis]:a[1][axis];
    Vertex lo{},hi{};for(size_t d=0;d<3;++d){lo[d]=std::max(a[0][d],b[0][d]);hi[d]=std::min(a[1][d],b[1][d]);}
    Rectangle rectangle;
    for(size_t corner=0;corner<4;++corner){auto& p=rectangle.corner[corner];p[axis]=plane;p[u]=(corner==1||corner==2)?hi[u]:lo[u];p[v]=corner>=2?hi[v]:lo[v];vertices.insert(p);}
    rectangles.push_back(rectangle);
  }
  using Line=std::tuple<size_t,uint32_t,uint32_t>;
  std::map<Line,std::vector<uint32_t>> lines;
  for(const auto& vertex:vertices)for(size_t axis=0;axis<3;++axis)
    lines[{axis,vertex[(axis+1)%3],vertex[(axis+2)%3]}].push_back(vertex[axis]);
  for(auto& [line,points]:lines){(void)line;std::sort(points.begin(),points.end());points.erase(std::unique(points.begin(),points.end()),points.end());}
  std::map<std::pair<Vertex,Vertex>,uint8_t> edges;
  for(const auto& rectangle:rectangles)for(size_t side=0;side<4;++side) {
    geometry.checkpoint();Vertex a=rectangle.corner[side],b=rectangle.corner[(side+1)%4];size_t axis=0;
    while(axis<3 && a[axis]==b[axis])++axis;
    if(axis==3)stop(GeometryStatus::Unresolved,GeometryDiagnosticCode::LostTopology,"Collapsed whole-cell boundary topology edge.");
    if(a[axis]>b[axis])std::swap(a,b);
    const auto& points=lines.at({axis,a[(axis+1)%3],a[(axis+2)%3]});
    auto it=std::lower_bound(points.begin(),points.end(),a[axis]);Vertex previous=a;
    for(++it;it!=points.end() && *it<=b[axis];++it) {
      if(edgeVisits==geometry.limits.maxTopologyEdges)stop(GeometryStatus::BudgetExceeded,GeometryDiagnosticCode::UnsupportedComplexity,"Whole-cell topology edge budget exhausted.");
      ++edgeVisits;Vertex next=a;next[axis]=*it;
      auto& count=edges[{previous,next}];if(++count>2)stop(GeometryStatus::Unresolved,GeometryDiagnosticCode::LostTopology,"Whole-cell surface has a nonmanifold edge; refine the touching feature.");
      previous=next;
    }
  }
  for(const auto& [edge,count]:edges){(void)edge;if(count!=2)stop(GeometryStatus::Unresolved,GeometryDiagnosticCode::LostTopology,"Whole-cell boundary is not a closed conforming surface.");}
  return static_cast<int64_t>(vertices.size())-static_cast<int64_t>(edges.size())+static_cast<int64_t>(rectangles.size());
}

GeometryPreparation prepare(const std::vector<std::pair<std::string,const TriangleMesh*>>& inputs,const AdaptiveDiscretizationPolicy& policy,
    const std::vector<conduction::adaptive::RefinementRegion>& regions,const std::function<bool()>& cancelled,
    GeometryPreparationLimits limits,PatchProjection projection=PatchProjection::NearestOnly) {
  if(!limits.maxTriangles || !limits.maxSolids || !limits.maxTriangleQueries ||
      inputs.empty() || inputs.size()>limits.maxSolids || inputs.size()>std::numeric_limits<uint32_t>::max() || regions.size()>limits.maxPhysicalRegions)
    stop(GeometryStatus::BudgetExceeded,GeometryDiagnosticCode::UnsupportedComplexity,"Invalid/exceeded geometry preparation resource limit.");
  DiscretizationSpec spec;spec.mode=DiscretizationMode::Adaptive;spec.adaptive=policy;
  if(const auto error=validateDiscretization(spec))
    throw Abort{GeometryStatus::Invalid,{GeometryDiagnosticCode::InvalidPolicy,*error,{},{},{}}};
  size_t totalQueries=0,totalTriangles=0,totalNormalized=0;
  std::set<std::string> ids;
  std::vector<Geometry> bodies;bodies.reserve(inputs.size());
  Box domain;
  for(const auto& [id,input]:inputs) {
    if(id.empty() || !ids.insert(id).second)stop(GeometryStatus::Invalid,GeometryDiagnosticCode::InvalidTriangle,"Solid identities must be nonempty and unique.");
    if(input->positions.size()/9>limits.maxTriangles-totalTriangles)
      stop(GeometryStatus::BudgetExceeded,GeometryDiagnosticCode::UnsupportedComplexity,"Combined solid triangle count exceeds preparation budget.");
    totalTriangles+=input->positions.size()/9;
    Geometry g;g.limits=limits;g.cancelled=cancelled;g.sharedQueries=&totalQueries;g.checkpoint();
    TriangleMesh normalized;
    try {normalized=conformEdges(g,*input);}catch(Abort& aborted){aborted.diagnostic.solidId=id;throw;}
    if(g.sourceIds.size()>limits.maxTriangles-totalNormalized)
      stop(GeometryStatus::BudgetExceeded,GeometryDiagnosticCode::UnsupportedComplexity,"Combined normalized triangle count exceeds preparation budget.");
    totalNormalized+=g.sourceIds.size();
    try {validate(g,normalized);}catch(Abort& aborted){originalTriangleIds(g,aborted.diagnostic);aborted.diagnostic.solidId=id;throw;}
    domain=bodies.empty()?g.domain:uniteBox(domain,g.domain);
    bodies.push_back(std::move(g));
  }
  for(size_t a=0;a<bodies.size();++a)for(size_t b=0;b<a;++b) {
    bodies[a].checkpoint();bool positive=true;
    for(size_t d=0;d<3;++d)positive=positive &&
      std::min(bodies[a].domain.max[d],bodies[b].domain.max[d])>std::max(bodies[a].domain.min[d],bodies[b].domain.min[d]);
    if(positive)throw Abort{GeometryStatus::Unresolved,{GeometryDiagnosticCode::BodyBoundsOverlap,
      "Body AABBs have overlapping interiors; this adapter cannot certify interlocking geometry or absence of interference.",
      {},uniteBox(bodies[a].domain,bodies[b].domain),inputs[a].first}};
  }
  const Box cadBounds=domain;
  // A cubic dyadic envelope avoids aspect-ratio inheritance from a thin plate.
  // Anchor to authored plate coordinates, not the arbitrary world origin. A
  // downward snap can conservatively add padding when f32 CAD lies just below
  // a requested lattice coordinate; it never moves or clips that geometry.
  long double required=0;
  for(size_t d=0;d<3;++d) {
    const long double anchor=bodies.front().domain.min[d],h=policy.minCellSize;
    const long double steps=std::floor((static_cast<long double>(cadBounds.min[d])-anchor)/h);
    domain.min[d]=static_cast<double>(anchor+steps*h);
    if(domain.min[d]>cadBounds.min[d])domain.min[d]=std::nextafter(domain.min[d],-std::numeric_limits<double>::infinity());
    required=std::max(required,static_cast<long double>(cadBounds.max[d])-domain.min[d]);
  }
  double span=policy.minCellSize;
  while(static_cast<long double>(span)<required && std::isfinite(span))span=std::ldexp(span,1);
  if(!std::isfinite(span))stop(GeometryStatus::Invalid,GeometryDiagnosticCode::InvalidPolicy,"Padded cubic domain is not representable.");
  for(size_t d=0;d<3;++d) {
    domain.max[d]=domain.min[d]+span;
    if(!std::isfinite(domain.max[d]) || !(domain.max[d]>domain.min[d]) || domain.max[d]<cadBounds.max[d])
      stop(GeometryStatus::Invalid,GeometryDiagnosticCode::InvalidPolicy,"Padded domain cannot contain the authored geometry at these coordinates.");
  }
  conduction::adaptive::MeshPolicy meshPolicy;
  meshPolicy.domain=domain;meshPolicy.maxCellSize=policy.maxCellSize;meshPolicy.minCellSize=policy.minCellSize;
  meshPolicy.maxCells=policy.maxCells;meshPolicy.regions=regions;
  meshPolicy.refinementTarget=[&](const Box& box)->std::optional<double>{
    for(auto& body:bodies)if(overlaps(body.domain,box)) {
      const auto intersections=body.intersections(box);
      if(!intersections.empty() && !body.boundaryOnly(box,intersections))return policy.minCellSize;
    }
    return std::nullopt;
  };
  const auto built=conduction::adaptive::buildMesh(meshPolicy,cancelled);
  if(!built.ok()) {
    if(built.status==conduction::adaptive::BuildStatus::Cancelled)
      stop(GeometryStatus::Cancelled,GeometryDiagnosticCode::MeshBudget,"Adaptive geometry partition cancelled.");
    const auto status=built.status==conduction::adaptive::BuildStatus::BudgetExceeded?GeometryStatus::BudgetExceeded:
      built.status==conduction::adaptive::BuildStatus::AllocationFailed?GeometryStatus::AllocationFailed:GeometryStatus::Invalid;
    throw Abort{status,{GeometryDiagnosticCode::MeshBudget,built.message,{},{},{}}};
  }
  GeometryPreparation out;out.partition=built.mesh;out.cadBounds=cadBounds;out.solid.resize(out.partition.cells.size());out.owner.assign(out.partition.cells.size(),0);
  for(size_t b=0;b<bodies.size();++b){out.ownerIds.push_back(inputs[b].first);out.surfaceComponents+=bodies[b].shellVolume.size();out.normalizedTriangles+=bodies[b].triangles.size();}
  for(size_t c=0;c<out.partition.cells.size();++c) {
    bodies.front().checkpoint();const auto& box=out.partition.cells[c].bounds;bool surface=false;
    std::array<double,3> center{};for(size_t d=0;d<3;++d)center[d]=box.min[d]+(box.max[d]-box.min[d])*0.5;
    for(size_t b=0;b<bodies.size();++b) {
      auto& body=bodies[b];if(!overlaps(body.domain,box))continue;
      try {
        const auto hit=body.intersections(box);
        if(!hit.empty()){surface=true;inspectSurfaceCell(body,box,hit);}
        if(body.inside(center)) {
          if(out.owner[c])stop(GeometryStatus::Invalid,GeometryDiagnosticCode::BodyBoundsOverlap,"More than one physical solid owns a cell centre.");
          out.owner[c]=static_cast<uint32_t>(b+1);out.solid[c]=1;
        }
      } catch(Abort& aborted){originalTriangleIds(body,aborted.diagnostic);aborted.diagnostic.solidId=inputs[b].first;throw;}
    }
    if(surface)++out.surfaceCells;
    out.solidCells+=out.solid[c];
  }
  if(!out.solidCells)stop(GeometryStatus::Unresolved,GeometryDiagnosticCode::EmptySolid,"No active whole cells remain; geometry is below the requested resolution.");
  std::vector<std::vector<size_t>> adjacency(out.solid.size());std::vector<bool> exterior(out.solid.size(),false);
  for(const auto& face:out.partition.faces) {
    bodies.front().checkpoint();if(face.b<0)exterior[face.a]=true;
    else {
      const auto b=static_cast<size_t>(face.b);adjacency[face.a].push_back(b);adjacency[b].push_back(face.a);
      if(out.owner[face.a] && out.owner[b] && out.owner[face.a]!=out.owner[b]) {
        const auto& aBody=bodies[out.owner[face.a]-1].domain;
        const auto& bBody=bodies[out.owner[b]-1].domain;
        const double contactPlane=aBody.max[face.axis];
        const double ulp=std::abs(std::nextafter(contactPlane,std::numeric_limits<double>::infinity())-contactPlane);
        const float cadPlane=static_cast<float>(contactPlane);
        const double cadUlp=std::abs(static_cast<double>(std::nextafter(cadPlane,std::numeric_limits<float>::infinity()))-cadPlane);
        // Permit f32-authored plane quantization, capped at eight f32 epsilons
        // of the finest requested length. A large world offset cannot create a
        // large tolerance, and distinct physical body bounds must STILL coincide.
        const double quantization=std::min(cadUlp,8*std::numeric_limits<float>::epsilon()*policy.minCellSize);
        const double tolerance=32*std::max(ulp,std::numeric_limits<double>::epsilon()*span)+quantization;
        if(contactPlane!=bBody.min[face.axis] || std::abs(face.center[face.axis]-contactPlane)>tolerance)
          throw Abort{GeometryStatus::Unresolved,{GeometryDiagnosticCode::UnresolvedContact,
            "Cross-body whole-cell adjacency does not coincide with a shared physical contact plane; refine instead of bridging a gap.",
            {},face.bounds,out.ownerIds[out.owner[face.a]-1]}};
        // A shared bounding-box plane is not a finite physical contact: a
        // pyramid tip can touch it at one point while its whole-cell leaf has
        // a positive face area. BOTH owners must actually cover this rectangle
        // with coplanar CAD triangles. Partial cut contacts remain unqualified.
        long double areaRoundoff=64*std::numeric_limits<double>::epsilon()*face.area;
        for(size_t d=0;d<3;++d)if(d!=face.axis) {
          double coordinateUlp=0;
          for(double value:{face.bounds.min[d],face.bounds.max[d]}) {
            const float f=static_cast<float>(value);
            coordinateUlp=std::max(coordinateUlp,std::abs(static_cast<double>(std::nextafter(f,std::numeric_limits<float>::infinity()))-f));
          }
          const double capped=std::min(coordinateUlp,8*std::numeric_limits<float>::epsilon()*policy.minCellSize);
          const size_t other=3-face.axis-d;
          areaRoundoff+=2*static_cast<long double>(capped)*(face.bounds.max[other]-face.bounds.min[other]);
        }
        for(uint32_t owner:{out.owner[face.a],out.owner[b]}) {
          const long double covered=bodies[owner-1].planarCoverage(face.bounds,face.axis,contactPlane);
          if(std::abs(covered-face.area)>areaRoundoff)
            throw Abort{GeometryStatus::Unresolved,{GeometryDiagnosticCode::UnresolvedContact,
              "Owner CAD surfaces do not cover the shared planar contact patch; point/edge contacts and partial cut contacts cannot become finite-area whole-cell interfaces.",
              {},face.bounds,out.ownerIds[owner-1]}};
        }
      }
    }
  }
  std::vector<bool> visited(out.solid.size(),false);
  for(size_t start=0;start<out.solid.size();++start)if(!visited[start]) {
    std::vector<size_t> stack{start};bool outside=false;const uint8_t solid=out.solid[start];
    while(!stack.empty()){bodies.front().checkpoint();const size_t c=stack.back();stack.pop_back();if(visited[c])continue;visited[c]=true;outside=outside||exterior[c];for(size_t next:adjacency[c])if(!visited[next] && out.solid[next]==solid)stack.push_back(next);}
    if(solid)++out.solidComponents;else if(!outside)++out.enclosedVoidComponents;
  }
  std::vector<size_t> ownerComponents(bodies.size(),0);
  std::fill(visited.begin(),visited.end(),false);
  for(size_t start=0;start<out.owner.size();++start)if(out.owner[start] && !visited[start]) {
    const uint32_t owner=out.owner[start];++ownerComponents[owner-1];std::vector<size_t> stack{start};
    while(!stack.empty()) {bodies.front().checkpoint();const size_t c=stack.back();stack.pop_back();if(visited[c])continue;visited[c]=true;
      for(size_t next:adjacency[c])if(!visited[next] && out.owner[next]==owner)stack.push_back(next);}
  }
  size_t expectedVoids=0;
  for(size_t b=0;b<bodies.size();++b) {
    const size_t expectedSolids=static_cast<size_t>(std::count_if(bodies[b].shellVolume.begin(),bodies[b].shellVolume.end(),[](long double v){return v>0;}));
    expectedVoids+=bodies[b].shellVolume.size()-expectedSolids;
    if(ownerComponents[b]!=expectedSolids) {
      try {stop(GeometryStatus::Unresolved,GeometryDiagnosticCode::LostTopology,"A body's whole-cell components disagree with its oriented shells; refine instead of erasing/bridging a feature.");}
      catch(Abort& aborted){aborted.diagnostic.solidId=inputs[b].first;throw;}
    }
  }
  if(out.enclosedVoidComponents!=expectedVoids)
    stop(GeometryStatus::Unresolved,GeometryDiagnosticCode::LostTopology,"Whole-cell enclosed cavity count disagrees with the oriented shells.");
  std::vector<std::vector<size_t>> ownerBoundary(bodies.size());size_t topologyFaces=0,topologyEdges=0;
  for(size_t f=0;f<out.partition.faces.size();++f) {
    bodies.front().checkpoint();const auto& face=out.partition.faces[f];const uint32_t a=out.owner[face.a],b=face.b<0?0:out.owner[static_cast<size_t>(face.b)];
    if(a==b)continue;
    for(uint32_t owner:{a,b})if(owner) {
      if(topologyFaces==limits.maxTopologyFaces)stop(GeometryStatus::BudgetExceeded,GeometryDiagnosticCode::UnsupportedComplexity,"Whole-cell topology face budget exhausted.");
      ++topologyFaces;ownerBoundary[owner-1].push_back(f);
    }
  }
  for(size_t owner=0;owner<bodies.size();++owner) {
    auto& geometry=bodies[owner];
    try {
      const int64_t euler=boundaryEuler(geometry,out.partition,ownerBoundary[owner],topologyEdges);
      const int64_t cadEuler=static_cast<int64_t>(geometry.vertices.size())-static_cast<int64_t>(geometry.triangles.size()/2);
      if(euler!=cadEuler)stop(GeometryStatus::Unresolved,GeometryDiagnosticCode::LostTopology,"Whole-cell boundary Euler characteristic disagrees with CAD; an unresolved through-hole/handle or spurious connection changed topology.");
      out.ownerEulerCharacteristic.push_back(euler);
    }catch(Abort& aborted){aborted.diagnostic.solidId=out.ownerIds[owner];throw;}
  }
  out.boundaryNormal.resize(out.partition.faces.size());
  for(size_t f=0;f<out.partition.faces.size();++f) {
    bodies.front().checkpoint();const auto& face=out.partition.faces[f];
    const uint32_t a=out.owner[face.a],b=face.b<0?0:out.owner[static_cast<size_t>(face.b)];
    if((a==0)==(b==0))continue; // material contacts are physical pairings, not coolant surfaces
    const uint32_t owner=a?a:b;
    try {out.boundaryNormal[f]=bodies[owner-1].normalAt(face.center,face.bounds,face.axis,a?face.direction:-face.direction,projection);}
    catch(Abort& aborted){originalTriangleIds(bodies[owner-1],aborted.diagnostic);aborted.diagnostic.solidId=out.ownerIds[owner-1];throw;}
  }
  bodies.front().checkpoint();out.triangleQueries=totalQueries;out.status=GeometryStatus::Complete;return out;
}
} // namespace

GeometryPreparation prepareAdaptiveGeometry(const TriangleMesh& mesh,const AdaptiveDiscretizationPolicy& policy,
    const std::vector<conduction::adaptive::RefinementRegion>& regions,const std::function<bool()>& cancelled,
    GeometryPreparationLimits limits) {
  try{return prepare({{"plate",&mesh}},policy,regions,cancelled,limits);}
  catch(const Abort& aborted){GeometryPreparation out;out.status=aborted.status;out.diagnostics.push_back(aborted.diagnostic);return out;}
  catch(const std::bad_alloc&){GeometryPreparation out;out.status=GeometryStatus::AllocationFailed;return out;}
  catch(const std::length_error&){GeometryPreparation out;out.status=GeometryStatus::AllocationFailed;return out;}
}

GeometryPreparation prepareAdaptiveGeometry(const std::vector<GeometrySolid>& solids,const AdaptiveDiscretizationPolicy& policy,
    const std::vector<conduction::adaptive::RefinementRegion>& regions,const std::function<bool()>& cancelled,
    GeometryPreparationLimits limits) {
  return prepareAdaptiveGeometry(solids,policy,regions,cancelled,limits,PatchProjection::NearestOnly);
}

GeometryPreparation prepareAdaptiveGeometry(const std::vector<GeometrySolid>& solids,const AdaptiveDiscretizationPolicy& policy,
    const std::vector<conduction::adaptive::RefinementRegion>& regions,const std::function<bool()>& cancelled,
    GeometryPreparationLimits limits,PatchProjection projection) {
  try {
    std::vector<std::pair<std::string,const TriangleMesh*>> inputs;inputs.reserve(solids.size());
    for(const auto& solid:solids)inputs.emplace_back(solid.id,&solid.mesh);
    return prepare(inputs,policy,regions,cancelled,limits,projection);
  } catch(const Abort& aborted){GeometryPreparation out;out.status=aborted.status;out.diagnostics.push_back(aborted.diagnostic);return out;}
  catch(const std::bad_alloc&){GeometryPreparation out;out.status=GeometryStatus::AllocationFailed;return out;}
  catch(const std::length_error&){GeometryPreparation out;out.status=GeometryStatus::AllocationFailed;return out;}
}
} // namespace cryo::plate
