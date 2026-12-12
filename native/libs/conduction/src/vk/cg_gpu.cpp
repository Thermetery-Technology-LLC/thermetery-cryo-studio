// ============================================================================================
// vk/cg_gpu.cpp — chunked GPU preconditioned CG per native/shaders/CG_KERNELS.md. Default
// preconditioner: the geometric-multigrid V-cycle at the frozen kMgNu/kMgAlphaS/kMgNuC/
// kMgAlphaC constants, engaging only above kMgMinCoarseN unknowns; CRYO_GPU_PRECOND latches
// "cheb" (the Chebyshev–Jacobi rollback reference, also what every degenerate/small problem
// records) and "jacobi" (the original A/B reference).
//
// The engine makes ZERO CPU-side decisions inside a chunk (determinism invariant 4): two
// pre-recorded command buffers — a COARSE K = 50-iteration chunk and (R3, 2026-08-15) a FINE
// K = 10-iteration chunk — are recorded once per arena and resubmitted unchanged, chosen per
// boundary by the deterministic two-tier schedule (fine while < 50 iterations executed, coarse
// after; a pure function of executed-iteration count + the CRYO_GPU_CHUNK construction latch,
// never of device data). The only device→host traffic between chunks is the 8-byte SCAL[rr]
// readback that feeds the chunk-boundary convergence test — and, only while a solve monitor is
// installed (E19 run window), the same 8 bytes read after each fine sub-submission of a coarse
// chunk, which go to the monitor alone (no exit test, no residualHistory entry). α/β/rz/pq live
// and die on the device. CRYO_GPU_CHUNK=uniform latches the pre-R3 single-K=50 schedule
// (rollback reference; it records no fine CB, so a monitored solve is not split there).
//
// Sequencing (CG_KERNELS.md "Per-iteration sequencing", incl. the rz-rotation subtlety).
// PRECOND-APPLY is mode-dependent, fixed at recording (see recordPrecondApply):
//   Jacobi     = the fused cg_precond_dot1                                        (1 dispatch)
//   Chebyshev  = cg_cheb_init → (k−1)×cg_cheb_step → cg_cheb_dot1               (k+1 dispatches)
//   Multigrid  = the design §7 V-cycle → cg_cheb_dot1        (c·(2ν+3) + ν_c + 1 dispatches)
// A latched `mg` on a problem too small to coarsen records the Chebyshev sequence verbatim.
//   init : cg_init_residual → PRECOND-APPLY → cg_dot2(mode 1, dstA=0 rz, dstB=5 rr)
//          → cg_scalar(mode 2: SCAL[1] ← SCAL[0], so the first mode-1 β sees rz_init)
//          → cg_update_p (β = 0 from the host SCAL upload ⇒ p = z) → rr copy-out.
//   iter : cg_stencil → cg_dot1_pq → cg_dot2(mode 0, dstA=2 pq) → cg_scalar(mode 0: α)
//          → cg_update_xr → PRECOND-APPLY → cg_dot2(mode 1, dstA=0 rz_new, dstB=5 rr)
//          → cg_scalar(mode 1: β = SCAL[0]/SCAL[1], then SCAL[1] ← SCAL[0]) → cg_update_p.
//   final: cg_true_residual → cg_dot2(mode 0, dstA=5) — the honest ‖b−A·x‖² report — then
//          the full-field X readback.
//
// Dispatch shapes are FIXED (1024×256 grid-stride / 1 workgroup cg_dot2 / 1×1 cg_scalar) and
// never derived from n. No atomics anywhere (the kernels enforce this; the engine adds none).
//
// ‖b‖ is computed HOST-side with the exact fixed-256-block + pairwise-tree reduction shape of
// cg_cpu.cpp, so the chunk-boundary exit formula sqrt(rr)/‖b‖ ≤ tolerance is the CPU engine's
// formula evaluated on the device's rr. See cg_gpu.hpp for the documented chunk quantization.
// ============================================================================================
#include "cg_gpu.hpp"
#include "csr_gpu.hpp"

#include <algorithm>
#include <array>
#include <cctype>   // isspace (mg grammar tokenizer)
#include <cerrno>   // ERANGE (strtoll/strtod range check)
#include <cmath>
#include <cstdio>   // snprintf (precond describe string)
#include <cstdlib>  // getenv (CRYO_GPU_PRECOND latch), strtoll/strtod
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../cg_cpu.hpp"
#include "../parallel.hpp"  // BlockedFor — the deterministic host-pass partition

namespace cryo::conduction {

GpuFieldHandle::~GpuFieldHandle() {
  if (context && x.buffer != VK_NULL_HANDLE) context->destroyBuffer(x);
}

namespace vk {

namespace {

// SCAL slot map (CG_KERNELS.md): [0]=rz [1]=rzOld [2]=pq [3]=alpha [4]=beta [5]=rr [6]=G
// [7]=spare, [8]=cInit, [7+2j]/[8+2j]=c0_j/c1_j (Chebyshev stencil step j = 1..k−1).
constexpr uint32_t kSlotRz = 0;
constexpr uint32_t kSlotPq = 2;
constexpr uint32_t kSlotRr = 5;
// SCAL widened 16 → 48 doubles for the multigrid V-cycle (design §6/§10): [0..7] CG scalars,
// [7..15] the base-7 Chebyshev coefficient RUN (standalone cheb apply, and — repurposed, since
// mg never runs that apply — the V-cycle's shared pre/post SMOOTHER run of degree ν), and
// [16..47] the COARSEST run of degree ν_c at base 16, which needs 2·kMgMaxNuC slots. Both runs
// use the identical addressing rule (pair j at [base+2j, base+2j+1], j = 0 pair = (0, cInit)),
// so one kernel convention serves both. In cheb/jacobi modes slots [16..47] are uploaded (zero)
// and NEVER READ — exactly the #40 precedent for the CHEB buffer under jacobi.
constexpr VkDeviceSize kScalBytes = 48 * sizeof(double);
// cg_cheb_step's top coefficient index is 8 + 2·(k−1); mg_cheb_step_w's is 17 + 2·(ν_c−1). Both
// must fit SCAL for every value the CRYO_GPU_PRECOND grammar admits (nothing else bounds them —
// the shaders read unguarded, robustBufferAccess is not enabled).
static_assert(8 + 2 * (kChebMaxDegree - 1) <= 15, "SCAL[0..15] too small for kChebMaxDegree");
static_assert(16 + 2 * kMgMaxNuC <= 48, "SCAL[48] too small for kMgMaxNuC");
constexpr int kScalDoubles = 48;
// The two coefficient-RUN bases pushed as CgPush::coeffBase (design §10). Base 7 is the
// standalone-cheb region reused by the V-cycle's smoother; base 16 is the coarsest run.
constexpr uint32_t kMgSmootherBase = 7;
constexpr uint32_t kMgCoarsestBase = 16;
// The smoother run's top slot is kMgSmootherBase + 2·(ν−1) + 1 = 6 + 2ν, so a ν beyond
// kMgMaxNu would silently WRITE INTO the coarsest run's region (and be read back as a
// coarsest coefficient) — the two runs share one SCAL buffer and neither kernel bounds-checks.
// This ties the grammar's ν bound to the layout, exactly as the two asserts above tie k and ν_c.
static_assert(kMgSmootherBase + 2 * kMgMaxNu <= kMgCoarsestBase,
              "base-7 smoother run would overlap the base-16 coarsest run");
constexpr VkDeviceSize kRrOffset = kSlotRr * sizeof(double);
constexpr VkDeviceSize kPartBytes = 2 * 1024 * sizeof(double);


// ---- Chebyshev–Jacobi preconditioner rationale (constants live in cg_gpu.hpp) ---------------
// λmax = 2 is the EXACT Gershgorin bound on D⁻¹A (diag ≥ G·deg, all off-diagonals −G) for the
// assembled operator with all Robin h ≥ 0 (no caller emits h < 0): estimation-free, never
// tuned. λmin = λmax/α only tunes efficiency, not correctness — the Chebyshev polynomial is
// positive on all of (0, λmax] for every admitted degree, and on all of (0, ∞) for ODD
// degrees (the shipped k = 3). Even degrees (dev grammar only) cross zero just above
// λmax + λmin, so they rest entirely on the Gershgorin bound holding — see CG_KERNELS.md.
// Frozen 2026-08-13 from the tuning sweep (k ∈ {2,3,4} × α ∈ {8,15,20,30,50} on the coupled
// solve-for benchmarks): k=3/α=30 won at 0.5 mm (25.76 s → 21.06 s wall, CG lane ~1.4×) with
// no 1 mm regression (4.97 s → 4.60 s); k=4/α=20 was within 1%. Sweep table in the PR.

// Fill ONE Chebyshev coefficient RUN at SCAL[base] with the degree-step recurrence over
// [λmax/α, λmax] (design §10's addressing invariant): pair j lives at
// [base+2j] = c0_j, [base+1+2j] = c1_j, with the j = 0 pair pinned to (0.0, cInit = 1/θ) so
// that a carried-x0 first step reads c0 = 0 and the same `coeffBase + 2·dstA` addressing serves
// every step. Stencil steps j = 1..degree−1 carry c0_j = ρ_j·ρ_{j−1}, c1_j = 2ρ_j/δ. Pure f64
// function of (base, degree, α) — identical bits every run, no data dependence.
void fillChebRun(double* scal, uint32_t base, int degree, double alpha) {
  const double lmax = kChebLambdaMax;
  const double lmin = lmax / alpha;
  const double theta = (lmax + lmin) / 2.0;
  const double delta = (lmax - lmin) / 2.0;
  const double sigma1 = theta / delta;
  scal[base] = 0.0;
  scal[base + 1] = 1.0 / theta;
  double rhoPrev = delta / theta;
  for (int j = 1; j <= degree - 1; j++) {
    const double rho = 1.0 / (2.0 * sigma1 - rhoPrev);
    scal[base + 2 * j] = rho * rhoPrev;
    scal[base + 2 * j + 1] = 2.0 * rho / delta;
    rhoPrev = rho;
  }
}

// The base-7 instance: the standalone Chebyshev apply's fixed SCAL[8]=cInit, SCAL[7+2j]/[8+2j]
// layout IS `fillChebRun(scal, 7, ...)` (the extra scal[7] = 0.0 write is byte-neutral — the
// per-solve scalInit zero-fills that slot anyway; it is the j = 0 c0 the runs' rule demands).
void fillChebCoefficients(double* scal, int degree, double alpha) {
  fillChebRun(scal, 7, degree, alpha);
}

// ‖a·b‖ with the CPU engine's fixed reduction shape (cg_cpu.cpp): exactly 256 contiguous
// blocks of ceil(n/256), each summed sequentially in ascending index order, combined by the
// fixed pairwise binary tree. Sequential evaluation — same bits as any CPU thread count.
double dotFixedBlocks(const double* a, const double* b, int64_t n) {
  constexpr int64_t kBlocks = 256;
  std::array<double, kBlocks> part{};
  const int64_t chunk = (n + kBlocks - 1) / kBlocks;
  for (int64_t blk = 0; blk < kBlocks; ++blk) {
    int64_t begin = blk * chunk;
    int64_t end = begin + chunk;
    if (begin > n) begin = n;
    if (end > n) end = n;
    double s = 0.0;
    for (int64_t i = begin; i < end; ++i) s += a[i] * b[i];
    part[static_cast<size_t>(blk)] = s;
  }
  int64_t width = kBlocks;
  while (width > 1) {
    const int64_t half = width / 2;
    for (int64_t i = 0; i < half; i++)
      part[static_cast<size_t>(i)] += part[static_cast<size_t>(i + half)];
    width = half;
  }
  return part[0];
}

// The probe's proven full memory barrier (compute|transfer → compute|transfer, union masks).
void fullBarrier(const CgContext& ctx, VkCommandBuffer cb) {
  VkMemoryBarrier mb{};
  mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
  mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
  mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT |
                     VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
  ctx.fn().vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1,
                       &mb, 0, nullptr, 0, nullptr);
}

// Bind + push + dispatch one kernel (descriptor set is bound once per command buffer).
void dispatchKernel(VkCommandBuffer cb, const CgContext& ctx, CgKernel k, const CgPush& pc,
                    uint32_t groups) {
  ctx.fn().vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, ctx.pipeline(k));
  ctx.fn().vkCmdPushConstants(cb, ctx.pipelineLayout(), VK_SHADER_STAGE_COMPUTE_BIT, 0,
                              sizeof(CgPush), &pc);
  ctx.fn().vkCmdDispatch(cb, groups, 1, 1);
}

// ---- the `mg:` dev grammar (design §8) -------------------------------------------------------
// Latched knobs of the multigrid mode. `levelCap` CAPS the total level count (it never
// overrides the topology floor); `minCoarseN` IS the floor. Both are latched at construction, so
// the achieved level count stays a pure function of (topology, construction-time env).
struct MgGrammar {
  int nu{kMgNu};
  int nuC{kMgNuC};
  int levelCap{kMgMaxLevels};
  double alphaS{kMgAlphaS};
  double alphaC{kMgAlphaC};
  int64_t minCoarseN{kMgMinCoarseN};
};

// strtoll/strtod with FULL consumption (end pointer must reach the terminator) and no leading
// whitespace — "nu= 2", "nu=2x", "nu=" and "nu=1e999" are all malformed, never clamped.
bool parseFullI64(const std::string& s, int64_t& out) {
  if (s.empty() || std::isspace(static_cast<unsigned char>(s[0]))) return false;
  errno = 0;
  char* end = nullptr;
  const long long v = std::strtoll(s.c_str(), &end, 10);
  if (end != s.c_str() + s.size() || errno == ERANGE) return false;
  out = static_cast<int64_t>(v);
  return true;
}
bool parseFullF64(const std::string& s, double& out) {
  if (s.empty() || std::isspace(static_cast<unsigned char>(s[0]))) return false;
  errno = 0;
  char* end = nullptr;
  const double v = std::strtod(s.c_str(), &end);
  if (end != s.c_str() + s.size() || errno == ERANGE || !std::isfinite(v)) return false;
  out = v;
  return true;
}

// Hand-rolled full-consumption tokenizer for "key=value,key=value,…". REJECT POLICY (identical
// to the #40 cheb grammar — never clamp, never partially apply): ANY malformed token, unknown
// key, duplicate key, or out-of-range value rejects the WHOLE string and the caller falls back
// to the compiled default with a loud stderr line. Keys may appear in any order.
bool parseMgGrammar(const std::string& body, MgGrammar& g) {
  if (body.empty()) return false;
  unsigned seen = 0;
  size_t pos = 0;
  for (;;) {
    const size_t comma = body.find(',', pos);
    const std::string tok =
        body.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
    const size_t eq = tok.find('=');
    if (eq == std::string::npos || eq == 0 || eq + 1 == tok.size()) return false;
    const std::string key = tok.substr(0, eq);
    const std::string val = tok.substr(eq + 1);
    int slot = -1;
    if (key == "l") slot = 0;
    else if (key == "nu") slot = 1;
    else if (key == "nuc") slot = 2;
    else if (key == "alphas") slot = 3;
    else if (key == "alphac") slot = 4;
    else if (key == "nmin") slot = 5;
    else return false;                                    // unknown key
    if ((seen & (1u << slot)) != 0) return false;         // duplicate key
    seen |= (1u << slot);
    int64_t iv = 0;
    double dv = 0.0;
    switch (slot) {
      case 0:
        if (!parseFullI64(val, iv) || iv < 1 || iv > kMgMaxLevels) return false;
        g.levelCap = static_cast<int>(iv);
        break;
      case 1:
        if (!parseFullI64(val, iv) || iv < 1 || iv > kMgMaxNu) return false;
        g.nu = static_cast<int>(iv);
        break;
      case 2:
        if (!parseFullI64(val, iv) || iv < 2 || iv > kMgMaxNuC) return false;
        g.nuC = static_cast<int>(iv);
        break;
      case 3:
        if (!parseFullF64(val, dv) || dv < 2.0 || dv > 64.0) return false;
        g.alphaS = dv;
        break;
      case 4:
        if (!parseFullF64(val, dv) || dv < 4.0 || dv > 4096.0) return false;
        g.alphaC = dv;
        break;
      default:
        if (!parseFullI64(val, iv) || iv < 64 || iv > 1000000000) return false;
        g.minCoarseN = iv;
        break;
    }
    if (comma == std::string::npos) return true;
    pos = comma + 1;
  }
}

}  // namespace

