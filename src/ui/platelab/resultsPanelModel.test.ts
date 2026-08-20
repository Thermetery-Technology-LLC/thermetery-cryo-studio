import { describe, expect, it } from 'vitest';
import type {
  ChannelResult,
  PlateChannelsResult,
  PlateSimResult,
  SimWarning,
} from '../../engine/types';
import type { PlateResultPresentationProvenance } from '../../store/plateMeshState';
import {
  presentPlateApplyStatus,
  presentPlateResults,
  type PlateResultRow,
  type PlateResultsReadyPresentation,
} from './resultsPanelModel';

function result(patch: Partial<PlateSimResult> = {}): PlateSimResult {
  return {
    ok: true,
    grid: { nx: 1, ny: 1, nz: 1, dx: 1, origin: [0, 0, 0] },
    solid: new Uint8Array([1]),
    T: new Float32Array([300]),
    Tmax: 300,
    TmaxLocation: [0.5, 0.5, 0.5],
    TbaseAvg: 295,
    Rjc: 0.1,
    totalPower: 100,
    wettedArea: 0.01,
    energyBalance: { Qin: 100, Qout: 100, relError: 0 },
    iterations: 12,
    residual: 1e-8,
    warnings: [],
    ...patch,
  };
}

function provenance(
  patch: Partial<PlateResultPresentationProvenance> = {},
): PlateResultPresentationProvenance {
  return {
    loadSources: [],
    channelsCorrelation: null,
    channelCycleContext: null,
    bathFluid: null,
    poolFromCycle: false,
    jetRequested: false,
    jetOverride: null,
    ...patch,
  };
}

function ready(
  solved: PlateSimResult,
  paired: PlateResultPresentationProvenance | null = provenance(),
): PlateResultsReadyPresentation {
  const view = presentPlateResults(solved, false, paired);
  if (view.kind !== 'ready') throw new Error(`expected ready, got ${view.kind}`);
  return view;
}

function namedRow(rows: PlateResultRow[], label: string): PlateResultRow {
  const row = rows.find((candidate) => candidate.label === label);
  if (!row) throw new Error(`missing row ${label}`);
  return row;
}

function channel(patch: Partial<ChannelResult> = {}): ChannelResult {
  return {
    id: 0,
    cellCount: 4,
    length: 0.1,
    volume: 1e-6,
    avgHydraulicDiameter: 2e-3,
    mdot: 0.01234,
    dP: 12_345,
    exitQuality: 0,
    exitSuperheat: 0,
    dryout: false,
    dryoutS: null,
    dryoutMarginK: 7.5,
    hMean: 4321.4,
    charge: 0.001234,
    s: new Float64Array([0, 0.1]),
    h: new Float64Array([1000, 2000]),
    x: new Float64Array([0, 0]),
    P: new Float64Array([300_000, 287_655]),
    Tf: new Float64Array([270, 271]),
    qpp: new Float64Array([1000, 1000]),
    ...patch,
  };
}

function channels(patch: Partial<PlateChannelsResult> = {}): PlateChannelsResult {
  return {
    channels: [channel()],
    nBins: 2,
    totalDP: 12_345,
    mixedExitEnthalpy: 200_000,
    mixedExitSuperheat: 7,
    duty: 105,
    outerIterations: 8,
    converged: true,
    channelId: new Int32Array([0]),
    sBin: new Int16Array([0]),
    ...patch,
  };
}

describe('presentPlateResults state variants', () => {
  it('pins idle and running empty-state copy', () => {
    expect(presentPlateResults(null, false, null)).toEqual({
      kind: 'empty',
      message: 'No plate result yet. Load a mesh and run the plate sim.',
    });
    expect(presentPlateResults(null, true, null)).toEqual({
      kind: 'empty',
      message: 'Solving…',
    });
  });

  it('presents explicit and fallback failures without deriving success fields', () => {
    const warning: SimWarning = { code: 'BROKEN', severity: 'critical', message: 'broken' };
    expect(
      presentPlateResults(result({ ok: false, error: 'mesh exploded', warnings: [warning] }), true, null),
    ).toEqual({ kind: 'failed', error: 'mesh exploded', warnings: [warning] });
    expect(presentPlateResults(result({ ok: false }), false, null)).toEqual({
      kind: 'failed',
      error: 'Unknown error',
      warnings: [],
    });
  });
});

describe('presentPlateResults main metrics', () => {
  it('owns derived temperature rise, display conversions, and the strict balance threshold', () => {
    const below = ready(
      result({
        Rjc: 0.25,
        totalPower: 4,
        wettedArea: 0.01234,
        energyBalance: { Qin: 4, Qout: 3.96004, relError: 0.00999 },
        iterations: 7,
      }),
    );
    expect(namedRow(below.main, 'ΔT to coolant').value).toBe('1 K');
    expect(namedRow(below.main, 'Wetted area').value).toBe('123.4 cm²');
    expect(namedRow(below.main, 'Iterations').value).toBe('7');
    expect(namedRow(below.main, 'Energy balance')).toMatchObject({
      value: '1 %',
      tone: 'ok',
    });

    const at = ready(result({ energyBalance: { Qin: 100, Qout: 99, relError: 0.01 } }));
    expect(namedRow(at.main, 'Energy balance')).toMatchObject({ value: '1 %', tone: 'warning' });

    const nonFinite = ready(
      result({ energyBalance: { Qin: 100, Qout: Number.NaN, relError: Number.NaN } }),
    );
    expect(namedRow(nonFinite.main, 'Energy balance')).toMatchObject({
      value: '—',
      tone: 'warning',
    });
  });
});

