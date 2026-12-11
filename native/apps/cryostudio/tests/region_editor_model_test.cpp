#include <array>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/app/loadmap.hpp"
#include "cryo/app/plate_geometry.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "cryo/plate/voxelize.hpp"
#include "cryo/types.hpp"
#include "warnings_registry.hpp"
#include "render3d.hpp"
#include "ui/platelab/placement_preview.hpp"
#include "ui/platelab/region_editor_model.hpp"
#include "ui/platelab/plate_warning_codes.hpp"
#include "ui/platelab/results_panel_model.hpp"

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

  // M6 (i), whole rectangle: a die hangs under the MIDDLE column of a 3x1x2 plate. The picked
  // column (plate underside, k = 1) agrees with the engine, but the rect's middle column charges
  // the die's underside (k = 0) — the engine would refuse SOURCE_BODY_RECT_OVERLAP.
  cryo::VoxelGridInfo hanging;
  hanging.nx = 3; hanging.ny = 1; hanging.nz = 2; hanging.dx = 0.001;
  const std::vector<std::uint8_t> underDie{0,1,0, 1,1,1};
  const std::vector<std::int32_t> dieOwner{0,2,0, 0,0,0};
  cryo::HeatSourceRect across;
  across.w = 0.003; across.d = 0.001; across.power = 30; across.face = cryo::LoadFaceDir::NegZ;
  const Vec3 plateUnderside{0.0005, 0.0005, 0.001};
  const auto unowned = checkLoadPlacement(hanging, underDie, {}, plateUnderside, across);
  check(unowned.ok && unowned.pickedCell == 3 && unowned.chargedCells.size() == 3,
        "the picked column alone agrees with the engine walk");
  const auto owned = checkLoadPlacement(hanging, underDie, {}, plateUnderside, across, &dieOwner);
  check(!owned.ok && owned.reason ==
            "Load not placed: part of the rectangle would land on a source body or the IHS slab, "
            "not on the picked face. Keep the rectangle on one exposed face.",
        "a rect whose middle column reaches a die refuses at authoring time (pinned)");
  // A deeper plate skyline is the plate's own face: same owner, still legal.
  const std::vector<std::uint8_t> pedestal{1,0,1, 1,1,1};
  const std::vector<std::int32_t> plateOnly(6, 0);
  check(checkLoadPlacement(hanging, pedestal, {}, {0.0005,0.0005,0.0}, across, &plateOnly).ok,
        "a recessed plate column under the rect stays a legal skyline");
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
  const auto gesture=placementGesture(dragStart,dragEnd,plateOwner,plateOwner,5,5,true);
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
  const auto bare=placementQuads(bounds,{}, {load});
  check(bare.size()==1&&bare[0].outlineOnly,
        "no valid voxel preview: the authored rectangle is outlined, never tinted as contact area");
  const cryo::IhsBlockSpec slab{0,0,.002,.001,.5};
  auto slabLoad=load;slabLoad.x=0;slabLoad.y=0;slabLoad.w=.002;slabLoad.d=.001;
  check(plateFaceSourceIndices({slabLoad},4,bounds,slab).empty(),
        "plate-face diagram cannot fuse an IHS underside attachment with the bare plate face");
  const auto slabQuads=placementQuads(bounds,{}, {slabLoad},nullptr,&recessed,nullptr,nullptr,slab);
  check(slabQuads.size()==1 && !slabQuads[0].outlineOnly,
        "IHS attachment produces one actual authored slab footprint without duplicate voxel tint");
  if(!slabQuads.empty())for(const auto& point:slabQuads[0].points)
    check(point[2]==-.0005,"IHS load anchor uses exact half-mm thickness independent of one-mm preview voxels");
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
  check(!solidCapped.ok&&solidCapped.error.find("cell caps")!=std::string::npos,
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
    check(withIhs.cellOwner.size()==withIhs.grid.solid.size()&&withIhs.cellOwner[0]==1&&
          withIhs.cellOwner[static_cast<std::size_t>(3*4*4-1)]==0,
          "IHS preview owns its slab cells (1) apart from the plate (0)");
    auto acrossSlab=loadFromPick(4,exposed,{},0.5,0.5,30);
    acrossSlab.x=acrossSlab.y=0; acrossSlab.w=acrossSlab.d=0.004;
    check(checkLoadPlacement(withIhs.grid,withIhs.grid.solid,{},exposed,acrossSlab).ok&&
          !checkLoadPlacement(withIhs.grid,withIhs.grid.solid,{},exposed,acrossSlab,
                              &withIhs.cellOwner).ok,
          "a rect from the exposed underside across the IHS slab refuses");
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
  // M6 (ii): every face's region, all six fields in metres (x, y, z = depth below the top, w,
  // d, h) for a centre pick with 4 x 6 mm in-plane and a 1 mm thickness along the normal.
  const std::array<std::array<double,6>,6> want{{
      {0,     0.013, 0.002, 0.001, 0.004, 0.006},   // -x
      {0.019, 0.013, 0.002, 0.001, 0.004, 0.006},   // +x
      {0.008, 0,     0.002, 0.004, 0.001, 0.006},   // -y
      {0.008, 0.029, 0.002, 0.004, 0.001, 0.006},   // +y
      {0.008, 0.012, 0.009, 0.004, 0.006, 0.001},   // -z: the bottom face, 9 mm below the top
      {0.008, 0.012, 0,     0.004, 0.006, 0.001}}}; // +z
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
    const auto& e=want[static_cast<std::size_t>(dir)];
    check(near(r.x,e[0])&&near(r.y,e[1])&&near(r.z,e[2])&&near(r.w,e[3])&&near(r.d,e[4])&&
          near(r.h,e[5])&&r.id=="region"&&r.power==60,
          "regionFromPick pins exact mm, id and watts on every face");
  }
  // Exact picks on +z are bounded to the body, including points near either edge.
  const auto topPick=[&](double xOffset) {
    return regionFromPick(body,5,{datum[0]+body.x+xOffset,datum[1]+body.y+0.015,datum[2]},
                          datum,4,6,1,60);
  };
  check(near(topPick(0.0102).x,0.0082),"exact pick position survives");
  check(near(topPick(0.0005).x,0),"pick at the low edge clamps to x = 0");
  check(near(topPick(body.w-0.0005).x,0.016),"pick at the high edge clamps to w - 4 mm");
  cryo::HeatRegionSpec r{"hot",0.001,0.002,0,0.004,0.006,0.001,60};
  const auto projected=withRegionFace(r,5,1,body);
  check(near(projected.x,0.019) && near(projected.y,0.001) && near(projected.z,0.002) &&
        near(projected.w,0.001) && near(projected.d,0.004) && near(projected.h,0.006),
        "region face reprojection preserves u/v geometry");
  const auto snapped=withRegionGeom(r,RegionGeomField::X,18.3,body);
  check(near(snapped.x,0.016),"region typed geometry clamps to w - region width");
  const auto thin=withRegionGeom(r,RegionGeomField::H,0.3,body);
  check(near(thin.h,0.0003),"thin region depth retains sub-snap authoring precision");
  // withRegionGeom's whole ladder, mirroring withBodyGeom's (loadmap_test).
  const auto typed=[&](RegionGeomField f, double mm) { return withRegionGeom(r,f,mm,body); };
  check(near(typed(RegionGeomField::X,7.3).x,0.0073),"typed x retains precision");
  check(near(typed(RegionGeomField::Y,-5).y,0)&&near(typed(RegionGeomField::Y,100).y,0.024),
        "typed y clamps to [0, d - region d]");
  check(near(typed(RegionGeomField::Z,2.3).z,0.0023)&&near(typed(RegionGeomField::Z,100).z,0.009),
        "typed depth is unsnapped and clamps to h - region h");
  check(near(typed(RegionGeomField::W,0.1).w,0.0001)&&
        near(typed(RegionGeomField::W,100).w,0.019),"typed w retains precision and respects bounds");
  check(near(typed(RegionGeomField::D,100).d,0.028),"typed d clamps to body d - region y");
  check(near(typed(RegionGeomField::H,0.05).h,0.00005)&&near(typed(RegionGeomField::H,100).h,0.01),
        "typed h retains precision and clamps to body h");
  auto wide=r; wide.w=0.0043;
  check(near(withRegionGeom(wide,RegionGeomField::X,18.3,body).x,0.0157),
        "typed x clamps exactly at the body boundary");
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
  check(regionAdvisory(body,0.002)==
        "Region power exceeds body power; the solve will refuse this body. "
        "A region is thinner than one voxel and may receive no cells. Use the voxel-size offer. "
        "Region watts partition body power; the remaining watts heat the rest of the body.",
        "oversubscribed warning comes first, whole string pinned");
  // M6 (v): every sentence at once, in the fixed join order. "a" pokes out of the 20 mm body
  // and is thinner than a voxel; "b" overlaps it; 80 + 30 W exceed the 100 W body; the region
  // cell counts say "b" misses the (component) outline.
  auto mixed=body;
  mixed.regions={{"a",0.018,0,0,0.004,0.004,0.001,80},
                 {"b",0.019,0.001,0,0.004,0.004,0.004,30}};
  check(regionAdvisory(mixed,0.002)==
        "Region power exceeds body power; the solve will refuse this body. "
        "A region extends outside the body; only resolved body cells can receive heat. "
        "Regions overlap; shared voxel cells will cause the solve to refuse. "
        "A region is thinner than one voxel and may receive no cells. Use the voxel-size offer. "
        "Region watts partition body power; the remaining watts heat the rest of the body.",
        "all five bbox sentences pinned in fixed join order");
  const std::vector<std::int64_t> outlineCells{4,0};
  check(regionAdvisory(mixed,0.002,&outlineCells)==regionAdvisory(mixed,0.002),
        "an analytic box never names the component outline");
  mixed.component=0;
  check(regionAdvisory(mixed,0.002,&outlineCells)==
        "Region power exceeds body power; the solve will refuse this body. "
        "A region extends outside the body; only resolved body cells can receive heat. "
        "A region selects no cell of the component's voxel outline; the solve drops its watts. "
        "Regions overlap; shared voxel cells will cause the solve to refuse. "
        "A region is thinner than one voxel and may receive no cells. Use the voxel-size offer. "
        "Region watts partition body power; the remaining watts heat the rest of the body.",
        "the outline sentence follows 'outside' for a component body");
  const std::vector<std::int64_t> stale{4};
  check(regionAdvisory(mixed,0.002,&stale)==regionAdvisory(mixed,0.002),
        "counts for a different region list are ignored");
  mixed.regions.clear();
  check(regionAdvisory(mixed,0.002).empty(),"no regions, no advisory");
  // F28: the advisory predicts the ENGINE's refusal — valid regions only, 1e-12 W slack.
  auto exact=body;
  exact.component.reset();
  exact.power=0.3;
  exact.regions={{"p",0,0,0,0.004,0.004,0.004,0.1},{"q",0.005,0,0,0.004,0.004,0.004,0.2}};
  check(regionAdvisory(exact,0.001).find("Region power exceeds")==std::string::npos,
        "0.1 + 0.2 W on a 0.3 W body is within the engine's slack: no refusal predicted");
  exact.power=0.29;
  check(regionAdvisory(exact,0.001).find("Region power exceeds")==0,
        "a real oversubscription still leads the advisory");
  exact.power=100;
  exact.regions={{"bad",0,0,0,0,0.004,0.004,200}};
  check(regionAdvisory(exact,0.001).find("Region power exceeds")==std::string::npos,
        "an invalid region's watts are skipped by the engine and by the advisory");
  // The three tool hints and the face-load note, byte-pinned.
  check(std::string(placementToolHint(PlacementTool::Orbit))==
        "Drag to rotate. Choose Place region, Place load, Place inlet or Place outlet to author "
        "on a face.",
        "orbit tool hint pinned");
  check(std::string(placementToolHint(PlacementTool::Region))==
        "Drag an axis-aligned body face to place a hot spot. Right-drag rotates. Escape cancels.",
        "region tool hint pinned");
  check(std::string(placementToolHint(PlacementTool::Load))==
        "Drag an outer plate face to place a load. Loaded faces lose coolant contact; the solve "
        "reports the wetted-area delta. Right-drag rotates. Escape cancels.",
        "load tool hint names the wetted-area delta");
  check(std::string(faceLoadWettingNote())==
        "Loaded faces lose coolant contact. The solve reports the wetted-area delta.",
        "source-list face-load note pinned");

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
  const auto drag=placementGesture(start,end,owner,owner,5,5,true);
  check(drag.valid && near(drag.widthMm,6) && near(drag.heightMm,4) &&
        near(drag.point[0],0.013) && near(drag.point[1],0.022),"drag rectangle uses same-face midpoint");
  const auto click=placementGesture(start,start,owner,owner,5,3);
  check(click.valid && click.widthMm==5 && click.heightMm==3,"click uses authored default dimensions");
  end.point[2]+=0.002;
  check(!placementGesture(start,end,owner,owner,5,5,true).valid,"drag across stepped face cancels");
  end=start; end.point[0]+=0.0002; end.point[1]+=0.00013;
  const auto tinyDrag=placementGesture(start,end,owner,owner,5,3,true);
  check(tinyDrag.dragged&&near(tinyDrag.widthMm,0.2)&&near(tinyDrag.heightMm,0.13),
        "a deliberate screen drag authors exact sub-half-millimetre dimensions");
  const auto pointerClick=placementGesture(start,end,owner,owner,5,3,false);
  check(!pointerClick.dragged&&pointerClick.widthMm==5&&pointerClick.heightMm==3,
        "click classification comes from pixels instead of model scale");
  cryo::HeatSourceRect bottom, side, top;
  side.face=cryo::LoadFaceDir::PosX; top.face=cryo::LoadFaceDir::PosZ;
  check(planarSourceSelection({0,1,2},{bottom,side,top})==std::set<int>({0,2}),
        "2D marquee and rigid drag exclude side-face sources");
}

