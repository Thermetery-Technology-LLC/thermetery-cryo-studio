// ============================================================================================
// pick_test.cpp — CPU picking (U1a): rayFromCamera vs node three.js references, geometry
// proxy hits (part OBB / tube capsule / waypoint sphere / port nub), nearest-t across
// targets, tie stability, and miss ⇒ nullopt.
//
// RAY REFERENCE METHOD: the expected origins/directions were generated with the repo's
// pinned three@0.185.1 (node_modules junction into the worktree; scripts import 'three'):
//   const cam = new PerspectiveCamera(45, 1.5, 0.05, 100);
//   cam.position.set(2.4, 1.9, 2.6); cam.lookAt(0, 0.15, 0); cam.updateMatrixWorld(true);
//   new Raycaster().setFromCamera(new Vector2(ndcX, ndcY), cam);
// printed at 17 significant digits. three composes matrixWorld through a quaternion
// round-trip (Object3D.lookAt → quaternion → compose) that the native lookAt-basis
// cameraWorldMatrix skips, so directions are gated at 1e-12 abs (observed agreement ~1 ulp);
// the origin is the camera position verbatim (exact).
//
// Part-OBB t gates use 1e-6 tolerances: the per-kind y-extent derives from the tessellated
// f32 vertex buffers (MeshBuffers positions are float by contract), so expected heights
// written as doubles differ by the f32 rounding (~1e-8).
// ============================================================================================
#include <cmath>

#include "cryo/app/graph_types.hpp"
#include "cryo/app/tubes/gauges.hpp"
#include "cryo/app/workshop/camera.hpp"
#include "cryo/app/workshop/pick.hpp"
#include "cryo/app/workshop_state.hpp"
#include "golden.hpp"

using namespace cryo::app;
using namespace cryo::app::workshop;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

constexpr double kPi = 3.141592653589793;

bool near3(const Vec3& v, double x, double y, double z, double tol) {
  return std::abs(v.x - x) <= tol && std::abs(v.y - y) <= tol && std::abs(v.z - z) <= tol;
}

PartNode makeNode(const std::string& id, PartKind kind) {
  PartNode n;
  n.id = id;
  n.data = defaultPartData(kind);
  return n;
}

PartTransform at(double x, double y, double z, double rotationY = 0) {
  PartTransform t;
  t.position = {x, y, z};
  t.rotationY = rotationY;
  return t;
}

Ray rayDown(double x, double z, double fromY = 1.0) {
  Ray r;
  r.origin = Vec3(x, fromY, z);
  r.direction = Vec3(0, -1, 0);
  return r;
}

}  // namespace