describe('junction provenance', () => {
  const solved = result({
    grid: { nx: 2, ny: 2, nz: 2, dx: 1, origin: [10, 20, 30] },
    solid: new Uint8Array(8).fill(1),
    T: new Float32Array([300, 302, 304, 306, 400, 402, 404, 406]),
  });

  it('uses solve-time sources plus grid.origin, not live load or mesh bounds', () => {
    const paired = provenance({
      loadSources: [{ x: 0, y: 0, w: 2, d: 2, power: 100, label: 'solved die' }],
    });
    const before = ready(solved, paired).junctions;
    expect(before).toEqual([
      {
        label: 'solved die',
        value: '29.9 °C',
        tone: 'default',
        tooltip: 'mean of 4 loaded voxel columns',
      },
    ]);

    // These represent later store edits. They are intentionally not presenter inputs.
    const currentSources = paired.loadSources.map((source) => ({ ...source }));
    currentSources[0].x = 500;
    const currentBounds = [[-500, -500, -500], [-499, -499, -499]];
    expect(currentSources[0].x).toBe(500);
    expect(currentBounds[0][0]).toBe(-500);
    expect(ready(solved, paired).junctions).toEqual(before);
  });

  it('preserves an off-grid source as an em-dash row and guards unusable result buffers', () => {
    const offGrid = provenance({
      loadSources: [{ x: 100, y: 100, w: 1, d: 1, power: 10 }],
    });
    expect(ready(solved, offGrid).junctions).toEqual([
      {
        label: 'source 1',
        value: '—',
        tone: 'default',
        tooltip: 'mean of 0 loaded voxel columns',
      },
    ]);
    expect(
      ready(result({ solid: new Uint8Array(0), T: new Float32Array(0) }), offGrid).junctions,
    ).toEqual([]);
    expect(ready(result({ T: new Float32Array(0) }), offGrid).junctions).toEqual([]);
    expect(ready(solved, null).junctions).toEqual([]);
  });
});

describe('contact-stack presentation', () => {
  it('pins fallback labels, temperature deltas, tooltips, and optional-field presence', () => {
    const view = ready(
      result({
        contactSources: [
          {
            TbaseAvg: 273.15,
            appliedPower: 100,
            contactResistance: 5,
            junctionTemp: 283.15,
            junctionTempPeak: 288.15, // D-V4-1: peak 15 °C vs mean 10 °C
          },
          {
            label: '',
            TbaseAvg: 273.15,
            appliedPower: 50,
            contactResistance: 2,
            junctionTemp: 278.15,
            junctionTempPeak: 283.15,
          },
        ],
      }),
    );
    // D-V4-1: PEAK junction headline with the mean alongside; the mean-base rise rides the tooltip.
    expect(view.contacts?.[0]).toEqual({
      label: 'source 1',
      value: '15 °C peak · 10 °C avg',
      tone: 'hot',
      tooltip: 'R″ 5 K·mm²/W over 100 W · +10 K over mean base',
    });
    expect(view.contacts?.[1].label).toBe('source 2');
    expect(ready(result({ contactSources: [] })).contacts).toEqual([]);
    expect(ready(result()).contacts).toBeNull();
  });

  it('E8β: a meshed on-slab source emits the junction row + an "on IHS" detail row', () => {
    const view = ready(
      result({
        contactSources: [
          {
            label: 'die',
            TbaseAvg: 315.15,
            appliedPower: 200,
            contactResistance: 0, // ignored on-slab
            junctionTemp: 320.15,
            junctionTempPeak: 323.15, // D-V4-1: peak 50 °C vs mean 47 °C
            onIhs: true,
            spreadRatio: 1.5,
            tim1R: 2,
            tim2R: 4,
          },
        ],
      }),
    );
    const tooltip = 'meshed IHS · TIM1 2 / TIM2 4 K·mm²/W · spread ×1.5 over 200 W · +5 K over mean base';
    expect(view.contacts).toHaveLength(2); // one contact source ⇒ two presentation rows
    expect(view.contacts?.[0]).toEqual({
      label: 'die',
      value: '50 °C peak · 47 °C avg',
      tone: 'hot',
      tooltip,
    });
    expect(view.contacts?.[1]).toEqual({
      label: 'on IHS',
      value: '×1.5 spread · TIM1 2 / TIM2 4 K·mm²/W',
      tone: 'default',
      tooltip,
    });
  });
});

