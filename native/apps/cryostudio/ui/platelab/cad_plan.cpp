// ============================================================================================
// cad_plan.cpp — see cad_plan.hpp. 1:1 port of viewportModel.ts buildCadPlan, plus the E13/P2
// source-body boxes (native-only).
// ============================================================================================
#include "ui/platelab/cad_plan.hpp"

#include <algorithm>
#include <cstddef>
#include <cmath>

namespace cryostudio::ui {

namespace {

/// Push one triangle (9 floats) onto a positions soup.
void pushTri(std::vector<float>& p, const std::array<double, 3>& a,
             const std::array<double, 3>& b, const std::array<double, 3>& c) {
  for (const std::array<double, 3>* v : {&a, &b, &c}) {
    p.push_back(static_cast<float>((*v)[0]));
    p.push_back(static_cast<float>((*v)[1]));
    p.push_back(static_cast<float>((*v)[2]));
  }
}

}  // namespace

CadPlan buildCadPlan(const cryo::TriangleMesh* mesh, const std::vector<cryo::TriangleMesh>& bodies,
                     const std::vector<int>& hiddenBodies) {
  CadPlan plan;
  if (!bodies.empty()) {
    plan.source = CadSource::Bodies;
    for (int bodyIndex = 0; bodyIndex < static_cast<int>(bodies.size()); ++bodyIndex) {
      const cryo::TriangleMesh& body = bodies[static_cast<std::size_t>(bodyIndex)];
      if (body.positions.empty()) continue;
      const bool ghost =
          std::find(hiddenBodies.begin(), hiddenBodies.end(), bodyIndex) != hiddenBodies.end();
      // E14/M5: carry WHICH split component this surface is, so the hover readout can name it.
      // The renderer never reads bodyIndex, so every existing pixel probe is byte-unchanged.
      plan.surfaces.push_back(CadSurfaceRef{&body.positions, ghost, std::nullopt, bodyIndex});
    }
    plan.sourceBodyFirst = plan.surfaces.size();
    return plan;
  }
  if (mesh != nullptr && !mesh->positions.empty()) {
    plan.source = CadSource::Merged;
    // The MERGED shell is unattributed: it is "the plate", so bodyIndex stays absent.
    plan.surfaces.push_back(CadSurfaceRef{&mesh->positions, false});
    plan.sourceBodyFirst = plan.surfaces.size();
    return plan;
  }
  plan.source = CadSource::None;
  plan.sourceBodyFirst = plan.surfaces.size();
  return plan;
}

// --- E13/P2 (D-E13-18) source-body boxes -----------------------------------------------------

cryo::TriangleMesh sourceBodyBoxMesh(
    const cryo::SourceBodySpec& body,
    const std::optional<std::array<std::array<double, 3>, 2>>& bounds) {
  const std::array<double, 3> origin =
      bounds.has_value() ? (*bounds)[0] : std::array<double, 3>{0.0, 0.0, 0.0};
  const double x0 = origin[0] + body.x;
  const double x1 = x0 + body.w;
  const double y0 = origin[1] + body.y;
  const double y1 = y0 + body.d;
  const double z1 = origin[2];            // the mating plane = the plate's bottom bbox plane
  const double z0 = origin[2] - body.h;   // the body hangs DOWNWARD from it (D-E13-2)

  cryo::TriangleMesh m;
  m.positions.reserve(12 * 9);
  // 12 triangles, CCW when viewed from OUTSIDE (cross(v1-v0, v2-v0) is the outward normal).
  // −z (the die's exposed underside)
  pushTri(m.positions, {x0, y0, z0}, {x1, y1, z0}, {x1, y0, z0});
  pushTri(m.positions, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0});
  // +z (the mating face against the plate)
  pushTri(m.positions, {x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1});
  pushTri(m.positions, {x0, y0, z1}, {x1, y1, z1}, {x0, y1, z1});
  // −y
  pushTri(m.positions, {x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1});
  pushTri(m.positions, {x0, y0, z0}, {x1, y0, z1}, {x0, y0, z1});
  // +y
  pushTri(m.positions, {x0, y1, z0}, {x1, y1, z1}, {x1, y1, z0});
  pushTri(m.positions, {x0, y1, z0}, {x0, y1, z1}, {x1, y1, z1});
  // −x
  pushTri(m.positions, {x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1});
  pushTri(m.positions, {x0, y0, z0}, {x0, y1, z1}, {x0, y1, z0});
  // +x
  pushTri(m.positions, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1});
  pushTri(m.positions, {x1, y0, z0}, {x1, y1, z1}, {x1, y0, z1});
  return m;
}

