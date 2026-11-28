// ============================================================================================
// cold_plate_generator_test (plate::cold_plate_generator) — E18 / spec 2A, step 2A.1.
//
// Acceptance test 1 (Adaptive qualification is pinned): a 30 x 20 x 6 mm plate at minCellSize
// 0.5 mm through prepareAdaptivePlate and prepareAdaptiveChannels. Parallel with N = 1, 2, 3
// qualifies with N channels; a 3-pass serpentine refuses UnsupportedTopology. The qualification is
// pinned to this build's AdaptivePlateField::algorithmVersion, read by name.
// Acceptance test 2 (Uniform classification and ports follow resize): each default plate through
// voxelize(0.5 mm), classifyVoidsSealed, labelComponents and resolvePorts gives 8 (Parallel) or 1
// (Serpentine) components, every one fed, no CHANNEL_PORT_LEAK or CHANNEL_PORT_UNMATCHED; after a
// resize to 100 x 70 mm every mouth centre lies in its own band and in no other. E18 [F] ruling 27
// adds plates whose extent is not a whole number of cells, so the grid has a layer of outside cells
// past a face: the default plates at 0.7 mm cells, widthY 59.7 mm and heightZ 10.2 mm at 0.5 mm,
// and a 0.5 mm end wall on an 80.2 mm length at 0.5 mm. Each must give no CHANNEL_PORT_LEAK, no
// CHANNEL_PORT_UNMATCHED and every component fed, and the bands must be the mouth section padded
// by kPortBandPad.
// Acceptance test 3 (Geometry, determinism and validation): watertight and consistently oriented
// (every directed edge once, its reverse once; V - E + F = 2 per shell; outer shell positive,
// each cavity negative), bbox minimum exactly (0,0,0), signed volume within 1e-9 relative of a
// reference built from float-narrowed breakpoints, byte-equal regeneration, named errors with an
// empty mesh, parse(write(spec)) == spec, and version 99 kept verbatim.
// Messages print a length that breaks a limit on the failing side of the limit, never with an
// exponent; a derived limit and the value print at a shared figure count, and the limit as printed
// passes the rule.
//
// Thin features (spec 2C, rulings 21 and 22): the Uniform 0.5 mm grids of both default plates and
// of the 30 x 20 x 6 mm plates are classified here and must be silent (every wall and gap is at
// least 2 mm, four cells).
// ============================================================================================
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "cryo/plate/adaptive_channels.hpp"
#include "cryo/plate/channels/label.hpp"
#include "cryo/plate/cold_plate_generator.hpp"
#include "cryo/plate/thin_features.hpp"
#include "cryo/plate/voxelize.hpp"

using namespace cryo::plate;

