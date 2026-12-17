// ============================================================================================
// bicgstab.hpp - the minimal BiCGStab of plan 2.8 (right Jacobi preconditioning, van der Vorst).
//
// Every dot product and norm is dotFixed (the 256-block reduction); every vector update is an
// elementwise forEach. The result is byte-identical at any pool width.
// ============================================================================================
#pragma once

#include <cstdint>
#include <vector>

#include "common.hpp"

namespace e19a {

/// (A x)_i = diag[i] x_i - sum_d off[6i+d] x_{nb[6i+d]}
struct Op7 {
  int64_t n{0};
  std::vector<double> diag;   // n
  std::vector<double> off;    // 6n, coefficient a_nb (>= 0 under upwind)
  std::vector<int32_t> nb;    // 6n, -1 = none, order -x,+x,-y,+y,-z,+z
};

enum class KrylovStatus { Converged, MaxIterations, Breakdown, Stagnated, NonFinite };
const char* krylovStatusName(KrylovStatus s);

struct KrylovResult {
  KrylovStatus status{KrylovStatus::NonFinite};
  int iterations{0};
  int breakdownRestarts{0};
  int residualRestarts{0};
  double trueRelRes{0};
};

/// Test hook (V2 b'): called on the recursive residual r after every update; a check uses it to
/// force a true-residual miss. Null in every production path.
struct BicgTestHook {
  void (*onRecursiveResidual)(double* r, int64_t n){nullptr};
};

KrylovResult bicgstab(Pool& pool, const Op7& A, const double* b, double* x, double relTol, int maxIt,
                      const BicgTestHook* hook = nullptr);
void applyOp7(Pool& pool, const Op7& A, const double* x, double* y);

}  // namespace e19a
