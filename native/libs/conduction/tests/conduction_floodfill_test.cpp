// ============================================================================================
// conduction_floodfill_test.cpp (label cpu) — the component-exclusion byte gate.
//
// floodfill.hpp promises that its PARALLEL fast path produces, bit for bit, the `keep` mask the
// verbatim SERIAL DFS produces — for every input whose Robin addends make the fill's running
// rSum order-inert — and that the choice between them is a pure function of the input.
//
// NON-VACUITY IS THE HARD PART OF THIS GATE, and the first revision failed it: every rig is a
// few thousand cells against kParallelGrain = 1 Mi, so at the DEFAULT grain every fill ran
// single-block, the union-find merge never executed, and the thread-count legs compared three
// identical single-threaded runs. Three things fix that and must not be undone:
//   * componentKeepParallel's `grain` parameter is forwarded to BlockedFor, so passing 1 forces
//     a real multi-block partition onto a small rig. Every equality check below runs at grain 1
//     as well as at the default, and the re-exec children digest the grain-1 fills — so a
//     child's partition actually tracks its width.
//   * the suite PINS its own width (CRYO_HOST_THREADS, defaulted here and set again in the
//     ctest ENVIRONMENT) instead of inheriting the runner's core count, and then ASSERTS the
//     block count it got. On a 1-vCPU runner the old suite went green with the entire merge
//     unexecuted; now it says so.
//   * width 20 puts chunk (384) BELOW nx·ny (768), which is the merge's worst shape — a single
//     cut-crossing edge spans more than one cut. That is asserted, not hoped for.
//
// What is pinned, beyond keep-equality on the workhorse rig:
//   (1) the topology half END TO END: a fast-path problem and a slow-path TWIN of it must agree
//       on n, active[], nbTable[], diag[], b[] and excludedSolidCells — the renumbering and the
//       active set, not just the mask.
//   (2) rSum ORDER really is load-bearing, so the gate is not decoration: one 1x1x8 bar carrying
//       the SAME addend multiset {1, 1e100, -1e100} in two placements is EXCLUDED in one and
//       KEPT in the other.
//   (3) the gate's NaN arm. A NaN-blind gate (`f.h * area < 0.0`) passes every other check in
//       this file, and the divergence is real, so the NaN rig asserts that the two fills
//       ACTUALLY DISAGREE and that the gate is what keeps them apart.
//   (4) the gate's h arm, added after review: a strictly negative h whose product underflows to
//       −0.0 must still be refused. Keying on the product alone admitted it.
//   (5) PRODUCT-not-h keying: a face whose h is a nonzero subnormal but whose h·area is exactly
//       0.0 must EXCLUDE. An `f.h > 0.0` regression at the hot test fails this rig. (The sibling
//       robinHZero path had precisely this bug — see assemble.cpp.)
//   (6) the non-0/1 mask decline, at a MULTI-BLOCK partition and in a shape where block-local
//       seed rank differs from global rank, i.e. where a wrong answer could actually surface.
//   (7) shape corners: all-void, all-solid (one component spanning every block), and scattered
//       single-cell components straddling cuts.
//   (8) an exhaustive serial-vs-parallel sweep over EVERY 12-cell mask of eight shapes, and a
//       randomized multi-block sweep at grain 1 — a permanent property gate.
//   (9) THREAD-COUNT INDEPENDENCE (D-N5): re-exec at CRYO_HOST_THREADS 1/3/20 (the width latches
//       once per process, so this cannot be done in-process), byte-comparing a digest built from
//       grain-1 fills, and cross-comparing ACROSS widths — with the per-child block counts
//       asserted to actually differ, which is what makes the comparison mean anything.
// ============================================================================================
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

#include "assemble.hpp"
#include "cryo/conduction.hpp"
#include "floodfill.hpp"
#include "golden.hpp"
#include "parallel.hpp"

using namespace cryo::conduction;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

constexpr int64_t kNx = 32, kNy = 24, kNz = 10;
constexpr int64_t kTotal = kNx * kNy * kNz;  // 7680
constexpr int64_t kNxny = kNx * kNy;         // 768
constexpr double kDx = 1e-3;
constexpr double kArea = kDx * kDx;

