import { beforeAll, describe, expect, it } from 'vitest';
import { demos } from './demos';
import { useAppStore } from './appStore';
import { compileGraph } from '../domain/graph/compile';
import { solveSystem } from '../engine/cycle';
import { getProps } from '../engine/props';
import type { PropsAPI } from '../engine/props/api';
import type { SystemResult, SystemSpec } from '../engine/types';
import { defaultPartData, PART_PORTS, type PartKind } from './graphTypes';
import type {
  CascadeHxData,
  ColdPlateData,
  CompressorData,
  CondenserData,
  TxvData,
} from './graphTypes';

const KINDS = Object.keys(PART_PORTS) as PartKind[];

describe('demos: structural validity', () => {
  it('exports exactly four demos with unique ids and non-empty metadata', () => {
    expect(demos).toHaveLength(4);
    const ids = demos.map((d) => d.id);
    expect(new Set(ids).size).toBe(4);
    for (const d of demos) {
      expect(d.name.length).toBeGreaterThan(0);
      expect(d.description.length).toBeGreaterThan(0);
    }
  });

  for (const demo of demos) {
    describe(demo.name, () => {
      const nodeById = new Map(demo.nodes.map((n) => [n.id, n]));

      it('has unique node and edge ids', () => {
        expect(nodeById.size).toBe(demo.nodes.length);
        expect(new Set(demo.edges.map((e) => e.id)).size).toBe(demo.edges.length);
      });

      it('node ids cannot collide with store-generated addPart ids', () => {
        // addPart() generates ids of the form `${kind}-${counter}`
        for (const n of demo.nodes) {
          expect(n.id).not.toMatch(new RegExp(`^(${KINDS.join('|')})-\\d+$`));
        }
      });

      it('every node has a valid kind, matching type, complete data, finite position', () => {
        for (const n of demo.nodes) {
          const kind = n.data.kind as PartKind;
          expect(KINDS).toContain(kind);
          expect(n.type).toBe(kind);
          // complete per-kind data: at least every key of the default shape
          for (const key of Object.keys(defaultPartData(kind))) {
            expect(n.data, `${n.id} missing ${key}`).toHaveProperty(key);
          }
          expect(Number.isFinite(n.position.x)).toBe(true);
          expect(Number.isFinite(n.position.y)).toBe(true);
        }
      });

      it('every edge references existing nodes and legal handles, out -> in', () => {
        for (const e of demo.edges) {
          const src = nodeById.get(e.source);
          const tgt = nodeById.get(e.target);
          expect(src, `edge ${e.id} source`).toBeDefined();
          expect(tgt, `edge ${e.id} target`).toBeDefined();
          expect(typeof e.sourceHandle).toBe('string');
          expect(typeof e.targetHandle).toBe('string');
          expect(PART_PORTS[src!.data.kind as PartKind].outputs).toContain(e.sourceHandle);
          expect(PART_PORTS[tgt!.data.kind as PartKind].inputs).toContain(e.targetHandle);
        }
      });

      it('every port of every node is connected exactly once (closed loops)', () => {
        const usedOutputs = demo.edges.map((e) => `${e.source}:${e.sourceHandle}`);
        const usedInputs = demo.edges.map((e) => `${e.target}:${e.targetHandle}`);
        expect(new Set(usedOutputs).size).toBe(usedOutputs.length);
        expect(new Set(usedInputs).size).toBe(usedInputs.length);
        for (const n of demo.nodes) {
          const ports = PART_PORTS[n.data.kind as PartKind];
          for (const out of ports.outputs) {
            expect(usedOutputs, `${n.id}:${out} unconnected`).toContain(`${n.id}:${out}`);
          }
          for (const inp of ports.inputs) {
            expect(usedInputs, `${n.id}:${inp} unconnected`).toContain(`${n.id}:${inp}`);
          }
        }
      });
    });
  }
});