// E19 no-cap: the bytes of ensureArena()'s one-shot multigrid topology upload staging (MG_NB,
// MG_MULT, MG_CHILD, MG_INTM, MG_PARENT back to back, each start aligned to 8), for the guard.
// Mirrors the offsets computed at the upload; saturating, so a huge plan cannot wrap.
std::uint64_t mgTopoStagingBytes(std::uint64_t poolN, std::uint64_t parentN) {
  namespace m = cryo::conduction::memory;
  const auto align8 = [](std::uint64_t v) {
    return v > std::numeric_limits<std::uint64_t>::max() - 7 ? v : (v + 7) & ~std::uint64_t{7};
  };
  std::uint64_t off = align8(m::saturatingMul(poolN, 6 * sizeof(int32_t)));   // MG_NB
  off = align8(m::saturatingAdd(off, m::saturatingMul(poolN, 6 * sizeof(double))));  // MG_MULT
  off = align8(m::saturatingAdd(off, m::saturatingMul(poolN, 8 * sizeof(int32_t))));  // MG_CHILD
  off = align8(m::saturatingAdd(off, m::saturatingMul(poolN, sizeof(double))));       // MG_INTM
  return align8(m::saturatingAdd(off, m::saturatingMul(parentN, sizeof(int32_t))));   // MG_PARENT
}

std::unique_ptr<GpuBackend> makeGpuBackend(std::string& reason, const std::string& spvDir,
                                           const std::string& preferredDeviceId) {
  std::shared_ptr<CgContext> ctx = CgContext::create(reason, spvDir, preferredDeviceId);
  if (!ctx) return nullptr;

  std::unique_ptr<GpuBackend> backend(new GpuBackend(std::move(ctx)));

  // Preconditioner latch — read the env EXACTLY ONCE, here, before any recording exists.
  // COMPILED DEFAULT (since 2026-08-14): "mg" at the frozen V-cycle constants. The env
  // overrides: "jacobi" (the original rollback/A-B reference), "cheb" (the #40 Chebyshev path,
  // now the rollback reference and still what every DEGENERATE mg arena records),
  // "cheb:k=K,alpha=A" (the #40 dev grammar, K in [2, kChebMaxDegree], A in [4,64]), "mg"
  // (explicitly the compiled defaults), and "mg:l=…,nu=…,nuc=…,alphas=…,alphac=…,nmin=…" (the
  // design §8 sweep grammar; any key order, no duplicates). getenv is determinism-clean
  // (CRYO_CG_VALIDATE precedent): the iterate sequence is a pure function of inputs + this
  // construction-time latch, which the cross-process determinism gate inherits via the
  // environment.
  bool useCheb = true;
  int degree = kChebDegree;
  double alpha = kChebAlpha;
  bool useMg = true;  // compiled default: the multigrid V-cycle at the frozen constants
  MgGrammar mg{};     // in-class initializers ARE the compiled multigrid defaults
  std::string rejectedEnv;
  if (const char* env = std::getenv("CRYO_GPU_PRECOND")) {
    const std::string mode(env);
    int k = 0;
    double a = 0.0;
    bool accepted = true;
    if (mode.empty()) {
      // Set-but-empty = unset = compiled default. Leave every default in place.
    } else if (mode == "jacobi" || mode == "cheb") {
      useMg = false;
      useCheb = (mode != "jacobi");
    } else if (mode == "mg") {
      useMg = true;
    } else if (mode.compare(0, 3, "mg:") == 0) {
      MgGrammar cand{};  // parse into a COPY: a rejected string applies nothing at all
      accepted = parseMgGrammar(mode.substr(3), cand);
      if (accepted) {
        useMg = true;
        mg = cand;
      }
    } else if (std::sscanf(env, "cheb:k=%d,alpha=%lf", &k, &a) == 2 && k >= 2 &&
               k <= kChebMaxDegree && a >= 4.0 && a <= 64.0) {
      useMg = false;
      useCheb = true;
      degree = k;
      alpha = a;
    } else {
      accepted = false;
    }
    if (!accepted) {
      // A rejected value must be LOUD: the compiled default is now the multigrid V-cycle, so a
      // silently-dropped rollback attempt (CRYO_GPU_PRECOND=JACOBI, a trailing space from a
      // .bat wrapper, an out-of-range sweep point) would run the very preconditioner the
      // operator is trying to switch away from. describe() carries the same disclosure.
      std::fprintf(stderr,
                   "[cryo-gpu] ignoring unrecognized CRYO_GPU_PRECOND='%s' (accepted: jacobi |"
                   " cheb | cheb:k=2..%d,alpha=4..64 | mg |"
                   " mg:l=1..%d,nu=1..%d,nuc=2..%d,alphas=2..64,alphac=4..4096,"
                   "nmin=64..1000000000) — using the compiled default (mg)\n",
                   env, kChebMaxDegree, kMgMaxLevels, kMgMaxNu, kMgMaxNuC);
      rejectedEnv = mode;
      useMg = true;  // nothing partial survives a reject: back to the compiled default
      useCheb = true;
      degree = kChebDegree;
      alpha = kChebAlpha;
      mg = MgGrammar{};
    }
  }
  backend->useCheb_ = useCheb;
  backend->chebDegree_ = degree;
  backend->chebAlpha_ = alpha;
  backend->useMg_ = useMg;
  backend->mgNu_ = mg.nu;
  backend->mgNuC_ = mg.nuC;
  backend->mgAlphaS_ = mg.alphaS;
  backend->mgAlphaC_ = mg.alphaC;
  backend->mgLevelCap_ = mg.levelCap;
  backend->mgMinCoarseN_ = mg.minCoarseN;
  if (useMg) {
    // This string describes the LATCH only and is never mutated afterwards. The ACHIEVED
    // coarse-level count is a fact of the arena, so it rides in GpuSolveStats::mgLevels/
    // mgLevelN, and the c = 0 outcome rides in the separate degenerateNote_ that ensureArena()
    // assigns. NOTE this branch is also taken after a REJECTED env string: the reject path
    // restores the compiled default, which is `mg`, and the "(ignored …)" text below is
    // appended to this same latch string — the two suffixes live in different members and
    // therefore cannot truncate or shadow one another.
    char desc[128];
    std::snprintf(desc, sizeof(desc), "mg l<=%d nu=%d nuc=%d as=%g ac=%g nmin=%lld", mg.levelCap,
                  mg.nu, mg.nuC, mg.alphaS, mg.alphaC, static_cast<long long>(mg.minCoarseN));
    backend->precondDesc_ = desc;
  } else if (useCheb) {
    char desc[48];
    std::snprintf(desc, sizeof(desc), "cheb k=%d a=%g", degree, alpha);
    backend->precondDesc_ = desc;
  } else {
    backend->precondDesc_ = "jacobi";
  }
  if (!rejectedEnv.empty())
    backend->precondDesc_ += " (ignored CRYO_GPU_PRECOND='" + rejectedEnv + "')";

  // Chunk-schedule latch (R3) — read the env EXACTLY ONCE, here, before any recording exists;
  // the CRYO_GPU_PRECOND pattern verbatim. COMPILED DEFAULT: the two-tier schedule at
  // fine = kFineChunkIterations / prefix = kFinePhaseIterations. The env overrides:
  // "uniform" (the pre-R3 single-K=50 schedule — the rollback/A-B reference), "twotier"
  // (explicitly the compiled defaults), and "twotier:fine=F,prefix=P" (the dev sweep grammar;
  // either key may be omitted, any order, no duplicates; F in [kMinFineChunkIterations,
  // kChunkIterations] and a DIVISOR of kChunkIterations, P in [0, kMaxFinePhaseIterations]
  // and a MULTIPLE of kChunkIterations). The divisibility rules are what keep every admitted
  // configuration inside the boundary-SUPERSET guarantee the header states: fine=3 would skip
  // 50/100/150 entirely, and fine=10,prefix=20 would put the coarse boundaries at 70,120,…
  // (executed counts could then EXCEED uniform's — e.g. fine=20,prefix=100 runs 60 where
  // uniform ran 50). REJECT policy: any malformed token, unknown key, duplicate, or
  // out-of-range/non-divisible value rejects the WHOLE string with a loud stderr line and the
  // compiled default — never a clamp, never partially applied. P = 0 is admitted and submits
  // no fine chunks at all (behaviorally the uniform schedule; describe() still reports the
  // twotier latch verbatim — the disclosure names what was LATCHED, not a normalization).
  {
    bool twoTier = true;
    int64_t fineK = kFineChunkIterations;
    int64_t finePrefix = kFinePhaseIterations;
    std::string rejectedChunkEnv;
    if (const char* env = std::getenv("CRYO_GPU_CHUNK")) {
      const std::string mode(env);
      bool accepted = true;
      if (mode.empty()) {
        // Set-but-empty = unset = compiled default.
      } else if (mode == "uniform") {
        twoTier = false;
      } else if (mode == "twotier") {
        // compiled defaults, explicitly
      } else if (mode.compare(0, 8, "twotier:") == 0) {
        const std::string body = mode.substr(8);
        int64_t f = fineK;
        int64_t p = finePrefix;
        unsigned seen = 0;
        size_t pos = 0;
        accepted = !body.empty();
        while (accepted) {
          const size_t comma = body.find(',', pos);
          const std::string tok =
              body.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
          const size_t eq = tok.find('=');
          if (eq == std::string::npos || eq == 0 || eq + 1 == tok.size()) {
            accepted = false;
            break;
          }
          const std::string key = tok.substr(0, eq);
          const std::string val = tok.substr(eq + 1);
          int64_t iv = 0;
          if (key == "fine") {
            if ((seen & 1u) != 0 || !parseFullI64(val, iv) || iv < kMinFineChunkIterations ||
                iv > kChunkIterations) {
              accepted = false;
              break;
            }
            seen |= 1u;
            f = iv;
          } else if (key == "prefix") {
            if ((seen & 2u) != 0 || !parseFullI64(val, iv) || iv < 0 ||
                iv > kMaxFinePhaseIterations) {
              accepted = false;
              break;
            }
            seen |= 2u;
            p = iv;
          } else {
            accepted = false;
            break;
          }
          if (comma == std::string::npos) break;
          pos = comma + 1;
        }
        // Boundary-superset divisibility (see the block comment above): F | 50 and 50 | P.
        if (accepted && (kChunkIterations % f != 0 || p % kChunkIterations != 0))
          accepted = false;
        if (accepted) {
          fineK = f;
          finePrefix = p;
        }
      } else {
        accepted = false;
      }
      if (!accepted) {
        // A rejected value must be LOUD (the CRYO_GPU_PRECOND reject precedent): a
        // silently-dropped rollback attempt (CRYO_GPU_CHUNK=UNIFORM, a trailing space) would
        // run the very schedule the operator is trying to switch away from.
        std::fprintf(stderr,
                     "[cryo-gpu] ignoring unrecognized CRYO_GPU_CHUNK='%s' (accepted: uniform |"
                     " twotier | twotier:fine=F,prefix=P with F a divisor of %lld in"
                     " [%lld,%lld] and P a multiple of %lld in [0,%lld]) — using the compiled"
                     " default (twotier)\n",
                     env, static_cast<long long>(kChunkIterations),
                     static_cast<long long>(kMinFineChunkIterations),
                     static_cast<long long>(kChunkIterations),
                     static_cast<long long>(kChunkIterations),
                     static_cast<long long>(kMaxFinePhaseIterations));
        rejectedChunkEnv = mode;
        twoTier = true;  // nothing partial survives a reject: back to the compiled default
        fineK = kFineChunkIterations;
        finePrefix = kFinePhaseIterations;
      }
    }
    backend->useTwoTier_ = twoTier;
    backend->fineK_ = fineK;
    backend->finePrefix_ = finePrefix;
    if (twoTier) {
      char desc[48];
      std::snprintf(desc, sizeof(desc), "twotier f=%lld p=%lld", static_cast<long long>(fineK),
                    static_cast<long long>(finePrefix));
      backend->chunkDesc_ = desc;
    } else {
      backend->chunkDesc_ = "uniform";
    }
    if (!rejectedChunkEnv.empty())
      backend->chunkDesc_ += " (ignored CRYO_GPU_CHUNK='" + rejectedChunkEnv + "')";
  }

  // One descriptor set for the context's lifetime; its kNumBindings writes are refreshed at
  // each arena build.
  VkDescriptorSetAllocateInfo ai{};
  ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
  ai.descriptorPool = backend->ctx_->descriptorPool();
  ai.descriptorSetCount = 1;
  VkDescriptorSetLayout layout = backend->ctx_->descriptorSetLayout();
  ai.pSetLayouts = &layout;
  if (backend->ctx_->fn().vkAllocateDescriptorSets(backend->ctx_->device(), &ai,
                                                     &backend->descriptorSet_) != VK_SUCCESS) {
    reason = "vkAllocateDescriptorSets failed";
    return nullptr;
  }
  return backend;
}

