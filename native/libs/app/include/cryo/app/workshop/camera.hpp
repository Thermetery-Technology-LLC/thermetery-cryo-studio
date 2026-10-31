// ============================================================================================
// cryo/app/workshop/camera.hpp — workshop orbit camera contract (web: scene/CameraRig.tsx +
// drei OrbitControls constants). N8.0 [F] contract; lane U1a implements
// src/workshop/camera.cpp.
//
// Pinned constants (CameraRig.tsx:16-17, 47-64):
//   fov 45° · near 0.05 · far 100 · DEFAULT_POSITION [2.4, 1.9, 2.6] · DEFAULT_TARGET
//   [0, 0.15, 0] · minDistance 0.6 · maxDistance 12 · maxPolarAngle π/2 − 0.02 · no azimuth
//   clamp. Damping (dampingFactor 0.12) is a FEEL feature — the native orbit may implement
//   it (per-frame lerp) or pin instantaneous response; either way ALL DUMP PATHS use the
//   settled pose (damping must never leak into --dump-workshop/--ws-image), so the choice is
//   visual-only (U1a decision, recorded at the gate).
//
// TWO PINNED DUMP PRESETS (plan Phase E; --ws-camera <preset>):
//   "default": position [2.4, 1.9, 2.6], target [0, 0.15, 0]
//   "top":     position [0, 6, 0.001],   target [0, 0.15, 0]
//     (z = 0.001 keeps lookAt's +Y up-vector non-degenerate, mirroring how a web user
//      orbiting to the top pole is stopped 0.02 rad short — the dump preset encodes the
//      same never-exactly-vertical rule.)
//
// View/projection math goes through cryo/app/vec_math.hpp EXCLUSIVELY (cameraViewMatrix /
// perspectiveProjection): CPU dumps and picking reproduce the web's three.js numbers; the
// Vulkan clip-space adaptation (Y flip, [0,1] depth) happens in the renderer only.
//
// Native navigation: right drag orbits, middle or Shift drag pans. Wheel zoom preserves the
// cursor's world-space surface hit, or its intersection with the camera target plane on a miss.
// Camera pose persistence follows the shared persistCamera session preference.
// ============================================================================================
#pragma once

#include <string>

#include "cryo/app/vec_math.hpp"

namespace cryo::app::workshop {

inline constexpr double kCameraFovDeg = 45;
inline constexpr double kCameraNear = 0.05;
inline constexpr double kCameraFar = 100;
inline constexpr double kOrbitMinDistance = 0.6;
inline constexpr double kOrbitMaxDistance = 12;
/// π/2 − 0.02 (drei maxPolarAngle).
inline constexpr double kOrbitMaxPolarAngle = 1.5507963267948966;

struct WorkshopCamera {
  Vec3 position{2.4, 1.9, 2.6};
  Vec3 target{0, 0.15, 0};
};

/// The two pinned dump presets; nullptr for an unknown name (CLI errors loudly).
const WorkshopCamera* cameraPreset(const std::string& name);

/// matrixWorldInverse for the pose (vec_math cameraViewMatrix, up = +Y).
Mat4 viewMatrix(const WorkshopCamera& cam);

/// three.js PerspectiveCamera projection for this camera at an aspect ratio.
Mat4 projectionMatrix(const WorkshopCamera& cam, double aspect);

/// Orbit-controls state update (drag orbit / wheel dolly / pan), clamps applied — U1a.
struct OrbitDelta {
  double azimuth{0};   ///< rad, applied about +Y around the target
  double polar{0};     ///< rad, clamped so polar ∈ (0.0001, kOrbitMaxPolarAngle]
  double dolly{1};     ///< multiplicative distance factor, result clamped to [min, max]
  double panX{0};      ///< view-plane pan, m
  double panY{0};
};
void applyOrbit(WorkshopCamera& cam, const OrbitDelta& delta);

/// Dolly about a world anchor on the cursor ray, preserving its screen position and camera
/// orientation. Distance bounds still apply. Nonfinite or nonpositive factors are ignored.
void zoomTowardPoint(WorkshopCamera& cam, const Vec3& anchor, double factor);

}  // namespace cryo::app::workshop
