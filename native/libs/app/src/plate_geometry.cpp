// plate_geometry.cpp — plate-lab UI geometry helpers (port of src/ui/platelab/geometry.ts,
// ported subset per plate_geometry.hpp). See the contract header.
#include "cryo/app/plate_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace cryo::app {

namespace {
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
}  // namespace

// snapM: Math.round(v/step)*step. JS Math.round is half-UP (toward +Inf), NOT
// std::round's half-away-from-zero — implemented as std::floor(q + 0.5) per the contract
// (N6 jsRoundTo precedent). This diverges from std::round for negative-half quotients.
double snapM(double v, double step) {
  const double q = v / step;
  return std::floor(q + 0.5) * step;
}

double clamp(double v, double lo, double hi) { return std::min(hi, std::max(lo, v)); }

double fluxWcm2(double powerW, double wM, double dM) {
  const double areaM2 = wM * dM;
  if (!(areaM2 > 0)) return kNaN;
  return powerW / (areaM2 * 1e4);
}

// E13/P2: the rect overload forwards to the footprint overload — ONE expression, so the body
// meta line and the source meta line can never drift apart.
double fluxWcm2(const cryo::HeatSourceRect& s) { return fluxWcm2(s.power, s.w, s.d); }

double totalPower(const std::vector<cryo::HeatSourceRect>& sources) {
  double acc = 0;
  for (const auto& s : sources) acc += s.power;
  return acc;
}

bool rectsIntersect(const RectXYWD& a, const RectXYWD& b) {
  return a.x <= b.x + b.w && a.x + a.w >= b.x && a.y <= b.y + b.d && a.y + a.d >= b.y;
}

GroupDelta groupMoveDelta(const cryo::HeatSourceRect& /*anchor*/,
                          const std::vector<cryo::HeatSourceRect>& members, double dx, double dy,
                          double plateW, double plateD) {
  if (!std::isfinite(dx) || !std::isfinite(dy)) return {};
  if (members.empty()) return GroupDelta{dx, dy};
  double loX = -std::numeric_limits<double>::infinity();
  double hiX = std::numeric_limits<double>::infinity();
  double loY = -std::numeric_limits<double>::infinity();
  double hiY = std::numeric_limits<double>::infinity();
  for (const auto& m : members) {
    loX = std::max(loX, -m.x);
    hiX = std::min(hiX, std::max(0.0, plateW - m.w) - m.x);
    loY = std::max(loY, -m.y);
    hiY = std::min(hiY, std::max(0.0, plateD - m.d) - m.y);
  }
  return GroupDelta{clamp(dx, loX, hiX), clamp(dy, loY, hiY)};
}

std::vector<int> marqueeHits(const RectXYWD& band,
                             const std::vector<cryo::HeatSourceRect>& sources, double Dmm) {
  const auto toMmLocal = [](double m) { return m * 1e3; };
  std::vector<int> hits;  // ascending indices (the web Set is insertion-ordered = ascending here)
  for (std::size_t i = 0; i < sources.size(); ++i) {
    const cryo::HeatSourceRect& s = sources[i];
    const RectXYWD rect{
        toMmLocal(s.x),
        Dmm - toMmLocal(s.y + s.d),
        std::max(0.1, toMmLocal(s.w)),
        std::max(0.1, toMmLocal(s.d)),
    };
    if (rectsIntersect(band, rect)) hits.push_back(static_cast<int>(i));
  }
  return hits;
}

CenteredPreset centerPresetSources(const std::vector<cryo::HeatSourceRect>& sources,
                                   double presetW, double presetD, double plateW,
                                   double plateD) {
  const double ox = (plateW - presetW) / 2;
  const double oy = (plateD - presetD) / 2;
  constexpr double eps = 1e-9;
  CenteredPreset out;
  out.sources.reserve(sources.size());
  for (const auto& s : sources) {
    cryo::HeatSourceRect r = s;
    r.x = s.x + ox;
    r.y = s.y + oy;
    out.sources.push_back(std::move(r));
  }
  out.fits = presetW <= plateW + eps && presetD <= plateD + eps;
  return out;
}