// M6 (iv)/(v): the gesture state machine the ImGui adapter only feeds — orbit routing, the
// press gate, Escape, and every outcome message, byte-pinned.
void testPlacementGestureModel() {
  // Armed => a left drag authors (no orbit); disarmed => left drag orbits as before; a right
  // drag orbits either way; a 2-D view never orbits.
  check(placementOrbitDrag(true,false,true,false)==OrbitDrag::Left,"disarmed left drag orbits");
  check(placementOrbitDrag(true,true,true,false)==OrbitDrag::None,"armed left drag does not orbit");
  check(placementOrbitDrag(true,true,false,true)==OrbitDrag::Right,"armed right drag still orbits");
  check(placementOrbitDrag(true,false,false,true)==OrbitDrag::Right,"disarmed right drag orbits");
  check(placementOrbitDrag(true,true,true,true)==OrbitDrag::Right,"right wins a two-button drag");
  check(placementOrbitDrag(true,false,false,false)==OrbitDrag::None,"no drag, no orbit");
  check(placementOrbitDrag(false,false,true,true)==OrbitDrag::None,"a 2-D view never orbits");

  CadRayHit miss, tilted, face;
  tilted.hit=true; tilted.dir=-1;
  face.hit=true; face.dir=5;
  const Pick3dOwner plate{PickOwnerKind::Plate,-1,{}};
  const Pick3dOwner component{PickOwnerKind::ImportedComponent,1,{}};
  const Pick3dOwner die{PickOwnerKind::SourceBody,0,"gpu"};
  const std::string chooseFace="Choose an axis-aligned face.";
  const std::string needBody=
      "Place regions on a source body. Tag an imported component as a body first.";
  const std::string useRegion="Use Place region to put heat inside a source body.";
  const auto refusal=[](PlacementTool t,const CadRayHit& h,const Pick3dOwner& o) {
    const char* why=placementClickRefusal(t,h,o);
    return why ? std::string(why) : std::string("<none>");
  };
  check(refusal(PlacementTool::Region,miss,die)==chooseFace&&
        refusal(PlacementTool::Load,tilted,plate)==chooseFace,"a miss or tilted facet refuses");
  check(refusal(PlacementTool::Region,face,plate)==needBody&&
        refusal(PlacementTool::Region,face,component)==needBody,"regions need a source body");
  check(refusal(PlacementTool::Load,face,die)==useRegion,"loads never land on a source body");
  check(refusal(PlacementTool::Region,face,die)=="<none>"&&
        refusal(PlacementTool::Load,face,plate)=="<none>"&&
        refusal(PlacementTool::Load,face,component)=="<none>","valid presses start a drag");

  // Escape: only with the viewport focused or hovered, and never while a field is edited.
  check(placementEscapeCancels(true,true,false),"Escape in the viewport disarms");
  check(!placementEscapeCancels(true,false,false),"Escape elsewhere keeps the tool armed");
  check(!placementEscapeCancels(true,true,true),"Escape cancelling a field edit keeps the tool");
  check(!placementEscapeCancels(false,true,false),"no Escape, no change");
  RegionEditorState editor;
  editor.tool=PlacementTool::Load; editor.dragStart=face; editor.message="old";
  selectPlacementTool(editor,PlacementTool::Orbit);
  check(editor.tool==PlacementTool::Orbit&&!editor.dragStart&&editor.message.empty(),
        "disarming drops the drag in flight and the last message");
  editor.power=-3; editor.widthMm=0; editor.heightMm=-1; editor.thicknessMm=0.01;
  clampPlacementFields(editor);
  check(editor.power==0&&editor.widthMm==5&&editor.heightMm==5&&editor.thicknessMm==0.01,
        "tool fields recover invalid dimensions and preserve valid small sizes");

  // Release: a region drag on a die's top face writes a region with an EMPTY id.
  cryo::SourceBodySpec gpu;
  gpu.id="gpu"; gpu.x=0.01; gpu.y=0.02; gpu.w=0.02; gpu.d=0.03; gpu.h=0.01; gpu.power=100;
  const std::vector<cryo::SourceBodySpec> bodies{gpu};
  const Vec3 datum{0.03,-0.02,0.04};
  CadRayHit start, end;
  start.hit=end.hit=true; start.dir=end.dir=5;
  start.point={datum[0]+0.012,datum[1]+0.025,datum[2]};
  end.point={datum[0]+0.018,datum[1]+0.029,datum[2]};
  editor.tool=PlacementTool::Region; editor.dragOwner=die; editor.power=60; editor.dragMoved=true;
  editor.widthMm=5; editor.heightMm=5; editor.thicknessMm=1;
  auto commit=placementCommit(editor,start,end,die,true,bodies,{},datum,nullptr,nullptr,true,true);
  const auto expected=regionFromPick(gpu,5,{datum[0]+0.015,datum[1]+0.027,datum[2]},datum,6,4,1,60);
  check(commit.kind==PlacementCommit::Kind::Region&&commit.bodyIndex==0&&commit.region.id.empty()&&
        near(commit.region.x,expected.x)&&near(commit.region.y,expected.y)&&
        near(commit.region.w,0.006)&&near(commit.region.d,0.004)&&near(commit.region.h,0.001)&&
        commit.region.power==60,
        "armed drag places a region from the drag rectangle; the store assigns the id");
  check(commit.message=="Region added. Refine its dimensions and watts in the body list.",
        "region-added message pinned");
  const std::string cancelled="Placement cancelled: keep the drag on the same face.";
  check(placementCommit(editor,start,end,die,false,bodies,{},datum,nullptr,nullptr,true,true)
            .message==cancelled,"a release outside the viewport cancels");
  // No store callback: the gesture is valid but nothing may be written or claimed. The other
  // kind's missing callback changes nothing.
  commit=placementCommit(editor,start,end,die,true,bodies,{},datum,nullptr,nullptr,false,true);
  check(commit.kind==PlacementCommit::Kind::None&&commit.message.empty(),
        "no placeRegion callback: no write and no 'Region added' claim");
  commit=placementCommit(editor,start,end,die,true,bodies,{},datum,nullptr,nullptr,true,false);
  check(commit.kind==PlacementCommit::Kind::Region&&!commit.message.empty(),
        "a missing placeLoad callback does not stop a region");
  auto sideEnd=end; sideEnd.dir=1;
  commit=placementCommit(editor,start,sideEnd,die,true,bodies,{},datum,nullptr,nullptr,true,true);
  check(commit.kind==PlacementCommit::Kind::None&&commit.message==cancelled,
        "a drag that leaves the face cancels (pinned)");
  const Pick3dOwner goneDie{PickOwnerKind::SourceBody,3,"gone"};
  editor.dragOwner=goneDie;
  commit=placementCommit(editor,start,end,goneDie,true,bodies,{},datum,nullptr,nullptr,true,true);
  check(commit.kind==PlacementCommit::Kind::None&&
        commit.message=="Placement cancelled: that source body is no longer in the list.",
        "a stale body index never writes and says why");
  editor.tool=PlacementTool::Orbit;
  commit=placementCommit(editor,start,end,goneDie,true,bodies,{},datum,nullptr,nullptr,true,true);
  check(commit.kind==PlacementCommit::Kind::None&&commit.message.empty(),"Orbit commits nothing");

  // Release: a load needs a valid engine preview.
  editor.tool=PlacementTool::Load; editor.dragOwner=plate;
  commit=placementCommit(editor,start,end,plate,true,{},{},datum,nullptr,nullptr,true,true);
  check(commit.kind==PlacementCommit::Kind::None&&
        commit.message=="Placement needs a valid voxel preview at the current voxel size.",
        "no preview, no load");
  PlacementPreview broken;
  broken.error="Placement preview exceeds the cell caps after source-body augmentation.";
  commit=placementCommit(editor,start,end,plate,true,{},{},datum,nullptr,&broken,true,true);
  check(commit.message==broken.error,"a refused preview names its own reason");

  // Adaptive authoring uses supported physical planes, never the inactive manual grid.
  const std::array<std::array<double,3>,2> physicalBounds{{{0,0,0},{.1,.1,.03}}};
  auto physicalStart=start,physicalEnd=end;physicalStart.dir=physicalEnd.dir=5;
  physicalStart.point={.01,.02,.03};physicalEnd.point={.016,.024,.03};
  commit=placementCommit(editor,physicalStart,physicalEnd,plate,true,{},{},{0,0,0},nullptr,&broken,
      true,true,physicalBounds);
  check(commit.kind==PlacementCommit::Kind::Load && near(commit.load.power,editor.power),
      "Adaptive CAD authoring succeeds despite a refused inactive Uniform preview");
  physicalStart.point[2]=physicalEnd.point[2]=.02;
  commit=placementCommit(editor,physicalStart,physicalEnd,plate,true,{},{},{0,0,0},nullptr,nullptr,
      true,true,physicalBounds);
  check(commit.kind==PlacementCommit::Kind::None && commit.message.find("attachment plane")!=std::string::npos,
      "an internal CAD step cannot silently become an outer-face Adaptive load");
  physicalStart.point[2]=physicalEnd.point[2]=.03;
  editor.widthMm=1000;editor.dragMoved=false;
  check(placementCommit(editor,physicalStart,physicalEnd,plate,true,{},{},{0,0,0},nullptr,nullptr,
      true,true,physicalBounds).kind==PlacementCommit::Kind::None,"Adaptive load must fit its physical face");
  editor.widthMm=5;
  cryo::SourceBodySpec adaptiveBody;adaptiveBody.w=adaptiveBody.d=.01;adaptiveBody.h=.001;adaptiveBody.power=10;
  adaptiveBody.regions={{"hot",0,0,0,.001,.001,.0001,1}};
  check(regionAdvisory(adaptiveBody,.01,nullptr,true).find("voxel")==std::string::npos &&
      regionAdvisory(adaptiveBody,.01,nullptr,true).find("Prepare Adaptive")!=std::string::npos,
      "Adaptive region advice never assesses resolution from inactive Uniform voxel size");

  // cryo::app::uniqueSourceLabel: 3-D loads on one face never share a label.
  cryo::HeatSourceRect labelled;
  check(cryo::app::uniqueSourceLabel({},"face +z load")=="face +z load","first load keeps the base label");
  labelled.label="face +z load";
  std::vector<cryo::HeatSourceRect> taken{labelled};
  check(cryo::app::uniqueSourceLabel(taken,"face +z load")=="face +z load 2","second load is numbered 2");
  labelled.label="face +z load 2"; taken.push_back(labelled);
  check(cryo::app::uniqueSourceLabel(taken,"face +z load")=="face +z load 3","third load is numbered 3");
  labelled.label="face -x load";
  check(cryo::app::uniqueSourceLabel({labelled},"face +z load")=="face +z load","other faces do not count");
}

