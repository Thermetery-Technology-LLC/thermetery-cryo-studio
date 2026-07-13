import { describe, expect, it } from 'vitest';

import { defaultPartData, type CondenserData } from '../../store/graphTypes';
import {
  condenserCapacityFromFlow,
  condenserCoolingMode,
  mediumVolumetricHeatCapacity,
  withFixedTemperature,
  withManualCapacity,
  withMedium,
  withVolumetricFlow,
} from './condenserThermal';

function condenser(overrides: Partial<CondenserData> = {}): CondenserData {
  const data = defaultPartData('condenser');
  if (data.kind !== 'condenser') throw new Error('condenser default changed kind');
  return { ...data, ...overrides };
}

describe('condenser thermal editor policy', () => {
  it('pins the mirrored physical table and exact capacity expression', () => {
    expect(mediumVolumetricHeatCapacity('air')).toBe(1191);
    expect(mediumVolumetricHeatCapacity('water')).toBe(4.167e6);
    expect(condenserCapacityFromFlow('air', 100)).toBe(33.083333333333336);
    expect(condenserCapacityFromFlow('water', 0.2)).toBe(231.5);
  });

  it('classifies fixed-temperature, flow-driven, and manual states', () => {
    expect(condenserCoolingMode(condenser({ mediumFlowCapacity: Number.POSITIVE_INFINITY }))).toBe(
      'fixed-temperature',
    );
    expect(condenserCoolingMode(condenser({ airflow: 100, mediumFlowCapacity: 33 }))).toBe(
      'flow-driven',
    );
    expect(condenserCoolingMode(condenser({ airflow: 0, mediumFlowCapacity: 500 }))).toBe('manual');
  });

  it('enters fixed-temperature mode and normalizes its exit to the graph default', () => {
    const original = condenser({ airflow: 123, mediumFlowCapacity: 42, label: 'keep' });
    const fixed = withFixedTemperature(original, true);
    expect(fixed).toMatchObject({ airflow: 0, mediumFlowCapacity: Number.POSITIVE_INFINITY });
    expect(fixed.label).toBe('keep');

    const manual = withFixedTemperature({ ...fixed, airflow: 99 }, false);
    expect(manual).toMatchObject({ airflow: 0, mediumFlowCapacity: 500, label: 'keep' });
    expect(original).toMatchObject({ airflow: 123, mediumFlowCapacity: 42 });
  });

  it('re-derives only flow-driven capacity when the medium changes', () => {
    expect(withMedium(condenser({ airflow: 100, mediumFlowCapacity: 1 }), 'water')).toMatchObject({
      medium: 'water',
      airflow: 100,
      mediumFlowCapacity: 115750,
    });
    expect(withMedium(condenser({ airflow: 0, mediumFlowCapacity: 777 }), 'water')).toMatchObject({
      medium: 'water',
      airflow: 0,
      mediumFlowCapacity: 777,
    });
    expect(
      withMedium(condenser({ airflow: 0, mediumFlowCapacity: Number.POSITIVE_INFINITY }), 'water'),
    ).toMatchObject({ medium: 'water', mediumFlowCapacity: Number.POSITIVE_INFINITY });
  });

  it('derives positive flow and makes zero flow a valid manual state', () => {
    expect(withVolumetricFlow(condenser({ medium: 'air', mediumFlowCapacity: 700 }), 100)).toMatchObject(
      { airflow: 100, mediumFlowCapacity: 33.083333333333336 },
    );
    expect(withVolumetricFlow(condenser({ mediumFlowCapacity: 700 }), 0)).toMatchObject({
      airflow: 0,
      mediumFlowCapacity: 700,
    });
    expect(withVolumetricFlow(condenser({ mediumFlowCapacity: 0 }), 0)).toMatchObject({
      airflow: 0,
      mediumFlowCapacity: 500,
    });
    expect(
      withVolumetricFlow(condenser({ mediumFlowCapacity: Number.POSITIVE_INFINITY }), 0),
    ).toMatchObject({ airflow: 0, mediumFlowCapacity: 500 });
  });

  it('manual capacity takes ownership, preserves unrelated fields, and never mutates input', () => {
    const original = condenser({ airflow: 100, mediumFlowCapacity: 33, label: 'keep' });
    const next = withManualCapacity(original, 900);
    expect(next).toMatchObject({ airflow: 0, mediumFlowCapacity: 900, label: 'keep' });
    expect(next).not.toBe(original);
    expect(original).toMatchObject({ airflow: 100, mediumFlowCapacity: 33 });
  });
});
