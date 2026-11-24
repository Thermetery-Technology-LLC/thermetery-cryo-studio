#include "cryo/plate/adaptive_geometry.hpp"

#include "adaptive_filters.hpp"
#include "double_double.hpp"

#include <algorithm>
#include <array>
#include <atomic>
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
// Every predicate below runs in portable double-double, never long double
// (E17 P2, D-E17-12, docs/design/e17-long-double-audit.md). long double was
// 64-bit x87 on Windows, binary128 on Linux aarch64 and double under MSVC, and
// the tolerances below were scaled by its epsilon, so the same CAD was
// accepted on one platform and refused on another. DoubleDouble is about 106
// bits on every platform and eps is one constant, so every decision is the same
// everywhere; it is not exact arithmetic. The shared-vertex and shared-edge
// excuses in incidentOverlap, which no tolerance can decide for valid CAD at
// small rotations, use exact expansion signs instead (orientation3/2 below).
using Real=detail::DoubleDouble;
using V=std::array<Real,3>;
constexpr size_t none=std::numeric_limits<size_t>::max();
constexpr Real eps{128*Real::relativeError};
V sub(const V& a,const V& b){return {a[0]-b[0],a[1]-b[1],a[2]-b[2]};}
V cross(const V& a,const V& b){return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};}
Real dot(const V& a,const V& b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
V point(const std::array<double,3>& p){return {p[0],p[1],p[2]};}
// Plain-double data of one triangle for the filtered predicates (E17 P5, see
// "Filtered predicates" below). Every field is a fixed IEEE double expression
// of the float vertices, computed once in validate().
using D3=std::array<double,3>;
struct TriangleFilter {
  std::array<D3,3> edge{};  // fl(P[k+1]-P[k]), one rounding per component
  D3 normal{};              // fl of (P1-P0)x(P2-P0) from edge[0] and -edge[2]
  D3 normalPerm{};          // its permanent |e_j||f_k|+|e_k||f_j| from the computed edges
  double normalPermSum{0};
  D3 unit{};                // hi parts of the double-double unit normal Triangle::normal
  double extent{0};         // largest |vertex coordinate|
  double edgeLength{0};     // sum over the edges of ||edge||_1
  bool wellShaped{false};   // kappa = normalPermSum/|N| <= 2^40 is certified
};
struct Triangle {std::array<V,3> p;std::array<size_t,3> v;std::array<size_t,3> adjacent{none,none,none};Box bounds;size_t shell{none};V normal{};TriangleFilter fast{};};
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
  V center{},half{};for(size_t d=0;d<3;++d){half[d]=(static_cast<Real>(box.max[d])-box.min[d])/2;center[d]=box.min[d]+half[d];}
  std::array<V,3> p;for(size_t i=0;i<3;++i)p[i]=sub(t.p[i],center);
  const auto separates=[&](const V& axis) {
    const Real radius=detail::abs(axis[0])*half[0]+detail::abs(axis[1])*half[1]+detail::abs(axis[2])*half[2];
    const Real a=dot(axis,p[0]),b=dot(axis,p[1]),c=dot(axis,p[2]);
    const Real tolerance=eps*std::max({radius,detail::abs(a),detail::abs(b),detail::abs(c)});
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
  Real lo=0,hi=1;
  Real scale=0;
  for(size_t d=0;d<3;++d)scale=std::max({scale,detail::abs(b[d]-a[d]),static_cast<Real>(box.max[d])-box.min[d]});
  const Real tolerance=64*std::numeric_limits<double>::epsilon()*scale;
  for(size_t d=0;d<3;++d) {
    const Real delta=b[d]-a[d];
    if(delta==0){if(a[d]<box.min[d]-tolerance || a[d]>box.max[d]+tolerance)return false;continue;}
    Real u=(box.min[d]-tolerance-a[d])/delta,v=(box.max[d]+tolerance-a[d])/delta;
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
    Real pmin=dot(axis,p[0]),pmax=pmin,qmin=dot(axis,q[0]),qmax=qmin;
    for(size_t i=1;i<3;++i){const auto u=dot(axis,p[i]),v=dot(axis,q[i]);pmin=std::min(pmin,u);pmax=std::max(pmax,u);qmin=std::min(qmin,v);qmax=std::max(qmax,v);}
    const Real tolerance=eps*std::max({detail::abs(pmin),detail::abs(pmax),detail::abs(qmin),detail::abs(qmax)});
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
// Exact signs on the CAD coordinates (E17 P2 review, [F] ruling 21). Every
// Triangle::p component is a float widened to a double-double with lo == 0, so
// .hi is the exact coordinate. A difference of two coordinates is an exact
// two-term expansion and products and sums of expansions are exact
// (detail::Expansion), so these signs are the signs of the true real-number
// determinants: no tolerance, no rounding, the same on every platform.
using Exact=detail::Expansion;
Exact exactDifference(const V& p,const V& q,size_t d){return Exact::difference(p[d].hi,q[d].hi);}
// Sign of (b-a).((c-a)x(d-a)): zero exactly when the four points are coplanar.
int orientation3(const V& a,const V& b,const V& c,const V& d) {
  std::array<Exact,3> x,y,z;
  for(size_t k=0;k<3;++k){x[k]=exactDifference(b,a,k);y[k]=exactDifference(c,a,k);z[k]=exactDifference(d,a,k);}
  const Exact c0=y[1]*z[2]-y[2]*z[1],c1=y[2]*z[0]-y[0]*z[2],c2=y[0]*z[1]-y[1]*z[0];
  return (x[0]*c0+x[1]*c1+x[2]*c2).sign();
}
// Sign of the 2-D orientation of a, b, c projected onto the (u, v) plane.
int orientation2(const V& a,const V& b,const V& c,size_t u,size_t v) {
  return (exactDifference(b,a,u)*exactDifference(c,a,v)-exactDifference(b,a,v)*exactDifference(c,a,u)).sign();
}
// The axis to drop when projecting a triangle onto a coordinate plane: the
// largest component of its normal. That component is at least |n|/sqrt(3), far
// above the double-double rounding of n, so its exact value is nonzero and the
// projected triangle is nondegenerate (its doubled area is that component).
size_t dominantAxis(const V& normal) {
  size_t drop=0;for(size_t d=1;d<3;++d)if(detail::abs(normal[d])>detail::abs(normal[drop]))drop=d;return drop;
}
bool incidentOverlap(const Triangle& a,const Triangle& b) {
  std::vector<size_t> shared;
  for(size_t i=0;i<3;++i)for(size_t j=0;j<3;++j)if(a.v[i]==b.v[j])shared.push_back(i);
  if(shared.empty())return triangleTriangle(a,b);
  if(shared.size()==3)return true;
  const V n=cross(sub(a.p[1],a.p[0]),sub(a.p[2],a.p[0]));
  if(shared.size()==2) {
    // Shared edge PQ, free vertices x (of a) and y (of b), decided exactly. If y
    // is off a's plane (exact orientation nonzero) the planes are distinct and
    // meet in the line PQ, and each triangle meets that line only in its edge
    // PQ, so the triangles meet only in the shared edge: no overlap. If y is
    // exactly in a's plane, the triangles overlap beyond PQ iff x and y lie on
    // the same side of PQ (a fold), which in the plane is the sign of a 2-D
    // orientation in the dominant projection (nondegenerate, see dominantAxis;
    // neither sign is zero because both triangles are nondegenerate).
    size_t x=0,y=0;
    for(size_t i=0;i<3;++i)if(i!=shared[0] && i!=shared[1])x=i;
    for(size_t j=0;j<3;++j)if(b.v[j]!=a.v[shared[0]] && b.v[j]!=a.v[shared[1]])y=j;
    if(orientation3(a.p[0],a.p[1],a.p[2],b.p[y])!=0)return false;
    const size_t drop=dominantAxis(n),u=(drop+1)%3,v=(drop+2)%3;
    const V& p=a.p[shared[0]];const V& q=a.p[shared[1]];
    return orientation2(p,q,a.p[x],u,v)==orientation2(p,q,b.p[y],u,v);
  }
  const auto coplanar=[&]{for(const auto& p:b.p){const auto delta=sub(p,a.p[0]);
    if(detail::abs(dot(n,delta))>eps*detail::sqrt(dot(n,n)*dot(delta,delta)))return false;}return true;}();
  // Two triangles sharing one vertex S must not share any other point. Check each
  // edge against the opposite triangle; noncoplanar plane intersections suffice.
  //
  // An edge SP incident to S is decided exactly, never by its crossing
  // parameter t (E17 P2 review, [F] ruling 21). The old excuse, |t| <= 4 eps or
  // |t-1| <= 4 eps, assumed t evaluated exactly to 0 or 1 at S; t is a ratio of
  // triple products of float differences that need more than 106 bits, and
  // valid CAD at small rotations was refused on every format. Derivation: the
  // line through S and P meets the target's plane, which contains S. If P is
  // off that plane (exact orientation of the target's vertices and P nonzero),
  // the line crosses the plane only at S, so the edge meets the target only at
  // S: excused. If P is exactly in the plane, the edge lies in the plane and
  // overlaps the target beyond S iff the direction SP lies in the target's
  // closed corner at S, between the rays ST1 and ST2: with o12, o1, o2 the
  // exact 2-D orientations of (S,T1,T2), (S,T1,P), (S,T2,P) in the dominant
  // projection, SP is in the corner iff o1*o12 >= 0 and o2*o12 <= 0. A
  // direction along ST1 or ST2 is an overlapping edge and is refused. The edge
  // opposite S never contains S and keeps the barycentric test below.
  const auto inCorner=[&](const Triangle& target,const V& s,const V& p) {
    size_t k=0;while(target.v[k]!=a.v[shared[0]])++k;
    const V& t1=target.p[(k+1)%3];const V& t2=target.p[(k+2)%3];
    const size_t drop=dominantAxis(target.normal),u=(drop+1)%3,v=(drop+2)%3;
    const int o12=orientation2(s,t1,t2,u,v),o1=orientation2(s,t1,p,u,v),o2=orientation2(s,t2,p,u,v);
    return o1*o12>=0 && o2*o12<=0;
  };
  const auto crosses=[&](const Triangle& source,const Triangle& target) {
    const auto e=sub(target.p[1],target.p[0]),f=sub(target.p[2],target.p[0]);
    for(size_t i=0;i<3;++i) {
      const bool commonStart=source.v[i]==a.v[shared[0]],commonEnd=source.v[(i+1)%3]==a.v[shared[0]];
      if(commonStart || commonEnd) {
        const V& s=commonStart?source.p[i]:source.p[(i+1)%3];const V& p=commonStart?source.p[(i+1)%3]:source.p[i];
        if(orientation3(target.p[0],target.p[1],target.p[2],p)!=0)continue;
        if(inCorner(target,s,p))return true;
        continue;
      }
      const auto direction=sub(source.p[(i+1)%3],source.p[i]),offset=sub(source.p[i],target.p[0]);
      const auto p=cross(direction,f);const Real determinant=dot(e,p);
      if(determinant==0)continue;
      const auto q=cross(offset,e);
      const Real u=dot(offset,p)/determinant,v=dot(direction,q)/determinant,t=dot(f,q)/determinant;
      if(u< -eps || v< -eps || u+v>1+eps || t< -eps || t>1+eps)continue;
      return true;
    }
    return false;
  };
  if(!coplanar)return crosses(a,b)||crosses(b,a);
  // Coplanar vertex fans: a small cone immediately around the shared vertex
  // can overlap without crossing the opposite edge. Project to the dominant
  // plane and test nonshared vertices and proper segment intersections.
  size_t drop=0;for(size_t d=1;d<3;++d)if(detail::abs(n[d])>detail::abs(n[drop]))drop=d;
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
// ---------------------------------------------------------------------------
// Filtered predicates (E17 P5, [F] ruling 24; docs/design/e17-long-double-audit.md, Cost).
//
// The double-double (DD) code above and in Geometry stays the one definition of
// every decision. A filter evaluates the same decision in plain double together
// with a bound B that covers (a) the rounding of the double evaluation, (b) the
// rounding of the DD evaluation and (c) any DD tolerance, and answers only when
// the double value is farther than B from the threshold: then the DD code would
// provably decide the same way. Otherwise it answers "undecided" and the DD code
// runs unchanged. A filter never yields a value that is published or carried
// forward: it decides a comparison, or skips a DD evaluation whose result would
// change nothing. So every output equals the unfiltered code's, bit for bit.
//
// Error model, on which every bound below rests. u = 2^-53, v = 2^-102.
// M1. IEEE double, round to nearest, no contraction (-ffp-contract=off; MSVC
//     force-includes fp_contract_off.h), C++ left-to-right association: each
//     +, -, *, / and sqrt is fl(x op y) = (x op y)(1+d) with |d| <= u. Operands
//     stay far from overflow and underflow (CAD in metres, as P2's range risk 5).
//     fl(x - y) == 0 only if x == y. fl is monotone. Scaling by a power of two is
//     exact. Negation is exact and rounding is symmetric: fl(-x - y) = -fl(x + y).
// M2. Each DD +, -, * has relative error at most v (DoubleDouble::relativeError,
//     proven bounds 3u^2 and 7u^2); / and sqrt are assumed to meet the same v
//     (measured, P2's residual risk 2: the unfiltered code already rests on it).
//     A DD difference of two doubles is exact; a DD value's hi is within
//     2^-53 |hi| of the value.
// M3. Forward error of a polynomial (Higham, Accuracy and Stability of Numerical
//     Algorithms, 2nd ed., Lemma 3.1 and section 3.1). Let an expression in
//     exact inputs be computed by +, -, * such that every monomial of its
//     expansion carries at most k rounding factors (1+d). A rounded difference
//     of two exact inputs, fl(x-y) = (x-y)(1+d), counts as one factor on the
//     exact input x-y. Then |computed - exact| <= gamma_k P, gamma_k = ku/(1-ku),
//     where P (the "permanent") sums the absolute values of the monomials. P is
//     itself computed in double from the absolute computed differences; all its
//     terms are nonnegative, so with m rounded differences per monomial and r
//     roundings in computing P, the true P <= fl(P)/(1-u)^(m+r). For
//     k+m+r <= 24 this gives |computed - exact| <= (k+1) u fl(P). The same holds
//     for DD with v in place of u.
// Every constant used below is at least twice the constant derived, which also
// covers the rounding of computing the bound itself (nonnegative terms, a few
// roundings each). Bounds are fixed double expressions of the inputs: they do
// not depend on the platform, long double or evaluation order.
namespace filter {
double dot(const D3& a,const D3& b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
D3 cross(const D3& a,const D3& b){return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};}
// Permanent of cross(a,b) from |a| and |b|.
D3 crossPerm(const D3& a,const D3& b){return {a[1]*b[2]+a[2]*b[1],a[2]*b[0]+a[0]*b[2],a[0]*b[1]+a[1]*b[0]};}
D3 absolute(const D3& a){return {std::abs(a[0]),std::abs(a[1]),std::abs(a[2])};}
double norm1(const D3& a){return std::abs(a[0])+std::abs(a[1])+std::abs(a[2]);}
double largest(const D3& a){return std::max({std::abs(a[0]),std::abs(a[1]),std::abs(a[2])});}
D3 vertex(const Triangle& t,size_t k){return {t.p[k][0].hi,t.p[k][1].hi,t.p[k][2].hi};}

// Per-triangle data. P0, P1, P2 are floats (exact doubles). e = edge[0] and
// f = -edge[2] = fl(P2-P0) (negation exact). N = (P1-P0)x(P2-P0) is computed with
// 4 roundings per monomial (2 differences, a product, a difference), so
// |normal - N| <= 5u normalPerm per component (M3, m = 2, r = 2).
//
// kappa. validate() computes the DD unit normal n = N'/|N'| from the DD
// N' = (P1-P0)x(P2-P0) (exact differences, two DD roundings per monomial:
// |N' - N| <= 2.01v perm(N) per component), |N'| as DD sqrt of a DD dot (relative
// error 2.6v) and a DD division (3.7v in all). With n^ = N/|N| exact and the
// identity |a/|a| - b/|b|| <= 2|a - b|/|b|: |n - n^|_inf <= 3.7v + 4.02v kappa
// <= 2^-99 kappa, where kappa = sum_i perm(N)_i / |N| >= 1. wellShaped certifies
// kappa <= 2^40: |N| >= |N_i| >= |normal_i| - 5u normalPerm_i for every i, and the
// test below uses 2^-49 = 16u and 2^39 to absorb the rounding of the test itself.
// A sliver beyond that is never filtered by the nearest-normal filter.
void prepare(Triangle& t) {
  auto& f=t.fast;
  for(size_t k=0;k<3;++k)for(size_t d=0;d<3;++d)f.edge[k][d]=t.p[(k+1)%3][d].hi-t.p[k][d].hi;
  const D3 e=f.edge[0],g{-f.edge[2][0],-f.edge[2][1],-f.edge[2][2]};
  f.normal=cross(e,g);f.normalPerm=crossPerm(absolute(e),absolute(g));
  f.normalPermSum=f.normalPerm[0]+f.normalPerm[1]+f.normalPerm[2];
  for(size_t d=0;d<3;++d)f.unit[d]=t.normal[d].hi;
  f.extent=std::max({largest(vertex(t,0)),largest(vertex(t,1)),largest(vertex(t,2))});
  f.edgeLength=norm1(f.edge[0])+norm1(f.edge[1])+norm1(f.edge[2]);
  double floor=0;for(size_t d=0;d<3;++d)floor=std::max(floor,std::abs(f.normal[d])-0x1p-49*f.normalPerm[d]);
  f.wellShaped=floor>0 && f.normalPermSum<=0x1p39*floor;
}

// --- triangleBox (separating axes) -----------------------------------------
// Returns 1 when the DD triangleBox(t, box) returns true, 0 when it returns
// false, -1 when undecided.
//
// Exact quantities. h = (max-min)/2, c = min + h, P_k = t.p_k - c. For an axis A
// (a coordinate axis, N, or cross(E_k, axis) whose components are 0 and +-E_k
// components, E_k = P_{k+1}-P_k): a_k = A.P_k, r = sum_d |A_d| h_d. The DD test
// separates iff min_k a_k > r + tol or max_k a_k < -r - tol, tol = eps max(r,|a_k|),
// eps = 2^-95; triangleBox is false iff some axis separates (the early return
// does not change that), so one certainly separating axis decides false, and
// thirteen certainly non-separating axes decide true.
//
// Double. h_c = fl(max-min)/2 (1 rounding), g = fl(t.p_k - min), q_k = fl(g - h_c):
// q_k = g'(1+d)(1+d') - h(1+d)(1+d''), 2 factors on each of the exact inputs
// t.p_k - min and h, so |q_k - P_k| <= gamma_2 (|t.p_k - min| + h). With
// S_d = max_k |g_kd| + h_d every coordinate's permanent is at most S_d. Rounding
// factors per monomial: coordinate axis 2 (a = q); edge axis 6 (edge 1, q 2,
// product 1, sum 2); normal 9 (N 4, q 2, product 1, sum 2); radius 8 (A 4, h 1,
// product 1, sum 2); one more for the final difference. So the computed
// above = min_k a_k - r and below = -r - max_k a_k are within 11u (2Q)(1+..)
// <= 23u Q of the exact ones, Q = sum_d perm(A)_d S_d (M3, m+r <= 13).
//
// DD. With W >= every |coordinate| of the box and the triangle: h is exact (a DD
// difference of doubles halved), |c_dd - c| <= vW, |P_dd - P| <= 2^-100 W,
// |E_dd - E| <= 2^-98 W, |E| <= 2W, |N| <= 8W^2, |N_dd - N| <= 2^-94 W^2. Hence
// |a_dd - a| + |r_dd - r| <= 2^-100 W (coordinate axis, r exact), 2^-93 W^2 (edge
// axis), 2^-89 W^3 (normal), and tol <= 2^-94 Q, the DD sum r + tol rounds by
// v(r + tol). The margin M = 2^-47 Q + (2^-99 W, 2^-92 W^2, 2^-88 W^3) exceeds the
// sum of all of these: above > M proves min_k a_dd > r_dd + tol_dd, and
// above < -M proves min_k a_dd < r_dd, so the DD test cannot separate on that
// side (tol >= 0). An edge axis whose two nonzero slots are exactly 0 is the
// zero vector in DD as well (equal float coordinates give identical DD P), and
// the DD test never separates on a zero axis.
int triangleBox(const Triangle& t,const Box& box) {
  const auto& f=t.fast;
  D3 half{},scale{};std::array<D3,3> q{};double world=f.extent;
  for(size_t d=0;d<3;++d) {
    half[d]=(box.max[d]-box.min[d])*0.5;world=std::max({world,std::abs(box.min[d]),std::abs(box.max[d])});
    double reach=0;
    for(size_t k=0;k<3;++k){const double g=t.p[k][d].hi-box.min[d];q[k][d]=g-half[d];reach=std::max(reach,std::abs(g));}
    scale[d]=reach+half[d];
  }
  const double world2=world*world,world3=world2*world;
  bool undecided=false;
  const auto test=[&](const D3& axis,const D3& perm,double worldTerm) {
    const double a0=dot(axis,q[0]),a1=dot(axis,q[1]),a2=dot(axis,q[2]);
    const double radius=std::abs(axis[0])*half[0]+std::abs(axis[1])*half[1]+std::abs(axis[2])*half[2];
    const double above=std::min({a0,a1,a2})-radius,below=-radius-std::max({a0,a1,a2});
    const double margin=0x1p-47*dot(perm,scale)+worldTerm;
    if(above>margin || below>margin)return true;
    if(!(above< -margin && below< -margin))undecided=true;
    return false;
  };
  const std::array<D3,3> axes{D3{1,0,0},D3{0,1,0},D3{0,0,1}};
  for(const auto& axis:axes)if(test(axis,axis,0x1p-99*world))return 0;
  if(test(f.normal,f.normalPerm,0x1p-88*world3))return 0;
  for(const auto& e:f.edge) {
    const std::array<D3,3> edgeAxes{D3{0,e[2],-e[1]},D3{-e[2],0,e[0]},D3{e[1],-e[0],0}};
    for(const auto& axis:edgeAxes) {
      if(axis[0]==0 && axis[1]==0 && axis[2]==0)continue;
      if(test(axis,absolute(axis),0x1p-92*world2))return 0;
    }
  }
  return undecided?-1:1;
}

// --- Rays --------------------------------------------------------------------
// A cast from a cell centre o along one of the seven fixed directions d, whose
// components are nonzero doubles (DD values with lo == 0).
struct Ray {D3 origin{},direction{},inverse{},directionAbs{};double directionLength{0};bool usable{false};};
Ray makeRay(const std::array<double,3>& origin,const V& direction) {
  Ray r;r.origin=origin;r.usable=true;
  for(size_t d=0;d<3;++d) {
    r.direction[d]=direction[d].hi;r.usable=r.usable && direction[d].lo==0 && r.direction[d]!=0 && std::isfinite(r.direction[d]);
    r.inverse[d]=1/r.direction[d];r.directionAbs[d]=std::abs(r.direction[d]);
  }
  r.directionLength=norm1(r.direction);
  return r;
}

// rayBox: 1 when the DD rayBox returns true, 0 when false, -1 undecided.
// Exact slab parameters a = (min_d - o_d)/d_d and b likewise. DD: the numerator
// is an exact difference, so a_dd = a(1+d), |d| <= v. Double: a_c = fl(fl(min_d -
// o_d) fl(1/d_d)), three roundings, |a_c - a| <= gamma_3 |a|. So every DD
// parameter is within (gamma_3 + v)/(1 - gamma_3)|a_c| <= 3.01u A of its double
// value, A = the largest |a_c|, |b_c|. The DD loop returns false iff, at the end,
// max(0, min(a_d,b_d) over d) > min(+inf, max(a_d,b_d) over d) (lo only grows and hi
// only shrinks, so the early return does not change that; the swap makes the
// per-axis pair (min, max) in either arithmetic). With low and high the double
// values of those two extremes, the DD ones are within 3.01u A of them:
// fl(high - low) > 2^-49 A (= 16u A) proves high_dd >= low_dd, and the mirror
// proves low_dd > high_dd.
int rayBox(const Ray& r,const Box& box) {
  double low=0,high=HUGE_VAL,size=0;
  for(size_t d=0;d<3;++d) {
    double a=(box.min[d]-r.origin[d])*r.inverse[d],b=(box.max[d]-r.origin[d])*r.inverse[d];
    if(a>b)std::swap(a,b);
    low=std::max(low,a);high=std::min(high,b);size=std::max({size,std::abs(a),std::abs(b)});
  }
  const double margin=0x1p-49*size;
  if(high-low>margin)return 1;
  if(low-high>margin)return 0;
  return -1;
}

// One ray/triangle test of Geometry::ray. Returns 1 when the DD test skips or
// misses the triangle, 2 when it certainly counts a hit (step = the winding
// increment, +1 for a negative determinant), 0 when undecided (the DD test runs,
// and it alone can report an ambiguous cast).
//
// Exact quantities, with e = P1-P0, f = P2-P0, w = o-P0, p = d x f, q = w x e:
// det = e.p, U = w.p, V = d.q, D = f.q. The DD test (see Geometry::ray) is
//   degenerate: |det| <= eps sqrt(|e|^2|f|^2|d|^2)          -> skip
//   miss: u < -eps or v < -eps or u+v > 1+eps or t < 0      -> skip
//   ambiguous: u <= eps or v <= eps or (1-u)-v <= eps or t <= eps sqrt(|w|^2+|e|^2+|f|^2)
//   else hit,
// with u = U/det, v = V/det, t = D/det all DD divisions and eps = 2^-95.
//
// Double. Rounding factors per monomial: det, U and V 7 (two rounded differences,
// a product and a difference in the cross product, a product and two sums in
// the dot), D 8. By M3 (m <= 3, r = 5): |det_c - det| <= 8u Pdet, |U_c - U| <= 8u PU,
// |V_c - V| <= 8u PV, |D_c - D| <= 9u PD, the permanents computed from the
// absolute computed differences (perm p_i = |d_j||f_k|+|d_k||f_j|, likewise q).
//
// DD. Every DD numerator and det has at most 5 DD roundings per monomial (its
// differences are exact), so it is within 2^-99 times its permanent of the exact
// value (M3 with v). Require |det_c| > 2^-40 Pdet. Then det has the sign s of det_c, |det| >= |det_c|(1-2^-10), and |det_dd - det| <=
// 2^-58 |det|, so det_dd has the sign s too. For a DD quotient x_dd =
// fl(X_dd/det_dd) (X one of U, V, D, division error v): |x_dd - X/det| |det| <=
// (1+2^-50)(|X_dd - X| + v(|X| + |X_dd - X|) + |X| 2^-58) <= 2^-57 PX. Require also
// |det_c| > 2^-80 ||e||_1||f||_1||d||_1, which exceeds eps |e||f||d| with room for
// the DD rounding of that tolerance: the DD test is then not degenerate.
//
// Decisions, in numerator form (multiply by |det| > 0, s det = |det|):
//   u < -eps certain if sU_c < -MU; u > eps certain if sU_c > MU, MU = 2^-48 PU +
//   2^-93 |det_c|, which covers 8u PU + 2^-57 PU + eps |det|. V likewise.
//   t < 0 certain if sD_c < -MD; t > eps sqrt(..) certain if sD_c > MD, MD =
//   2^-48 PD + 2^-92 K |det_c|, K = ||w||_1+||e||_1+||f||_1 >= sqrt(|w|^2+|e|^2+|f|^2),
//   which covers 9u PD + 2^-57 PD + eps K |det| with the DD rounding of the sqrt.
//   With Z = s(U+V-det) = |det|(u+v-1): the DD sum u_dd+v_dd and difference
//   (1-u_dd)-v_dd add at most 2^-57(PU+PV) + 2^-100(|det|+|U|+|V|); the double
//   Z_c = fl(fl(sU_c + sV_c) - |det_c|) is within 8u(PU+PV+Pdet) + 3.03u(PU+PV+Pdet)
//   of Z. MZ = 2^-48 (PU+PV+Pdet) + 2^-93 |det_c| covers both and eps |det|:
//   Z_c > MZ makes u+v > 1+eps certain; Z_c < -MZ makes (1-u)-v > eps certain.
// Any certain miss decides "skip". All four certain "far inside" (sU_c > MU,
// sV_c > MV, sD_c > MD, Z_c < -MZ) exclude both miss and ambiguity: a hit.
int rayTriangle(const Ray& r,const Triangle& t,int& step) {
  const auto& f=t.fast;
  const D3& e=f.edge[0];const D3 g{-f.edge[2][0],-f.edge[2][1],-f.edge[2][2]};
  D3 w{};for(size_t d=0;d<3;++d)w[d]=r.origin[d]-t.p[0][d].hi;
  const D3 p=cross(r.direction,g),pPerm=crossPerm(r.directionAbs,absolute(g));
  const double det=dot(e,p),detPerm=dot(absolute(e),pPerm),size=norm1(e)*norm1(g)*r.directionLength;
  const double magnitude=std::abs(det);
  if(!(magnitude>0x1p-40*detPerm) || !(magnitude>0x1p-80*size))return 0;
  const double s=det>0?1:-1;
  const double U=s*dot(w,p),uPerm=dot(absolute(w),pPerm),uMargin=0x1p-48*uPerm+0x1p-93*magnitude;
  if(U< -uMargin)return 1;
  const D3 q=cross(w,e),qPerm=crossPerm(absolute(w),absolute(e));
  const double Vn=s*dot(r.direction,q),vPerm=dot(r.directionAbs,qPerm),vMargin=0x1p-48*vPerm+0x1p-93*magnitude;
  if(Vn< -vMargin)return 1;
  const double Dn=s*dot(g,q),dPerm=dot(absolute(g),qPerm);
  const double dMargin=0x1p-48*dPerm+0x1p-92*((norm1(w)+norm1(e)+norm1(g))*magnitude);
  if(Dn< -dMargin)return 1;
  const double Z=(U+Vn)-magnitude,zMargin=0x1p-48*(uPerm+vPerm+detPerm)+0x1p-93*magnitude;
  if(Z>zMargin)return 1;
  if(U>uMargin && Vn>vMargin && Dn>dMargin && Z< -zMargin){step=det<0?1:-1;return 2;}
  return 0;
}

// --- Nearest-normal search ----------------------------------------------------
// Squared distance from p (doubles) to a box (doubles). Exact: the DD
// boxDistance takes exact differences, so its components are exact and its
// value is bd(1+theta), |theta| <= gamma_3(v) (nonnegative terms). Double: each
// component fl(min-p) is the exact one rounded once (the max of rounded values
// is the rounded max, M1 monotone; a zero component is exactly zero), squared,
// and summed: 5 factors, so bd_c = bd(1+theta'), |theta'| <= gamma_5. Hence the
// DD value is within 5.02u bd_c of bd_c, and bd_dd == 0 iff bd_c == 0.
double boxDistance(const D3& p,const Box& box) {
  double distance=0;
  for(size_t d=0;d<3;++d){const double delta=std::max({box.min[d]-p[d],p[d]-box.max[d],0.0});distance+=delta*delta;}
  return distance;
}
// For positive x and y whose DD counterparts are within 2^-50 (x + y) of them:
// fl(y - x) > 2^-47 fl(x + y) proves x_dd < y_dd, since then
// y - x > 2^-47 (1-2u)(x + y).
bool clearlyBelow(double x,double y){return y-x>0x1p-47*(x+y);}

// Prune test of Geometry::nearest: DD boxDistance(p,box) > best + eps best. 1 true,
// 0 false, -1 undecided. best is a DD squared distance >= 0 and finite here.
// The DD threshold fl(best + 2^-95 best) (the product by a power of two is exact)
// is within 2^-52.9 best.hi of best.hi. bd_c == 0 means bd_dd == 0, never above a
// nonnegative threshold. Otherwise clearlyBelow decides, both errors being at
// most 5.1u (bd_c + best.hi).
int beyond(const D3& p,const Box& box,const Real& best) {
  const double distance=boxDistance(p,box),limit=best.hi;
  if(distance==0)return 0;
  if(clearlyBelow(limit,distance))return 1;
  if(clearlyBelow(distance,limit))return 0;
  return -1;
}
// Child order of Geometry::nearest: DD left <= right. A zero double distance is
// an exact zero in DD, so a zero left is first, and a zero right with a nonzero
// left is second.
int leftFirst(const D3& p,const Box& left,const Box& right) {
  const double a=boxDistance(p,left),b=boxDistance(p,right);
  if(a==0)return 1;
  if(b==0)return 0;
  if(clearlyBelow(a,b))return 1;
  if(clearlyBelow(b,a))return 0;
  return -1;
}

// True when the DD triangleDistance(p, t) exceeds best so far that nearest()
// would change nothing (found != none): neither "distance < best - tol" nor
// "|distance - best| <= tol" with tol = eps max(distance, best). That holds when
// distance_dd > 0 and distance_dd >= best_dd (1 + 2^-90): the DD subtractions
// round by v, best_dd <= best.hi (1 + 2^-53), and threshold = fl(best.hi +
// 2^-50 best.hi) >= best.hi (1 + 2^-51). So it suffices to find a double Lo with
// Lo <= distance_dd, Lo > threshold and Lo > 0. Only this no-op is ever decided
// here; a triangle that could become the nearest, or tie, runs in DD.
//
// The DD function: w = p - P0 exact, height h_dd = w.n (n the DD unit normal),
// foot = p - h_dd n, inside iff for every edge sigma_e = ((P_{e+1}-P_e) x
// (foot - P_e)).n >= 0; inside returns h_dd^2, else the minimum over the three edges
// of |r_e - t E_e|^2 with r_e = p - P_e, E_e = P_{e+1} - P_e, t = clamp((r_e.E_e)/
// (E_e.E_e), 0, 1). Let n^ be the exact unit normal and h* = w.n^.
//
// Lower bound 1, from the plane, valid in both branches. Inside: |h_dd - h*| <=
// ||w||_1 (2^-99 kappa + 3.01v) <= 2^-58.9 ||w||_1 (kappa <= 2^40, wellShaped). Edge
// e: the point P_e + t_dd E_e lies on the edge, in the plane, so |r_e - t_dd E_e| >=
// |h*|; the DD residual r_e - t_dd E_e is within 2.01v (|r_ei| + |E_ei|) per
// component and its DD squared norm within 3.01v, so the edge value is at least
// |h*|^2 - 7.1v L_e^2, L_e = ||r_e||_1 + ||E_e||_1 <= Lambda = ||w||_1 + 2 sum ||E||_1.
// The double height h_c = fl(w_c.unit) is within 4.02u ||w||_1 (rounding, M3) +
// 1.03u ||w||_1 (|unit - n^| <= 2^-53 + 2^-59) of h*. So alpha = fl(|h_c| - 2^-49
// ||w_c||_1) <= |h*| - 2^-58.9 ||w||_1 when positive, and Lo = fl(beta^2 - 2^-90
// Lambda^2), beta = fl(alpha - 2^-50 alpha), stays below both branch values.
//
// Lower bound 2, when the DD certainly takes the edge branch. sigma_e equals
// n.(E_e x r_e) exactly in real arithmetic (E_e x n is orthogonal to n). Tracking
// the DD roundings through foot (world magnitude W >= |p|, |P|), foot - P_e, the
// cross and the dot: |sigma_dd - n.(E_e x r_e)| <= 50v ||E_e||_1 (|h| + W + ||r_e||_1),
// and |n - n^| adds 2^-99 kappa ||E_e||_1||r_e||_1; with kappa >= 1 the total is
// <= 2^-96 kappa ||E_e||_1 (||w||_1 + W + ||r_e||_1). The exact sigma* =
// n^.(E_e x r_e) = G/|N| with G = N.(E_e x r_e), and |N| kappa = normalPermSum. The
// double G_c = fl(normal.(E_e x r_e)) has 11 factors per monomial, so
// |G_c - G| <= 12u perm(G) (M3, m = 4, r = 7). G_c < -(2^-48 perm(G) + 2^-92
// normalPermSum ||E_e||_1 (||w||_1 + W + ||r_e||_1)) proves sigma_dd < 0: the DD
// function returns the edge minimum. For each edge the exact D* = min over [0,1]
// of f(t) = |r_e - t E_e|^2; the DD value is >= f(t_dd) - 7.1v L_e^2 >= D* - 2^-99 L_e^2.
// Double, per edge: rho = (r_e.E_e)/|E_e|^2 and t* = clamp(rho, 0, 1). The computed
// numerator has 5 factors per monomial and the denominator 5 (nonnegative terms),
// so with pi = sum_i |r_ei||E_ei| <= |r_e||E_e| (Cauchy-Schwarz) the computed
// ratio has |rho_c - rho| <= 6.03u (pi/|E_e|^2 + |rho|) =: R, and R |E_e| <=
// 12.06u |r_e|. f(t_c) - f(t*) = f'(t*)(t_c - t*) + |E_e|^2 (t_c - t*)^2 with
// |t_c - t*| <= R (clamping is 1-Lipschitz). If t* is inside [0,1], f'(t*) = 0. If
// t* = 0 (rho < 0) and t_c > 0, then rho_c > 0, so |rho| < R and t_c < R, and
// |f'(0)| = 2|rho||E_e|^2; t* = 1 is the mirror. In all cases f(t_c) - D* <=
// 3 |E_e|^2 R^2 <= 437 u^2 L_e^2. The residual fl(r_c - fl(t_c E_c)) is within
// 3.05u (|r_ei| + |E_ei|) per component of r_e - t_c E_e, and its rounded square
// norm adds 3.01u, so D_c <= f(t_c) + 9.3u L_e^2: D* >= D_c - 9.5u L_e^2. Then
// Lo_e = fl(D_c - 2^-47 fl(L_c^2)) <= D_c - 62u L_e^2 (the rounding of Lo_e itself
// is at most 1.1u L_e^2) lies below the DD edge value, and the DD minimum over
// the edges lies above min_e Lo_e.
bool farTriangle(const D3& p,const Triangle& t,const Real& best) {
  const auto& f=t.fast;
  const double threshold=best.hi+0x1p-50*best.hi;
  D3 w{};for(size_t d=0;d<3;++d)w[d]=p[d]-t.p[0][d].hi;
  const double reach=norm1(w);
  if(f.wellShaped) {
    const double alpha=std::abs(dot(w,f.unit))-0x1p-49*reach;
    if(alpha>0) {
      const double beta=alpha-0x1p-50*alpha,span=reach+2*f.edgeLength;
      const double low=beta*beta-0x1p-90*(span*span);
      if(low>0 && low>threshold)return true;
    }
  }
  const double world=std::max(f.extent,largest(p));
  std::array<D3,3> relative{};relative[0]=w;
  for(size_t e=1;e<3;++e)for(size_t d=0;d<3;++d)relative[e][d]=p[d]-t.p[e][d].hi;
  bool outside=false;
  for(size_t e=0;e<3 && !outside;++e) {
    const D3& edge=f.edge[e];const D3& r=relative[e];
    const double G=dot(f.normal,cross(edge,r)),perm=dot(f.normalPerm,crossPerm(absolute(edge),absolute(r)));
    const double margin=0x1p-48*perm+0x1p-92*(f.normalPermSum*norm1(edge))*(reach+world+norm1(r));
    outside=G< -margin;
  }
  if(!outside)return false;
  double low=HUGE_VAL;
  for(size_t e=0;e<3;++e) {
    const D3& edge=f.edge[e];const D3& r=relative[e];
    const double ratio=std::clamp(dot(r,edge)/dot(edge,edge),0.0,1.0);
    D3 delta{};for(size_t d=0;d<3;++d)delta[d]=r[d]-ratio*edge[d];
    const double length=norm1(r)+norm1(edge);
    low=std::min(low,dot(delta,delta)-0x1p-47*(length*length));
  }
  return low>0 && low>threshold;
}

std::atomic<bool> enabled{true};
thread_local detail::FilterCounts counts;
void tally(detail::FilterSite site,bool decided) {
  auto& slot=decided?counts.decided:counts.fellBack;++slot[static_cast<size_t>(site)];
}
}  // namespace filter

struct BvhNode {Box bounds;size_t begin,end,left{none},right{none};};
class Geometry {
 public:
  std::vector<Triangle> triangles;
  std::vector<V> vertices;
  std::vector<std::vector<size_t>> vertexTriangles;
  std::vector<BvhNode> tree;
  std::vector<size_t> order;
  std::vector<Real> shellVolume;
  std::vector<size_t> sourceIds;
  Box domain;
  size_t queries{0};
  size_t* sharedQueries{nullptr};
  bool filters{false}; // E17 P5: filtered predicates, read once per preparation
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
  bool cuts(const Triangle& triangle,const Box& box) {
    if(filters){const int certain=filter::triangleBox(triangle,box);filter::tally(detail::FilterSite::TriangleBox,certain>=0);if(certain>=0)return certain==1;}
    return triangleBox(triangle,box);
  }
  std::vector<size_t> intersections(const Box& box) {
    std::vector<size_t> list,result;candidates(0,box,list);
    for(size_t id:list){query();if(cuts(triangles[id],box))result.push_back(id);}
    std::sort(result.begin(),result.end());return result;
  }
  bool boundaryOnly(const Box& box,const std::vector<size_t>& list)const {
    for(size_t id:list) {
      const auto& triangle=triangles[id];bool onBoundary=false;
      for(size_t axis=0;axis<3;++axis) {
        const Real plane=triangle.p[0][axis];
        if(triangle.p[1][axis]!=plane || triangle.p[2][axis]!=plane)continue;
        const float cad=static_cast<float>(plane);
        const double cadUlp=std::abs(static_cast<double>(std::nextafter(cad,std::numeric_limits<float>::infinity()))-cad);
        const double width=box.max[axis]-box.min[axis];
        const double tolerance=std::min(4*cadUlp,64*std::numeric_limits<float>::epsilon()*width)+
          32*std::numeric_limits<double>::epsilon()*width;
        if(detail::abs(plane-box.min[axis])<=tolerance || detail::abs(plane-box.max[axis])<=tolerance){onBoundary=true;break;}
      }
      if(!onBoundary)return false;
    }
    return true;
  }
  Real boxDistance(const V& p,const Box& box)const {
    Real distance=0;for(size_t d=0;d<3;++d){const Real delta=std::max({static_cast<Real>(box.min[d])-p[d],p[d]-box.max[d],Real(0)});distance+=delta*delta;}return distance;
  }
  Real triangleDistance(const V& p,const Triangle& triangle)const {
    const V offset=sub(p,triangle.p[0]);const Real height=dot(offset,triangle.normal);
    V foot{};for(size_t d=0;d<3;++d)foot[d]=p[d]-height*triangle.normal[d];
    bool inside=true;
    for(size_t edge=0;edge<3;++edge)
      if(dot(cross(sub(triangle.p[(edge+1)%3],triangle.p[edge]),sub(foot,triangle.p[edge])),triangle.normal)<0)inside=false;
    if(inside)return height*height;
    Real distance=Real::infinity();
    for(size_t edge=0;edge<3;++edge){const auto direction=sub(triangle.p[(edge+1)%3],triangle.p[edge]),relative=sub(p,triangle.p[edge]);
      const Real t=std::clamp(dot(relative,direction)/dot(direction,direction),Real(0),Real(1));V delta{};for(size_t d=0;d<3;++d)delta[d]=relative[d]-t*direction[d];distance=std::min(distance,dot(delta,delta));}
    return distance;
  }
  // The three decisions of nearest(), each filtered when `fast` (the query point
  // in doubles) is given; the DD expression after the filter is the unfiltered code.
  bool pruned(const V& p,const D3* fast,const Box& box,const Real& best)const {
    if(fast){const int certain=filter::beyond(*fast,box,best);filter::tally(detail::FilterSite::NearestPrune,certain>=0);if(certain>=0)return certain==1;}
    return boxDistance(p,box)>best+eps*best;
  }
  bool leftFirst(const V& p,const D3* fast,const Box& left,const Box& right)const {
    if(fast){const int certain=filter::leftFirst(*fast,left,right);filter::tally(detail::FilterSite::NearestOrder,certain>=0);if(certain>=0)return certain==1;}
    return boxDistance(p,left)<=boxDistance(p,right);
  }
  bool unchanged(const D3* fast,const Triangle& triangle,const Real& best,size_t found)const {
    if(!fast || found==none)return false;
    const bool certain=filter::farTriangle(*fast,triangle,best);filter::tally(detail::FilterSite::NearestTriangle,certain);return certain;
  }
  void nearest(size_t nodeId,const V& p,const D3* fast,Real& best,size_t& found,size_t& ambiguous) {
    checkpoint();const auto& node=tree[nodeId];
    if(detail::isfinite(best) && pruned(p,fast,node.bounds,best))return;
    if(node.left!=none) {
      if(leftFirst(p,fast,tree[node.left].bounds,tree[node.right].bounds)){nearest(node.left,p,fast,best,found,ambiguous);nearest(node.right,p,fast,best,found,ambiguous);}
      else {nearest(node.right,p,fast,best,found,ambiguous);nearest(node.left,p,fast,best,found,ambiguous);}return;
    }
    for(size_t i=node.begin;i<node.end;++i) {
      const size_t id=order[i];query();
      if(unchanged(fast,triangles[id],best,found))continue; // the DD update below would be a no-op
      const Real distance=triangleDistance(p,triangles[id]);
      const Real tolerance=eps*std::max(distance,best);
      if(found==none || distance<best-tolerance){best=distance;found=id;ambiguous=none;}
      else if(detail::abs(distance-best)<=tolerance) {
        if(dot(triangles[id].normal,triangles[found].normal)<1-128*std::numeric_limits<double>::epsilon())ambiguous=id<found?found:id;
        if(id<found)found=id;
      }
    }
  }
  std::array<double,3> normalAt(const std::array<double,3>& p,const Box& region) {
    Real best=Real::infinity();size_t found=none,ambiguous=none;
    nearest(0,point(p),filters?&p:nullptr,best,found,ambiguous);
    if(found==none || !detail::isfinite(best))stop(GeometryStatus::Unresolved,GeometryDiagnosticCode::AmbiguousClassification,"No finite owner-specific CAD boundary normal.",{},region);
    if(ambiguous!=none)stop(GeometryStatus::Unresolved,GeometryDiagnosticCode::AmbiguousClassification,"Nearest owner-specific CAD boundary normal is ambiguous at a physical edge/corner.",{found,ambiguous},region);
    const auto& n=triangles[found].normal;return {static_cast<double>(n[0]),static_cast<double>(n[1]),static_cast<double>(n[2])};
  }
  Real planarCoverage(const Box& patch,size_t axis,double plane) {
    Box search=patch;search.min[axis]=search.max[axis]=plane;
    std::vector<size_t> list;candidates(0,search,list);
    const size_t u=(axis+1)%3,v=(axis+2)%3;Real total=0;
    for(size_t id:list) {
      query();const auto& tri=triangles[id];
      if(tri.p[0][axis]!=plane || tri.p[1][axis]!=plane || tri.p[2][axis]!=plane)continue;
      std::vector<V> polygon(tri.p.begin(),tri.p.end());
      for(size_t tangent:{u,v})for(int side:{0,1}) {
        const Real limit=side==0?patch.min[tangent]:patch.max[tangent];std::vector<V> clipped;
        for(size_t p=0;p<polygon.size();++p) {
          const auto& a=polygon[p];const auto& b=polygon[(p+1)%polygon.size()];
          const bool ia=side==0?a[tangent]>=limit:a[tangent]<=limit,ib=side==0?b[tangent]>=limit:b[tangent]<=limit;
          if(ia)clipped.push_back(a);
          if(ia!=ib){const Real fraction=(limit-a[tangent])/(b[tangent]-a[tangent]);V point{};for(size_t d=0;d<3;++d)point[d]=a[d]+fraction*(b[d]-a[d]);clipped.push_back(point);}
        }
        polygon=std::move(clipped);
      }
      Real twice=0;
      for(size_t p=0;p<polygon.size();++p){const auto& a=polygon[p];const auto& b=polygon[(p+1)%polygon.size()];
        twice+=(a[u]-patch.min[u])*(b[v]-patch.min[v])-(b[u]-patch.min[u])*(a[v]-patch.min[v]);}
      total+=detail::abs(twice)*0.5;
    }
    return total;
  }
  bool rayBox(const V& origin,const V& direction,const Box& box)const {
    Real lo=0,hi=Real::infinity();
    for(size_t d=0;d<3;++d){Real a=(box.min[d]-origin[d])/direction[d],b=(box.max[d]-origin[d])/direction[d];if(a>b)std::swap(a,b);lo=std::max(lo,a);hi=std::min(hi,b);if(lo>hi)return false;}
    return true;
  }
  // rayBox and one ray/triangle test, each filtered when `fast` is given; the DD
  // code after the filter is the unfiltered code.
  bool crossesBox(const V& origin,const V& direction,const filter::Ray* fast,const Box& box)const {
    if(fast){const int certain=filter::rayBox(*fast,box);filter::tally(detail::FilterSite::RayBox,certain>=0);if(certain>=0)return certain==1;}
    return rayBox(origin,direction,box);
  }
  void ray(size_t nodeId,const V& origin,const V& direction,const filter::Ray* fast,int& winding,bool& ambiguous) {
    checkpoint();const auto& node=tree[nodeId];if(!crossesBox(origin,direction,fast,node.bounds))return;
    if(node.left!=none){ray(node.left,origin,direction,fast,winding,ambiguous);ray(node.right,origin,direction,fast,winding,ambiguous);return;}
    for(size_t i=node.begin;i<node.end;++i) {
      const auto& t=triangles[order[i]];if(!crossesBox(origin,direction,fast,t.bounds))continue;query();
      if(fast) {
        int step=0;const int certain=filter::rayTriangle(*fast,t,step);filter::tally(detail::FilterSite::RayTriangle,certain!=0);
        if(certain==1)continue;
        if(certain==2){winding+=step;continue;}
      }
      const auto e=sub(t.p[1],t.p[0]),f=sub(t.p[2],t.p[0]),p=cross(direction,f),offset=sub(origin,t.p[0]);
      const Real determinant=dot(e,p);
      const Real scale=detail::sqrt(dot(e,e)*dot(f,f)*dot(direction,direction));
      if(detail::abs(determinant)<=eps*scale)continue;
      const auto q=cross(offset,e);
      const Real u=dot(offset,p)/determinant,v=dot(direction,q)/determinant,distance=dot(f,q)/determinant;
      if(u< -eps || v< -eps || u+v>1+eps || distance<0)continue;
      if(u<=eps || v<=eps || 1-u-v<=eps || distance<=eps*detail::sqrt(dot(offset,offset)+dot(e,e)+dot(f,f))) {ambiguous=true;continue;}
      winding+=determinant<0?1:-1;
    }
  }
  uint8_t inside(const std::array<double,3>& position) {
    // No point jitter: ambiguous edge/vertex rays try another direction while
    // preserving the requested physical position. Two valid casts must agree.
    const std::array<V,7> directions{V{1,0.3713906763541037,0.6947465906068658},V{0.219438,1,0.597813},
      V{0.751239,0.321781,1},V{-1,0.467139,0.891731},V{0.413789,-1,0.671329},V{0.531719,0.819317,-1},V{1,0.1415926535897932,0.7182818284590452}};
    int classification=-1,valid=0;
    for(const auto& direction:directions) {
      const filter::Ray cast=filter::makeRay(position,direction);
      int winding=0;bool ambiguous=false;ray(0,point(position),direction,filters && cast.usable?&cast:nullptr,winding,ambiguous);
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
    for(size_t id:{a,b,c})for(Real value:points[id])normalized.positions.push_back(static_cast<float>(value));
    g.sourceIds.push_back(source);
  };
  for(size_t t=0;t<nt;++t) {
    g.checkpoint();std::array<size_t,3> tri{ids[t*3],ids[t*3+1],ids[t*3+2]};
    const V normal=cross(sub(points[tri[1]],points[tri[0]]),sub(points[tri[2]],points[tri[0]]));
    if(dot(normal,normal)==0)stop(GeometryStatus::Invalid,GeometryDiagnosticCode::InvalidTriangle,"Degenerate triangle.",{t});
    std::vector<size_t> polygon;
    for(size_t edge=0;edge<3;++edge) {
      const size_t a=tri[edge],b=tri[(edge+1)%3];const V direction=sub(points[b],points[a]);
      size_t axis=0;for(size_t d=1;d<3;++d)if(detail::abs(direction[d])>detail::abs(direction[axis]))axis=d;
      const auto& ordering=sorted[axis];const Real lo=std::min(points[a][axis],points[b][axis]),hi=std::max(points[a][axis],points[b][axis]);
      const auto first=std::lower_bound(ordering.begin(),ordering.end(),lo,[&](size_t id,Real x){return points[id][axis]<x;});
      const auto last=std::upper_bound(first,ordering.end(),hi,[&](Real x,size_t id){return x<points[id][axis];});
      std::vector<std::pair<Real,size_t>> interior;
      for(auto it=first;it!=last;++it) {
        const size_t id=*it;if(id==a || id==b)continue;g.query();
        const V offset=sub(points[id],points[a]);
        // Exact, never a heal tolerance. A double-double difference of two
        // floats is exact. When every difference is a single double (lo == 0,
        // the usual case) the products and the difference of two products in
        // cross() are exact too, so the zero test is exact; otherwise the
        // exact expansion signs decide (E17 P2 review).
        bool singleDoubles=true;for(size_t d=0;d<3;++d)singleDoubles=singleDoubles && direction[d].lo==0 && offset[d].lo==0;
        bool collinear;
        if(singleDoubles){const V orthogonal=cross(direction,offset);collinear=orthogonal[0]==0 && orthogonal[1]==0 && orthogonal[2]==0;}
        else collinear=orientation2(points[a],points[b],points[id],1,2)==0 && orientation2(points[a],points[b],points[id],2,0)==0 &&
                       orientation2(points[a],points[b],points[id],0,1)==0;
        if(!collinear)continue;
        const Real s=dot(offset,direction)/dot(direction,direction);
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
    const Real magnitude=detail::sqrt(dot(normal,normal));for(size_t d=0;d<3;++d)t.normal[d]=normal[d]/magnitude;
    filter::prepare(t);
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
  if(std::none_of(g.shellVolume.begin(),g.shellVolume.end(),[](Real volume){return volume>0;}))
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
    GeometryPreparationLimits limits) {
  if(!limits.maxTriangles || !limits.maxSolids || !limits.maxTriangleQueries ||
      inputs.empty() || inputs.size()>limits.maxSolids || inputs.size()>std::numeric_limits<uint32_t>::max() || regions.size()>limits.maxPhysicalRegions)
    stop(GeometryStatus::BudgetExceeded,GeometryDiagnosticCode::UnsupportedComplexity,"Invalid/exceeded geometry preparation resource limit.");
  DiscretizationSpec spec;spec.mode=DiscretizationMode::Adaptive;spec.adaptive=policy;
  if(const auto error=validateDiscretization(spec))
    throw Abort{GeometryStatus::Invalid,{GeometryDiagnosticCode::InvalidPolicy,*error,{},{},{}}};
  size_t totalQueries=0,totalTriangles=0,totalNormalized=0;
  const bool filtersOn=detail::predicateFiltersEnabled();
  std::set<std::string> ids;
  std::vector<Geometry> bodies;bodies.reserve(inputs.size());
  Box domain;
  for(const auto& [id,input]:inputs) {
    if(id.empty() || !ids.insert(id).second)stop(GeometryStatus::Invalid,GeometryDiagnosticCode::InvalidTriangle,"Solid identities must be nonempty and unique.");
    if(input->positions.size()/9>limits.maxTriangles-totalTriangles)
      stop(GeometryStatus::BudgetExceeded,GeometryDiagnosticCode::UnsupportedComplexity,"Combined solid triangle count exceeds preparation budget.");
    totalTriangles+=input->positions.size()/9;
    Geometry g;g.limits=limits;g.cancelled=cancelled;g.sharedQueries=&totalQueries;g.filters=filtersOn;g.checkpoint();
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
  Real required=0;
  for(size_t d=0;d<3;++d) {
    const Real anchor=bodies.front().domain.min[d],h=policy.minCellSize;
    const Real steps=detail::floor((static_cast<Real>(cadBounds.min[d])-anchor)/h);
    domain.min[d]=static_cast<double>(anchor+steps*h);
    if(domain.min[d]>cadBounds.min[d])domain.min[d]=std::nextafter(domain.min[d],-std::numeric_limits<double>::infinity());
    required=std::max(required,static_cast<Real>(cadBounds.max[d])-domain.min[d]);
  }
  double span=policy.minCellSize;
  while(static_cast<Real>(span)<required && std::isfinite(span))span=std::ldexp(span,1);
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
        Real areaRoundoff=64*std::numeric_limits<double>::epsilon()*face.area;
        for(size_t d=0;d<3;++d)if(d!=face.axis) {
          double coordinateUlp=0;
          for(double value:{face.bounds.min[d],face.bounds.max[d]}) {
            const float f=static_cast<float>(value);
            coordinateUlp=std::max(coordinateUlp,std::abs(static_cast<double>(std::nextafter(f,std::numeric_limits<float>::infinity()))-f));
          }
          const double capped=std::min(coordinateUlp,8*std::numeric_limits<float>::epsilon()*policy.minCellSize);
          const size_t other=3-face.axis-d;
          areaRoundoff+=2*static_cast<Real>(capped)*(face.bounds.max[other]-face.bounds.min[other]);
        }
        for(uint32_t owner:{out.owner[face.a],out.owner[b]}) {
          const Real covered=bodies[owner-1].planarCoverage(face.bounds,face.axis,contactPlane);
          if(detail::abs(covered-face.area)>areaRoundoff)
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
    const size_t expectedSolids=static_cast<size_t>(std::count_if(bodies[b].shellVolume.begin(),bodies[b].shellVolume.end(),[](Real v){return v>0;}));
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
    try {out.boundaryNormal[f]=bodies[owner-1].normalAt(face.center,face.bounds);}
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
  try {
    std::vector<std::pair<std::string,const TriangleMesh*>> inputs;inputs.reserve(solids.size());
    for(const auto& solid:solids)inputs.emplace_back(solid.id,&solid.mesh);
    return prepare(inputs,policy,regions,cancelled,limits);
  } catch(const Abort& aborted){GeometryPreparation out;out.status=aborted.status;out.diagnostics.push_back(aborted.diagnostic);return out;}
  catch(const std::bad_alloc&){GeometryPreparation out;out.status=GeometryStatus::AllocationFailed;return out;}
  catch(const std::length_error&){GeometryPreparation out;out.status=GeometryStatus::AllocationFailed;return out;}
}
namespace detail {
void setPredicateFiltersForTesting(bool on){filter::enabled.store(on,std::memory_order_relaxed);}
bool predicateFiltersEnabled(){return filter::enabled.load(std::memory_order_relaxed);}
FilterCounts predicateFilterCounts(){return filter::counts;}
void resetPredicateFilterCounts(){filter::counts={};}
}  // namespace detail
} // namespace cryo::plate