// M6 (i) end to end: the preview owns its cells, and a drag across a hanging die refuses while
// a drag on the exposed underside commits with a unique label.
void testOwnerAwareLoadCommit() {
  const auto tinyPlate=cryo::plate::makeBoxMesh({0,0,0},{0.004,0.004,0.002});
  cryo::SourceBodySpec die;
  die.id="die"; die.x=0.001; die.y=0.001; die.w=0.002; die.d=0.002; die.h=0.001; die.power=10;
  const auto preview=buildPlacementPreview(tinyPlate,0.001,{die},nullptr,nullptr,{},{});
  check(preview.ok&&preview.addedLayers==1&&preview.cellOwner.size()==preview.grid.solid.size()&&
        preview.placements.size()==1&&preview.cellOwner[1+4*1]==2&&preview.cellOwner[0]==0,
        "the body preview owns the die's cells (2) apart from the plate (0)");
  RegionEditorState editor;
  editor.tool=PlacementTool::Load; editor.power=30; editor.heightMm=0.5; editor.dragMoved=true;
  const Pick3dOwner plate{PickOwnerKind::Plate,-1,{}};
  editor.dragOwner=plate;
  CadRayHit start,end;
  start.hit=end.hit=true; start.dir=end.dir=4;
  start.point={0.0005,0.0015,0}; end.point={0.0035,0.0015,0};
  auto commit=placementCommit(editor,start,end,plate,true,{die},{},{0,0,0},nullptr,&preview,
                              true,true);
  check(commit.kind==PlacementCommit::Kind::None&&commit.message==
            "Load not placed: the solve refuses a rectangle that overlaps the IHS slab edge or a "
            "source body footprint in plan view. Move or resize it.",
        "a -z drag across the hanging analytic die refuses on the engine's plan-view guard");
  // A tagged component is exempt from that guard (the engine judges it by its mask columns after
  // rasterization), so the cell-owner rule is what refuses the same drag across it.
  const std::vector<cryo::TriangleMesh> parts{
      cryo::plate::makeBoxMesh({0.001,0.001,-0.001},{0.003,0.003,0})};
  auto part=die; part.component=0;
  const auto partPreview=buildPlacementPreview(tinyPlate,0.001,{part},&parts,nullptr,{},{});
  check(partPreview.ok&&partPreview.cellOwner.size()==partPreview.grid.solid.size(),
        "the component preview owns the hanging part's cells");
  commit=placementCommit(editor,start,end,plate,true,{part},{},{0,0,0},&parts,&partPreview,
                         true,true);
  check(commit.kind==PlacementCommit::Kind::None&&commit.message==
            "Load not placed: part of the rectangle would land on a source body or the IHS slab, "
            "not on the picked face. Keep the rectangle on one exposed face.",
        "a -z drag across a hanging component refuses on the cell-owner rule");
  start.point={0.0005,0.0035,0}; end.point={0.0035,0.0035,0};
  cryo::HeatSourceRect existing;
  existing.label="face -z load";
  commit=placementCommit(editor,start,end,plate,true,{die},{existing},{0,0,0},nullptr,&preview,
                         true,true);
  check(commit.kind==PlacementCommit::Kind::Load&&commit.load.label==std::string("face -z load 2")&&
        commit.load.face==cryo::LoadFaceDir::NegZ&&commit.load.power==30&&
        commit.message=="Load added. The placement rows will report its realized area.",
        "a drag along the exposed edge commits a uniquely labelled load (pinned)");
  // No placeLoad callback: the same valid drag writes nothing and claims nothing; a refused drag
  // still says why (the refusal is not a store question), and a missing placeRegion changes
  // nothing for a load.
  commit=placementCommit(editor,start,end,plate,true,{die},{existing},{0,0,0},nullptr,&preview,
                         true,false);
  check(commit.kind==PlacementCommit::Kind::None&&commit.message.empty(),
        "no placeLoad callback: no write and no 'Load added' claim");
  commit=placementCommit(editor,start,end,plate,true,{die},{existing},{0,0,0},nullptr,&preview,
                         false,true);
  check(commit.kind==PlacementCommit::Kind::Load,"a missing placeRegion callback does not stop a load");
  start.point={0.0005,0.0015,0}; end.point={0.0035,0.0015,0};
  commit=placementCommit(editor,start,end,plate,true,{die},{},{0,0,0},nullptr,&preview,true,false);
  check(commit.kind==PlacementCommit::Kind::None&&!commit.message.empty(),
        "a refused load drag says why even without a store callback");
}

