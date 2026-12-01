#include "ui/platelab/die_handle_model.hpp"

#include <cmath>
#include <cstdio>
#include <limits>

namespace {
using namespace cryostudio;
using namespace cryostudio::ui;
using Point = std::array<double, 3>;

int failures = 0;
void check(bool value, const char* message) {
  if (!value) { ++failures; std::fprintf(stderr, "FAIL: %s\n", message); }
}
bool close(double a, double b) { return std::abs(a-b) < 1e-12; }

CursorRay rayAt(const DieHandlePlane& plane, Point point, double du, double dv) {
  const int normal = plane.dir / 2;
  point[plane.axes[0]] += du;
  point[plane.axes[1]] += dv;
  point[normal] += 1.0;
  CursorRay ray{point, {}};
  ray.dir[normal] = -1.0;
  return ray;
}
}

int main() {
  const OrbitBounds bounds{Point{-0.03,0.10,0.12}, Point{0.05,0.19,0.18}};
  cryo::HeatSourceRect die{0.005,0.006,0.018,0.012,400,"die"};
  die.contactResistance = 0.02;
  struct Grip { DieHandle handle; int u, v; };
  constexpr Grip grips[]{
    {DieHandle::Move,0,0},{DieHandle::MinU,-1,0},{DieHandle::MaxU,1,0},
    {DieHandle::MinV,0,-1},{DieHandle::MaxV,0,1},
    {DieHandle::MinUMinV,-1,-1},{DieHandle::MaxUMinV,1,-1},
    {DieHandle::MaxUMaxV,1,1},{DieHandle::MinUMaxV,-1,1}};
  for (int dir=0; dir<6; ++dir) {
    die.face = static_cast<cryo::LoadFaceDir>(dir);
    const auto plane = dieHandlePlane(die,bounds);
    if (!plane) { check(false, "face available"); continue; }
    const int normal = dir/2, u = normal==0 ? 1 : 0, v = normal==2 ? 1 : 2;
    check(plane->dir==dir && plane->axes==std::array<int,2>{u,v},
          "side-face offsets follow ascending world axes");
    for (const auto& grip : grips) {
      auto grab = dieHandlePoint(*plane,die,grip.handle);
      check(close(grab[normal],bounds[dir%2][normal]) &&
            close(grab[u],bounds[0][u]+die.x+0.5*(grip.u+1)*die.w) &&
            close(grab[v],bounds[0][v]+die.y+0.5*(grip.v+1)*die.d), "world handle anchor");
      grab[u] += 0.0003;
      grab[v] -= 0.0006;
      const double du=0.001, dv=-0.002;
      const auto next=dragDieHandle(*plane,die,grip.handle,grab,rayAt(*plane,grab,du,dv));
      const bool move=grip.handle==DieHandle::Move;
      check(next && close(next->x,die.x + (move || grip.u<0 ? du : 0.0)) &&
            close(next->y,die.y + (move || grip.v<0 ? dv : 0.0)) &&
            close(next->w,die.w + grip.u*du) && close(next->d,die.d + grip.v*dv),
            "move or resize from original pointer, opposite edge fixed");
      check(next && next->face==die.face && next->label==die.label && next->power==die.power &&
            next->contactResistance==die.contactResistance, "preserve source metadata during preview");

      const auto snapped = dragDieHandle(*plane, die, grip.handle, grab,
                                         rayAt(*plane, grab, 0.0013, -0.0012), 0.0025);
      const double left = move || grip.u < 0 ? 0.0075 : die.x;
      const double bottom = move || grip.v < 0 ? 0.005 : die.y;
      const double right = move ? left + die.w : grip.u > 0 ? 0.025 : die.x + die.w;
      const double top = move ? bottom + die.d : grip.v > 0 ? 0.0175 : die.y + die.d;
      check(snapped && close(snapped->x, left) && close(snapped->y, bottom) &&
            close(snapped->x + snapped->w, right) && close(snapped->y + snapped->d, top),
            "each handle snaps its controlled plate-local coordinates on all six faces");
    }
  }

  die.face.reset();  // legacy authored load uses -Z
  const cryo::IhsBlockSpec slab{0.003,0.004,0.023,0.020,2};
  const auto plane = dieHandlePlane(die,bounds,slab);
  if (!plane) return 1;
  check(plane->dir==4 && close(plane->origin[2],bounds[0][2]-0.002), "exact IHS underside");
  auto grab=dieHandlePoint(*plane,die,DieHandle::Move);
  auto next=dragDieHandle(*plane,die,DieHandle::Move,grab,rayAt(*plane,grab,1,-1));
  check(next && close(next->x,slab.x+slab.w-die.w) && close(next->y,slab.y) &&
        next->w==die.w && next->d==die.d && !next->face, "move to IHS boundary retains size and legacy face");
  next=dragDieHandle(*plane,die,DieHandle::MaxUMaxV,grab,rayAt(*plane,grab,1,1));
  const auto resizedPlane = next ? dieHandlePlane(*next,bounds,slab) : std::nullopt;
  check(next && close(next->x+next->w,slab.x+slab.w) && close(next->y+next->d,slab.y+slab.d) &&
        resizedPlane && resizedPlane->origin==plane->origin, "exact engine attachment at clamped corner");
  next=dragDieHandle(*plane,die,DieHandle::MinUMaxV,grab,rayAt(*plane,grab,1,-1));
  check(next && next->w>0 && next->d>0 && close(next->x+next->w,die.x+die.w) && next->y==die.y,
        "crossing opposite edges keeps the fixed boundaries and positive sizes");

  const auto drag = [&](DieHandle handle, double du, double dv, double spacing) {
    return dragDieHandle(*plane, die, handle, grab, rayAt(*plane, grab, du, dv), spacing);
  };
  next = drag(DieHandle::Move, 1, -1, 0.0025);
  check(next && close(next->x, 0.0075) && close(next->y, 0.005) &&
        next->w == die.w && next->d == die.d,
        "off-grid IHS limits choose nearest feasible plate-anchored line");
  next = drag(DieHandle::MaxUMaxV, 1, 1, 0.0025);
  check(next && close(next->x + next->w, 0.025) && close(next->y + next->d, 0.0225),
        "off-grid outer boundaries only admit interior grid lines");
  next = drag(DieHandle::MinUMaxV, 1, -1, 0.0025);
  check(next && close(next->x, 0.0225) && close(next->x + next->w, die.x + die.w) &&
        close(next->y + next->d, 0.0075) && next->y == die.y,
        "crossing opposite sides on a grid keeps positive size and fixed edges");
  next = drag(DieHandle::Move, 0.00125, 0, 0.0025);
  check(next && close(next->x, 0.0075) && close(next->y, 0.005),
        "midpoint ties round upward and a horizontal move aligns both offsets");
  next = drag(DieHandle::Move, 0, 0, 0.0025);
  check(next && next->x == die.x && next->y == die.y && next->w == die.w && next->d == die.d,
        "return to press position restores original off-grid coordinates exactly");
  next = drag(DieHandle::MinU, 0, 0.003, 0.0025);
  check(next && next->x == die.x && next->w == die.w && next->y == die.y && next->d == die.d,
        "perpendicular movement alone cannot resize an edge");
  next = drag(DieHandle::MaxUMinV, 1, -1, 0.050);
  check(next && next->x == die.x && next->w == die.w && next->y == die.y && next->d == die.d,
        "coarse grid with no legal lines preserves the original footprint");
  next = drag(DieHandle::Move, 1, 1, std::numeric_limits<double>::denorm_min());
  check(next && close(next->x, 0.008) && close(next->y, 0.012),
        "very fine grid does not overflow its grid indices");
  const auto invalid=std::numeric_limits<double>::quiet_NaN();
  check(!drag(DieHandle::Move, 0.001, 0, invalid) &&
        !drag(DieHandle::Move, 0.001, 0, 0) && !drag(DieHandle::Move, 0.001, 0, -0.001),
        "invalid enabled spacing is rejected");
  check(!dragDieHandle(*plane,die,DieHandle::Move,grab,{grab,{1,0,0}}), "edge-on ray");
  check(!dragDieHandle(*plane,die,DieHandle::Move,grab,{{0,0,1},{0,0,1}}), "plane behind pointer");
  check(!dragDieHandle(*plane,die,DieHandle::Move,{invalid,0,0},rayAt(*plane,grab,0,0)), "malformed grab");
  die.x=0.04;
  const auto plate = dieHandlePlane(die,bounds,slab);
  check(plate && plate->origin[2]==bounds[0][2] && plate->minOffset[0]==0,
        "off-slab source edits on the base plate");
  die.w=invalid;
  check(!dieHandlePlane(die,bounds), "invalid rectangle disabled");
  return failures ? 1 : 0;
}
