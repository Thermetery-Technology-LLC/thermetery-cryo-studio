// correlations.cpp — N4.2 [O] port target. STUB (foundation skeleton).
#include "cryo/plate/channels/correlations.hpp"

namespace cryo::plate {

double dittusBoelterNu(double /*Re*/, double /*Pr*/) { return 0.0; }
double gnielinskiNu(double /*Re*/, double /*Pr*/) { return 0.0; }
double singlePhaseNu(double /*Re*/, double /*Pr*/) { return 0.0; }
double cooperPoolH(double /*pr*/, double /*mGramsPerMol*/, double /*qpp*/) { return 0.0; }
double froudeL(double /*G*/, double /*rhoF*/, double /*Dh*/) { return 0.0; }
GWFactors gwFactors(const GWInput& /*inp*/) { return {}; }
GungorWintertonResult gungorWinterton(const GungorWintertonInput& /*inp*/) { return {}; }
KandlikarFflResult kandlikarFfl(const std::string& /*fluid*/) { return {}; }
double convectionNumber(double /*x*/, double /*rhoG*/, double /*rhoF*/) { return 0.0; }
KandlikarResult kandlikar(const KandlikarInput& /*inp*/) { return {}; }
double zuberCHF(double /*rhoF*/, double /*rhoG*/, double /*hfg*/, double /*sigma*/) { return 0.0; }

}  // namespace cryo::plate