describe('demo 1: R290 chiller, 1 kW cold plate', () => {
  const demo = demos[0];
  const byKind = (k: PartKind) => demo.nodes.filter((n) => n.data.kind === k);

  it('is a single-stage ring: compressor, condenser, txv, coldplate', () => {
    expect(demo.nodes).toHaveLength(4);
    expect(demo.edges).toHaveLength(4);
    for (const k of ['compressor', 'condenser', 'txv', 'coldplate'] as PartKind[]) {
      expect(byKind(k)).toHaveLength(1);
    }
  });

  it('has the specified part parameters (SI)', () => {
    const comp = byKind('compressor')[0].data as CompressorData;
    expect(comp.refrigerant).toBe('R290');
    expect(comp.displacement).toBeCloseTo(16e-6, 12);
    expect(comp.speed).toBeCloseTo(48.33, 6);
    expect(comp.etaVolumetric).toBe(0.85);
    expect(comp.etaVolSlope).toBe(0.02);
    expect(comp.etaIsentropic).toBe(0.65);
    expect(comp.heatLossFraction).toBe(0.1);

    const cond = byKind('condenser')[0].data as CondenserData;
    expect(cond.UA).toBe(250);
    expect(cond.mediumInletT).toBe(298.15);
    expect(cond.mediumFlowCapacity).toBe(800);
    expect(cond.subcooling).toBe(3);

    const txv = byKind('txv')[0].data as TxvData;
    expect(txv.superheat).toBe(6);

    const plate = byKind('coldplate')[0].data as ColdPlateData;
    expect(plate.Q).toBe(1000);
    expect(plate.linkedToPlateLab).toBe(false);
  });

  it('follows compressor -> condenser -> txv -> coldplate -> compressor', () => {
    const next = new Map(demo.edges.map((e) => [e.source, e.target]));
    const comp = demo.nodes.find((n) => n.data.kind === 'compressor')!;
    const order: PartKind[] = [];
    let cur = comp.id;
    for (let i = 0; i < 4; i++) {
      cur = next.get(cur)!;
      order.push(demo.nodes.find((n) => n.id === cur)!.data.kind as PartKind);
    }
    expect(order).toEqual(['condenser', 'txv', 'coldplate', 'compressor']);
  });
});

describe('demo 2: cascade -45 C, 400 W', () => {
  const demo = demos[1];
  const byKind = (k: PartKind) => demo.nodes.filter((n) => n.data.kind === k);

  it('has two compressors, one shared cascadehx, condenser, two txv, coldplate', () => {
    expect(demo.nodes).toHaveLength(7);
    expect(demo.edges).toHaveLength(8);
    expect(byKind('compressor')).toHaveLength(2);
    expect(byKind('cascadehx')).toHaveLength(1);
    expect(byKind('condenser')).toHaveLength(1);
    expect(byKind('txv')).toHaveLength(2);
    expect(byKind('coldplate')).toHaveLength(1);
  });

  it('low stage is R507A feeding the cascade hot side; plate is 400 W, linked', () => {
    const cascade = byKind('cascadehx')[0];
    expect((cascade.data as CascadeHxData).UA).toBe(120);

    const intoHot = demo.edges.find(
      (e) => e.target === cascade.id && e.targetHandle === 'hot-in',
    )!;
    const lowComp = demo.nodes.find((n) => n.id === intoHot.source)!;
    const low = lowComp.data as CompressorData;
    expect(low.refrigerant).toBe('R507A');
    expect(low.displacement).toBeCloseTo(9e-6, 12);
    expect(low.etaVolumetric).toBe(0.8);
    expect(low.etaIsentropic).toBe(0.6);

    // hot-out -> low txv (6 K) -> cold plate -> low compressor
    const hotOut = demo.edges.find(
      (e) => e.source === cascade.id && e.sourceHandle === 'hot-out',
    )!;
    const lowTxv = demo.nodes.find((n) => n.id === hotOut.target)!;
    expect((lowTxv.data as TxvData).superheat).toBe(6);

    const plate = byKind('coldplate')[0].data as ColdPlateData;
    expect(plate.Q).toBe(400);
    expect(plate.linkedToPlateLab).toBe(true);
  });

  it('high stage is R290 through condenser and 5 K txv into the cascade cold side', () => {
    const cascade = byKind('cascadehx')[0];
    const coldOut = demo.edges.find(
      (e) => e.source === cascade.id && e.sourceHandle === 'cold-out',
    )!;
    const hiComp = demo.nodes.find((n) => n.id === coldOut.target)!;
    const hi = hiComp.data as CompressorData;
    expect(hi.refrigerant).toBe('R290');
    expect(hi.displacement).toBeCloseTo(14e-6, 12);
    expect(hi.etaVolumetric).toBe(0.85);
    expect(hi.etaIsentropic).toBe(0.65);

    // high compressor -> condenser
    const hiOut = demo.edges.find((e) => e.source === hiComp.id)!;
    const cond = demo.nodes.find((n) => n.id === hiOut.target)!;
    expect(cond.data.kind).toBe('condenser');
    expect((cond.data as CondenserData).UA).toBe(250);
    expect((cond.data as CondenserData).mediumInletT).toBe(298.15);
    expect((cond.data as CondenserData).mediumFlowCapacity).toBe(800);
    expect((cond.data as CondenserData).subcooling).toBe(3);

    // condenser -> high txv (5 K) -> cascade cold-in
    const condOut = demo.edges.find((e) => e.source === cond.id)!;
    const hiTxv = demo.nodes.find((n) => n.id === condOut.target)!;
    expect(hiTxv.data.kind).toBe('txv');
    expect((hiTxv.data as TxvData).superheat).toBe(5);
    const txvOut = demo.edges.find((e) => e.source === hiTxv.id)!;
    expect(txvOut.target).toBe(cascade.id);
    expect(txvOut.targetHandle).toBe('cold-in');
  });

  it('demos are safe to deep-clone for setGraph', () => {
    const clone = structuredClone(demo.nodes);
    expect(clone).toEqual(demo.nodes);
    expect(clone[0]).not.toBe(demo.nodes[0]);
  });
});

