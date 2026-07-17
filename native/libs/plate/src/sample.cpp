// ============================================================================================
// sample.cpp — 1:1 port of src/engine/plate/sample.ts.
//
// Procedural sample cold plate (copper, all coordinates in METERS) + makeBoxMesh. Vertex/
// triangle emission ORDER is load-bearing: the winding and vertex order feed the signed-crossing
// rasterizer verbatim, so any reordering breaks voxel parity. The TS builds a number[] scratch
// list and freezes it into a Float32Array (double→float rounding); we mirror that exactly by
// collecting doubles and narrowing to float on push.
// ============================================================================================
#include "cryo/plate/sample.hpp"

namespace cryo::plate {

namespace {

const double X = 0.06;  // m
const double Y = 0.06;
const double Z = 0.008;
const double CH_X0 = 0.002;
const double CH_X1 = 0.058;
const double CH_Z0 = 0.002;  // floor thickness
const double CH_Z1 = 0.006;  // floor + channel height
const double CH_W = 0.005;
/** Channel y-start positions (12 mm pitch). */
const double CH_Y0[5] = {0.004, 0.016, 0.028, 0.04, 0.052};

/** Push a quad as two triangles; (a,b,c,d) counter-clockwise seen from outside. */
void quad(std::vector<float>& out, const V3& a, const V3& b, const V3& c, const V3& d) {
  // out.push(...a, ...b, ...c, ...a, ...c, ...d);
  out.push_back(static_cast<float>(a[0]));
  out.push_back(static_cast<float>(a[1]));
  out.push_back(static_cast<float>(a[2]));
  out.push_back(static_cast<float>(b[0]));
  out.push_back(static_cast<float>(b[1]));
  out.push_back(static_cast<float>(b[2]));
  out.push_back(static_cast<float>(c[0]));
  out.push_back(static_cast<float>(c[1]));
  out.push_back(static_cast<float>(c[2]));
  out.push_back(static_cast<float>(a[0]));
  out.push_back(static_cast<float>(a[1]));
  out.push_back(static_cast<float>(a[2]));
  out.push_back(static_cast<float>(c[0]));
  out.push_back(static_cast<float>(c[1]));
  out.push_back(static_cast<float>(c[2]));
  out.push_back(static_cast<float>(d[0]));
  out.push_back(static_cast<float>(d[1]));
  out.push_back(static_cast<float>(d[2]));
}

}  // namespace

cryo::TriangleMesh generateSamplePlate() {
  std::vector<float> t;

  // --- extruded walls from the outer profile edges (full length in x) --------
  // bottom (z=0), outward normal -z
  quad(t, {0, 0, 0}, {0, Y, 0}, {X, Y, 0}, {X, 0, 0});
  // top (z=Z), +z
  quad(t, {0, 0, Z}, {X, 0, Z}, {X, Y, Z}, {0, Y, Z});
  // y=0 wall, -y
  quad(t, {0, 0, 0}, {X, 0, 0}, {X, 0, Z}, {0, 0, Z});
  // y=Y wall, +y
  quad(t, {0, Y, 0}, {0, Y, Z}, {X, Y, Z}, {X, Y, 0});

  // --- side caps at x = 0 and x = X (solid sections; strip decomposition) ----
  // Strips echo the profile decomposition: below the holes, the hole band
  // (solid at the cap plane), and above the holes.
  const V3 capStrips[3] = {
      {0, CH_Z0, 0},
      {CH_Z0, CH_Z1, 0},
      {CH_Z1, Z, 0},
  };
  for (const auto& strip : capStrips) {
    const double z0 = strip[0];
    const double z1 = strip[1];
    // x = 0 cap, -x
    quad(t, {0, 0, z0}, {0, 0, z1}, {0, Y, z1}, {0, Y, z0});
    // x = X cap, +x
    quad(t, {X, 0, z0}, {X, Y, z0}, {X, Y, z1}, {X, 0, z1});
  }

  // --- per-channel surfaces (walls from hole edges + end caps) ---------------
  for (const double y0 : CH_Y0) {
    const double y1 = y0 + CH_W;
    // floor of channel (solid below → outward normal +z, into the channel)
    quad(t, {CH_X0, y0, CH_Z0}, {CH_X1, y0, CH_Z0}, {CH_X1, y1, CH_Z0}, {CH_X0, y1, CH_Z0});
    // roof of channel (solid above → -z)
    quad(t, {CH_X0, y0, CH_Z1}, {CH_X0, y1, CH_Z1}, {CH_X1, y1, CH_Z1}, {CH_X1, y0, CH_Z1});
    // side wall y = y0 (solid at y < y0 → +y)
    quad(t, {CH_X0, y0, CH_Z0}, {CH_X0, y0, CH_Z1}, {CH_X1, y0, CH_Z1}, {CH_X1, y0, CH_Z0});
    // side wall y = y1 (solid at y > y1 → -y)
    quad(t, {CH_X0, y1, CH_Z0}, {CH_X1, y1, CH_Z0}, {CH_X1, y1, CH_Z1}, {CH_X0, y1, CH_Z1});
    // end cap x = CH_X0 (solid at x < CH_X0 → +x)
    quad(t, {CH_X0, y0, CH_Z0}, {CH_X0, y1, CH_Z0}, {CH_X0, y1, CH_Z1}, {CH_X0, y0, CH_Z1});
    // end cap x = CH_X1 (solid at x > CH_X1 → -x)
    quad(t, {CH_X1, y0, CH_Z0}, {CH_X1, y0, CH_Z1}, {CH_X1, y1, CH_Z1}, {CH_X1, y1, CH_Z0});
  }

  return {std::move(t)};
}

cryo::TriangleMesh generateThreadripperPlate() {
  // Memo §2.3 Threadripper plate: 88×72×8 mm, six 5×4 mm channels, 2 mm floor, 12 mm pitch, 2 mm
  // x-inset. Same emission order as generateSamplePlate — only the outer extent and the sixth
  // channel differ. 1:1 with sample.ts generateThreadripperPlate.
  const double TX = 0.088, TY = 0.072, TZ = 0.008;
  const double TCH_X0 = 0.002, TCH_X1 = 0.086, TCH_Z0 = 0.002, TCH_Z1 = 0.006, TCH_W = 0.005;
  const double TCH_Y0[6] = {0.004, 0.016, 0.028, 0.04, 0.052, 0.064};
  std::vector<float> t;

  quad(t, {0, 0, 0}, {0, TY, 0}, {TX, TY, 0}, {TX, 0, 0});
  quad(t, {0, 0, TZ}, {TX, 0, TZ}, {TX, TY, TZ}, {0, TY, TZ});
  quad(t, {0, 0, 0}, {TX, 0, 0}, {TX, 0, TZ}, {0, 0, TZ});
  quad(t, {0, TY, 0}, {0, TY, TZ}, {TX, TY, TZ}, {TX, TY, 0});

  const V3 capStrips[3] = {{0, TCH_Z0, 0}, {TCH_Z0, TCH_Z1, 0}, {TCH_Z1, TZ, 0}};
  for (const auto& strip : capStrips) {
    const double z0 = strip[0];
    const double z1 = strip[1];
    quad(t, {0, 0, z0}, {0, 0, z1}, {0, TY, z1}, {0, TY, z0});
    quad(t, {TX, 0, z0}, {TX, TY, z0}, {TX, TY, z1}, {TX, 0, z1});
  }

  for (const double y0 : TCH_Y0) {
    const double y1 = y0 + TCH_W;
    quad(t, {TCH_X0, y0, TCH_Z0}, {TCH_X1, y0, TCH_Z0}, {TCH_X1, y1, TCH_Z0}, {TCH_X0, y1, TCH_Z0});
    quad(t, {TCH_X0, y0, TCH_Z1}, {TCH_X0, y1, TCH_Z1}, {TCH_X1, y1, TCH_Z1}, {TCH_X1, y0, TCH_Z1});
    quad(t, {TCH_X0, y0, TCH_Z0}, {TCH_X0, y0, TCH_Z1}, {TCH_X1, y0, TCH_Z1}, {TCH_X1, y0, TCH_Z0});
    quad(t, {TCH_X0, y1, TCH_Z0}, {TCH_X1, y1, TCH_Z0}, {TCH_X1, y1, TCH_Z1}, {TCH_X0, y1, TCH_Z1});
    quad(t, {TCH_X0, y0, TCH_Z0}, {TCH_X0, y1, TCH_Z0}, {TCH_X0, y1, TCH_Z1}, {TCH_X0, y0, TCH_Z1});
    quad(t, {TCH_X1, y0, TCH_Z0}, {TCH_X1, y0, TCH_Z1}, {TCH_X1, y1, TCH_Z1}, {TCH_X1, y1, TCH_Z0});
  }

  return {std::move(t)};
}

cryo::TriangleMesh makeBoxMesh(const V3& min, const V3& max) {
  const double x0 = min[0];
  const double y0 = min[1];
  const double z0 = min[2];
  const double x1 = max[0];
  const double y1 = max[1];
  const double z1 = max[2];
  std::vector<float> t;
  quad(t, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}, {x1, y0, z0});  // -z
  quad(t, {x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1});  // +z
  quad(t, {x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1});  // -y
  quad(t, {x0, y1, z0}, {x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0});  // +y
  quad(t, {x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0});  // -x
  quad(t, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}, {x1, y0, z1});  // +x
  return {std::move(t)};
}