namespace {

int failures = 0;
void check(bool good, const std::string& text) {
  if (!good) {
    ++failures;
    std::fprintf(stderr, "FAIL: %s\n", text.c_str());
  }
}

constexpr double kMm = 1e-3;
constexpr double kCell = 0.5e-3;

// ---- mesh topology ----------------------------------------------------------------------------

using FV = std::array<float, 3>;
FV vertex(const cryo::TriangleMesh& m, std::size_t t, std::size_t v) {
  return {m.positions[t * 9 + v * 3], m.positions[t * 9 + v * 3 + 1], m.positions[t * 9 + v * 3 + 2]};
}

struct Topology {
  bool watertight{false};      ///< every directed edge exactly once, its reverse exactly once
  bool degenerateFree{false};  ///< no zero-area triangle
  std::size_t shells{0};
  long long euler{0};          ///< V - E + F
  std::vector<double> shellVolume;  ///< signed, ascending first-triangle order
  double volume{0};
};

double tripleProduct(const FV& a, const FV& b, const FV& c) {
  const double ax = a[0], ay = a[1], az = a[2], bx = b[0], by = b[1], bz = b[2], cx = c[0], cy = c[1],
               cz = c[2];
  return ax * (by * cz - bz * cy) - ay * (bx * cz - bz * cx) + az * (bx * cy - by * cx);
}

Topology topology(const cryo::TriangleMesh& m) {
  Topology out;
  const std::size_t nt = m.positions.size() / 9;
  std::map<FV, std::size_t> ids;
  std::vector<std::array<std::size_t, 3>> tri(nt);
  for (std::size_t t = 0; t < nt; ++t)
    for (std::size_t v = 0; v < 3; ++v) tri[t][v] = ids.emplace(vertex(m, t, v), ids.size()).first->second;
  std::map<std::pair<std::size_t, std::size_t>, std::vector<std::size_t>> directed;
  out.degenerateFree = true;
  for (std::size_t t = 0; t < nt; ++t) {
    for (std::size_t e = 0; e < 3; ++e) directed[{tri[t][e], tri[t][(e + 1) % 3]}].push_back(t);
    if (tri[t][0] == tri[t][1] || tri[t][1] == tri[t][2] || tri[t][0] == tri[t][2]) out.degenerateFree = false;
  }
  // Union-find over triangles sharing an edge.
  std::vector<std::size_t> parent(nt);
  for (std::size_t t = 0; t < nt; ++t) parent[t] = t;
  const std::function<std::size_t(std::size_t)> root = [&](std::size_t x) {
    while (parent[x] != x) x = parent[x] = parent[parent[x]];
    return x;
  };
  out.watertight = true;
  std::size_t undirected = 0;
  for (const auto& [edge, users] : directed) {
    const auto twin = directed.find({edge.second, edge.first});
    if (users.size() != 1 || twin == directed.end() || twin->second.size() != 1) {
      out.watertight = false;
      continue;
    }
    if (edge.first < edge.second) ++undirected;
    const std::size_t a = root(users[0]), b = root(twin->second[0]);
    if (a != b) parent[std::max(a, b)] = std::min(a, b);
  }
  std::map<std::size_t, double> byShell;
  for (std::size_t t = 0; t < nt; ++t) {
    const double v = tripleProduct(vertex(m, t, 0), vertex(m, t, 1), vertex(m, t, 2)) / 6.0;
    byShell[root(t)] += v;
    out.volume += v;
  }
  out.shells = byShell.size();
  for (const auto& [r, v] : byShell) out.shellVolume.push_back(v);
  out.euler = static_cast<long long>(ids.size()) - static_cast<long long>(undirected) +
              static_cast<long long>(nt);
  return out;
}

/// Solid volume from float-narrowed breakpoints, built from the spec without the generator's
/// grid: the box less the straight runs and, for a serpentine, the fin gap each turn opens.
double referenceVolume(const ColdPlateSpec& s) {
  const auto f = [](double v) { return static_cast<double>(static_cast<float>(v)); };
  const ColdPlateDerived d = deriveColdPlate(s);
  const int n = s.channelCount;
  const double e0 = s.endWall, e1 = s.lengthX - s.endWall;
  std::vector<double> y0, y1;
  for (int k = 0; k < n; ++k) {
    y0.push_back(d.sideWall + k * d.pitch);
    y1.push_back(y0.back() + s.channelWidth);
  }
  double area = 0;
  for (int k = 0; k < n; ++k) area += (f(e1) - f(e0)) * (f(y1[k]) - f(y0[k]));
  if (s.pattern == ColdPlatePattern::Serpentine) {
    const bool inletAtXMax = s.inletEnd == ColdPlateInletEnd::XMax;
    for (int p = 0; p + 1 < n; ++p) {
      const bool atXMax = (p % 2 == 1) ? inletAtXMax : !inletAtXMax;
      const double len = atXMax ? f(e1) - f(e1 - s.channelWidth) : f(e0 + s.channelWidth) - f(e0);
      const int lo = s.firstPass == ColdPlateFirstPass::YMin ? p : n - 2 - p;  // lower channel
      area += len * (f(y0[lo + 1]) - f(y1[lo]));
    }
  }
  const double depth = f(d.floor + s.channelDepth) - f(d.floor);
  return f(s.lengthX) * f(s.widthY) * f(s.heightZ) - area * depth;
}

std::uint64_t fnv1a(const std::vector<float>& v) {
  std::uint64_t h = 1469598103934665603ULL;
  for (float x : v) {
    const std::uint32_t bits = std::bit_cast<std::uint32_t>(x);
    for (int b = 0; b < 4; ++b) {
      h ^= (bits >> (8 * b)) & 0xffu;
      h *= 1099511628211ULL;
    }
  }
  return h;
}
std::uint64_t fnv1a(const std::string& s) {
  std::uint64_t h = 1469598103934665603ULL;
  for (unsigned char c : s) {
    h ^= c;
    h *= 1099511628211ULL;
  }
  return h;
}

bool hasCode(const std::vector<cryo::SimWarning>& w, const char* code) {
  return std::any_of(w.begin(), w.end(), [&](const cryo::SimWarning& x) { return x.code == code; });
}

// ---- the specs under test --------------------------------------------------------------------

/// Acceptance test 1's 30 x 20 x 6 mm plate: 4 x 2 mm channels, 2 mm fins, floor and cover 2 mm,
/// 5 mm end walls (20 mm runs), side walls 2 mm at N = 3.
ColdPlateSpec small(ColdPlatePattern pattern, int n) {
  ColdPlateSpec s = defaultColdPlateSpec(pattern);
  s.lengthX = 0.03;
  s.widthY = 0.02;
  s.heightZ = 0.006;
  s.channelCount = n;
  s.channelWidth = 0.004;
  s.channelDepth = 0.002;
  s.finThickness = 0.002;
  s.coverThickness = 0.002;
  s.endWall = 0.005;
  return s;
}

/// Mouth centres: (x at the mouth, y and z at the channel section centre).
std::array<double, 3> mouth(const ColdPlateSpec& s, int channel, bool atXMax) {
  const ColdPlateDerived d = deriveColdPlate(s);
  return {atXMax ? s.lengthX - s.endWall : s.endWall,
          d.sideWall + channel * d.pitch + s.channelWidth / 2.0, d.floor + s.channelDepth / 2.0};
}
bool in(const cryo::PortBox& b, const std::array<double, 3>& p) {
  return pointInRegion(cryo::PortRegion{b}, p[0], p[1], p[2]);
}

/// Every mouth lies in its own band and in no other.
void checkMouths(const ColdPlateSpec& s, const GeneratedColdPlate& g, const std::string& tag) {
  const bool inletAtXMax = s.inletEnd == ColdPlateInletEnd::XMax;
  const int n = s.channelCount;
  if (s.pattern == ColdPlatePattern::Parallel) {
    for (int k = 0; k < n; ++k) {
      const auto mi = mouth(s, k, inletAtXMax), mo = mouth(s, k, !inletAtXMax);
      check(in(g.inlet, mi) && !in(g.outlet, mi), tag + ": inlet mouth of channel " + std::to_string(k) + " in the inlet band only");
      check(in(g.outlet, mo) && !in(g.inlet, mo), tag + ": outlet mouth of channel " + std::to_string(k) + " in the outlet band only");
    }
    return;
  }
  const int kin = s.firstPass == ColdPlateFirstPass::YMin ? 0 : n - 1;
  const int kout = s.firstPass == ColdPlateFirstPass::YMin ? n - 1 : 0;
  const bool outletAtXMax = (n % 2 == 1) ? !inletAtXMax : inletAtXMax;
  const auto mi = mouth(s, kin, inletAtXMax), mo = mouth(s, kout, outletAtXMax);
  check(in(g.inlet, mi) && !in(g.outlet, mi), tag + ": serpentine inlet mouth in the inlet band only");
  check(in(g.outlet, mo) && !in(g.inlet, mo), tag + ": serpentine outlet mouth in the outlet band only");
  // No other pass end lies in either band (the bands cover one pass each).
  for (int k = 0; k < n; ++k)
    for (bool end : {false, true}) {
      if ((k == kin && end == inletAtXMax) || (k == kout && end == outletAtXMax)) continue;
      const auto p = mouth(s, k, end);
      check(!in(g.inlet, p) && !in(g.outlet, p), tag + ": pass end " + std::to_string(k) + " outside both bands");
    }
}

// ---- acceptance test 1 -----------------------------------------------------------------------

cryo::PlateSimInput adaptiveInput(const GeneratedColdPlate& g) {
  cryo::PlateSimInput in;
  in.mesh = g.mesh;
  in.material = {"Copper", 390};
  in.hCoolant = 1000;
  in.Tcoolant = 300;
  in.wettedMode = cryo::WettedMode::InternalChannels;
  in.load.sources = {cryo::HeatSourceRect{0.01, 0.005, 0.01, 0.01, 50, std::string("die")}};
  cryo::ChannelFlowSpec ch;
  ch.refrigerant = "Water";
  ch.mdotTotal = 0.02;
  ch.inletPressure = 2e5;
  ch.inletTemperature = 300;
  ch.phase = cryo::ChannelPhase::SinglePhase;
  ch.inlet = g.inlet;
  ch.outlet = g.outlet;
  in.channels = ch;
  cryo::AdaptiveDiscretizationPolicy policy;  // the parallel template's: defaults, min 0.5 mm
  policy.minCellSize = kCell;
  in.discretization = cryo::DiscretizationSpec{1, cryo::DiscretizationMode::Adaptive, policy};
  return in;
}

void acceptance1() {
  const std::string pinned = cryo::AdaptivePlateField{}.algorithmVersion;
  std::printf("test 1: Adaptive qualification pinned to AdaptivePlateField::algorithmVersion = %s\n",
              pinned.c_str());
  const auto run = [&](const ColdPlateSpec& s, const std::string& tag) {
    const GeneratedColdPlate g = generateColdPlate(s);
    check(g.ok(), tag + ": generates");
    const cryo::PlateSimInput input = adaptiveInput(g);
    const AdaptivePlatePreparation prep = prepareAdaptivePlate(input, *input.discretization->adaptive);
    check(prep.ok(), tag + ": prepareAdaptivePlate succeeds");
    if (!prep.ok()) {
      if (prep.refusal && prep.refusal->error) std::fprintf(stderr, "  %s\n", prep.refusal->error->c_str());
      return AdaptiveChannelPreparation{};
    }
    check(prep.geometryField->algorithmVersion == pinned, tag + ": prepared by the pinned algorithm");
    std::string thin;
    for (const auto& w : prep.thinWarnings) thin += " " + w.code + " [" + w.message + "]";
    std::printf("  %s: %zu leaves, thin-feature warnings:%s\n", tag.c_str(),
                prep.diffusion.mesh ? prep.diffusion.mesh->cells.size() : std::size_t{0},
                thin.empty() ? " none" : thin.c_str());
    return prepareAdaptiveChannels(prep);
  };
  for (int n = 1; n <= 3; ++n) {
    const std::string tag = "Adaptive parallel N=" + std::to_string(n);
    const AdaptiveChannelPreparation c = run(small(ColdPlatePattern::Parallel, n), tag);
    if (!c.ok()) std::fprintf(stderr, "  %s refused: %s\n", tag.c_str(), c.error.c_str());
    check(c.ok(), tag + ": prepareAdaptiveChannels ok()");
    check(c.channels.size() == static_cast<std::size_t>(n), tag + ": channels.size() == N");
    std::printf("  %s: status ok=%d channels=%zu\n", tag.c_str(), c.ok() ? 1 : 0, c.channels.size());
  }
  // The spec's risk row: sweep sizes too. The default plate, resized, and at its maximum count.
  ColdPlateSpec resized = defaultColdPlateSpec(ColdPlatePattern::Parallel);
  resized.lengthX = 100 * kMm;
  resized.widthY = 70 * kMm;
  ColdPlateSpec most = defaultColdPlateSpec(ColdPlatePattern::Parallel);
  most.channelCount = 10;
  most.inletEnd = ColdPlateInletEnd::XMax;
  const std::vector<std::pair<ColdPlateSpec, std::string>> sweep{
      {defaultColdPlateSpec(ColdPlatePattern::Parallel), "Adaptive default parallel"},
      {resized, "Adaptive default parallel 100 x 70 mm"},
      {most, "Adaptive parallel N=10 from xMax"}};
  for (const auto& [s, tag] : sweep) {
    const AdaptiveChannelPreparation c = run(s, tag);
    if (!c.ok()) std::fprintf(stderr, "  %s refused: %s\n", tag.c_str(), c.error.c_str());
    check(c.ok() && c.channels.size() == static_cast<std::size_t>(s.channelCount),
          tag + ": ok() with one channel per bore");
  }
  const AdaptiveChannelPreparation sp = run(small(ColdPlatePattern::Serpentine, 3), "Adaptive serpentine 3 passes");
  check(sp.status == AdaptiveChannelStatus::UnsupportedTopology,
        "Adaptive serpentine 3 passes: status UnsupportedTopology");
  std::printf("  Adaptive serpentine 3 passes: refused \"%s\"\n", sp.error.c_str());
}

// ---- acceptance test 2 -----------------------------------------------------------------------

void uniformClassification(const ColdPlateSpec& s, int expectedComponents, const std::string& tag) {
  const GeneratedColdPlate g = generateColdPlate(s);
  check(g.ok(), tag + ": generates");
  const VoxelizeOutcome vox = voxelize(g.mesh, kCell);
  check(vox.ok, tag + ": voxelize(0.5 mm) ok");
  if (!vox.ok) return;
  const cryo::PortRegion inlet{g.inlet}, outlet{g.outlet};
  const std::vector<uint8_t> cls = classifyVoidsSealed(vox.grid, inlet, outlet);
  const LabelComponentsResult labeled = labelComponents(vox.grid, cls);
  const ResolvePortsResult ports = resolvePorts(vox.grid, cls, labeled.compId, labeled.count, inlet, outlet);
  check(labeled.count == expectedComponents, tag + ": component count " + std::to_string(labeled.count) +
                                                 " == " + std::to_string(expectedComponents));
  check(ports.fedChannelIds.size() == static_cast<std::size_t>(labeled.count), tag + ": every component fed");
  check(!hasCode(ports.warnings, "CHANNEL_PORT_LEAK"), tag + ": no CHANNEL_PORT_LEAK");
  check(!hasCode(ports.warnings, "CHANNEL_PORT_UNMATCHED"), tag + ": no CHANNEL_PORT_UNMATCHED");
  check(!hasCode(ports.warnings, "CHANNEL_UNFED"), tag + ": no CHANNEL_UNFED");
  const auto groups = classifyThinFeatures(measureThinFeatures(g.mesh), vox.grid);
  check(groups.empty(), tag + ": no thin feature at 0.5 mm");
  std::printf("  %s: grid %lldx%lldx%lld, %d components, %zu fed, %zu warnings, %zu thin groups\n",
              tag.c_str(), static_cast<long long>(vox.grid.nx), static_cast<long long>(vox.grid.ny),
              static_cast<long long>(vox.grid.nz), labeled.count, ports.fedChannelIds.size(),
              ports.warnings.size(), groups.size());
}

/// Ruling 27: a plate whose extent is not a whole number of cells has a layer of outside cells past
/// a face. The bands must still seal every mouth without touching that layer.
void portCase(const ColdPlateSpec& s, double cell, int expectedComponents, const std::string& tag) {
  const GeneratedColdPlate g = generateColdPlate(s);
  check(g.ok(), tag + ": generates");
  const VoxelizeOutcome vox = voxelize(g.mesh, cell);
  check(vox.ok, tag + ": voxelize ok");
  if (!vox.ok) return;
  const cryo::PortRegion inlet{g.inlet}, outlet{g.outlet};
  const std::vector<uint8_t> cls = classifyVoidsSealed(vox.grid, inlet, outlet);
  const LabelComponentsResult labeled = labelComponents(vox.grid, cls);
  const ResolvePortsResult ports = resolvePorts(vox.grid, cls, labeled.compId, labeled.count, inlet, outlet);
  check(labeled.count == expectedComponents, tag + ": component count " + std::to_string(labeled.count) +
                                                 " == " + std::to_string(expectedComponents));
  check(ports.fedChannelIds.size() == static_cast<std::size_t>(labeled.count), tag + ": every component fed");
  check(!hasCode(ports.warnings, "CHANNEL_PORT_LEAK"), tag + ": no CHANNEL_PORT_LEAK");
  check(!hasCode(ports.warnings, "CHANNEL_PORT_UNMATCHED"), tag + ": no CHANNEL_PORT_UNMATCHED");
  // The grid really has an outside layer past a face (the case is not on the lattice).
  const double ext[3] = {s.lengthX, s.widthY, s.heightZ};
  const long long n[3] = {static_cast<long long>(vox.grid.nx), static_cast<long long>(vox.grid.ny),
                          static_cast<long long>(vox.grid.nz)};
  bool offLattice = false;
  for (int a = 0; a < 3; ++a)
    offLattice = offLattice || vox.grid.origin[a] + (static_cast<double>(n[a]) - 0.5) * vox.grid.dx > ext[a];
  check(offLattice, tag + ": the last cell centre of some axis lies outside the plate");
  std::string codes;
  for (const auto& w : ports.warnings) codes += " " + w.code;
  std::printf("  %s: cell %.1f mm, grid %lldx%lldx%lld, %d components, %zu fed, warnings:%s\n", tag.c_str(),
              cell * 1e3, n[0], n[1], n[2], labeled.count, ports.fedChannelIds.size(),
              codes.empty() ? " none" : codes.c_str());
}

/// Ruling 27's band: x from the mouth kBandIntoChannel (2 mm) into the channel, y over the
/// channels fed, z over the channel depth, each bound padded outward by kPortBandPad.
void checkBand(const cryo::PortBox& b, double xLo, double xHi, double yLo, double yHi, double zLo, double zHi,
               const std::string& tag) {
  const double tol = 1e-15;
  const auto near = [&](double a, double e) { return std::abs(a - e) <= tol; };
  check(near(b.min[0], xLo - kPortBandPad) && near(b.max[0], xHi + kPortBandPad) &&
            near(b.min[1], yLo - kPortBandPad) && near(b.max[1], yHi + kPortBandPad) &&
            near(b.min[2], zLo - kPortBandPad) && near(b.max[2], zHi + kPortBandPad),
        tag + ": band is the mouth section padded by kPortBandPad");
}

void acceptance2() {
  std::printf("test 2: Uniform classification and ports follow resize\n");
  for (ColdPlatePattern pattern : {ColdPlatePattern::Parallel, ColdPlatePattern::Serpentine}) {
    const bool parallel = pattern == ColdPlatePattern::Parallel;
    const std::string name = parallel ? "default parallel" : "default serpentine";
    ColdPlateSpec s = defaultColdPlateSpec(pattern);
    uniformClassification(s, parallel ? 8 : 1, name);
    checkMouths(s, generateColdPlate(s), name);
    s.lengthX = 100 * kMm;
    s.widthY = 70 * kMm;
    const GeneratedColdPlate resized = generateColdPlate(s);
    check(resized.ok(), name + " 100 x 70 mm: generates");
    checkMouths(s, resized, name + " 100 x 70 mm");
    uniformClassification(s, parallel ? 8 : 1, name + " 100 x 70 mm");
  }
  // The other ends and pass orders, and the odd-pass serpentine.
  ColdPlateSpec odd = defaultColdPlateSpec(ColdPlatePattern::Serpentine);
  odd.channelCount = 7;
  odd.inletEnd = ColdPlateInletEnd::XMax;
  odd.firstPass = ColdPlateFirstPass::YMax;
  checkMouths(odd, generateColdPlate(odd), "serpentine 7 passes from xMax/yMax");
  uniformClassification(odd, 1, "serpentine 7 passes from xMax/yMax");
  ColdPlateSpec flipped = defaultColdPlateSpec(ColdPlatePattern::Parallel);
  flipped.inletEnd = ColdPlateInletEnd::XMax;
  checkMouths(flipped, generateColdPlate(flipped), "parallel from xMax");
  for (ColdPlatePattern pattern : {ColdPlatePattern::Parallel, ColdPlatePattern::Serpentine})
    for (int n = 1; n <= 3; ++n)
      uniformClassification(small(pattern, n), pattern == ColdPlatePattern::Parallel ? n : 1,
                            std::string(pattern == ColdPlatePattern::Parallel ? "30x20x6 parallel N=" : "30x20x6 serpentine N=") +
                                std::to_string(n));

  // E18 [F] ruling 27: the band geometry, then the plates whose grid has an outside layer.
  {
    const ColdPlateSpec par = defaultColdPlateSpec(ColdPlatePattern::Parallel);
    const GeneratedColdPlate g = generateColdPlate(par);
    // 7 mm side walls, 8 channels at 6 mm pitch: y in [7, 53] mm; floor 3 mm, depth 4 mm.
    checkBand(g.inlet, 5 * kMm, 7 * kMm, 7 * kMm, 53 * kMm, 3 * kMm, 7 * kMm, "default parallel inlet");
    checkBand(g.outlet, 73 * kMm, 75 * kMm, 7 * kMm, 53 * kMm, 3 * kMm, 7 * kMm, "default parallel outlet");
    const ColdPlateSpec ser = defaultColdPlateSpec(ColdPlatePattern::Serpentine);
    const GeneratedColdPlate gs = generateColdPlate(ser);
    // 8 passes from xMin/yMin: inlet on channel 0 ([7, 11] mm), outlet on channel 7 ([49, 53] mm),
    // both at the xMin end.
    checkBand(gs.inlet, 5 * kMm, 7 * kMm, 7 * kMm, 11 * kMm, 3 * kMm, 7 * kMm, "default serpentine inlet");
    checkBand(gs.outlet, 5 * kMm, 7 * kMm, 49 * kMm, 53 * kMm, 3 * kMm, 7 * kMm, "default serpentine outlet");
    const ColdPlateSpec one = small(ColdPlatePattern::Serpentine, 1);
    const GeneratedColdPlate g1 = generateColdPlate(one);
    // One pass: side walls 8 mm, y in [8, 12] mm; floor 2 mm, depth 2 mm; outlet at the far end.
    checkBand(g1.inlet, 5 * kMm, 7 * kMm, 8 * kMm, 12 * kMm, 2 * kMm, 4 * kMm, "one-pass serpentine inlet");
    checkBand(g1.outlet, 23 * kMm, 25 * kMm, 8 * kMm, 12 * kMm, 2 * kMm, 4 * kMm, "one-pass serpentine outlet");
  }
  for (ColdPlatePattern pattern : {ColdPlatePattern::Parallel, ColdPlatePattern::Serpentine}) {
    const bool parallel = pattern == ColdPlatePattern::Parallel;
    const std::string name = parallel ? "parallel" : "serpentine";
    const int components = parallel ? 8 : 1;
    portCase(defaultColdPlateSpec(pattern), 0.7 * kMm, components, "default " + name + " at 0.7 mm");
    ColdPlateSpec narrow = defaultColdPlateSpec(pattern);
    narrow.widthY = 59.7 * kMm;
    portCase(narrow, kCell, components, name + " widthY 59.7 mm");
    ColdPlateSpec tall = defaultColdPlateSpec(pattern);
    tall.heightZ = 10.2 * kMm;
    portCase(tall, kCell, components, name + " heightZ 10.2 mm");
    // A 0.5 mm end wall on an 80.2 mm length: the grid's last x layer (centre 80.25 mm) is outside,
    // past the far end. The serpentine takes its inlet at xMax, so with 8 passes both its ports sit
    // at that far end; from xMin both would sit at x = 0, where there is no outside layer.
    ColdPlateSpec thinEnd = defaultColdPlateSpec(pattern);
    thinEnd.endWall = 0.5 * kMm;
    thinEnd.lengthX = 80.2 * kMm;
    if (!parallel) thinEnd.inletEnd = ColdPlateInletEnd::XMax;
    portCase(thinEnd, kCell, components, name + " endWall 0.5 mm, lengthX 80.2 mm");
  }
}

// ---- acceptance test 3 -----------------------------------------------------------------------

void geometry(const ColdPlateSpec& s, const std::string& tag) {
  const GeneratedColdPlate g = generateColdPlate(s);
  check(g.ok(), tag + ": generates");
  if (!g.ok()) return;
  const auto& p = g.mesh.positions;
  check(!p.empty() && p.size() % 9 == 0, tag + ": a triangle soup");
  std::array<float, 3> lo{p[0], p[1], p[2]}, hi = lo;
  for (std::size_t i = 0; i < p.size(); ++i) {
    lo[i % 3] = std::min(lo[i % 3], p[i]);
    hi[i % 3] = std::max(hi[i % 3], p[i]);
  }
  check(lo[0] == 0.0f && lo[1] == 0.0f && lo[2] == 0.0f, tag + ": bbox minimum is exactly (0,0,0)");
  check(hi[0] == static_cast<float>(s.lengthX) && hi[1] == static_cast<float>(s.widthY) &&
            hi[2] == static_cast<float>(s.heightZ),
        tag + ": bbox maximum is (L,W,H) in float");
  const Topology t = topology(g.mesh);
  const std::size_t shells = s.pattern == ColdPlatePattern::Parallel ? static_cast<std::size_t>(s.channelCount) + 1 : 2;
  check(t.watertight, tag + ": every directed edge used once and its reverse once (watertight, oriented, no T-junction)");
  check(t.degenerateFree, tag + ": no degenerate triangle");
  check(t.shells == shells, tag + ": " + std::to_string(t.shells) + " shells, expected " + std::to_string(shells));
  check(t.euler == 2 * static_cast<long long>(t.shells), tag + ": V - E + F = 2 per shell");
  bool signs = !t.shellVolume.empty() && t.shellVolume[0] > 0;
  for (std::size_t i = 1; i < t.shellVolume.size(); ++i) signs = signs && t.shellVolume[i] < 0;
  check(signs, tag + ": outer shell encloses positive volume, every cavity negative (normals out of the solid)");
  const double ref = referenceVolume(s);
  const double rel = std::abs(t.volume - ref) / ref;
  check(rel <= 1e-9, tag + ": signed volume within 1e-9 relative of the reference (" + std::to_string(rel) + ")");
  const ColdPlateDerived d = deriveColdPlate(s);
  check(g.minFeature == d.minFeature, tag + ": minFeature is the derived one");
  const GeneratedColdPlate again = generateColdPlate(s);
  check(again.mesh.positions.size() == p.size() &&
            std::equal(p.begin(), p.end(), again.mesh.positions.begin(),
                       [](float a, float b) { return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b); }),
        tag + ": regeneration is byte-equal");
  check(again.inlet.min == g.inlet.min && again.inlet.max == g.inlet.max &&
            again.outlet.min == g.outlet.min && again.outlet.max == g.outlet.max,
        tag + ": regenerated ports equal");
  std::printf("  %s: %zu triangles, %zu shells, volume %.6f mm3 (ref rel %.1e), mesh fnv1a %016llx\n",
              tag.c_str(), p.size() / 9, t.shells, t.volume * 1e9, rel,
              static_cast<unsigned long long>(fnv1a(p)));
}