describe('E5γ solve-for-power presentation', () => {
  it('is absent unless the result carried solveForResult (the BAD_SOURCE path shows no section)', () => {
    expect(ready(result()).solveFor).toBeNull();
  });

  it('presents a converged affine solve: allowable power, achieved junction, method, solves', () => {
    const view = ready(
      result({
        solveForResult: {
          label: 'GPU die',
          method: 'affine',
          solves: 3,
          converged: true,
          allowablePower: 247.498,
          achievedJunctionTemp: 275,
        },
      }),
    ).solveFor;
    expect(view).not.toBeNull();
    expect(namedRow(view!.rows, 'Allowable power')).toMatchObject({ value: '247 W', tone: 'default' });
    expect(namedRow(view!.rows, 'Achieved junction').value).toBe('1.9 °C');
    expect(namedRow(view!.rows, 'Method').value).toBe('affine (closed form)');
    expect(namedRow(view!.rows, 'Solves').value).toBe('3');
    expect(namedRow(view!.rows, 'Convergence')).toMatchObject({
      value: 'converged',
      tone: 'ok',
      chip: true,
    });
    expect(view!.note).toBeNull();
  });

  it('frames a not-converged lower-bound (cap) honestly — warning tone + lower-bound note', () => {
    const view = ready(
      result({
        solveForResult: {
          label: 'die',
          method: 'bisection',
          solves: 3,
          converged: false,
          allowablePower: 1e6,
        },
      }),
    ).solveFor;
    expect(namedRow(view!.rows, 'Allowable power')).toMatchObject({ value: '1,000,000 W', tone: 'warning' });
    expect(namedRow(view!.rows, 'Achieved junction').value).toBe('—');
    expect(namedRow(view!.rows, 'Method').value).toBe('bisection');
    expect(namedRow(view!.rows, 'Convergence').tone).toBe('warning');
    expect(view!.note).toBe('Not converged: the allowable power is a lower bound.');
  });

  it('frames a degenerate not-converged (no allowable power) as solved at the input powers', () => {
    const view = ready(
      result({
        solveForResult: { label: 'die', method: 'bisection', solves: 4, converged: false },
      }),
    ).solveFor;
    expect(namedRow(view!.rows, 'Allowable power').value).toBe('—');
    expect(view!.note).toBe('Not converged: solved at the input powers.');
  });

  it('D-V4-8: non-pool solve-for has NO binding-constraint row and NO advisory (presence rule)', () => {
    // Realistic provenance for an E1 from-cycle channels run (channelCycleContext present,
    // poolFromCycle false — the store never sets both; 0.4.2 review MAJOR-1).
    const view = ready(
      result({
        solveForResult: {
          label: 'die',
          method: 'affine',
          solves: 3,
          converged: true,
          allowablePower: 200,
          achievedJunctionTemp: 275,
        },
      }),
      provenance({ channelCycleContext: { loopId: 'l', loopQevap: 100, txvSuperheat: null } }),
    ).solveFor;
    expect(view!.rows.some((r) => r.label === 'Binding constraint')).toBe(false);
    expect(view!.advisory).toBeNull();
  });

  it('D-V5-5: a plate-local pool solve-for (no loop block) shows the binding row but NO advisory', () => {
    // v0.5 REPLACES the 0.4.2 plate-local "verify loop capacity" advisory: it is now gated on the
    // `loop` block the COUPLED module produces, NOT on provenance.poolFromCycle. A plate-local pool
    // solve-for carries no loop block, so the advisory (and the loop rows) are suppressed regardless
    // of the pool-source provenance. The coupled loop-block presentation is pinned against a REAL
    // runCoupledPlateSim run in resultsPanelModel.coupled.test.ts.
    const sfr = {
      label: 'die',
      method: 'bisection' as const,
      solves: 17,
      converged: true,
      allowablePower: 367,
      achievedJunctionTemp: 275,
      bindingConstraint: 'chf' as const,
    };
    for (const poolFromCycle of [true, false]) {
      const view = ready(result({ solveForResult: sfr }), provenance({ poolFromCycle })).solveFor;
      expect(namedRow(view!.rows, 'Binding constraint')).toMatchObject({
        value: 'critical heat flux',
        tone: 'warning',
      });
      expect(view!.advisory).toBeNull();
      expect(view!.rows.some((r) => r.label === 'Pool pressure')).toBe(false);
      expect(view!.rows.some((r) => r.label === 'Cycle residual')).toBe(false);
    }
  });

  it('D-V4-8: a junction-bound pool solve-for shows a default-tone binding row', () => {
    const view = ready(
      result({
        solveForResult: {
          label: 'die',
          method: 'bisection',
          solves: 12,
          converged: true,
          allowablePower: 40,
          achievedJunctionTemp: 300,
          bindingConstraint: 'junction',
        },
      }),
    ).solveFor;
    expect(namedRow(view!.rows, 'Binding constraint')).toMatchObject({
      value: 'junction temperature',
      tone: 'default',
    });
  });
});

