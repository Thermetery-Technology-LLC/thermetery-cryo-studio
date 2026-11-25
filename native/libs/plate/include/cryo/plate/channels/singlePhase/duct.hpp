// ============================================================================================
// cryo/plate/channels/singlePhase/duct.hpp — single-phase duct-shape and entrance correlations
// (E18 spec 2D, step 2D.1; decisions D-E18-5 and D-E18-6). NATIVE ONLY: the web engine keeps the
// round-pipe friction and the fully developed Nu = 4.36 (D-E7-8), by policy.
//
// One DuctShape per channel, built once by the orchestrator from the binned geometry:
//   A_c = volume / (L + extraLength)   (ductShapeFromBins: spec 2D's rule; Adaptive, where L is
//                                       the CAD length between full-mouth ports, keeps it)
//   Dh_c = median(bins.Dh)             (independent of the ds/dx ratio)
//   gamma = A_c / Dh_c^2               (rectangle: (1 + alpha)^2 / (4 alpha); circle: pi/4)
// E18 2D.8 ([F] ruling 44, D-E18-6), ductShapeFromSection with the DuctSection of the channel:
//   Uniform: A_c = the median area of the stations between the port regions (a station is the
//            channel's non-port cells with one value of round(s/dx), its area count * dx^2), so
//            neither the depth of a port box nor the layer count of a bin enters it;
//   N      = the median number of 26-connected parts of those stations (parallel legs);
//   gamma  = (A_c / N) / Dh_c^2        (one leg's shape; Dh_c is one leg's already)
//   G_c    = mdot / A_c                (each leg's flux under an equal split)
//   fewer than three stations: A_c = volume / (L + extraLength) and N = 1, as before.
//   gamma >= 1: alpha = 2 gamma - 1 - 2 sqrt(gamma^2 - gamma), evaluated in the cancellation-free
//               form 1 / (2 gamma - 1 + 2 sqrt(gamma^2 - gamma)) (the two roots multiply to 1);
//   gamma <  1: no rectangle exists; alpha stays 1 and fReD, nuH1, nuT run linearly from the
//               square's values (gamma = 1) to the circle's (gamma <= pi/4).
//   branched channels take the square's alpha and values (leg counting fragments; A_c and gamma
//   keep the measured numbers).
// Per-bin A and Dh are NOT touched by the shape: binned area artifacts (empty or doubled bins)
// never enter the shape or a loss coefficient. On Uniform the march and the h field run every bin
// at G_c (SinglePhaseMarchInput::channelFlux, SinglePhaseFieldPack::channelG); Adaptive keeps the
// per-bin flux of its CAD sections.
//
// Correlations (all SI, Darcy friction, Re and Nu on the hydraulic diameter Dh):
//   fRe_D(a)  = 96 (1 - 1.3553a + 1.9467a^2 - 1.7012a^3 + 0.9564a^4 - 0.2537a^5); circle 64
//   Nu_H1(a)  = 8.235 (1 - 2.0421a + 3.0853a^2 - 2.4765a^3 + 1.0578a^4 - 0.1861a^5); circle 4.364
//   Nu_T(a)   = 7.541 (1 - 2.610a + 4.970a^2 - 5.119a^3 + 2.702a^4 - 0.548a^5); circle 3.657
//               (Shah and London 1978, rectangular ducts, 0 <= a <= 1)
//   Re*       = Re 64 / fRe_D; f_fd = churchillF(Re*, 1.5e-6 / Dh)   (Jones 1976; Churchill 1977)
//   F(x)      = x f_app = sqrt(13.76^2 w^2 x Dh / Re + (f_fd x)^2),
//               w = 1 (Re <= 2300), 0 (Re >= 4000), linear between
//               (Muzychka and Yovanovich 2009, Fanning 3.44 = Darcy 13.76 / 4, n = 2);
//               friction between x_a and x_b: (F(x_b) - F(x_a)) G^2 / (2 rho Dh)
//   ports     = 0.5 G_c^2 / (2 rho_in) + 1.0 G_c^2 / (2 rho_out), G_c = mdot / A_c
//               (Crane TP-410: sharp entrance from a plenum 0.5, exit into a plenum 1.0)
//   Nu_Lev    = 1.302 (fRe_D/64)^(1/3) (Dh Re Pr)^(1/3) 1.5 (x_b^(2/3) - x_a^(2/3)) / (x_b - x_a)
//               (bin mean of the Leveque H asymptote scaled by wall shear; 1.302 circle,
//               1.490 parallel plates)
//   Nu_lam    = (Nu_H1^5 + Nu_Lev^5)^(1/5)   (n = 5, Muzychka and Yovanovich 2004)
//   Re <= 2300: Nu_lam(Re); 2300 < Re <= 4000: (1 - t) N_L + t max(N_L, Gnielinski(4000, Pr)),
//   t = (Re - 2300)/1700, N_L = Nu_lam(2300); Re > 4000: max(Gnielinski(Re, Pr), N_L).
//   Nu_dev    = the same branches with N_L = Nu_H1 (Nu_lam far downstream; E18 2D.8 amendment,
//               singlePhaseDuctNuDeveloped): the h of the walls of the inlet port region on
//               Uniform, h = Nu_dev k / Dh_c at Re = G_c Dh_c / mu and bin 0's properties.
// Nu_H1 is the fully developed point value: metal walls equalise the wall temperature around
// the perimeter. h stays wall-independent. Turn, header, contraction and expansion losses are not
// modelled (D-E18-5, follow-up 2D-B), so the pressure drop is a lower bound for serpentine and
// manifold plates.
//
// Determinism: pure functions of their arguments, fixed evaluation order, double only (no long
// double, D-E17-12), no clocks or randomness.
// ============================================================================================
#pragma once

