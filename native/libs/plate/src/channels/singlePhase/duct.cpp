// ============================================================================================
// duct.cpp — single-phase duct-shape and entrance correlations (E18 spec 2D, step 2D.1).
// Model, sources and validity ranges: see the banner of cryo/plate/channels/singlePhase/duct.hpp.
// Native only (no web twin, by policy). Pure functions, fixed evaluation order, double only.
// ============================================================================================
#include "cryo/plate/channels/singlePhase/duct.hpp"

#include <algorithm>  // std::sort, std::min, std::max, std::lower_bound, std::binary_search
#include <cmath>      // std::sqrt, std::cbrt, std::pow, std::isfinite, std::floor
#include <cstdint>
#include <limits>
#include <utility>    // std::pair
#include <vector>

#include "cryo/cycle/lineLoss.hpp"               // churchillF
#include "cryo/plate/channels/correlations.hpp"  // gnielinskiNu

namespace cryo::plate {

namespace {

constexpr double kPi = 3.141592653589793;
constexpr double kCircleGamma = kPi / 4;  // A/Dh^2 of a circle

/// 1 + c1 a + c2 a^2 + c3 a^3 + c4 a^4 + c5 a^5, in Horner form.
double poly5(double a, double c1, double c2, double c3, double c4, double c5) {
  return 1 + a * (c1 + a * (c2 + a * (c3 + a * (c4 + a * c5))));
}

/// x^(2/3) for x >= 0.
double pow23(double x) {
  const double c = std::cbrt(x);
  return c * c;
}

/// Weight of the developing-flow term: 1 laminar, 0 turbulent, linear in Re between.
double laminarWeight(double Re) {
  if (Re <= kDuctReLaminar) return 1.0;
  if (Re >= kDuctReTurbulent) return 0.0;
  return (kDuctReTurbulent - Re) / (kDuctReTurbulent - kDuctReLaminar);
}

}  // namespace

// Shah and London (1978), rectangular ducts, fully developed laminar flow, 0 <= alpha <= 1.
double ductRectFReD(double alpha) {
  return 96 * poly5(alpha, -1.3553, 1.9467, -1.7012, 0.9564, -0.2537);
}
double ductRectNuH1(double alpha) {
  return 8.235 * poly5(alpha, -2.0421, 3.0853, -2.4765, 1.0578, -0.1861);
}
double ductRectNuT(double alpha) {
  return 7.541 * poly5(alpha, -2.610, 4.970, -5.119, 2.702, -0.548);
}

DuctShape ductShapeFromGamma(double areaC, double gamma) {
  DuctShape s;
  s.areaC = areaC;
  s.gamma = gamma;
  if (gamma >= 1) {
    // Rectangle: gamma = (1 + alpha)^2 / (4 alpha). The smaller root, written without the
    // cancellation of 2 gamma - 1 - 2 sqrt(gamma^2 - gamma) (the two roots multiply to 1).
    // gamma = +inf is the parallel-plate limit, alpha = 0.
    s.alpha =
        std::isfinite(gamma) ? 1 / (2 * gamma - 1 + 2 * std::sqrt(gamma * gamma - gamma)) : 0.0;
    s.fReD = ductRectFReD(s.alpha);
    s.nuH1 = ductRectNuH1(s.alpha);
    s.nuT = ductRectNuT(s.alpha);
    return s;
  }
  // pi/4 <= gamma < 1: between the square and the circle; below pi/4 (and for a NaN or
  // non-positive gamma) the circle's values.
  double t = 1.0;
  if (std::isfinite(gamma) && gamma > 0) t = std::min(1.0, (1 - gamma) / (1 - kCircleGamma));
  const double fSq = ductRectFReD(1.0);
  const double hSq = ductRectNuH1(1.0);
  const double tSq = ductRectNuT(1.0);
  s.alpha = 1.0;
  // (1 - t) v_square + t v_circle: exact at both ends (t = 0 square, t = 1 circle).
  s.fReD = (1 - t) * fSq + t * kDuctFReDCircle;
  s.nuH1 = (1 - t) * hSq + t * kDuctNuH1Circle;
  s.nuT = (1 - t) * tSq + t * kDuctNuTCircle;
  return s;
}

namespace {

/// Dh_c: the median of the per-bin Dh (mean of the two middle values for an even count).
double medianDh(const ChannelBins& bins) {
  std::vector<double> dh(bins.Dh);
  std::sort(dh.begin(), dh.end());
  const std::size_t n = dh.size();
  if (n == 0) return 0.0;
  return (n % 2 == 1) ? dh[n / 2] : 0.5 * (dh[n / 2 - 1] + dh[n / 2]);
}

/// The shape for a measured A_c and gamma; branched ⇒ the square's values with the measured A_c
/// and gamma (leg counting fragments on branched cavities, spec 2D).
DuctShape shapeOf(const ChannelBins& bins, double areaC, double gamma) {
  if (bins.branched) {
    DuctShape s = ductShapeFromGamma(areaC, 1.0);
    s.gamma = gamma;
    return s;
  }
  return ductShapeFromGamma(areaC, gamma);
}

/// Disjoint-set root with path halving.
int32_t findRoot(std::vector<int32_t>& parent, int32_t a) {
  while (parent[static_cast<std::size_t>(a)] != a) {
    parent[static_cast<std::size_t>(a)] =
        parent[static_cast<std::size_t>(parent[static_cast<std::size_t>(a)])];
    a = parent[static_cast<std::size_t>(a)];
  }
  return a;
}

}  // namespace

double ductChannelDh(const ChannelBins& bins) { return medianDh(bins); }

DuctShape ductShapeFromBins(const ChannelBins& bins, double extraLength) {
  const double length = bins.L + extraLength;
  const double areaC = length > 0 ? bins.volume / length : 0.0;
  const double dhC = medianDh(bins);
  const double gamma =
      dhC > 0 ? areaC / (dhC * dhC) : std::numeric_limits<double>::quiet_NaN();
  return shapeOf(bins, areaC, gamma);
}

DuctSection ductSectionFromVoxels(const ChannelGeodesicInput& input, const ChannelBins& bins) {
  const int64_t nx = input.nx;
  const int64_t ny = input.ny;
  const int64_t nz = input.nz;
  const double dx = input.dx;
  DuctSection out;
  if (!(dx > 0) || nx <= 0 || ny <= 0 || nz <= 0 || bins.sOfCell.size() != input.cells.size())
    return out;

  // The port regions: every inlet and outlet cell (the geodesic seeds and the outlet mouth).
  std::vector<int32_t> ports(input.inletCells);
  ports.insert(ports.end(), input.outletCells.begin(), input.outletCells.end());
  std::sort(ports.begin(), ports.end());

  // (station, linear index) of every non-port cell with a finite geodesic distance. A station is
  // one value of round(s/dx): cells within one voxel of each other along the geodesic. On an
  // axis-aligned straight run each column of cells puts exactly one cell into each station.
  std::vector<std::pair<int64_t, int32_t>> keyed;
  keyed.reserve(input.cells.size());
  for (std::size_t p = 0; p < input.cells.size(); ++p) {
    const double s = bins.sOfCell[p];
    if (!std::isfinite(s)) continue;
    const int32_t lin = input.cells[p];
    if (std::binary_search(ports.begin(), ports.end(), lin)) continue;
    keyed.emplace_back(static_cast<int64_t>(std::floor(s / dx + 0.5)), lin);
  }
  std::sort(keyed.begin(), keyed.end());

  std::vector<double> areas;
  std::vector<int64_t> parts;
  std::vector<int32_t> members;
  std::vector<int32_t> parent;
  const int64_t nxny = nx * ny;
  std::size_t a = 0;
  while (a < keyed.size()) {
    std::size_t b = a;
    while (b < keyed.size() && keyed[b].first == keyed[a].first) ++b;
    // members: this station's linear indices, ascending (the sort's second key).
    members.clear();
    for (std::size_t q = a; q < b; ++q) members.push_back(keyed[q].second);
    const int32_t m = static_cast<int32_t>(members.size());
    parent.resize(static_cast<std::size_t>(m));
    for (int32_t q = 0; q < m; ++q) parent[static_cast<std::size_t>(q)] = q;
    // Connected parts, 26-neighbour connectivity: a one-voxel shell of a chamfer distance is
    // connected through edges and corners; legs with a fin of one voxel or more between them
    // are not.
    int64_t count = m;
    for (int32_t q = 0; q < m; ++q) {
      const int64_t lin = members[static_cast<std::size_t>(q)];
      const int64_t i = lin % nx;
      const int64_t j = (lin / nx) % ny;
      const int64_t k = lin / nxny;
      for (int64_t dk = -1; dk <= 1; ++dk) {
        for (int64_t dj = -1; dj <= 1; ++dj) {
          for (int64_t di = -1; di <= 1; ++di) {
            if (di == 0 && dj == 0 && dk == 0) continue;
            const int64_t ni = i + di, nj = j + dj, nk = k + dk;
            if (ni < 0 || ni >= nx || nj < 0 || nj >= ny || nk < 0 || nk >= nz) continue;
            const int64_t nLin = ni + nx * nj + nxny * nk;
            if (nLin <= lin) continue;  // each pair once
            const auto it = std::lower_bound(members.begin(), members.end(),
                                             static_cast<int32_t>(nLin));
            if (it == members.end() || *it != nLin) continue;
            const int32_t ra = findRoot(parent, q);
            const int32_t rb = findRoot(parent, static_cast<int32_t>(it - members.begin()));
            if (ra != rb) {
              parent[static_cast<std::size_t>(std::max(ra, rb))] = std::min(ra, rb);
              --count;
            }
          }
        }
      }
    }
    areas.push_back(static_cast<double>(m) * dx * dx);
    parts.push_back(count);
    a = b;
  }

  out.stations = static_cast<int64_t>(areas.size());
  if (out.stations < kDuctMinStations) return out;  // too short: the caller keeps V/(L + extra)
  std::sort(areas.begin(), areas.end());
  std::sort(parts.begin(), parts.end());
  const std::size_t n = areas.size();
  out.areaC = (n % 2 == 1) ? areas[n / 2] : 0.5 * (areas[n / 2 - 1] + areas[n / 2]);
  // The lower median, so N stays a count of legs.
  out.legs = static_cast<double>(parts[(n - 1) / 2]);
  out.measured = true;
  return out;
}

DuctShape ductShapeFromSection(const ChannelBins& bins, double extraLength,
                               const DuctSection& section) {
  // Fewer than three stations between the ports: no section to take a median of, so the
  // channel keeps spec 2D's volume / (L + extraLength) and one leg.
  if (!section.measured) return ductShapeFromBins(bins, extraLength);
  const double areaC = section.areaC;
  const double legs = section.legs > 0 ? section.legs : 1.0;
  const double dhC = medianDh(bins);
  // One leg's shape: A_c / N is one leg's section, and the binned Dh is one leg's already.
  const double gamma =
      dhC > 0 ? (areaC / legs) / (dhC * dhC) : std::numeric_limits<double>::quiet_NaN();
  DuctShape s = shapeOf(bins, areaC, gamma);
  s.legs = legs;
  return s;
}

double ductFullyDevelopedFriction(double Re, double Dh, const DuctShape& shape) {
  // Jones (1976) laminar-equivalent Reynolds number; Churchill (1977) carries its own Re floor.
  const double reStar = Re * (kDuctFReDCircle / shape.fReD);
  return cryo::cycle::churchillF(reStar, kDuctRoughness / Dh);
}

double ductApparentFrictionProduct(double x, double Re, double Dh, const DuctShape& shape) {
  if (!(x > 0) || !(Re > 0)) return 0.0;
  const double fFd = ductFullyDevelopedFriction(Re, Dh, shape);
  const double dev = kDuctDevelopingC * laminarWeight(Re);
  const double devTerm = dev * dev * x * Dh / Re;
  const double fdTerm = fFd * x;
  return std::sqrt(devTerm + fdTerm * fdTerm);
}

double ductPortLossDP(double Gc, double rhoIn, double rhoOut) {
  const double g2 = Gc * Gc;
  return kPortKEntrance * g2 / (2 * rhoIn) + kPortKExit * g2 / (2 * rhoOut);
}

double ductLevequeNu(double Re, double Pr, const DuctShape& shape, double Dh, double xA,
                     double xB) {
  if (!(Re > 0) || !(Pr > 0) || !(Dh > 0)) return 0.0;
  if (!(xB > 0)) return std::numeric_limits<double>::infinity();
  const double coeff =
      kDuctLevequeH * std::cbrt(shape.fReD / kDuctFReDCircle) * std::cbrt(Dh * Re * Pr);
  const double a = std::max(0.0, xA);
  if (!(xB > a)) return coeff / std::cbrt(xB);  // local value at x_b
  // Bin mean of x^(-1/3) over [a, x_b]: 1.5 (x_b^(2/3) - a^(2/3)) / (x_b - a).
  return coeff * (1.5 * (pow23(xB) - pow23(a)) / (xB - a));
}

double ductLaminarNu(double Re, double Pr, const DuctShape& shape, double Dh, double xA,
                     double xB) {
  const double lev = ductLevequeNu(Re, Pr, shape, Dh, xA, xB);
  if (!std::isfinite(lev)) return lev;
  return std::pow(std::pow(shape.nuH1, kDuctNuBlendN) + std::pow(lev, kDuctNuBlendN),
                  1 / kDuctNuBlendN);
}

namespace {

/// The Re branches of the single-phase Nu over a laminar term: laminar(Re') is the laminar Nu at
/// Re'. singlePhaseDuctNu and singlePhaseDuctNuDeveloped both go through it, so the transition
/// blend and the turbulent maximum cannot drift apart between them.
template <class Laminar>
double blendDuctNu(double Re, double Pr, const Laminar& laminar) {
  if (Re <= kDuctReLaminar) return laminar(Re);
  const double nL = laminar(kDuctReLaminar);
  // The entrance singularity (x_b <= 0) gives +inf on every Re branch; the rewritten blend below
  // would turn it into inf - inf = NaN, so it returns here.
  if (!std::isfinite(nL)) return nL;
  if (Re <= kDuctReTurbulent) {
    const double t = (Re - kDuctReLaminar) / (kDuctReTurbulent - kDuctReLaminar);
    // (1 - t) N_L + t max(N_L, Gn(4000)), written as N_L + t (max - N_L): the same value, exact at
    // t = 0 and with no rounding wiggle when the max is N_L, so the blend is nondecreasing in t.
    return nL + t * (std::max(nL, gnielinskiNu(kDuctReTurbulent, Pr)) - nL);
  }
  return std::max(gnielinskiNu(Re, Pr), nL);
}

}  // namespace

double singlePhaseDuctNu(double Re, double Pr, const DuctShape& shape, double Dh, double xA,
                         double xB) {
  return blendDuctNu(Re, Pr, [&](double re) { return ductLaminarNu(re, Pr, shape, Dh, xA, xB); });
}

double singlePhaseDuctNuDeveloped(double Re, double Pr, const DuctShape& shape) {
  return blendDuctNu(Re, Pr, [&](double) { return shape.nuH1; });
}

}  // namespace cryo::plate
