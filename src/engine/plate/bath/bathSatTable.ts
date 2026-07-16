/**
 * E7ε — embedded saturation tables for nucleatePool bath fluids that cannot ride live CoolProp
 * (D-E7-23 rev). The α `ipaProps.ts` pattern lifted to SATURATION properties: a static,
 * provenance-cited table assembled into the same `SatTable` the pool solve already consumes via
 * `makeSatInterp`. Byte-identical in both engines by construction (hardcoded arrays + shared
 * interpolation — the embedded-IPA parity-test precedent); no runtime CoolProp call, no
 * cross-engine tolerance risk. The native twin (bath_sat_table.{hpp,cpp}) byte-copies these arrays.
 *
 * Novec649 (3M Novec 649 / FK-5-1-12, dodecafluoro-2-methylpentan-3-one, CAS 756-13-8):
 * PROVENANCE — the values are CoolProp 6.6.0 HEOS EOS outputs (`PropsSI` at Q=0/Q=1) captured at
 * the tabulated pressures. CoolProp 6.6.0 has the Novec 649 EOS (Tsat, ρf, ρg, hf, hg, cp, Pcrit
 * 1.869 MPa, Tcrit 441.81 K, M 0.3160438 kg/mol) but NO transport (k, μ) and NO surface tension
 * in this build, so those columns are 0 (the nucleatePool closure reads none of them — Cooper
 * needs only pr + M). σ = 0 ⇒ Zuber CHF evaluates to 0 ⇒ chfRatio omitted (D-E7-21). This is a
 * cited source (CoolProp), NOT an invented table — the descope rule is not triggered. Recorded
 * `correlation30` limitation: Cooper's molar-mass fit ceiling (~200 g/mol) is exceeded ~1.6× by
 * Novec 649 (316) — flagged by COOPER_RANGE and the ε.1 boiling-h sanity band (review physics#4).
 *
 * BAND [40.53, 202.65] kPa (0.4..2.0 × 101.325 kPa) with 101325 Pa an EXACT node (the closed
 * golden reads exact EOS values — makeSatInterp's monotone-Hermite passes through nodes). Below
 * the band low ⇒ BATH_BELOW_FLUID_FLOOR (bath/fluids.ts floor 40530 Pa).
 */
import type { SatTable } from '../../types';
import { bathFluidUsesTable } from './fluids';

/** Novec 649 tabulated pressures, Pa (ascending; 101325 an exact node). */
const NOVEC649_P = [40530, 60000, 80000, 101325, 130000, 160000, 202650];
/** Saturation temperature, K (CoolProp 6.6.0 HEOS; pure ⇒ Tbubble = Tdew = Tsat). */
const NOVEC649_TSAT = [
  298.2237103656995, 307.9291604597439, 315.56644406841616, 322.2016497282918, 329.5821084669597,
  336.0545801104237, 343.8044263500153,
];
/** Saturated-liquid density ρf, kg/m³. */
const NOVEC649_RHOF = [
  1602.0195543494353, 1572.34445183406, 1548.3447999139562, 1526.968063011764, 1502.5457333026163,
  1480.504238113053, 1453.2491757496164,
];
/** Saturated-vapor density ρg, kg/m³. */
const NOVEC649_RHOG = [
  5.345484882124881, 7.751347366907212, 10.192655140544332, 12.777965762320946, 16.24205370609731,
  19.86540707736144, 25.035523461258187,
];
/** Saturated-liquid enthalpy hf, J/kg. */
const NOVEC649_HF = [
  227489.57110280855, 238225.1161951231, 246724.1337806422, 254150.15538383342, 262461.89277716423,
  269800.5685702359, 278654.859929698,
];
/** Saturated-vapor enthalpy hg, J/kg (hfg = hg − hf ⇒ 94819 J/kg at 40.53 kPa .. 81156 at 202.65 kPa). */
const NOVEC649_HG = [
  322309.0401929717, 330327.5522464465, 336630.0620344425, 342097.68991456064, 348167.47179477214,
  353476.65651357337, 359810.57012740866,
];
/** Saturated-liquid cp, J/(kg·K) (present in this build; unused by the closure, kept for honesty). */
const NOVEC649_CPF = [
  1102.3343212691316, 1109.1244731600939, 1115.4502278227187, 1121.6666193633048, 1129.4021822998864,
  1136.941376633498, 1146.9818935209996,
];

const NOVEC649_PCRIT = 1869027.1118194854; // Pa
const NOVEC649_TCRIT = 441.81001489490177; // K
const NOVEC649_M = 0.3160438; // kg/mol (Cooper: ×1000 ⇒ 316.0438 g/mol)

function novec649SatTable(): SatTable {
  const n = NOVEC649_P.length;
  const zeros = (): Float64Array => new Float64Array(n); // transport + σ unavailable in this build
  const tsat = Float64Array.from(NOVEC649_TSAT);
  return {
    fluid: 'Novec649',
    Pcrit: NOVEC649_PCRIT,
    Tcrit: NOVEC649_TCRIT,
    molarMass: NOVEC649_M,
    P: Float64Array.from(NOVEC649_P),
    Tbubble: tsat,
    Tdew: Float64Array.from(NOVEC649_TSAT),
    hF: Float64Array.from(NOVEC649_HF),
    hG: Float64Array.from(NOVEC649_HG),
    rhoF: Float64Array.from(NOVEC649_RHOF),
    rhoG: Float64Array.from(NOVEC649_RHOG),
    muF: zeros(),
    muG: zeros(),
    kF: zeros(),
    kG: zeros(),
    cpF: Float64Array.from(NOVEC649_CPF),
    cpG: zeros(),
    sigma: zeros(),
  };
}

/**
 * The embedded SatTable for a table-source nucleatePool fluid (D-E7-23 rev), or null when `fluid`
 * is not an embedded-table fluid (it rides live CoolProp instead — prepareBathRun). The engine
 * (plate/index.ts) supplies this to runBath exactly as it supplies IPA_LIQUID_PROPS for
 * naturalConvection — a table-source fluid never touches CoolProp.
 */
export function bathSatTableFor(fluid: string): SatTable | null {
  if (!bathFluidUsesTable(fluid)) return null;
  if (fluid === 'Novec649') return novec649SatTable();
  return null;
}