std::optional<ProposedPorts> proposePorts(const std::array<double, 3>& boundsMin,
                                          const std::array<double, 3>& boundsMax) {
  const std::array<double, 3> ext = {
      boundsMax[0] - boundsMin[0],
      boundsMax[1] - boundsMin[1],
      boundsMax[2] - boundsMin[2],
  };
  if (!(ext[0] > 0) && !(ext[1] > 0)) return std::nullopt;
  // longest of the two horizontal axes (x=0, y=1); ties resolve to x
  const int axis = ext[1] > ext[0] ? 1 : 0;
  if (!(ext[static_cast<size_t>(axis)] > 0)) return std::nullopt;
  // plate-local spans the full box from origin to extent on every axis
  std::array<double, 3> localMin = {0, 0, 0};
  std::array<double, 3> localMax = {ext[0], ext[1], ext[2]};
  const double band = ext[static_cast<size_t>(axis)] * kPortBandFrac;
  std::array<double, 3> inletMax = localMax;
  inletMax[static_cast<size_t>(axis)] = localMin[static_cast<size_t>(axis)] + band;  // low end
  std::array<double, 3> outletMin = localMin;
  outletMin[static_cast<size_t>(axis)] = localMax[static_cast<size_t>(axis)] - band;  // high end

  ProposedPorts out;
  out.inlet = cryo::PortBox{localMin, inletMax};
  out.outlet = cryo::PortBox{outletMin, localMax};
  return out;
}

// ---- E18 2B.3: portBoxFromFacePick ------------------------------------------------------------

const char* portPickRefusalText(PortPickRefusal refusal) {
  switch (refusal) {
    case PortPickRefusal::None: return "";
    case PortPickRefusal::InvalidPick: return "Pick a point on a plate face.";
    case PortPickRefusal::NoCavity: return "No cavity under this point. Pick a face over a channel.";
    case PortPickRefusal::ThroughPlate:
      return "The cavity under this point runs through the plate. Pick a closed channel.";
    case PortPickRefusal::Unreadable: return "Geometry unreadable here. Pick a nearby point.";
    case PortPickRefusal::RecessOverCavity:
      return "The clicked face lies in a recess with a cavity under it, so a click cannot tell an "
             "open bore from a recessed lid. Type the port box in the min x y z and max x y z "
             "fields.";
  }
  return "";
}

namespace {

PortPickResult refusePortPick(PortPickResult out, PortPickRefusal refusal) {
  out.box.reset();
  out.refusal = refusal;
  out.reason = portPickRefusalText(refusal);
  return out;
}

// Depths (along the inward normal, metres from the face plane) at which the axis-aligned ray
// through in-plane (pu, pv) crosses the mesh's triangles. A triangle is projected onto the face
// plane and tested with 2-D edge functions; barycentric weights down to -kBaryTol count as
// inside, so a ray through a shared edge or vertex is caught by at least one of the triangles
// that own it (the caller merges the duplicates). Triangles parallel to the ray (zero projected
// area) are skipped: a wall the ray slides along is not a crossing. Fixed triangle order.
std::vector<double> probeCrossings(const cryo::TriangleMesh& mesh, int axis, int ua, int va,
                                   double pu, double pv, double plane, double sign) {
  constexpr double kBaryTol = 1e-9;
  std::vector<double> depths;
  const std::vector<float>& p = mesh.positions;
  const std::size_t triCount = p.size() / 9;
  for (std::size_t t = 0; t < triCount; ++t) {
    const std::size_t o = t * 9;
    const double u0 = p[o + static_cast<std::size_t>(ua)];
    const double v0 = p[o + static_cast<std::size_t>(va)];
    const double c0 = p[o + static_cast<std::size_t>(axis)];
    const double u1 = p[o + 3 + static_cast<std::size_t>(ua)];
    const double v1 = p[o + 3 + static_cast<std::size_t>(va)];
    const double c1 = p[o + 3 + static_cast<std::size_t>(axis)];
    const double u2 = p[o + 6 + static_cast<std::size_t>(ua)];
    const double v2 = p[o + 6 + static_cast<std::size_t>(va)];
    const double c2 = p[o + 6 + static_cast<std::size_t>(axis)];
    const double area2 = (u1 - u0) * (v2 - v0) - (v1 - v0) * (u2 - u0);
    if (!(std::abs(area2) > 0) || !std::isfinite(area2)) continue;
    // Edge functions, each the doubled signed area of the sub-triangle opposite one vertex.
    const double e0 = (u2 - u1) * (pv - v1) - (v2 - v1) * (pu - u1);  // opposite vertex 0
    const double e1 = (u0 - u2) * (pv - v2) - (v0 - v2) * (pu - u2);  // opposite vertex 1
    const double e2 = (u1 - u0) * (pv - v0) - (v1 - v0) * (pu - u0);  // opposite vertex 2
    const double b0 = e0 / area2;
    const double b1 = e1 / area2;
    const double b2 = e2 / area2;
    if (b0 < -kBaryTol || b1 < -kBaryTol || b2 < -kBaryTol) continue;
    const double c = b0 * c0 + b1 * c1 + b2 * c2;
    depths.push_back(sign * (plane - c));
  }
  return depths;
}

// E18 2A.7 (frame-and-ports F1-2B-02): whether the air at `p` (world frame) is walled in on all
// four sides in the face plane. Four axis-aligned rays leave `p` along +/-ua and +/-va; each must
// cross the mesh somewhere ahead of `p`. Air inside an open bore meets the bore's walls in every
// direction; the air above a face that lies below the bbox plane (a stepped lid, an end face
// between mounting ears) is outside the plate and escapes on at least one side.
bool airWalledIn(const cryo::TriangleMesh& mesh, int axis, int ua, int va,
                 const std::array<double, 3>& p) {
  const auto A = [](int i) { return static_cast<std::size_t>(i); };
  for (const int lateral : {ua, va}) {
    const int other = lateral == ua ? va : ua;  // the third axis beside `axis`
    for (const double sign : {-1.0, 1.0}) {
      // probeCrossings returns sign * (plane - c): with sign -1 the positive depths lie in +lateral
      // from p, with +1 in -lateral.
      const std::vector<double> depths =
          probeCrossings(mesh, lateral, axis, other, p[A(axis)], p[A(other)], p[A(lateral)], sign);
      const bool wall = std::any_of(depths.begin(), depths.end(),
                                    [](double d) { return d >= kPortProbeMergeM; });
      if (!wall) return false;
    }
  }
  return true;
}

}  // namespace

