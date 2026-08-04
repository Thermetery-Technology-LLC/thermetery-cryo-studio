// ============================================================================================
// geodesic_test.cpp (labels cpu;plate) — bit-exact module gate for channelGeodesic vs the
// native-owned module reference fixtures native/tests/fixtures/modules/geodesic/<case>.json.
//
// GATE = BIT-EXACT. For each case: read inputs {nx,ny,nz,dx,cells,inletCells,outletCells,
// faceSolidCell,faceVoidCell}, run channelGeodesic, compare to expected
// {nBins,ds,L,sOfCell,binOfCell,binOfFace,A,Pw,Dh,volume,avgDh,branched}:
//   - sOfCell / A / Pw / Dh / volume / avgDh / ds / L : bitEqualF64 (NaN==NaN, otherwise
//     doubles must be bit-identical).
//   - binOfCell / binOfFace / nBins : exact integers.
//   - branched : exact bool.
// Each case is also run TWICE and every output memcmp'd (determinism).
// ============================================================================================
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include "cryo/plate/channels/geodesic.hpp"
#include "golden.hpp"

using cryo::plate::ChannelBins;
using cryo::plate::ChannelGeodesicInput;
using cryo::plate::channelGeodesic;
using cryo::testing::bitEqualF64;
using cryo::testing::check;
using cryo::testing::exitCode;
using cryo::testing::fail;
using cryo::testing::listModuleCaseIds;
using cryo::testing::loadF64Array;
using cryo::testing::loadI32Array;
using cryo::testing::loadModuleCase;

namespace {

// Wrap a single scalar in a one-element vector so it can go through bitEqualF64 (which gives us
// the NaN==NaN rule + true bit-identity for free).
std::vector<double> one(double v) { return std::vector<double>{v}; }

// Golden typed-array encoding: goldens.ts encodeTypedArrayValue() maps any NON-FINITE value
// (NaN *or ±Infinity*) to JSON `null`, which loadF64Array reconstructs as NaN on both sides.
// sOfCell carries +Infinity for unreachable cells, so we canonicalize non-finite → NaN before
// the bit-exact compare, mirroring exactly what the serializer did to the TS output. Finite
// values pass through with identical bits (still a true bit-exact gate).
std::vector<double> canonTypedArray(const std::vector<double>& v) {
  std::vector<double> out(v.size());
  for (size_t i = 0; i < v.size(); ++i)
    out[i] = std::isfinite(v[i]) ? v[i] : std::numeric_limits<double>::quiet_NaN();
  return out;
}
// Exact integer-array equality (binOfCell / binOfFace are int16 in the port, plain ints in JSON).
bool i16Equal(const std::vector<int16_t>& a, const std::vector<int32_t>& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i)
    if (static_cast<int32_t>(a[i]) != b[i]) return false;
  return true;
}

// memcmp two double vectors (determinism: identical bits, including any NaN payloads).
bool memEqualF64(const std::vector<double>& a, const std::vector<double>& b) {
  return a.size() == b.size() &&
         (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(double)) == 0);
}
bool memEqualI16(const std::vector<int16_t>& a, const std::vector<int16_t>& b) {
  return a.size() == b.size() &&
         (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(int16_t)) == 0);
}

ChannelGeodesicInput readInputs(const nlohmann::json& in) {
  ChannelGeodesicInput inp;
  inp.nx = in.at("nx").get<int64_t>();
  inp.ny = in.at("ny").get<int64_t>();
  inp.nz = in.at("nz").get<int64_t>();
  inp.dx = in.at("dx").get<double>();
  inp.cells = loadI32Array(in.at("cells"));
  inp.inletCells = loadI32Array(in.at("inletCells"));
  inp.outletCells = loadI32Array(in.at("outletCells"));
  inp.faceSolidCell = loadI32Array(in.at("faceSolidCell"));
  inp.faceVoidCell = loadI32Array(in.at("faceVoidCell"));
  return inp;
}

