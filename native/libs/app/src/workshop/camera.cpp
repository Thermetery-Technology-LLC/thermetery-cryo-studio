// ============================================================================================
// workshop/camera.cpp — workshop orbit camera (U1a). Constants and clamps from
// scene/CameraRig.tsx + drei OrbitControls (see camera.hpp contract header); view/projection
// go through cryo/app/vec_math.hpp EXCLUSIVELY so CPU dumps and picking reproduce the web's
// three.js numbers.
//
// RECORDED DEVIATION (contract-anticipated, camera.hpp:8-12): damping (drei dampingFactor
// 0.12) is NOT implemented — applyOrbit pins INSTANTANEOUS response. Damping is a feel-only
// feature; every dump path uses the settled pose by construction, so nothing observable
// through --dump-workshop/--ws-image can differ. U1b may add a per-frame lerp later without
// touching this module.
//
// applyOrbit mirrors three.js OrbitControls.update() (the drei wrapper's underlying
// implementation) in structure: spherical decomposition about the target (Spherical
// .setFromVector3), rotate, polar clamp, dolly with the distance clamp, pan in the camera
// plane (target and position move together), recompose (Vector3.setFromSphericalCoords).
// Native sign pins (U1a, feel-only): +azimuth rotates the camera counterclockwise about +Y
// (theta += azimuth), +polar tilts toward the horizon (phi += polar), +panX pans camera and
// target toward screen-right, +panY toward screen-up.
// ============================================================================================
#include "cryo/app/workshop/camera.hpp"

#include <cmath>

namespace cryo::app::workshop {

namespace {

/// Polar floor — the (0.0001, kOrbitMaxPolarAngle] clamp's open lower bound (contract header;
/// three OrbitControls' makeSafe uses an EPS for the same never-exactly-vertical rule).
constexpr double kOrbitMinPolarAngle = 0.0001;

}  // namespace

const WorkshopCamera* cameraPreset(const std::string& name) {
  // The two pinned dump presets (camera.hpp:14-19). Unknown name → nullptr (CLI errors
  // loudly).
  static const WorkshopCamera kDefault{Vec3(2.4, 1.9, 2.6), Vec3(0, 0.15, 0)};
  static const WorkshopCamera kTop{Vec3(0, 6, 0.001), Vec3(0, 0.15, 0)};
  if (name == "default") return &kDefault;
  if (name == "top") return &kTop;
  return nullptr;
}

Mat4 viewMatrix(const WorkshopCamera& cam) {
  // matrixWorldInverse for the pose (vec_math cameraViewMatrix, up = +Y).
  return cameraViewMatrix(cam.position, cam.target);
}

Mat4 projectionMatrix(const WorkshopCamera& cam, double aspect) {
  (void)cam;  // the pose does not enter the projection; fov/near/far are pinned constants
  return perspectiveProjection(kCameraFovDeg, aspect, kCameraNear, kCameraFar);
}

void applyOrbit(WorkshopCamera& cam, const OrbitDelta& delta) {
  Vec3 offset = cam.position.clone().sub(cam.target);

  // three Spherical.setFromVector3: radius, theta (azimuth about +Y), phi (polar from +Y).
  const double radius0 = offset.length();
  double theta = 0;
  double phi = 0;
  if (radius0 != 0) {
    theta = std::atan2(offset.x, offset.z);
    phi = std::acos(std::fmax(-1.0, std::fmin(1.0, offset.y / radius0)));
  }

  // Rotate — azimuth free, polar clamped to (0.0001, pi/2 - 0.02].
  theta += delta.azimuth;
  phi += delta.polar;
  phi = std::fmax(kOrbitMinPolarAngle, std::fmin(kOrbitMaxPolarAngle, phi));

  // Dolly along the view ray, clamped to [minDistance, maxDistance].
  double radius = radius0 * delta.dolly;
  radius = std::fmax(kOrbitMinDistance, std::fmin(kOrbitMaxDistance, radius));

  // Pan: view-plane offset from the camera world basis (X column = right, Y column = up);
  // target and position move together (three pans the target, then recomposes position).
  Vec3 panOffset;
  if (delta.panX != 0 || delta.panY != 0) {
    const Mat4 world = cameraWorldMatrix(cam.position, cam.target);
    const auto& te = world.elements;
    panOffset.addScaledVector(Vec3(te[0], te[1], te[2]), delta.panX);
    panOffset.addScaledVector(Vec3(te[4], te[5], te[6]), delta.panY);
  }
  cam.target.add(panOffset);

  // Recompose — three Vector3.setFromSphericalCoords.
  const double sinPhiRadius = std::sin(phi) * radius;
  offset.set(sinPhiRadius * std::sin(theta), std::cos(phi) * radius,
             sinPhiRadius * std::cos(theta));
  cam.position = cam.target.clone().add(offset);
}

void zoomTowardPoint(WorkshopCamera& cam, const Vec3& anchor, double factor) {
  if (!std::isfinite(factor) || factor <= 0 || !std::isfinite(anchor.x) ||
      !std::isfinite(anchor.y) || !std::isfinite(anchor.z)) return;
  const double radius = cam.position.clone().sub(cam.target).length();
  if (!std::isfinite(radius) || radius <= 0) return;
  const double next = std::fmax(kOrbitMinDistance,
                                std::fmin(kOrbitMaxDistance, radius * factor));
  const double applied = next / radius;
  if (applied == 1) return;
  cam.position = anchor.clone().addScaledVector(cam.position.clone().sub(anchor), applied);
  cam.target = anchor.clone().addScaledVector(cam.target.clone().sub(anchor), applied);
}

}  // namespace cryo::app::workshop