GpuBackend::GpuBackend(std::shared_ptr<CgContext> ctx) : ctx_(std::move(ctx)) {
  limits_ = realDeviceLimits();
}

memory::DeviceLimits GpuBackend::realDeviceLimits() const {
  memory::DeviceLimits real;
  real.maxStorageBufferRange = static_cast<std::uint64_t>(ctx_->maxStorageBufferRange());
  real.maxMemoryAllocationSize = static_cast<std::uint64_t>(ctx_->maxMemoryAllocationSize());
  real.deviceLocalHeapBytes = static_cast<std::uint64_t>(ctx_->deviceLocalHeapBytes());
  real.unified = ctx_->unifiedMemory();
  return real;
}

void GpuBackend::setDeviceLimitsForTesting(const memory::DeviceLimits& limits) {
  const memory::DeviceLimits real = realDeviceLimits();
  limits_.maxStorageBufferRange = std::min(real.maxStorageBufferRange, limits.maxStorageBufferRange);
  limits_.maxMemoryAllocationSize =
      std::min(real.maxMemoryAllocationSize, limits.maxMemoryAllocationSize);
  limits_.deviceLocalHeapBytes = std::min(real.deviceLocalHeapBytes, limits.deviceLocalHeapBytes);
  limits_.unified = real.unified && limits.unified;
  destroyArena();
}

namespace {
std::uint64_t vectorBytes(const auto& v) {
  return static_cast<std::uint64_t>(v.capacity()) * sizeof(v[0]);
}
std::uint64_t hierarchyBytes(const MgHierarchy& h) {
  std::uint64_t total = static_cast<std::uint64_t>(h.levels.capacity()) * sizeof(MgLevel);
  for (const MgLevel& l : h.levels)
    total += vectorBytes(l.nbTable) + vectorBytes(l.mult) + vectorBytes(l.childTable) +
             vectorBytes(l.intMult) + vectorBytes(l.parent);
  return total;
}
}  // namespace

std::uint64_t GpuBackend::retainedHostBytes() const {
  std::uint64_t total = asmCache_.retainedBytes();
  if (mgHierarchyCache_) total += hierarchyBytes(*mgHierarchyCache_);
  total += hierarchyBytes(arena_.mgHierarchy);
  // Host-visible staging (host memory on every device).
  for (const GpuBuffer* b : {&arena_.upStaging, &arena_.rrStaging, &arena_.xStaging})
    if (b->buffer != VK_NULL_HANDLE) total += static_cast<std::uint64_t>(b->size);
  if (limits_.unified) {
    // Device memory IS host memory here: the arena's device buffers and the published field.
    const GpuBuffer* device[] = {&arena_.X,      &arena_.R,       &arena_.Z,       &arena_.P,
                                 &arena_.Q,      &arena_.DIAG,    &arena_.B,       &arena_.NB,
                                 &arena_.PART,   &arena_.SCAL,    &arena_.CHEB,    &arena_.MG_R,
                                 &arena_.MG_Z,   &arena_.MG_T,    &arena_.MG_S,    &arena_.MG_DIAG,
                                 &arena_.MG_NB,  &arena_.MG_MULT, &arena_.MG_CHILD, &arena_.MG_PARENT,
                                 &arena_.MG_INTM, &arena_.GF,     &arena_.DIAGT};
    for (const GpuBuffer* b : device)
      if (b->buffer != VK_NULL_HANDLE) total += static_cast<std::uint64_t>(b->size);
    if (lastField_ && lastField_->x.buffer != VK_NULL_HANDLE)
      total += static_cast<std::uint64_t>(lastField_->x.size);
  }
  return total;
}

void GpuBackend::releaseRetained() {
  // Safe on a half-built arena (destroyArena skips null handles) — SolverThread calls this after
  // a bad_alloc.
  destroyArena();
  mgHierarchyCache_.reset();
  mgHierarchyTag_.reset();
  mgHierarchyTagN_ = 0;
  asmCache_.clear();
  lastField_ = nullptr;
}

GpuBackend::~GpuBackend() { destroyArena(); }

std::shared_ptr<adaptive::DiffusionExecutionBackend> GpuBackend::adaptiveExecution() {
  std::lock_guard<std::mutex> lock(adaptiveExecutionMutex_);
  if (!adaptiveExecution_) adaptiveExecution_ = makeCsrGpuExecutionBackend(ctx_->deviceUuid());
  return adaptiveExecution_;
}

ConductionSolution GpuBackend::solve(const ConductionProblem& problem, int threadCount) {
  fallbackReason_.clear();  // describe()/fallbackReason() reflect the LAST solve only
  guardMissed_ = false;
  AssembledSystem A = asmCache_.assemble(problem);
  if (A.earlyOut) return A.solution;
  // E19 run window: the set-up poll (both residuals NaN). A SolveCancelled from the monitor,
  // here or inside solveOnDevice(), leaves this function as it is: no CPU fallback, no field.
  if (monitor_) {
    SolveIteration setup;
    setup.maxIterations = problem.maxIterations;
    setup.tolerance = problem.tolerance;
    monitor_(setup);
  }

  ConductionSolution sol;
  std::string reason;
  if (solveOnDevice(A, problem, sol, reason)) return sol;

  // Internal device failure (allocation, submit, ...): degrade THIS solve to the CPU engine
  // and record why — never crash, never return garbage. The arena is torn down so the next
  // GPU attempt starts from a clean slate (pre-arena per-solve semantics).
  fallbackReason_ = "gpu solve fell back to cpu: " + reason;
  lastField_ = nullptr;
  destroyArena();
  if (guardMissed_) {
    // E19 no-cap: the guard found that this topology does not fit the device. destroyArena()
    // keeps the hierarchy cache; free it too, since no GPU arena of this topology will use it.
    mgHierarchyCache_.reset();
    mgHierarchyTag_.reset();
    mgHierarchyTagN_ = 0;
  }
  return solveAssembled(A, problem, threadCount, monitor_ ? &monitor_ : nullptr);
}