/// The width this suite pins itself to when nothing else has. hostParallelWidth() latches on
/// FIRST CALL, so this must run before anything touches a BlockedFor — including, on the parent
/// side, before the first child is spawned. Pinning it here (rather than only in the ctest
/// ENVIRONMENT) is what stops a 1-vCPU runner from silently reducing every partition below to a
/// single block and taking the whole merge out of the gate while it still reports green.
void pinWidthIfUnset() {
  const char* env = std::getenv("CRYO_HOST_THREADS");
  if (env != nullptr && env[0] != '\0') return;
#ifdef _WIN32
  _putenv_s("CRYO_HOST_THREADS", "4");  // updates the CRT block std::getenv reads
#else
  setenv("CRYO_HOST_THREADS", "4", 1);
#endif
}

int64_t at(int64_t i, int64_t j, int64_t k) { return i + kNx * j + kNxny * k; }

/// Block count and chunk width of the grain-1 partition over the workhorse rig, i.e. what the
/// checks below actually run against. Reported and asserted rather than assumed.
std::size_t grain1Blocks() { return BlockedFor(static_cast<size_t>(kTotal), 1).blocks(); }
int64_t grain1Chunk() {
  BlockedFor p(static_cast<size_t>(kTotal), 1);
  return p.blocks() > 1 ? static_cast<int64_t>(p.begin(1)) : kTotal;
}

/// The workhorse rig: one big coupled body with interior voids, an isolated island that carries
/// NO Robin coupling (excluded — the rSum verdict), a second isolated island that DOES (so more
/// than one component survives), and a serpentine bar that winds through every z layer so at
/// least one component crosses every block of any partition.
ConductionProblem makeRig() {
  ConductionProblem p;
  p.nx = kNx;
  p.ny = kNy;
  p.nz = kNz;
  p.dx = kDx;
  p.k = 390.0;
  std::vector<uint8_t> solid(static_cast<size_t>(kTotal), 1);

  // Interior checkerboard voids on two layers ⇒ the renumbering gets real gaps.
  for (int64_t k : {3, 6})
    for (int64_t j = 2; j < kNy - 2; j += 3)
      for (int64_t i = 2; i < kNx - 2; i += 4) solid[static_cast<size_t>(at(i, j, k))] = 0;

  // Void moat severing a 3x3 column at the -x/-y corner (island A: never coupled ⇒ EXCLUDED).
  for (int64_t j = 0; j <= 3; ++j)
    for (int64_t i = 0; i <= 3; ++i)
      if (i == 3 || j == 3)
        for (int64_t k = 0; k < kNz; ++k) solid[static_cast<size_t>(at(i, j, k))] = 0;

  // Void moat severing a 3x3 column at the +x/-y corner (island B: coupled ⇒ KEPT).
  for (int64_t j = 0; j <= 3; ++j)
    for (int64_t i = kNx - 4; i < kNx; ++i)
      if (i == kNx - 4 || j == 3)
        for (int64_t k = 0; k < kNz; ++k) solid[static_cast<size_t>(at(i, j, k))] = 0;

  // Serpentine: hollow out everything around a winding 1-cell-wide bar on layer 5 so the bar's
  // component threads the whole index range instead of sitting inside one block.
  for (int64_t j = 0; j < kNy; ++j)
    for (int64_t i = 0; i < kNx; ++i) {
      const bool onBar = (j % 4 == 0) || (j % 4 == 1 && (i == 0 || i == kNx - 1));
      if (!onBar) solid[static_cast<size_t>(at(i, j, 5))] = 0;
    }

  // Robin: the top face of the main body (skipping island A's footprint), plus island B's top.
  for (int64_t j = 0; j < kNy; ++j)
    for (int64_t i = 0; i < kNx; ++i) {
      if (i < 3 && j < 3) continue;  // island A stays uncoupled
      const int64_t idx = at(i, j, kNz - 1);
      if (solid[static_cast<size_t>(idx)] == 1) p.robin.push_back({idx, 4200.0, 250.0});
    }
  p.solid = std::make_shared<const std::vector<uint8_t>>(std::move(solid));
  p.neumann.push_back({at(8, 8, 2), 150.0});
  p.neumann.push_back({at(0, 0, 0), 25.0});  // on the excluded island ⇒ excludedPower
  p.tolerance = 1e-8;
  p.maxIterations = 5000;
  return p;
}

/// A bare 1x1x8 bar with a caller-supplied Robin set — the substrate for the order-sensitivity,
/// NaN and underflow rigs. DFS pop order here is ascending cell index.
ConductionProblem makeBar(std::vector<RobinFace> robin) {
  ConductionProblem p;
  p.nx = 1;
  p.ny = 1;
  p.nz = 8;
  p.dx = kDx;
  p.k = 390.0;
  p.solid = std::make_shared<const std::vector<uint8_t>>(static_cast<size_t>(8), uint8_t{1});
  p.robin = std::move(robin);
  p.tolerance = 1e-8;
  p.maxIterations = 5000;
  return p;
}

