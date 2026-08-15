// ============================================================================================
// conduction_floodfill_test.cpp (label cpu) — the component-exclusion byte gate.
//
// floodfill.hpp promises that its PARALLEL fast path produces, bit for bit, the `keep` mask the
// verbatim SERIAL DFS produces — for every input whose Robin addends make the fill's running
// rSum order-inert — and that the choice between them is a pure function of the input. This
// suite pins all of it:
//
//   (1) keep equality, serial vs parallel, over rigs with interior voids, several components,
//       an EXCLUDED island and a second KEPT island, and a serpentine component that threads
//       every block. Driven at the default grain AND at grain 1, which forces a real multi-block
//       partition onto a small rig — with chunk < nx·ny, so cuts sever components repeatedly and
//       single edges span more than one cut (the merge's worst shape).
//   (2) the topology half END TO END: a fast-path problem and a slow-path TWIN of it (one extra
//       Robin face with a tiny negative h, planted on the already-excluded island so the verdict
//       cannot move) must agree on n, active[], nbTable[], deg-derived structure and
//       excludedSolidCells — i.e. the renumbering and the active set, not just the mask.
//   (3) rSum ORDER really is load-bearing, so the gate is not decoration: one 1x1x8 bar carrying
//       the SAME addend multiset {1, 1e100, -1e100} in two placements is EXCLUDED in one and
//       KEPT in the other. A boolean "some addend > 0" would answer KEPT for both, so these two
//       rigs pin that such inputs stay on the serial path.
//   (4) the non-0/1-mask decline, and that componentKeep() still answers correctly through it.
//   (5) THREAD-COUNT INDEPENDENCE (D-N5): the suite re-executes itself with CRYO_HOST_THREADS in
//       {1, 3, 20} — hostParallelWidth() latches once per process, so this cannot be done
//       in-process — and byte-compares the full digest (every keep mask + every assembled
//       topology) across the three widths.
// ============================================================================================
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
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

using namespace cryo::conduction;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

constexpr int64_t kNx = 32, kNy = 24, kNz = 10;
constexpr int64_t kTotal = kNx * kNy * kNz;
constexpr int64_t kNxny = kNx * kNy;
constexpr double kDx = 1e-3;
constexpr double kArea = kDx * kDx;

int64_t at(int64_t i, int64_t j, int64_t k) { return i + kNx * j + kNxny * k; }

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

/// The 1x1x8 order-sensitive bar (see the header, item 3). DFS pop order here is ascending cell
/// index, so the placement of the three addends decides the verdict.
ConductionProblem makeOrderRig(bool kept) {
  ConductionProblem p;
  p.nx = 1;
  p.ny = 1;
  p.nz = 8;
  p.dx = kDx;
  p.k = 390.0;
  p.solid = std::make_shared<const std::vector<uint8_t>>(static_cast<size_t>(8), uint8_t{1});
  const double a = kept ? 1e100 : 1.0;
  const double b = kept ? -1e100 : 1e100;
  const double c = kept ? 1.0 : -1e100;
  p.robin = {{0, a / kArea, 250.0}, {3, b / kArea, 250.0}, {6, c / kArea, 250.0}};
  p.tolerance = 1e-8;
  p.maxIterations = 5000;
  return p;
}

const std::vector<uint8_t>& maskOf(const ConductionProblem& p) { return *p.solid; }

/// What a rig is expected to do to its solid cells — asserted so a rig that quietly stops
/// exercising exclusion (or stops keeping anything) cannot make the equality checks vacuous.
enum class Verdict { Partial, NoneKept };