// 1:1 port of src/engine/plate/sample.ts generateSamplePlateDetached(): the sample plate's
// triangle soup concatenated with a standalone 10 x 10 x 8 mm box at x in [65, 75] mm (a 5 mm
// void gap past the plate's x = 60 mm end). The island shares no solid voxel face with the plate
// and, in internalChannels mode, has no wetted face — its component carries no Robin coupling and
// is excluded from the solve, so any load on it is reported as excludedPower. Concatenation ORDER
// (plate floats then island floats) is load-bearing for voxel/byte parity with the TS generator.
cryo::TriangleMesh generateSamplePlateDetached() {
  cryo::TriangleMesh plate = generateSamplePlate();
  cryo::TriangleMesh island = makeBoxMesh({0.065, 0.025, 0}, {0.075, 0.035, 0.008});
  std::vector<float> t = std::move(plate.positions);
  t.insert(t.end(), island.positions.begin(), island.positions.end());
  return {std::move(t)};
}

// 1:1 port of src/engine/plate/sample.ts generateBathPot(). Only the horizontal faces drive the
// z-column ray parity (outer bottom -z, top rim frame +z over the wall band only, inner cavity
// floor +z); vertical walls project to zero XY area and are skipped but are emitted for a proper
// watertight manifold. Vertex/triangle emission ORDER mirrors the TS verbatim.
cryo::TriangleMesh generateBathPot() {
  const double PX = 0.04;    // outer x/y, m
  const double PY = 0.04;
  const double PZ = 0.024;   // outer height, m
  const double WALL = 0.006;  // wall thickness (x/y), m
  const double FLOOR = 0.006;  // floor thickness = cavity floor top z, m
  const double cx0 = WALL;
  const double cx1 = PX - WALL;
  const double cy0 = WALL;
  const double cy1 = PY - WALL;
  std::vector<float> t;

  // --- horizontal faces (drive voxelization) -------------------------------------------------
  // outer bottom z=0, -z
  quad(t, {0, 0, 0}, {0, PY, 0}, {PX, PY, 0}, {PX, 0, 0});
  // top rim FRAME at z=PZ (+z), outer rect minus the cavity, as four strips (never over cavity)
  quad(t, {0, 0, PZ}, {PX, 0, PZ}, {PX, cy0, PZ}, {0, cy0, PZ});    // front (y < cy0)
  quad(t, {0, cy1, PZ}, {PX, cy1, PZ}, {PX, PY, PZ}, {0, PY, PZ});  // back (y > cy1)
  quad(t, {0, cy0, PZ}, {cx0, cy0, PZ}, {cx0, cy1, PZ}, {0, cy1, PZ});    // left (x < cx0)
  quad(t, {cx1, cy0, PZ}, {PX, cy0, PZ}, {PX, cy1, PZ}, {cx1, cy1, PZ});  // right (x > cx1)
  // inner cavity floor at z=FLOOR (+z, solid below → into the cavity)
  quad(t, {cx0, cy0, FLOOR}, {cx1, cy0, FLOOR}, {cx1, cy1, FLOOR}, {cx0, cy1, FLOOR});

  // --- vertical faces (skipped by the z-ray; emitted for a watertight manifold) --------------
  quad(t, {0, 0, 0}, {PX, 0, 0}, {PX, 0, PZ}, {0, 0, PZ});    // y=0, -y
  quad(t, {0, PY, 0}, {0, PY, PZ}, {PX, PY, PZ}, {PX, PY, 0});  // y=PY, +y
  quad(t, {0, 0, 0}, {0, 0, PZ}, {0, PY, PZ}, {0, PY, 0});    // x=0, -x
  quad(t, {PX, 0, 0}, {PX, PY, 0}, {PX, PY, PZ}, {PX, 0, PZ});  // x=PX, +x
  quad(t, {cx0, cy0, FLOOR}, {cx0, cy0, PZ}, {cx0, cy1, PZ}, {cx0, cy1, FLOOR});  // x=cx0, +x
  quad(t, {cx1, cy0, FLOOR}, {cx1, cy1, FLOOR}, {cx1, cy1, PZ}, {cx1, cy0, PZ});  // x=cx1, -x
  quad(t, {cx0, cy0, FLOOR}, {cx1, cy0, FLOOR}, {cx1, cy0, PZ}, {cx0, cy0, PZ});  // y=cy0, +y
  quad(t, {cx0, cy1, FLOOR}, {cx0, cy1, PZ}, {cx1, cy1, PZ}, {cx1, cy1, FLOOR});  // y=cy1, -y

  return {std::move(t)};
}