describe('channel presentation', () => {
  const fromCycle = (txvSuperheat: number | null, loopQevap = 100) =>
    provenance({
      channelsCorrelation: 'gungorWinterton',
      channelCycleContext: { loopId: 'compressor-low', loopQevap, txvSuperheat },
    });

  it('shows cycle/TXV comparisons only from the paired from-cycle context', () => {
    const manual = ready(
      result({ channels: channels() }),
      provenance({ channelsCorrelation: 'gungorWinterton', channelCycleContext: null }),
    ).channels!;
    expect(manual.metrics.some((row) => row.label === 'vs loop Q_evap')).toBe(false);
    expect(manual.txvLine).toBeNull();

    const capillary = ready(result({ channels: channels() }), fromCycle(null)).channels!;
    expect(namedRow(capillary.metrics, 'vs loop Q_evap').value).toBe(
      'plate 105 W vs loop 100 W',
    );
    expect(capillary.txvLine).toBeNull();

    const txv = ready(result({ channels: channels() }), fromCycle(5)).channels!;
    expect(txv.txvLine).toEqual({
      text: 'exit SH vs TXV setpoint: 7 K vs 5 K (2 K off)',
      tooltip:
        'Discrepancy against the TXV setpoint — a readout only; never written back to the valve.',
    });
  });

  it('pins the strict 5% duty threshold and its nonpositive-loop guard', () => {
    const exact = ready(result({ channels: channels({ duty: 105 }) }), fromCycle(null)).channels!;
    expect(namedRow(exact.metrics, 'vs loop Q_evap').tone).toBe('default');

    const over = ready(
      result({ channels: channels({ duty: 105.01 }) }),
      fromCycle(null),
    ).channels!;
    expect(namedRow(over.metrics, 'vs loop Q_evap').tone).toBe('warning');

    const nonpositive = ready(
      result({ channels: channels({ duty: 500 }) }),
      fromCycle(null, 0),
    ).channels!;
    expect(namedRow(nonpositive.metrics, 'vs loop Q_evap').tone).toBe('default');
  });

  it('owns channel exit branches, display conversions, dryout, and convergence policy', () => {
    const solvedChannels = channels({
      converged: false,
      channels: [
        channel(),
        channel({
          id: 1,
          exitQuality: null,
          exitSuperheat: 6.25,
          dryout: true,
          dryoutMarginK: -2.1,
        }),
      ],
    });
    const view = ready(result({ channels: solvedChannels }), fromCycle(5)).channels!;
    expect(namedRow(view.metrics, 'Convergence')).toMatchObject({
      value: 'not converged',
      tone: 'warning',
      chip: true,
    });
    expect(view.table[0]).toEqual({
      id: '0',
      mdotGs: '12.34',
      deltaPKpa: '12.3',
      exit: 'x 0',
      dryout: '—',
      dryoutTone: 'default',
      dryoutTooltip: 'dryout margin 7.5 K',
      dryoutChip: false,
      hMean: '4,321',
      chargeG: '1.234',
    });
    expect(view.table[1]).toMatchObject({
      id: '1',
      exit: 'SH 6.3 K',
      dryout: 'dryout',
      dryoutTone: 'warning',
      dryoutTooltip: 'dryout margin -2.1 K',
      dryoutChip: true,
    });
  });

  it('labels the solve-time correlation and fails closed when provenance is missing', () => {
    const solvedResult = result({ channels: channels() });
    expect(ready(solvedResult, fromCycle(5)).channels?.accuracy).toEqual({
      text: 'boiling h: Gungor-Winterton ±20–25% class',
      tooltip: 'Gungor–Winterton boiling-h correlation accuracy class',
      chip: true,
    });
    expect(
      ready(
        solvedResult,
        provenance({ channelsCorrelation: 'kandlikar', channelCycleContext: null }),
      ).channels?.accuracy,
    ).toEqual({
      text: 'boiling h: Kandlikar ±20–25% class',
      tooltip: 'Kandlikar boiling-h correlation accuracy class',
      chip: true,
    });
    expect(ready(solvedResult, null).channels?.accuracy).toEqual({
      text: 'boiling h: ±20–25% correlation class',
      tooltip: 'Flow-boiling correlation accuracy class',
      chip: true,
    });
  });

  it('copies only small presentation fields, never result grids or channel profiles', () => {
    const solvedResult = result({ channels: channels() });
    const view = ready(solvedResult, fromCycle(5));
    const firstRow = view.channels!.table[0];
    solvedResult.T[0] = 999;
    solvedResult.channels!.channels[0].mdot = 99;
    expect(firstRow.mdotGs).toBe('12.34');
    expect('solid' in view).toBe(false);
    expect('T' in view).toBe(false);
    expect(JSON.stringify(view)).not.toContain('"qpp"');
  });
});

