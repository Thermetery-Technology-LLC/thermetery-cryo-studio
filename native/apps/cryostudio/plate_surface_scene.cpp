#include "plate_surface_scene.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>

#include "cryo/plate/viz.hpp"
#include "ui/platelab/slice_heightfield.hpp"

namespace cryostudio::ui {
namespace {
using Vec3 = std::array<double, 3>;
using Color = std::array<float, 3>;
constexpr std::array<std::array<int, 3>, 6> kNeighbors{{
    {-1,0,0}, {1,0,0}, {0,-1,0}, {0,1,0}, {0,0,-1}, {0,0,1}}};

bool representable(const Vec3& p) {
  return std::all_of(p.begin(), p.end(), [](double v) {
    return std::isfinite(v) && std::abs(v) <= std::numeric_limits<float>::max();
  });
}
Vec3 sub(const Vec3& a, const Vec3& b) { return {a[0]-b[0],a[1]-b[1],a[2]-b[2]}; }
Vec3 normal(const Vec3& a, const Vec3& b, const Vec3& c) {
  const auto u=sub(b,a), v=sub(c,a);
  Vec3 n{u[1]*v[2]-u[2]*v[1],u[2]*v[0]-u[0]*v[2],u[0]*v[1]-u[1]*v[0]};
  const double length=std::hypot(n[0],n[1],n[2]);
  if (!std::isfinite(length) || length<=0) return {};
  for (auto& value:n) value/=length;
  return n;
}
Color temperatureColor(double t, double lo, double span) {
  const auto c=cryo::plate::viz::tempColor((t-lo)/span);
  return {static_cast<float>(c[0]),static_cast<float>(c[1]),static_cast<float>(c[2])};
}
SurfaceVertex vertex(const Vec3& point, const Vec3& n, const Color& color) {
  return {{static_cast<float>(point[0]),static_cast<float>(point[1]),static_cast<float>(point[2])},
          {static_cast<float>(n[0]),static_cast<float>(n[1]),static_cast<float>(n[2])},color};
}
void checkCapacity(const SurfaceScene& scene, std::size_t vertices, std::size_t indices) {
  constexpr auto limit=std::numeric_limits<std::uint32_t>::max();
  if (vertices>limit-scene.vertices.size() || indices>limit-scene.indices.size())
    throw std::length_error("Plate surface scene exceeds the GPU index range.");
}
void appendQuad(SurfaceScene& scene, const std::array<Vec3,4>& points,
                const Vec3& n, const Color& color) {
  checkCapacity(scene,4,6);
  const auto first=static_cast<std::uint32_t>(scene.vertices.size());
  for (const auto& point:points) scene.vertices.push_back(vertex(point,n,color));
  scene.indices.insert(scene.indices.end(),{first,first+1,first+2,first,first+2,first+3});
}

bool gridSize(const cryo::PlateSimResult& result, std::size_t& count) {
  const auto& g=result.grid;
  if (g.nx<=0 || g.ny<=0 || g.nz<=0 || !std::isfinite(g.dx) || g.dx<=0 ||
      !representable(g.origin)) return false;
  count=1;
  for (int size:{g.nx,g.ny,g.nz}) {
    if (count>std::numeric_limits<std::size_t>::max()/static_cast<std::size_t>(size)) return false;
    count*=static_cast<std::size_t>(size);
  }
  const Vec3 hi{g.origin[0]+g.nx*g.dx,g.origin[1]+g.ny*g.dx,g.origin[2]+g.nz*g.dx};
  return count==result.solid.size() && representable(hi);
}

void appendVoxels(SurfaceScene& scene, const cryo::PlateSimResult& result, int maxLayers) {
  std::size_t cells=0;
  if (!gridSize(result,cells)) return;
  const auto& g=result.grid;
  const int layers=maxLayers<0?g.nz:std::clamp(maxLayers,1,g.nz);
  const auto index=[&](int i,int j,int k) {
    return static_cast<std::size_t>(i)+static_cast<std::size_t>(g.nx)*
        (static_cast<std::size_t>(j)+static_cast<std::size_t>(g.ny)*static_cast<std::size_t>(k));
  };
  const auto occupied=[&](int i,int j,int k) {
    return i>=0&&i<g.nx&&j>=0&&j<g.ny&&k>=0&&k<layers&&result.solid[index(i,j,k)]!=0;
  };
  // Count before allocation: solid interiors cost no GPU vertices, including large dense grids.
  std::size_t faces=0;
  for (int k=0;k<layers;++k) for (int j=0;j<g.ny;++j) for (int i=0;i<g.nx;++i) {
    if (!occupied(i,j,k)) continue;
    for (const auto& d:kNeighbors) if (!occupied(i+d[0],j+d[1],k+d[2])) ++faces;
  }
  if (faces>std::numeric_limits<std::uint32_t>::max()/6)
    throw std::length_error("Plate surface scene exceeds the GPU index range.");
  checkCapacity(scene,faces*4,faces*6);
  scene.vertices.reserve(scene.vertices.size()+faces*4);
  scene.indices.reserve(scene.indices.size()+faces*6);
  const auto firstIndex=static_cast<std::uint32_t>(scene.indices.size());
  const auto range=cryo::plate::viz::finiteTempRange(result.solid,result.T);
  const double lo=range?(*range)[0]:0;
  const double span=range&&(*range)[1]>(*range)[0]?(*range)[1]-(*range)[0]:1;
  for (int k=0;k<layers;++k) for (int j=0;j<g.ny;++j) for (int i=0;i<g.nx;++i) {
    if (!occupied(i,j,k)) continue;
    const auto cell=index(i,j,k);
    const Color color=temperatureColor(cell<result.T.size()?result.T[cell]:
                                      std::numeric_limits<double>::quiet_NaN(),lo,span);
    const Vec3 base{g.origin[0]+i*g.dx,g.origin[1]+j*g.dx,g.origin[2]+k*g.dx};
    for (int dir=0;dir<6;++dir) {
      const auto& d=kNeighbors[static_cast<std::size_t>(dir)];
      if (occupied(i+d[0],j+d[1],k+d[2])) continue;
      const int axis=dir/2;
      const std::array<int,2> axes=axis==0?std::array<int,2>{1,2}:
                                  axis==1?std::array<int,2>{0,2}:std::array<int,2>{0,1};
      std::array<Vec3,4> points{base,base,base,base};
      for (auto& p:points) if (dir%2) p[axis]+=g.dx;
      points[1][axes[0]]+=g.dx;
      points[2][axes[0]]+=g.dx; points[2][axes[1]]+=g.dx;
      points[3][axes[1]]+=g.dx;
      const int canonicalSign=axis==1?-1:1;
      if (canonicalSign!=(dir%2?1:-1)) std::swap(points[1],points[3]);
      const Vec3 n{static_cast<double>(d[0]),static_cast<double>(d[1]),static_cast<double>(d[2])};
      appendQuad(scene,points,n,color);
    }
  }
  if (scene.indices.size()>firstIndex) {
    SurfaceDraw draw;
    draw.firstIndex=firstIndex;
    draw.indexCount=static_cast<std::uint32_t>(scene.indices.size()-firstIndex);
    draw.center={g.origin[0]+g.nx*g.dx*0.5,g.origin[1]+g.ny*g.dx*0.5,
                 g.origin[2]+layers*g.dx*0.5};
    scene.draws.push_back(draw);
  }
}

void appendCad(SurfaceScene& scene, const std::vector<CadSurfaceRef>& surfaces) {
  constexpr std::array<float,4> visible{100.0f/255,128.0f/255,156.0f/255,0.55f};
  for (const auto& surface:surfaces) {
    if (!surface.positions) continue;
    auto rgba=surface.tint.value_or(visible);
    if (!surface.tint && surface.ghost) rgba[3]=0.12f;
    for (std::size_t a=0;a<rgba.size();++a)
      rgba[a]=std::isfinite(rgba[a])?std::clamp(rgba[a],0.0f,1.0f):visible[a];
    if (rgba[3]<=0) continue;
    SurfaceDraw draw;
    draw.firstIndex=static_cast<std::uint32_t>(scene.indices.size());
    draw.rgba=rgba;
    draw.translucent=rgba[3]<1;
    Vec3 lo{std::numeric_limits<double>::infinity(),std::numeric_limits<double>::infinity(),
             std::numeric_limits<double>::infinity()};
    Vec3 hi{-lo[0],-lo[1],-lo[2]};
    const auto& p=*surface.positions;
    for (std::size_t o=0;o+8<p.size();o+=9) {
      const std::array<Vec3,3> points{{{p[o],p[o+1],p[o+2]},
                                     {p[o+3],p[o+4],p[o+5]},
                                     {p[o+6],p[o+7],p[o+8]}}};
      if (!representable(points[0])||!representable(points[1])||!representable(points[2])) continue;
      const auto n=normal(points[0],points[1],points[2]);
      if (n==Vec3{}) continue;
      checkCapacity(scene,3,3);
      const auto first=static_cast<std::uint32_t>(scene.vertices.size());
      for (const auto& point:points) {
        scene.vertices.push_back(vertex(point,n,{1,1,1}));
        for (int a=0;a<3;++a) {lo[a]=std::min(lo[a],point[a]);hi[a]=std::max(hi[a],point[a]);}
      }
      scene.indices.insert(scene.indices.end(),{first,first+1,first+2});
    }
    draw.indexCount=static_cast<std::uint32_t>(scene.indices.size()-draw.firstIndex);
    if (draw.indexCount==0) continue;
    for (int a=0;a<3;++a) draw.center[a]=(lo[a]+hi[a])*0.5;
    scene.draws.push_back(draw);
  }
}

void appendAdaptivePatches(SurfaceScene& scene, const cryo::AdaptivePlateField& field) {
  double lo=std::numeric_limits<double>::infinity(),hi=-lo;
  for(const auto& cell:field.cells) if(!cell.excluded&&std::isfinite(cell.temperature)) {
    lo=std::min(lo,cell.temperature);hi=std::max(hi,cell.temperature);
  }
  const double span=hi>lo?hi-lo:1;
  const auto firstIndex=static_cast<uint32_t>(scene.indices.size());
  for(const auto& patch:field.patches) {
    if(patch.a>=field.cells.size() || patch.b < -1 ||
       (patch.b>=0 && static_cast<size_t>(patch.b)>=field.cells.size()) || patch.axis>2 ||
       (patch.direction!=-1&&patch.direction!=1) || !representable(patch.min) ||
       !representable(patch.max)) continue;
    const bool aSolid=!field.cells[patch.a].excluded;
    const bool bSolid=patch.b>=0 && static_cast<size_t>(patch.b)<field.cells.size() &&
                      !field.cells[static_cast<size_t>(patch.b)].excluded;
    if(aSolid==bSolid) continue; // no duplicate interior/contact surfaces
    const int sign=aSolid?patch.direction:-patch.direction;
    const double t=aSolid?patch.traceA:patch.traceB;
    const size_t axis=patch.axis;
    const std::array<size_t,2> axes=axis==0?std::array<size_t,2>{1,2}:
                                   axis==1?std::array<size_t,2>{0,2}:std::array<size_t,2>{0,1};
    if(patch.min[axis]!=patch.max[axis] || !(patch.max[axes[0]]>patch.min[axes[0]]) ||
       !(patch.max[axes[1]]>patch.min[axes[1]])) continue;
    std::array<Vec3,4> points{patch.min,patch.min,patch.max,patch.min};
    points[1][axes[0]]=patch.max[axes[0]];
    points[3][axes[1]]=patch.max[axes[1]];
    const int canonicalSign=axis==1?-1:1;
    if(canonicalSign!=sign) std::swap(points[1],points[3]);
    Vec3 n{};n[axis]=sign;
    appendQuad(scene,points,n,temperatureColor(t,lo,span));
  }
  if(scene.indices.size()>firstIndex) {
    SurfaceDraw draw;draw.firstIndex=firstIndex;
    draw.indexCount=static_cast<uint32_t>(scene.indices.size()-firstIndex);
    for(size_t a=0;a<3;++a) draw.center[a]=field.domainMin[a]+(field.domainMax[a]-field.domainMin[a])*0.5;
    scene.draws.push_back(draw);
  }
}
}  // namespace

SurfaceScene buildPlateSurfaceScene(const cryo::PlateSimResult* result,
    const std::vector<CadSurfaceRef>& surfaces, PlateSurfaceMode mode, int maxLayers) {
  SurfaceScene scene;
  scene.ambient=mode==PlateSurfaceMode::CadPreview?0.35f:0.32f;
  if (result&&mode!=PlateSurfaceMode::CadPreview) {
    if(result->adaptive) appendAdaptivePatches(scene,*result->adaptive);
    else appendVoxels(scene,*result,maxLayers);
  }
  if (mode!=PlateSurfaceMode::Temperature) appendCad(scene,surfaces);
  return scene;
}

SurfaceScene buildPlateHeightfieldScene(const HeightfieldMesh& mesh,
    const std::optional<std::array<double,2>>& colorRange) {
  SurfaceScene scene;
  scene.ambient=0.35f;
  if (mesh.cols<2||mesh.rows<2||mesh.stride<=0||mesh.sourceCols<=0||mesh.sourceRows<=0||
      !mesh.heightRange||!std::isfinite((*mesh.heightRange)[0])||
      !std::isfinite((*mesh.heightRange)[1])||static_cast<std::size_t>(mesh.cols)>
      mesh.temps.size()/static_cast<std::size_t>(mesh.rows)) return scene;
  const double lo=colorRange?(*colorRange)[0]:0;
  const double span=colorRange&&(*colorRange)[1]>(*colorRange)[0]?(*colorRange)[1]-(*colorRange)[0]:1;
  for (int r=0;r+1<mesh.rows;++r) for (int c=0;c+1<mesh.cols;++c) {
    const std::array<Vec3,4> points{heightfieldVertex(mesh,c,r),heightfieldVertex(mesh,c+1,r),
                                   heightfieldVertex(mesh,c+1,r+1),heightfieldVertex(mesh,c,r+1)};
    if (!std::all_of(points.begin(),points.end(),representable)) continue;
    const auto n=normal(points[0],points[1],points[3]);
    if (n==Vec3{}) continue;
    const auto at=[&](int x,int y) {return static_cast<double>(mesh.temps[
        static_cast<std::size_t>(y)*static_cast<std::size_t>(mesh.cols)+static_cast<std::size_t>(x)]);};
    const double mean=(at(c,r)+at(c+1,r)+at(c,r+1)+at(c+1,r+1))*0.25;
    appendQuad(scene,points,n,temperatureColor(mean,lo,span));
  }
  if (!scene.indices.empty()) {
    SurfaceDraw draw;
    draw.indexCount=static_cast<std::uint32_t>(scene.indices.size());
    scene.draws.push_back(draw);
  }
  return scene;
}
}  // namespace cryostudio::ui