// 1:1 port of src/engine/plate/sample.ts generateBathPotMesh() — the parametric E7δ preset pot
// (generateBathPot stays byte-frozen for the α goldens). Vertex/triangle emission ORDER mirrors
// the TS verbatim.
cryo::TriangleMesh generateBathPotMesh(double px, double py, double pz, double wall, double floor) {
  const double cx0 = wall;
  const double cx1 = px - wall;
  const double cy0 = wall;
  const double cy1 = py - wall;
  std::vector<float> t;

  quad(t, {0, 0, 0}, {0, py, 0}, {px, py, 0}, {px, 0, 0});
  quad(t, {0, 0, pz}, {px, 0, pz}, {px, cy0, pz}, {0, cy0, pz});
  quad(t, {0, cy1, pz}, {px, cy1, pz}, {px, py, pz}, {0, py, pz});
  quad(t, {0, cy0, pz}, {cx0, cy0, pz}, {cx0, cy1, pz}, {0, cy1, pz});
  quad(t, {cx1, cy0, pz}, {px, cy0, pz}, {px, cy1, pz}, {cx1, cy1, pz});
  quad(t, {cx0, cy0, floor}, {cx1, cy0, floor}, {cx1, cy1, floor}, {cx0, cy1, floor});

  quad(t, {0, 0, 0}, {px, 0, 0}, {px, 0, pz}, {0, 0, pz});
  quad(t, {0, py, 0}, {0, py, pz}, {px, py, pz}, {px, py, 0});
  quad(t, {0, 0, 0}, {0, 0, pz}, {0, py, pz}, {0, py, 0});
  quad(t, {px, 0, 0}, {px, py, 0}, {px, py, pz}, {px, 0, pz});
  quad(t, {cx0, cy0, floor}, {cx0, cy0, pz}, {cx0, cy1, pz}, {cx0, cy1, floor});
  quad(t, {cx1, cy0, floor}, {cx1, cy1, floor}, {cx1, cy1, pz}, {cx1, cy0, pz});
  quad(t, {cx0, cy0, floor}, {cx1, cy0, floor}, {cx1, cy0, pz}, {cx0, cy0, pz});
  quad(t, {cx0, cy1, floor}, {cx0, cy1, pz}, {cx1, cy1, pz}, {cx1, cy1, floor});

  return {std::move(t)};
}