void runCase(const std::string& id) {
  const nlohmann::json fixture = loadModuleCase("geodesic", id);
  const nlohmann::json& in = fixture.at("inputs");
  const nlohmann::json& e = fixture.at("expected");

  const ChannelGeodesicInput inp = readInputs(in);
  const ChannelBins r = channelGeodesic(inp);

  // ---- expected values --------------------------------------------------------------------
  const int64_t nBinsExp = e.at("nBins").get<int64_t>();
  const bool branchedExp = e.at("branched").get<bool>();
  const std::vector<double> sExp = loadF64Array(e.at("sOfCell"));
  const std::vector<int32_t> binCellExp = loadI32Array(e.at("binOfCell"));
  const std::vector<int32_t> binFaceExp = loadI32Array(e.at("binOfFace"));
  const std::vector<double> Aexp = loadF64Array(e.at("A"));
  const std::vector<double> PwExp = loadF64Array(e.at("Pw"));
  const std::vector<double> DhExp = loadF64Array(e.at("Dh"));

  // ---- bit-exact scalar gates -------------------------------------------------------------
  check(r.nBins == nBinsExp, id + ": nBins exact",
        "got " + std::to_string(r.nBins) + " expected " + std::to_string(nBinsExp));
  check(bitEqualF64(one(r.ds), one(e.at("ds").get<double>())), id + ": ds bit-exact");
  check(bitEqualF64(one(r.L), one(e.at("L").get<double>())), id + ": L bit-exact");
  check(bitEqualF64(one(r.volume), one(e.at("volume").get<double>())), id + ": volume bit-exact");
  check(bitEqualF64(one(r.avgDh), one(e.at("avgDh").get<double>())), id + ": avgDh bit-exact");
  check(r.branched == branchedExp, id + ": branched exact");

  // ---- bit-exact array gates --------------------------------------------------------------
  check(bitEqualF64(canonTypedArray(r.sOfCell), sExp), id + ": sOfCell bit-exact");
  check(i16Equal(r.binOfCell, binCellExp), id + ": binOfCell exact");
  check(i16Equal(r.binOfFace, binFaceExp), id + ": binOfFace exact");
  check(bitEqualF64(r.A, Aexp), id + ": A bit-exact");
  check(bitEqualF64(r.Pw, PwExp), id + ": Pw bit-exact");
  check(bitEqualF64(r.Dh, DhExp), id + ": Dh bit-exact");

  // ---- determinism: run again, memcmp every output ----------------------------------------
  const ChannelBins r2 = channelGeodesic(inp);
  bool det = r.nBins == r2.nBins && r.branched == r2.branched &&
             std::memcmp(&r.ds, &r2.ds, sizeof(double)) == 0 &&
             std::memcmp(&r.L, &r2.L, sizeof(double)) == 0 &&
             std::memcmp(&r.volume, &r2.volume, sizeof(double)) == 0 &&
             std::memcmp(&r.avgDh, &r2.avgDh, sizeof(double)) == 0 &&
             memEqualF64(r.sOfCell, r2.sOfCell) && memEqualI16(r.binOfCell, r2.binOfCell) &&
             memEqualI16(r.binOfFace, r2.binOfFace) && memEqualF64(r.A, r2.A) &&
             memEqualF64(r.Pw, r2.Pw) && memEqualF64(r.Dh, r2.Dh);
  check(det, id + ": determinism (identical bits on rerun)");
}

// Wide full-inlet-face slab: heap-growth regression (WP2). A thin cavity (THICK planes in the
// flow direction) fed by a FULL inlet face (WIDE×WIDE cells all seeded at s=0) makes this
// push-on-improve (no decrease-key) Dijkstra accumulate more simultaneous live+stale heap entries
// than the seed-based initial capacity nCells+inletCells (peak ~12300 vs 10000 for THICK=3,
// WIDE=50). A non-growable DistHeap wrote out of bounds here (heap-buffer-overflow UB). Assert the
// solve completes and every cell's geodesic distance is exactly its x-plane offset (i-1)*dx — a
// dropped/OOB push would strand a cell at +∞ or a longer path.
void runOverflowRegression() {
  const int64_t THICK = 3;
  const int64_t WIDE = 50;
  const int64_t nx = THICK + 2;
  const int64_t ny = WIDE + 2;
  const int64_t nz = WIDE + 2;
  const double dx = 1e-3;
  auto lin = [nx, ny](int64_t i, int64_t j, int64_t k) {
    return static_cast<int32_t>(i + nx * (j + ny * k));
  };
  ChannelGeodesicInput inp;
  inp.nx = nx;
  inp.ny = ny;
  inp.nz = nz;
  inp.dx = dx;
  // Void box i∈[1,THICK], j∈[1,WIDE], k∈[1,WIDE], ascending linear index (i fastest).
  for (int64_t k = 1; k <= WIDE; ++k)
    for (int64_t j = 1; j <= WIDE; ++j)
      for (int64_t i = 1; i <= THICK; ++i) {
        inp.cells.push_back(lin(i, j, k));
        if (i == 1) inp.inletCells.push_back(lin(i, j, k));      // full x-min inlet face
        if (i == THICK) inp.outletCells.push_back(lin(i, j, k));  // full x-max outlet face
      }
  // faceSolidCell/faceVoidCell intentionally empty: this case gates distances + no-crash only.

  const ChannelBins r = channelGeodesic(inp);
  bool ok = true;
  for (size_t p = 0; p < inp.cells.size(); ++p) {
    const int64_t i = static_cast<int64_t>(inp.cells[p]) % nx;
    const double expected = static_cast<double>(i - 1) * dx;
    const double s = r.sOfCell[p];
    if (!std::isfinite(s) || std::fabs(s - expected) > 1e-12) {
      ok = false;
      break;
    }
  }
  check(ok, "geodesic overflow-regression: exact (i-1)*dx distances, no dropped pushes");
  check(std::isfinite(r.L) && std::fabs(r.L - static_cast<double>(THICK - 1) * dx) <= 1e-12,
        "geodesic overflow-regression: L spans the cavity");
}

}  // namespace

int main() {
  try {
    const std::vector<std::string> ids = listModuleCaseIds("geodesic");
    check(!ids.empty(), "geodesic: at least one module fixture present");
    for (const std::string& id : ids) runCase(id);
    runOverflowRegression();
    std::printf("[geodesic] ran %zu module case(s) + overflow regression\n", ids.size());
  } catch (const std::exception& ex) {
    fail("geodesic_test threw", ex.what());
  }
  return exitCode();
}