// M6 (i), plan-view half: the engine runs two raw-rectangle guards before any cell exists (the
// IHS coverage loop and the analytic SOURCE_BODY_RECT_OVERLAP test, simulate_prep.hpp). They
// refuse rects whose charged cells are all plate-owned, so no cell-owner rule can predict them.
void testPlanViewRefusals() {
  const auto plate=cryo::plate::makeBoxMesh({0,0,0},{0.06,0.06,0.008});
  const std::string planRefusal=
      "Load not placed: the solve refuses a rectangle that overlaps the IHS slab edge or a source "
      "body footprint in plan view. Move or resize it.";
  const Pick3dOwner plateOwner{PickOwnerKind::Plate,-1,{}};
  const auto commitAt=[&](const PlacementPreview& preview,
                          const std::vector<cryo::SourceBodySpec>& bodies, int dir,
                          const Vec3& point, double sizeMm) {
    RegionEditorState editor;
    editor.tool=PlacementTool::Load; editor.power=30; editor.heightMm=0.5; editor.dragMoved=true; editor.dragOwner=plateOwner;
    editor.widthMm=editor.heightMm=sizeMm;
    CadRayHit hit; hit.hit=true; hit.dir=dir; hit.point=point;
    return placementCommit(editor,hit,hit,plateOwner,true,bodies,{},{0,0,0},nullptr,&preview,
                           true,true);
  };

  // IHS: a +z rect straddling the slab footprint charges plate cells only (owner 0), yet the
  // engine's coverage loop has no face skip and refuses it with IHS_PARTIAL_OVERLAP.
  const cryo::IhsBlockSpec slab{0.02,0.02,0.02,0.02,2};
  const auto ihsPreview=buildPlacementPreview(plate,0.002,{},nullptr,nullptr,{},{},slab);
  check(ihsPreview.ok&&ihsPreview.ihs&&ihsPreview.ihs->w==slab.w,
        "the IHS preview carries its slab for the plan-view guard");
  const Vec3 straddle{0.02,0.02,0.008};
  const auto straddleLoad=loadFromPick(5,straddle,{0,0,0},20,20,30);
  check(near(straddleLoad.x,0.01)&&near(straddleLoad.w,0.02),"the straddling +z rect is 10..30 mm");
  check(checkLoadPlacement(ihsPreview.grid,ihsPreview.grid.solid,{0,0,0},straddle,straddleLoad,
                           &ihsPreview.cellOwner).ok,
        "every cell the straddling +z rect charges is plate-owned: the cell rules accept it");
  auto commit=commitAt(ihsPreview,{},5,straddle,20);
  check(commit.kind==PlacementCommit::Kind::None&&commit.message==planRefusal,
        "a +z rect straddling the IHS slab edge refuses at authoring time");
  check(commitAt(ihsPreview,{},5,{0.03,0.03,0.008},10).kind==PlacementCommit::Kind::Load,
        "a +z rect fully inside the slab footprint still commits");
  check(commitAt(ihsPreview,{},5,{0.05,0.05,0.008},10).kind==PlacementCommit::Kind::Load,
        "a +z rect fully outside the slab footprint still commits");

  // Analytic die: a -z rect overlapping its footprint in plan view refuses (SOURCE_BODY_RECT_
  // OVERLAP) even when no loaded column is a die column (die columns start at 21, rect ends at 20).
  cryo::SourceBodySpec die;
  die.id="die"; die.x=0.0205; die.y=0.02; die.w=0.01; die.d=0.01; die.h=0.002; die.power=10;
  const auto bodyPreview=buildPlacementPreview(plate,0.001,{die},nullptr,nullptr,{},{});
  check(bodyPreview.ok,"analytic die previews");
  const Vec3 sliver{0.0185,0.0225,0};
  const auto sliverLoad=loadFromPick(4,sliver,{0,0,0},5,5,30);
  check(near(sliverLoad.x,0.016)&&near(sliverLoad.y,0.02),"the sliver rect is x 16..21, y 20..25 mm");
  const auto sliverCheck=checkLoadPlacement(bodyPreview.grid,bodyPreview.grid.solid,{0,0,0},sliver,
                                            sliverLoad,&bodyPreview.cellOwner);
  check(sliverCheck.ok&&sliverCheck.chargedCells.size()==25,
        "no sliver column is a die column: the cell rules accept all 25 plate cells");
  commit=commitAt(bodyPreview,{die},4,sliver,5);
  check(commit.kind==PlacementCommit::Kind::None&&commit.message==planRefusal,
        "a -z rect overlapping an analytic die's footprint refuses at authoring time");
  check(commitAt(bodyPreview,{die},4,{0.0125,0.0225,0},5).kind==PlacementCommit::Kind::Load,
        "a -z rect separate from the die footprint still commits");
  check(commitAt(bodyPreview,{die},5,{0.0255,0.025,0.008},5).kind==PlacementCommit::Kind::Load,
        "a +z rect over the die footprint is no plan-view overlap (the engine skips face loads)");
  auto unnamed=die; unnamed.id.clear();
  check(!loadPlanRefusal(sliverLoad,{unnamed},std::nullopt,60,60,0.001),
        "the engine skips an invalid body (BAD_SOURCE_BODY), so it refuses nothing");
  auto tagged=die; tagged.component=0;
  check(!loadPlanRefusal(sliverLoad,{tagged},std::nullopt,60,60,0.001),
        "a component body is judged by cell owner after rasterization, not by plan rect");
}

// F27/F38/F44: the results presenter attaches a placement row's "See:" codes by finding
// `region "<key>"` / `source "<key>"` in the ENGINE's message text, so this runs the real engine
// instead of a typed copy of its wording: a reworded engine message fails here, not silently in
// the panel.
void testRealEnginePlacementRows() {
  cryo::PlateSimInput in;
  in.mesh=cryo::plate::makeBoxMesh({0,0,0},{0.012,0.012,0.006});
  in.voxelSize=0.001; in.material=cryo::PlateMaterial{"Copper",390.0};
  in.hCoolant=5000; in.Tcoolant=300; in.wettedMode=cryo::WettedMode::AllExceptBase;
  cryo::HeatSourceRect top;  // a +z rect hanging half off the plate: quantized footprint
  top.x=0.010; top.y=0.004; top.w=0.004; top.d=0.004; top.power=100; top.label="overhang";
  top.face=cryo::LoadFaceDir::PosZ;
  in.load.sources={top};
  cryo::SourceBodySpec die;  // a 0.4 mm region at 1 mm voxels selects no cell
  die.id="die"; die.x=0.004; die.y=0.004; die.w=0.004; die.d=0.004; die.h=0.002; die.power=10;
  die.regions={{"tiny",0.0018,0.0018,0,0.0004,0.0004,0.002,3}};
  in.sourceBodies={die};
  const cryo::PlateSimResult result=cryo::plate::simulatePlate(in,std::nullopt);
  check(result.ok&&result.loadPlacements&&result.loadPlacements->size()==2,
        "the real engine solves the +z rect plus empty-region design with two placement rows");
  if (!result.ok||!result.loadPlacements) return;
  cryo::app::PlateResultPresentationProvenance provenance;
  provenance.loadSources=in.load.sources;
  const auto variant=cryostudio::ui::presentPlateResults(&result,false,&provenance);
  const auto* ready=std::get_if<cryostudio::ui::PlateResultsReadyView>(&variant);
  check(ready&&ready->loadPlacements&&ready->loadPlacements->size()==2,
        "the presenter shows both placement rows");
  if (!ready||!ready->loadPlacements||ready->loadPlacements->size()!=2) return;
  const auto tip=[&](std::size_t i) { return (*ready->loadPlacements)[i].tooltip.value_or(""); };
  const auto has=[&](std::size_t i, const char* code) {
    return tip(i).find(code)!=std::string::npos;
  };
  check((*ready->loadPlacements)[0].label=="overhang (rect)"&&
        has(0,"LOAD_FOOTPRINT_QUANTIZED")&&has(0,"LOAD_FACE_UNWETTED")&&
        !has(0,"SOURCE_BODY_REGION_EMPTY"),
        "the real engine's rect warning is matched to its rect row by the quoted source key");
  check((*ready->loadPlacements)[1].label=="tiny (region)"&&has(1,"SOURCE_BODY_REGION_EMPTY")&&
        !has(1,"LOAD_FOOTPRINT_QUANTIZED")&&!has(1,"LOAD_FACE_UNWETTED"),
        "the real engine's region warning is matched to its region row by the quoted region key");
}

// F37: the preview re-voxelizes on geometry, never on labels, watts or region rects.
void testPlacementPreviewKey() {
  const auto mesh=std::make_shared<const cryo::TriangleMesh>(
      cryo::plate::makeBoxMesh({0,0,0},{0.004,0.004,0.002}));
  cryo::SourceBodySpec body;
  body.id="die"; body.x=0.001; body.y=0.001; body.w=0.002; body.d=0.002; body.h=0.001;
  body.power=10;
  const std::vector<int> hidden{2};
  const std::optional<cryo::IhsBlockSpec> noIhs;
  const auto keyOf=[&](const std::shared_ptr<const cryo::TriangleMesh>& m, double voxel,
                       const std::vector<cryo::SourceBodySpec>& bodies,
                       const std::vector<int>* hide, std::optional<std::int64_t> total,
                       const std::optional<cryo::IhsBlockSpec>& ihs) {
    return placementPreviewKey(m,m.get(),voxel,bodies,hide,total,std::nullopt,ihs);
  };
  const auto base=keyOf(mesh,0.001,{body},&hidden,std::nullopt,noIhs);
  auto edited=body;
  edited.id="renamed"; edited.power=99;
  edited.regions={{"hot",0,0,0,0.001,0.001,0.001,5}};
  const auto withRegion=keyOf(mesh,0.001,{edited},&hidden,std::nullopt,noIhs);
  check(samePlacementPreviewKey(base,keyOf(mesh,0.001,{body},&hidden,std::nullopt,noIhs)),
        "an unchanged frame keeps the preview");
  check(samePlacementPreviewKey(base,withRegion),
        "adding the first region keeps geometry cached: augmentation caps apply to all bodies");
  edited.regions[0].id="other"; edited.regions[0].power=1; edited.regions[0].x=0.0005;
  edited.regions.push_back({"second",0,0,0,0.001,0.001,0.001,1});
  check(samePlacementPreviewKey(withRegion,keyOf(mesh,0.001,{edited},&hidden,std::nullopt,noIhs)),
        "region id/watts/rect edits and body id/watts edits keep the preview");
  auto moved=body; moved.x=0.0015;
  auto tagged=body; tagged.component=1;
  const std::vector<int> shown;
  check(!samePlacementPreviewKey(base,keyOf(mesh,0.0005,{body},&hidden,std::nullopt,noIhs)),
        "voxel size rebuilds");
  check(!samePlacementPreviewKey(base,keyOf(mesh,0.001,{body},&hidden,5000000,noIhs)),
        "a cell cap rebuilds");
  check(!samePlacementPreviewKey(base,keyOf(mesh,0.001,{moved},&hidden,std::nullopt,noIhs))&&
        !samePlacementPreviewKey(base,keyOf(mesh,0.001,{tagged},&hidden,std::nullopt,noIhs))&&
        !samePlacementPreviewKey(base,keyOf(mesh,0.001,{},&hidden,std::nullopt,noIhs)),
        "body geometry, component tag or body count rebuilds");
  check(!samePlacementPreviewKey(base,keyOf(mesh,0.001,{body},&shown,std::nullopt,noIhs)),
        "the hidden list rebuilds");
  const cryo::IhsBlockSpec slab{0,0,0.002,0.002,1};
  auto thicker=slab; thicker.thicknessMm=2;
  const auto ihsKey=keyOf(mesh,0.001,{},&hidden,std::nullopt,slab);
  check(!samePlacementPreviewKey(keyOf(mesh,0.001,{},&hidden,std::nullopt,noIhs),ihsKey)&&
        !samePlacementPreviewKey(ihsKey,keyOf(mesh,0.001,{},&hidden,std::nullopt,thicker)),
        "IHS presence and fields rebuild");
  const auto twin=std::make_shared<const cryo::TriangleMesh>(*mesh);
  check(!samePlacementPreviewKey(base,keyOf(twin,0.001,{body},&hidden,std::nullopt,noIhs)),
        "a re-derived mesh (new owner, same bytes) rebuilds");
  // An owner-less mesh (a producer that sets geometry.mesh but not meshOwner) leaves both weak
  // owners empty, so the OWNER compare alone would call every pair 'same'.
  const cryo::TriangleMesh rawA, rawB;
  const std::shared_ptr<const cryo::TriangleMesh> orphanA(std::shared_ptr<void>(), &rawA);
  const std::shared_ptr<const cryo::TriangleMesh> orphanB(std::shared_ptr<void>(), &rawB);
  check(!samePlacementPreviewKey(keyOf(orphanA,0.001,{body},&hidden,std::nullopt,noIhs),
                                 keyOf(orphanB,0.001,{body},&hidden,std::nullopt,noIhs)),
        "two owner-less meshes at different addresses are different keys");
  check(!samePlacementPreviewKey(keyOf(orphanA,0.001,{body},&hidden,std::nullopt,noIhs),
                                 keyOf(mesh,0.001,{body},&hidden,std::nullopt,noIhs)),
        "an owner-less mesh differs from an owned one");
  check(samePlacementPreviewKey(keyOf(orphanA,0.001,{body},&hidden,std::nullopt,noIhs),
                                keyOf(orphanA,0.001,{body},&hidden,std::nullopt,noIhs)),
        "the same owner-less mesh keeps its preview");
  auto nanBody=body; nanBody.x=std::numeric_limits<double>::quiet_NaN();
  const auto nanKey=keyOf(mesh,0.001,{nanBody},&hidden,std::nullopt,noIhs);
  check(samePlacementPreviewKey(nanKey,keyOf(mesh,0.001,{nanBody},&hidden,std::nullopt,noIhs)),
        "a NaN field compares equal to itself, so it never rebuilds every frame");
}