// 1:1 port of src/engine/plate/sample.ts generateWaterblockMesh() — the parametric E7δ single
// straight-through-channel waterblock preset (D-E7-16, Q-E7-3 v1). See the TS doc-comment.
cryo::TriangleMesh generateWaterblockMesh(double x, double y, double z, double chW, double chX0,
                                          double chX1, double chZ0, double chZ1) {
  std::vector<float> t;
  const double cy0 = (y - chW) / 2;
  const double cy1 = cy0 + chW;

  quad(t, {0, 0, 0}, {0, y, 0}, {x, y, 0}, {x, 0, 0});
  quad(t, {0, 0, z}, {x, 0, z}, {x, y, z}, {0, y, z});
  quad(t, {0, 0, 0}, {x, 0, 0}, {x, 0, z}, {0, 0, z});
  quad(t, {0, y, 0}, {0, y, z}, {x, y, z}, {x, y, 0});

  quad(t, {0, 0, 0}, {0, 0, z}, {0, y, z}, {0, y, 0});
  quad(t, {x, 0, 0}, {x, y, 0}, {x, y, z}, {x, 0, z});

  quad(t, {chX0, cy0, chZ0}, {chX1, cy0, chZ0}, {chX1, cy1, chZ0}, {chX0, cy1, chZ0});
  quad(t, {chX0, cy0, chZ1}, {chX0, cy1, chZ1}, {chX1, cy1, chZ1}, {chX1, cy0, chZ1});
  quad(t, {chX0, cy0, chZ0}, {chX0, cy0, chZ1}, {chX1, cy0, chZ1}, {chX1, cy0, chZ0});
  quad(t, {chX0, cy1, chZ0}, {chX1, cy1, chZ0}, {chX1, cy1, chZ1}, {chX0, cy1, chZ1});
  quad(t, {chX0, cy0, chZ0}, {chX0, cy1, chZ0}, {chX0, cy1, chZ1}, {chX0, cy0, chZ1});
  quad(t, {chX1, cy0, chZ0}, {chX1, cy0, chZ1}, {chX1, cy1, chZ1}, {chX1, cy1, chZ0});

  return {std::move(t)};
}

}  // namespace cryo::plate
