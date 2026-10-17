#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

#include "cryo/app/loadmap.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/voxelize.hpp"
#include "cryo/types.hpp"
#include "warnings_registry.hpp"
#include "render3d.hpp"
#include "ui/platelab/region_editor_model.hpp"
#include "ui/platelab/plate_warning_codes.hpp"

namespace {
int failures = 0;
void check(bool ok, const char* message) {
  if (!ok) { ++failures; std::fprintf(stderr, "FAIL: %s\n", message); }
}
bool near(double a, double b) { return std::abs(a-b) < 1e-12; }
using namespace cryostudio::ui;
using Vec3 = std::array<double, 3>;

void testPickEngineAgreement() {
  cryo::VoxelGridInfo grid;
  grid.nx = 60; grid.ny = 60; grid.nz = 8; grid.dx = 0.001;
  grid.origin = {-0.03, -0.03, 0.012};
  const std::vector<std::uint8_t> solid(60 * 60 * 8, 1);
  const std::array<int, 3> dims{grid.nx, grid.ny, grid.nz};
  int agreements = 0;
  for (int dir = 0; dir < 6; ++dir) {
    const auto axes = loadFaceInPlaneAxes(dir);
    for (int u = 0; u < 7; ++u) for (int v = 0; v < 7; ++v) {
      Vec3 point = grid.origin;
      point[axes[0]] += (u + 0.5) * grid.dx;
      point[axes[1]] += (v + 0.5) * grid.dx;
      if (dir % 2) point[dir / 2] += dims[dir / 2] * grid.dx;
      Vec3 from = point, ray{};
      from[dir / 2] += dir % 2 ? 1 : -1;
      ray[dir / 2] = dir % 2 ? -1 : 1;
      const auto pick = cryostudio::pickVoxelFace(from, ray, grid, solid, -1);
      const auto load = loadFromPick(dir, point, grid.origin, 0.5, 0.5, 30);
      const auto result = checkLoadPlacement(grid, solid, grid.origin, point, load);
      check(pick.dir == dir, "ray entered the analytic face");
      check(result.ok && result.pickedCell == pick.cell && result.chargedCells.size() == 1 &&
                result.chargedCells.front() == pick.cell, "picked cell equals engine charge cell");
      if (result.ok && result.pickedCell == pick.cell) ++agreements;
    }
  }
  check(agreements == 294, "all 294 sample-plate ray placements agree");

  cryo::VoxelGridInfo overhang;
  overhang.nx = 1; overhang.ny = 1; overhang.nz = 3; overhang.dx = 0.001;
  const std::vector<std::uint8_t> shelf{1,0,1};
  const Vec3 point{0.0005,0.0005,0.002};
  const auto load = loadFromPick(4, point, {}, 0.5, 0.5, 30);
  const auto refused = checkLoadPlacement(overhang, shelf, {}, point, load);
  check(!refused.ok && refused.pickedCell == 2 && refused.chargedCells.front() == 0,
        "recessed underside behind overhang refuses before authoring");
  check(refused.reason == "Load not placed: this surface is behind an overhang or is unresolved at the "
        "current voxel size. The engine would charge a different surface. Choose an "
        "outer face or a finer voxel size.", "overhang refusal is pinned");

  // Body augmentation moves grid Z down; a +x load keeps the original plate datum.
  cryo::VoxelGridInfo shifted = grid;
  shifted.nz = 10; shifted.origin[2] -= 0.002;
  std::vector<std::uint8_t> augmented(60*60*10, 1);
  const Vec3 side{0.03,-0.0295,0.0125};
  const auto sideLoad = loadFromPick(1, side, grid.origin, 0.5, 0.5, 30);
  const auto shiftedResult = checkLoadPlacement(shifted, augmented, grid.origin, side, sideLoad);
  check(shiftedResult.ok && shiftedResult.pickedCell / (60*60) == 2,
        "side-face authoring compensates augmented grid datum");
}

void testActualSampleAndRecessedOverlay() {
  const auto mesh = cryo::plate::generateSamplePlate();
  const auto preview = buildPlacementPreview(mesh,0.001,{},nullptr,nullptr,std::nullopt,std::nullopt);
  check(preview.ok,"actual sample plate voxelizes for placement preview");
  if (!preview.ok) return;
  const auto& grid=preview.grid;
  check(preview.solidCount < static_cast<std::int64_t>(grid.solid.size()),
        "sample test includes the five channel voids, not a solid box");
  const auto cad=buildCadPlan(&mesh,{},{});
  const std::array<int,3> dims{grid.nx,grid.ny,grid.nz};
  int agreements=0;
  for (int dir=0;dir<6;++dir) {
    const auto axes=loadFaceInPlaneAxes(dir);
    for (int u=0;u<7;++u) for (int v=0;v<7;++v) {
      Vec3 from=grid.origin,ray{};
      const int iu=(u*(dims[axes[0]]-1))/6,iv=(v*(dims[axes[1]]-1))/6;
      from[axes[0]]+=(iu+0.5)*grid.dx; from[axes[1]]+=(iv+0.5)*grid.dx;
      from[dir/2]+=dir%2?dims[dir/2]*grid.dx+1:-1;
      ray[dir/2]=dir%2?-1:1;
      const auto cadHit=pickCadSurfaces(cad.surfaces,from,ray);
      const auto voxelHit=cryostudio::pickVoxelFace(from,ray,grid,grid.solid,-1);
      check(cadHit.hit&&cadHit.dir==dir&&voxelHit.dir==dir,"sample CAD and voxel rays enter same face");
      if (!cadHit.hit) continue;
      const auto load=loadFromPick(cadHit.dir,cadHit.point,grid.origin,0.5,0.5,30);
      const auto charged=checkLoadPlacement(grid,grid.solid,grid.origin,cadHit.point,load);
      check(charged.ok&&charged.pickedCell==voxelHit.cell&&charged.chargedCells.size()==1&&
            charged.chargedCells[0]==voxelHit.cell,"actual sample CAD pick matches engine charge");
      if (charged.ok&&charged.pickedCell==voxelHit.cell) ++agreements;
    }
  }
  check(agreements==294,"294 actual five-channel sample CAD rays agree with engine");

  CadRayHit dragStart,dragEnd;
  dragStart.hit=dragEnd.hit=true; dragStart.dir=dragEnd.dir=5;
  dragStart.point={0.01,0.01,0.008}; dragEnd.point={0.02,0.02,0.008};
  const Pick3dOwner plateOwner{PickOwnerKind::Plate,-1,{}};
  const auto gesture=placementGesture(dragStart,dragEnd,plateOwner,plateOwner,5,5);
  const auto dragLoad=loadFromPick(5,gesture.point,grid.origin,gesture.widthMm,gesture.heightMm,30);
  const auto probePoints=loadGestureProbePoints(gesture,dragStart,dragEnd,dragLoad,grid.origin,grid.dx);
  check(gesture.dragged&&probePoints[1][0]<0.02&&probePoints[1][1]<0.02,
        "drag endpoint on a grid boundary probes inside its authored rectangle");
  for (const auto& point:probePoints)
    check(checkLoadPlacement(grid,grid.solid,grid.origin,point,dragLoad).ok,
          "10mm-to-20mm grid-aligned drag places successfully");
  const auto clickGesture=placementGesture(dragStart,dragStart,plateOwner,plateOwner,5,5);
  const auto clickProbes=loadGestureProbePoints(clickGesture,dragStart,dragStart,dragLoad,grid.origin,grid.dx);
  check(clickProbes[0]==dragStart.point,"click preserves raw CAD pick for agreement check");

  cryo::plate::VoxelGrid recessed;
  recessed.nx=2; recessed.ny=1; recessed.nz=3; recessed.dx=0.001;
  recessed.solid={1,0,1,1,1,1};
  const std::array<Vec3,2> bounds{{{0,0,0},{0.002,0.001,0.003}}};
  const auto load=loadFromPick(4,{0.0015,0.0005,0.001},{},0.5,0.5,30);
  const auto quads=placementQuads(bounds,{}, {load},nullptr,&recessed);
  check(quads.size()==1,"one resolved recessed face produces one tinted quad");
  if (!quads.empty()) for (const auto& point:quads.front().points)
    check(near(point[2],0.001),"recessed underside tint uses actual 1mm face, never bbox 0mm");
  check(placementQuads(bounds,{}, {load}).empty(),"no valid voxel preview means no fabricated face tint");
  auto spanning=load; spanning.x=0; spanning.w=0.002;
  const auto stepped=placementQuads(bounds,{}, {spanning},nullptr,&recessed);
  check(stepped.size()==2&&near(stepped[0].points[0][2],0)&&near(stepped[1].points[0][2],0.001),
        "stepped underside retains both realized face depths");

  cryo::SourceBodySpec huge;
  huge.id="legacy box"; huge.w=0.02; huge.d=0.02; huge.h=1000; huge.power=100;
  const auto capped=buildPlacementPreview(mesh,0.001,{huge},nullptr,nullptr,std::nullopt,std::nullopt);
  check(!capped.ok&&capped.error.find("total-cell cap")!=std::string::npos,
        "passive preview refuses huge legacy box before allocation");
  huge.h=std::numeric_limits<double>::max();
  const auto overflow=buildPlacementPreview(mesh,0.001,{huge},nullptr,nullptr,std::nullopt,std::nullopt);
  check(!overflow.ok,"preview rejects layer quotient overflow before integral conversion");
  const auto tinyPlate=cryo::plate::makeBoxMesh({0,0,0},{0.004,0.004,0.002});
  huge.w=huge.d=0.004; huge.h=0.002;
  const auto solidCapped=buildPlacementPreview(tinyPlate,0.001,{huge},nullptr,nullptr,std::nullopt,40);
  check(!solidCapped.ok&&solidCapped.error.find("solid-cell cap")!=std::string::npos,
        "preview enforces post-augmentation solid cap for legacy boxes");

  huge.h=0.001; huge.x=1e300;
  check(!buildPlacementPreview(tinyPlate,0.001,{huge},nullptr,nullptr,{},{}).ok,
        "preview rejects finite unrepresentable analytic coordinates before integer casts");
  cryo::SourceBodySpec tagged; tagged.id="component"; tagged.component=0;
  tagged.x=std::numeric_limits<double>::quiet_NaN();
  const std::vector<cryo::TriangleMesh> components{
      cryo::plate::makeBoxMesh({0,0,-0.001},{0.002,0.002,0})};
  check(buildPlacementPreview(tinyPlate,0.001,{tagged},&components,nullptr,{},{}).ok,
        "component preview ignores stale analytic dimensions and uses its resolved mesh");
  check(!buildPlacementPreview(tinyPlate,0.001,{tagged,huge},&components,nullptr,{},{}).ok,
        "mixed component/box preview also guards analytic coordinate casts");
  huge.x=huge.w=std::numeric_limits<double>::max();
  check(!buildPlacementPreview(tinyPlate,0.001,{huge},nullptr,nullptr,{},{}).ok,
        "preview rejects overflowing footprint endpoint sums");

  cryo::IhsBlockSpec ihs{0,0,0.002,0.002,1};
  const auto withIhs=buildPlacementPreview(tinyPlate,0.001,{},nullptr,nullptr,{},{},ihs);
  check(withIhs.ok&&withIhs.grid.nz==3&&near(withIhs.grid.origin[2],-0.001),
        "placement preview includes the realized IHS slab and shifted grid datum");
  if (withIhs.ok) {
    const Vec3 covered{0.0005,0.0005,0}, exposed{0.0035,0.0035,0};
    const auto coveredLoad=loadFromPick(4,covered,{},0.5,0.5,30);
    check(!checkLoadPlacement(withIhs.grid,withIhs.grid.solid,{},covered,coveredLoad).ok,
          "plate underside occluded by IHS refuses because engine charges slab instead");
    check(checkLoadPlacement(withIhs.grid,withIhs.grid.solid,{},exposed,
                            loadFromPick(4,exposed,{},0.5,0.5,30)).ok,
          "exposed plate underside outside IHS still agrees with engine");
    const auto tint=placementQuads({Vec3{0,0,0},Vec3{0.004,0.004,0.002}}, {},
                                   {coveredLoad},nullptr,&withIhs.grid);
    check(!tint.empty()&&near(tint[0].points[0][2],-0.001),
          "IHS-covered load tint uses the actual slab underside");
  }
  check(!buildPlacementPreview(tinyPlate,0.001,{tagged},&components,nullptr,{},{},ihs).ok,
        "preview refuses IHS plus source bodies consistently with solve");
  ihs.thicknessMm=1e300;
  check(!buildPlacementPreview(tinyPlate,0.001,{},nullptr,nullptr,{},{},ihs).ok,
        "passive IHS preview caps layers before allocation or integer conversion");
  ihs.thicknessMm=1; ihs.x=1e300;
  check(!buildPlacementPreview(tinyPlate,0.001,{},nullptr,nullptr,{},{},ihs).ok,
        "IHS preview guards unrepresentable footprint coordinates");
}

void testRegionTransitions() {
  cryo::SourceBodySpec body;
  body.id="gpu"; body.x=0.01; body.y=0.02; body.w=0.02; body.d=0.03; body.h=0.01;
  body.power=100;
  const Vec3 datum{0.03,-0.02,0.04};
  for (int dir=0; dir<6; ++dir) {
    Vec3 point{datum[0]+body.x+0.01,datum[1]+body.y+0.015,datum[2]-0.005};
    const int a=dir/2;
    if (a==0) point[a]=datum[a]+body.x+(dir%2?body.w:0);
    if (a==1) point[a]=datum[a]+body.y+(dir%2?body.d:0);
    if (a==2) point[a]=datum[a]-(dir%2?0:body.h);
    const auto r=regionFromPick(body,dir,point,datum,4,6,1,60);
    const std::array<double,3> pos{r.x,r.y,r.z}, size{r.w,r.d,r.h};
    const auto axes=loadFaceInPlaneAxes(dir);
    check(near(size[a],0.001) && near(size[axes[0]],0.004) && near(size[axes[1]],0.006),
          "all six region face dimensions map to ascending axes");
    const bool high=a==2?dir%2==0:dir%2==1;
    const std::array<double,3> ext{body.w,body.d,body.h};
    check(near(pos[a],high?ext[a]-0.001:0),"region depth lies inside the clicked face");
  }
  cryo::HeatRegionSpec r{"hot",0.001,0.002,0,0.004,0.006,0.001,60};
  const auto projected=withRegionFace(r,5,1,body);
  check(near(projected.x,0.019) && near(projected.y,0.001) && near(projected.z,0.002) &&
        near(projected.w,0.001) && near(projected.d,0.004) && near(projected.h,0.006),
        "region face reprojection preserves u/v geometry");
  const auto snapped=withRegionGeom(r,RegionGeomField::X,18.3,body);
  check(near(snapped.x,0.016),"region typed geometry snaps before clamp");
  const auto thin=withRegionGeom(r,RegionGeomField::H,0.3,body);
  check(near(thin.h,0.0003),"thin region depth retains sub-snap authoring precision");
  auto copies=withDuplicatedRegion({r},0,body);
  check(near(copies.back().x,0.007)&&copies.back().id=="hot copy","duplicate tiles right");
  copies=withDuplicatedRegion(copies,0,body);
  check(copies.back().id=="hot copy 2","duplicate id is unique");
  r.x=0.016;
  copies=withDuplicatedRegion({r},0,body);
  check(near(copies.back().x,0.016)&&near(copies.back().y,0.004),"duplicate falls back +2/+2");
  auto normalized=cryo::app::normalizeRegionIds({{}, {}, {"region 1"}});
  check(!normalized[0].id.empty()&&!normalized[1].id.empty()&&normalized[0].id!=normalized[1].id,
        "empty ids normalized before persistence");
  body.regions={r};
  check(regionAdvisory(body,0.002)==
        "A region is thinner than one voxel and may receive no cells. Use the voxel-size offer. "
        "Region watts partition body power; the remaining watts heat the rest of the body.",
        "advisory text and join order pinned");
  body.regions[0].power=150;
  check(regionAdvisory(body,0.002).find("Region power exceeds body power;")==0,
        "oversubscribed warning comes first");

  cryo::TriangleMesh component;
  component.positions={0,0,0.05f,0,0,0.06f};
  body.component=0;
  const std::vector<cryo::TriangleMesh> components{component};
  const auto componentDatum=sourceBodyRegionDatum(body,datum,&components);
  check(componentDatum[0]==datum[0]&&componentDatum[1]==datum[1]&&componentDatum[2]==double(0.06f),
        "component region uses its actual top Z and the shared plate XY datum");
  const auto quads=placementQuads({datum,{0.1,0.1,0.05}}, {body},{},&components);
  check(quads.size()==6&&near(quads[5].points[0][2],double(0.06f)-r.z),"region overlay shares component datum");
  const std::vector<int> hidden{0};
  check(placementQuads({datum,{0.1,0.1,0.05}},{body},{},&components,nullptr,&hidden).empty(),
        "hidden component regions do not float in an empty CAD viewport");
  check(placementQuads({datum,{0.1,0.1,0.05}},{body},{}).empty(),
        "missing component regions have no fabricated analytic overlay");
  const std::vector<cryo::TriangleMesh> emptyComponents{cryo::TriangleMesh{}};
  check(placementQuads({datum,{0.1,0.1,0.05}},{body},{},&emptyComponents).empty(),
        "unresolved empty component regions have no overlay");

  CadRayHit start, end;
  start.hit=end.hit=true; start.dir=end.dir=5;
  start.point={0.01,0.02,0.03}; end.point={0.016,0.024,0.03};
  const Pick3dOwner owner{PickOwnerKind::SourceBody,0,"gpu"};
  const auto drag=placementGesture(start,end,owner,owner,5,5);
  check(drag.valid && near(drag.widthMm,6) && near(drag.heightMm,4) &&
        near(drag.point[0],0.013) && near(drag.point[1],0.022),"drag rectangle uses same-face midpoint");
  const auto click=placementGesture(start,start,owner,owner,5,3);
  check(click.valid && click.widthMm==5 && click.heightMm==3,"click uses authored default dimensions");
  end.point[2]+=0.002;
  check(!placementGesture(start,end,owner,owner,5,5).valid,"drag across stepped face cancels");
  cryo::HeatSourceRect bottom, side, top;
  side.face=cryo::LoadFaceDir::PosX; top.face=cryo::LoadFaceDir::PosZ;
  check(planarSourceSelection({0,1,2},{bottom,side,top})==std::set<int>({0,2}),
        "2D marquee and rigid drag exclude side-face sources");
}
}
int main() {
  testPickEngineAgreement(); testActualSampleAndRecessedOverlay(); testRegionTransitions();
  for (const auto code : {cryostudio::ui::kRegionEmpty, cryostudio::ui::kRegionOverlap,
                          cryostudio::ui::kRegionOversubscribed, cryostudio::ui::kLoadFaceUnsupported,
                          cryostudio::ui::kLoadFootprintQuantized, cryostudio::ui::kLoadFaceUnwetted})
    check(cryo::isRegisteredCode(std::string(code)), "new placement warning constant is registered");
  return failures ? 1 : 0;
}