CadPlan buildCadPlan(const cryo::TriangleMesh* mesh, const std::vector<cryo::TriangleMesh>& bodies,
                     const std::vector<int>& hiddenBodies,
                     const std::vector<cryo::SourceBodySpec>& sourceBodies,
                     const std::optional<std::array<std::array<double, 3>, 2>>& bounds,
                     const std::optional<cryo::IhsBlockSpec>& ihs) {
  CadPlan plan = buildCadPlan(mesh, bodies, hiddenBodies);
  if (sourceBodies.empty() && !ihs) return plan;  // absent ⇒ the 3-arg plan, byte-identical
  // A tagged component is drawn once, with the source-body tint and owner below. Hidden and
  // unresolved components remain honest: no fabricated box substitutes for their missing mesh.
  std::erase_if(plan.surfaces, [&](const CadSurfaceRef& surface) {
    return surface.bodyIndex && std::any_of(sourceBodies.begin(), sourceBodies.end(),
      [&](const cryo::SourceBodySpec& b) { return b.component == surface.bodyIndex; });
  });
  // RESERVE BEFORE the first ref is taken: a reallocation would dangle every earlier surface.
  plan.owned.reserve(sourceBodies.size()+(ihs?1:0));
  plan.surfaces.reserve(plan.surfaces.size() + sourceBodies.size()+(ihs?1:0));
  if(ihs && bounds && std::isfinite(ihs->x) && std::isfinite(ihs->y) && std::isfinite(ihs->w) &&
      std::isfinite(ihs->d) && std::isfinite(ihs->thicknessMm) && ihs->w>0 && ihs->d>0 && ihs->thicknessMm>0) {
    cryo::SourceBodySpec slab;slab.x=ihs->x;slab.y=ihs->y;slab.w=ihs->w;slab.d=ihs->d;slab.h=ihs->thicknessMm*.001;
    plan.owned.push_back(sourceBodyBoxMesh(slab,bounds));
    plan.ihsSurface=plan.surfaces.size();
    plan.surfaces.push_back({&plan.owned.back().positions,false,std::array<float,4>{.5f,.8f,.9f,.55f}});
  }
  plan.sourceBodyFirst = plan.surfaces.size();  // E14/M5: the cut bodyIndex is read against
  for (std::size_t b = 0; b < sourceBodies.size(); ++b) {
    if (sourceBodies[b].component) {
      const int component = *sourceBodies[b].component;
      if (component < 0 || static_cast<std::size_t>(component) >= bodies.size() ||
          std::find(hiddenBodies.begin(), hiddenBodies.end(), component) != hiddenBodies.end())
        continue;
      plan.surfaces.push_back(CadSurfaceRef{&bodies[static_cast<std::size_t>(component)].positions,
                                            false, kSourceBodyTint, static_cast<int>(b)});
      continue;
    }
    plan.owned.push_back(sourceBodyBoxMesh(sourceBodies[b], bounds));
    plan.surfaces.push_back(CadSurfaceRef{&plan.owned.back().positions, false, kSourceBodyTint,
                                          static_cast<int>(b)});
  }
  return plan;
}

}  // namespace cryostudio::ui
