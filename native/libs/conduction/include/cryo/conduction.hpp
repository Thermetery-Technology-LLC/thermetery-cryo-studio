// ============================================================================================
// cryo/conduction.hpp — public surface of the N1.2 CPU-f64 conduction backend.
//
// This is NOT an [F]-frozen contract header; it is the minimal public API of libs/conduction.
// It mirrors the inputs/outputs of the TS reference `solveConduction` (src/engine/plate/fdm.ts)
// so the native port is a faithful, side-by-side transliteration:
//
//   ConductionProblem  ↔  fdm.ts ConductionProblem
//   ConductionSolution ↔  fdm.ts ConductionSolution
//   solveConduction()  ↔  fdm.ts solveConduction()  (+ an explicit threadCount)
//
// WHAT THE MIRROR COVERS, AND WHAT IT NO LONGER DOES. The SHAPES and the NUMBERS mirror fdm.ts
// field for field — that is the transliteration contract and it still binds. OWNERSHIP does
// not: the big grid-sized inputs below are native-owned `shared_ptr<const vector<...>>` where
// the TS twin passes plain arrays, because a native transient march reuses ONE buffer across
// every step of a march instead of copying ~200 MB per field per step. Divergence of this kind
// needs no exception under the 2026-08-04 open-core/closed-native policy (CLAUDE.md, PLAN-v2
// Amendment 2026-08-04) — native ships performance work on its own roadmap.
//
// FROZEN-AFTER-HANDOFF INVARIANT (the a1a0a9b `AssembledSystem::active/nbTable` idiom, now on
// the input side). A buffer handed to one of the shared fields below is IMMUTABLE from that
// moment on: `shared_ptr<const std::vector<...>>` enforces it through the pointer, and callers
// must not retain a mutable alias to the same storage and write through it. Production code
// therefore builds these fields through the rvalue-consuming `freezeMask`/`freezeField` helpers
// below, which leave the caller nothing to write through. This is what lets an arbitrary number
// of problems, solves, and AssemblyCache snapshots alias the same bytes with no defensive copy
// and no ordering hazard.
//
// Everything is f64 internally (double). The solver is a matrix-free preconditioned CG on a
// 7-point finite-volume stencil over a uniform voxel grid (uniform material k, uniform dx).
// The CPU engine is Jacobi-preconditioned (matching fdm.ts, the tolerance-compared
// reference); the GPU engine defaults to a geometric-multigrid V-cycle preconditioner that
// engages only above a compiled unknown-count floor, falling back to the Chebyshev–Jacobi
// polynomial below it (CG_KERNELS.md multigrid + Chebyshev sections; CRYO_GPU_PRECOND latches
// the mode at construction). All of this is GPU-internal: the cross-backend contract is the
// tolerance band, never an iterate-by-iterate match.
//
// Determinism (D-N5): the result is a pure function of the ConductionProblem — it is
// byte-identical regardless of `threadCount`. `threadCount` steers ONLY how the parallel-for
// work is distributed; it is never read inside the solver math. See src/cg_cpu.cpp for the
// fixed-block reduction model that guarantees this.
// ============================================================================================
#pragma once

#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace cryo::conduction {
namespace adaptive { class DiffusionExecutionBackend; }

// --------------------------------------------------------------------------------------------
// Boundary conditions (mirror fdm.ts RobinFace / NeumannSource)
// --------------------------------------------------------------------------------------------

/// One convective (Robin) face on a solid cell. Area is implicitly dx² (uniform grid).
struct RobinFace {
  int64_t cell{0};  ///< Linear cell index i + nx*(j + ny*k) of the owning solid cell.
  double h{0.0};    ///< Convection coefficient, W/(m²·K).
  double Tf{0.0};   ///< Fluid temperature, K.
};

/// A Neumann heat source: power INTO a cell, W.
struct NeumannSource {
  int64_t cell{0};
  double Q{0.0};
};

/// E13/P1 (D-E13-4/6): a contact interface on ONE face between two 6-adjacent solid cells — a
/// series thermal resistance R″ (K·mm²/W, the contactResistance unit) added to the conduction
/// across that face: 1/G_f = 1/G_cond + R″·1e-6/dx². Both half-faces (a→b and b→a) receive the
/// identical conductance so the operator stays SPD. Cells that are not 6-adjacent, or whose
/// component is excluded, are ignored.
struct InterfaceFace {
  int64_t a{0};
  int64_t b{0};
  double resistance{0.0};  ///< R″, K·mm²/W.
};