describe('flooded and apply-status presentation', () => {
  it('owns flooded percent/mass conversion and the convergence hint', () => {
    const view = ready(
      result({
        flooded: {
          levelFraction: 0.451,
          levelHeightM: 0.01,
          swellFraction: 0.125,
          liquidMassKg: 0.0123,
          vaporMassKg: 0.001,
          chfRatio: 0.789,
          outerIterations: 6,
          converged: false,
        },
      }),
    ).flooded!;
    expect(view.rows.map(({ label, value }) => [label, value])).toEqual([
      ['Liquid level', '45.1 %'],
      ['Swell', '12.5 %'],
      ['Liquid mass', '12.3 g'],
      ['CHF ratio', '78.9 %'],
    ]);
    expect(view.hint).toBe('level did not converge');
    expect(
      ready(
        result({
          flooded: {
            levelFraction: 0,
            levelHeightM: 0,
            swellFraction: 0,
            liquidMassKg: 0,
            vaporMassKg: 0,
            chfRatio: 0,
            outerIterations: 1,
            converged: true,
          },
        }),
      ).flooded?.hint,
    ).toBeNull();
  });

  it('presents LN2-pot bath readouts (boil-off / time-to-dry / CHF margin / superheat)', () => {
    const view = ready(
      result({
        bath: {
          family: 'nucleatePool',
          levelFraction: 0.451,
          levelHeightM: 0.01,
          submergedArea: 0.00123,
          poolDuty: 40,
          boiloffKgS: 1e-5,
          boiloffLh: 2.5,
          timeToDryS: 7200,
          chfRatio: 0.55,
          peakWallSuperheat: 8.5,
        },
      }),
      provenance({ bathFluid: 'Nitrogen' }),
    ).bath!;
    expect(view.title).toBe('LN2 pot');
    expect(view.rows.map(({ label, value }) => [label, value])).toEqual([
      ['Liquid level', '45.1 %'],
      ['Submerged area', '12.3 cm²'],
      ['Pool duty', '40 W'],
      ['Boil-off', '2.5 L/h'],
      ['Time to dry', '2 h'],
      ['CHF margin', '0.55'],
      ['Peak wall superheat', '8.5 K'],
    ]);
  });

  it('presents dry-ice bath readouts (bath temperature; no boil-off) and CHF tone banding', () => {
    const view = ready(
      result({
        bath: {
          family: 'naturalConvection',
          levelFraction: 0.6,
          levelHeightM: 0.012,
          submergedArea: 0.002,
          poolDuty: 25,
          Tbath: 195.15,
        },
      }),
    ).bath!;
    expect(view.title).toBe('Dry-ice bath');
    expect(view.rows.map(({ label, value }) => [label, value])).toEqual([
      ['Liquid level', '60 %'],
      ['Submerged area', '20 cm²'],
      ['Pool duty', '25 W'],
      ['Bath temperature', '-78 °C'],
    ]);

    const critical = ready(
      result({
        bath: {
          family: 'nucleatePool',
          levelFraction: 0.5,
          levelHeightM: 0.01,
          submergedArea: 0.001,
          poolDuty: 100,
          chfRatio: 1.1,
        },
      }),
    ).bath!;
    expect(namedRow(critical.rows, 'CHF margin').tone).toBe('critical');
  });

  it('pins apply success, explicit failure, and empty-reason fallback copy', () => {
    expect(presentPlateApplyStatus(null)).toBeNull();
    expect(presentPlateApplyStatus({ ok: true })).toEqual({
      text: 'Applied duty + ΔP to the cold-plate node — re-run the cycle to see the effect.',
      tone: 'ok',
    });
    expect(presentPlateApplyStatus({ ok: false, reason: 'Multiple plates' })).toEqual({
      text: 'Multiple plates',
      tone: 'critical',
    });
    expect(presentPlateApplyStatus({ ok: false, reason: '' })).toEqual({
      text: 'Could not apply to the loop.',
      tone: 'critical',
    });
    expect(presentPlateApplyStatus({ ok: false })).toEqual({
      text: 'Could not apply to the loop.',
      tone: 'critical',
    });
  });
});

describe('E7β single-phase channel presentation (D-E7-10)', () => {
  const spChannel = channel({ phase: 'singlePhase', exitQuality: null, Tf: new Float64Array([300, 302.4]) });
  const spChannels = channels({
    phase: 'singlePhase',
    channels: [spChannel],
    mixedExitTemperature: 302.4,
  });

  it('shows mixed exit TEMPERATURE (not superheat) and a single-phase accuracy note', () => {
    const view = ready(result({ channels: spChannels }));
    const metricLabels = view.channels!.metrics.map((r) => r.label);
    expect(metricLabels).toContain('Mixed exit T');
    expect(metricLabels).not.toContain('Mixed exit SH');
    expect(view.channels!.accuracy.text).toBe('single-phase h: fully-developed laminar (conservative)');
    expect(view.channels!.txvLine).toBeNull();
  });

  it('renders the per-channel exit column as a temperature and an inert dryout cell', () => {
    const view = ready(result({ channels: spChannels }));
    const row = view.channels!.table[0];
    expect(row.exit).toBe('302.4 K');
    expect(row.dryout).toBe('—');
    expect(row.dryoutChip).toBe(false);
  });
});

// Integration Part 3 (E7ζ): the supercritical presentation mirrors the sensible single-phase
// shape (exit TEMPERATURE, inert dryout) with its own EXPERIMENTAL accuracy badge.
describe('E7ζ supercritical channel presentation (D-E7-27)', () => {
  const scChannel = channel({ phase: 'supercritical', exitQuality: null, Tf: new Float64Array([305, 344.6]) });
  const scChannels = channels({
    phase: 'supercritical',
    channels: [scChannel],
    mixedExitTemperature: 344.6,
  });

  it('shows mixed exit TEMPERATURE and the EXPERIMENTAL Jackson accuracy badge', () => {
    const view = ready(result({ channels: scChannels }));
    const metricLabels = view.channels!.metrics.map((r) => r.label);
    expect(metricLabels).toContain('Mixed exit T');
    expect(metricLabels).not.toContain('Mixed exit SH');
    expect(view.channels!.accuracy.text).toBe('supercritical h: Jackson correlation (EXPERIMENTAL)');
    expect(view.channels!.txvLine).toBeNull();
  });

  it('renders the per-channel exit column as a temperature and an inert dryout cell', () => {
    const view = ready(result({ channels: scChannels }));
    const row = view.channels!.table[0];
    expect(row.exit).toBe('344.6 K');
    expect(row.dryout).toBe('—');
    expect(row.dryoutChip).toBe(false);
    expect(row.dryoutTooltip).toBe('supercritical — no dryout');
  });
});