/// Same addend multiset {1, 1e100, -1e100}, two placements, opposite verdicts:
///   kept=false → 1.0, then 1e100 (absorbs it), then -1e100  ⇒ rSum == 0.0 ⇒ EXCLUDED
///   kept=true  → 1e100, then -1e100 (cancels), then 1.0     ⇒ rSum == 1.0 ⇒ KEPT
/// A boolean "some addend > 0" answers KEPT for both, which is exactly what the gate excludes.
ConductionProblem makeOrderRig(bool kept) {
  const double a = kept ? 1e100 : 1.0;
  const double b = kept ? -1e100 : 1e100;
  const double c = kept ? 1.0 : -1e100;
  return makeBar({{0, a / kArea, 250.0}, {3, b / kArea, 250.0}, {6, c / kArea, 250.0}});
}

/// The NaN arm. Serial: rSum += NaN ⇒ NaN, and NaN > 0 is false ⇒ the whole bar is EXCLUDED.
/// Fast path: the NaN face is not "hot" (NaN > 0 is false) but the 1.0 face IS ⇒ KEPT. The two
/// genuinely disagree, so the gate's NaN rejection is load-bearing, not defensive.
ConductionProblem makeNanRig() {
  const double nan = std::numeric_limits<double>::quiet_NaN();
  return makeBar({{0, nan, 250.0}, {6, 1.0 / kArea, 250.0}});
}

/// PRODUCT keying: h is a nonzero subnormal, but h·area underflows to exactly 0.0, so the only
/// face on this bar contributes a ZERO addend and the component must be EXCLUDED. A gate or hot
/// test keyed on `f.h > 0.0` instead of the product marks it hot and KEEPS it.
ConductionProblem makeProductZeroRig() { return makeBar({{0, 5e-320, 250.0}}); }

/// The class the h conjunct was added for: h is strictly negative but h·area underflows to
/// −0.0, which satisfies `>= 0.0`. Product-only keying admitted this to the fast path, against
/// the documented "any negative h ⇒ serial" invariant.
ConductionProblem makeNegUnderflowRig() {
  return makeBar({{0, -1e-320, 250.0}, {6, 1.0 / kArea, 250.0}});
}

const std::vector<uint8_t>& maskOf(const ConductionProblem& p) { return *p.solid; }

/// What a rig is expected to do to its solid cells — asserted so a rig that quietly stops
/// exercising exclusion (or stops keeping anything) cannot make the equality checks vacuous.
enum class Verdict { Partial, NoneKept, AllKept };

/// Run both fills over `p` and require byte equality at the default grain AND at grain 1 (the
/// forced multi-block partition).
void checkFillsAgree(const ConductionProblem& p, const std::string& what,
                     Verdict expect = Verdict::Partial) {
  const double area = p.dx * p.dx;
  check(robinExclusionOrderInert(p.robin, area), what + ": rig is order-inert (fast path eligible)");
  std::vector<uint8_t> ser, parDefault, parGrain1;
  componentKeepSerial(p.nx, p.ny, p.nz, maskOf(p), p.robin, area, ser);
  const bool okD = componentKeepParallel(p.nx, p.ny, p.nz, maskOf(p), p.robin, area, parDefault);
  const bool ok1 = componentKeepParallel(p.nx, p.ny, p.nz, maskOf(p), p.robin, area, parGrain1, 1);
  check(okD && ok1, what + ": parallel fill accepted the 0/1 mask");
  check(ser == parDefault, what + ": keep bits equal (default grain)");
  check(ser == parGrain1, what + ": keep bits equal (grain 1 ⇒ multi-block partition)");
  int64_t kept = 0, solidCells = 0;
  for (size_t i = 0; i < ser.size(); i++) {
    kept += ser[i];
    solidCells += maskOf(p)[i] != 0 ? 1 : 0;
  }
  const std::string counts =
      " (kept " + std::to_string(kept) + " of " + std::to_string(solidCells) + " solid)";
  if (expect == Verdict::Partial)
    check(kept > 0 && kept < solidCells, what + ": rig keeps some and excludes some" + counts);
  else if (expect == Verdict::NoneKept)
    check(kept == 0, what + ": rig excludes every solid cell" + counts);
  else
    check(kept == solidCells && solidCells > 0, what + ": rig keeps every solid cell" + counts);
}