// F42: a source moved to another face is re-read on that face's axes and clamped onto it.
void testSourceFace() {
  cryo::HeatSourceRect s;
  s.x=0.04; s.y=0.04; s.w=0.01; s.d=0.01; s.power=10;
  const Vec3 plate{0.06,0.06,0.008};
  const auto side=withSourceFace({s},0,1,plate);
  check(side[0].face==cryo::LoadFaceDir::PosX&&near(side[0].x,0.04)&&near(side[0].y,0)&&
        near(side[0].w,0.01)&&near(side[0].d,0.008),
        "-z to +x keeps y (now u), and clamps z onto the 8 mm side face");
  const auto back=withSourceFace(side,0,4,plate);
  check(!back[0].face&&near(back[0].x,0)&&near(back[0].y,0.04)&&near(back[0].w,0.008)&&
        near(back[0].d,0.01),"+x back to -z keeps y and stores no face");
  const auto top=withSourceFace({s},0,5,plate);
  check(top[0].face==cryo::LoadFaceDir::PosZ&&top[0].x==s.x&&top[0].y==s.y&&top[0].w==s.w&&
        top[0].d==s.d,"-z to +z shares both axes: geometry untouched");
  const auto front=withSourceFace(side,0,3,plate);
  check(front[0].face==cryo::LoadFaceDir::PosY&&near(front[0].x,0.04)&&near(front[0].y,0)&&
        near(front[0].w,0.01)&&near(front[0].d,0.008),
        "+x to +y keeps z (v) and carries y into x (u)");
  check(withSourceFace({s},3,1,plate)[0].face==std::nullopt,"an out-of-range index is a no-op");
}

// F72: a component region in an empty part of the outline gets no overlay and an advisory.
void testComponentOutlineRegions() {
  const auto plate=cryo::plate::makeBoxMesh({0,0,0},{0.06,0.06,0.008});
  cryo::TriangleMesh shape=cryo::plate::makeBoxMesh({0.020,0.020,-0.002},{0.040,0.030,0});
  const auto wing=cryo::plate::makeBoxMesh({0.020,0.030,-0.002},{0.030,0.040,0});
  shape.positions.insert(shape.positions.end(),wing.positions.begin(),wing.positions.end());
  const std::vector<cryo::TriangleMesh> components{shape};
  cryo::SourceBodySpec die;
  die.id="die"; die.component=0; die.x=0.02; die.y=0.02; die.w=0.02; die.d=0.02; die.h=0.002;
  die.power=100;
  die.regions={{"in",0,0,0,0.004,0.004,0.002,10},{"notch",0.012,0.012,0,0.004,0.004,0.002,10}};
  const std::vector<cryo::SourceBodySpec> bodies{die};
  const auto preview=buildPlacementPreview(plate,0.001,bodies,&components,nullptr,{},{});
  check(preview.ok,"L-shaped component previews");
  const auto counts=previewRegionCellCounts(preview,bodies);
  check(counts.size()==1&&counts[0]==std::vector<std::int64_t>({32,0}),
        "the engine partition gives the notch region no cell of the L");
  check(regionAdvisory(die,0.001,&counts[0])==
        "A region selects no cell of the component's voxel outline; the solve drops its watts. "
        "Region watts partition body power; the remaining watts heat the rest of the body.",
        "a region in the L's notch is named before the solve");
  const std::array<Vec3,2> bounds{{{0,0,0},{0.06,0.06,0.008}}};
  check(placementQuads(bounds,bodies,{},&components).size()==12&&
        placementQuads(bounds,bodies,{},&components,nullptr,nullptr,&counts).size()==6,
        "the notch region draws no fabricated overlay");
  auto box=die; box.component.reset();
  check(previewRegionCellCounts(preview,{box})[0].empty(),"analytic boxes get no outline counts");
  // The same hot spot clicked twice: the engine refuses on overlap and drops nothing. The second
  // region owns 0 cells of the PARTITION only because the first claimed them; that is not "selects
  // no cell", and its overlay must stay on screen for the author to fix.
  auto twin=die;
  twin.regions={{"a",0,0,0,0.004,0.004,0.002,10},{"a copy",0,0,0,0.004,0.004,0.002,10}};
  const std::vector<cryo::SourceBodySpec> twins{twin};
  const auto twinPreview=buildPlacementPreview(plate,0.001,twins,&components,nullptr,{},{});
  const auto twinCounts=previewRegionCellCounts(twinPreview,twins);
  check(twinPreview.ok&&twinCounts.size()==1&&twinCounts[0].empty(),
        "overlapping regions get no per-region counts (the solve refuses before any partition)");
  const std::string twinAdvisory=regionAdvisory(twin,0.001,&twinCounts[0]);
  check(twinAdvisory.find("selects no cell")==std::string::npos&&
        twinAdvisory.find("Regions overlap")!=std::string::npos,
        "an overlapped region is not called empty; the overlap sentence stands");
  check(placementQuads(bounds,twins,{},&components,nullptr,nullptr,&twinCounts).size()==
            placementQuads(bounds,twins,{},&components).size(),
        "both overlapping regions keep their overlay");
}

// ---- C5: the engine-guard COPIES in the placement model, pinned against the REAL engine ---------
// loadPlanRefusal, the IHS / analytic-body augmentation arithmetic in buildPlacementPreview and
// regionAdvisory's power sum copy engine rules (simulate_prep.hpp, voxelize.cpp). Each case builds
// one design, runs cryo::plate::simulatePlate on it, and asserts the UI copy predicts the engine's
// verdict, so a changed engine rule fails here rather than silently in the panel.
struct EngineVerdict {
  bool ok{false};
  std::set<std::string> codes;
  bool has(const char* code) const { return codes.count(code) != 0; }
};

cryo::PlateSimInput engineInput(const cryo::TriangleMesh& mesh, double voxelSize) {
  cryo::PlateSimInput in;
  in.mesh=mesh; in.voxelSize=voxelSize; in.material=cryo::PlateMaterial{"Copper",390.0};
  in.hCoolant=5000; in.Tcoolant=300; in.wettedMode=cryo::WettedMode::AllExceptBase;
  return in;
}

EngineVerdict runEngine(const cryo::PlateSimInput& in) {
  const cryo::PlateSimResult result=cryo::plate::simulatePlate(in,std::nullopt);
  EngineVerdict verdict;
  verdict.ok=result.ok;
  for (const auto& warning:result.warnings) verdict.codes.insert(warning.code);
  return verdict;
}