PortPickResult portBoxFromFacePick(const cryo::TriangleMesh& mesh,
                                   const std::array<std::array<double, 3>, 2>& bounds,
                                   cryo::LoadFaceDir face, const std::array<double, 3>& point,
                                   double w, double h) {
  PortPickResult out;
  const int dir = static_cast<int>(face);
  if (dir < 0 || dir > 5) return refusePortPick(std::move(out), PortPickRefusal::InvalidPick);
  const int axis = dir / 2;
  const bool positiveFace = (dir % 2) == 1;
  // In-plane axes, ascending world order (D-E14-7; pick3d_model's loadFaceInPlaneAxes).
  const int ua = axis == 0 ? 1 : 0;
  const int va = axis == 2 ? 1 : 2;
  const auto& bmin = bounds[0];
  const auto& bmax = bounds[1];
  const auto A = [](int i) { return static_cast<std::size_t>(i); };

  bool finite = std::isfinite(w) && std::isfinite(h);
  for (int i = 0; i < 3; ++i)
    finite = finite && std::isfinite(bmin[A(i)]) && std::isfinite(bmax[A(i)]);
  finite = finite && std::isfinite(point[A(ua)]) && std::isfinite(point[A(va)]);
  if (!finite || !(w > 0) || !(h > 0))
    return refusePortPick(std::move(out), PortPickRefusal::InvalidPick);
  for (int i = 0; i < 3; ++i)
    if (!(bmax[A(i)] > bmin[A(i)])) return refusePortPick(std::move(out), PortPickRefusal::InvalidPick);

  const double pu = point[A(ua)];
  const double pv = point[A(va)];
  if (pu < bmin[A(ua)] - kPortProbeMergeM || pu > bmax[A(ua)] + kPortProbeMergeM ||
      pv < bmin[A(va)] - kPortProbeMergeM || pv > bmax[A(va)] + kPortProbeMergeM)
    return refusePortPick(std::move(out), PortPickRefusal::InvalidPick);

  // Footprint, clamped to the bbox (an overhanging footprint is trimmed, never shifted).
  const double uLo = std::max(pu - w / 2, bmin[A(ua)]);
  const double uHi = std::min(pu + w / 2, bmax[A(ua)]);
  const double vLo = std::max(pv - h / 2, bmin[A(va)]);
  const double vHi = std::min(pv + h / 2, bmax[A(va)]);
  if (!(uHi > uLo) || !(vHi > vLo))
    return refusePortPick(std::move(out), PortPickRefusal::InvalidPick);

  // Probe from the face's bbox plane inward to the opposite plane, a span of D.
  const double D = bmax[A(axis)] - bmin[A(axis)];
  const double plane = positiveFace ? bmax[A(axis)] : bmin[A(axis)];
  const double sign = positiveFace ? 1.0 : -1.0;
  // The ray runs through the pick point clamped into the bbox. A pick accepted within the merge
  // tolerance outside the bbox (a double on the plate's outer edge, where the mesh is f32) would
  // otherwise miss every triangle and read as air from face to face. The footprint above stays
  // centred on the unclamped point; it is clamped to the bbox on its own.
  const double ru = clamp(pu, bmin[A(ua)], bmax[A(ua)]);
  const double rv = clamp(pv, bmin[A(va)], bmax[A(va)]);
  std::vector<double> raw = probeCrossings(mesh, axis, ua, va, ru, rv, plane, sign);
  std::sort(raw.begin(), raw.end());
  // Keep crossings inside [0, D] (within the merge tolerance), clamped onto it, then merge each
  // run whose members lie within kPortProbeMergeM of the run's first member into that first one.
  for (const double d : raw) {
    if (d < -kPortProbeMergeM || d > D + kPortProbeMergeM) continue;
    const double c = clamp(d, 0.0, D);
    if (!out.crossings.empty() && c - out.crossings.back() < kPortProbeMergeM) continue;
    out.crossings.push_back(c);
  }

  // A closed surface crosses an even number of times between two points outside it.
  const std::size_t n = out.crossings.size();
  if (n % 2 != 0) return refusePortPick(std::move(out), PortPickRefusal::Unreadable);

  // Non-solid intervals: [0, c0], [c1, c2], ..., [c(n-1), D]. The last one is open to the
  // opposite face; the first non-empty one decides. n == 0 (the ray met no surface) is the single
  // interval [0, D] and refuses ThroughPlate on purpose: a through slot or hole whose walls run
  // parallel to the ray (skipped by probeCrossings) and whose top and bottom faces are cut away
  // gives exactly zero crossings, and spec 2B acceptance test 5 refuses it "through the plate".
  // A real pick comes from a CAD hit on a face, so its ray meets at least that face. The one way
  // such a pick could miss it, a point a few nm past the f32 mesh edge, is closed by the clamp
  // above.
  //
  // E18 2A.7 (frame-and-ports F1-2B-02): a face below the bbox plane. When the ray runs through
  // air before it meets the mesh (c0 > 0) that air is an open bore only if it is walled in
  // (airWalledIn, sampled halfway down to c0). Air that escapes sideways is outside the plate:
  // the pick is on a lower face (a stepped lid, an end face between mounting ears), and the CAD
  // hit on that face is the ray's first crossing, c0. The probe then starts there: [0, c0] is not
  // a candidate void and the search begins at the next non-solid interval [a, b] under the face.
  // The box then spans that void only, from its roof a to the usual depth, and not the solid
  // between the face and the void: the outer cells of that solid border the exterior air above a
  // lower face, and a port region there reads as a leak in the voxel model (CHANNEL_PORT_LEAK
  // rule (b)), where a box at the bbox plane borders nothing. Before 2A.7 the air above the face
  // was taken as an open bore and the box sat outside the plate.
  //
  // E18 2A.7 ([F] amendment B): air that IS walled in is an open bore or a recess (a lid sunk
  // inside a rim), and a click cannot tell the two apart: both give a first crossing below the
  // bbox plane with walls around it. When a void also lies under that first crossing inside the
  // plate (an interior non-solid interval [c(2k-1), c(2k)], 0 < k < n/2, of at least
  // kPortProbeMergeM; the last interval is open to the opposite face and does not count), both
  // readings are possible (a recess over a closed channel; a bore into the upper of two stacked
  // cavities) and a wrong guess puts the port in the wrong place, so the pick is refused
  // (RecessOverCavity) and the typed fields place the box. With no void under the first crossing
  // the bore reading stays: the box runs from the bbox plane down the air. Not covered: a blind
  // recess (walled air over solid) is read as a bore too, so its box sits in the air of the
  // recess; resolveChannelPorts then finds no channel behind it and the port check flags it with
  // a critical warning (tested in plate_geometry_test), and the typed fields place it.
  bool lowerFace = false;
  std::size_t firstInterval = 0;
  if (n >= 2 && out.crossings[0] >= kPortProbeMergeM) {
    std::array<double, 3> mid{};
    mid[A(ua)] = ru;
    mid[A(va)] = rv;
    mid[A(axis)] = plane - sign * (out.crossings[0] / 2);
    if (!airWalledIn(mesh, axis, ua, va, mid)) {
      lowerFace = true;
      firstInterval = 1;
    } else {
      for (std::size_t k = 1; k < n / 2; ++k) {
        if (out.crossings[2 * k] - out.crossings[2 * k - 1] >= kPortProbeMergeM)
          return refusePortPick(std::move(out), PortPickRefusal::RecessOverCavity);
      }
    }
  }
  double a = 0;
  double b = 0;
  bool found = false;
  for (std::size_t k = firstInterval; k <= n / 2; ++k) {
    const double lo = k == 0 ? 0.0 : out.crossings[2 * k - 1];
    const double hi = k == n / 2 ? D : out.crossings[2 * k];
    if (!(hi - lo >= kPortProbeMergeM)) continue;
    if (k == n / 2) return refusePortPick(std::move(out), PortPickRefusal::ThroughPlate);
    a = lo;
    b = hi;
    found = true;
    break;
  }
  if (!found) return refusePortPick(std::move(out), PortPickRefusal::NoCavity);

  const double depth = a + std::min((b - a) / 2, std::min(w, h) / 2);
  out.voidStart = a;
  out.voidEnd = b;
  out.depth = depth;

  cryo::PortBox box;
  box.min[A(ua)] = uLo - bmin[A(ua)];
  box.max[A(ua)] = uHi - bmin[A(ua)];
  box.min[A(va)] = vLo - bmin[A(va)];
  box.max[A(va)] = vHi - bmin[A(va)];
  // From the face plane (0), or on a lower face from the void's roof (a), to `depth`.
  const double boxStart = lowerFace ? a : 0.0;
  box.min[A(axis)] = positiveFace ? D - depth : boxStart;
  box.max[A(axis)] = positiveFace ? D - boxStart : depth;
  out.box = box;
  return out;
}