// ---------------------------------------------------------------------------
// End-to-end integrity: compile each demo graph and solve it with real
// CoolProp properties. These are the first things a user runs — they must
// converge and produce plausible numbers.
// ---------------------------------------------------------------------------

describe('demo integrity: compileGraph → solveSystem (real CoolProp)', () => {
  let props: PropsAPI;

  beforeAll(async () => {
    props = await getProps();
  }, 60_000);

  function compileDemo(index: number): SystemSpec {
    const demo = demos[index];
    const { spec, errors } = compileGraph(
      structuredClone(demo.nodes),
      structuredClone(demo.edges),
    );
    expect(errors, `demo '${demo.id}' compile diagnostics`).toEqual([]);
    expect(spec, `demo '${demo.id}' should compile`).not.toBeNull();
    return spec!;
  }

  function expectEnergyBalance(result: SystemResult) {
    for (const loop of result.loops) {
      const heatLoss = 0.1; // both demos use heatLossFraction 0.1
      const expected = loop.Qevap + loop.Wcomp * (1 - heatLoss);
      expect(Math.abs(loop.Qcond - expected) / expected).toBeLessThan(1e-3);
    }
  }

  it('demo 1 (R290 chiller) solves: netCapacity ≈ 1000 W, COP > 1', () => {
    const spec = compileDemo(0);
    expect(spec.kind).toBe('single');

    const result = solveSystem(spec, props);
    expect(result.error).toBeUndefined();
    expect(result.ok).toBe(true);
    expect(result.netCapacity).toBeCloseTo(1000, -1); // within ±0.5 W of the imposed load
    expect(result.systemCOP).toBeGreaterThan(1);
    expect(result.systemCOP).toBeLessThan(6);

    const loop = result.loops[0];
    expect(loop.refrigerant).toBe('R290');
    // plausible operating envelope: evaporating below ambient, condensing above 25 °C
    expect(loop.Te).toBeLessThan(298.15);
    expect(loop.Te).toBeGreaterThan(213.15);
    expect(loop.Tc).toBeGreaterThan(298.15);
    expect(loop.Tc).toBeLessThan(363.15);
    expect(loop.pressureRatio).toBeGreaterThan(1);
    expect(loop.massFlow).toBeGreaterThan(0);
    expect(loop.suctionSuperheat).toBeCloseTo(6, 1);
    expect(loop.subcooling).toBeCloseTo(3, 1);
    expectEnergyBalance(result);

    const critical = [...result.warnings, ...loop.warnings].filter(
      (w) => w.severity === 'critical',
    );
    expect(critical, JSON.stringify(critical)).toEqual([]);
  });

  it('demo 2 (cascade) solves: netCapacity ≈ 400 W, low-stage Te < −35 °C', () => {
    const spec = compileDemo(1);
    expect(spec.kind).toBe('cascade');
    expect(spec.loops[0].refrigerant).toBe('R507A'); // low stage first
    expect(spec.loops[1].refrigerant).toBe('R290');

    const result = solveSystem(spec, props);
    expect(result.error).toBeUndefined();
    expect(result.ok).toBe(true);
    expect(result.netCapacity).toBeCloseTo(400, -1);
    expect(result.systemCOP).toBeGreaterThan(0.4);
    expect(result.systemCOP).toBeLessThan(3);

    const [low, high] = result.loops;
    expect(low.Te).toBeLessThan(238.15); // < −35 °C at the cold end
    expect(low.Te).toBeGreaterThan(198.15); // but not absurdly cold
    expect(high.Tc).toBeGreaterThan(298.15); // rejecting above 25 °C ambient
    // the cascade HX must transfer the low-stage heat rejection into the high stage
    expect(result.cascadeQ).toBeDefined();
    expect(result.cascadeQ!).toBeGreaterThan(400);
    expect(high.Qevap).toBeCloseTo(result.cascadeQ!, -1);
    // high-stage evaporating T sits between the low-stage condensing T and ambient
    expect(high.Te).toBeLessThan(low.Tc);
    expectEnergyBalance(result);

    const critical = [...result.warnings, ...low.warnings, ...high.warnings].filter(
      (w) => w.severity === 'critical',
    );
    expect(critical, JSON.stringify(critical)).toEqual([]);
  });

  // -------------------------------------------------------------------------
  // v2 routed-line writeback, end to end through the store: load demo 2, set a
  // suction LineSpec on the low-stage absorber→compressor edge via setEdgeLine,
  // recompile, and solve. Exercises the full 3D-router→engine seam
  // (setEdgeLine → edge.data.line → compileGraph segment mapping →
  // LoopSpec.lines → evalCycleCore ΔP path → LoopResult.lineDrops).
  // -------------------------------------------------------------------------

  it('demo 2 + 6 m × 10 mm suction line via setEdgeLine: lines.suction compiles, solve stays ok, ΔP reported', () => {
    // Baseline: demo 2 exactly as shipped (no lines).
    const base = solveSystem(compileDemo(1), props);
    expect(base.ok).toBe(true);

    // Load demo 2 into the app store and attach the routed suction line to the
    // low-stage cold plate → compressor edge (the suction hop of loop 0).
    const demo = demos[1];
    const store = useAppStore.getState();
    store.setGraph(structuredClone(demo.nodes), structuredClone(demo.edges));
    store.setEdgeLine('demo2-e-plate-complo', {
      length: 6, // m
      innerDiameter: 0.01, // 10 mm
      bendCount: 4,
    });
    expect(useAppStore.getState().cycleStale).toBe(true);

    const { nodes, edges } = useAppStore.getState();
    const { spec, errors } = compileGraph(nodes, edges);
    expect(errors).toEqual([]);
    expect(spec).not.toBeNull();
    expect(spec!.loops[0].refrigerant).toBe('R507A'); // low stage first
    expect(spec!.loops[0].lines?.suction).toEqual({
      length: 6,
      innerDiameter: 0.01,
      bendCount: 4,
    });
    // only the suction hop carries a line; the other three segments stay absent
    expect(spec!.loops[0].lines?.discharge).toBeUndefined();
    expect(spec!.loops[0].lines?.liquid).toBeUndefined();
    expect(spec!.loops[0].lines?.twoPhase).toBeUndefined();
    expect(spec!.loops[1].lines).toBeUndefined();

    const result = solveSystem(spec!, props);
    expect(result.error).toBeUndefined();
    expect(result.ok).toBe(true);

    const low = result.loops[0];
    expect(low.lineDrops).toBeDefined();
    expect(low.lineDrops!.suction).toBeGreaterThan(0);
    // flange pressure reflects the drop exactly
    expect(low.P1).toBeCloseTo(low.Pe - low.lineDrops!.suction, 6);

    // The suction ΔP costs compressor capacity (lower flange density → lower
    // mdot at a given Pe). With an IMPOSED-LOAD evaporator the solver must
    // float Pe UP to keep delivering the 400 W plate load, so the solved
    // evaporating temperature is strictly WARMER than the no-lines baseline —
    // the engineering cost of a long suction line. (Measured: +0.17 K for
    // 6 m × 10 mm at ~950 Pa drop.)
    expect(low.Te).toBeGreaterThan(base.loops[0].Te);
    // ...but the line ΔP is a small perturbation, not a regime change.
    expect(low.Te - base.loops[0].Te).toBeLessThan(2);
  });

  // -------------------------------------------------------------------------
  // Thermetery user-authored demos (real measured compressor data — preserved
  // verbatim). These are the primary solve-proof for demos[2] and demos[3].
  // Headline numbers (win32/node, this platform):
  //   cascade  : Te_low ≈ 203.37 K (−69.8 °C), cap 300 W, COP 0.430, cascadeQ 588.9 W, 6 iters, 0 warnings
  //   single   : Te ≈ 225.51 K (−47.6 °C), cap 500 W, COP 0.949, PR 16.7, 4 iters, HIGH_PRESSURE_RATIO (critical)
  // -------------------------------------------------------------------------

  it('demo 3 (Thermetery cascade R404A/R1150) solves: cap ≈ 300 W, low-stage Te < −60 °C, cascadeQ > 300 W, no critical warnings', () => {
    const spec = compileDemo(2);
    expect(spec.kind).toBe('cascade');
    expect(spec.loops[0].refrigerant).toBe('R1150'); // low stage (ethylene) first
    expect(spec.loops[1].refrigerant).toBe('R404A');

    const result = solveSystem(spec, props);
    expect(result.error).toBeUndefined();
    expect(result.ok).toBe(true);
    expect(result.netCapacity).toBeCloseTo(300, -1); // delivers the imposed 300 W plate load
    expect(result.systemCOP).toBeGreaterThan(0.3);
    expect(result.systemCOP).toBeLessThan(1);

    const [low, high] = result.loops;
    expect(low.Te).toBeLessThan(213.15); // R1150 low stage reaches < −60 °C (≈ −69.8 °C)
    expect(low.Te).toBeGreaterThan(193.15); // but not absurdly cold
    expect(high.Tc).toBeGreaterThan(303.15); // high stage rejects above the 30 °C ambient
    // the cascade HX carries the low-stage heat rejection into the high stage
    expect(result.cascadeQ).toBeDefined();
    expect(result.cascadeQ!).toBeGreaterThan(300);
    expect(high.Qevap).toBeCloseTo(result.cascadeQ!, -1);
    expect(high.Te).toBeLessThan(low.Tc); // interstage sits between low condensing and ambient
    expect(low.suctionSuperheat).toBeCloseTo(6, 1);
    expect(high.suctionSuperheat).toBeCloseTo(5, 1);
    expectEnergyBalance(result);

    const critical = [...result.warnings, ...low.warnings, ...high.warnings].filter(
      (w) => w.severity === 'critical',
    );
    expect(critical, JSON.stringify(critical)).toEqual([]);
  });

  it('demo 4 (Thermetery 2 HP single-stage R404A) solves: cap ≈ 500 W, and surfaces the documented HIGH_PRESSURE_RATIO caveat', () => {
    const spec = compileDemo(3);
    expect(spec.kind).toBe('single');

    const result = solveSystem(spec, props);
    expect(result.error).toBeUndefined();
    expect(result.ok).toBe(true);
    expect(result.netCapacity).toBeCloseTo(500, -1); // delivers the imposed 500 W plate load
    expect(result.systemCOP).toBeGreaterThan(0.5);
    expect(result.systemCOP).toBeLessThan(2);

    const loop = result.loops[0];
    expect(loop.refrigerant).toBe('R404A');
    expect(loop.Te).toBeLessThan(273.15);
    expect(loop.Te).toBeGreaterThan(213.15); // floats to ≈ −47.6 °C
    expect(loop.Tc).toBeGreaterThan(303.15); // condensing above the 30 °C ambient
    expect(loop.suctionSuperheat).toBeCloseTo(8, 1);
    expect(loop.subcooling).toBeCloseTo(4, 1);
    expect(loop.pressureRatio).toBeGreaterThan(10); // aggressive single-stage PR (≈ 16.7)
    expect(loop.massFlow).toBeGreaterThan(0);
    expectEnergyBalance(result);

    // DOCUMENTED CAVEAT (finding, not a bug): the user's real 2 HP NJX2219GK is oversized for the
    // 500 W plate at a 30 °C ambient, so the imposed-load solver floats the evaporator down to
    // ≈ −47.6 °C, giving a pressure ratio ≈ 16.7 — beyond typical single-stage practice. The engine
    // raises the critical HIGH_PRESSURE_RATIO advisory. The design is preserved verbatim (measured
    // compressor characterization); the demo CONVERGES (ok, energy-balanced, delivers 500 W), so the
    // caveat is asserted as the expected characteristic of this operating point rather than tuned away.
    const codes = [...result.warnings, ...loop.warnings].map((w) => w.code);
    expect(codes).toContain('HIGH_PRESSURE_RATIO');
  });
});