describe('E7γ TEC stage presentation (D-E7-14)', () => {
  const stage = {
    label: 'die TEC',
    current: 3,
    alpha: 0.048,
    R: 1.755,
    K: 0.5445,
    Tc: 280.6,
    Th: 303.6,
    Qc: 20,
    Qh: 39.1,
    powerElec: 19.1,
    COP: 1.047,
  };

  it('renders Tc/Th/lift/Qc/Qh/COP rows for a valid stage', () => {
    const view = ready(result({ tecStages: [stage] }));
    expect(view.tec).not.toBeNull();
    expect(view.tec!.note).toBeNull();
    const labels = view.tec!.stages[0].rows.map((r) => r.label);
    expect(labels).toEqual([
      'Drive current',
      'T cold (die)',
      'T hot (plate)',
      'Cooling lift',
      'Qc pumped',
      'Qh rejected',
      'Electrical power',
      'COP',
    ]);
    expect(view.tec!.stages[0].title).toBe('die TEC');
  });

  it('omits COP when P_elec is 0 (I=0 compare-off case)', () => {
    const off = { ...stage, current: 0, powerElec: 0, COP: undefined as number | undefined };
    delete (off as { COP?: number }).COP;
    const view = ready(result({ tecStages: [off] }));
    expect(view.tec!.stages[0].rows.map((r) => r.label)).not.toContain('COP');
  });

  it('renders "TEC removed — no steady state" on thermal runaway (no stages)', () => {
    const runaway: SimWarning = {
      code: 'TEC_THERMAL_RUNAWAY',
      severity: 'critical',
      message: 'TEC thermal runaway',
    };
    const view = ready(result({ warnings: [runaway] }));
    expect(view.tec).toEqual({ stages: [], note: 'TEC removed — no steady state' });
  });

  it('frames "TEC not applied in this cooling mode" on TEC_UNSUPPORTED_MODE (no stages) — ui NOTE 5', () => {
    // A TEC configured on a plate that ran in a channels/single-phase/bath mode emits
    // TEC_UNSUPPORTED_MODE and no tecStages; the configured TEC must not silently vanish.
    const unsupported: SimWarning = {
      code: 'TEC_UNSUPPORTED_MODE',
      severity: 'critical',
      message: 'TEC not applied in this mode',
    };
    const view = ready(result({ warnings: [unsupported] }));
    expect(view.tec).toEqual({ stages: [], note: 'TEC not applied in this cooling mode' });
  });

  it('is null when no TEC was configured', () => {
    expect(ready(result()).tec).toBeNull();
  });
});

describe('E7ε bath closed-loop relabeling + fluid title', () => {
  const bath = {
    family: 'nucleatePool' as const,
    levelFraction: 0.5,
    levelHeightM: 0.02,
    submergedArea: 0.004,
    poolDuty: 20,
    boiloffKgS: 2.27e-4,
    boiloffLh: 0.536,
  };
  const condenserWarn: SimWarning = {
    code: 'BATH_CONDENSER_ASSUMED',
    severity: 'info',
    message: 'ideal condenser',
  };

  it('titles the section from the bath fluid (Novec → "Novec 649 bath")', () => {
    const view = ready(
      result({ bath, warnings: [condenserWarn] }),
      provenance({ bathFluid: 'Novec649' }),
    );
    expect(view.bath!.title).toBe('Novec 649 bath');
  });

  it('relabels boil-off as vapor generation and surfaces condenser duty on a closed loop', () => {
    const view = ready(
      result({ bath, warnings: [condenserWarn] }),
      provenance({ bathFluid: 'Water' }),
    );
    const labels = view.bath!.rows.map((r) => r.label);
    expect(labels).toContain('Vapor generation');
    expect(labels).not.toContain('Boil-off');
    expect(labels).toContain('Condenser duty');
    expect(view.bath!.title).toBe('Water bath');
  });

  it('keeps the open-loop labels (Boil-off, no condenser duty)', () => {
    const view = ready(result({ bath }), provenance({ bathFluid: 'Nitrogen' }));
    const labels = view.bath!.rows.map((r) => r.label);
    expect(labels).toContain('Boil-off');
    expect(labels).not.toContain('Vapor generation');
    expect(labels).not.toContain('Condenser duty');
    expect(view.bath!.title).toBe('LN2 pot');
  });

  it('falls back to a FAMILY-GENERIC title when the fluid is absent/unlisted — never mislabels as "LN2 pot" (ui#4)', () => {
    // A nucleatePool bath whose provenance fluid is missing (or a fluid not in BATH_SELECTIONS, e.g.
    // a hand-edited FC-72) must NOT title as the Nitrogen-specific "LN2 pot" — the fallback is the
    // family-generic "Nucleate pool".
    expect(ready(result({ bath }), provenance({ bathFluid: null })).bath!.title).toBe('Nucleate pool');
    expect(ready(result({ bath }), provenance({ bathFluid: 'FC72' })).bath!.title).toBe(
      'Nucleate pool',
    );
    // naturalConvection ships one fluid, so its family fallback ("Dry-ice bath") is already generic.
    const dryice = { ...bath, family: 'naturalConvection' as const };
    expect(ready(result({ bath: dryice }), provenance({ bathFluid: null })).bath!.title).toBe(
      'Dry-ice bath',
    );
  });
});

