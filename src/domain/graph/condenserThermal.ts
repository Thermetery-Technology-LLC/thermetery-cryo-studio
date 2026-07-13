/**
 * Condenser cooling-side editor policy.
 *
 * The graph stores one of three states in the same fields:
 * - fixed-temperature reservoir: non-finite capacity, zero volumetric flow;
 * - flow-driven: positive volumetric flow, capacity derived from the medium;
 * - manual: zero volumetric flow, finite positive capacity.
 *
 * Keeping these transitions outside the renderer prevents the UI controls from creating
 * contradictory graph data (notably flow=0 with capacity=0, which the cycle engine rejects).
 */
import { defaultPartData, type CondenserData } from '../../store/graphTypes';

export type CondenserCoolingMode = 'fixed-temperature' | 'flow-driven' | 'manual';
export type CondenserMedium = CondenserData['medium'];

const DEFAULT_MANUAL_CAPACITY = (() => {
  const data = defaultPartData('condenser');
  if (data.kind !== 'condenser') throw new Error('condenser default changed kind');
  return data.mediumFlowCapacity;
})();

export function condenserCoolingMode(data: CondenserData): CondenserCoolingMode {
  if (!Number.isFinite(data.mediumFlowCapacity)) return 'fixed-temperature';
  return data.airflow > 0 ? 'flow-driven' : 'manual';
}

/** Volumetric heat capacity ρ·cp in J/(m³·K). */
export function mediumVolumetricHeatCapacity(medium: CondenserMedium): number {
  // Air at ~25 °C: 1.184 kg/m³ × 1006 J/(kg·K); water: 997 × 4180.
  return medium === 'water' ? 4.167e6 : 1191;
}

/** Convert a fan/pump knob in m³/h to the engine's cooling-side capacity in W/K. */
export function condenserCapacityFromFlow(
  medium: CondenserMedium,
  flowM3h: number,
): number {
  return (mediumVolumetricHeatCapacity(medium) * flowM3h) / 3600;
}

function positiveManualCapacity(data: CondenserData): number {
  return Number.isFinite(data.mediumFlowCapacity) && data.mediumFlowCapacity > 0
    ? data.mediumFlowCapacity
    : DEFAULT_MANUAL_CAPACITY;
}

export function withFixedTemperature(
  data: CondenserData,
  enabled: boolean,
): CondenserData {
  return enabled
    ? { ...data, mediumFlowCapacity: Number.POSITIVE_INFINITY, airflow: 0 }
    : { ...data, mediumFlowCapacity: DEFAULT_MANUAL_CAPACITY, airflow: 0 };
}

export function withMedium(data: CondenserData, medium: CondenserMedium): CondenserData {
  return condenserCoolingMode(data) === 'flow-driven'
    ? {
        ...data,
        medium,
        mediumFlowCapacity: condenserCapacityFromFlow(medium, data.airflow),
      }
    : { ...data, medium };
}

export function withVolumetricFlow(data: CondenserData, flowM3h: number): CondenserData {
  if (Number.isFinite(flowM3h) && flowM3h > 0) {
    return {
      ...data,
      airflow: flowM3h,
      mediumFlowCapacity: condenserCapacityFromFlow(data.medium, flowM3h),
    };
  }
  return { ...data, airflow: 0, mediumFlowCapacity: positiveManualCapacity(data) };
}

export function withManualCapacity(data: CondenserData, capacity: number): CondenserData {
  return {
    ...data,
    airflow: 0,
    mediumFlowCapacity:
      Number.isFinite(capacity) && capacity > 0 ? capacity : positiveManualCapacity(data),
  };
}
