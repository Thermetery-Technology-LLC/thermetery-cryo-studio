/**
 * Graph → SystemSpec compiler (see ARCHITECTURE.md "Graph → SystemSpec").
 *
 * Walks forward from each compressor's 'out' handle following edges until the
 * walk returns to the same compressor, classifies the collected part sequence
 * against the valid loop patterns, and assembles a SystemSpec:
 *
 *   single : compressor → condenser → (txv|captube) → (evaporator|coldplate) → compressor
 *   low    : compressor → cascadehx(hot-in→hot-out) → (txv|captube) → (evaporator|coldplate) → compressor
 *   high   : compressor → condenser → (txv|captube) → cascadehx(cold-in→cold-out) → compressor
 *
 * Exactly one cascade HX shared by exactly two loops (one low + one high) makes a
 * cascade system. Anything else returns spec:null with specific human errors.
 * Orphan (unused) parts produce warning-level errors; if the core loops are valid
 * the spec is still returned alongside those warnings.
 */
import type { LineSegment, LineSpec, LoopLines, LoopSpec, SystemSpec } from '../../engine/types';
import {
  PART_LABELS,
  PART_PORTS,
  type CapTubeData,
  type CascadeHxData,
  type ColdPlateData,
  type CompileOutput,
  type CompressorData,
  type CondenserData,
  type EvaporatorData,
  type PartEdge,
  type PartKind,
  type PartNode,
  type TxvData,
} from '../../store/graphTypes';

// ---------------------------------------------------------------------------
// Naming helpers
// ---------------------------------------------------------------------------

/** Human-readable part name, e.g. 'Compressor 1' for node id 'compressor-1'. */
export function partName(node: PartNode): string {
  const label = PART_LABELS[node.data.kind];
  const m = /-(\d+)$/.exec(node.id);
  return m ? `${label} ${m[1]}` : `${label} '${node.id}'`;
}

function outletDesc(node: PartNode, outHandle: string): string {
  if (node.data.kind === 'compressor') return `${partName(node)} discharge line`;
  if (node.data.kind === 'cascadehx') {
    return `${partName(node)} ${outHandle === 'hot-out' ? 'hot-side' : 'cold-side'} outlet`;
  }
  return `${partName(node)} outlet`;
}

function countParts(nodes: PartNode[]): string {
  const counts = new Map<PartKind, number>();
  for (const n of nodes) counts.set(n.data.kind, (counts.get(n.data.kind) ?? 0) + 1);
  return [...counts.entries()].map(([k, c]) => `${c} × ${PART_LABELS[k]}`).join(', ');
}

// ---------------------------------------------------------------------------
// Loop walking / classification
// ---------------------------------------------------------------------------

const EXPANSION_KINDS: readonly PartKind[] = ['txv', 'captube'];

interface Step {
  node: PartNode;
  /** Input handle the flow entered through ('in', 'hot-in' or 'cold-in'). */
  inHandle: string;
  /** The edge the flow arrived on — carries the routed-line spec, if any (v2). */
  edge: PartEdge;
}

type LoopRole = 'single' | 'low' | 'high';

interface LoopInfo {
  comp: PartNode;
  /** Parts traversed after the compressor (partial when the walk failed). */
  steps: Step[];
  /** The edge that closed the loop back into the compressor (suction line). */
  closingEdge?: PartEdge;
  loop?: LoopSpec;
  role?: LoopRole;
  /** The cascade HX node this loop passes through, if any. */
  hx?: PartNode;
  trace?: [edgeId: string, segment: GraphSegmentRole][];
}

export type GraphSegmentRole = 'suction' | 'discharge' | 'liquid' | 'twoPhase';

export interface GraphEdgeSegment {
  loopId: string;
  segment: GraphSegmentRole;
}

export interface GraphCompileTrace {
  edgeSegments: Record<string, GraphEdgeSegment>;
}

export interface CompileGraphTraceResult {
  output: CompileOutput;
  trace: GraphCompileTrace;
}

export function compileGraph(nodes: PartNode[], edges: PartEdge[]): CompileOutput {
  return compileGraphWithTrace(nodes, edges).output;
}

