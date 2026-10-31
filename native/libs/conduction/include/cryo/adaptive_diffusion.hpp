#pragma once

#include "cryo/adaptive_mesh.hpp"

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace cryo::conduction::adaptive {
class DiffusionExecutionBackend;

// HMM/HFV operator on validated Cartesian box leaves and physical patches.
// CAD classification belongs to the plate producer. Inputs/outputs use SI;
// this numerical module has no core/app dependency.
enum class DiffusionBoundaryKind { Adiabatic, Dirichlet, Robin, Neumann };
struct DiffusionBoundary {
  DiffusionBoundaryKind kind{DiffusionBoundaryKind::Adiabatic};
  double temperature{0}; // K: imposed trace or Robin reservoir
  double h{0};           // W/(m^2 K), Robin only; zero is insulating
  double power{0};       // W into this patch, Neumann only
};
struct DiffusionLimits {
  size_t maxDofs{100000};       // cells + all traces, including prescribed traces
  size_t maxNonzeros{2000000};  // reduced CSR entries; limits assembly allocations too
  size_t maxIterations{10000};
  double relativeTolerance{1e-12};
  double absoluteTolerance{1e-10}; // W in free equations
};
struct DiffusionInput {
  // Immutable topology from buildMesh or extractActiveMesh. This is not a
  // general mesh parser or an admission API for arbitrary artificial cracks.
  std::shared_ptr<const Mesh> mesh;
  double conductivity{1}; // W/(m K), used when cellConductivity is empty
  std::vector<double> cellConductivity;
  std::vector<double> cellPower; // W, signed sources; empty means zero
  // Empty means adiabatic. Otherwise face-sized; interior entries must be Adiabatic.
  std::vector<DiffusionBoundary> boundary;
  // Face-sized or empty. Zero means perfect/shared trace; positive finite
  // K m^2/W means split traces. Nonzero boundary resistance is invalid.
  std::vector<double> contactResistance;
  // Backward Euler, all-or-none. Capacity is actual cell J/K, not density.
  std::optional<std::vector<double>> cellCapacity;
  std::optional<double> dt;
  std::optional<std::vector<double>> previousCellTemperature;
  DiffusionLimits limits;
  // Runtime execution ownership only: not an authored input, serialization field
  // or physical fingerprint. Copies keep the selected executor alive for replay.
  std::shared_ptr<DiffusionExecutionBackend> execution{};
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
struct DiffusionLinearResult {
  DiffusionStatus status{DiffusionStatus::NotConverged};
  std::vector<double> freeTemperature;
  size_t iterations{0};
  double residual{0}; // diagnostic only; the host independently certifies the candidate
  std::string deviceName;
  std::string message;
};
class DiffusionExecutionBackend {
 public:
  virtual ~DiffusionExecutionBackend() = default;
  // Synchronous; implementations serialize their own mutable device state.
  // The matrix is the already validated/eliminated physical HMM system.
  virtual DiffusionLinearResult solve(const DiffusionCsr&,const DiffusionLimits&,
      double absoluteTarget,const std::function<bool()>& cancelled) = 0;
};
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
  std::string executionBackend{"cpu"};
  std::string executionDevice;
  std::string executionFallbackReason;
  bool ok() const { return status == DiffusionStatus::Complete; }
};

// Positive scalar k only, aligned material/contact patches, serial Jacobi-PCG.
// Assembly uses std::map rows and dense per-cell energies; scalability is NOT
// qualified. Optional backward-Euler cell mass is supported; marching/replay
// lives in adaptive_transient.hpp. No tensor k, cut cells or CAD orchestration.
// Local energy follows Droniou et al., HMM/HFV, equations 2.16--2.25:
// https://arxiv.org/pdf/0812.2097 . Boundary/contact energies are explicit terms.
// Failed/cancelled attempts publish no fields or partially assembled system.
enum class DiffusionStage { Validation, Assembly, Setup, Solve, Publication, Complete };
// Optional execution observation only. Called serially when entering a stage; Complete
// terminates successful and refused attempts. No clocks, percentages or solver decisions.
// Observers must not throw or mutate inputs. Absent observers preserve the numeric path.
using DiffusionObserver = std::function<void(DiffusionStage)>;
DiffusionResult solveDiffusion(const DiffusionInput&,
                              const std::function<bool()>& cancelled = {},
                              const DiffusionObserver& observer = {});

} // namespace cryo::conduction::adaptive