// --------------------------------------------------------------------------------------------
// Freezing a buffer into a shared big field
// --------------------------------------------------------------------------------------------
//
// These are the SANCTIONED way for production code to fill ConductionProblem::solid / initialT /
// prevT. They take an RVALUE and consume it, which is what turns the frozen-after-handoff rule
// above from advice into something the type system helps with: the caller's vector is moved from,
// so no writable alias to the storage survives the call. A producer that must keep its own copy
// says so at the call site — `freezeMask(std::vector<uint8_t>(grid.solid))` — which also makes
// the copy, and its cost, visible in the source instead of hiding inside an assignment.
//
// Calling std::make_shared directly is reserved for TESTS, which legitimately build masks and
// fields in shapes these two signatures do not cover.

/// Freeze a solid mask. The argument is consumed.
inline std::shared_ptr<const std::vector<uint8_t>> freezeMask(std::vector<uint8_t>&& mask) {
  return std::make_shared<const std::vector<uint8_t>>(std::move(mask));
}

/// Freeze a full-grid temperature field (a warm start, or Tⁿ). The argument is consumed.
inline std::shared_ptr<const std::vector<double>> freezeField(std::vector<double>&& field) {
  return std::make_shared<const std::vector<double>>(std::move(field));
}

// --------------------------------------------------------------------------------------------
// Problem (mirror fdm.ts ConductionProblem)
// --------------------------------------------------------------------------------------------

struct ConductionProblem {
  int64_t nx{0};
  int64_t ny{0};
  int64_t nz{0};
  double dx{0.0};  ///< Voxel edge length, m.

  /// 1 = solid, 0 = void; length nx·ny·nz, x-fastest. Shared + frozen after handoff (header
  /// note). NULL is read exactly like an empty mask — the "no solid cells" degenerate input.
  std::shared_ptr<const std::vector<uint8_t>> solid;

  double k{0.0};  ///< Thermal conductivity, W/(m·K) (uniform).
  /// E13/P1 (D-E13-6/7): optional PER-CELL conductivity, W/(m·K), full grid (length nx·ny·nz,
  /// indexed like initialT; void cells ignored). ABSENT (null or empty) ⇒ the uniform `k` and the
  /// scalar-G operator, byte-identical. PRESENT ⇒ the per-face operator: G_f = dx·harmonic(k_a,k_b)
  /// on every active face (equal k reproduces k·dx exactly) and diag = Σ_f G_f. Shared + frozen
  /// after handoff (header note).
  std::shared_ptr<const std::vector<double>> cellK;
  /// E13/P1 (D-E13-4): contact interfaces (series R″ on specific faces). Non-empty ⇒ the per-face
  /// operator (with `cellK` absent every other face still carries exactly k·dx). Empty ⇒ untouched.
  std::vector<InterfaceFace> interfaces;

  std::vector<RobinFace> robin;
  std::vector<NeumannSource> neumann;

  /// Relative residual target, default 1e-6 (matches fdm.ts).
  double tolerance{1e-6};
  /// Max CG iterations, default 5000 (matches fdm.ts).
  int64_t maxIterations{5000};

  /// Optional warm start: full-grid temperature field (non-finite entries ignored). ABSENT ⇒
  /// the constant-field guess (E0 byte-identity). When present MUST have length nx·ny·nz.
  /// Shared + frozen after handoff (header note). ABSENT means NULL **or** a pointer to an
  /// empty vector — the two are exactly equivalent, so a producer that used to hand over a
  /// possibly-empty `std::vector` keeps its behavior verbatim by wrapping it as-is.
  std::shared_ptr<const std::vector<double>> initialT;

  /// E9/α transient primitive (D-E9-3), mirror of fdm.ts `rhoCp?`/`dt?`/`prevT?`: volumetric
  /// heat capacity ρ·cp (J/(m³·K)), backward-Euler step (s), and Tⁿ (full grid, length
  /// nx·ny·nz, indexed like initialT). The lumped-mass term is ACTIVE iff
  /// `rhoCp > 0 && dt > 0 && prevT is present`; when active, assembly adds
  /// `mC = (rhoCp * dx³) / dt` to every active diagonal and `mC · prevT[idx]` to the RHS.
  /// Defaults (0 / 0 / absent) are the absent-equivalents ⇒ the term is SKIPPED entirely and
  /// the result is byte-identical to the steady solver. As for initialT, ABSENT is NULL or a
  /// pointer to an empty vector — `null ⇔ empty` in BOTH directions, which is what preserves
  /// the D-E9-3 absent-equivalents trio through the ownership change. prevT PRECONDITION:
  /// finite on every active cell (a previous solve's T qualifies).
  ///
  /// A transient march is expected to hand the SAME pointer to `initialT` and `prevT` (one
  /// buffer serving both roles); nothing here requires it, and nothing here forbids it.
  double rhoCp{0.0};
  double dt{0.0};
  std::shared_ptr<const std::vector<double>> prevT;
  /// E13/P1 (D-E13-7): optional PER-CELL volumetric heat capacity ρ·cp (J/(m³·K)), full grid.
  /// Consulted only while the mass term is ACTIVE (the rhoCp/dt/prevT trio above still gates it);
  /// then each active cell's mass coefficient is cellRhoCp[idx]·dx³/dt instead of the scalar mC.
  /// ABSENT (null or empty) ⇒ the scalar path, byte-identical.
  std::shared_ptr<const std::vector<double>> cellRhoCp;
};