// The two raw-rectangle guards loadPlanRefusal copies: the IHS coverage loop (no face skip, plus
// the edge-flush landing branch) and the analytic SOURCE_BODY_RECT_OVERLAP test.
void testPlanGuardsAgainstRealEngine() {
  const auto plate=cryo::plate::makeBoxMesh({0,0,0},{0.06,0.06,0.008});
  const double dx=0.002;
  const auto ihsAgrees=[&](const char* what, const cryo::IhsBlockSpec& slab,
                           const cryo::HeatSourceRect& rect, bool refused) {
    auto in=engineInput(plate,dx);
    in.ihsBlock=slab; in.load.sources={rect};
    const EngineVerdict engine=runEngine(in);
    const auto preview=buildPlacementPreview(plate,dx,{},nullptr,nullptr,std::nullopt,
                                             std::nullopt,slab);
    const std::string tag=what;
    check(preview.ok,(tag+": the IHS preview builds").c_str());
    check(refused ? (!engine.ok&&engine.has("IHS_PARTIAL_OVERLAP"))
                  : (engine.ok&&!engine.has("IHS_PARTIAL_OVERLAP")),
          (tag+": the real engine gives the verdict this case is built for").c_str());
    const bool ui=preview.ok&&
        loadPlanRefusal(rect,{},slab,preview.grid.nx,preview.grid.ny,preview.grid.dx).has_value();
    check(ui==refused,(tag+": loadPlanRefusal predicts the engine's IHS verdict").c_str());
  };
  const auto rectOn=[&](int dir, double cx, double cy, double sizeMm) {
    return loadFromPick(dir,{cx,cy,0.008},{0,0,0},sizeMm,sizeMm,30);
  };
  const cryo::IhsBlockSpec slab{0.02,0.02,0.02,0.02,2};
  auto straddle=rectOn(5,0.02,0.02,20);  // x 10..30 mm against a slab at 20..40
  ihsAgrees("a +z rect straddling the slab",slab,straddle,true);
  straddle.face.reset();
  ihsAgrees("a -z rect straddling the slab",slab,straddle,true);
  ihsAgrees("a +z rect inside the slab",slab,rectOn(5,0.03,0.03,10),false);
  ihsAgrees("a +z rect outside the slab",slab,rectOn(5,0.05,0.05,10),false);
  // Edge-flush: the slab's right edge (x = 41 mm) is the centre of column 20 at 2 mm. The slab fill
  // is eps-exclusive and the landing eps-inclusive, so a rect ending there is continuously Inside
  // yet lands one column past the slab. This is the `Inside && !ihsLandingContained` branch.
  const cryo::IhsBlockSpec flushSlab{0.02,0.02,0.021,0.02,2};
  auto flush=rectOn(5,0.036,0.03,10);
  check(near(flush.x,0.031)&&near(flush.w,0.01)&&
            cryo::plate::rectSlabCoverage(flush.x,flush.y,flush.w,flush.d,flushSlab)==
                cryo::plate::SlabCoverage::Inside&&
            !cryo::plate::ihsLandingContained(30,30,dx,flush.x,flush.y,flush.w,flush.d,flushSlab),
          "the edge-flush rect is continuously Inside but its landing is not contained");
  ihsAgrees("an edge-flush +z rect",flushSlab,flush,true);
  flush.face.reset();
  ihsAgrees("an edge-flush -z rect",flushSlab,flush,true);
  flush.x-=0.001;  // half a voxel inboard
  ihsAgrees("the same rect nudged half a voxel inboard",flushSlab,flush,false);

  // Analytic die: only a -z rect is tested against its footprint, and only for a valid body.
  const auto bodyPlate=cryo::plate::makeBoxMesh({0,0,0},{0.036,0.036,0.006});
  const double bdx=0.001;
  cryo::SourceBodySpec die;
  die.id="die"; die.x=0.0205; die.y=0.02; die.w=0.01; die.d=0.01; die.h=0.002; die.power=10;
  const auto bodyAgrees=[&](const char* what, const cryo::SourceBodySpec& body,
                            const cryo::HeatSourceRect& rect, bool refused, bool needOk) {
    auto in=engineInput(bodyPlate,bdx);
    in.sourceBodies={body}; in.load.sources={rect};
    std::vector<cryo::TriangleMesh> components;
    if (body.component) components.push_back(cryo::plate::makeBoxMesh(
        {0.0205,0.02,-0.002},{0.0305,0.03,0}));
    for (const auto& mesh:components) in.sourceBodyComponents.push_back(mesh);
    const EngineVerdict engine=runEngine(in);
    const std::string tag=what;
    const bool engineRefuses=!engine.ok&&engine.has("SOURCE_BODY_RECT_OVERLAP");
    check(engineRefuses==refused&&(refused||!engine.has("SOURCE_BODY_RECT_OVERLAP")),
          (tag+": the real engine gives the verdict this case is built for").c_str());
    if (!refused&&needOk) check(engine.ok,(tag+": the real engine solves it").c_str());
    const auto preview=buildPlacementPreview(bodyPlate,bdx,{body},&components,nullptr,
                                             std::nullopt,std::nullopt);
    check(preview.ok,(tag+": the body preview builds").c_str());
    // A component is judged after rasterization, so its plan rect is never the UI's refusal.
    const bool ui=preview.ok&&loadPlanRefusal(rect,{body},preview.ihs,preview.grid.nx,
                                              preview.grid.ny,preview.grid.dx).has_value();
    check(ui==(refused&&!body.component),(tag+": loadPlanRefusal predicts the engine").c_str());
  };
  auto sliver=loadFromPick(4,{0.0185,0.0225,0},{0,0,0},5,5,30);  // x 16..21, y 20..25 mm
  check(near(sliver.x,0.016)&&near(sliver.y,0.02),"the sliver rect is x 16..21, y 20..25 mm");
  bodyAgrees("a -z rect over the die's footprint edge",die,sliver,true,false);
  auto implicit=sliver; implicit.face.reset();
  bodyAgrees("a rect with no face over the die's footprint edge",die,implicit,true,false);
  bodyAgrees("a -z rect clear of the die",die,loadFromPick(4,{0.0125,0.0225,0},{0,0,0},5,5,30),
             false,true);
  bodyAgrees("a +z rect above the die's footprint",die,
             loadFromPick(5,{0.0255,0.025,0.006},{0,0,0},5,5,30),false,true);
  auto unnamed=die; unnamed.id.clear();
  auto flat=die; flat.w=0;
  auto negative=die; negative.power=-1;
  const std::vector<std::pair<const char*,cryo::SourceBodySpec>> invalidDies{
      {"an unnamed die",unnamed},{"a zero-width die",flat},{"a negative-power die",negative}};
  for (const auto& [what,body]: invalidDies) {
    auto in=engineInput(bodyPlate,bdx);
    in.sourceBodies={body}; in.load.sources={sliver};
    const EngineVerdict engine=runEngine(in);
    check(engine.has("BAD_SOURCE_BODY")&&!engine.has("SOURCE_BODY_RECT_OVERLAP"),
          (std::string(what)+": the real engine skips an invalid body before the overlap test")
              .c_str());
    check(!loadPlanRefusal(sliver,{body},std::nullopt,36,36,bdx),
          (std::string(what)+": loadPlanRefusal skips it too").c_str());
  }
  // A component: the sliver clears its columns (no refusal, UI none); a rect across it is refused
  // by the engine's mask-column test, which the UI predicts from the cell owners instead.
  auto part=die; part.component=0;
  bodyAgrees("a -z sliver beside a tagged component",part,sliver,false,true);
  const auto tinyPlate=cryo::plate::makeBoxMesh({0,0,0},{0.004,0.004,0.002});
  const std::vector<cryo::TriangleMesh> parts{
      cryo::plate::makeBoxMesh({0.001,0.001,-0.001},{0.003,0.003,0})};
  cryo::SourceBodySpec tiny=part;
  tiny.x=0.001; tiny.y=0.001; tiny.w=0.002; tiny.d=0.002; tiny.h=0.001;
  auto across=loadFromPick(4,{0.002,0.002,0},{0,0,0},3,3,30);  // x and y 0.5..3.5 mm
  auto in=engineInput(tinyPlate,0.001);
  in.sourceBodies={tiny}; in.sourceBodyComponents={parts[0]}; in.load.sources={across};
  const EngineVerdict engine=runEngine(in);
  const auto preview=buildPlacementPreview(tinyPlate,0.001,{tiny},&parts,nullptr,{},{});
  check(!engine.ok&&engine.has("SOURCE_BODY_RECT_OVERLAP"),
        "the real engine refuses a rect whose columns reach a component");
  check(preview.ok&&!loadPlanRefusal(across,{tiny},std::nullopt,preview.grid.nx,preview.grid.ny,
                                     preview.grid.dx)&&
            !checkLoadPlacement(preview.grid,preview.grid.solid,{0,0,0},{0.0005,0.0005,0},across,
                                &preview.cellOwner).ok,
        "the UI refuses the same rect on the cell-owner rule, not the plan-view guard");
  // IHS and bodies do not compose: the preview refuses what the solve refuses.
  auto both=engineInput(plate,dx);
  both.ihsBlock=slab; both.sourceBodies={die};
  const EngineVerdict bothVerdict=runEngine(both);
  const auto bothPreview=buildPlacementPreview(plate,dx,{die},nullptr,nullptr,std::nullopt,
                                               std::nullopt,slab);
  check(!bothVerdict.ok&&bothVerdict.has("SOURCE_BODY_MODE_UNSUPPORTED")&&!bothPreview.ok,
        "an IHS slab plus a body is refused by the engine and by the preview");
}

// The augmentation arithmetic buildPlacementPreview copies (ceil(extent / dx) layers against the
// total-cell cap), at the exact cap and one cell under it.
void testAugmentationCapsAgainstRealEngine() {
  const auto plate=cryo::plate::makeBoxMesh({0,0,0},{0.012,0.012,0.006});
  const double dx=0.001;
  const auto vox=cryo::plate::voxelize(plate,dx);
  check(vox.ok&&vox.grid.nx==12&&vox.grid.ny==12&&vox.grid.nz==6,
        "the 12 x 12 x 6 mm plate voxelizes to 12 x 12 x 6 cells");
  const std::int64_t columns=static_cast<std::int64_t>(vox.grid.nx)*vox.grid.ny;
  const std::int64_t nz=vox.grid.nz;
  // IHS: the slab adds max(1, ceil(t / dx)) layers, subject to the same engine/preview cell caps.
  for (const double thicknessMm : {0.2,1.0,2.0,2.0001,3.5}) {
    const cryo::IhsBlockSpec slab{0,0,0.012,0.012,thicknessMm};
    const std::int64_t layers=cryo::plate::augmentGridForIhs(vox.grid,slab).addedLayers;
    const std::int64_t cap=columns*(nz+layers);
    const std::string tag="IHS "+std::to_string(thicknessMm)+" mm";
    const auto at=buildPlacementPreview(plate,dx,{},nullptr,nullptr,cap,std::nullopt,slab);
    const auto under=buildPlacementPreview(plate,dx,{},nullptr,nullptr,cap-1,std::nullopt,slab);
    check(at.ok&&at.addedLayers==layers&&at.grid.nz==nz+layers,
          (tag+": the preview accepts a grid exactly at the cap with the engine's layer count")
              .c_str());
    check(!under.ok&&under.error.find("IHS augmentation")!=std::string::npos,
          (tag+": the preview refuses a grid one cell over the cap").c_str());
  }
  // Analytic bodies use the same engine/preview boundary, with or without regions.
  for (const double hMm : {1.0,2.1,3.0}) {
    cryo::SourceBodySpec die;
    die.id="die"; die.x=0.004; die.y=0.004; die.w=0.004; die.d=0.004; die.h=hMm*0.001;
    die.power=10;
    die.regions={{"r",0,0,0,0.002,0.002,0.001,3}};
    const std::vector<const cryo::SourceBodySpec*> one{&die};
    const std::int64_t layers=
        cryo::plate::augmentGridForBodies(vox.grid,one,{},std::nullopt,std::nullopt)
            .placements.at(0).layers;
    const std::int64_t cap=columns*(nz+layers);
    for (const std::int64_t limit : {cap,cap-1}) {
      const std::string tag="body h "+std::to_string(hMm)+" mm, cap "+
                            (limit==cap ? "at" : "one under")+" the grown grid";
      auto in=engineInput(plate,dx);
      in.sourceBodies={die}; in.maxTotalCells=limit;
      const EngineVerdict engine=runEngine(in);
      const bool engineRefuses=!engine.ok&&engine.has("GRID_CAP_EXCEEDED_AFTER_AUGMENT");
      check(engineRefuses==(limit<cap),
            (tag+": the real engine gives the verdict this case is built for").c_str());
      const auto preview=buildPlacementPreview(plate,dx,{die},nullptr,nullptr,limit,std::nullopt);
      check(preview.ok==!engineRefuses,(tag+": the preview's cap verdict equals the engine's")
                                           .c_str());
      if (preview.ok)
        check(preview.addedLayers==layers&&preview.placements.at(0).layers==layers,
              (tag+": the preview's layer count is the engine's").c_str());
    }
    auto bare=die;
    bare.regions.clear();
    const auto bareAt=buildPlacementPreview(plate,dx,{bare},nullptr,nullptr,cap,std::nullopt);
    const auto bareUnder=buildPlacementPreview(plate,dx,{bare},nullptr,nullptr,cap-1,std::nullopt);
    check(bareAt.ok&&bareAt.addedLayers==layers&&!bareUnder.ok,
          ("body h "+std::to_string(hMm)+" mm without regions: the preview bound sits at the "
           "engine's layer count").c_str());
  }
}

