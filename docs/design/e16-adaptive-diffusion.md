# E16 γ — box-only hybrid diffusion candidate

2026-10-31. `adaptive_diffusion.hpp/.cpp` implements a CPU numerical candidate on the
geometry-independent partition from [e16-adaptive-mesh.md](e16-adaptive-mesh.md).
It is not connected to `simulatePlate`, does not classify CAD, and does not make the saved
Adaptive mode executable. Neither β nor γ [F] closes on these tests.

## Choice and mathematical definition

A coarse/fine face generally has cell centres displaced tangentially as well as normally.
For the affine field `T(x,y,z)=y`, the exact normal heat flux across an x-normal patch is zero.
A two-point law using only the two cell temperatures can produce nonzero flux. Opposite signed
assembly would conserve that erroneous exchange. The candidate therefore tests a hybrid
cell/face energy rather than assuming pairwise conservation proves consistency.

The primary reference is Droniou, Eymard, Gallouët and Herbin,
[A unified approach to Mimetic Finite Difference, Hybrid Finite Volume and Mixed Finite Volume methods](https://arxiv.org/pdf/0812.2097),
especially its hybrid construction and stabilization. The implemented scalar specialization
below is our explicit candidate; the paper does not certify this implementation, arbitrary CAD,
its floating-point behavior or Cryo Studio's coolant closures.

For a cell K, use cell temperature and one trace temperature for each incident physical patch.
Let cell volume, patch area, outward normal, cell centre and patch centre define
`g_K=\frac{1}{V_K}\sum_f A_f(T_f-T_K)n_{Kf}` and
`r_{Kf}=T_f-T_K-g_K\cdot(x_f-x_K)`.
With positive scalar cell conductivity and positive perpendicular centre-to-plane distance,
the local energy is
`E_K=\frac12 k_K V_K\lVert g_K\rVert^2+\frac12\sum_f\frac{k_K A_f}{d_{Kf}}r_{Kf}^2`.

Both terms are assembled as symmetric outer products. Stabilization vanishes on affine data
when the mesh moment identity holds. The implementation validates closed side coverage and
`\sum_f A_f n_{Kf}(x_f-x_K)^T=V_K I` before accepting the local construction.

Perfect contact shares a trace. Finite positive area-specific resistance uses separate traces
with `E_f=\frac{A_f}{2R_f^{\prime\prime}}(T_f^a-T_f^b)^2`.
Resistance inputs here use SI kelvin square metres per watt; legacy presentation resistance
units are not reused implicitly. Robin boundaries add
`E_f^{\mathrm{Robin}}=\frac12 h_f A_f(T_f-T_{\mathrm{reservoir},f})^2`.
Prescribed Dirichlet traces are eliminated exactly from the free equations. Cell power is a
signed input in watts. A component with no Dirichlet or positive Robin anchor is refused;
the solver does not invent a reference temperature.

Physical outward patch heat is evaluated separately from each cell's same local energy:
`q_{Kf}=-\frac{\partial E_K}{\partial T_f}`.
The publication code does not manufacture the second side by negating the first. Interior
imbalance, cell source balance, Robin exchange and contact jumps are measured against these
independent derivatives. Iterative residual and conservation errors remain observable.

## CPU implementation and resources

The candidate retains cell and trace unknowns, builds deterministic sparse rows from bounded
local energies, eliminates prescribed values and solves with serial Jacobi-PCG. The exported
CSR includes the actual free system and full-DOF mapping for verification. A recomputed true
residual must satisfy the requested absolute/relative tolerance before publication. Loss of
finite positive curvature, iteration exhaustion or a failed true-residual check produces no
publishable field. No discrete maximum principle or cross-platform byte identity is asserted.

Default candidate limits are 100,000 full DOFs, 2,000,000 sparse entries and 10,000 iterations.
They are explicit prototype budgets, not release capacity claims. Allocation failure and
cancellation produce no partial temperature, flux, fingerprint or matrix publication. Sparse
map assembly and Jacobi conditioning are not qualified for large cold plates. The implementation
stores additional face unknowns; leaf count alone is not a fair comparison with the legacy
one-temperature-per-solid-voxel system.

Inputs require a complete dyadic box partition. Validation checks hierarchy coverage and
nonoverlap, physical bounds, face incidences/overlaps/areas, face balance, geometric moments,
finite positive conductivity and valid boundary/contact fields. It does not establish solid/void
topology or ownership for imported components. Tensor conductivity, transient mass, cut cells,
nonlinear property changes and channel coupling are outside this candidate.

## Executed candidate checks

The strict isolated C++20 build and integrated `cpu::adaptive_diffusion` test pass. Small
fixtures check bit-symmetric CSR, positive dense-Cholesky pivots, deterministic replay,
oblique affine fields, tangential-only fields, uniform and coarse/fine material/contact slabs,
Robin/source balance, invalid input, unanchored problems, deterministic budgets and cancellation.
Small positive-definiteness checks supplement the energy construction; they are not a proof for
all future geometry/operator variants.

An asymmetric manufactured field uses
`T(x,y,z)=2+x^2+xy+0.3y^2+0.2z`,
constant conductivity and cell power `Q_K=-2.6\,k_K V_K`, with exact values at boundary patch
centres. Three global target levels retain an asymmetric physical refinement region:

| Global target, m | Cells | Volume-weighted cell-centre L2 temperature error, K |
| ---: | ---: | ---: |
| 0.5 | 15 | 0.0258737 |
| 0.25 | 92 | 0.00692659 |
| 0.125 | 568 | 0.00187229 |

The true residuals in those runs were 8.43e-12, 8.69e-11 and 6.67e-11 W. Across the candidate
fixtures, the largest independently evaluated interior flux mismatch was 1.77e-11 W and the
largest cell heat residual was 2.17e-11 W. These are small mathematical verification cases,
not measured cold-plate accuracy, representative resource limits or a certified error estimator.

## Remaining qualification

Before choosing this as the production operator, compare independent refined references and
representative cold plates; qualify conditioning, extreme material/contact contrasts, boundary
placement, resource/cancellation behavior and refinement indicators. Geometry classification,
thin-wall/gap topology, physical patch assignments and coolant transfer must come from their
own β/ε adapters. Dynamic transient regridding remains outside the initial E16 scope.