// --------------------------------------------------------------------------------------------
// Solution (mirror fdm.ts ConductionSolution)
// --------------------------------------------------------------------------------------------

struct ConductionSolution {
  bool ok{false};

  /// Length nx·ny·nz; NaN for void cells and for excluded solid components.
  std::vector<double> T;

  int64_t iterations{0};
  /// Final relative residual ‖r‖/‖b‖.
  double residual{0.0};

  /// Solid cells excluded because their component has no Robin face.
  int64_t excludedSolidCells{0};
  /// Neumann power (W) dropped along with excluded cells.
  double excludedPower{0.0};

  /// Empty when ok; otherwise the failure message (mirrors fdm.ts `error`).
  std::string error;

  /// Per-chunk relative-residual history (one entry per CG iteration that computed a residual,
  /// in order — on the GPU engine that means one entry per CHUNK BOUNDARY, whose spacing
  /// follows the deterministic two-tier schedule since R3: init + boundaries at 10, 20, 30,
  /// 40, 50, 100, 150, … iterations; see src/vk/cg_gpu.hpp). This is the "residual history"
  /// the determinism gate memcmp-compares across thread counts and reruns. Not part of the TS
  /// shape — a native diagnostic surface.
  std::vector<double> residualHistory;
};

// --------------------------------------------------------------------------------------------
// Solver
// --------------------------------------------------------------------------------------------

/// Solve the steady conduction problem with an ephemeral CPU worker pool. `threadCount` controls
/// the parallel-for width only and CANNOT change the result (D-N5). threadCount <= 0 uses
/// CRYO_SOLVER_THREADS when positive, otherwise size-based automatic scheduling. Use a Cpu
/// ConductionBackend for repeated solves such as
/// a transient march; it retains the pool at the effective width between calls.
ConductionSolution solveConduction(const ConductionProblem& problem, int threadCount = 0);

// --------------------------------------------------------------------------------------------
// Backend factory (N1.3 / D-N6)
// --------------------------------------------------------------------------------------------

/// Opaque handle to a device-resident solution field kept alive after a GPU solve (the future
/// N4.4 device-side publish path). Defined in src/vk/cg_gpu.hpp; CPU builds only ever see the
/// forward declaration and a null pointer.
struct GpuFieldHandle;

/// Which engine the caller wants. Gpu DEGRADES to the CPU engine (with a reason string) when
/// no shaderFloat64 Vulkan device is reachable; Cpu is the forced mode the CPU test suites use.
enum class BackendPreference { Gpu, Cpu };

/// Measured state of a running Uniform PCG solve, reported by the backend to its monitor:
/// set-up polls (iteration 0, both residuals NaN) after assembly (CPU, GPU) and after the
/// device arena is ready (GPU); then iteration 0 with residual == initialResidual; then one
/// report per CPU iteration or per GPU chunk boundary (iteration chunk-quantized), each right
/// after the residual is appended to residualHistory and before the convergence test. A
/// monitored GPU solve whose fine chunk exists also reports after each fine sub-chunk inside a
/// coarse chunk: nothing is appended to residualHistory there and no exit test follows (see
/// SolveMonitor).
/// residual/initialResidual are the recursive relative residual the convergence test reads.
struct SolveIteration {
  std::int64_t iteration{0};
  std::int64_t maxIterations{0};
  double initialResidual{std::numeric_limits<double>::quiet_NaN()};
  double residual{std::numeric_limits<double>::quiet_NaN()};
  double tolerance{0.0};
};
/// Report-and-poll hook. Called on the thread that called solve(), never inside a parallel
/// pass; it must not alter solver state. It may stop the solve by throwing SolveCancelled,
/// which solve() propagates: a cancel never causes a CPU fallback and no field is published;
/// fallbackReason() stays as that solve left it (empty, unless the solve had already fallen
/// back to the CPU). Absent => never called and nothing changes. On the GPU a monitored solve
/// also reports between chunk boundaries, where no exit test runs and residualHistory does not
/// grow, so a report can show a residual at or below the tolerance (or an iteration at or past
/// maxIterations) before the solve ends.
using SolveMonitor = std::function<void(const SolveIteration&)>;
/// Thrown to stop a run (by a SolveMonitor or a progress callback; from round 2 also by an
/// engine pass whose cancel predicate is true). Deliberately NOT a std::exception.
struct SolveCancelled {};

