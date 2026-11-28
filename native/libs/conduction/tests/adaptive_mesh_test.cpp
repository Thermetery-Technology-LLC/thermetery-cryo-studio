// E16 beta: verification of a box-partition primitive only. These tests do not
// establish STL classification, thin-wall resolution, or arbitrary CAD topology.
#include "cryo/adaptive_mesh.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <set>
#include <string>
#include <tuple>
#include <vector>

using namespace cryo::conduction::adaptive;
namespace {
int failures = 0;
void check(bool condition, const char* message) {
  if (!condition) { ++failures; std::cerr << "FAIL: " << message << '\n'; }
}
bool near(double a, double b) { return std::abs(a-b) <= 1e-12 * std::max({1.0, std::abs(a), std::abs(b)}); }
MeshPolicy uniform() { return {{{0,0,0}, {2,1,0.5}}, 0.5, 0.0625, 10000, {}}; }
double volume(const Box& b) {
  return (b.max[0]-b.min[0])*(b.max[1]-b.min[1])*(b.max[2]-b.min[2]);
}
void audit(const Mesh& m) {
  check(!m.cells.empty() && !m.faces.empty(), "complete partition has cells and faces");
  double totalVolume = 0, exterior = 0;
  std::vector<std::array<double,3>> closure(m.cells.size());
  std::vector<std::array<std::array<double,2>,3>> coverage(m.cells.size());
  std::set<std::tuple<uint32_t,int64_t,uint8_t,int8_t>> patches;
  for (const auto& c : m.cells) {
    check(c.volume > 0 && near(c.volume, volume(c.bounds)), "actual cell volume finite and correct");
    totalVolume += c.volume;
    for (size_t d = 0; d < 3; ++d) {
      check(c.bounds.min[d] >= m.domain.min[d] && c.bounds.max[d] <= m.domain.max[d], "cells inside domain");
      check(c.coordinate[d] < (1U << c.level), "dyadic coordinate within level");
    }
  }
  check(near(totalVolume, volume(m.domain)), "partition volumes sum to exact domain volume");
  // Independent pairwise overlap check: equal volume alone could hide holes plus overlap.
  for (size_t i = 0; i < m.cells.size(); ++i)
    for (size_t j = 0; j < i; ++j) {
      bool intersects = true;
      for (size_t d = 0; d < 3; ++d)
        intersects = intersects && std::min(m.cells[i].bounds.max[d], m.cells[j].bounds.max[d]) >
                                   std::max(m.cells[i].bounds.min[d], m.cells[j].bounds.min[d]);
      check(!intersects, "leaf interiors do not overlap");
    }
  for (const auto& f : m.faces) {
    check(f.a < m.cells.size() && f.b >= -1 &&
          (f.b < 0 || static_cast<size_t>(f.b) < m.cells.size()), "face incidence indices valid");
    check(f.axis < 3 && (f.direction == -1 || f.direction == 1) && f.area > 0 && std::isfinite(f.area),
          "face orientation and physical area valid");
    if (f.a >= m.cells.size() || f.axis >= 3) continue;
    check(patches.emplace(f.a,f.b,f.axis,f.direction).second, "physical patch is recorded once");
    const auto& a = m.cells[f.a];
    check(f.center[f.axis] == (f.direction < 0 ? a.bounds.min[f.axis] : a.bounds.max[f.axis]),
          "face lies on owner boundary");
    closure[f.a][f.axis] += f.direction*f.area;
    coverage[f.a][f.axis][f.direction > 0 ? 1 : 0] += f.area;
    double expectedArea = 1;
    if (f.b >= 0 && static_cast<size_t>(f.b) < m.cells.size()) {
      const auto bidx = static_cast<size_t>(f.b);
      const auto& b = m.cells[bidx];
      check(f.direction == 1 && a.bounds.max[f.axis] == b.bounds.min[f.axis], "interior patch oriented a to b");
      check(a.level <= b.level+1 && b.level <= a.level+1, "all face neighbours satisfy 2:1 balance");
      closure[bidx][f.axis] -= f.direction*f.area;
      coverage[bidx][f.axis][0] += f.area;
      for (size_t d = 0; d < 3; ++d) if (d != f.axis) {
        const double lo = std::max(a.bounds.min[d],b.bounds.min[d]);
        const double hi = std::min(a.bounds.max[d],b.bounds.max[d]);
        expectedArea *= hi-lo;
        check(f.center[d] == lo+(hi-lo)*0.5, "interior patch centre is overlap centre");
      }
    } else {
      exterior += f.area;
      check(f.center[f.axis] == (f.direction < 0 ? m.domain.min[f.axis] : m.domain.max[f.axis]),
            "exterior patch belongs to domain boundary");
      for (size_t d = 0; d < 3; ++d) if (d != f.axis)
        expectedArea *= a.bounds.max[d]-a.bounds.min[d];
    }
    check(near(f.area, expectedArea), "patch area equals actual overlap");
  }
  for (size_t i = 0; i < m.cells.size(); ++i) for (size_t d = 0; d < 3; ++d) {
    check(near(closure[i][d],0), "each cell signed area vector closes");
    double area = 1;
    for (size_t t = 0; t < 3; ++t) if (t != d) area *= m.cells[i].bounds.max[t]-m.cells[i].bounds.min[t];
    check(near(coverage[i][d][0],area) && near(coverage[i][d][1],area), "each cell side covered exactly");
  }
  const auto& b = m.domain;
  const double x = b.max[0]-b.min[0], y = b.max[1]-b.min[1], z = b.max[2]-b.min[2];
  check(near(exterior,2*(x*y+x*z+y*z)), "exterior areas sum to closed box surface area");
}
bool sameMesh(const Mesh& a, const Mesh& b) {
  if (a.fingerprint != b.fingerprint || a.cells.size() != b.cells.size() || a.faces.size() != b.faces.size()) return false;
  for (size_t i = 0; i < a.cells.size(); ++i) {
    const auto& x=a.cells[i]; const auto& y=b.cells[i];
    if (x.level!=y.level || x.coordinate!=y.coordinate || x.bounds.min!=y.bounds.min ||
        x.bounds.max!=y.bounds.max || x.volume!=y.volume) return false;
  }
  for (size_t i = 0; i < a.faces.size(); ++i) {
    const auto& x=a.faces[i]; const auto& y=b.faces[i];
    if (x.a!=y.a || x.b!=y.b || x.axis!=y.axis || x.direction!=y.direction || x.area!=y.area || x.center!=y.center) return false;
  }
  return true;
}
void failed(const MeshBuild& b, BuildStatus status) {
  check(b.status == status && !b.ok(), "requested failure reported honestly");
  check(b.mesh.cells.empty() && b.mesh.faces.empty() && b.mesh.fingerprint.empty(), "failed build has no publishable partial mesh");
  check(!b.message.empty(), "failure has diagnostic");
}
}

