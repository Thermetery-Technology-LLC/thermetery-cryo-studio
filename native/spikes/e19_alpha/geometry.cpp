// ============================================================================================
// geometry.cpp - see geometry.hpp. Everything here is serial and integer except dx.
// ============================================================================================
#include "geometry.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

#include "common.hpp"
#include "cryo/conduction.hpp"
#include "cryo/plate/channels/label.hpp"
#include "cryo/plate/cold_plate_generator.hpp"
#include "cryo/plate/stl.hpp"
#include "cryo/plate/voxelize.hpp"
#include "faces.hpp"

namespace e19a {

namespace cc = cryo::conduction;
namespace cp = cryo::plate;

CaseKind parseCaseKind(const std::string& s) {
  if (s == "par") return CaseKind::Parallel;
  if (s == "serp") return CaseKind::Serpentine;
  if (s == "bore") return CaseKind::Bore;
  throw std::runtime_error("--case must be par, serp or bore (got '" + s + "')");
}

const char* caseName(CaseKind k) {
  switch (k) {
    case CaseKind::Parallel: return "par";
    case CaseKind::Serpentine: return "serp";
    case CaseKind::Bore: return "bore";
  }
  return "par";
}

int64_t Geometry::gridNeighbour(int64_t idx, int d) const {
  int64_t i = 0, j = 0, k = 0;
  ijk(idx, i, j, k);
  switch (d) {
    case 0: return i == 0 ? -1 : idx - 1;
    case 1: return i == nx - 1 ? -1 : idx + 1;
    case 2: return j == 0 ? -1 : idx - nx;
    case 3: return j == ny - 1 ? -1 : idx + nx;
    case 4: return k == 0 ? -1 : idx - nx * ny;
    default: return k == nz - 1 ? -1 : idx + nx * ny;
  }
}

int32_t Geometry::fluidNeighbour(int32_t P, int d) const {
  const int64_t nb = gridNeighbour(cellOf[static_cast<std::size_t>(P)], d);
  return nb < 0 ? -1 : (*fid)[static_cast<std::size_t>(nb)];
}

namespace {

[[noreturn]] void fail(const std::string& what) { throw std::runtime_error("buildCase: " + what); }

cp::ColdPlateSpec specFor(CaseKind k) {
  switch (k) {
    case CaseKind::Parallel: return cp::defaultColdPlateSpec(cp::ColdPlatePattern::Parallel);
    case CaseKind::Serpentine: return cp::defaultColdPlateSpec(cp::ColdPlatePattern::Serpentine);
    case CaseKind::Bore: {
      cp::ColdPlateSpec s = cp::defaultColdPlateSpec(cp::ColdPlatePattern::Parallel);
      s.channelCount = 1;
      s.widthY = 0.018;
      return s;
    }
  }
  return cp::defaultColdPlateSpec(cp::ColdPlatePattern::Parallel);
}

/// The end-cap rule of plan 2.3 for one band of one bore. `band` is ascending (resolvePorts).
std::vector<PortFace> portFaces(const Geometry& g, int boreIdx, const std::vector<int32_t>& band,
                                const char* which, PortInfo& info) {
  const std::string tag = std::string(which) + " band of bore " + std::to_string(boreIdx);
  if (band.empty()) fail("empty " + tag);
  const std::vector<int32_t>& fid = *g.fid;
  const auto inBand = [&](int64_t idx) {
    return std::binary_search(band.begin(), band.end(), static_cast<int32_t>(idx));
  };
  for (const int32_t b : band) {
    const int32_t f = fid[static_cast<std::size_t>(b)];
    if (f < 0 || g.bore[static_cast<std::size_t>(f)] != boreIdx) fail(tag + ": a band cell is not a fluid cell of the bore");
  }
  // 1. neighbours that are fluid of the same bore and not in the band
  std::array<int64_t, 6> count{};
  for (const int32_t b : band) {
    for (int d = 0; d < 6; ++d) {
      const int64_t nb = g.gridNeighbour(b, d);
      if (nb < 0) continue;
      const int32_t f = fid[static_cast<std::size_t>(nb)];
      if (f >= 0 && g.bore[static_cast<std::size_t>(f)] == boreIdx && !inBand(nb)) ++count[static_cast<std::size_t>(d)];
    }
  }
  // 2. dOpen = argmax (a tie is a failure), alignment test against cos 30 degrees
  int dOpen = 0;
  int64_t sum = 0;
  for (int d = 0; d < 6; ++d) {
    sum += count[static_cast<std::size_t>(d)];
    if (count[static_cast<std::size_t>(d)] > count[static_cast<std::size_t>(dOpen)]) dOpen = d;
  }
  for (int d = 0; d < 6; ++d)
    if (d != dOpen && count[static_cast<std::size_t>(d)] == count[static_cast<std::size_t>(dOpen)])
      fail(tag + ": tie in the open direction");
  if (sum == 0) fail(tag + ": the band has no neighbour in the bore");
  const double a = static_cast<double>(count[static_cast<std::size_t>(dOpen)]) / static_cast<double>(sum);
  const double cos30 = std::sqrt(3.0) / 2.0;
  if (a < cos30) fail(tag + ": alignment " + fmt(a) + " below cos 30 degrees");
  // 3. port faces: the face in direction opposite(dOpen) where that neighbour is solid
  const int fd = opposite(dOpen);
  const int axis = fd / 2;
  std::vector<PortFace> faces;
  int64_t plane = -1;
  std::array<int64_t, 6> box = {INT64_MAX, INT64_MAX, INT64_MAX, INT64_MIN, INT64_MIN, INT64_MIN};
  // the layer adjacent to the cap: the band cells at the extreme coordinate in direction fd
  int64_t extreme = (fd % 2 == 0) ? INT64_MAX : INT64_MIN;
  for (const int32_t b : band) {
    int64_t c[3] = {0, 0, 0};
    g.ijk(b, c[0], c[1], c[2]);
    extreme = (fd % 2 == 0) ? std::min(extreme, c[axis]) : std::max(extreme, c[axis]);
  }
  int64_t capLayer = 0;
  for (const int32_t b : band) {
    int64_t c[3] = {0, 0, 0};
    g.ijk(b, c[0], c[1], c[2]);
    if (c[axis] == extreme) ++capLayer;
    const int64_t nb = g.gridNeighbour(b, fd);
    if (nb < 0 || g.cls[static_cast<std::size_t>(nb)] != cc::CELL_SOLID) continue;
    const int64_t pl = c[axis] + (fd % 2);
    if (plane < 0) plane = pl;
    else if (pl != plane) fail(tag + ": port faces are not coplanar");
    faces.push_back({fid[static_cast<std::size_t>(b)], static_cast<int8_t>(fd)});
    for (int q = 0; q < 3; ++q) {
      box[static_cast<std::size_t>(q)] = std::min(box[static_cast<std::size_t>(q)], c[q]);
      box[static_cast<std::size_t>(q + 3)] = std::max(box[static_cast<std::size_t>(q + 3)], c[q]);
    }
  }
  // 4. failures
  if (faces.empty()) fail(tag + ": no port face");
  if (2 * static_cast<int64_t>(faces.size()) < capLayer)
    fail(tag + ": fewer port faces than half the band cells in the cap layer");
  info.dOpen = dOpen;
  info.alignment = a;
  info.faceDir = fd;
  info.planeIndex = plane;
  info.bandCells = static_cast<int64_t>(band.size());
  info.capLayerCells = capLayer;
  info.faceBox = box;
  return faces;
}

}  // namespace

Geometry buildCase(const CaseSpec& spec) {
  if (spec.cpm < 1) fail("cpm must be positive");
  Geometry g;
  g.kind = spec.kind;
  g.cpm = spec.cpm;
  g.dx = 1e-3 / static_cast<double>(spec.cpm);

  // 1. the generated plate
  const cp::GeneratedColdPlate plate = cp::generateColdPlate(specFor(spec.kind));
  if (!plate.ok()) fail("generateColdPlate: " + plate.error->message);
  // 2. voxelize with explicit caps (independent of the default caps)
  cp::VoxelizeOutcome v = cp::voxelize(plate.mesh, g.dx, int64_t{10'000'000}, int64_t{5'000'000});
  if (!v.ok) fail("voxelize: " + v.error);
  for (const cryo::SimWarning& w : v.warnings)
    if (w.severity == cryo::WarningSeverity::Critical) fail("voxelize critical warning " + w.code);
  g.nx = v.grid.nx;
  g.ny = v.grid.ny;
  g.nz = v.grid.nz;
  g.origin = v.grid.origin;
  // 3. mesh minimum (the origin for these plates)
  const std::array<double, 3> meshMin = cp::meshBounds(plate.mesh).min;
  // 4. ports
  cp::ResolveChannelPortsResult r = cp::resolveChannelPorts(v.grid, plate.inlet, plate.outlet, meshMin);
  for (const cryo::SimWarning& w : r.ports.warnings)
    if (w.severity == cryo::WarningSeverity::Critical) fail("resolveChannelPorts critical warning " + w.code);
  const int expectBores = spec.kind == CaseKind::Parallel ? 8 : 1;
  g.nBores = static_cast<int>(r.ports.fedChannelIds.size());
  if (g.nBores != expectBores)
    fail("fed channels " + std::to_string(g.nBores) + ", expected " + std::to_string(expectBores));
  g.cls = std::move(r.cls);

  // 5. fluid cells: compId >= 0 of a fed component (couple.cpp chCells), ascending grid index
  const int64_t total = g.totalCells();
  std::vector<int32_t> compToCh(static_cast<std::size_t>(r.labeled.count), -1);
  for (std::size_t i = 0; i < r.ports.fedChannelIds.size(); ++i)
    compToCh[static_cast<std::size_t>(r.ports.fedChannelIds[i])] = static_cast<int32_t>(i);
  std::vector<int32_t> fid(static_cast<std::size_t>(total), -1);
  for (int64_t idx = 0; idx < total; ++idx) {
    const int32_t c = r.labeled.compId[static_cast<std::size_t>(idx)];
    if (c < 0) continue;
    const int32_t ch = compToCh[static_cast<std::size_t>(c)];
    if (ch < 0) continue;
    if (v.grid.solid[static_cast<std::size_t>(idx)] != 0) fail("a labeled void cell is solid");
    fid[static_cast<std::size_t>(idx)] = static_cast<int32_t>(g.cellOf.size());
    g.cellOf.push_back(idx);
    g.bore.push_back(ch);
  }
  g.fid = std::make_shared<const std::vector<int32_t>>(std::move(fid));
  g.solid = std::move(v.grid.solid);
  g.solidFrozen = cc::freezeMask(std::vector<uint8_t>(g.solid));

  // 6. wetted faces and the Robin order (per fed channel in fedChannelIds order, each channel's
  //    faces in collectBoundaryFaces order; couple.cpp buildRobin)
  const cc::GridView view{g.nx, g.ny, g.nz, g.dx, &g.solid};
  const cc::BoundaryFaces faces = cc::collectBoundaryFaces(view, g.cls, cc::WettedMode::InternalChannels);
  const std::vector<int32_t>& fidRef = *g.fid;
  std::vector<std::vector<int64_t>> perBore(static_cast<std::size_t>(g.nBores));
  for (std::size_t f = 0; f < faces.wetted.size(); ++f) {
    const int64_t vc = faces.wettedVoid[f];
    const int32_t P = vc >= 0 ? fidRef[static_cast<std::size_t>(vc)] : -1;
    if (P < 0) fail("a wetted face has no fed fluid cell (fallback faces are not expected)");
    perBore[static_cast<std::size_t>(g.bore[static_cast<std::size_t>(P)])].push_back(static_cast<int64_t>(f));
  }
  for (const std::vector<int64_t>& list : perBore) {
    for (const int64_t f : list) {
      const std::size_t fs = static_cast<std::size_t>(f);
      g.wettedCbfIndex.push_back(f);
      g.wettedSolid.push_back(faces.wetted[fs]);
      g.wettedFluid.push_back(fidRef[static_cast<std::size_t>(faces.wettedVoid[fs])]);
      g.wettedDir.push_back(static_cast<int8_t>(faces.dir[fs]));
    }
  }
  const int64_t nWet = static_cast<int64_t>(g.wettedSolid.size());

  // 8. wallFace (serial; every entry set at most once)
  g.wallFace.assign(static_cast<std::size_t>(6 * g.fluidCells()), -1);
  for (int64_t w = 0; w < nWet; ++w) {
    const std::size_t ws = static_cast<std::size_t>(w);
    const int dFluid = opposite(g.wettedDir[ws]);
    const int32_t P = g.wettedFluid[ws];
    // the face lies in direction opposite(dir) of its fluid cell: that neighbour is the solid cell
    if (g.gridNeighbour(g.cellOf[static_cast<std::size_t>(P)], dFluid) != g.wettedSolid[ws])
      fail("wetted face geometry inconsistent");
    int32_t& slot = g.wallFace[static_cast<std::size_t>(6 * static_cast<int64_t>(P) + dFluid)];
    if (slot != -1) fail("wallFace entry set twice");
    slot = static_cast<int32_t>(w);
  }

  // 7. port faces (plan 2.3), inlet bands then outlet bands, per bore
  g.inflow.resize(static_cast<std::size_t>(g.nBores));
  g.outflow.resize(static_cast<std::size_t>(g.nBores));
  g.inletInfo.resize(static_cast<std::size_t>(g.nBores));
  g.outletInfo.resize(static_cast<std::size_t>(g.nBores));
  for (int c = 0; c < g.nBores; ++c) {
    const std::vector<int32_t>& inB = r.ports.inletCells[static_cast<std::size_t>(c)];
    const std::vector<int32_t>& outB = r.ports.outletCells[static_cast<std::size_t>(c)];
    for (const int32_t cell : inB)
      if (std::binary_search(outB.begin(), outB.end(), cell)) fail("a cell is in both the inlet and outlet bands");
    g.inflow[static_cast<std::size_t>(c)] = portFaces(g, c, inB, "inlet", g.inletInfo[static_cast<std::size_t>(c)]);
    g.outflow[static_cast<std::size_t>(c)] = portFaces(g, c, outB, "outlet", g.outletInfo[static_cast<std::size_t>(c)]);
  }
  // cap faces are also wetted faces (2.2 step 8)
  g.wettedIsCap.assign(static_cast<std::size_t>(nWet), 0);
  for (int pass = 0; pass < 2; ++pass) {
    const auto& set = pass == 0 ? g.inflow : g.outflow;
    for (const auto& list : set) {
      for (const PortFace& pf : list) {
        const int32_t w = g.wallFace[static_cast<std::size_t>(6 * static_cast<int64_t>(pf.fluid) + pf.dir)];
        if (w < 0) fail("a port face is not a wetted face");
        if (g.wettedIsCap[static_cast<std::size_t>(w)] != 0) fail("a port face is listed twice");
        g.wettedIsCap[static_cast<std::size_t>(w)] = 1;
      }
    }
  }
  return g;
}

GeometryCounts countGeometry(const Geometry& g) {
  GeometryCounts c;
  c.fluidCells = g.fluidCells();
  for (const uint8_t s : g.solid) c.solidCells += s != 0 ? 1 : 0;
  c.fluidPerBore.assign(static_cast<std::size_t>(g.nBores), 0);
  for (const int32_t b : g.bore) ++c.fluidPerBore[static_cast<std::size_t>(b)];
  for (int32_t P = 0; P < static_cast<int32_t>(g.fluidCells()); ++P)
    for (int a = 0; a < 3; ++a)
      if (g.fluidNeighbour(P, 2 * a + 1) >= 0) ++c.interiorFaces[static_cast<std::size_t>(a)];
  c.wettedFaces = static_cast<int64_t>(g.wettedSolid.size());
  for (const uint8_t cap : g.wettedIsCap) c.capWettedFaces += cap;
  for (const int32_t w : g.wallFace) c.wallFaceSet += w >= 0 ? 1 : 0;
  for (int b = 0; b < g.nBores; ++b) {
    c.inflowFaces.push_back(static_cast<int64_t>(g.inflow[static_cast<std::size_t>(b)].size()));
    c.outflowFaces.push_back(static_cast<int64_t>(g.outflow[static_cast<std::size_t>(b)].size()));
  }
  c.robinIsCbfOrder = true;
  for (std::size_t w = 0; w < g.wettedCbfIndex.size(); ++w)
    if (g.wettedCbfIndex[w] != static_cast<int64_t>(w)) c.robinIsCbfOrder = false;
  c.robinGroupedByBore = true;
  for (std::size_t w = 1; w < g.wettedFluid.size(); ++w)
    if (g.bore[static_cast<std::size_t>(g.wettedFluid[w])] < g.bore[static_cast<std::size_t>(g.wettedFluid[w - 1])])
      c.robinGroupedByBore = false;
  return c;
}

namespace {
const char* dirName(int d) {
  static const char* names[6] = {"-x", "+x", "-y", "+y", "-z", "+z"};
  return (d >= 0 && d < 6) ? names[d] : "none";
}
}  // namespace

std::string geometryJson(const Geometry& g) {
  const GeometryCounts c = countGeometry(g);
  JsonWriter j;
  j.kv("schema", "e19-alpha-geometry-1");
  j.kv("case", caseName(g.kind));
  j.kv("cpm", g.cpm);
  j.kv("nx", g.nx);
  j.kv("ny", g.ny);
  j.kv("nz", g.nz);
  j.kv("dx", g.dx);
  j.kvArray("origin", std::vector<double>(g.origin.begin(), g.origin.end()));
  j.kv("totalCells", g.totalCells());
  j.kv("solidCells", c.solidCells);
  j.kv("fluidCells", c.fluidCells);
  j.kv("bores", g.nBores);
  j.kvArray("fluidPerBore", c.fluidPerBore);
  j.kvArray("inflowFaces", c.inflowFaces);
  j.kvArray("outflowFaces", c.outflowFaces);
  j.beginObject("interiorFaces");
  j.kv("x", c.interiorFaces[0]);
  j.kv("y", c.interiorFaces[1]);
  j.kv("z", c.interiorFaces[2]);
  j.endObject();
  j.kv("wettedFaces", c.wettedFaces);
  j.kv("capWettedFaces", c.capWettedFaces);
  j.kv("wallFaceSet", c.wallFaceSet);
  j.kv("robinIsCbfOrder", c.robinIsCbfOrder);
  j.kv("robinGroupedByBore", c.robinGroupedByBore);
  for (int pass = 0; pass < 2; ++pass) {
    const std::vector<PortInfo>& infos = pass == 0 ? g.inletInfo : g.outletInfo;
    j.beginObject(pass == 0 ? "inletPorts" : "outletPorts");
    std::string dOpen = "[", faceDir = "[";
    std::vector<double> align, planeMm, yMinMm, yMaxMm, zMinMm, zMaxMm;
    std::vector<int64_t> bandCells, capLayer;
    for (std::size_t b = 0; b < infos.size(); ++b) {
      const PortInfo& p = infos[b];
      if (b > 0) {
        dOpen += ", ";
        faceDir += ", ";
      }
      dOpen += jsonString(dirName(p.dOpen));
      faceDir += jsonString(dirName(p.faceDir));
      align.push_back(p.alignment);
      planeMm.push_back(static_cast<double>(p.planeIndex) / static_cast<double>(g.cpm));
      yMinMm.push_back(static_cast<double>(p.faceBox[1]) / static_cast<double>(g.cpm));
      yMaxMm.push_back(static_cast<double>(p.faceBox[4] + 1) / static_cast<double>(g.cpm));
      zMinMm.push_back(static_cast<double>(p.faceBox[2]) / static_cast<double>(g.cpm));
      zMaxMm.push_back(static_cast<double>(p.faceBox[5] + 1) / static_cast<double>(g.cpm));
      bandCells.push_back(p.bandCells);
      capLayer.push_back(p.capLayerCells);
    }
    j.kvRaw("dOpen", dOpen + "]");
    j.kvRaw("faceDir", faceDir + "]");
    j.kvArray("alignment", align);
    j.kvArray("planeMm", planeMm);
    j.kvArray("yMinMm", yMinMm);
    j.kvArray("yMaxMm", yMaxMm);
    j.kvArray("zMinMm", zMinMm);
    j.kvArray("zMaxMm", zMaxMm);
    j.kvArray("bandCells", bandCells);
    j.kvArray("capLayerCells", capLayer);
    j.endObject();
  }
  return j.finish();
}

}  // namespace e19a