// regionAdvisory's "Region power exceeds" sentence copies the engine's refusal (valid regions only,
// kRegionPowerSlack): it is shown exactly when the real solve refuses with OVERSUBSCRIBED.
void testRegionPowerSumAgainstRealEngine() {
  const auto plate=cryo::plate::makeBoxMesh({0,0,0},{0.012,0.012,0.006});
  cryo::SourceBodySpec body;
  body.id="die"; body.x=0.002; body.y=0.002; body.w=0.008; body.d=0.008; body.h=0.002;
  const auto agree=[&](const char* what, cryo::SourceBodySpec b, double power,
                       std::vector<cryo::HeatRegionSpec> regions, bool oversubscribed) {
    b.power=power; b.regions=std::move(regions);
    auto in=engineInput(plate,0.001);
    in.sourceBodies={b};
    const EngineVerdict engine=runEngine(in);
    const std::string tag=what;
    check(engine.has("SOURCE_BODY_REGION_OVERSUBSCRIBED")==oversubscribed&&
              (oversubscribed ? !engine.ok : engine.ok),
          (tag+": the real engine gives the verdict this case is built for").c_str());
    check((regionAdvisory(b,0.001).find("Region power exceeds")!=std::string::npos)==
              oversubscribed,(tag+": the advisory matches the engine's refusal").c_str());
  };
  const std::vector<cryo::HeatRegionSpec> pq{{"p",0,0,0,0.004,0.004,0.002,0.1},
                                            {"q",0.004,0,0,0.004,0.004,0.002,0.2}};
  agree("0.1 + 0.2 W on a 0.3 W body (inside the slack)",body,0.3,pq,false);
  agree("0.1 + 0.2 W on a 0.29 W body",body,0.29,pq,true);
  agree("an invalid region's 200 W on a 100 W body",body,100,
        {{"bad",0,0,0,0,0.004,0.004,200}},false);
}

// C7: the load-map advisory reads the region counts the owner of the advisory refreshes from the
// cached preview, with NO 3-D authoring state in play (the 2-D section and the heightfield never
// run the viewport's authoring block).
void testRegionCellsFollowTheInputsNotTheViewport() {
  const auto plate=cryo::plate::makeBoxMesh({0,0,0},{0.06,0.06,0.008});
  cryo::TriangleMesh shape=cryo::plate::makeBoxMesh({0.020,0.020,-0.002},{0.040,0.030,0});
  const auto wing=cryo::plate::makeBoxMesh({0.020,0.030,-0.002},{0.030,0.040,0});
  shape.positions.insert(shape.positions.end(),wing.positions.begin(),wing.positions.end());
  const std::vector<cryo::TriangleMesh> components{shape};
  cryo::SourceBodySpec die;
  die.id="die"; die.component=0; die.x=0.02; die.y=0.02; die.w=0.02; die.d=0.02; die.h=0.002;
  die.power=100;
  die.regions={{"in",0,0,0,0.004,0.004,0.002,10},{"notch",0.012,0.012,0,0.004,0.004,0.002,10}};
  const std::vector<cryo::SourceBodySpec> bodies{die};
  const auto owner=std::make_shared<const cryo::TriangleMesh>(plate);
  const auto inputsFor=[&](double voxel, const std::vector<cryo::SourceBodySpec>& b) {
    return makePlacementPreviewInputs(owner,owner.get(),voxel,b,&components,nullptr,std::nullopt,
                                      std::nullopt,std::nullopt);
  };

  PlacementPreviewCache cache;
  check(!regionCellsForAdvisory(cache,7),"nothing cached: no counts for any revision");
  const auto first=inputsFor(0.001,bodies);
  refreshRegionCellCounts(cache,first,7);
  const std::vector<std::vector<std::int64_t>> lShape{{32,0}};
  check(cache.regionCellsRevision==7&&cache.regionCells==lShape&&cache.grid,
        "the owner of the advisory gets the L's counts with no authoring or viewport state");
  const auto counts=regionCellsForAdvisory(cache,7);
  check(counts&&*counts==lShape&&!regionCellsForAdvisory(cache,8),
        "the counts are offered for their own revision only");
  check(counts&&regionAdvisory(die,0.001,&(*counts)[0]).find(
            "A region selects no cell of the component's voxel outline")==0,
        "so the notch region is named in every viewport mode");
  // A region edit moves the revision, not the geometry key: counts follow, nothing re-voxelizes.
  const PlacementPreview* built=cache.grid.get();
  const auto* cachedBodies=cache.key.bodies.data();
  const auto* componentData=components[0].positions.data();
  for (int frame=0;frame<250;++frame) {
    const auto frameInputs=inputsFor(0.001,bodies);
    check(frameInputs.bodies==&bodies&&frameInputs.components==&components&&
          ensurePlacementPreview(cache,frameInputs)==built,
          "camera/render frames borrow placement inputs and retain the built geometry");
  }
  check(cache.builds==1&&cache.key.bodies.data()==cachedBodies&&
        components[0].positions.data()==componentData,
        "unchanged frames neither reconstruct key arrays nor copy/rebuild component geometry");
  auto unzoned=die; unzoned.regions.clear();
  const std::vector<cryo::SourceBodySpec> unzonedBodies{unzoned};
  check(ensurePlacementPreview(cache,inputsFor(0.001,unzonedBodies))==built&&cache.builds==1,
        "removing the final region does not reconstruct the plate or body voxel grid");
  auto moved=die;
  moved.regions[1]={"notch",0.006,0.006,0,0.004,0.004,0.002,10};  // now over the L's body
  const std::vector<cryo::SourceBodySpec> movedBodies{moved};
  refreshRegionCellCounts(cache,inputsFor(0.001,movedBodies),8);
  check(cache.regionCellsRevision==8&&cache.grid.get()==built&&cache.regionCells.size()==1&&
            cache.regionCells[0].size()==2&&cache.regionCells[0][1]>0,
        "a region edit refreshes the counts on the cached preview");
  // A geometry change rebuilds the preview and recomputes the counts at the SAME revision.
  refreshRegionCellCounts(cache,inputsFor(0.002,movedBodies),8);
  check(cache.grid&&cache.builds==2&&near(cache.grid->grid.dx,0.002)&&
            cache.regionCells==previewRegionCellCounts(*cache.grid,movedBodies),
        "a rebuilt preview recomputes the counts even when the input revision did not move");
  // No component with regions: nothing is voxelized and the advisory gets an empty (bbox-only) list.
  auto box=die; box.component.reset();
  const std::vector<cryo::SourceBodySpec> boxBodies{box};
  PlacementPreviewCache bare;
  refreshRegionCellCounts(bare,inputsFor(0.001,boxBodies),3);
  const auto bareCounts=regionCellsForAdvisory(bare,3);
  check(!bare.grid&&bareCounts&&bareCounts->empty(),
        "an analytic body needs no preview and no outline counts");
  PlacementPreviewInputs none;
  check(ensurePlacementPreview(bare,none)==nullptr&&currentPlacementPreview(bare,none)==nullptr,
        "no mesh, no preview");
}