int main() {
  auto p=uniform();
  const auto base=buildMesh(p);
  check(base.ok(), "uniform box builds");
  if (!base.ok()) return 1;
  check(base.mesh.cells.size()==64, "longest-edge target produces expected 3D partition");
  audit(base.mesh);
  check(sameMesh(base.mesh,buildMesh(p).mesh), "complete mesh bit-repeats");
  p.maxCellSize=2;
  p.regions={{"corner",{{0,0,0},{0.125,0.125,0.125}},0.0625},
             {"other",{{1.75,0.75,0.375},{2,1,0.5}},0.25}};
  const auto localPolicy=p;
  const auto local=buildMesh(p);
  check(local.ok(), "multilevel local refinement builds");
  if (!local.ok()) return 1;
  audit(local.mesh);
  uint32_t minLevel=99, maxLevel=0;
  bool coarseFine=false;
  for (const auto& c:local.mesh.cells) { minLevel=std::min(minLevel,c.level); maxLevel=std::max(maxLevel,c.level); }
  for (const auto& c:local.mesh.cells) for (const auto& region:localPolicy.regions) {
    bool overlap=true;
    for(size_t d=0;d<3;++d)
      overlap=overlap && c.bounds.min[d]<region.bounds.max[d] && c.bounds.max[d]>region.bounds.min[d];
    if(overlap) for(size_t d=0;d<3;++d)
      check(c.bounds.max[d]-c.bounds.min[d]<=region.maxCellSize, "physical local resolution request satisfied");
  }
  for (const auto& f:local.mesh.faces)
    if (f.b>=0 && local.mesh.cells[f.a].level!=local.mesh.cells[static_cast<size_t>(f.b)].level) coarseFine=true;
  check(maxLevel==5 && minLevel+1<maxLevel && coarseFine, "fixture exercises several levels and coarse/fine interfaces");
  std::reverse(p.regions.begin(),p.regions.end());
  check(sameMesh(local.mesh,buildMesh(p).mesh), "equivalent region order preserves mesh and fingerprint");
  p.regions.push_back(p.regions.front());
  check(sameMesh(local.mesh,buildMesh(p).mesh), "redundant refinement request preserves mesh identity");
  p.regions.pop_back();
  const std::array<double,3> shift{4,-2,8};
  for (size_t d=0;d<3;++d) {
    p.domain.min[d]+=shift[d]; p.domain.max[d]+=shift[d];
    for(auto& r:p.regions) {r.bounds.min[d]+=shift[d];r.bounds.max[d]+=shift[d];}
  }
  const auto shifted=buildMesh(p);
  check(shifted.ok(), "shifted physical requests build");
  if (shifted.ok()) {
    audit(shifted.mesh);
    check(shifted.mesh.fingerprint!=local.mesh.fingerprint, "world position contributes to fingerprint");
    check(shifted.mesh.cells.size()==local.mesh.cells.size() && shifted.mesh.faces.size()==local.mesh.faces.size(), "translation preserves connectivity counts");
    for(size_t i=0;i<std::min(shifted.mesh.cells.size(),local.mesh.cells.size());++i) {
      const auto& a=local.mesh.cells[i];const auto& b=shifted.mesh.cells[i];
      check(a.coordinate==b.coordinate && a.level==b.level && a.volume==b.volume, "translation preserves cell topology and volume");
      for(size_t d=0;d<3;++d) check(a.bounds.min[d]+shift[d]==b.bounds.min[d] && a.bounds.max[d]+shift[d]==b.bounds.max[d], "translated cell bounds consistent");
    }
  }
  auto invalid=uniform();invalid.minCellSize=0;failed(buildMesh(invalid),BuildStatus::Invalid);
  invalid=uniform();invalid.domain.max[1]=NAN;failed(buildMesh(invalid),BuildStatus::Invalid);
  invalid=uniform();invalid.domain.max[1]=invalid.domain.min[1];failed(buildMesh(invalid),BuildStatus::Invalid);
  invalid=uniform();invalid.maxCells=0;failed(buildMesh(invalid),BuildStatus::Invalid);
  invalid=uniform();invalid.maxCellSize=INFINITY;failed(buildMesh(invalid),BuildStatus::Invalid);
  invalid=uniform();invalid.minCellSize=1;failed(buildMesh(invalid),BuildStatus::Invalid);
  invalid=uniform();invalid.maxCells=std::numeric_limits<int64_t>::max();failed(buildMesh(invalid),BuildStatus::Invalid);
  invalid=uniform();invalid.minCellSize=1e-30;failed(buildMesh(invalid),BuildStatus::Invalid);
  invalid=uniform();invalid.regions={{"bad-region",{{0,0,0},{1,1,1}},0.001}};
  const auto badRegion=buildMesh(invalid);failed(badRegion,BuildStatus::Invalid);
  check(badRegion.entityId=="bad-region", "invalid region diagnostic retains physical identity");
  auto budget=uniform();budget.maxCells=63;failed(buildMesh(budget),BuildStatus::BudgetExceeded);
  budget.maxCells=64;check(buildMesh(budget).ok(), "exact deterministic cell budget accepted");
  auto tied=uniform();tied.maxCellSize=2;tied.maxCells=1;
  tied.regions={{"z-region",{{0,0,0},{0.125,0.125,0.125}},0.0625},
                {"a-region",{{0,0,0},{0.125,0.125,0.125}},0.0625}};
  const auto tiedFirst=buildMesh(tied);
  std::reverse(tied.regions.begin(),tied.regions.end());
  const auto tiedReverse=buildMesh(tied);
  failed(tiedFirst,BuildStatus::BudgetExceeded);failed(tiedReverse,BuildStatus::BudgetExceeded);
  check(tiedFirst.entityId=="a-region" && tiedReverse.entityId==tiedFirst.entityId &&
        tiedFirst.message==tiedReverse.message, "equal-target budget diagnostic uses permutation-independent physical identity");
  auto rounded=uniform();rounded.domain={{0,0,0},{1,1,1}};
  rounded.minCellSize=0.3;rounded.maxCellSize=0.3;
  const auto roundedMesh=buildMesh(rounded);
  check(roundedMesh.ok() && roundedMesh.mesh.cells.size()==64, "nondyadic requested target refines to next smaller dyadic level");
  if(roundedMesh.ok()) {
    audit(roundedMesh.mesh);
    for(const auto& c:roundedMesh.mesh.cells)
      check(c.bounds.max[0]-c.bounds.min[0]==0.25 && c.bounds.max[0]-c.bounds.min[0]<rounded.minCellSize,
            "realized dyadic cells may be smaller than minimum requested target");
  }
  // Decimal dyadic targets formerly gained an extra refinement level whenever
  // individually reconstructed physical faces subtracted to slightly above h.
  // Translate the same small cube across widely separated representable origins.
  for(double origin:{0.0,0.000003,1.0,1000000.0,-1000000.0}) {
    MeshPolicy decimal;decimal.domain={{origin,origin,origin},{origin+0.016,origin+0.016,origin+0.016}};
    decimal.maxCellSize=decimal.minCellSize=0.002;decimal.maxCells=512;
    const auto translated=buildMesh(decimal);
    check(translated.ok() && translated.mesh.cells.size()==512,"translated decimal target does not spuriously over-refine or exceed exact budget");
    if(translated.ok())for(const auto& cell:translated.mesh.cells)
      check(cell.level==3,"logical dyadic resolution level independent of world-face subtraction");
  }
  auto genuine=uniform();genuine.domain={{1,1,1},{1.016,1.016,1.016}};
  genuine.maxCellSize=genuine.minCellSize=0.001999;genuine.maxCells=4096;
  check(buildMesh(genuine).mesh.cells.size()==4096,"materially tighter target still causes another dyadic level");
  // Positive finite volume does not establish representable face areas.
  auto extreme=uniform();extreme.domain={{0,0,0},{1e-200,1e200,1e200}};
  extreme.maxCellSize=extreme.minCellSize=1e200;
  failed(buildMesh(extreme),BuildStatus::Invalid);
  extreme.domain.max={1e200,1e-200,1e-200};
  failed(buildMesh(extreme),BuildStatus::Invalid);
  // Subtraction/addition of very unequal bounds need not recover the endpoint.
  extreme.domain={{-1e16,0,0},{1,1,1}};
  extreme.maxCellSize=extreme.minCellSize=1e16;
  const auto unequalBounds=buildMesh(extreme);
  if(unequalBounds.ok()) {
    check(unequalBounds.mesh.cells.size()==1 && unequalBounds.mesh.cells[0].bounds.min==extreme.domain.min &&
          unequalBounds.mesh.cells[0].bounds.max==extreme.domain.max, "complete mesh preserves exact requested outer endpoints");
  } else failed(unequalBounds,BuildStatus::Invalid);
  failed(buildMesh(p,[]{return true;}),BuildStatus::Cancelled);
  int totalCheckpoints=0;
  const auto withHook=buildMesh(localPolicy,[&]{++totalCheckpoints;return false;});
  check(sameMesh(local.mesh,withHook.mesh), "noncancelling execution hook does not change completed mesh");
  // One checkpoint per cell during face generation; all preceding callbacks
  // belong to refinement/balancing. Cancel on the second face-generation cell.
  const int stopAt=totalCheckpoints-static_cast<int>(local.mesh.cells.size())+2;
  int checkpoints=0;
  auto duringFaces=buildMesh(localPolicy,[&]{return ++checkpoints==stopAt;});
  failed(duringFaces,BuildStatus::Cancelled);
  check(checkpoints==stopAt, "cancellation reached face construction after preparation");
  const auto domain=buildMesh(uniform());
  std::vector<uint8_t> occupancy(domain.mesh.cells.size(),1);
  occupancy.front()=0;
  const auto solid=extractActiveMesh(domain.mesh,occupancy);
  check(solid.ok() && !solid.mesh.completeDomain && solid.mesh.cells.size()+1==domain.mesh.cells.size(),
        "solid extraction preserves independent adaptive leaves without a fine raster");
  if(solid.ok()) {
    bool cavity=false;
    for(const auto& f:solid.mesh.faces) {
      check(f.bounds.min[f.axis]==f.center[f.axis] && f.bounds.max[f.axis]==f.center[f.axis],
            "physical patch bounds remain on their plane");
      if(f.b<0 && f.center[f.axis]!=domain.mesh.domain.min[f.axis] &&
          f.center[f.axis]!=domain.mesh.domain.max[f.axis])cavity=true;
    }
    check(cavity,"solid/void interfaces become physical cavity boundaries");
  }
  failed(extractActiveMesh(domain.mesh,std::vector<uint8_t>(occupancy.size(),0)),BuildStatus::Invalid);
  failed(extractActiveMesh(domain.mesh,occupancy,[]{return true;}),BuildStatus::Cancelled);
  // E17 P2 (D-E17-12): the refinement test edge > target + (ulp(min)+ulp(max))
  // *2^-level + 8*eps*edge is decided exactly, never in long double. These two
  // 4 mm cubes have a level-2 edge whose exact excess over the target clears
  // the tolerance by less than one part in 1e16. The old long double test
  // refined to level 3 (512 cells) with binary128, but stopped at level 2 (64
  // cells) with double (MSVC) for the first cube and with x87 and double
  // (Windows w64devkit, MSVC) for the second, whose minimum is 1e-11 m.
  struct NearThreshold {double lo,hi,target;};
  for(const auto& c:{NearThreshold{0x1.6fc522ac3aa6p-9,0x1.be076e8537f2cp-8,0x1.0624dd2f1a9f2p-10},
                     NearThreshold{0x1.66c3a79da2c76p-37,0x1.0624dd3a50bdp-8,0x1.0624dd2f1a9f3p-10}}) {
    MeshPolicy near;near.domain={{c.lo,c.lo,c.lo},{c.hi,c.hi,c.hi}};
    near.maxCellSize=near.minCellSize=c.target;near.maxCells=4096;
    const auto built=buildMesh(near);
    check(built.ok() && built.mesh.cells.size()==512,
          "a target within 1e-16 of the refinement threshold refines the same on every platform (exact test)");
    if(built.ok() && built.mesh.cells.size()!=512)std::cerr<<"near-threshold cube cells="<<built.mesh.cells.size()<<'\n';
  }
  return failures?1:0;
}