/// A conduction solver engine. Both engines consume the SAME assembly (assemble.cpp) and honor
/// the same ConductionProblem/ConductionSolution shapes. Backend objects are caller-owned and
/// must outlive each synchronous solve; portable callers serialize calls to one instance. The
/// CPU backend retains a worker pool between serialized solves, while the GPU backend owns its
/// own device state. GPU specifics (chunk-quantized iteration counts, chunk-boundary
/// residualHistory, honest true-residual report) are documented in src/vk/cg_gpu.hpp.
class ConductionBackend {
 public:
  virtual ~ConductionBackend() = default;

  /// Solve. `threadCount` steers the CPU engine's parallel-for width only (D-N5); its retained
  /// pool is rebuilt only when that effective width changes. The GPU engine ignores it except
  /// on its internal-failure CPU fallback.
  virtual ConductionSolution solve(const ConductionProblem& problem, int threadCount = 0) = 0;

  /// "gpu" or "cpu" — the engine actually running the PCG loop.
  virtual const char* kind() const = 0;

  /// Human-readable engine line for UI/status disclosure — kind() plus the device name on the
  /// GPU engine ("gpu — NVIDIA TITAN RTX") and the degradation note when one applies. The CPU
  /// engine also discloses its effective worker count; the base implementation returns kind().
  virtual std::string describe() const { return kind(); }

  /// Empty when the requested preference was honored; otherwise why the GPU path degraded
  /// (no device, feature absent, allocation failure, ...) — the provenance stamp source.
  virtual const std::string& fallbackReason() const = 0;

  /// GPU backend: the device-resident field of the most recent successful solve (nullptr
  /// before the first solve, and — rarely — nullptr after a successful solve whose field-handle
  /// publish copy failed under device-memory pressure; GpuSolveStats::fieldPublishError then
  /// records why). CPU backend: always nullptr.
  virtual std::shared_ptr<GpuFieldHandle> lastField() const { return nullptr; }
  // Optional owned runtime executor for Adaptive's CSR operator. Keeping this
  // handle in a transient snapshot outlives worker preference/backend changes.
  virtual std::shared_ptr<adaptive::DiffusionExecutionBackend> adaptiveExecution() { return {}; }

  /// E19 no-cap: the host memory the next Uniform solve may use beyond the CPU path's admitted
  /// estimate (nullopt: no budget). Set by the caller of preparePlate before each solve; the GPU
  /// backend checks its arena against it and falls back to the CPU on a miss. Default: ignored.
  virtual void setHostHeadroom(std::optional<std::uint64_t> /*bytes*/) {}
  /// Host bytes held from earlier solves (caches, workspace, arenas). Default: 0.
  virtual std::uint64_t retainedHostBytes() const { return 0; }
  /// Free the state retainedHostBytes() counts; the next solve rebuilds it. Default: nothing.
  virtual void releaseRetained() {}
  /// Install (empty function: clear) the monitor every later solve() on this instance reports
  /// to. Set only between solves, by the thread that runs them. Default: ignored.
  virtual void setSolveMonitor(SolveMonitor /*monitor*/) {}
};

struct ConductionDevice {
  std::string id;   ///< Physical device UUID, 32 lowercase hex digits.
  std::string name; ///< Vulkan driver display name; two boards can share one name.
};

/// Eligible Vulkan compute devices in automatic-selection order. Only an instance is created;
/// no shaders, logical device or graphics context are required. Empty on CPU-only builds.
std::vector<ConductionDevice> listConductionDevices();

/// Build a backend per `preference` (D-N6 degradation ladder):
///   Gpu → attempt the Vulkan context (loader-private dispatch, shaderFloat64 device,
///         committed SPIR-V); safe to create WHILE an app render context is alive;
///         on ANY failure returns the CPU engine with fallbackReason() set. Never throws for
///         missing runtime/device; never crashes.
///   Cpu → the N1.2 deterministic CPU engine, always available (the CPU floor always ships).
/// cpuThreadCount configures the CPU engine's default width, including GPU failure fallback.
/// 0 uses CRYO_SOLVER_THREADS or automatic sizing; a positive solve(..., threadCount) still
/// overrides this default. Auto keeps grids below 16384 active cells serial, then combines a
/// small pool of at most four workers with ceil(activeCells/32768) for wider pools. The wider
/// budget rounds down to powers of two below the CPU cap; the full min(logical CPUs, 32) cap
/// is retained when reached.
/// Empty preferredDeviceId chooses automatically. A specific ID must match an eligible device;
/// otherwise GPU preference returns CPU with a fallback reason identifying the requested ID.
/// These are execution settings, independent of the physical problem and serialized design.
std::unique_ptr<ConductionBackend> makeConductionBackend(BackendPreference preference,
                                                       int cpuThreadCount = 0,
                                                       const std::string& preferredDeviceId = {});

}  // namespace cryo::conduction