// C10: every warning-code constant plate_warning_codes.hpp declares is a REGISTERED engine code, so
// a rename on one side fails here instead of muting a tooltip. The header is scanned, so a
// constant added later is covered without anyone remembering to extend a list.
void testWarningCodeConstants() {
  using cryo::WarningSeverity;
  for (const std::string_view code : {cryostudio::ui::kSourceBodyComponentNotAdjacent,
                                      cryostudio::ui::kSourceBodyComponentOutsideGrid,
                                      cryostudio::ui::kSourceBodyComponentEmpty,
                                      cryostudio::ui::kSourceBodyComponentIntersectsPlate})
    check(cryo::isRegisteredWarning(std::string(code),WarningSeverity::Critical)&&
              !cryo::isRegisteredWarning(std::string(code),WarningSeverity::Warning),
          "a component refusal is registered Critical-only (so a Ready row can never carry it)");
  check(cryo::isRegisteredWarning(std::string(cryostudio::ui::kSourceBodyComponentUnresolved),
                                  WarningSeverity::Warning)&&
            !cryo::isRegisteredWarning(std::string(cryostudio::ui::kSourceBodyComponentUnresolved),
                                       WarningSeverity::Critical),
        "SOURCE_BODY_COMPONENT_UNRESOLVED is registered Warning-only (the body row can name it)");
  std::string path=__FILE__;
  for (int up=0; up<2; ++up) path=path.substr(0,path.find_last_of("/\\"));
  std::ifstream file(path+"/ui/platelab/plate_warning_codes.hpp");
  std::stringstream text;
  text<<file.rdbuf();
  const std::string source=text.str();
  std::size_t declarations=0;
  for (std::size_t at=0; (at=source.find("inline constexpr std::string_view",at))!=std::string::npos;
       ++at) {
    const std::size_t open=source.find('"',source.find('=',at));
    const std::size_t close=open==std::string::npos ? open : source.find('"',open+1);
    check(close!=std::string::npos,"a warning-code constant declares its string literal");
    if (close==std::string::npos) break;
    const std::string code=source.substr(open+1,close-open-1);
    ++declarations;
    check(cryo::isRegisteredCode(code),("plate_warning_codes.hpp constant is registered: "+code)
                                           .c_str());
  }
  check(declarations>=20,"the scan found the header's constants (a wrong path would find none)");
}
}
// A voxel size that trips the solve's solid-cell cap must not take placement down with it: the
// preview is rebuilt coarser (noted), loads stay drawable, and a refused preview still draws them.
void testPreviewSurvivesSolveCaps() {
  const auto plate=cryo::plate::makeBoxMesh({0,0,0},{0.06,0.06,0.008});
  // 0.25 mm over a 600,000 solid cap (the default of that time, passed explicitly): the user's
  // report ("Too many solid voxels", every load tint gone, every drag refused).
  const auto fine=buildPlacementPreview(plate,0.00025,{},nullptr,nullptr,{},600'000);
  check(fine.ok&&fine.requestedVoxelSize&&near(*fine.requestedVoxelSize,0.00025)&&
        fine.grid.dx>0.00025,"a solve-cap-tripping voxel size still builds a coarser preview");
  check(placementPreviewNote(&fine).find("0.25 mm")!=std::string::npos,
        "the coarsened preview says what was asked for");
  const auto exact=buildPlacementPreview(plate,0.001,{},nullptr,nullptr,{},{});
  check(exact.ok&&!exact.requestedVoxelSize&&placementPreviewNote(&exact).empty(),
        "an in-cap voxel size is untouched and silent");
  cryo::HeatSourceRect load;
  load.face=cryo::LoadFaceDir::PosZ; load.x=0.01; load.y=0.02; load.w=0.005; load.d=0.005;
  load.power=30;
  const std::array<std::array<double,3>,2> bounds{{{0,0,0},{0.06,0.06,0.008}}};
  const auto withGrid=placementQuads(bounds,{},{load},nullptr,&fine.grid,nullptr,nullptr);
  check(!withGrid.empty(),"a load is drawn on the coarsened preview");
  const auto noGrid=placementQuads(bounds,{},{load},nullptr,nullptr,nullptr,nullptr);
  check(noGrid.size()==1&&noGrid[0].outlineOnly,
        "without a grid the load is outlined once on the bounding box, not dropped");
  if (noGrid.size()==1) {
    const auto& q=noGrid[0];
    check(near(q.points[0][2],0.008)&&near(q.points[2][2],0.008),"+z load sits on the top plane");
    check(near(q.points[0][0],0.01)&&near(q.points[2][0],0.015)&&near(q.points[0][1],0.02)&&
          near(q.points[2][1],0.025),"the bbox quad is the authored rectangle");
  }
  // E19 no-cap (S6): an explicit key trips: today's note, which says the solve refuses.
  check(!fine.previewBoundOnly &&
            placementPreviewNote(&fine).find("exceeds a solve cell cap, so the solve will refuse") !=
                std::string::npos &&
            placementPreviewNote(&fine).find("too fine to preview") == std::string::npos,
        "E19: an explicit solid key trip keeps the solve-cap note");
  // E19 no-cap (S6): the preview runs on the UI thread and is bounded at 10,000,000 total /
  // 5,000,000 solid cells whatever the keys. A 480 x 400 x 64 = 12,288,000-cell grid with no key
  // is previewed coarser with the bound's note; the solve keeps the design's size.
  {
    const auto wide=cryo::plate::makeBoxMesh({0,0,0},{0.06,0.05,0.008});
    const std::string boundNote=
        "mm: the 0.125 mm voxel size is too fine to preview interactively. The solve uses 0.125 mm. "
        "Loads stay placeable.";
    const auto noKey=buildPlacementPreview(wide,0.000125,{},nullptr,nullptr,{},{});
    check(noKey.ok&&noKey.requestedVoxelSize&&near(*noKey.requestedVoxelSize,0.000125)&&
              noKey.grid.dx>0.000125&&noKey.previewBoundOnly,
          "E19: a 12,288,000-cell grid with no key gives a coarsened preview");
    const std::string note=placementPreviewNote(&noKey);
    check(note.rfind("Preview shown at ",0)==0&&note.find(boundNote)!=std::string::npos,
          "E19: the coarsened no-key preview says it is too fine to preview interactively");
    // Keys above the bound: the bound still binds (the preview never builds 12,288,000 cells).
    const auto highKeys=buildPlacementPreview(wide,0.000125,{},nullptr,nullptr,20'000'000,20'000'000);
    check(highKeys.ok&&highKeys.requestedVoxelSize&&highKeys.previewBoundOnly&&
              placementPreviewNote(&highKeys).find(boundNote)!=std::string::npos,
          "E19: keys above the bound: the preview is bounded, with the bound's note");
    // The solid bound: 400 x 334 x 54 = 7,214,400 cells (under the total bound), all solid (over
    // the 5,000,000-solid bound), no key: previewed coarser with the bound's note.
    const auto solidBound=buildPlacementPreview(wide,0.00015,{},nullptr,nullptr,{},{});
    check(solidBound.ok&&solidBound.requestedVoxelSize&&near(*solidBound.requestedVoxelSize,0.00015)&&
              solidBound.previewBoundOnly,
          "E19: a 7.2M-cell all-solid grid with no key is previewed coarser (the solid bound)");
    // A total key the grid is over: the solve refuses too, so today's note.
    const auto lowKey=buildPlacementPreview(wide,0.000125,{},nullptr,nullptr,11'000'000,{});
    check(lowKey.ok&&lowKey.requestedVoxelSize&&!lowKey.previewBoundOnly&&
              placementPreviewNote(&lowKey).find("exceeds a solve cell cap, so the solve will refuse")!=
                  std::string::npos,
          "E19: an explicit total key under the grid keeps the solve-cap note");
  }
  cryostudio::ui::PlacementPreview refused;
  refused.ok=false; refused.error="Mesh bounding box is not finite";
  check(placementPreviewNote(&refused).find("unavailable")!=std::string::npos&&
        placementPreviewNote(nullptr).empty(),"a refused preview is explained, none is silent");
}

void testExactAuthoringPrecision() {
  using namespace cryostudio::ui;
  const std::array<double,3> datum{0.01,0.02,0.03};
  for (int dir = 0; dir < 6; ++dir) {
    const auto axes = loadFaceInPlaneAxes(dir);
    const std::array<double,3> point{0.0123456789,0.0245678912,0.0345678912};
    const auto load = loadFromPick(dir,point,datum,0.0123456789,0.0234567891,30);
    check(load.w == 0.0123456789 * 0.001 && load.d == 0.0234567891 * 0.001,
          "all six picked faces keep exact dimensions below the legacy snap floor");
    check(near(load.x + load.w * 0.5,point[axes[0]]-datum[axes[0]]) &&
          near(load.y + load.d * 0.5,point[axes[1]]-datum[axes[1]]),
          "all six picked faces retain the exact picked center");
  }
  cryo::SourceBodySpec body; body.w=body.d=0.02; body.h=0.002; body.power=30;
  cryo::HeatRegionSpec region{"hot",0.00123,0.00234,0,0.004,0.004,0.001,10};
  for (const auto field : {RegionGeomField::W,RegionGeomField::D,RegionGeomField::H}) {
    const auto edited=withRegionGeom(region,field,0.0123456789,body);
    const double size=field==RegionGeomField::W?edited.w:field==RegionGeomField::D?edited.d:edited.h;
    check(size==0.0123456789 * 0.001,"every region extent keeps exact positive precision");
  }
  body.regions={withRegionGeom(region,RegionGeomField::W,0.0123456789,body)};
  check(regionAdvisory(body,0.001).find("thinner than one voxel")!=std::string::npos,
        "subvoxel authoring retains the grid-resolution advisory");
  cryo::VoxelGridInfo grid; grid.nx=grid.ny=grid.nz=1; grid.dx=0.001;
  const auto small=loadFromPick(5,{0.0001,0.0001,0.001},{},0.0123456789,0.0123456789,30);
  const auto checkSmall=checkLoadPlacement(grid,{1},{},{0.0001,0.0001,0.001},small);
  check(!checkSmall.ok&&checkSmall.chargedCells.empty()&&!checkSmall.reason.empty(),
        "a precise load selecting no cell is refused with a resolution explanation");
}

int main() {
  {
    std::vector<cryo::HeatSourceRect> sources(7);
    for(int face=0;face<6;++face)sources[face].face=static_cast<cryo::LoadFaceDir>(face);
    const std::set<int> selected{0,1,2,3,4,5,6};
    for(int face=0;face<6;++face) {
      auto expected=std::vector<std::size_t>{static_cast<std::size_t>(face)};
      if(face==4)expected.push_back(6);
      check(plateFaceSourceIndices(sources,face)==expected,"one physical face retains global authored source indices");
      const auto visible=plateFaceSourceSelection(selected,sources,face);
      check(visible.size()==expected.size() && selected.size()==7,
            "face filtering preserves selection belonging to every other face");
    }
    check(plateFaceSourceIndices(sources,-1).empty() && plateFaceSourceIndices(sources,6).empty(),
          "unknown face context cannot silently show a fused projection");
  }
  testExactAuthoringPrecision();
  testPickEngineAgreement(); testActualSampleAndRecessedOverlay(); testRegionTransitions();
  testPlacementGestureModel(); testOwnerAwareLoadCommit(); testPlanViewRefusals();
  testRealEnginePlacementRows(); testPlacementPreviewKey();
  testSourceFace(); testComponentOutlineRegions();
  testPlanGuardsAgainstRealEngine(); testAugmentationCapsAgainstRealEngine();
  testRegionPowerSumAgainstRealEngine(); testRegionCellsFollowTheInputsNotTheViewport();
  testWarningCodeConstants(); testPreviewSurvivesSolveCaps();
  for (const auto code : {cryostudio::ui::kRegionEmpty, cryostudio::ui::kRegionOverlap,
                          cryostudio::ui::kRegionOversubscribed, cryostudio::ui::kLoadFaceUnsupported,
                          cryostudio::ui::kLoadFootprintQuantized, cryostudio::ui::kLoadFaceUnwetted})
    check(cryo::isRegisteredCode(std::string(code)), "new placement warning constant is registered");
  return failures ? 1 : 0;
}