#include "cryo/plate/channels/geodesic.hpp"  // ChannelBins

namespace cryo::plate {

/// One channel's duct shape, built once per channel (ductShapeFromBins).
struct DuctShape {
  double areaC{0};  ///< Channel flow area A_c = volume / (L + extraLength), m².
  double gamma{0};  ///< Shape factor A_c / Dh_c², Dh_c = median of bins.Dh (circle π/4).
  double alpha{0};  ///< Equivalent rectangle aspect ratio, short over long side, (0, 1].
  double fReD{0};   ///< Fully developed laminar Darcy f·Re.
  double nuH1{0};   ///< Fully developed laminar Nu, H1 wall condition.
  double nuT{0};    ///< Fully developed laminar Nu, T wall condition.
  /// E18 2D.8: N, the parallel legs the shape was taken over (gamma = (A_c/N)/Dh_c²); 1 for one
  /// duct and for every shape built without a DuctSection. Trailing, default 1.
  double legs{1};
};

/// E18 2D.8 ([F] ruling 44): the section between the port regions and the leg count of one
/// channel, measured from the stations of its cells (see the banner).
struct DuctSection {
  double areaC{0};       ///< Median station area, m² (all legs together).
  double legs{1};        ///< N: lower median of the stations' connected-part counts (a count).
  int64_t stations{0};   ///< Stations that held cells.
  /// false ⇒ fewer than kDuctMinStations stations: the shape keeps volume / (L + extraLength)
  /// and N = 1 (a channel too short to have a section between its ports).
  bool measured{false};
};

/// The fewest stations a measured section needs.
inline constexpr int64_t kDuctMinStations = 3;

// --- Model constants ------------------------------------------------------------------------
inline constexpr double kDuctFReDCircle = 64.0;     ///< Circle, Darcy f·Re.
inline constexpr double kDuctNuH1Circle = 4.364;    ///< Circle, Nu_H.
inline constexpr double kDuctNuTCircle = 3.657;     ///< Circle, Nu_T.
inline constexpr double kDuctReLaminar = 2300.0;    ///< Laminar end of the transition blend.
inline constexpr double kDuctReTurbulent = 4000.0;  ///< Turbulent end of the transition blend.
inline constexpr double kDuctRoughness = 1.5e-6;    ///< Absolute wall roughness for f_fd, m.
inline constexpr double kDuctDevelopingC = 13.76;   ///< Darcy developing-flow coefficient.
inline constexpr double kDuctLevequeH = 1.302;      ///< Circle local Leveque coefficient, H.
inline constexpr double kDuctNuBlendN = 5.0;        ///< Nu_H1 / Leveque blending exponent.
inline constexpr double kPortKEntrance = 0.5;       ///< Plenum to channel, sharp entrance.
inline constexpr double kPortKExit = 1.0;           ///< Channel to plenum, exit.

// --- Stated uncertainty (fractions) and the tooltip text the results panel shows -------------
inline constexpr double kDuctHUncertaintyUp = 0.05;    ///< True h up to 5 % above the model.
inline constexpr double kDuctHUncertaintyDown = 0.20;  ///< True h up to 20 % below (Nu_T/Nu_H1).
inline constexpr double kDuctFrictionUncertainty = 0.15;     ///< Friction ±15 %.
inline constexpr double kDuctPortUncertainty = 0.50;         ///< Port losses ±50 %.
inline constexpr double kDuctTransitionUncertainty = 0.25;   ///< Re 2300–4000, ±25 %.
inline constexpr const char* kDuctModelTooltip =
    "Single-phase h uses the laminar Nusselt number for the channel's duct shape and thermal "
    "entrance length (Shah and London 1978; Lévêque entrance term blended as in Muzychka and "
    "Yovanovich), and friction includes developing flow and the inlet and outlet port losses. "
    "Uncertainty: h +5 %/-20 % (one-sided heating in a low-conductivity plate can fall below "
    "that), friction ±15 %, port losses ±50 %, transition Re 2300–4000 ±25 %. Turn and header "
    "losses are not included, so ΔP is a lower bound for serpentine and manifold plates.";

// --- Fully developed laminar values of a rectangle, 0 <= alpha <= 1 --------------------------
double ductRectFReD(double alpha);
double ductRectNuH1(double alpha);
double ductRectNuT(double alpha);

/// The shape for a given channel area and shape factor (the gamma rules above). gamma = +∞ is
/// the parallel-plate limit (alpha = 0); a NaN or non-positive gamma gives the circle's values.
DuctShape ductShapeFromGamma(double areaC, double gamma);

/// Dh_c, the channel's hydraulic diameter: the median of bins.Dh (mean of the two middle values
/// for an even count; 0 for no bins). The shape's gamma is taken over it.
double ductChannelDh(const ChannelBins& bins);

/// The channel's shape from its binned geometry (see the banner). extraLength: dx on Uniform,
/// 0 on Adaptive. branched ⇒ the square's alpha and values.
DuctShape ductShapeFromBins(const ChannelBins& bins, double extraLength);

/// E18 2D.8: the Uniform channel's section and leg count from its voxel cells. `input` is the
/// geodesic input the bins were built from (grid, cells, inlet and outlet port cells) and
/// `bins.sOfCell` the geodesic distance of each cell. Port cells and unreachable cells (s = +inf)
/// belong to no station; a station is the remaining cells with one value of round(s/dx), with
/// area count * dx^2 and its parts counted with 26-neighbour connectivity. areaC is the median
/// station area (mean of the two middles), legs the lower median part count.
DuctSection ductSectionFromVoxels(const ChannelGeodesicInput& input, const ChannelBins& bins);

/// E18 2D.8: the shape from a measured section: A_c = section.areaC, gamma = (A_c/N)/Dh_c²,
/// legs = N; branched ⇒ the square's values. An unmeasured section (fewer than three stations)
/// gives ductShapeFromBins(bins, extraLength) with legs 1.
DuctShape ductShapeFromSection(const ChannelBins& bins, double extraLength,
                               const DuctSection& section);

// --- Friction -------------------------------------------------------------------------------

/// Fully developed Darcy friction factor f_fd = churchillF(Re·64/fRe_D, 1.5e-6/Dh) (equals
/// fRe_D/Re in laminar flow). Re ≤ 0 ⇒ churchillF's own Re floor applies.
double ductFullyDevelopedFriction(double Re, double Dh, const DuctShape& shape);

/// Apparent friction product F(x) = x·f_app(x), m, at distance x from the channel inlet, with
/// the bin's Re and Dh. F(0) = 0 and F is finite at x = 0; x ≤ 0 or Re ≤ 0 ⇒ 0. The friction
/// pressure drop between x_a and x_b is (F(x_b) − F(x_a))·G²/(2·ρ·Dh).
double ductApparentFrictionProduct(double x, double Re, double Dh, const DuctShape& shape);

/// Port losses with a plenum at each port, Pa: K_in·G_c²/(2ρ_in) + K_out·G_c²/(2ρ_out).
double ductPortLossDP(double Gc, double rhoIn, double rhoOut);

// --- Heat transfer --------------------------------------------------------------------------

/// Bin-mean Leveque Nu over [x_a, x_b] (m from the inlet). x_b ≤ x_a ⇒ the local value at x_b;
/// x_b ≤ 0 ⇒ +∞ (the entrance singularity). Re, Pr or Dh ≤ 0 ⇒ 0.
double ductLevequeNu(double Re, double Pr, const DuctShape& shape, double Dh, double xA,
                     double xB);

/// Laminar bin-mean Nu: (Nu_H1^5 + Nu_Lev^5)^(1/5).
double ductLaminarNu(double Re, double Pr, const DuctShape& shape, double Dh, double xA,
                     double xB);

/// Single-phase bin-mean Nu with the laminar entrance, the 2300–4000 transition and the
/// Gnielinski turbulent branch floored by the laminar entrance value (see the banner).
double singlePhaseDuctNu(double Re, double Pr, const DuctShape& shape, double Dh, double xA,
                         double xB);

/// E18 2D.8 amendment: Nu_dev, the value singlePhaseDuctNu tends to far downstream at the same Re
/// and Pr (the Leveque term vanishes): Nu_H1 in laminar flow; in the transition and in turbulent
/// flow the same blend and the same maximum, with the laminar term at Nu_H1. The Uniform h field
/// gives it to the walls of the inlet port region (SinglePhaseFieldPack::inletPortFace).
double singlePhaseDuctNuDeveloped(double Re, double Pr, const DuctShape& shape);

}  // namespace cryo::plate