/// Run both fills over `p` and require byte equality, at the default grain and at grain 1 (the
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
  else
    check(kept == 0 && solidCells > 0, what + ": rig excludes every solid cell" + counts);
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
template <class T>
void putV(const std::vector<T>& v) {
  const int64_t n = static_cast<int64_t>(v.size());
  put(&n, sizeof n);
  if (!v.empty()) put(v.data(), v.size() * sizeof(T));
}
void digestProblem(const ConductionProblem& p) {
  const double area = p.dx * p.dx;
  std::vector<uint8_t> keep;
  componentKeep(p.nx, p.ny, p.nz, maskOf(p), p.robin, area, keep);
  putV(keep);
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
int runChild(const char* outPath) {
  std::ofstream f(outPath, std::ios::binary);
  if (!f) {
    std::fprintf(stderr, "child: cannot open %s\n", outPath);
    return 1;
  }
  g_out = &f;
  digestProblem(makeRig());
  digestProblem(makeOrderRig(false));
  digestProblem(makeOrderRig(true));
  {
    ConductionProblem p = makeRig();
    p.robin.push_back({at(0, 0, 0), -1e-300, 250.0});  // slow-path twin
    digestProblem(p);
  }
  const bool ok = f.good();
  f.close();
  return ok ? 0 : 1;
}

// Re-execute this binary with CRYO_HOST_THREADS = `width` and CRYO_FF_CHILD = outPath. Returns
// the child exit code (-1 = spawn failure). CreateProcess on Windows (no cmd.exe quoting
// pitfalls); std::system elsewhere — the gpu_cg_determinism_test idiom.
int spawnChild(const char* exePath, const std::string& outPath, const char* width) {
#ifdef _WIN32
  std::string cmd = std::string("\"") + exePath + "\"";
  std::vector<char> cmdBuf(cmd.begin(), cmd.end());
  cmdBuf.push_back('\0');
  SetEnvironmentVariableA("CRYO_FF_CHILD", outPath.c_str());
  SetEnvironmentVariableA("CRYO_HOST_THREADS", width);
  STARTUPINFOA si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  if (!CreateProcessA(exePath, cmdBuf.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si,
                      &pi)) {
    SetEnvironmentVariableA("CRYO_FF_CHILD", nullptr);
    SetEnvironmentVariableA("CRYO_HOST_THREADS", nullptr);
    return -1;
  }
  WaitForSingleObject(pi.hProcess, INFINITE);
  DWORD code = 1;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  SetEnvironmentVariableA("CRYO_FF_CHILD", nullptr);
  SetEnvironmentVariableA("CRYO_HOST_THREADS", nullptr);
  return static_cast<int>(code);
#else
  setenv("CRYO_FF_CHILD", outPath.c_str(), 1);
  setenv("CRYO_HOST_THREADS", width, 1);
  const std::string cmd = std::string("\"") + exePath + "\"";
  const int rc = std::system(cmd.c_str());
  unsetenv("CRYO_FF_CHILD");
  unsetenv("CRYO_HOST_THREADS");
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

}  // namespace

int main(int argc, char** argv) {
  (void)argc;
  if (const char* childOut = std::getenv("CRYO_FF_CHILD"); childOut && childOut[0])
    return runChild(childOut);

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
    // deg is not exported, but diag = G·deg + ΣhA is, and the twin's only value-side change is
    // the one extra face — which lands on an EXCLUDED cell, so it cannot reach diag either.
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

  // (4) a mask byte outside {0, 1} makes the parallel fill DECLINE, and componentKeep still
  // answers exactly what the serial fill answers.
  {
    ConductionProblem p = rig;
    std::vector<uint8_t> m = maskOf(rig);
    m[static_cast<size_t>(at(9, 9, 4))] = 2;
    p.solid = std::make_shared<const std::vector<uint8_t>>(std::move(m));
    std::vector<uint8_t> par, ser, viaDispatch;
    check(!componentKeepParallel(p.nx, p.ny, p.nz, maskOf(p), p.robin, kArea, par),
          "parallel fill declines a non-0/1 mask byte");
    componentKeepSerial(p.nx, p.ny, p.nz, maskOf(p), p.robin, kArea, ser);
    componentKeep(p.nx, p.ny, p.nz, maskOf(p), p.robin, kArea, viaDispatch);
    check(ser == viaDispatch, "componentKeep falls back to the serial verdict on a non-0/1 mask");
  }

  // (5) thread-count independence: re-exec at widths 1, 3, 20 and byte-compare the digests.
  {
    const std::string exe = ownExePath(argv[0]);
    check(!exe.empty(), "own executable path resolvable");
    const char* widths[3] = {"1", "3", "20"};
    std::vector<char> first;
    for (int i = 0; i < 3; i++) {
      const std::string out = std::string("ff_child_w") + widths[i] + ".bin";
      const int rc = spawnChild(exe.c_str(), out, widths[i]);
      check(rc == 0, std::string("child at CRYO_HOST_THREADS=") + widths[i] + " succeeded",
            "exit code " + std::to_string(rc));
      if (rc != 0) continue;
      std::vector<char> got = readAll(out);
      check(!got.empty(), std::string("digest at width ") + widths[i] + " is non-empty");
      if (i == 0)
        first = std::move(got);
      else
        check(got == first, std::string("digest at width ") + widths[i] +
                                " is byte-identical to width 1 (D-N5)");
    }
  }

  return exitCode();
}