/// Serial-vs-parallel equality on a raw mask (no ConductionProblem), used by the sweeps.
bool fillsAgreeOn(int64_t nx, int64_t ny, int64_t nz, const std::vector<uint8_t>& solid,
                  const std::vector<RobinFace>& robin, std::size_t grain) {
  std::vector<uint8_t> ser, par;
  componentKeepSerial(nx, ny, nz, solid, robin, kArea, ser);
  if (!componentKeepParallel(nx, ny, nz, solid, robin, kArea, par, grain)) return false;
  return ser == par;
}

bool bitsEqual(const std::vector<double>& a, const std::vector<double>& b) {
  if (a.size() != b.size()) return false;
  return a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(double)) == 0;
}

// ---- digest (thread-count independence) ------------------------------------------------------
std::ofstream* g_out = nullptr;
void put(const void* p, size_t n) {
  g_out->write(static_cast<const char*>(p), static_cast<std::streamsize>(n));
}
void putI(int64_t v) { put(&v, sizeof v); }
template <class T>
void putV(const std::vector<T>& v) {
  putI(static_cast<int64_t>(v.size()));
  if (!v.empty()) put(v.data(), v.size() * sizeof(T));
}

/// Digest one problem: the serial verdict, the dispatcher's verdict (what production computes),
/// the FORCED grain-1 parallel verdict — the leg whose internal partition varies with the
/// child's width, and therefore the leg that makes the cross-width comparison mean something —
/// and the full assembled system.
void digestProblem(const ConductionProblem& p) {
  const double area = p.dx * p.dx;
  std::vector<uint8_t> ser, viaDispatch, par;
  componentKeepSerial(p.nx, p.ny, p.nz, maskOf(p), p.robin, area, ser);
  putV(ser);
  componentKeep(p.nx, p.ny, p.nz, maskOf(p), p.robin, area, viaDispatch);
  putV(viaDispatch);
  const bool ok = componentKeepParallel(p.nx, p.ny, p.nz, maskOf(p), p.robin, area, par, 1);
  putI(ok ? 1 : 0);
  if (ok) putV(par);  // a DECLINE leaves `par` unspecified — digest the verdict, not the buffer

  const AssembledSystem A = assemble(p);
  const int64_t hdr[3] = {A.earlyOut ? 1 : 0, A.n, A.excludedSolidCells};
  put(hdr, sizeof hdr);
  put(&A.excludedPower, sizeof A.excludedPower);
  putV(A.diag);
  putV(A.b);
  putV(A.x0);
  putV(*A.active);
  if (A.nbTable) putV(*A.nbTable);
}

/// Child: record the partition shape it actually got (side-channel, NOT part of the compared
/// digest — the block count is SUPPOSED to differ across widths), then write the digest.
int runChild(const char* outPath) {
  {
    std::ofstream meta(std::string(outPath) + ".meta");
    if (!meta) return 1;
    meta << "width=" << hostParallelWidth() << " blocks=" << grain1Blocks()
         << " chunk=" << grain1Chunk() << "\n";
  }
  std::ofstream f(outPath, std::ios::binary);
  if (!f) {
    std::fprintf(stderr, "child: cannot open %s\n", outPath);
    return 1;
  }
  g_out = &f;
  digestProblem(makeRig());
  digestProblem(makeOrderRig(false));
  digestProblem(makeOrderRig(true));
  digestProblem(makeNanRig());
  digestProblem(makeProductZeroRig());
  digestProblem(makeNegUnderflowRig());
  {
    ConductionProblem p = makeRig();
    p.robin.push_back({at(0, 0, 0), -1e-300, 250.0});  // slow-path twin
    digestProblem(p);
  }
  {
    ConductionProblem p = makeRig();  // non-0/1 mask ⇒ the parallel fill must decline
    std::vector<uint8_t> m = maskOf(p);
    m[static_cast<size_t>(at(9, 9, 4))] = 2;
    p.solid = std::make_shared<const std::vector<uint8_t>>(std::move(m));
    digestProblem(p);
  }
  const bool ok = f.good();
  f.close();
  return ok ? 0 : 1;
}