export function compileGraphWithTrace(
  nodes: PartNode[],
  edges: PartEdge[],
): CompileGraphTraceResult {
  const fatal: string[] = [];
  const warnings: string[] = [];

  if (nodes.length === 0) {
    return {
      output: {
        spec: null,
        errors: ['The canvas is empty — add parts from the palette to build a system.'],
      },
      trace: { edgeSegments: {} },
    };
  }

  const nodeById = new Map(nodes.map((n) => [n.id, n] as const));

  // Index edges by handle, validating handle ids and uniqueness.
  const outEdges = new Map<string, PartEdge>(); // `${source}::${sourceHandle}`
  const inEdges = new Map<string, PartEdge>(); // `${target}::${targetHandle}`
  for (const e of edges) {
    const src = nodeById.get(e.source);
    const tgt = nodeById.get(e.target);
    if (!src || !tgt) continue; // dangling edge — ignore
    const sh = e.sourceHandle ?? 'out';
    const th = e.targetHandle ?? 'in';
    if (
      !PART_PORTS[src.data.kind].outputs.includes(sh) ||
      !PART_PORTS[tgt.data.kind].inputs.includes(th)
    ) {
      fatal.push(`Invalid connection from ${partName(src)} ('${sh}') to ${partName(tgt)} ('${th}').`);
      continue;
    }
    const sKey = `${e.source}::${sh}`;
    const tKey = `${e.target}::${th}`;
    if (outEdges.has(sKey)) {
      // A branching outlet makes the walk ambiguous — hard error.
      fatal.push(`${outletDesc(src, sh)} has more than one connection — remove the extra line.`);
      continue;
    }
    outEdges.set(sKey, e);
    // Multiple feeds into one inlet are allowed here: the walks only follow
    // outlets, so this surfaces as either a shared-circuit error or an unused part.
    if (!inEdges.has(tKey)) inEdges.set(tKey, e);
  }

  const compressors = nodes.filter((n) => n.data.kind === 'compressor');
  if (compressors.length === 0) {
    return {
      output: {
        spec: null,
        errors: [
          `No compressor on the canvas — every refrigeration loop needs exactly one. Parts present: ${countParts(nodes)}.`,
        ],
      },
      trace: { edgeSegments: {} },
    };
  }

  // Compressors with no connections at all are treated as unused parts (warning),
  // unless there is no wired compressor at all.
  const isWired = (c: PartNode) => outEdges.has(`${c.id}::out`) || inEdges.has(`${c.id}::in`);
  const wired = compressors.filter(isWired);
  if (wired.length === 0) {
    for (const c of compressors) fatal.push(`${partName(c)} discharge line is not connected.`);
    return { output: { spec: null, errors: fatal }, trace: { edgeSegments: {} } };
  }

  // --- forward walk from each wired compressor ---------------------------------
  const infos: LoopInfo[] = [];
  for (const comp of wired) {
    const steps: Step[] = [];
    let closingEdge: PartEdge | undefined;
    let cur = comp;
    let outHandle = 'out';
    let failed = false;
    for (let guard = 0; ; guard++) {
      const edge = outEdges.get(`${cur.id}::${outHandle}`);
      if (!edge) {
        fatal.push(
          cur === comp
            ? `${partName(comp)} discharge line is not connected.`
            : `${outletDesc(cur, outHandle)} is not connected.`,
        );
        failed = true;
        break;
      }
      const next = nodeById.get(edge.target);
      if (!next) {
        fatal.push(`A line from ${partName(cur)} leads to a part that no longer exists.`);
        failed = true;
        break;
      }
      const th = edge.targetHandle ?? 'in';
      if (next.id === comp.id) {
        closingEdge = edge; // suction line back into the compressor
        break; // loop closed
      }
      if (next.data.kind === 'compressor') {
        fatal.push(
          `The loop starting at ${partName(comp)} runs into ${partName(next)} — each loop must contain exactly one compressor.`,
        );
        failed = true;
        break;
      }
      const revisit = steps.some(
        (s) => s.node.id === next.id && (next.data.kind !== 'cascadehx' || s.inHandle === th),
      );
      if (revisit || guard > nodes.length + 1) {
        fatal.push(
          `The loop starting at ${partName(comp)} passes through ${partName(next)} more than once without returning to the compressor.`,
        );
        failed = true;
        break;
      }
      steps.push({ node: next, inHandle: th, edge });
      cur = next;
      outHandle =
        next.data.kind === 'cascadehx' ? (th === 'hot-in' ? 'hot-out' : 'cold-out') : 'out';
    }
    const info: LoopInfo = { comp, steps, closingEdge };
    if (!failed) classifyLoop(info, fatal);
    infos.push(info);
  }

  // --- two loops must never share plain (non-cascade) parts --------------------
  const usedBy = new Map<string, PartNode>();
  const reportedPairs = new Set<string>();
  for (const info of infos) {
    for (const s of info.steps) {
      if (s.node.data.kind === 'cascadehx') continue;
      const prev = usedBy.get(s.node.id);
      if (prev && prev.id !== info.comp.id) {
        const pair = `${prev.id}|${info.comp.id}`;
        if (!reportedPairs.has(pair)) {
          reportedPairs.add(pair);
          fatal.push(
            `Two loops share the same refrigerant circuit: ${partName(s.node)} belongs to both the ${partName(prev)} loop and the ${partName(info.comp)} loop.`,
          );
        }
      } else {
        usedBy.set(s.node.id, info.comp);
      }
    }
  }

  // --- cascade HX port-feed rules (independent of the walks, for specificity) --
  for (const hx of nodes) {
    if (hx.data.kind !== 'cascadehx') continue;
    const hotFeed = inEdges.get(`${hx.id}::hot-in`);
    if (hotFeed) {
      const src = nodeById.get(hotFeed.source);
      if (src && src.data.kind !== 'compressor') {
        fatal.push(
          `Cascade HX hot side must be fed by a compressor — ${partName(hx)} hot inlet is fed by ${partName(src)}.`,
        );
      }
    }
    const coldFeed = inEdges.get(`${hx.id}::cold-in`);
    if (coldFeed) {
      const src = nodeById.get(coldFeed.source);
      if (src && !EXPANSION_KINDS.includes(src.data.kind)) {
        fatal.push(
          `Cascade HX cold side must be fed by an expansion device (TXV or cap tube) — ${partName(hx)} cold inlet is fed by ${partName(src)}.`,
        );
      }
    }
  }

  // --- system assembly ----------------------------------------------------------
  let spec: SystemSpec | null = null;
  if (fatal.length === 0) {
    const valid = infos.filter((i) => i.loop !== undefined);
    const lows = valid.filter((i) => i.role === 'low');
    const highs = valid.filter((i) => i.role === 'high');
    const singles = valid.filter((i) => i.role === 'single');

    if (valid.length === 1) {
      const only = valid[0];
      if (only.role === 'single') {
        spec = { kind: 'single', loops: [only.loop!] };
      } else if (only.role === 'low') {
        fatal.push(
          `${partName(only.hx!)} cold side is not part of any loop — a cascade needs a high-stage loop (compressor → condenser → expansion device → cascade HX cold side).`,
        );
      } else {
        fatal.push(
          `${partName(only.hx!)} hot side is not part of any loop — a cascade needs a low-stage loop (compressor → cascade HX hot side → expansion device → evaporator or cold plate).`,
        );
      }
    } else if (valid.length === 2) {
      if (lows.length === 1 && highs.length === 1) {
        const lo = lows[0];
        const hi = highs[0];
        if (lo.hx!.id !== hi.hx!.id) {
          fatal.push(
            `The low stage (${partName(lo.comp)}) and the high stage (${partName(hi.comp)}) use two different cascade HXs — both loops must share the same one.`,
          );
        } else {
          spec = {
            kind: 'cascade',
            loops: [lo.loop!, hi.loop!],
            cascadeHX: { UA: (lo.hx!.data as CascadeHxData).UA },
          };
        }
      } else if (singles.length === 2) {
        fatal.push(
          'Two independent single-stage loops found — Cryo Studio simulates one system at a time. Couple them through a cascade HX or remove one loop.',
        );
      } else if (lows.length === 2) {
        fatal.push(
          'Both loops reject heat into a cascade HX hot side — a cascade needs one high-stage loop on the cold side (compressor → condenser → expansion device → cascade HX cold side).',
        );
      } else if (highs.length === 2) {
        fatal.push(
          'Both loops absorb heat from a cascade HX cold side — a cascade needs one low-stage loop on the hot side (compressor → cascade HX hot side → expansion device → evaporator or cold plate).',
        );
      } else {
        const cas = (lows[0] ?? highs[0])!;
        const single = singles[0]!;
        const missingSide = cas.role === 'low' ? 'cold' : 'hot';
        fatal.push(
          `Found one complete single-stage loop (${partName(single.comp)}) and one cascade ${cas.role}-stage loop (${partName(cas.comp)}), but the ${partName(cas.hx!)} ${missingSide} side is not connected into a loop.`,
        );
      }
    } else if (valid.length > 2) {
      fatal.push(
        `Only single-stage and two-stage cascade systems are supported — found ${valid.length} compressor loops.`,
      );
    }
    // valid.length === 0 with no fatal cannot happen: every failed walk/classify pushed a fatal.
  }

  // --- orphan (unused) parts — warning level ------------------------------------
  const used = new Set<string>();
  for (const info of infos) {
    used.add(info.comp.id);
    for (const s of info.steps) used.add(s.node.id);
  }
  for (const n of nodes) {
    if (!used.has(n.id)) {
      warnings.push(`Unused part: ${partName(n)} is not connected to the refrigerant circuit.`);
    }
  }

  if (fatal.length > 0) {
    return {
      output: { spec: null, errors: [...fatal, ...warnings] },
      trace: { edgeSegments: {} },
    };
  }
  const edgeSegments: Record<string, GraphEdgeSegment> = {};
  for (const info of infos) {
    for (const [edgeId, segment] of info.trace ?? []) {
      edgeSegments[edgeId] = { loopId: info.comp.id, segment };
    }
  }
  return { output: { spec, errors: warnings }, trace: { edgeSegments } };
}

