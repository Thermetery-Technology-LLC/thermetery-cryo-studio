// ============================================================================================
// cryo/plate/channels/correlations.hpp — single/two-phase heat-transfer correlations
// (1:1 port of src/engine/plate/channels/correlations.ts).
//
// Verbatim-carry (module golden ≤ 2e-13 rel; non-libm intermediates bit-exact): X_MIN 1e-6
// quality clamp, ReL clamp ≥ 50, Cooper g/mol convention, Froude corrections at Fr < 0.05
// (GW) / < 0.04 (Kandlikar), KANDLIKAR_FFL table + 1.63 fallback, Zuber 0.131 constant.
// ============================================================================================
#pragma once

#include <string>

namespace cryo::plate {

inline constexpr double LAMINAR_NU = 4.36;

double dittusBoelterNu(double Re, double Pr);
double gnielinskiNu(double Re, double Pr);
double singlePhaseNu(double Re, double Pr);
double cooperPoolH(double pr, double mGramsPerMol, double qpp);
double froudeL(double G, double rhoF, double Dh);

// --- Gungor–Winterton (1986) --------------------------------------------------------------

struct GWInput {
  double G{0};        // mass flux, kg/(m²·s)
  double x{0};        // quality (clamped internally into [1e-6, 1−1e-6])
  double Dh{0};       // hydraulic diameter, m
  double qpp{0};      // wall heat flux, W/m²
  double rhoF{0};
  double rhoG{0};
  double muF{0};
  double muG{0};
  double kF{0};
  double PrF{0};      // liquid Prandtl number
  double hfg{0};
  bool horizontal{true};  // apply Froude stratification correction (default true)
};

struct GWFactors {
  double ReL{0};  // G·(1−x)·Dh/muF, clamped ≥ 50
  double hL{0};   // liquid-only Dittus–Boelter coefficient, W/(m²·K)
  double Bo{0};   // boiling number qpp/(G·hfg)
  double Xtt{0};  // Lockhart–Martinelli tt parameter
  double E{0};    // convective enhancement factor (Froude-corrected if horizontal)
  double S{0};    // nucleate suppression factor (Froude-corrected if horizontal)
  double Fr{0};   // liquid Froude number used for the correction
};

GWFactors gwFactors(const GWInput& inp);

struct GungorWintertonInput : GWInput {
  double pr{0};           // reduced pressure P/Pcrit for the Cooper term
  double mGramsPerMol{0}; // molar mass, g/mol (Cooper convention)
};

struct GungorWintertonResult {
  double h{0};
  GWFactors factors;
};

GungorWintertonResult gungorWinterton(const GungorWintertonInput& inp);

// --- Kandlikar (1990) ---------------------------------------------------------------------

/// Fluid-dependent nucleate multiplier Ffl. Unknown fluid ⇒ 1.63 (R134a), fallback=true.
struct KandlikarFflResult {
  double ffl{0};
  bool fallback{false};
};
KandlikarFflResult kandlikarFfl(const std::string& fluid);

/// Convection number Co = ((1−x)/x)^0.8·(rhoG/rhoF)^0.5 (x clamped into (0,1)).
double convectionNumber(double x, double rhoG, double rhoF);

struct KandlikarInput {
  double Co{0};
  double Bo{0};
  double FrL{0};
  double hL{0};
  double ffl{0};
  bool horizontal{true};
};

struct KandlikarResult {
  double h{0};
  double convective{0};
  double nucleate{0};
};

KandlikarResult kandlikar(const KandlikarInput& inp);

/// Zuber (1959) critical heat flux, W/m² (0.131 constant).
double zuberCHF(double rhoF, double rhoG, double hfg, double sigma);

// --- Natural convection — Churchill–Chu (1975) / McAdams / Lloyd–Moran (E7α, D-E7-6) -------
// 1:1 port of src/engine/plate/channels/correlations.ts. Used by the dry-ice bath
// natural-convection closure; properties are evaluated at the FILM temperature (D-E7-5).

/// Rayleigh number Ra = g·β·ΔT·Lc³·Pr / ν² (g = 9.81). Non-positive dT/Lc/ν ⇒ 0.
double rayleigh(double beta, double dT, double Lc, double Pr, double nu);

/// Churchill–Chu (1975) all-Ra vertical-plate Nusselt number
///   Nu = {0.825 + 0.387·Ra^(1/6) / [1 + (0.492/Pr)^(9/16)]^(8/27)}². Ra ≤ 0 ⇒ 0.825².
double churchillChuVerticalNu(double Ra, double Pr);

/// Horizontal-plate natural-convection Nu (McAdams / Lloyd–Moran): hot-face-up
/// 0.54·Ra^(1/4) (Ra ≤ 1e7) / 0.15·Ra^(1/3) (Ra > 1e7); hot-face-down 0.27·Ra^(1/4). Ra ≤ 0 ⇒ 0.
double horizontalPlateNu(double Ra, bool faceUp);

}  // namespace cryo::plate