bool GpuBackend::solveOnDevice(const AssembledSystem& A, const ConductionProblem& problem,
                               ConductionSolution& sol, std::string& reason) {
  const int64_t n = A.n;
  const int64_t total = static_cast<int64_t>(A.active->size());
  const double tolerance = problem.tolerance;
  const int64_t maxIterations = problem.maxIterations;

  stats_ = GpuSolveStats{};
  sol = ConductionSolution{};
  sol.excludedSolidCells = A.excludedSolidCells;
  sol.excludedPower = A.excludedPower;

  // Precondition (assemble() contract): a non-early-out system always carries its topology
  // arrays. Self-check instead of a blind deref — a violation degrades to the CPU engine,
  // whose entry guard mirrors this.
  if (!A.active || !A.nbTable) {
    reason = "assembled system is missing its topology arrays (active/nbTable)";
    return false;
  }
  // E19 no-cap: no upper bound on n here. ensureArena()'s guard checks NB (24n bytes) against
  // maxStorageBufferRange, a uint32 limit, before anything is allocated, so n < 2^32 / 24 and
  // the uint32 push constant and the shaders' 32-bit indices hold: `6u*i` (cg_stencil.comp:30)
  // stays below 24n, and `8u*o` (mg_restrict.comp:46) below 32 poolN, the MG_CHILD bytes that
  // the guard checks against the same range once the hierarchy is known.
  if (n <= 0) {
    reason = "active unknown count out of GPU range (n=" + std::to_string(n) + ")";
    return false;
  }
  // Corruption tripwire (crash-20260810-063346, shared with the CPU loop): a scribbled
  // neighbor table must become a clean failure, never an out-of-bounds device read. The CPU
  // fallback re-validates at ITS entry, so a poisoned table is refused on both paths.
  if (const int64_t bad = firstBadNeighborEntry(A.nbTable->data(), n); bad >= 0) {
    reason = "neighbor table corrupted before upload (entry " + std::to_string(bad) + " = " +
             std::to_string((*A.nbTable)[static_cast<size_t>(bad)]) + ", valid domain [-1, " +
             std::to_string(n) + ")) — memory corruption";
    return false;
  }
  const double kNaN = std::numeric_limits<double>::quiet_NaN();

  // finish(): scatter x onto the full grid — the CPU engine's exact semantics.
  auto finish = [&](const double* x, bool ok, int64_t iterations, double residual,
                    std::string error) {
    sol.T.assign(static_cast<size_t>(total), kNaN);
    const std::vector<int32_t>& active = *A.active;
    // PARALLEL (byte-neutral): cell idx writes only sol.T[idx] and reads only active[idx] and
    // x[m] — disjoint writes, no accumulation, so the scattered field is identical at any
    // width. This is an O(grid) pass on EVERY solve, including every transient step.
    BlockedFor sweep(static_cast<std::size_t>(total));
    sweep.run([&](std::size_t, std::size_t lo, std::size_t hi) {
      for (std::size_t idx = lo; idx < hi; idx++) {
        const int32_t m = active[idx];
        if (m >= 0) sol.T[idx] = x[m];
      }
    });
    sol.ok = ok;
    sol.iterations = iterations;
    sol.residual = residual;
    sol.error = std::move(error);
  };

  // ---- ‖b‖ host-side, CPU reduction shape (see header note) ---------------------------------
  const double bNorm = std::sqrt(dotFixedBlocks(A.b.data(), A.b.data(), n));
  if (bNorm == 0.0) {
    // b = 0 → x = 0 exactly (CPU engine parity). No device work; no device-resident field.
    std::vector<double> zeros(static_cast<size_t>(n), 0.0);
    finish(zeros.data(), true, 0, 0.0, std::string());
    lastField_ = nullptr;
    return true;
  }

  // ---- persistent device arena (buffers + descriptors + recorded command buffers) -------------
  // Rebuilt only when the assembly topology (or n) moves; a coupled ladder's ~100 same-topology
  // solves reuse everything and re-upload only x0/diag/b/SCAL below.
  if (!ensureArena(A, problem, reason)) return false;
  // E19 run window: the set-up poll once the arena is ready, before the staging writes. No
  // command buffer is pending; a throw here leaves arenaFreshlyBuilt_ as ensureArena() set it,
  // so the next solve still submits the full init.
  if (monitor_) {
    SolveIteration ready;
    ready.maxIterations = maxIterations;
    ready.tolerance = tolerance;
    monitor_(ready);
  }
  const DeviceArena& ar = arena_;
  // ARENA facts, not solve facts: the recorded preconditioner's dispatch shape and the achieved
  // multigrid hierarchy belong to the arena, so they are republished after every ensureArena()
  // (which no-ops on a warm arena) into the per-solve stats the gates read.
  stats_.precondDispatchesPerIteration = ar.precondDispatches;
  if (ar.mgActive) {
    stats_.mgLevels = static_cast<int>(ar.mgHierarchy.levels.size()) - 1;
    stats_.mgLevelN.reserve(ar.mgHierarchy.levels.size());
    for (const MgLevel& level : ar.mgHierarchy.levels) stats_.mgLevelN.push_back(level.n);
  }
  const CgContext& ctx = *ctx_;
  const VkDeviceSize vecBytes = static_cast<VkDeviceSize>(n) * sizeof(double);
  const VkDeviceSize nbBytes = static_cast<VkDeviceSize>(n) * 6 * sizeof(int32_t);

  // ---- per-solve staging writes (the NB region was filled at arena build; it never changes) --
  {
    char* base = static_cast<char*>(ar.upStaging.mapped);
    std::memcpy(base + 0 * vecBytes, A.x0.data(), vecBytes);
    // E13/P1: on a per-face arena the DIAG slot carries the SCALAR-family diagonal for the
    // preconditioner (assemble.hpp diagScalar); the TRUE diagonal rides DIAGT (staged below).
    std::memcpy(base + 1 * vecBytes, ar.gfActive ? A.diagScalar.data() : A.diag.data(), vecBytes);
    std::memcpy(base + 2 * vecBytes, A.b.data(), vecBytes);
    // SCAL = {0,…,0, G, 0} (the CG scalars, host init) + the Chebyshev coefficient RUN(S) for
    // the LATCHED mode — unread when the latched mode is jacobi. In MG mode the base-7 region
    // carries the SMOOTHER run (ν, α_s) instead of the standalone-cheb run (design §10 — mg
    // never records that apply) and base 16 carries the COARSEST run (ν_c, α_c). A DEGENERATE
    // mg latch (c = 0) records the plain Chebyshev apply, so it takes the else-branch and gets
    // the compiled cheb defaults, which is exactly what chebDegree_/chebAlpha_ hold under an mg
    // latch (the mg grammar has no k/α keys, and a rejected string resets them).
    double scalInit[kScalDoubles] = {0, 0, 0, 0, 0, 0, A.G, 0};  // remainder value-initialized
    if (useMg_ && ar.mgActive) {
      fillChebRun(scalInit, kMgSmootherBase, mgNu_, mgAlphaS_);
      fillChebRun(scalInit, kMgCoarsestBase, mgNuC_, mgAlphaC_);
    } else {
      fillChebCoefficients(scalInit, chebDegree_, chebAlpha_);
    }
    std::memcpy(base + 3 * vecBytes + nbBytes, scalInit, kScalBytes);
    if (ar.gfActive) {
      // E13/P1: per-face conductances + the true diagonal, per solve (values, like diag/b).
      const VkDeviceSize gfBytes = static_cast<VkDeviceSize>(n) * 6 * sizeof(double);
      std::memcpy(base + 3 * vecBytes + nbBytes + kScalBytes, A.Gf.data(), gfBytes);
      std::memcpy(base + 3 * vecBytes + nbBytes + kScalBytes + gfBytes, A.diag.data(), vecBytes);
    }
    // No-op on HOST_COHERENT types; required on non-coherent ones (VMA host-access flags
    // guarantee HOST_VISIBLE only).
    vmaFlushAllocation(ctx.allocator(), ar.upStaging.allocation, 0, VK_WHOLE_SIZE);
  }

  // Publish the device-resident field handle (N4.4 seam): X persists in the arena, so the
  // handle receives its OWN buffer via a device-to-device copy — its lifetime contract (the
  // most recent successful solve's field) survives arena reuse and teardown. A failure here
  // only forfeits the handle, never the solution.
  auto publishField = [&]() {
    lastField_ = nullptr;
    GpuBuffer dst{};
    std::string copyReason;
    if (!ctx.createDeviceBuffer(vecBytes, dst, copyReason)) {
      stats_.fieldPublishError = "field-handle buffer allocation failed: " + copyReason;
      return;
    }
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    if (ctx.fn().vkBeginCommandBuffer(ar.copyCb, &begin) != VK_SUCCESS) {
      stats_.fieldPublishError = "field-handle copy: vkBeginCommandBuffer failed";
      GpuBuffer tmp = dst;
      ctx.destroyBuffer(tmp);
      return;
    }
    VkBufferCopy c{0, 0, vecBytes};
    ctx.fn().vkCmdCopyBuffer(ar.copyCb, ar.X.buffer, dst.buffer, 1, &c);
    ctx.fn().vkEndCommandBuffer(ar.copyCb);
    if (const VkResult cvr = ctx.submitAndWait(ar.copyCb); cvr != VK_SUCCESS) {
      stats_.fieldPublishError =
          "field-handle copy submit failed (VkResult " + std::to_string(static_cast<int>(cvr)) +
          ")";
      GpuBuffer tmp = dst;
      ctx.destroyBuffer(tmp);
      return;
    }
    auto field = std::make_shared<GpuFieldHandle>();
    field->context = ctx_;
    field->x = dst;
    field->n = n;
    field->active = A.active;
    lastField_ = std::move(field);
  };

  // ---- run: init → rr(0) --------------------------------------------------------------------
  const bool useTimestamps = ctx.timestampsValid();
  VkResult vr = ctx.submitAndWait(arenaFreshlyBuilt_ ? ar.initFullCb : ar.initWarmCb);
  arenaFreshlyBuilt_ = false;
  if (vr != VK_SUCCESS) {
    reason = "init submit failed (VkResult " + std::to_string(static_cast<int>(vr)) + ")";
    return false;
  }
  auto readRr = [&]() {
    vmaInvalidateAllocation(ctx.allocator(), ar.rrStaging.allocation, 0, VK_WHOLE_SIZE);
    double rr = 0.0;
    std::memcpy(&rr, ar.rrStaging.mapped, sizeof(double));
    return rr;
  };
  double relRes = std::sqrt(readRr()) / bNorm;
  const double rel0 = relRes;
  // E19 run window: reports read copies of the host scalars at a point with no submission
  // pending; nothing they do reaches the device or the chunk schedule.
  auto report = [&](int64_t iteration, double residual) {
    SolveIteration state;
    state.iteration = iteration;
    state.maxIterations = maxIterations;
    state.initialResidual = rel0;
    state.residual = residual;
    state.tolerance = tolerance;
    monitor_(state);
  };
  sol.residualHistory.push_back(relRes);
  if (monitor_) report(0, relRes);
  if (relRes <= tolerance) {
    // Converged at the initial guess (CPU parity: finish(true, 0, relRes)). X still holds x0.
    finish(A.x0.data(), true, 0, relRes, std::string());
    publishField();
    return true;
  }

  // ---- run: chunks of K iterations, convergence test ONLY at chunk boundaries ----------------
  // R3 two-tier schedule: the next chunk's size is a PURE FUNCTION of (iterations executed so
  // far, the construction latch) — FINE (fineK_) while it < finePrefix_, COARSE
  // (kChunkIterations) after — so the boundary set {10,20,30,40,50,100,150,…} is a strict
  // superset of the pre-R3 multiples-of-50 set. The provable consequence: the executed count
  // never EXCEEDS the pre-R3 count, and equals it (byte-identical T) whenever no added
  // boundary satisfies an exit test and maxIterations > 50 — the added boundaries run the
  // SAME exit tests (convergence, non-finite trip, the maxIterations bound in the loop
  // condition), any of which can now legitimately fire up to 40 iterations earlier (the
  // cg_gpu.hpp header enumerates the three ways). No device data feeds the chunk choice; the
  // convergence EXIT below is unchanged (the deterministic rr readback).
  //
  // E19 run window (lead ruling 39): with a monitor installed and the fine CB recorded (two-tier
  // latch, non-zero prefix), a COARSE chunk is submitted as kChunkIterations / fineK_
  // submissions of the fine CB — the same iterations in the same order, since a fine chunk is
  // bit-equivalent to fineK_ iterations of a coarse one (the copy-out and the timestamps touch
  // no solver buffer). After each sub-submission but the last the monitor gets a report of the
  // fine CB's own rr copy-out and may throw SolveCancelled (the fence has been waited, so the
  // device is idle). A sub-boundary runs NO exit test and pushes nothing to residualHistory;
  // stats_ counts the coarse chunk once. After the last sub-submission the code below runs as
  // for one coarse submission. The split is a pure function of (monitor installed, the
  // construction latch): no clock and no device data decides it, and without a monitor the
  // loop submits exactly what it always did.
  const bool splitCoarse = monitor_ && useTwoTier_ && finePrefix_ > 0;
  // One chunk-CB submission, its two timestamps summed into `ms` (`timed` drops to false when
  // a query readback fails, which skips this chunk's chunkMs entry as before).
  auto submitChunk = [&](VkCommandBuffer cb, double& ms, bool& timed) {
    const VkResult r = ctx.submitAndWait(cb);
    if (r != VK_SUCCESS) return r;
    ++chunkSubmits_;
    if (useTimestamps) {
      uint64_t ts[2] = {0, 0};
      if (ctx_->fn().vkGetQueryPoolResults(ctx_->device(), ctx_->queryPool(), 0, 2, sizeof(ts), ts,
                                           sizeof(uint64_t),
                                           VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT) ==
          VK_SUCCESS) {
        ms += static_cast<double>(ts[1] - ts[0]) *
              static_cast<double>(ctx.timestampPeriodNs()) * 1e-6;
      } else {
        timed = false;
      }
    }
    return r;
  };
  int64_t it = 0;
  bool converged = false;
  bool nonFinite = false;
  while (it < maxIterations) {
    const bool fine = useTwoTier_ && it < finePrefix_;
    const int64_t k = fine ? fineK_ : kChunkIterations;
    double ms = 0.0;
    bool timed = useTimestamps;
    if (!fine && splitCoarse) {
      const int64_t subs = kChunkIterations / fineK_;
      vr = VK_SUCCESS;
      for (int64_t s = 1; s <= subs && vr == VK_SUCCESS; ++s) {
        vr = submitChunk(ar.chunkFineCb, ms, timed);
        if (vr == VK_SUCCESS && s < subs) report(it + s * fineK_, std::sqrt(readRr()) / bNorm);
      }
    } else {
      vr = submitChunk(fine ? ar.chunkFineCb : ar.chunkCb, ms, timed);
    }
    if (vr != VK_SUCCESS) {
      reason = "chunk submit failed (VkResult " + std::to_string(static_cast<int>(vr)) + ")";
      return false;
    }
    it += k;
    stats_.chunks++;
    stats_.chunkIters.push_back(k);
    if (timed) stats_.chunkMs.push_back(ms);
    relRes = std::sqrt(readRr()) / bNorm;
    sol.residualHistory.push_back(relRes);
    if (monitor_) report(it, relRes);
    if (!std::isfinite(relRes)) {  // SPD breakdown guard tripped into non-finite territory
      nonFinite = true;
      break;
    }
    if (relRes <= tolerance) {
      converged = true;
      break;
    }
  }
  stats_.iterations = it;

  // ---- run: final (honest residual + X readback) ----------------------------------------------
  vr = ctx.submitAndWait(ar.finalCb);
  if (vr != VK_SUCCESS) {
    reason = "final submit failed (VkResult " + std::to_string(static_cast<int>(vr)) + ")";
    return false;
  }
  const double trueRelRes = std::sqrt(readRr()) / bNorm;
  vmaInvalidateAllocation(ctx.allocator(), ar.xStaging.allocation, 0, VK_WHOLE_SIZE);
  const double* x = static_cast<const double*>(ar.xStaging.mapped);

  std::string error;
  if (nonFinite) {
    error = "GPU CG produced a non-finite residual at iteration " + std::to_string(it) +
            " (chunk boundary) — breakdown";
  } else if (!converged) {
    error = "CG did not converge in " + std::to_string(it) +
            " iterations (chunk-quantized; maxIterations " + std::to_string(maxIterations) +
            ", relative residual " + std::to_string(relRes) + ", target " +
            std::to_string(tolerance) + ")";
  }
  finish(x, converged, it, trueRelRes, std::move(error));

  // ---- device-resident field handle (N4.4 publish path) --------------------------------------
  publishField();
  return true;
}