/// Re-execute this binary with CRYO_HOST_THREADS = `width` and CRYO_FF_CHILD = outPath.
/// Returns the child exit code (-1 = spawn failure).
///
/// This mutates the PARENT's environment to hand the values down, then RESTORES it. Restoring is
/// not cosmetic: without it the parent leaves a CRYO_HOST_THREADS behind that a later spawn (or
/// a later reader) would inherit. It is safe for the parent's own width because
/// pinWidthIfUnset() + the first BlockedFor have already latched hostParallelWidth() before any
/// spawn happens — main() calls it explicitly for exactly that reason, so this stays correct if
/// the checks above are ever reordered.
int spawnChild(const char* exePath, const std::string& outPath, const char* width,
               const char* restoreThreads) {
#ifdef _WIN32
  std::string cmd = std::string("\"") + exePath + "\"";
  std::vector<char> cmdBuf(cmd.begin(), cmd.end());
  cmdBuf.push_back('\0');
  SetEnvironmentVariableA("CRYO_FF_CHILD", outPath.c_str());
  SetEnvironmentVariableA("CRYO_HOST_THREADS", width);
  STARTUPINFOA si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  const BOOL spawned = CreateProcessA(exePath, cmdBuf.data(), nullptr, nullptr, FALSE, 0, nullptr,
                                      nullptr, &si, &pi);
  DWORD code = 1;
  if (spawned) {
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
  }
  SetEnvironmentVariableA("CRYO_FF_CHILD", nullptr);
  SetEnvironmentVariableA("CRYO_HOST_THREADS", restoreThreads);  // nullptr ⇒ unset
  return spawned ? static_cast<int>(code) : -1;
#else
  setenv("CRYO_FF_CHILD", outPath.c_str(), 1);
  setenv("CRYO_HOST_THREADS", width, 1);
  const std::string cmd = std::string("\"") + exePath + "\"";
  const int rc = std::system(cmd.c_str());
  unsetenv("CRYO_FF_CHILD");
  if (restoreThreads != nullptr)
    setenv("CRYO_HOST_THREADS", restoreThreads, 1);
  else
    unsetenv("CRYO_HOST_THREADS");
  // POSIX std::system returns a WAIT STATUS, not an exit code: 0 still means "exited 0", which
  // is all this caller tests, but do not read a nonzero value as an exit code.
  return rc;
#endif
}

std::string ownExePath(const char* argv0) {
#ifdef _WIN32
  char buf[MAX_PATH];
  const DWORD len = GetModuleFileNameA(nullptr, buf, MAX_PATH);
  if (len > 0 && len < MAX_PATH) return std::string(buf, len);
#endif
  return argv0 ? std::string(argv0) : std::string();
}

std::vector<char> readAll(const std::string& path) {
  std::ifstream f(path, std::ios::binary | std::ios::ate);
  if (!f.is_open()) return {};
  const std::streamsize n = f.tellg();
  f.seekg(0);
  std::vector<char> buf(static_cast<size_t>(n));
  f.read(buf.data(), n);
  return buf;
}

std::string readText(const std::string& path) {
  std::ifstream f(path);
  if (!f.is_open()) return {};
  std::string s;
  std::getline(f, s);
  return s;
}

}  // namespace

