// ============================================================================================
// bath_sat_table.cpp — E7ε embedded saturation-table twin. Byte-mirror of the Novec 649 node
// arrays in src/engine/plate/bath/bathSatTable.ts (CoolProp 6.6.0 HEOS EOS captured at the
// tabulated pressures; 101325 Pa an exact node). Transport (μ, k) and surface tension σ are
// unavailable in this CoolProp build ⇒ those columns are 0 (the nucleatePool closure reads none
// of them — Cooper needs only pr + M; σ = 0 ⇒ Zuber CHF omitted, D-E7-21).
// ============================================================================================
#include "bath_sat_table.hpp"

#include <vector>

#include "bath_fluids.hpp"  // bathFluidUsesTable — the registry-source gate (mirror bathSatTable.ts)

namespace cryo::plate {

namespace {

// Novec 649 (3M / FK-5-1-12, CAS 756-13-8). BYTE-IDENTICAL to bathSatTable.ts.
const std::vector<double> kNovecP = {40530, 60000, 80000, 101325, 130000, 160000, 202650};
const std::vector<double> kNovecTsat = {
    298.2237103656995, 307.9291604597439, 315.56644406841616, 322.2016497282918, 329.5821084669597,
    336.0545801104237, 343.8044263500153};
const std::vector<double> kNovecRhoF = {
    1602.0195543494353, 1572.34445183406, 1548.3447999139562, 1526.968063011764, 1502.5457333026163,
    1480.504238113053, 1453.2491757496164};
const std::vector<double> kNovecRhoG = {
    5.345484882124881, 7.751347366907212, 10.192655140544332, 12.777965762320946, 16.24205370609731,
    19.86540707736144, 25.035523461258187};
const std::vector<double> kNovecHF = {
    227489.57110280855, 238225.1161951231, 246724.1337806422, 254150.15538383342, 262461.89277716423,
    269800.5685702359, 278654.859929698};
const std::vector<double> kNovecHG = {
    322309.0401929717, 330327.5522464465, 336630.0620344425, 342097.68991456064, 348167.47179477214,
    353476.65651357337, 359810.57012740866};
const std::vector<double> kNovecCpF = {
    1102.3343212691316, 1109.1244731600939, 1115.4502278227187, 1121.6666193633048, 1129.4021822998864,
    1136.941376633498, 1146.9818935209996};

constexpr double kNovecPcrit = 1869027.1118194854;  // Pa
constexpr double kNovecTcrit = 441.81001489490177;  // K
constexpr double kNovecM = 0.3160438;               // kg/mol

cryo::SatTable novec649SatTable() {
  const std::size_t n = kNovecP.size();
  const std::vector<double> zeros(n, 0.0);  // transport + σ unavailable in this build
  cryo::SatTable t;
  t.fluid = "Novec649";
  t.Pcrit = kNovecPcrit;
  t.Tcrit = kNovecTcrit;
  t.molarMass = kNovecM;
  t.P = kNovecP;
  t.Tbubble = kNovecTsat;
  t.Tdew = kNovecTsat;
  t.hF = kNovecHF;
  t.hG = kNovecHG;
  t.rhoF = kNovecRhoF;
  t.rhoG = kNovecRhoG;
  t.muF = zeros;
  t.muG = zeros;
  t.kF = zeros;
  t.kG = zeros;
  t.cpF = kNovecCpF;
  t.cpG = zeros;
  t.sigma = zeros;
  return t;
}

}  // namespace

std::optional<cryo::SatTable> bathSatTableFor(const std::string& fluid) {
  // 1:1 with the web bathSatTable.ts: gate on the registry source FIRST (review parity#2). Without
  // this, a future edit flipping Novec649.source to 'coolprop' in only one place would silently
  // split the engines — web falls through to CoolProp, native keeps returning the embedded table.
  if (!bathFluidUsesTable(fluid)) return std::nullopt;
  if (fluid == "Novec649") return novec649SatTable();
  return std::nullopt;
}

}  // namespace cryo::plate