bool GpuBackend::ensureArena(const AssembledSystem& A, const ConductionProblem& problem,
                            std::string& reason) {
  // E13/P1: the recorded fine kernels differ between a scalar and a per-face arena, so the
  // per-face flag is part of the arena key (GF/DIAGT themselves are per-solve VALUES, staged
  // like diag — a same-topology solve with a different TIM R″ reuses the arena).
  const bool wantGf = !A.Gf.empty();
  if (arena_.valid && arena_.topoTag == A.nbTable && arena_.n == A.n && arena_.gfActive == wantGf)
    return true;
  destroyArena();

  DeviceArena& ar = arena_;
  const CgContext& ctx = *ctx_;
  const int64_t n = A.n;
  const uint32_t n32 = static_cast<uint32_t>(n);
  const VkDeviceSize vecBytes = static_cast<VkDeviceSize>(n) * sizeof(double);
  const VkDeviceSize nbBytes = static_cast<VkDeviceSize>(n) * 6 * sizeof(int32_t);
  // E13/P1: a per-face arena appends GF (6n) + DIAGT (n) to the staging layout AFTER the
  // existing regions, so every scalar offset is untouched. Both are per-solve values.
  ar.gfActive = wantGf;
  const VkDeviceSize gfBytes = wantGf ? static_cast<VkDeviceSize>(n) * 6 * sizeof(double) : 0;
  const VkDeviceSize upBytes = 3 * vecBytes + nbBytes + kScalBytes + gfBytes + (wantGf ? vecBytes : 0);

  // ---- E19 no-cap: the buffer guard, BEFORE the first allocation ------------------------------
  // The planned arena (conduction_memory.hpp) with the multigrid pools at their pre-hierarchy
  // guess (poolN = n/2, parentN = 3n/2): each storage buffer
  // against maxStorageBufferRange, each allocation against maxMemoryAllocationSize, the device
  // total against 90% of the device-local heap (discrete devices), and the GPU path's extra
  // host memory (plus the device total on a unified device) against the headroom the caller
  // left (setHostHeadroom). A miss falls back to the CPU for this solve (solve()).
  {
    const std::uint64_t un = static_cast<std::uint64_t>(n);
    const std::uint64_t poolN = useMg_ ? un / 2 : 0;
    const std::uint64_t parentN = useMg_ ? memory::saturatingAdd(un, un / 2) : 0;
    const std::vector<memory::GpuBufferPlan> plan =
        memory::uniformGpuBuffers(un, wantGf, poolN, parentN);
    if (std::optional<std::string> miss = memory::checkUniformGpuPlan(
            plan, limits_, hostHeadroom_, memory::gpuHostExtraBytes(un))) {
      reason = *miss;
      guardMissed_ = true;
      destroyArena();
      return false;
    }
  }
  const auto dev = [&](VkDeviceSize size, GpuBuffer& out) {
    ++arenaBufferCreates_;
    return ctx.createDeviceBuffer(size, out, reason);
  };
  const auto host = [&](VkDeviceSize size, bool forReadback, GpuBuffer& out) {
    ++arenaBufferCreates_;
    return ctx.createHostBuffer(size, forReadback, out, reason);
  };

  // ---- device + staging buffers ---------------------------------------------------------------
  if ((wantGf && (!dev(gfBytes, ar.GF) ||
                  !dev(vecBytes, ar.DIAGT))) ||
      !dev(vecBytes, ar.X) ||
      !dev(vecBytes, ar.R) ||
      !dev(vecBytes, ar.Z) ||
      !dev(vecBytes, ar.P) ||
      !dev(vecBytes, ar.Q) ||
      !dev(vecBytes, ar.DIAG) ||
      !dev(vecBytes, ar.B) ||
      !dev(nbBytes, ar.NB) ||
      !dev(kPartBytes, ar.PART) ||
      !dev(kScalBytes, ar.SCAL) ||
      !dev(vecBytes, ar.CHEB) ||
      !host(upBytes, /*forReadback=*/false, ar.upStaging) ||
      !host(sizeof(double), /*forReadback=*/true, ar.rrStaging) ||
      !host(vecBytes, /*forReadback=*/true, ar.xStaging)) {
    destroyArena();
    return false;
  }

  // ---- multigrid hierarchy + pooled device buffers (design §2/§6) -----------------------------
  // R5 cache check FIRST: buildMgHierarchy() is a pure function of (dims, active, nbTable,
  // mgMinCoarseN_, mgLevelCap_) — see mg_hierarchy.hpp — and mgMinCoarseN_/mgLevelCap_ are
  // latched at construction, so A.nbTable's identity alone is a sound key (mirrors
  // DeviceArena::topoTag's own identity check above). A hit means SOME earlier arena of this
  // exact topology already paid the ~79 ms build cost (measured harness figure — see
  // mgHierarchyCache_'s doc comment in cg_gpu.hpp) and this rebuild — triggered by a reason that
  // had nothing to do with the topology (a solve-time device failure, an allocation failure) —
  // does not have to pay it again. cg_gpu.hpp's cache comment covers the PRECISE guarantee (a
  // topology hit does not always imply a hierarchy hit — two rare, byte-neutral exceptions) and
  // the memory this cache retains. A miss (genuinely new topology, or the first arena ever)
  // builds and refreshes the cache. Either way ar.mgHierarchy ends up holding the identical
  // bytes a fresh build would have produced, so nothing downstream (recording, descriptor
  // writes, the topology upload) can tell which path ran. c = 0 is the DEGENERATE case: no
  // pools, no descriptor writes for bindings 11..20, and recordPrecondApply falls back to the
  // plain Chebyshev apply at the compiled defaults.
  if (useMg_) {
    if (mgHierarchyCache_ && mgHierarchyTag_ == A.nbTable && mgHierarchyTagN_ == A.n) {
      ar.mgHierarchy = *mgHierarchyCache_;  // cache hit — copy, no recompute
    } else {
      ar.mgHierarchy = buildMgHierarchy(problem.nx, problem.ny, problem.nz, *A.active,
                                        *A.nbTable, A.n, mgMinCoarseN_, mgLevelCap_);
      mgHierarchyBuilds_++;
      // Populate the CACHE before retagging (adversarial review, exception-ordering): the
      // make_shared deep-copy below is the only step here that can throw (bad_alloc). Doing it
      // FIRST and only touching mgHierarchyTag_/mgHierarchyTagN_ after it succeeds means a throw
      // leaves the cache exactly as it was — still correctly tagged to whatever it held before —
      // instead of retagged to THIS topology while still holding a DIFFERENT one's bytes (which
      // would silently mis-serve a same-n different-topology hit, or degrade every later hit
      // for an unrelated reason). mgHierarchyTag_/mgHierarchyTagN_ are a shared_ptr copy and an
      // int64 store — both noexcept — so nothing between them and the assignment above can
      // throw.
      mgHierarchyCache_ = std::make_shared<const MgHierarchy>(ar.mgHierarchy);
      mgHierarchyTag_ = A.nbTable;
      mgHierarchyTagN_ = A.n;
    }
    ar.mgActive = ar.mgHierarchy.levels.size() >= 2;
    // DEGENERATE disclosure (design §2): describe() is built at construction and cannot know
    // the achieved level count, so the c = 0 outcome is recorded HERE, at arena-build time, in
    // its OWN member. Assigning the whole note (rather than appending into precondDesc_ and
    // searching for it later) is what makes this correct without string surgery: it tracks the
    // CURRENT arena unconditionally, it cannot be truncated by or truncate a rejected-env
    // "(ignored …)" suffix, and precondDesc_ stays immutable after construction.
    degenerateNote_.clear();
    if (!ar.mgActive) {
      char note[64];
      std::snprintf(note, sizeof(note), " (degenerate c=0 -> cheb k=%d a=%g)", chebDegree_,
                    chebAlpha_);
      degenerateNote_ = note;
    }
  }
  if (ar.mgActive) {
    const std::vector<MgLevel>& lv = ar.mgHierarchy.levels;
    const int c = static_cast<int>(lv.size()) - 1;
    // The hierarchy's fine level IS the assembled system — n AND dims. Runs identically on the
    // cache-hit and freshly-built paths (free hardening, adversarial review NIT: a hit trusts
    // mgHierarchyTagN_ == A.n before ever copying, so lv[0].n mismatching here would already be
    // an internal-consistency bug rather than a cache-key gap — this guard catches it either way
    // without caring which path populated ar.mgHierarchy).
    if (lv[0].n != n || lv[0].nx != problem.nx || lv[0].ny != problem.ny ||
        lv[0].nz != problem.nz) {
      reason = "internal error: multigrid level 0 is n=" + std::to_string(lv[0].n) + " dims=" +
               std::to_string(lv[0].nx) + "x" + std::to_string(lv[0].ny) + "x" +
               std::to_string(lv[0].nz) + ", assembled system is n=" + std::to_string(n) +
               " dims=" + std::to_string(problem.nx) + "x" + std::to_string(problem.ny) + "x" +
               std::to_string(problem.nz);
      destroyArena();
      return false;
    }
    ar.offPool.assign(lv.size(), 0);
    ar.offS.assign(lv.size(), 0);
    ar.offParent.assign(lv.size(), 0);
    int64_t poolN = 0;  // Σ_{l≥1} n_l — the extent of MG_R/Z/T/DIAG/INTM (×6 NB/MULT, ×8 CHILD)
    for (int l = 1; l <= c; l++) {
      ar.offPool[static_cast<size_t>(l)] = poolN;
      poolN += lv[static_cast<size_t>(l)].n;
    }
    for (int l = 1; l <= c; l++)  // MG_S carries a level-0 block at offset 0, so it is shifted
      ar.offS[static_cast<size_t>(l)] = n + ar.offPool[static_cast<size_t>(l)];
    const int64_t sN = n + poolN;
    int64_t parentN = 0;  // Σ_{l<c} n_l — MG_PARENT spans the levels that HAVE a parent map
    for (int l = 0; l < c; l++) {
      ar.offParent[static_cast<size_t>(l)] = parentN;
      parentN += lv[static_cast<size_t>(l)].n;
    }
    // mgActive ⇒ c ≥ 1 ⇒ n_1 > 0 ⇒ poolN > 0, and parentN ≥ n_0 > 0. A zero here would mean
    // the hierarchy contract was violated; a zero-byte vkCreateBuffer is never issued.
    if (poolN <= 0 || sN <= 0 || parentN <= 0) {
      reason = "internal error: empty multigrid pool extent (pool=" + std::to_string(poolN) +
               " s=" + std::to_string(sN) + " parent=" + std::to_string(parentN) + ")";
      destroyArena();
      return false;
    }
    // E19 no-cap: the guard again, now with the exact pool extents (a thin domain can coarsen
    // less than the n/2 the first check guessed, a 3-D one more): the whole arena with the real
    // pools, plus the topology upload staging (host only, sized only now), against every limit
    // of the first check, before any pool or the staging is allocated.
    {
      std::vector<memory::GpuBufferPlan> exact =
          memory::uniformGpuBuffers(static_cast<std::uint64_t>(n), wantGf,
                                    static_cast<std::uint64_t>(poolN),
                                    static_cast<std::uint64_t>(parentN));
      exact.push_back({"MG_TOPO_STAGING",
                       mgTopoStagingBytes(static_cast<std::uint64_t>(poolN),
                                          static_cast<std::uint64_t>(parentN)),
                       false, false});
      if (std::optional<std::string> miss = memory::checkUniformGpuPlan(
              exact, limits_, hostHeadroom_,
              memory::gpuHostExtraBytes(static_cast<std::uint64_t>(n)))) {
        reason = *miss;
        guardMissed_ = true;
        destroyArena();
        return false;
      }
    }
    const VkDeviceSize poolD = static_cast<VkDeviceSize>(poolN) * sizeof(double);
    const VkDeviceSize nbD = static_cast<VkDeviceSize>(poolN) * 6 * sizeof(int32_t);
    const VkDeviceSize multD = static_cast<VkDeviceSize>(poolN) * 6 * sizeof(double);
    const VkDeviceSize childD = static_cast<VkDeviceSize>(poolN) * 8 * sizeof(int32_t);
    const VkDeviceSize parentD = static_cast<VkDeviceSize>(parentN) * sizeof(int32_t);
    if (!dev(poolD, ar.MG_R) ||
        !dev(poolD, ar.MG_Z) ||
        !dev(poolD, ar.MG_T) ||
        !dev(static_cast<VkDeviceSize>(sN) * sizeof(double), ar.MG_S) ||
        !dev(poolD, ar.MG_DIAG) ||
        !dev(nbD, ar.MG_NB) ||
        !dev(multD, ar.MG_MULT) ||
        !dev(childD, ar.MG_CHILD) ||
        !dev(parentD, ar.MG_PARENT) ||
        !dev(poolD, ar.MG_INTM)) {
      destroyArena();
      return false;
    }

    // ---- ONE-SHOT topology upload (design §3: mult/intMult/childTable/parent are PURE
    // TOPOLOGY — uploaded once with the arena, never per solve; only diag is value-dependent
    // and it is restricted on device by mg_diag_restrict in the init CBs). One host staging
    // buffer holding all five pools back-to-back, one command buffer of copy regions, one
    // submit + fence wait, then the staging goes away.
    {
      auto align8 = [](VkDeviceSize v) { return (v + 7) & ~static_cast<VkDeviceSize>(7); };
      const VkDeviceSize offNb = 0;
      const VkDeviceSize offMult = align8(offNb + nbD);
      const VkDeviceSize offChild = align8(offMult + multD);
      const VkDeviceSize offIntm = align8(offChild + childD);
      const VkDeviceSize offParentB = align8(offIntm + poolD);
      const VkDeviceSize topoBytes = align8(offParentB + parentD);
      GpuBuffer stage{};
      if (!host(topoBytes, /*forReadback=*/false, stage)) {
        destroyArena();
        return false;
      }
      char* sb = static_cast<char*>(stage.mapped);
      bool shapeOk = true;
      for (int l = 1; l <= c; l++) {
        const MgLevel& L = lv[static_cast<size_t>(l)];
        const size_t cn = static_cast<size_t>(L.n);
        if (L.nbTable.size() != cn * 6 || L.mult.size() != cn * 6 ||
            L.childTable.size() != cn * 8 || L.intMult.size() != cn) {
          shapeOk = false;
          break;
        }
        const VkDeviceSize e = static_cast<VkDeviceSize>(ar.offPool[static_cast<size_t>(l)]);
        std::memcpy(sb + offNb + e * 6 * sizeof(int32_t), L.nbTable.data(),
                    cn * 6 * sizeof(int32_t));
        std::memcpy(sb + offMult + e * 6 * sizeof(double), L.mult.data(), cn * 6 * sizeof(double));
        std::memcpy(sb + offChild + e * 8 * sizeof(int32_t), L.childTable.data(),
                    cn * 8 * sizeof(int32_t));
        std::memcpy(sb + offIntm + e * sizeof(double), L.intMult.data(), cn * sizeof(double));
      }
      for (int l = 0; l < c && shapeOk; l++) {
        const MgLevel& L = lv[static_cast<size_t>(l)];
        if (L.parent.size() != static_cast<size_t>(L.n)) {
          shapeOk = false;
          break;
        }
        std::memcpy(sb + offParentB +
                        static_cast<VkDeviceSize>(ar.offParent[static_cast<size_t>(l)]) *
                            sizeof(int32_t),
                    L.parent.data(), static_cast<size_t>(L.n) * sizeof(int32_t));
      }
      if (!shapeOk) {
        ctx.destroyBuffer(stage);
        reason = "internal error: multigrid level array shapes disagree with their level n";
        destroyArena();
        return false;
      }
      vmaFlushAllocation(ctx.allocator(), stage.allocation, 0, VK_WHOLE_SIZE);
      VkCommandBuffer up = ctx.allocCommandBuffer();
      if (up == VK_NULL_HANDLE) {
        ctx.destroyBuffer(stage);
        reason = "multigrid topology upload: command buffer allocation failed";
        destroyArena();
        return false;
      }
      VkCommandBufferBeginInfo beginOnce{};
      beginOnce.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
      beginOnce.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
      ctx.fn().vkBeginCommandBuffer(up, &beginOnce);
      const VkBuffer dsts[5] = {ar.MG_NB.buffer, ar.MG_MULT.buffer, ar.MG_CHILD.buffer,
                                ar.MG_INTM.buffer, ar.MG_PARENT.buffer};
      const VkDeviceSize srcs[5] = {offNb, offMult, offChild, offIntm, offParentB};
      const VkDeviceSize sizes[5] = {nbD, multD, childD, poolD, parentD};
      for (int i = 0; i < 5; i++) {
        VkBufferCopy region{srcs[i], 0, sizes[i]};
        ctx.fn().vkCmdCopyBuffer(up, stage.buffer, dsts[i], 1, &region);
      }
      ctx.fn().vkEndCommandBuffer(up);
      const VkResult uvr = ctx.submitAndWait(up);
      VkCommandBuffer freeMe[1] = {up};
      ctx.fn().vkFreeCommandBuffers(ctx.device(), ctx.commandPool(), 1, freeMe);
      ctx.destroyBuffer(stage);
      if (uvr != VK_SUCCESS) {
        reason = "multigrid topology upload submit failed (VkResult " +
                 std::to_string(static_cast<int>(uvr)) + ")";
        destroyArena();
        return false;
      }
    }
  }

  // ---- one descriptor set, written once per arena (bindings 0..kNumBindings−1 per the
  // contract table) ----
  // The set's contents are read at SUBMIT time, so the pre-recorded command buffers below stay
  // valid for every solve of this arena (all referenced buffers persist with it).
  //
  // EXPLICIT per-binding assignment (never an aggregate initializer): a grown kNumBindings with
  // a short initializer list zero-fills the tail, which would write VK_NULL_HANDLE descriptors
  // SILENTLY. Bindings 0..10 are always backed; 11..20 only when the V-cycle is recorded — and
  // writing just the first 11 is legal precisely because no RECORDED pipeline statically uses
  // the MG bindings then (design §6). The loud pre-update check pins exactly that split.
  {
    std::array<VkBuffer, kNumBindings> bufs{};
    bufs[0] = ar.X.buffer;
    bufs[1] = ar.R.buffer;
    bufs[2] = ar.Z.buffer;
    bufs[3] = ar.P.buffer;
    bufs[4] = ar.Q.buffer;
    bufs[5] = ar.DIAG.buffer;
    bufs[6] = ar.B.buffer;
    bufs[7] = ar.NB.buffer;
    bufs[8] = ar.PART.buffer;
    bufs[9] = ar.SCAL.buffer;
    bufs[10] = ar.CHEB.buffer;
    if (ar.mgActive) {
      bufs[11] = ar.MG_R.buffer;
      bufs[12] = ar.MG_Z.buffer;
      bufs[13] = ar.MG_T.buffer;
      bufs[14] = ar.MG_S.buffer;
      bufs[15] = ar.MG_DIAG.buffer;
      bufs[16] = ar.MG_NB.buffer;
      bufs[17] = ar.MG_MULT.buffer;
      bufs[18] = ar.MG_CHILD.buffer;
      bufs[19] = ar.MG_PARENT.buffer;
      bufs[20] = ar.MG_INTM.buffer;
    }
    if (ar.gfActive) {
      bufs[21] = ar.GF.buffer;
      bufs[22] = ar.DIAGT.buffer;
    }
    // Written bindings: 0..10 always; 11..20 iff the V-cycle is recorded; 21..22 iff the
    // per-face fine kernels are recorded (E13/P1). The set is non-contiguous, hence a list —
    // still one explicit write per backed binding, never an aggregate that could zero-fill.
    uint32_t bindingList[kNumBindings];
    uint32_t writeCount = 0;
    for (uint32_t i = 0; i < 11u; i++) bindingList[writeCount++] = i;
    if (ar.mgActive)
      for (uint32_t i = 11u; i < 21u; i++) bindingList[writeCount++] = i;
    if (ar.gfActive)
      for (uint32_t i = 21u; i < 23u; i++) bindingList[writeCount++] = i;
    VkDescriptorBufferInfo infos[kNumBindings];
    VkWriteDescriptorSet writes[kNumBindings];
    for (uint32_t w = 0; w < writeCount; w++) {
      const uint32_t i = bindingList[w];
      if (bufs[i] == VK_NULL_HANDLE) {
        reason = "internal error: descriptor binding " + std::to_string(i) +
                 " has no backing buffer (writeCount " + std::to_string(writeCount) + ")";
        destroyArena();
        return false;
      }
      infos[w] = {bufs[i], 0, VK_WHOLE_SIZE};
      writes[w] = VkWriteDescriptorSet{};
      writes[w].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      writes[w].dstSet = descriptorSet_;
      writes[w].dstBinding = i;
      writes[w].descriptorCount = 1;
      writes[w].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      writes[w].pBufferInfo = &infos[w];
    }
    ctx.fn().vkUpdateDescriptorSets(ctx.device(), writeCount, writes, 0, nullptr);
  }

  // ---- the NB staging region — filled ONCE; per-solve staging writes never touch it ----------
  {
    char* base = static_cast<char*>(ar.upStaging.mapped);
    std::memcpy(base + 3 * vecBytes, A.nbTable->data(), nbBytes);
    vmaFlushAllocation(ctx.allocator(), ar.upStaging.allocation, 0, VK_WHOLE_SIZE);
  }

  // ---- command buffers (all resubmittable — recorded once per arena) -------------------------
  // R3: the FINE chunk CB exists only when the latched schedule can ever submit it (two-tier
  // with a non-zero prefix) — CRYO_GPU_CHUNK=uniform allocates and records nothing extra.
  const bool wantFineCb = useTwoTier_ && finePrefix_ > 0;
  ar.initFullCb = ctx.allocCommandBuffer();
  ar.initWarmCb = ctx.allocCommandBuffer();
  ar.chunkCb = ctx.allocCommandBuffer();
  if (wantFineCb) ar.chunkFineCb = ctx.allocCommandBuffer();
  ar.finalCb = ctx.allocCommandBuffer();
  ar.copyCb = ctx.allocCommandBuffer();
  if (ar.initFullCb == VK_NULL_HANDLE || ar.initWarmCb == VK_NULL_HANDLE ||
      ar.chunkCb == VK_NULL_HANDLE || (wantFineCb && ar.chunkFineCb == VK_NULL_HANDLE) ||
      ar.finalCb == VK_NULL_HANDLE || ar.copyCb == VK_NULL_HANDLE) {
    reason = "command buffer allocation failed";
    destroyArena();
    return false;
  }

  VkCommandBufferBeginInfo beginMulti{};  // flags 0: resubmitted between fences
  beginMulti.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;

  const bool useTimestamps = ctx.timestampsValid();

  // Record ONE preconditioner application ending with z = M⁻¹r in Z and {r·z, r·r} partials
  // in PART — the latched mode decides which. Jacobi: the fused PrecondDot1. Chebyshev:
  // ChebInit + (k−1)×ChebStep ping-ponging Z↔CHEB (parity arranged so z_k lands in Z),
  // then ChebDot1 for the partials. Multigrid: the design §7 V-cycle (below).
  // fullBarrier between every dispatch, as everywhere. Returns the DISPATCH COUNT — the §7
  // work-shape pin, published as GpuSolveStats::precondDispatchesPerIteration.
  //
  // A parity/shape violation is a HARD recording failure (never an assert that compiles out):
  // the flag below aborts the arena build with a reason string, degrading the solve to the CPU
  // engine rather than shipping a V-cycle whose final z is in the wrong buffer.
  bool recordFailed = false;
  std::string recordReason;
  auto recordPrecondApply = [&](VkCommandBuffer cb) -> int64_t {
    const CgPush pcN{n32, 0, 0, 0};
    if (useMg_ && ar.mgActive) {
      // ---- the V-cycle (design §7, parities per §10) ------------------------------------------
      const std::vector<MgLevel>& lv = ar.mgHierarchy.levels;
      const int c = static_cast<int>(lv.size()) - 1;
      const int nu = mgNu_;
      const int nuC = mgNuC_;
      int64_t count = 0;
      auto u32 = [](int64_t v) { return static_cast<uint32_t>(v); };
      // zLoc(l): false = the level's PRIMARY buffer (Z at level 0, MG_Z at l ≥ 1), true = its
      // ping-pong PARTNER (CHEB at level 0, MG_T at l ≥ 1). Every kernel that touches z takes
      // this as an explicit mode bit — the parity is a recording-time constant, never inferred.
      std::array<bool, static_cast<size_t>(kMgMaxLevels) + 1> zLoc{};
      const uint32_t nFine = u32(lv[0].n);

      // ν zero-init smoothing dispatches at level l (1 init + ν−1 stencil steps; the init
      // elides the first stencil because A·0 = 0). initDest = the PARTNER buffer: at level 0
      // §10 FORCES that for every ν (the pre/post parities then cancel to leave z_0 in Z);
      // coarse levels have no endpoint requirement, so the same choice is used for uniformity.
      auto preSmooth = [&](int l) -> bool {
        const uint32_t nL = u32(lv[static_cast<size_t>(l)].n);
        const uint32_t off = u32(l == 0 ? 0 : ar.offPool[static_cast<size_t>(l)]);
        if (l == 0)
          dispatchKernel(cb, ctx, CgKernel::ChebInit, CgPush{nL, 1u, 0, 0}, kNGroups);
        else
          dispatchKernel(cb, ctx, CgKernel::MgChebInitW,
                         CgPush{nL, 1u, 0, 0, off, 0, kMgSmootherBase, 0}, kNGroups);
        fullBarrier(ctx, cb);
        count++;
        bool src = true;  // z now lives in the partner buffer
        for (int j = 1; j <= nu - 1; j++) {
          // bit0: 1 = gather the PARTNER → write the primary, 0 = the reverse; bit1: first
          // stencil step (z_{j−1} = 0, so the destination is not read). dstA = j indexes the
          // smoother run's coefficient pair.
          const uint32_t mode = (src ? 1u : 0u) | (j == 1 ? 2u : 0u);
          if (l == 0)
            dispatchKernel(cb, ctx, CgKernel::ChebStep, CgPush{nL, mode, u32(j), 0}, kNGroups);
          else
            dispatchKernel(cb, ctx, CgKernel::MgChebStepW,
                           CgPush{nL, mode, u32(j), 0, off, 0, kMgSmootherBase, 0}, kNGroups);
          fullBarrier(ctx, cb);
          count++;
          src = !src;
        }
        return src;
      };

      // ν carried-x0 smoothing dispatches at level l starting from z in `src` (the prolongated
      // correction). The FIRST dispatch uses the run's j = 0 pair (0, cInit) WITH the first-step
      // flag set: c0 = 0 makes the zold read mathematically dead and the flag keeps the kernel
      // from reading stale memory at all.
      auto postSmooth = [&](int l, bool src) -> bool {
        const uint32_t nL = u32(lv[static_cast<size_t>(l)].n);
        const uint32_t off = u32(l == 0 ? 0 : ar.offPool[static_cast<size_t>(l)]);
        for (int j = 0; j <= nu - 1; j++) {
          const uint32_t mode = (src ? 1u : 0u) | (j == 0 ? 2u : 0u);
          dispatchKernel(cb, ctx, l == 0 ? CgKernel::MgChebStep0 : CgKernel::MgChebStepW,
                         CgPush{nL, mode, u32(j), 0, off, 0, kMgSmootherBase, 0}, kNGroups);
          fullBarrier(ctx, cb);
          count++;
          src = !src;
        }
        return src;
      };

      // DOWN: pre-smooth → defect into MG_S → restrict into the coarse MG_R.
      for (int l = 0; l < c; l++) {
        zLoc[static_cast<size_t>(l)] = preSmooth(l);
        const uint32_t nL = u32(lv[static_cast<size_t>(l)].n);
        const uint32_t zBit = zLoc[static_cast<size_t>(l)] ? 1u : 0u;
        if (l == 0)
          // offFine addresses MG_S here (level 0 has no block in the l ≥ 1 pools); offS[0] = 0.
          dispatchKernel(cb, ctx, CgKernel::MgResidual0,
                         CgPush{nL, zBit, 0, 0, u32(ar.offS[0]), 0, 0, 0}, kNGroups);
        else
          // offFine addresses the l ≥ 1 pools; the MG_S base rides in `spare` (MG_S is shifted
          // by n₀ relative to those pools).
          dispatchKernel(cb, ctx, CgKernel::MgResidualW,
                         CgPush{nL, zBit, 0, 0, u32(ar.offPool[static_cast<size_t>(l)]), 0, 0,
                                u32(ar.offS[static_cast<size_t>(l)])},
                         kNGroups);
        fullBarrier(ctx, cb);
        count++;
        // Dispatched over the COARSE level; child indices are LEVEL-LOCAL to l, so the MG_S
        // gather base is offS[l] and the MG_R/MG_CHILD base is the coarse level's pool base.
        dispatchKernel(cb, ctx, CgKernel::MgRestrict,
                       CgPush{u32(lv[static_cast<size_t>(l) + 1].n), 0, 0, 0,
                              u32(ar.offS[static_cast<size_t>(l)]),
                              u32(ar.offPool[static_cast<size_t>(l) + 1]), 0, 0},
                       kNGroups);
        fullBarrier(ctx, cb);
        count++;
      }

      // COARSEST: ν_c dispatches on the WIDE-interval run at base 16 (an approximate inverse,
      // not a smoother — design §4).
      {
        const uint32_t nC = u32(lv[static_cast<size_t>(c)].n);
        const uint32_t off = u32(ar.offPool[static_cast<size_t>(c)]);
        dispatchKernel(cb, ctx, CgKernel::MgChebInitW,
                       CgPush{nC, 1u, 0, 0, off, 0, kMgCoarsestBase, 0}, kNGroups);
        fullBarrier(ctx, cb);
        count++;
        bool src = true;
        for (int j = 1; j <= nuC - 1; j++) {
          const uint32_t mode = (src ? 1u : 0u) | (j == 1 ? 2u : 0u);
          dispatchKernel(cb, ctx, CgKernel::MgChebStepW,
                         CgPush{nC, mode, u32(j), 0, off, 0, kMgCoarsestBase, 0}, kNGroups);
          fullBarrier(ctx, cb);
          count++;
          src = !src;
        }
        zLoc[static_cast<size_t>(c)] = src;
      }

      // UP: prolong-add IN PLACE at zLoc(l) (so the post-smoother's carried x0 is right where
      // the pre-smoother left z_l), then ν carried-x0 dispatches.
      for (int l = c - 1; l >= 0; l--) {
        const uint32_t nL = u32(lv[static_cast<size_t>(l)].n);
        // bit0 = DESTINATION at the fine level, bit1 = SOURCE at the coarse level.
        const uint32_t mode = (zLoc[static_cast<size_t>(l)] ? 1u : 0u) |
                              (zLoc[static_cast<size_t>(l) + 1] ? 2u : 0u);
        if (l == 0)
          dispatchKernel(cb, ctx, CgKernel::MgProlongAdd0,
                         CgPush{nL, mode, 0, 0, 0, u32(ar.offPool[1]), 0, u32(ar.offParent[0])},
                         kNGroups);
        else
          dispatchKernel(cb, ctx, CgKernel::MgProlongAddW,
                         CgPush{nL, mode, 0, 0, u32(ar.offPool[static_cast<size_t>(l)]),
                                u32(ar.offPool[static_cast<size_t>(l) + 1]), 0,
                                u32(ar.offParent[static_cast<size_t>(l)])},
                         kNGroups);
        fullBarrier(ctx, cb);
        count++;
        zLoc[static_cast<size_t>(l)] = postSmooth(l, zLoc[static_cast<size_t>(l)]);
      }

      // The final z MUST be in Z: cg_cheb_dot1 and the whole CG loop after it read Z, and the
      // parity is a pure function of (ν, ν_c, c) fixed at recording. A violation is fatal.
      if (zLoc[0] && !recordFailed) {
        recordFailed = true;
        recordReason = "internal error: multigrid V-cycle parity left z_0 in CHEB (nu=" +
                       std::to_string(nu) + ", nuc=" + std::to_string(nuC) +
                       ", c=" + std::to_string(c) + ")";
      }
      dispatchKernel(cb, ctx, CgKernel::ChebDot1, CgPush{nFine, 0, 0, 0}, kNGroups);
      fullBarrier(ctx, cb);
      count++;
      const int64_t closed = static_cast<int64_t>(c) * (2 * nu + 3) + nuC + 1;
      if (count != closed && !recordFailed) {
        recordFailed = true;
        recordReason = "internal error: multigrid V-cycle recorded " + std::to_string(count) +
                       " dispatches, closed form c·(2ν+3)+ν_c+1 = " + std::to_string(closed);
      }
      return count;
    }
    if (!useCheb_) {
      dispatchKernel(cb, ctx, CgKernel::PrecondDot1, pcN, kNGroups);
      fullBarrier(ctx, cb);
      return 1;
    }
    // Plain Chebyshev — also the DEGENERATE mg path (design §2), which reaches here with
    // chebDegree_/chebAlpha_ still at the compiled defaults (the mg grammar has no k/α keys).
    const int steps = chebDegree_ - 1;               // stencil steps j = 1..k−1
    const bool initToZ = (steps % 2) == 0;           // z_k must land in Z
    dispatchKernel(cb, ctx, CgKernel::ChebInit, CgPush{n32, initToZ ? 0u : 1u, 0, 0},
                   kNGroups);
    fullBarrier(ctx, cb);
    bool srcIsZ = initToZ;
    for (int j = 1; j <= steps; j++) {
      // mode bit0: 0 = gather Z → write CHEB, 1 = gather CHEB → write Z; bit1: first step
      // (z_{j−1} = 0). dstA = j selects the coefficient pair SCAL[7+2j]/[8+2j].
      const uint32_t mode = (srcIsZ ? 0u : 1u) | (j == 1 ? 2u : 0u);
      dispatchKernel(cb, ctx, CgKernel::ChebStep,
                     CgPush{n32, mode, static_cast<uint32_t>(j), 0}, kNGroups);
      fullBarrier(ctx, cb);
      srcIsZ = !srcIsZ;
    }
    dispatchKernel(cb, ctx, CgKernel::ChebDot1, pcN, kNGroups);
    fullBarrier(ctx, cb);
    return static_cast<int64_t>(chebDegree_) + 1;  // init + (k−1) steps + cg_cheb_dot1
  };

  // ---- record: init (upload + zero-fill + the CG_KERNELS.md init sequence + rr copy-out) ----
  // Two variants: FULL uploads the neighbor table too (first solve of a topology); WARM skips
  // that 6n·int32 copy — the only difference. Everything else is identical, including the
  // zero-fills (p = z + 0·p must not read garbage — 0·NaN would poison p).
  for (int variant = 0; variant < 2; variant++) {
    VkCommandBuffer initCb = variant == 0 ? ar.initFullCb : ar.initWarmCb;
    ctx.fn().vkBeginCommandBuffer(initCb, &beginMulti);
    VkBufferCopy c{};
    c.srcOffset = 0 * vecBytes; c.dstOffset = 0; c.size = vecBytes;
    ctx.fn().vkCmdCopyBuffer(initCb, ar.upStaging.buffer, ar.X.buffer, 1, &c);
    c.srcOffset = 1 * vecBytes; c.size = vecBytes;
    ctx.fn().vkCmdCopyBuffer(initCb, ar.upStaging.buffer, ar.DIAG.buffer, 1, &c);
    c.srcOffset = 2 * vecBytes; c.size = vecBytes;
    ctx.fn().vkCmdCopyBuffer(initCb, ar.upStaging.buffer, ar.B.buffer, 1, &c);
    if (variant == 0) {
      c.srcOffset = 3 * vecBytes; c.size = nbBytes;
      ctx.fn().vkCmdCopyBuffer(initCb, ar.upStaging.buffer, ar.NB.buffer, 1, &c);
    }
    c.srcOffset = 3 * vecBytes + nbBytes; c.size = kScalBytes;
    ctx.fn().vkCmdCopyBuffer(initCb, ar.upStaging.buffer, ar.SCAL.buffer, 1, &c);
    if (ar.gfActive) {
      // E13/P1: per-solve GF + DIAGT (values, like diag) — copied in BOTH init variants.
      // NAMED gfCopyBytes, not gfBytes: MSVC /W4 promotes C4456 (shadowing the arena-creation
      // `gfBytes` above) to an error under /WX, and GCC's -Wall -Wextra does not include
      // -Wshadow, so only the MSVC portability gate catches it. Same value, same bytes.
      const VkDeviceSize gfCopyBytes = static_cast<VkDeviceSize>(n) * 6 * sizeof(double);
      c.srcOffset = 3 * vecBytes + nbBytes + kScalBytes; c.size = gfCopyBytes;
      ctx.fn().vkCmdCopyBuffer(initCb, ar.upStaging.buffer, ar.GF.buffer, 1, &c);
      c.srcOffset = 3 * vecBytes + nbBytes + kScalBytes + gfCopyBytes; c.size = vecBytes;
      ctx.fn().vkCmdCopyBuffer(initCb, ar.upStaging.buffer, ar.DIAGT.buffer, 1, &c);
    }
    ctx.fn().vkCmdFillBuffer(initCb, ar.R.buffer, 0, VK_WHOLE_SIZE, 0);
    ctx.fn().vkCmdFillBuffer(initCb, ar.Z.buffer, 0, VK_WHOLE_SIZE, 0);
    ctx.fn().vkCmdFillBuffer(initCb, ar.P.buffer, 0, VK_WHOLE_SIZE, 0);
    ctx.fn().vkCmdFillBuffer(initCb, ar.Q.buffer, 0, VK_WHOLE_SIZE, 0);
    ctx.fn().vkCmdFillBuffer(initCb, ar.PART.buffer, 0, VK_WHOLE_SIZE, 0);
    ctx.fn().vkCmdFillBuffer(initCb, ar.CHEB.buffer, 0, VK_WHOLE_SIZE, 0);
    if (ar.mgActive) {
      // Same "never read garbage" policy as the classic vectors above. The recorded V-cycle
      // writes every slice before it reads it (init dispatches cover the whole level; the
      // first stencil step of each run carries the first-step flag), so these fills are a
      // belt-and-braces guard, not a correctness dependency — but a zeroed pool turns any
      // future parity slip into a deterministic wrong answer instead of uninitialized VRAM.
      // MG_DIAG is filled here and RECOMPUTED by the mg_diag_restrict dispatches below.
      ctx.fn().vkCmdFillBuffer(initCb, ar.MG_R.buffer, 0, VK_WHOLE_SIZE, 0);
      ctx.fn().vkCmdFillBuffer(initCb, ar.MG_Z.buffer, 0, VK_WHOLE_SIZE, 0);
      ctx.fn().vkCmdFillBuffer(initCb, ar.MG_T.buffer, 0, VK_WHOLE_SIZE, 0);
      ctx.fn().vkCmdFillBuffer(initCb, ar.MG_S.buffer, 0, VK_WHOLE_SIZE, 0);
      ctx.fn().vkCmdFillBuffer(initCb, ar.MG_DIAG.buffer, 0, VK_WHOLE_SIZE, 0);
    }
    fullBarrier(ctx, initCb);

    ctx.fn().vkCmdBindDescriptorSets(initCb, VK_PIPELINE_BIND_POINT_COMPUTE, ctx.pipelineLayout(),
                                     0, 1, &descriptorSet_, 0, nullptr);
    const CgPush pcN{n32, 0, 0, 0};
    if (ar.mgActive) {
      // Per-solve coarse-diagonal recursion (design §3/§6/§10): level-sequential, a full
      // barrier between levels so each level's MG_DIAG is complete before the next reads it.
      // It sits in BOTH init variants because the init CB is resubmitted per solve and diag is
      // the ONE value-dependent coarse quantity (mult/intMult are pure topology, uploaded once).
      const std::vector<MgLevel>& lv = ar.mgHierarchy.levels;
      // NAMED coarsestLevel, not c: MSVC /W4 C4456 — it shadowed the `VkBufferCopy c` above and
      // /WX made that an error. GCC's default set has no -Wshadow, so the MSVC gate found it.
      const int coarsestLevel = static_cast<int>(lv.size()) - 1;
      for (int l = 0; l < coarsestLevel; l++) {
        const uint32_t mode = (l == 0) ? 1u : 0u;  // bit0: the FINE level is level 0
        const uint32_t offFine =
            static_cast<uint32_t>(l == 0 ? 0 : ar.offPool[static_cast<size_t>(l)]);
        dispatchKernel(initCb, ctx, CgKernel::MgDiagRestrict,
                       CgPush{static_cast<uint32_t>(lv[static_cast<size_t>(l) + 1].n), mode, 0, 0,
                              offFine,
                              static_cast<uint32_t>(ar.offPool[static_cast<size_t>(l) + 1]), 0, 0},
                       kNGroups);
        fullBarrier(ctx, initCb);
      }
    }
    dispatchKernel(initCb, ctx, ar.gfActive ? CgKernel::InitResidualGf : CgKernel::InitResidual,
                   pcN, kNGroups);  // r = b − A·x0 (E13/P1: the per-face sibling when GF is set)
    fullBarrier(ctx, initCb);
    // z = M⁻¹r + {r·z, r·r} partials (latched mode). The dispatch count is an arena fact — the
    // recorded sequence is identical in every variant and in every chunk iteration.
    ar.precondDispatches = recordPrecondApply(initCb);
    dispatchKernel(initCb, ctx, CgKernel::Dot2, CgPush{n32, 1, kSlotRz, kSlotRr}, 1);
    fullBarrier(ctx, initCb);
    dispatchKernel(initCb, ctx, CgKernel::Scalar, CgPush{n32, 2, 0, 0}, 1);  // SCAL[1] ← SCAL[0]
    fullBarrier(ctx, initCb);
    dispatchKernel(initCb, ctx, CgKernel::UpdateP, pcN, kNGroups);       // p = z (β = 0)
    fullBarrier(ctx, initCb);
    VkBufferCopy rrCopy{kRrOffset, 0, sizeof(double)};
    ctx.fn().vkCmdCopyBuffer(initCb, ar.SCAL.buffer, ar.rrStaging.buffer, 1, &rrCopy);
    ctx.fn().vkEndCommandBuffer(initCb);
  }
  // A parity/shape violation in the recorded apply is fatal: tear the arena down (freeing the
  // half-recorded command buffers) and degrade this solve to the CPU engine with the reason.
  if (recordFailed) {
    reason = recordReason;
    destroyArena();
    return false;
  }

  // ---- record: one chunk = K fixed iterations + the 8-byte rr copy-out ----------------------
  // R3: parameterized over the chunk's iteration count and recorded for BOTH chunk shapes —
  // the coarse kChunkIterations CB always, the fine fineK_ CB when the latched schedule can
  // submit it. The per-iteration sequence is IDENTICAL between the two (same lambda, same
  // recordPrecondApply, same dispatch-count tripwire); only the replay count differs, so a
  // fine chunk is bit-equivalent to the first fineK_ iterations of a coarse chunk.
  auto recordChunk = [&](VkCommandBuffer cb, int64_t iters) {
    ctx.fn().vkBeginCommandBuffer(cb, &beginMulti);
    if (useTimestamps) {
      ctx.fn().vkCmdResetQueryPool(cb, ctx.queryPool(), 0, 2);
      ctx.fn().vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, ctx.queryPool(), 0);
    }
    ctx.fn().vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, ctx.pipelineLayout(),
                                     0, 1, &descriptorSet_, 0, nullptr);
    const CgPush pcN{n32, 0, 0, 0};
    for (int64_t k = 0; k < iters; k++) {
      dispatchKernel(cb, ctx, ar.gfActive ? CgKernel::StencilGf : CgKernel::Stencil, pcN,
                     kNGroups);  // q = A·p (E13/P1: the per-face sibling when GF is set)
      fullBarrier(ctx, cb);
      dispatchKernel(cb, ctx, CgKernel::Dot1Pq, pcN, kNGroups);     // p·q partials
      fullBarrier(ctx, cb);
      dispatchKernel(cb, ctx, CgKernel::Dot2, CgPush{n32, 0, kSlotPq, 0}, 1);
      fullBarrier(ctx, cb);
      dispatchKernel(cb, ctx, CgKernel::Scalar, CgPush{n32, 0, 0, 0}, 1);  // α = rz/pq
      fullBarrier(ctx, cb);
      dispatchKernel(cb, ctx, CgKernel::UpdateXr, pcN, kNGroups);   // x += αp; r −= αq
      fullBarrier(ctx, cb);
      // z = M⁻¹r + {r·z, r·r} partials (latched mode). Every replay records the SAME sequence,
      // so the dispatch count must not move between the init CBs and any chunk iteration.
      if (recordPrecondApply(cb) != ar.precondDispatches && !recordFailed) {
        recordFailed = true;
        recordReason = "internal error: precond-apply dispatch count differs between the init "
                       "and chunk command buffers";
      }
      // NEW rz into SCAL[0], rr into SCAL[5]; cg_scalar mode 1 must run IMMEDIATELY after —
      // it divides SCAL[0]/SCAL[1] then rotates SCAL[1] ← SCAL[0] (the contract's ordering
      // subtlety).
      dispatchKernel(cb, ctx, CgKernel::Dot2, CgPush{n32, 1, kSlotRz, kSlotRr}, 1);
      fullBarrier(ctx, cb);
      dispatchKernel(cb, ctx, CgKernel::Scalar, CgPush{n32, 1, 0, 0}, 1);  // β + rotate
      fullBarrier(ctx, cb);
      dispatchKernel(cb, ctx, CgKernel::UpdateP, pcN, kNGroups);    // p = z + βp
      fullBarrier(ctx, cb);
    }
    VkBufferCopy rrCopy{kRrOffset, 0, sizeof(double)};
    ctx.fn().vkCmdCopyBuffer(cb, ar.SCAL.buffer, ar.rrStaging.buffer, 1, &rrCopy);
    if (useTimestamps)
      ctx.fn().vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, ctx.queryPool(), 1);
    ctx.fn().vkEndCommandBuffer(cb);
  };
  recordChunk(ar.chunkCb, kChunkIterations);
  // A coarse-recording failure already dooms the arena — skip the fine CB rather than record
  // into a build that is about to be torn down (recordFailed keeps the FIRST reason either way).
  if (wantFineCb && !recordFailed) recordChunk(ar.chunkFineCb, fineK_);
  if (recordFailed) {
    reason = recordReason;
    destroyArena();
    return false;
  }

  // ---- record: final (honest true residual + full-field X readback) --------------------------
  {
    ctx.fn().vkBeginCommandBuffer(ar.finalCb, &beginMulti);
    ctx.fn().vkCmdBindDescriptorSets(ar.finalCb, VK_PIPELINE_BIND_POINT_COMPUTE, ctx.pipelineLayout(),
                                     0, 1, &descriptorSet_, 0, nullptr);
    const CgPush pcN{n32, 0, 0, 0};
    dispatchKernel(ar.finalCb, ctx, ar.gfActive ? CgKernel::TrueResidualGf : CgKernel::TrueResidual,
                   pcN, kNGroups);  // (b − A·x)² partials (E13/P1: per-face sibling when GF is set)
    fullBarrier(ctx, ar.finalCb);
    dispatchKernel(ar.finalCb, ctx, CgKernel::Dot2, CgPush{n32, 0, kSlotRr, 0}, 1);
    fullBarrier(ctx, ar.finalCb);
    VkBufferCopy rrCopy{kRrOffset, 0, sizeof(double)};
    ctx.fn().vkCmdCopyBuffer(ar.finalCb, ar.SCAL.buffer, ar.rrStaging.buffer, 1, &rrCopy);
    VkBufferCopy xCopy{0, 0, vecBytes};
    ctx.fn().vkCmdCopyBuffer(ar.finalCb, ar.X.buffer, ar.xStaging.buffer, 1, &xCopy);
    ctx.fn().vkEndCommandBuffer(ar.finalCb);
  }

  ar.n = n;
  ar.topoTag = A.nbTable;
  ar.valid = true;
  arenaFreshlyBuilt_ = true;
  return true;
}