// D-V6-5: the non-fatal critical banner — critical-severity warnings on a SUCCESSFUL result are
// surfaced near the headline (the inspect-forward-honesty A4/C2 gap: a confident "T max" sat above a
// buried critical caveat). Pure presenter warning-filter logic; the real-run coupled-forward case
// (a deep-vacuum HIGH_PRESSURE_RATIO critical on an ok:true result) is exercised in
// resultsPanelModel.coupled.test.ts.
describe('critical-warning banner (D-V6-5)', () => {
  it('surfaces critical warnings on a successful result; omits the banner when none are critical', () => {
    const info: SimWarning = { code: 'SUBATMOSPHERIC_EVAP', severity: 'info', message: 'below 1 atm' };
    const warn: SimWarning = { code: 'LOOP_DEEP_VACUUM', severity: 'warning', message: 'deep vacuum' };
    const crit: SimWarning = {
      code: 'FLOODED_CHF_MARGIN',
      severity: 'critical',
      message: 'peak pool flux is 190.00% of Zuber CHF — fin-tip dryout risk (threshold check, not a prediction)',
    };
    // No critical ⇒ no banner (the warning list below the panel still carries info/warning entries).
    expect(ready(result({ warnings: [info, warn] })).criticalBanner).toBeNull();
    // A critical present ⇒ the banner lists exactly the critical warnings, in order.
    expect(ready(result({ warnings: [info, warn, crit] })).criticalBanner).toEqual([crit]);
  });
});
// -----------------------------------------------------------------------------------------------
// E12beta jet-CHF readout. The state arms are driven by the ENGINE's own warning codes (the web
// engine keeps {jetApplied, jetMultiplier, jetCapped, jetFloored} as an internal diagnostic — see
// jetChfPresentation's contract note), and the derivation is POSITIVE: `applied` holds exactly
// when JET_CHF_TRANSFER or JET_CHF_OVERRIDE is present, because those are the marks the two
// applied exits of jetChfMultiplier always leave. Review A1/UB-1 killed the negative derivation
// ("not applied ⟺ JET_CHF_DROPPED"): the vapor-only solve emits NO jet code at all.
// -----------------------------------------------------------------------------------------------
describe('E12beta jet-CHF readout', () => {
  function jetWarning(code: string): SimWarning {
    return { code, severity: code === 'JET_CHF_DROPPED' ? 'warning' : 'info', message: code };
  }

  it('is ABSENT when the accepted run did not ask for a jet (a jet-less run is unchanged)', () => {
    expect(ready(result(), provenance({ jetRequested: false })).jetChf).toBeNull();
    // ... and absent when there is no provenance at all.
    expect(ready(result(), null).jetChf).toBeNull();
  });

  it('is PRESENT with NO jet warnings at all — "not applied", and honest that no check ran', () => {
    // Review A1/UB-1. "jetRequested and zero JET_CHF_* codes" is NOT an applied state: every
    // applied credit emits TRANSFER (the unconditional configurationTransfer) or OVERRIDE. The one
    // way to reach total silence is the VAPOR-ONLY solve — no submerged face, so no CHF check ran
    // and the jet warnings never reach the outcome — which the native app already reads as "not
    // applied" on the same rig. The tooltip must NOT send the reader hunting for JET_CHF_DROPPED.
    const view = ready(result(), provenance({ jetRequested: true })).jetChf!;
    expect(namedRow(view.rows, 'CHF ceiling').value).toBe('1.00× Zuber (no credit)');
    expect(namedRow(view.rows, 'Jet credit').value).toBe('not applied');
    expect(namedRow(view.rows, 'Jet credit').tone).toBe('warning');
    expect(namedRow(view.rows, 'CHF ceiling').tooltip).toContain('no CHF check at all');
    expect(namedRow(view.rows, 'CHF ceiling').tooltip).not.toContain('JET_CHF_DROPPED');
    expect(view.hint).toBe('Threshold check with a jet-informed ceiling.');
  });

  it('UB-1 probe rig: a vapor-only solve whose jet was HARD-DROPPED still reads "not applied"', () => {
    // The rig lens U-B proved end to end on the real runPlateSim path: a footprintSpan-violating
    // array (authorable from the UI) at floodLevel 0 with vapor-space h > 0. The engine hard-drops
    // the credit, then returns on the vapor-only path BEFORE the jet warnings are merged, so the
    // result carries FLOODED_NO_SUBMERGED and not one JET_CHF_* code. An authored override on the
    // same run must not resurrect a ceiling number either: nothing was applied.
    const vaporOnly: SimWarning = {
      code: 'FLOODED_NO_SUBMERGED',
      severity: 'warning',
      message: 'no submerged face',
    };
    const view = ready(
      result({ warnings: [vaporOnly] }),
      provenance({ jetRequested: true, jetOverride: 2.5 }),
    ).jetChf!;
    expect(namedRow(view.rows, 'CHF ceiling').value).toBe('1.00× Zuber (no credit)');
    expect(namedRow(view.rows, 'Jet credit').value).toBe('not applied');
    expect(namedRow(view.rows, 'Jet credit').tone).toBe('warning');
  });

  it('a DROPPED credit reads as not applied, claims no credit, and NAMES the warning', () => {
    const view = ready(
      result({ warnings: [jetWarning('JET_CHF_DROPPED')] }),
      provenance({ jetRequested: true }),
    ).jetChf!;
    expect(namedRow(view.rows, 'CHF ceiling').value).toBe('1.00× Zuber (no credit)');
    expect(namedRow(view.rows, 'Jet credit').value).toBe('not applied');
    expect(namedRow(view.rows, 'Jet credit').tone).toBe('warning');
    // A drop DOES have a reason on the list, so this arm — and only this arm — points at it.
    expect(namedRow(view.rows, 'CHF ceiling').tooltip).toContain('JET_CHF_DROPPED');
  });

  it('a plain APPLIED credit is recognised by its TRANSFER code — ceiling above 1.00x', () => {
    const view = ready(
      result({ warnings: [jetWarning('JET_CHF_TRANSFER')] }),
      provenance({ jetRequested: true }),
    ).jetChf!;
    expect(namedRow(view.rows, 'CHF ceiling').value).toBe('above 1.00× Zuber');
    expect(namedRow(view.rows, 'Jet credit').value).toBe('applied');
    expect(namedRow(view.rows, 'Jet credit').tone).toBe('ok');
  });

  it('a CAPPED ceiling says "capped at 3.00x" — the cap, not the value it clamped', () => {
    const view = ready(
      result({ warnings: [jetWarning('JET_CHF_TRANSFER'), jetWarning('JET_CHF_CAPPED')] }),
      provenance({ jetRequested: true }),
    ).jetChf!;
    expect(namedRow(view.rows, 'CHF ceiling').value).toBe('capped at 3.00× Zuber');
    expect(namedRow(view.rows, 'Jet credit').value).toBe('applied, capped');
    expect(namedRow(view.rows, 'Jet credit').tone).toBe('ok');
  });

  it('a FLOORED ceiling says so and STAYS "applied" (the real third state)', () => {
    const view = ready(
      result({ warnings: [jetWarning('JET_CHF_TRANSFER'), jetWarning('JET_CHF_FLOORED')] }),
      provenance({ jetRequested: true }),
    ).jetChf!;
    expect(namedRow(view.rows, 'CHF ceiling').value).toBe('floored at 1.00× Zuber');
    expect(namedRow(view.rows, 'Jet credit').value).toBe('applied, floored');
  });

  it('an authored OVERRIDE states the authored multiple and labels it as an override', () => {
    const view = ready(
      result({ warnings: [jetWarning('JET_CHF_OVERRIDE')] }),
      provenance({ jetRequested: true, jetOverride: 2.5 }),
    ).jetChf!;
    expect(namedRow(view.rows, 'CHF ceiling').value).toBe('2.50× Zuber');
    expect(namedRow(view.rows, 'Jet credit').value).toBe('applied, authored override');
    // The CAP still outranks the authored value: a clamped override claims the cap.
    const capped = ready(
      result({ warnings: [jetWarning('JET_CHF_OVERRIDE'), jetWarning('JET_CHF_CAPPED')] }),
      provenance({ jetRequested: true, jetOverride: 7 }),
    ).jetChf!;
    expect(namedRow(capped.rows, 'CHF ceiling').value).toBe('capped at 3.00× Zuber');
  });

  it('never restates the engine’s reasons: two rows only, and the warnings pass through', () => {
    const warnings = [jetWarning('JET_CHF_TRANSFER'), jetWarning('JET_CHF_CAPPED')];
    const view = ready(result({ warnings }), provenance({ jetRequested: true }));
    expect(view.jetChf!.rows.map((r) => r.label)).toEqual(['CHF ceiling', 'Jet credit']);
    expect(view.warnings.map((w) => w.code)).toEqual(['JET_CHF_TRANSFER', 'JET_CHF_CAPPED']);
  });

  // E12γ (R2/R7) THE DISCLOSURE'S VISIBILITY PATH. The from-cycle resolution is surfaced with NO
  // result-schema change and NO new readout arm: the coupled layer pushes an INFO-severity
  // JET_FLOW_FROM_CYCLE row carrying the realized numbers, and the presenter passes the warning
  // list through untouched to the panel that renders it. "The readout needs no new arms" is only
  // true while that warning actually arrives, so the path is pinned end to end here.
  // Twin of the native results_panel_model_test pin — the SAME BYTES on both sides.
  //
  // E12γ review, lens 4 finding 3 == lens 2 §2.5: this pin used to carry the R2 spec's DRAFT
  // wording ("… -> Un <u> m/s"), which no engine has ever emitted — no `array total`, no `rhoF`
  // term, six digits where the emitters print `%.4g`, no terminal period, and a web-side number
  // spelling (`5.81736e-7`, `6.01163e-4`) that `formatG` is built specifically not to produce.
  // The string below is the REALIZED one, byte-copied from the byte-frozen golden
  // validation/golden/expected/wasm-cpu/coupled-singlestage-r290-jet-fromcycle-chf.json (and
  // identical to the native `%.6g/%.6g/%.6f/%.2f/%.6g/%.4g` snprintf twin — the two emitters'
  // format sequences are themselves gated by the parity pin in src/engine/coupled/pool.test.ts).
  it('E12gamma (R2): the from-cycle disclosure reaches the warning list VERBATIM', () => {
    const disclosure =
      'jet flow from cycle: 5.81736e-07 m3/s array total (mdot 0.000601163 kg/s, x_in 0.425001, ' +
      'CR 1.00, rhoF 594.2 kg/m3) - nozzle velocity 0.9259 m/s.';
    const warnings: SimWarning[] = [
      jetWarning('JET_CHF_TRANSFER'),
      { code: 'JET_FLOW_FROM_CYCLE', severity: 'info', message: disclosure },
    ];
    const view = ready(
      result({ warnings }),
      provenance({ jetRequested: true, poolFromCycle: true }),
    );
    expect(view.warnings.map((w) => w.code)).toEqual([
      'JET_CHF_TRANSFER',
      'JET_FLOW_FROM_CYCLE',
    ]);
    expect(view.warnings[1].severity).toBe('info');
    expect(view.warnings[1].message).toBe(disclosure);
    // The readout gains NO arm for the third drive — the same two rows a fixed-drive run shows.
    expect(view.jetChf!.rows.map((r) => r.label)).toEqual(['CHF ceiling', 'Jet credit']);
    expect(namedRow(view.jetChf!.rows, 'Jet credit').value).toBe('applied');
    // An info-severity disclosure never rides the critical banner.
    expect(view.criticalBanner).toBeNull();
  });
});