// ---------------------------------------------------------------------------
// Sequence classification → LoopSpec
// ---------------------------------------------------------------------------

/** Copy the routed-line spec riding on an edge (known fields only), if any. */
function edgeLine(edge: PartEdge | undefined): LineSpec | undefined {
  const l = edge?.data?.line;
  if (l === undefined) return undefined;
  const out: LineSpec = {
    length: l.length,
    innerDiameter: l.innerDiameter,
    bendCount: l.bendCount,
  };
  if (l.totalBendAngle !== undefined) out.totalBendAngle = l.totalBendAngle;
  if (l.heatGain !== undefined) out.heatGain = l.heatGain;
  if (l.segments !== undefined) {
    out.segments = l.segments.map((s) => {
      const seg: LineSegment = {
        length: s.length,
        innerDiameter: s.innerDiameter,
        bendCount: s.bendCount,
      };
      if (s.totalBendAngle !== undefined) seg.totalBendAngle = s.totalBendAngle;
      if (s.heatGain !== undefined) seg.heatGain = s.heatGain;
      return seg;
    });
  }
  return out;
}

/** Classify a successfully closed walk. Fills info.loop/role/hx or pushes fatal errors. */
function classifyLoop(info: LoopInfo, fatal: string[]): void {
  const { comp, steps } = info;
  const loopName = `The ${partName(comp)} loop`;
  const before = fatal.length;

  const rejecters = steps.filter(
    (s) =>
      s.node.data.kind === 'condenser' ||
      (s.node.data.kind === 'cascadehx' && s.inHandle === 'hot-in'),
  );
  const expansions = steps.filter((s) => EXPANSION_KINDS.includes(s.node.data.kind));
  const absorbers = steps.filter(
    (s) =>
      s.node.data.kind === 'evaporator' ||
      s.node.data.kind === 'coldplate' ||
      (s.node.data.kind === 'cascadehx' && s.inHandle === 'cold-in'),
  );

  if (rejecters.length === 0) {
    fatal.push(
      `${loopName} has no heat rejection — the compressor must discharge into a condenser (or into the cascade HX hot side for a low stage).`,
    );
  } else if (rejecters.length > 1) {
    fatal.push(
      `${loopName} has ${rejecters.length} heat-rejection stages (${rejecters.map((s) => partName(s.node)).join(', ')}) — exactly one is allowed.`,
    );
  }
  if (expansions.length === 0) {
    fatal.push(
      `${loopName} has no expansion device — add a TXV or cap tube between the condenser and the evaporator.`,
    );
  } else if (expansions.length > 1) {
    fatal.push(
      `${loopName} has ${expansions.length} expansion devices (${expansions.map((s) => partName(s.node)).join(', ')}) — exactly one is allowed.`,
    );
  }
  if (absorbers.length === 0) {
    fatal.push(
      `${loopName} has no heat absorber — add an evaporator or cold plate (or feed the cascade HX cold side for a high stage).`,
    );
  } else if (absorbers.length > 1) {
    fatal.push(
      `${loopName} has ${absorbers.length} heat absorbers (${absorbers.map((s) => partName(s.node)).join(', ')}) — exactly one is allowed.`,
    );
  }
  if (fatal.length > before) return;

  const rej = rejecters[0];
  const exp = expansions[0];
  const abs = absorbers[0];

  const iRej = steps.indexOf(rej);
  const iExp = steps.indexOf(exp);
  const iAbs = steps.indexOf(abs);
  if (!(iRej < iExp && iExp < iAbs)) {
    fatal.push(
      `${loopName} is plumbed in the wrong order — flow must run compressor → condenser (or cascade HX hot side) → expansion device → evaporator (or cold plate / cascade HX cold side) → compressor.`,
    );
    return;
  }
  if (rej.node.data.kind === 'cascadehx' && abs.node.data.kind === 'cascadehx') {
    fatal.push(
      `${loopName} uses the cascade HX for both heat rejection and heat absorption — a loop may only use one side of it.`,
    );
    return;
  }

  const c = comp.data as CompressorData;
  if (typeof c.refrigerant !== 'string' || c.refrigerant.length === 0) {
    fatal.push(`${partName(comp)} has no refrigerant selected.`);
    return;
  }
  if (!Number.isFinite(c.displacement) || c.displacement <= 0) {
    fatal.push(`${partName(comp)} displacement must be a positive number.`);
    return;
  }
  if (!Number.isFinite(c.speed) || c.speed <= 0) {
    fatal.push(`${partName(comp)} speed must be a positive number.`);
    return;
  }

  const loop: LoopSpec = {
    id: comp.id,
    refrigerant: c.refrigerant,
    compressor: {
      displacement: c.displacement,
      speed: c.speed,
      etaVolumetric: c.etaVolumetric,
      etaVolSlope: c.etaVolSlope,
      etaIsentropic: c.etaIsentropic,
      heatLossFraction: c.heatLossFraction,
    },
    expansion:
      exp.node.data.kind === 'txv'
        ? { kind: 'txv', superheat: (exp.node.data as TxvData).superheat }
        : {
            kind: 'captube',
            diameter: (exp.node.data as CapTubeData).diameter,
            length: (exp.node.data as CapTubeData).length,
          },
  };
  // E4/P3: commanded charge rides the spec in kg (the node stores grams); present iff > 0 —
  // absent ⇒ M1 manual level. The cycle solver never reads it (computeCharge stays
  // forward-only); native compile.cpp mirrors this emit rule for --check-spec parity.
  if (typeof c.refrigerantCharge === 'number' && c.refrigerantCharge > 0) {
    loop.refrigerantCharge = c.refrigerantCharge / 1000;
  }

  let role: LoopRole = 'single';
  let hx: PartNode | undefined;

  if (rej.node.data.kind === 'condenser') {
    const d = rej.node.data as CondenserData;
    loop.condenser = {
      UA: d.UA,
      mediumInletT: d.mediumInletT,
      mediumFlowCapacity: d.mediumFlowCapacity,
      subcooling: d.subcooling,
    };
  } else {
    role = 'low';
    hx = rej.node;
  }

  if (abs.node.data.kind === 'evaporator') {
    const d = abs.node.data as EvaporatorData;
    loop.evaporator = {
      mode: 'thermal',
      UA: d.UA,
      mediumInletT: d.mediumInletT,
      mediumFlowCapacity: d.mediumFlowCapacity,
    };
  } else if (abs.node.data.kind === 'coldplate') {
    const d = abs.node.data as ColdPlateData;
    loop.evaporator = { mode: 'imposedLoad', Q: d.Q };
    // E4/P4: flooded cycle exit rides the spec iff true (canonical-absent; native
    // compile.cpp mirrors this emit rule for --check-spec parity).
    if (d.flooded === true) loop.evaporator.flooded = true;
    // E1: plate-derived evaporator ΔP (Apply-to-loop) rides pass 2's suction
    // term; absent/0 keeps the solver's prior behavior byte-identical.
    if (Number.isFinite(d.evapDP) && d.evapDP > 0) loop.evapDP = d.evapDP;
  } else {
    role = 'high';
    hx = abs.node;
  }

  // Routed-line specs (v2): each valid loop is exactly the four hops
  // comp→rejecter (discharge), rejecter→expansion (liquid), expansion→absorber
  // (twoPhase), absorber→comp (suction) — cascade identical, with the cascade
  // HX sides in the rejecter/absorber roles. Edges without data.line leave
  // their segment (and, if none at all, loop.lines) absent — engine v1 path.
  const discharge = edgeLine(rej.edge);
  const liquid = edgeLine(exp.edge);
  const twoPhase = edgeLine(abs.edge);
  const suction = edgeLine(info.closingEdge);
  if (discharge || liquid || twoPhase || suction) {
    const lines: LoopLines = {};
    if (suction) lines.suction = suction;
    if (discharge) lines.discharge = discharge;
    if (liquid) lines.liquid = liquid;
    if (twoPhase) lines.twoPhase = twoPhase;
    loop.lines = lines;
  }

  info.loop = loop;
  info.role = role;
  info.hx = hx;
  info.trace = [
    [rej.edge.id, 'discharge'],
    [exp.edge.id, 'liquid'],
    [abs.edge.id, 'twoPhase'],
    [info.closingEdge!.id, 'suction'],
  ];
}