void GpuBackend::destroyArena() {
  const CgContext& ctx = *ctx_;
  ctx.fn().vkQueueWaitIdle(ctx.queue());
  // Unconditional teardown list — the MG pools are VK_NULL_HANDLE unless the V-cycle was built,
  // and the loop below skips those, so one list covers every mode.
  GpuBuffer* bufs[] = {&arena_.X,         &arena_.R,        &arena_.Z,
                       &arena_.P,         &arena_.Q,        &arena_.DIAG,
                       &arena_.B,         &arena_.NB,       &arena_.PART,
                       &arena_.SCAL,      &arena_.CHEB,     &arena_.upStaging,
                       &arena_.rrStaging, &arena_.xStaging, &arena_.MG_R,
                       &arena_.MG_Z,      &arena_.MG_T,     &arena_.MG_S,
                       &arena_.MG_DIAG,   &arena_.MG_NB,    &arena_.MG_MULT,
                       &arena_.MG_CHILD,  &arena_.MG_PARENT, &arena_.MG_INTM,
                       &arena_.GF,        &arena_.DIAGT};  // E13/P1 (null unless per-face)
  for (GpuBuffer* b : bufs)
    if (b->buffer != VK_NULL_HANDLE) ctx.destroyBuffer(*b);
  VkCommandBuffer all[] = {arena_.initFullCb, arena_.initWarmCb, arena_.chunkCb,
                           arena_.chunkFineCb, arena_.finalCb, arena_.copyCb};
  VkCommandBuffer toFree[6];
  uint32_t count = 0;
  for (VkCommandBuffer cb : all)
    if (cb != VK_NULL_HANDLE) toFree[count++] = cb;
  if (count > 0)
    ctx.fn().vkFreeCommandBuffers(ctx.device(), ctx.commandPool(), count, toFree);
  arena_ = DeviceArena{};
  arenaFreshlyBuilt_ = false;
}

}  // namespace vk
}  // namespace cryo::conduction