std::vector<JunctionEstimate> junctionEstimates(const cryo::VoxelGridInfo& grid,
                                                const std::vector<uint8_t>& solid,
                                                const std::vector<float>& T,
                                                const std::array<double, 3>& boundsMin,
                                                const std::vector<cryo::HeatSourceRect>& sources) {
  const int nx = grid.nx;
  const int ny = grid.ny;
  const int nz = grid.nz;
  const double dx = grid.dx;
  const auto& origin = grid.origin;
  const bool valid = nx > 0 && ny > 0 && nz > 0 && dx > 0 &&
                      solid.size() == static_cast<size_t>(nx) * static_cast<size_t>(ny) *
                                          static_cast<size_t>(nz);

  std::vector<JunctionEstimate> out;
  out.reserve(sources.size());
  for (size_t si = 0; si < sources.size(); si++) {
    const cryo::HeatSourceRect& s = sources[si];
    JunctionEstimate est;
    est.label = (s.label.has_value() && !s.label->empty())
                    ? *s.label
                    : ("source " + std::to_string(si + 1));
    if (!valid) {
      est.meanT = kNaN;
      est.columns = 0;
      out.push_back(std::move(est));
      continue;
    }
    const double x0 = boundsMin[0] + s.x;
    const double x1 = x0 + s.w;
    const double y0 = boundsMin[1] + s.y;
    const double y1 = y0 + s.d;
    const int i0 = std::max(0, static_cast<int>(std::floor((x0 - origin[0]) / dx)) - 1);
    const int i1 = std::min(nx - 1, static_cast<int>(std::ceil((x1 - origin[0]) / dx)) + 1);
    const int j0 = std::max(0, static_cast<int>(std::floor((y0 - origin[1]) / dx)) - 1);
    const int j1 = std::min(ny - 1, static_cast<int>(std::ceil((y1 - origin[1]) / dx)) + 1);
    double sum = 0;
    int count = 0;
    for (int j = j0; j <= j1; j++) {
      const double cy = origin[1] + (j + 0.5) * dx;
      if (cy < y0 || cy > y1) continue;
      for (int i = i0; i <= i1; i++) {
        const double cx = origin[0] + (i + 0.5) * dx;
        if (cx < x0 || cx > x1) continue;
        for (int k = 0; k < nz; k++) {
          const size_t idx = static_cast<size_t>(i) +
                              static_cast<size_t>(nx) *
                                  (static_cast<size_t>(j) + static_cast<size_t>(ny) * static_cast<size_t>(k));
          if (solid[idx]) {
            const double t = T[idx];
            if (std::isfinite(t)) {
              sum += t;
              count++;
            }
            break;  // lowest solid voxel only
          }
        }
      }
    }
    est.meanT = count > 0 ? sum / count : kNaN;
    est.columns = count;
    out.push_back(std::move(est));
  }
  return out;
}

}  // namespace cryo::app