struct Invalid {
  std::string name;
  std::function<void(ColdPlateSpec&)> edit;
  ColdPlateSpecErrorKind kind;
  ColdPlateField field;
  std::string mustSay;
};

void acceptance3() {
  std::printf("test 3: geometry, determinism and validation\n");
  const ColdPlateSpec par = defaultColdPlateSpec(ColdPlatePattern::Parallel);
  const ColdPlateSpec ser = defaultColdPlateSpec(ColdPlatePattern::Serpentine);
  geometry(par, "default parallel");
  geometry(ser, "default serpentine");
  ColdPlateSpec odd = ser;
  odd.channelCount = 7;
  odd.inletEnd = ColdPlateInletEnd::XMax;
  odd.firstPass = ColdPlateFirstPass::YMax;
  geometry(odd, "serpentine 7 passes from xMax/yMax");
  ColdPlateSpec offGrid = par;  // dimensions off the 0.5 mm lattice and a non-dyadic fin
  offGrid.lengthX = 0.0813;
  offGrid.widthY = 0.0597;
  offGrid.channelWidth = 0.0037;
  offGrid.finThickness = 0.0021;
  offGrid.heightZ = 0.0103;
  geometry(offGrid, "parallel off the cell lattice");
  ColdPlateSpec offSer = offGrid;
  offSer.pattern = ColdPlatePattern::Serpentine;
  geometry(offSer, "serpentine off the cell lattice");
  for (ColdPlatePattern pattern : {ColdPlatePattern::Parallel, ColdPlatePattern::Serpentine})
    for (int n = 1; n <= 3; ++n)
      geometry(small(pattern, n), std::string(pattern == ColdPlatePattern::Parallel ? "30x20x6 parallel N=" : "30x20x6 serpentine N=") +
                                      std::to_string(n));
  // Short serpentine whose turns at the two ends overlap in x (w > channel length / 2).
  ColdPlateSpec shortTurns = small(ColdPlatePattern::Serpentine, 3);
  shortTurns.lengthX = 0.0175;  // 7.5 mm runs, 4 mm turns: the minimum the turn rule allows
  geometry(shortTurns, "serpentine with overlapping turn spans");

  // Per-environment determinism pins (E18 [F] ruling 8): first pinned on Linux aarch64.
  const std::uint64_t parHash = fnv1a(generateColdPlate(par).mesh.positions);
  const std::uint64_t serHash = fnv1a(generateColdPlate(ser).mesh.positions);
  const std::uint64_t jsonHash = fnv1a(writeColdPlateSpec(ser).dump());
  check(parHash == 0x9185c86dbbd8a497ULL, "default parallel mesh hash pin (" + std::to_string(parHash) + ")");
  check(serHash == 0x9a7c695c91249a5bULL, "default serpentine mesh hash pin (" + std::to_string(serHash) + ")");
  check(jsonHash == 0x6c80a094b4855557ULL, "default serpentine JSON hash pin (" + std::to_string(jsonHash) + ")");

  // Validation: each invalid spec names its error, its field and what to change; empty mesh.
  const std::vector<Invalid> invalid{
      {"non-finite length", [](ColdPlateSpec& s) { s.lengthX = std::nan(""); },
       ColdPlateSpecErrorKind::NotFinite, ColdPlateField::LengthX, "Length is not a number"},
      {"fin 0", [](ColdPlateSpec& s) { s.finThickness = 0; }, ColdPlateSpecErrorKind::WallTooThin,
       ColdPlateField::FinThickness, "at least 0.5 mm"},
      {"cover 0.3 mm", [](ColdPlateSpec& s) { s.coverThickness = 0.3 * kMm; },
       ColdPlateSpecErrorKind::WallTooThin, ColdPlateField::CoverThickness, "Increase the cover thickness to 0.5 mm"},
      {"floor 0.2 mm", [](ColdPlateSpec& s) { s.heightZ = 7.2 * kMm; }, ColdPlateSpecErrorKind::WallTooThin,
       ColdPlateField::HeightZ, "Increase the height to at least 7.5 mm"},
      {"end wall 0.4 mm", [](ColdPlateSpec& s) { s.endWall = 0.4 * kMm; }, ColdPlateSpecErrorKind::WallTooThin,
       ColdPlateField::EndWall, "End wall is 0.4 mm"},
      {"11 channels", [](ColdPlateSpec& s) { s.channelCount = 11; }, ColdPlateSpecErrorKind::TooManyChannels,
       ColdPlateField::ChannelCount, "At most 10 fit"},
      {"width 4 mm", [](ColdPlateSpec& s) { s.widthY = 4 * kMm; s.channelCount = 1; },
       ColdPlateSpecErrorKind::PlateTooNarrow, ColdPlateField::WidthY, "at least 5 mm"},
      {"channels 5 mm long", [](ColdPlateSpec& s) { s.lengthX = 15 * kMm; }, ColdPlateSpecErrorKind::ChannelTooShort,
       ColdPlateField::LengthX, "at least 16 mm"},
      {"0 channels", [](ColdPlateSpec& s) { s.channelCount = 0; }, ColdPlateSpecErrorKind::NoChannels,
       ColdPlateField::ChannelCount, "at least 1 channel"},
      {"channel width 0.4 mm", [](ColdPlateSpec& s) { s.channelWidth = 0.4 * kMm; },
       ColdPlateSpecErrorKind::ChannelTooSmall, ColdPlateField::ChannelWidth, "Widen the channels to 0.5 mm"},
      {"length 1.2 m", [](ColdPlateSpec& s) { s.lengthX = 1.2; }, ColdPlateSpecErrorKind::TooLarge,
       ColdPlateField::LengthX, "up to 1000 mm"},
      {"port diameter 0", [](ColdPlateSpec& s) { s.portDiameter = 0; }, ColdPlateSpecErrorKind::BadPortDiameter,
       ColdPlateField::PortDiameter, "above 0 mm"},
      {"version 2", [](ColdPlateSpec& s) { s.version = 2; }, ColdPlateSpecErrorKind::UnsupportedVersion,
       ColdPlateField::Version, "reads version 1"},
      {"serpentine turn into the band", [](ColdPlateSpec& s) {
         s.pattern = ColdPlatePattern::Serpentine; s.lengthX = 16.2 * kMm; },
       ColdPlateSpecErrorKind::TurnTooClose, ColdPlateField::LengthX, "at least 16.5 mm"},
  };
  for (const Invalid& c : invalid) {
    ColdPlateSpec s = par;
    c.edit(s);
    const auto e = validateColdPlateSpec(s);
    const GeneratedColdPlate g = generateColdPlate(s);
    check(e.has_value(), c.name + ": invalid");
    check(!g.ok() && g.mesh.positions.empty(), c.name + ": no mesh");
    if (!e || !g.error) continue;
    check(e->kind == c.kind, c.name + ": named error kind");
    check(e->field == c.field, c.name + ": error under the right field");
    check(g.error->message == e->message, c.name + ": generate reports validate's error");
    check(e->message.find(c.mustSay) != std::string::npos,
          c.name + ": message says \"" + c.mustSay + "\" (got \"" + e->message + "\")");
    std::printf("  %s -> %s\n", c.name.c_str(), e->message.c_str());
  }
  // A length that breaks a limit reads on the failing side of the printed limit, never with an
  // exponent (the 2A.1 review: %.4g printed 0.49999999 mm as 0.5 and 5e6 m as 5e+09).
  const auto lengthText = [](const std::string& message, const std::string& before) {
    const std::size_t at = message.find(before);
    if (at == std::string::npos) return std::string("<missing>");
    const std::size_t from = at + before.size();
    return message.substr(from, message.find(" mm", from) - from);
  };
  const auto plain = [](const std::string& t) {
    return !t.empty() && t.find_first_not_of("-0123456789.") == std::string::npos;
  };
  struct Printed {
    std::string name;
    std::function<void(ColdPlateSpec&)> edit;
    std::string before;
    std::string expected;
  };
  const std::vector<Printed> printed{
      {"cover just under 0.5 mm", [](ColdPlateSpec& s) { s.coverThickness = 0.49999999 * kMm; },
       "Cover thickness is ", "0.49999999"},
      {"end wall just under 0.5 mm", [](ColdPlateSpec& s) { s.endWall = 0.4999999 * kMm; }, "End wall is ",
       "0.4999999"},
      {"width just under one channel", [](ColdPlateSpec& s) { s.channelCount = 1; s.widthY = 4.99999 * kMm; },
       "Width is ", "4.99999"},
      {"width just under 8 channels", [](ColdPlateSpec& s) { s.widthY = 46.999999 * kMm; },
       "but the plate is ", "46.999999"},
      {"length just over 1 m", [](ColdPlateSpec& s) { s.lengthX = 1.0000001; }, "Length is ", "1000.0001"},
      {"length 5000 km", [](ColdPlateSpec& s) { s.lengthX = 5e6; }, "Length is ", "5000000000"},
      {"length 1e300 m", [](ColdPlateSpec& s) { s.heightZ = 1e300; }, "Height is ",
       "1" + std::string(303, '0')},
      {"channel width 2 nm", [](ColdPlateSpec& s) { s.channelWidth = 2e-9; }, "Channel width is ", "0.000002"},
      {"channel depth 1e-300 m", [](ColdPlateSpec& s) { s.channelDepth = 1e-300; }, "Channel depth is ", "0"},
      {"port diameter -1e-300 m", [](ColdPlateSpec& s) { s.portDiameter = -1e-300; }, "Port diameter is ", "0"},
      {"port diameter -2 mm", [](ColdPlateSpec& s) { s.portDiameter = -2 * kMm; }, "Port diameter is ", "-2"},
  };
  for (const Printed& c : printed) {
    ColdPlateSpec s = par;
    c.edit(s);
    const auto e = validateColdPlateSpec(s);
    check(e.has_value(), c.name + ": invalid");
    if (!e) continue;
    const std::string t = lengthText(e->message, c.before);
    check(t == c.expected, c.name + ": prints " + c.expected + " (got " + t + ")");
    check(plain(t), c.name + ": no exponent");
    std::printf("  %s -> %s\n", c.name.c_str(), t.size() > 40 ? (t.substr(0, 12) + "... (" + std::to_string(t.size()) + " digits)").c_str() : e->message.c_str());
  }
  // A derived limit (the width N channels need, w + 1 mm, a suggested length or height) prints at
  // the value's figure count, so the value still reads on the failing side when four figures of
  // the limit would round toward it (the 2A.1 re-review: "8 channels need 15.62 mm ... but the
  // plate is 15.6226 mm wide"), and the limit as printed passes the rule. `valueBefore` empty: the
  // field is not printed, and `value` is the one entered.
  struct Paired {
    std::string name;
    std::function<void(ColdPlateSpec&)> edit;
    ColdPlateSpecErrorKind kind;
    std::string valueBefore, value, limitBefore, limit;
  };
  const std::vector<Paired> paired{
      {"8 channels of 1.2345 mm in 15.6226 mm",
       [](ColdPlateSpec& s) { s.channelWidth = 1.2345 * kMm; s.finThickness = 0.6781 * kMm; s.widthY = 15.6226 * kMm; },
       ColdPlateSpecErrorKind::TooManyChannels, "but the plate is ", "15.6226", "channels need ", "15.6227"},
      {"one 4.0004 mm channel in 5.0002 mm",
       [](ColdPlateSpec& s) { s.channelCount = 1; s.channelWidth = 4.0004 * kMm; s.widthY = 5.0002 * kMm; },
       ColdPlateSpecErrorKind::PlateTooNarrow, "Width is ", "5.0002", "Widen the plate to at least ", "5.0004"},
      {"2.000006 mm fins in 47.00003 mm",
       [](ColdPlateSpec& s) { s.finThickness = 2.000006 * kMm; s.widthY = 47.00003 * kMm; },
       ColdPlateSpecErrorKind::TooManyChannels, "but the plate is ", "47.00003", "channels need ", "47.000042"},
      {"height 7.4999 mm", [](ColdPlateSpec& s) { s.heightZ = 7.4999 * kMm; }, ColdPlateSpecErrorKind::WallTooThin,
       "(height ", "7.4999", "Increase the height to at least ", "7.5"},
      {"length 15.9999 mm", [](ColdPlateSpec& s) { s.lengthX = 15.9999 * kMm; },
       ColdPlateSpecErrorKind::ChannelTooShort, "(length ", "15.9999", "length to at least ", "16"},
      {"serpentine 4.0004 mm turns in 16.5002 mm",
       [](ColdPlateSpec& s) { s.pattern = ColdPlatePattern::Serpentine; s.channelWidth = 4.0004 * kMm; s.lengthX = 16.5002 * kMm; },
       ColdPlateSpecErrorKind::TurnTooClose, "", "16.5002", "length to at least ", "16.5004"},
  };
  const auto longestDigitRun = [](const std::string& t) {
    std::size_t best = 0, run = 0;
    for (const char ch : t) {
      run = (ch >= '0' && ch <= '9') ? run + 1 : 0;
      best = std::max(best, run);
    }
    return best;
  };
  for (const Paired& c : paired) {
    ColdPlateSpec s = par;
    c.edit(s);
    const auto e = validateColdPlateSpec(s);
    check(e.has_value(), c.name + ": invalid");
    if (!e) continue;
    check(e->kind == c.kind, c.name + ": named error kind");
    const std::string v = c.valueBefore.empty() ? c.value : lengthText(e->message, c.valueBefore);
    const std::string l = lengthText(e->message, c.limitBefore);
    check(v == c.value, c.name + ": value prints " + c.value + " (got " + v + ")");
    check(l == c.limit, c.name + ": limit prints " + c.limit + " (got " + l + ")");
    check(plain(v) && plain(l), c.name + ": no exponent");
    check(std::stod(v) < std::stod(l), c.name + ": value reads below the limit (" + v + " < " + l + ")");
    check(longestDigitRun(e->message) <= 10, c.name + ": no run of more than 10 figures");
    std::printf("  %s -> %s\n", c.name.c_str(), e->message.c_str());
  }
  // A derived length that is zero in decimal prints as 0, not as the binary noise of the
  // subtraction (the 2A.1 round-2 review: height 9 mm less depth 6 mm and cover 3 mm printed the
  // floor as 0.000000000000001 mm, and 10 - 6.9 - 3.1 mm as -0.000000000000001 mm).
  struct ZeroFloor {
    std::string name;
    double height, depth, cover;  // mm
  };
  const std::vector<ZeroFloor> zeroFloor{{"floor 9 - 6 - 3 mm", 9, 6, 3}, {"floor 10 - 6.9 - 3.1 mm", 10, 6.9, 3.1}};
  for (const ZeroFloor& c : zeroFloor) {
    ColdPlateSpec s = par;
    s.heightZ = c.height * kMm;
    s.channelDepth = c.depth * kMm;
    s.coverThickness = c.cover * kMm;
    const auto e = validateColdPlateSpec(s);
    check(e.has_value(), c.name + ": invalid");
    if (!e) continue;
    check(e->kind == ColdPlateSpecErrorKind::WallTooThin && e->field == ColdPlateField::HeightZ,
          c.name + ": the floor rule, under the height");
    check(e->message.find("The floor under the channels is 0 mm") != std::string::npos,
          c.name + ": floor prints 0 (got \"" + e->message + "\")");
    check(longestDigitRun(e->message) <= 10, c.name + ": no run of more than 10 figures");
    std::printf("  %s -> %s\n", c.name.c_str(), e->message.c_str());
  }
  // The channel width in a message whose limit it enters prints at the limit's precision, so the
  // arithmetic adds up (the round-2 review: "one 4 mm channel ... at least 5.0004 mm").
  struct WidthInSum {
    std::string name;
    std::function<void(ColdPlateSpec&)> edit;
    std::string mustSay;
  };
  const std::vector<WidthInSum> widthInSum{
      {"one 4.0004 mm channel in 5.0002 mm",
       [](ColdPlateSpec& s) { s.channelCount = 1; s.channelWidth = 4.0004 * kMm; s.widthY = 5.0002 * kMm; },
       "too narrow for one 4.0004 mm channel"},
      {"serpentine 4.0004 mm turns in 16.5002 mm",
       [](ColdPlateSpec& s) { s.pattern = ColdPlatePattern::Serpentine; s.channelWidth = 4.0004 * kMm; s.lengthX = 16.5002 * kMm; },
       "each 4.0004 mm turn"},
      {"one 4 mm channel in 4 mm", [](ColdPlateSpec& s) { s.widthY = 4 * kMm; s.channelCount = 1; },
       "too narrow for one 4 mm channel"},
  };
  for (const WidthInSum& c : widthInSum) {
    ColdPlateSpec s = par;
    c.edit(s);
    const auto e = validateColdPlateSpec(s);
    check(e.has_value(), c.name + ": invalid");
    if (!e) continue;
    check(e->message.find(c.mustSay) != std::string::npos,
          c.name + ": says \"" + c.mustSay + "\" (got \"" + e->message + "\")");
    check(longestDigitRun(e->message) <= 10, c.name + ": no run of more than 10 figures");
  }
  // Every invalid case above, too, prints its lengths in plain fixed notation.
  for (const Invalid& c : invalid) {
    ColdPlateSpec s = par;
    c.edit(s);
    const auto e = validateColdPlateSpec(s);
    if (!e) continue;
    std::size_t at = 0;
    bool ok = true;
    while ((at = e->message.find(" mm", at)) != std::string::npos) {
      std::size_t from = e->message.rfind(' ', at - 1);
      const std::string t = e->message.substr(from + 1, at - from - 1);
      if (t.find_first_of("0123456789") != std::string::npos) ok = ok && plain(t);
      at += 3;
    }
    check(ok, c.name + ": every length in plain fixed notation");
  }

  // Limits are inclusive: walls of exactly 0.5 mm and channels of exactly 6 mm generate.
  ColdPlateSpec edge = par;
  edge.finThickness = kMinGeneratedWall;
  edge.coverThickness = kMinGeneratedWall;
  edge.endWall = kMinGeneratedWall;
  edge.lengthX = 2 * kMinGeneratedWall + kMinGeneratedChannelLength;
  edge.channelCount = 1;
  edge.widthY = edge.channelWidth + 2 * kMinGeneratedWall;
  check(!validateColdPlateSpec(edge).has_value(), "walls at exactly 0.5 mm and a 6 mm channel are accepted");
  geometry(edge, "minimum walls");
  ColdPlateSpec fit = par;
  fit.channelCount = 10;  // 10 x 4 + 9 x 2 = 58 mm: side walls of 1 mm
  check(!validateColdPlateSpec(fit).has_value(), "10 channels fit 60 mm (the reported maximum)");
  ColdPlateSpec unusedFin = par;
  unusedFin.channelCount = 1;
  unusedFin.finThickness = 0;  // no fin exists with one channel
  check(!validateColdPlateSpec(unusedFin).has_value(), "one channel ignores the fin thickness");

  // Derived readouts of the default plate.
  const ColdPlateDerived d = deriveColdPlate(par);
  check(std::abs(d.pitch - 6 * kMm) < 1e-12 && std::abs(d.floor - 3 * kMm) < 1e-12 &&
            std::abs(d.sideWall - 7 * kMm) < 1e-12 && std::abs(d.channelLength - 70 * kMm) < 1e-12 &&
            std::abs(d.minFeature - 2 * kMm) < 1e-12,
        "default derived: pitch 6, floor 3, side wall 7, length 70, min feature 2 mm");
  ColdPlateSpec thinFin = par;
  thinFin.finThickness = 0.75 * kMm;
  check(!validateColdPlateSpec(thinFin).has_value() && deriveColdPlate(thinFin).minFeature == 0.75 * kMm,
        "a 0.75 mm fin is valid and is the minimum feature (2C's two-cell hint, not an error)");

  // JSON: canonical key order, round trip, unsupported version kept verbatim.
  const std::vector<std::string> order{"kind", "version", "pattern", "lengthX", "widthY", "heightZ",
                                       "channelCount", "channelWidth", "channelDepth", "finThickness",
                                       "coverThickness", "endWall", "portDiameter", "inletEnd", "firstPass"};
  const nlohmann::ordered_json js = writeColdPlateSpec(ser);
  std::vector<std::string> keys;
  for (auto it = js.begin(); it != js.end(); ++it) keys.push_back(it.key());
  check(keys == order, "serpentine block keys in the design-file order");
  keys.clear();
  const nlohmann::ordered_json jp = writeColdPlateSpec(par);
  for (auto it = jp.begin(); it != jp.end(); ++it) keys.push_back(it.key());
  check(keys == std::vector<std::string>(order.begin(), order.end() - 1), "parallel block has no firstPass");
  std::printf("  serpentine block: %s\n", js.dump().c_str());
  for (const ColdPlateSpec& s : {par, ser, odd, offGrid, offSer}) {
    const ColdPlateSpecParse back = parseColdPlateSpec(writeColdPlateSpec(s));
    check(back.spec.has_value() && *back.spec == s && back.verbatim.empty() && back.error.empty(),
          "parse(write(spec)) == spec");
    const ColdPlateSpecParse text = parseColdPlateSpec(nlohmann::ordered_json::parse(writeColdPlateSpec(s).dump()));
    check(text.spec.has_value() && *text.spec == s, "parse(write(spec)) == spec through the dumped text");
  }
  nlohmann::ordered_json v99 = writeColdPlateSpec(ser);
  v99["version"] = 99;
  v99["futureKey"] = nlohmann::ordered_json::array({1, 2.5, "x"});
  const ColdPlateSpecParse p99 = parseColdPlateSpec(v99);
  check(!p99.spec.has_value(), "version 99 gives no spec");
  check(p99.verbatim == v99.dump(), "version 99 keeps the block verbatim");
  check(nlohmann::ordered_json::parse(p99.verbatim).dump() == v99.dump(), "the verbatim text re-reads to the same block");
  check(p99.error.find("version 99") != std::string::npos && p99.error.find("read-only") != std::string::npos,
        "version 99 error names the version and says read-only");
  std::printf("  version 99 -> %s\n", p99.error.c_str());
  nlohmann::ordered_json missing = writeColdPlateSpec(par);
  missing.erase("channelDepth");
  const ColdPlateSpecParse pm = parseColdPlateSpec(missing);
  check(!pm.spec && pm.verbatim == missing.dump() && pm.error.find("channelDepth") != std::string::npos,
        "a missing key gives no spec, keeps the block and names the key");
  nlohmann::ordered_json badEnum = writeColdPlateSpec(ser);
  badEnum["firstPass"] = "middle";
  const ColdPlateSpecParse pe = parseColdPlateSpec(badEnum);
  check(!pe.spec && pe.error.find("firstPass") != std::string::npos, "an unknown firstPass is refused by name");
  nlohmann::ordered_json fractional = writeColdPlateSpec(par);
  fractional["channelCount"] = 8.5;
  check(!parseColdPlateSpec(fractional).spec, "a fractional channelCount is refused");
  nlohmann::ordered_json parWithPass = writeColdPlateSpec(par);
  parWithPass["firstPass"] = "yMax";
  const ColdPlateSpecParse pw = parseColdPlateSpec(parWithPass);
  check(pw.spec && pw.spec->firstPass == ColdPlateFirstPass::YMin, "a parallel block ignores firstPass");
  check(!parseColdPlateSpec(nlohmann::ordered_json::array()).spec, "a non-object block gives no spec");
}

}  // namespace

int main() {
  acceptance1();
  acceptance2();
  acceptance3();
  if (failures) {
    std::fprintf(stderr, "plate::cold_plate_generator: %d check(s) failed\n", failures);
    return 1;
  }
  std::printf("plate::cold_plate_generator: all checks passed\n");
  return 0;
}