int main() {
  // --- rayFromCamera vs node three references (method in the file header) ---------------------
  {
    const WorkshopCamera cam = *cameraPreset("default");
    struct RefRay {
      double ndcX, ndcY;
      double dx, dy, dz;
    };
    const RefRay refs[] = {
        {0, 0, -0.60798473301949885, -0.44332220116005100, -0.65865012743778917},
        {0.35, -0.2, -0.41226678021761998, -0.50410978611340662, -0.75888696488587282},
        {-0.8, 0.6, -0.91601124618730856, -0.19278227428016542, -0.35179310905948824},
    };
    for (const RefRay& ref : refs) {
      const Ray ray = rayFromCamera(cam, 1.5, ref.ndcX, ref.ndcY);
      check(ray.origin.x == 2.4 && ray.origin.y == 1.9 && ray.origin.z == 2.6,
            "ray origin is the camera position (exact)");
      check(near3(ray.direction, ref.dx, ref.dy, ref.dz, 1e-12),
            "ray direction matches three Raycaster.setFromCamera (1e-12)");
    }
  }

  // --- scene: compressor + condenser + one tube -----------------------------------------------
  std::vector<PartNode> nodes;
  nodes.push_back(makeNode("c1", PartKind::Compressor));
  nodes.push_back(makeNode("d1", PartKind::Condenser));
  PartEdge edge;
  edge.id = "e1";
  edge.source = "c1";
  edge.target = "d1";
  std::vector<PartEdge> edges{edge};

  WorkshopState ws;
  ws.transforms.upsert("c1", at(-0.5, 0, 0));
  ws.transforms.upsert("d1", at(0.5, 0, 0));
  TubeRoute route;
  route.gaugeId = "3/8";
  route.autoRouted = true;
  ws.routes.upsert("e1", route);

  PickInputs in;
  in.nodes = &nodes;
  in.edges = &edges;
  in.workshop = &ws;

  const double od = tubes::gaugeById("3/8")->od;  // 0.009525 m

  // --- part OBB: footprint x/z × per-kind tessellated y-extent --------------------------------
  {
    // Compressor: foot at y = 0, dome top at foot + body + dome radius = 0.015 + 0.22 + 0.09.
    const auto hit = pickScene(in, rayDown(-0.5, 0.0));
    check(hit.has_value(), "vertical ray hits the compressor");
    if (hit.has_value()) {
      check(hit->kind == PickResult::Kind::Part && hit->id == "c1", "compressor part hit");
      check(std::abs(hit->t - (1.0 - 0.325)) <= 1e-6, "hit t at the dome top (y = 0.325)");
      check(near3(hit->point, -0.5, 0.325, 0.0, 1e-6), "hit point on the dome top");
    }
    // Footprint edge: the z half-extent is 0.09 — just outside misses, just inside hits (the
    // proxy is the exact box, so the roof height is yMax across the whole footprint).
    check(!pickScene(in, rayDown(-0.5, 0.091)).has_value(),
          "just outside the compressor footprint misses everything");
    const auto edgeHit = pickScene(in, rayDown(-0.5, 0.089));
    check(edgeHit.has_value() && edgeHit->kind == PickResult::Kind::Part &&
              edgeHit->id == "c1",
          "just inside the footprint still hits the box roof");
    // Condenser: core is CENTERED — y-extent [-0.0945, 0.0945] via the 1.05-scaled fins.
    const auto ch = pickScene(in, rayDown(0.5, 0.0));
    check(ch.has_value() && ch->kind == PickResult::Kind::Part && ch->id == "d1",
          "vertical ray hits the condenser");
    if (ch.has_value()) {
      check(std::abs(ch->t - (1.0 - 0.18 * 1.05 / 2)) <= 1e-6,
            "condenser hit t at the fin top (centered y-extent)");
    }
  }

  // --- part OBB honours the Y rotation (rotation-hulled box) ----------------------------------
  {
    std::vector<PartNode> rn{makeNode("d1", PartKind::Condenser)};
    std::vector<PartEdge> re;
    WorkshopState rws;
    rws.transforms.upsert("d1", at(0, 0, 0, kPi / 2));
    PickInputs rin;
    rin.nodes = &rn;
    rin.edges = &re;
    rin.workshop = &rws;
    // Unrotated the condenser spans z ∈ [-0.045, 0.045]; rotated 90° its 0.28 width lies
    // along world z, so (0, ·, 0.12) is inside the rotated box and outside the unrotated one.
    check(pickScene(rin, rayDown(0.0, 0.12)).has_value(), "rotated condenser hit at z=0.12");
    rws.transforms.upsert("d1", at(0, 0, 0, 0));
    check(!pickScene(rin, rayDown(0.0, 0.12)).has_value(), "unrotated condenser misses z=0.12");
  }

  // --- tube capsule sweep (same sampleCount rule as routeSync, radius od/2) -------------------
  {
    // The auto route leaves the compressor's out port (-0.41, 0.15, 0) along +x with a
    // 0.0667 m lead-out; x = -0.35 sits on that straight, clear of the port nub and the
    // first fillet. Hit at od/2 above the centerline.
    const auto hit = pickScene(in, rayDown(-0.35, 0.0));
    check(hit.has_value() && hit->kind == PickResult::Kind::Tube && hit->id == "e1",
          "vertical ray over the lead-out hits the tube");
    if (hit.has_value() && hit->kind == PickResult::Kind::Tube) {
      check(std::abs(hit->t - (1.0 - (0.15 + od / 2))) <= 1e-9,
            "tube hit t at od/2 above the lead-out centerline");
    }
  }

  // --- waypoint spheres: selected tube only, radius od·1.6 ------------------------------------
  {
    TubeRoute manual;
    manual.gaugeId = "3/8";
    manual.autoRouted = false;
    manual.waypoints.push_back({0.0, 0.3, 0.0});
    ws.routes.upsert("e1", manual);

    // Not selected: no handles — the vertical ray through the waypoint hits the TUBE (the
    // fillet arc under the corner), never a Waypoint.
    ws.selected = std::nullopt;
    const auto idle = pickScene(in, rayDown(0.0, 0.0));
    check(idle.has_value() && idle->kind == PickResult::Kind::Tube,
          "idle tube exposes no waypoint handles (tube body hit instead)");

    // Selected: the sphere (radius od·1.6 = 0.01524, centered at the waypoint) intercepts
    // above the fillet — nearest-t wins.
    ws.selected = WorkshopSelection{WorkshopSelection::Kind::Tube, "e1", std::nullopt};
    const auto hit = pickScene(in, rayDown(0.0, 0.0));
    check(hit.has_value() && hit->kind == PickResult::Kind::Waypoint,
          "selected tube's waypoint sphere wins by nearest-t");
    if (hit.has_value() && hit->kind == PickResult::Kind::Waypoint) {
      check(hit->id == "e1" && hit->waypointIndex == 0, "waypoint identity");
      check(std::abs(hit->t - (1.0 - (0.3 + od * 1.6))) <= 1e-12,
            "sphere entry at od·1.6 above the waypoint");
    }
    ws.routes.upsert("e1", route);  // restore the auto route
    ws.selected = std::nullopt;
  }

  // --- port nubs: 0.012 spheres at anchorWorldPose, nearest-t over the tube -------------------
  {
    // Compressor out anchor sits at (-0.41, 0.15, 0) — exactly on the OBB face, so probe
    // 1.5 mm outside the box (still inside the nub sphere): the nub's larger radius makes it
    // the nearest hit over the tube lead-out running through the same point.
    const auto hit = pickScene(in, rayDown(-0.4085, 0.0));
    check(hit.has_value() && hit->kind == PickResult::Kind::PortNub,
          "port nub wins by nearest-t over the tube at the port");
    if (hit.has_value() && hit->kind == PickResult::Kind::PortNub) {
      check(hit->id == "c1" && hit->portId == "out", "nub identity (node + port id)");
      const double expected = 0.85 - std::sqrt(0.012 * 0.012 - 0.0015 * 0.0015);
      check(std::abs(hit->t - expected) <= 1e-9, "nub entry height (sphere chord)");
    }
  }

  // --- nearest-t across kinds: first box along a horizontal ray -------------------------------
  {
    Ray r;
    r.origin = Vec3(1.0, 0.05, 0.0);
    r.direction = Vec3(-1, 0, 0);
    const auto hit = pickScene(in, r);
    check(hit.has_value(), "horizontal ray hits something");
    if (hit.has_value()) {
      // The condenser face at x = 0.64 comes before the compressor face at x = -0.41.
      check(hit->kind == PickResult::Kind::Part && hit->id == "d1",
            "nearest-t: the first box along the ray wins");
      check(std::abs(hit->t - (1.0 - 0.64)) <= 1e-12, "condenser face at x = 0.64");
    }
  }

  // --- exact tie stability: two identical tubes — first in edges order wins -------------------
  {
    PartEdge dup = edge;
    dup.id = "e2";
    std::vector<PartEdge> two{edge, dup};
    WorkshopState wsDup;
    wsDup.transforms.upsert("c1", at(-0.5, 0, 0));
    wsDup.transforms.upsert("d1", at(0.5, 0, 0));
    wsDup.routes.upsert("e1", route);
    wsDup.routes.upsert("e2", route);
    PickInputs din;
    din.nodes = &nodes;
    din.edges = &two;
    din.workshop = &wsDup;
    const auto hit = pickScene(din, rayDown(-0.35, 0.0));
    check(hit.has_value() && hit->kind == PickResult::Kind::Tube && hit->id == "e1",
          "bit-identical overlapping tubes: first in edges order wins (stable)");
    // (A true cross-kind exact tie is not constructible without contrived arithmetic — the
    // Waypoint > PortNub > Tube > Part rank only acts on bit-equal t; the nearest-t cases
    // above cover every kind pair that can physically coincide.)
  }

  // --- miss ⇒ nullopt (the click-miss deselect rule) -------------------------------------------
  check(!pickScene(in, rayDown(5.0, 5.0)).has_value(), "far-away ray misses everything");
  {
    Ray up;
    up.origin = Vec3(-0.5, 1.0, 0.0);
    up.direction = Vec3(0, 1, 0);
    check(!pickScene(in, up).has_value(), "ray pointing away misses (no negative-t hits)");
  }

  return exitCode();
}
