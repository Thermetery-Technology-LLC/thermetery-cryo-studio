// ============================================================================================
// camera_test.cpp — workshop orbit camera (U1a): the two pinned dump presets, view/projection
// parity with the vec_math kernel, and the applyOrbit clamps (polar (0.0001, π/2 − 0.02],
// distance [0.6, 12], azimuth free, pan moves target + position together in the view plane).
// Damping is pinned instantaneous (recorded deviation, camera.hpp:8-12) — nothing to settle.
// ============================================================================================
#include <cmath>

#include "cryo/app/vec_math.hpp"
#include "cryo/app/workshop/camera.hpp"
#include "golden.hpp"

using namespace cryo::app;
using namespace cryo::app::workshop;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

constexpr double kPi = 3.141592653589793;

bool near(double a, double b, double tol = 1e-12) { return std::abs(a - b) <= tol; }

double distanceOf(const WorkshopCamera& cam) {
  return cam.position.clone().sub(cam.target).length();
}

double polarOf(const WorkshopCamera& cam) {
  const Vec3 offset = cam.position.clone().sub(cam.target);
  return std::acos(std::fmax(-1.0, std::fmin(1.0, offset.y / offset.length())));
}

}  // namespace

int main() {
  // --- presets (camera.hpp:14-19) -------------------------------------------------------------
  {
    const WorkshopCamera* def = cameraPreset("default");
    check(def != nullptr, "default preset exists");
    if (def != nullptr) {
      check(def->position.x == 2.4 && def->position.y == 1.9 && def->position.z == 2.6,
            "default position [2.4, 1.9, 2.6]");
      check(def->target.x == 0 && def->target.y == 0.15 && def->target.z == 0,
            "default target [0, 0.15, 0]");
    }
    const WorkshopCamera* top = cameraPreset("top");
    check(top != nullptr, "top preset exists");
    if (top != nullptr) {
      check(top->position.x == 0 && top->position.y == 6 && top->position.z == 0.001,
            "top position [0, 6, 0.001]");
      check(top->target.x == 0 && top->target.y == 0.15 && top->target.z == 0,
            "top target [0, 0.15, 0]");
    }
    check(cameraPreset("front") == nullptr, "unknown preset is nullptr");
    check(cameraPreset("") == nullptr, "empty preset is nullptr");
  }

  // --- view/projection go through vec_math EXCLUSIVELY (bit-equal) ----------------------------
  {
    const WorkshopCamera cam = *cameraPreset("default");
    const Mat4 view = viewMatrix(cam);
    const Mat4 expectView = cameraViewMatrix(cam.position, cam.target);
    check(view.elements == expectView.elements, "viewMatrix == vec_math cameraViewMatrix");

    const Mat4 proj = projectionMatrix(cam, 1.5);
    const Mat4 expectProj = perspectiveProjection(45, 1.5, 0.05, 100);
    check(proj.elements == expectProj.elements,
          "projectionMatrix == vec_math perspectiveProjection(45, aspect, 0.05, 100)");

    // Sanity anchors of the pinned frustum constants.
    check(near(proj.elements[11], -1.0, 0.0), "projection te[11] = -1");
    check(near(proj.elements[10], -(100.0 + 0.05) / (100.0 - 0.05)), "projection depth c");
  }

  // --- applyOrbit: polar clamp (0.0001, π/2 − 0.02] --------------------------------------------
  {
    WorkshopCamera cam = *cameraPreset("default");
    OrbitDelta d;
    d.polar = 10;  // way past the horizon clamp
    applyOrbit(cam, d);
    check(near(polarOf(cam), kOrbitMaxPolarAngle, 1e-9), "polar clamps to maxPolarAngle");

    d.polar = -10;  // way past the top pole clamp
    applyOrbit(cam, d);
    check(near(polarOf(cam), 0.0001, 1e-9), "polar clamps to the 0.0001 floor");
  }

  // --- applyOrbit: distance clamp [0.6, 12] along the view ray --------------------------------
  {
    WorkshopCamera cam = *cameraPreset("default");
    OrbitDelta d;
    d.dolly = 100;
    applyOrbit(cam, d);
    check(near(distanceOf(cam), kOrbitMaxDistance, 1e-9), "dolly out clamps to maxDistance");
    d.dolly = 1e-9;
    applyOrbit(cam, d);
    check(near(distanceOf(cam), kOrbitMinDistance, 1e-9), "dolly in clamps to minDistance");
    // Target untouched by a pure dolly.
    check(cam.target.x == 0 && cam.target.y == 0.15 && cam.target.z == 0,
          "dolly leaves the target alone");
  }

  // --- applyOrbit: azimuth free (no clamp), radius/polar invariant under pure azimuth ---------
  {
    WorkshopCamera cam = *cameraPreset("default");
    const double r0 = distanceOf(cam);
    const double phi0 = polarOf(cam);
    OrbitDelta d;
    d.azimuth = 2 * kPi + 0.3;  // wraps past a full turn — no clamp anywhere
    applyOrbit(cam, d);
    check(near(distanceOf(cam), r0, 1e-12), "pure azimuth keeps the distance");
    check(near(polarOf(cam), phi0, 1e-12), "pure azimuth keeps the polar angle");
    check(near(cam.position.y, cameraPreset("default")->position.y, 1e-12),
          "pure azimuth keeps the height (rotation about +Y)");
  }

  // --- applyOrbit: pan moves target and position together in the view plane -------------------
  {
    WorkshopCamera cam = *cameraPreset("default");
    const Vec3 target0 = cam.target;
    const double r0 = distanceOf(cam);
    // The pan basis is the camera world matrix's X (right) / Y (up) columns.
    const Mat4 world = cameraWorldMatrix(cam.position, cam.target);
    const auto& te = world.elements;
    const Vec3 expectOffset = Vec3()
                                  .addScaledVector(Vec3(te[0], te[1], te[2]), 0.1)
                                  .addScaledVector(Vec3(te[4], te[5], te[6]), 0.2);
    OrbitDelta d;
    d.panX = 0.1;
    d.panY = 0.2;
    applyOrbit(cam, d);
    check(near(cam.target.x, target0.x + expectOffset.x) &&
              near(cam.target.y, target0.y + expectOffset.y) &&
              near(cam.target.z, target0.z + expectOffset.z),
          "pan moves the target by the view-plane offset");
    check(near(distanceOf(cam), r0, 1e-12), "pan keeps the orbit distance");
    check(near(polarOf(cam), polarOf(*cameraPreset("default")), 1e-12),
          "pan keeps the polar angle");
  }

  // --- applyOrbit: identity delta is a (numerical) no-op --------------------------------------
  {
    WorkshopCamera cam = *cameraPreset("default");
    applyOrbit(cam, OrbitDelta{});
    check(near(cam.position.x, 2.4) && near(cam.position.y, 1.9) && near(cam.position.z, 2.6),
          "identity orbit delta leaves the pose (to spherical round-trip precision)");
  }

  {
    WorkshopCamera cam = *cameraPreset("default");
    const Vec3 anchor(0.35,0.21,-0.27);
    const auto project = [&](const Vec3& point) {
      return applyMatrix4(applyMatrix4(point,viewMatrix(cam)),projectionMatrix(cam,1.7));
    };
    const Vec3 before = project(anchor);
    const double radius = distanceOf(cam);
    zoomTowardPoint(cam,anchor,0.75);
    const Vec3 after = project(anchor);
    check(near(after.x,before.x) && near(after.y,before.y),
          "anchored zoom preserves off-center anchor screen position");
    check(near(distanceOf(cam),radius*0.75),"anchored zoom applies the distance factor");
    zoomTowardPoint(cam,anchor,1e-9);
    check(near(distanceOf(cam),kOrbitMinDistance),"anchored zoom respects minimum distance");
    const auto clamped = project(anchor);
    check(near(clamped.x,before.x) && near(clamped.y,before.y),
          "clamped anchored zoom also preserves screen position");
  }
  return exitCode();
}
