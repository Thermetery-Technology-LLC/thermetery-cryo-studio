#pragma once

#include "cryo/adaptive_mesh.hpp"

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace cryo::conduction::adaptive {

// BOX-ONLY HMM/HFV numerical candidate. No CAD classification or production
// plate capability is implied. Inputs and outputs use SI; no core/app dependency.
enum class DiffusionBoundaryKind { Adiabatic, Dirichlet, Robin };
struct DiffusionBoundary {
  DiffusionBoundaryKind kind{DiffusionBoundaryKind::Adiabatic};
  double temperature{0}; // K: imposed trace or Robin reservoir
  double h{0};           // W/(m^2 K), Robin only; zero is insulating
};
struct DiffusionLimits {
  size_t maxDofs{100000};       // cells + all traces, including prescribed traces
  size_t maxNonzeros{2000000};  // reduced CSR entries; limits assembly allocations too
  size_t maxIterations{10000};
  double relativeTolerance{1e-12};
  double absoluteTolerance{1e-10}; // W in free equations
};
struct DiffusionInput {
  // Must be a complete validated box partition from buildMesh, kept immutable.
  std::shared_ptr<const Mesh> mesh;
  double conductivity{1}; // W/(m K), used when cellConductivity is empty
  std::vector<double> cellConductivity;
  std::vector<double> cellPower; // W, signed sources; empty means zero
  // Empty means adiabatic. Otherwise face-sized; interior entries must be Adiabatic.
  std::vector<DiffusionBoundary> boundary;
  // Face-sized or empty. Zero means perfect/shared trace; positive finite
  // K m^2/W means split traces. Nonzero boundary resistance is invalid.
  std::vector<double> contactResistance;
  DiffusionLimits limits;
};
struct DiffusionCsr {
  std::vector<size_t> rowOffsets;
  std::vector<size_t> columns;
  std::vector<double> values;
  std::vector<double> rhs;
  // Free equation -> full DOF. Cells occupy DOFs [0, cellCount).
  std::vector<size_t> dofs;
};
enum class DiffusionStatus { Complete, Invalid, Unanchored, BudgetExceeded,
                             Cancelled, AllocationFailed, NotConverged };
struct DiffusionResult {
  DiffusionStatus status{DiffusionStatus::Invalid};
  std::string message;
  std::string meshFingerprint;
  std::vector<double> cellTemperature; // K, cell-centred computed unknowns
  std::vector<double> traceA; // K, one per face, outward from face.a
  std::vector<double> traceB; // K, interior side B; boundary equals traceA
  std::vector<double> fluxA;  // W, outward from a, minus local face energy derivative
  std::vector<double> fluxB;  // W, outward from b; boundary zero
  DiffusionCsr system;        // exact Dirichlet elimination, no physics-changing pins
  size_t iterations{0};
  double residual{0};         // recomputed free-equation L2 residual, W
  bool ok() const { return status == DiffusionStatus::Complete; }
};

// Positive scalar k only, aligned material/contact patches, serial Jacobi-PCG.
// Assembly uses std::map rows and dense per-cell energies; scalability is NOT
// qualified. No transient, tensor k, cut cells or plate orchestration is supplied.
// Local energy follows Droniou et al., HMM/HFV, equations 2.16--2.25:
// https://arxiv.org/pdf/0812.2097 . Boundary/contact energies are explicit terms.
// Failed/cancelled attempts publish no fields or partially assembled system.
DiffusionResult solveDiffusion(const DiffusionInput&,
                              const std::function<bool()>& cancelled = {});

} // namespace cryo::conduction::adaptive