int main(int argc, char** argv) {
  (void)argc;
  pinWidthIfUnset();  // MUST precede every BlockedFor and every spawn — see the doc comment
  if (const char* childOut = std::getenv("CRYO_FF_CHILD"); childOut && childOut[0])
    return runChild(childOut);

  const unsigned width = hostParallelWidth();  // latch it here, explicitly, in the parent
  const std::size_t blocks = grain1Blocks();
  const int64_t chunk = grain1Chunk();
  std::printf("[floodfill] parent width=%u grain1 blocks=%zu chunk=%lld (nx*ny=%lld)\n", width,
              blocks, static_cast<long long>(chunk), static_cast<long long>(kNxny));
  // THE assertion that stops this whole file from being decorative.
  check(blocks > 1,
        "grain-1 partition is genuinely MULTI-BLOCK (blocks=" + std::to_string(blocks) +
            ", width=" + std::to_string(width) + ") — the union-find merge is reachable",
        "a single block means every check below ran the merge zero times");

  const ConductionProblem rig = makeRig();

  // (1) keep equality across fills, at both partitions.
  checkFillsAgree(rig, "void/multi-component rig");
  {
    ConductionProblem p = rig;
    for (auto& f : p.robin) f.h = 0.0;  // every component excluded
    checkFillsAgree(p, "all-h-zero (all excluded)", Verdict::NoneKept);
  }
  {
    ConductionProblem p = rig;
    p.robin[5].h = 5e-320;  // h·area underflows to exactly 0.0
    checkFillsAgree(p, "subnormal h (product underflows)");
  }
  {
    ConductionProblem p = rig;
    p.robin[6].h = -0.0;  // admitted by the gate: −0.0 >= 0.0, and it can never be "> 0"
    checkFillsAgree(p, "negative-zero h");
  }

  // (2) topology half end to end: fast-path problem vs a slow-path TWIN.
  {
    ConductionProblem slow = rig;
    // A tiny negative h on the ALREADY-EXCLUDED island: it makes the input order-sensitive (so
    // componentKeep must take the serial fill) without moving any verdict — the island's rSum
    // goes from 0.0 to −1e-306, and neither is > 0.
    slow.robin.push_back({at(0, 0, 0), -1e-300, 250.0});
    check(robinExclusionOrderInert(rig.robin, kArea), "base rig takes the FAST path");
    check(!robinExclusionOrderInert(slow.robin, kArea), "twin takes the SLOW path");

    const AssembledSystem fast = assemble(rig);
    const AssembledSystem serial = assemble(slow);
    check(!fast.earlyOut && !serial.earlyOut, "both assemble to a real system");
    check(fast.n == serial.n, "n agrees across fills (renumbering)");
    check(fast.excludedSolidCells == serial.excludedSolidCells, "excludedSolidCells agrees");
    check(fast.active && serial.active && *fast.active == *serial.active,
          "active[] agrees byte for byte (renumbering + active set)");
    check(fast.nbTable && serial.nbTable && *fast.nbTable == *serial.nbTable,
          "nbTable[] agrees byte for byte");
    check(bitsEqual(fast.diag, serial.diag), "diag[] agrees (degree half unmoved)");
    check(bitsEqual(fast.b, serial.b), "b[] agrees");
    check(fast.excludedSolidCells > 0, "rig really does exclude solid cells");
  }

  // (3) the gate is load-bearing: same addend multiset, opposite verdicts, decided by pop order.
  {
    const AssembledSystem excluded = assemble(makeOrderRig(false));
    const AssembledSystem kept = assemble(makeOrderRig(true));
    check(excluded.earlyOut && excluded.solution.excludedSolidCells == 8,
          "order-sensitive rig A: rSum cancels to 0.0 ⇒ component EXCLUDED");
    check(!kept.earlyOut && kept.n == 8,
          "order-sensitive rig B: same addends, cancelling first ⇒ component KEPT");
    check(!robinExclusionOrderInert(makeOrderRig(false).robin, kArea) &&
              !robinExclusionOrderInert(makeOrderRig(true).robin, kArea),
          "both order-sensitive rigs are refused the fast path");
  }

  // (4) the NaN arm. Asserted by DIVERGENCE: a NaN-blind gate (`f.h * area < 0.0`) would let this
  // rig onto the fast path and change its answer, so the two fills must be shown to disagree and
  // the gate must be shown to be what keeps them apart.
  {
    const ConductionProblem p = makeNanRig();
    check(!robinExclusionOrderInert(p.robin, kArea), "NaN h is refused the fast path");
    std::vector<uint8_t> ser, par, viaDispatch;
    componentKeepSerial(p.nx, p.ny, p.nz, maskOf(p), p.robin, kArea, ser);
    const bool ok = componentKeepParallel(p.nx, p.ny, p.nz, maskOf(p), p.robin, kArea, par, 1);
    componentKeep(p.nx, p.ny, p.nz, maskOf(p), p.robin, kArea, viaDispatch);
    int64_t serKept = 0, parKept = 0;
    for (uint8_t v : ser) serKept += v;
    for (uint8_t v : par) parKept += v;
    check(ok && serKept == 0 && parKept == 8,
          "NaN rig: the two fills genuinely DISAGREE (serial excludes all 8, parallel keeps all "
          "8) — kept " + std::to_string(serKept) + " vs " + std::to_string(parKept));
    check(viaDispatch == ser, "componentKeep takes the serial answer on the NaN rig");
    check(assemble(p).earlyOut, "NaN rig assembles to the all-excluded early-out");
  }

  // (5) PRODUCT-not-h keying, both directions.
  {
    const ConductionProblem p = makeProductZeroRig();
    check(robinExclusionOrderInert(p.robin, kArea), "subnormal-product rig stays on the fast path");
    checkFillsAgree(p, "product underflows to 0.0 (only face)", Verdict::NoneKept);
    check(assemble(p).earlyOut,
          "h = 5e-320 contributes a ZERO addend ⇒ EXCLUDED (an `f.h > 0.0` hot test fails here)");
  }
  {
    // The class the h conjunct was added for (review finding).
    const ConductionProblem p = makeNegUnderflowRig();
    check(!(-1e-320 >= 0.0) && (-1e-320 * kArea >= 0.0),
          "rig premise: h is strictly negative but h·area underflows to −0.0");
    check(!robinExclusionOrderInert(p.robin, kArea),
          "strictly negative h whose product underflows is REFUSED the fast path "
          "(product-only keying admitted it)");
    std::vector<uint8_t> ser, viaDispatch;
    componentKeepSerial(p.nx, p.ny, p.nz, maskOf(p), p.robin, kArea, ser);
    componentKeep(p.nx, p.ny, p.nz, maskOf(p), p.robin, kArea, viaDispatch);
    check(viaDispatch == ser, "componentKeep takes the serial answer on the negative-underflow rig");
  }

  // (6) non-0/1 decline at a MULTI-BLOCK partition, in a divergence-shaped position: the planted
  // byte sits well inside a later block, so its block-local seed rank differs from its global
  // rank and a wrong answer would actually be observable.
  {
    ConductionProblem p = rig;
    std::vector<uint8_t> m = maskOf(rig);
    const int64_t plant = chunk * 3 + 17;  // inside block 3, not at its edge
    check(plant + 1 < kTotal && plant > chunk, "planted index really is in a later block");
    m[static_cast<size_t>(plant)] = 2;
    m[static_cast<size_t>(plant + 1)] = 1;  // solid-1 neighbour adjacent
    p.solid = std::make_shared<const std::vector<uint8_t>>(std::move(m));
    std::vector<uint8_t> par, ser, viaDispatch;
    check(!componentKeepParallel(p.nx, p.ny, p.nz, maskOf(p), p.robin, kArea, par, 1),
          "parallel fill declines a non-0/1 mask byte at a multi-block partition");
    check(!componentKeepParallel(p.nx, p.ny, p.nz, maskOf(p), p.robin, kArea, par),
          "…and at the default partition");
    componentKeepSerial(p.nx, p.ny, p.nz, maskOf(p), p.robin, kArea, ser);
    componentKeep(p.nx, p.ny, p.nz, maskOf(p), p.robin, kArea, viaDispatch);
    check(ser == viaDispatch, "componentKeep falls back to the serial verdict on a non-0/1 mask");
  }

  // (7) shape corners.
  {
    ConductionProblem p = rig;
    p.solid = std::make_shared<const std::vector<uint8_t>>(static_cast<size_t>(kTotal), uint8_t{0});
    checkFillsAgree(p, "all-void mask", Verdict::NoneKept);
  }
  {
    ConductionProblem p = rig;  // one component spanning EVERY block of the partition
    p.solid = std::make_shared<const std::vector<uint8_t>>(static_cast<size_t>(kTotal), uint8_t{1});
    checkFillsAgree(p, "all-solid mask (single component across all blocks)", Verdict::AllKept);
  }
  {
    // Scattered isolated single-cell components: cells 5 apart are never 6-neighbours here, so
    // every solid cell is its own component and many land astride a cut. Half carry coupling.
    ConductionProblem p = rig;
    std::vector<uint8_t> m(static_cast<size_t>(kTotal), 0);
    std::vector<RobinFace> robin;
    for (int64_t idx = 0; idx < kTotal; idx += 5) {
      m[static_cast<size_t>(idx)] = 1;
      if ((idx / 5) % 2 == 0) robin.push_back({idx, 4200.0, 250.0});
    }
    p.solid = std::make_shared<const std::vector<uint8_t>>(std::move(m));
    p.robin = std::move(robin);
    checkFillsAgree(p, "scattered single-cell components straddling cuts");
  }

  // (8) property sweeps.
  {
    // EXHAUSTIVE over every 12-cell mask of eight shapes (4096 masks each), at the default grain.
    // This is the labeling/OR half: cheap because a 12-cell BlockedFor stays inline (no pool).
    const int64_t shapes[8][3] = {{4, 3, 1},  {3, 2, 2},  {2, 2, 3}, {12, 1, 1},
                                  {1, 12, 1}, {1, 1, 12}, {6, 2, 1}, {2, 1, 6}};
    int64_t cases = 0, bad = 0;
    for (const auto& sh : shapes) {
      for (uint32_t bits = 0; bits < 4096u; bits++) {
        std::vector<uint8_t> m(12, 0);
        for (int c = 0; c < 12; c++) m[static_cast<size_t>(c)] = (bits >> c) & 1u ? 1 : 0;
        for (int cfg = 0; cfg < 2; cfg++) {
          std::vector<RobinFace> robin = {{0, 4200.0, 250.0}};
          if (cfg == 1) robin.push_back({7, 3100.0, 250.0});
          cases++;
          if (!fillsAgreeOn(sh[0], sh[1], sh[2], m, robin, kParallelGrain)) bad++;
        }
      }
    }
    check(bad == 0, "exhaustive 12-cell sweep: serial == parallel on all " +
                        std::to_string(cases) + " (shape, mask, robin) cases");
  }
  {
    // RANDOMIZED at grain 1, on a shape whose chunk falls below nx*ny at these widths — so these
    // are real multi-block fills exercising the merge, including multi-cut-spanning edges.
    // Deterministic xorshift64: reproducible, and no <random>/rand() anywhere near the solver.
    const int64_t rx = 16, ry = 16, rz = 3, rtot = rx * ry * rz;  // 768, nx*ny = 256
    uint64_t s = 0x9E3779B97F4A7C15ull;
    auto next = [&s]() {
      s ^= s << 13;
      s ^= s >> 7;
      s ^= s << 17;
      return s;
    };
    int64_t bad = 0;
    const int kRigs = 160;
    for (int r = 0; r < kRigs; r++) {
      // Sweep the fill fraction across the percolation threshold, where component structure is
      // richest (many components, long thin ones, frequent cut crossings).
      const uint64_t thresh = 40 + static_cast<uint64_t>(r % 21) * 2;  // 40%..80% solid
      std::vector<uint8_t> m(static_cast<size_t>(rtot), 0);
      std::vector<RobinFace> robin;
      for (int64_t idx = 0; idx < rtot; idx++) {
        if (next() % 100 < thresh) m[static_cast<size_t>(idx)] = 1;
        if (m[static_cast<size_t>(idx)] == 1 && next() % 37 == 0)
          robin.push_back({idx, 4200.0, 250.0});
      }
      if (!fillsAgreeOn(rx, ry, rz, m, robin, 1)) bad++;
    }
    check(bad == 0, "randomized multi-block sweep at grain 1: serial == parallel on all " +
                        std::to_string(kRigs) + " rigs");
  }

  // (9) thread-count independence: re-exec at widths 1, 3, 20 and byte-compare the digests.
  {
    const std::string exe = ownExePath(argv[0]);
    check(!exe.empty(), "own executable path resolvable");
    const char* restore = std::getenv("CRYO_HOST_THREADS");
    const std::string restoreCopy = restore ? std::string(restore) : std::string();
    const char* widths[3] = {"1", "3", "20"};
    std::vector<char> first;
    std::size_t blocksAt[3] = {0, 0, 0};
    for (int i = 0; i < 3; i++) {
      const std::string out = std::string("ff_child_w") + widths[i] + ".bin";
      const int rc =
          spawnChild(exe.c_str(), out, widths[i], restore ? restoreCopy.c_str() : nullptr);
      check(rc == 0, std::string("child at CRYO_HOST_THREADS=") + widths[i] + " succeeded",
            "exit code " + std::to_string(rc));
      if (rc != 0) continue;

      // The child's own report of the partition it ran. This is what proves the legs differ.
      const std::string meta = readText(out + ".meta");
      std::printf("[floodfill] child w=%-2s %s\n", widths[i], meta.c_str());
      check(meta.rfind(std::string("width=") + widths[i] + " ", 0) == 0,
            std::string("child at width ") + widths[i] + " actually latched that width",
            "meta: " + meta);
      const std::size_t bpos = meta.find("blocks=");
      blocksAt[i] = bpos == std::string::npos
                        ? 0
                        : static_cast<std::size_t>(std::atoll(meta.c_str() + bpos + 7));

      std::vector<char> got = readAll(out);
      check(!got.empty(), std::string("digest at width ") + widths[i] + " is non-empty");
      if (i == 0)
        first = std::move(got);
      else
        check(got == first, std::string("digest at width ") + widths[i] +
                                " is byte-identical to width 1 (D-N5)");
      std::remove(out.c_str());
      std::remove((out + ".meta").c_str());
    }
    // Non-vacuity of the comparison itself: the three children must have run DIFFERENT
    // partitions, or "identical digests" says nothing at all.
    check(blocksAt[0] == 1 && blocksAt[1] == 3 && blocksAt[2] == 20,
          "the three children ran genuinely different partitions (blocks 1 / 3 / 20, got " +
              std::to_string(blocksAt[0]) + " / " + std::to_string(blocksAt[1]) + " / " +
              std::to_string(blocksAt[2]) + ")");
    // …and the width-20 child hit the merge's worst shape: chunk below a full nx*ny plane, so a
    // single cut-crossing edge can span more than one cut.
    const int64_t chunk20 = (kTotal + 20 - 1) / 20;
    check(chunk20 < kNxny, "width-20 child runs chunk (" + std::to_string(chunk20) +
                               ") < nx*ny (" + std::to_string(kNxny) +
                               ") — multi-cut-spanning edges are exercised");
  }

  return exitCode();
}
