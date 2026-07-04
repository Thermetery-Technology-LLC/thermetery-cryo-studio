/**
 * SimWarning generation for solved loops. Thresholds per module contract:
 *  - HIGH_DISCHARGE_TEMP: warning > 110 °C, critical > 135 °C
 *  - HIGH_PRESSURE_RATIO: warning > 10, critical > 16
 *  - SUBATMOSPHERIC_EVAP: info < 1 atm
 *  - NEAR_CRITICAL_COND: warning Pc > 0.9·Pcrit
 *  - CAPTUBE_APPROX: info (cap-tube correlation is approximate)
 *  - NEGATIVE_SUPERHEAT_LIMIT / HIGH_SUPERHEAT_LIMIT: cap-tube superheat
 *    unknown pinned at its bounds
 */
import type { SimWarning } from '../types';

const T_DISCHARGE_WARN = 383.15; // 110 °C
const T_DISCHARGE_CRIT = 408.15; // 135 °C
const PR_WARN = 10;
const PR_CRIT = 16;
const P_ATM = 101325;

const degC = (K: number): string => `${(K - 273.15).toFixed(1)} °C`;

export interface LoopWarningArgs {
  Pe: number;
  Pc: number;
  pressureRatio: number;
  dischargeT: number;
  Pcrit: number;
  isCaptube: boolean;
  shPinnedLow: boolean;
  shPinnedHigh: boolean;
}

export function loopWarnings(a: LoopWarningArgs): SimWarning[] {
  const w: SimWarning[] = [];

  if (a.dischargeT > T_DISCHARGE_CRIT) {
    w.push({
      code: 'HIGH_DISCHARGE_TEMP',
      severity: 'critical',
      message: `Discharge temperature ${degC(a.dischargeT)} exceeds 135 °C — oil breakdown and compressor damage likely`,
    });
  } else if (a.dischargeT > T_DISCHARGE_WARN) {
    w.push({
      code: 'HIGH_DISCHARGE_TEMP',
      severity: 'warning',
      message: `Discharge temperature ${degC(a.dischargeT)} exceeds 110 °C`,
    });
  }

  if (a.pressureRatio > PR_CRIT) {
    w.push({
      code: 'HIGH_PRESSURE_RATIO',
      severity: 'critical',
      message: `Pressure ratio ${a.pressureRatio.toFixed(1)} exceeds 16 — outside a single-stage compressor envelope`,
    });
  } else if (a.pressureRatio > PR_WARN) {
    w.push({
      code: 'HIGH_PRESSURE_RATIO',
      severity: 'warning',
      message: `Pressure ratio ${a.pressureRatio.toFixed(1)} exceeds 10`,
    });
  }

  if (a.Pe < P_ATM) {
    w.push({
      code: 'SUBATMOSPHERIC_EVAP',
      severity: 'info',
      message: `Evaporating pressure ${(a.Pe / 1e5).toFixed(3)} bar is below 1 atm — air ingress risk at leaks`,
    });
  }

  if (a.Pc > 0.9 * a.Pcrit) {
    w.push({
      code: 'NEAR_CRITICAL_COND',
      severity: 'warning',
      message: 'Condensing pressure exceeds 90% of critical pressure — single-zone condenser model accuracy degrades',
    });
  }

  if (a.isCaptube) {
    w.push({
      code: 'CAPTUBE_APPROX',
      severity: 'info',
      message:
        'Capillary tube uses an approximate power-law rating correlation (typically ±25%); mass flow and superheat are indicative',
    });
    if (a.shPinnedLow) {
      w.push({
        code: 'NEGATIVE_SUPERHEAT_LIMIT',
        severity: 'warning',
        message:
          'Cap-tube balance drove suction superheat to the 0.5 K lower bound — the real system would flood the compressor',
      });
    }
    if (a.shPinnedHigh) {
      w.push({
        code: 'HIGH_SUPERHEAT_LIMIT',
        severity: 'warning',
        message:
          'Cap-tube balance drove suction superheat to the 40 K upper bound — the tube is undersized for this compressor',
      });
    }
  }

  return w;
}
