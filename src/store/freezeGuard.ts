/**
 * E17 W1 — the web freeze guard: what a loaded design file carries that the web would drop on a
 * save, or keeps but does not solve.
 *
 * `analyzeDesignForFreeze` is pure and reads the file alone. It never looks at the session (the web
 * keeps the session's mesh on load and never reads one from the file), so it adopts the parsed
 * design onto a FRESH default state.
 *
 * "dropped" is derived, not listed: parse the file with the web's own parser, adopt it with the
 * web's own adoption onto a fresh default state, serialize that with the web's own serializer, and
 * report the key paths present in the file and absent from the result. Presence is compared, not
 * values (the web may normalise a number or fill a default). Array elements that carry an id are
 * matched by id, others by index. A null, an empty object or an empty array is not content. A key
 * the desktop app adds later is therefore caught with no web change.
 *
 * "not solved" is by name, each entry checked against the web code (E17 W1 inventory, 2026-11-24):
 * `derivePlateInput` (plateInput.ts) never reads `sourceBodiesRaw`, `interfacesRaw`, `loopRaw` or
 * `transientRaw`, and nothing under src/engine or src/domain reads a source's `powerProfile`.
 */
import { planDesignAdoption } from './designAdoption';
import { parseDesignFile, serializeDesignFile } from './designFile';
import { CURRENT_DESIGN_VERSION } from './designValidation';
import {
  EMPTY_FREEZE_SIDE,
  type FreezeGuard,
  type FreezeGuardSide,
} from './freezeGuardSelectors';
import { defaultPlateChannelsUI } from './plateInput';
import { defaultPlateLabState } from './plateSlice';

/** The ambient the cycle slice starts with; the serializer always writes both keys. */
const FRESH_AMBIENT = { T: 298.15, relHumidity: 0.45 } as const;

/** JSON.parse with the reviver the web's parser uses (`mediumFlowCapacity: "Infinity"`). */
function parseRaw(json: string): unknown {
  return JSON.parse(json, (key, value: unknown) =>
    key === 'mediumFlowCapacity' && value === 'Infinity' ? Number.POSITIVE_INFINITY : value,
  );
}

function isRecord(value: unknown): value is Record<string, unknown> {
  return value !== null && typeof value === 'object' && !Array.isArray(value);
}

/** Null, an empty object and an empty array are not content; neither is a container of only those. */
export function hasContent(value: unknown): boolean {
  if (value === null || value === undefined) return false;
  if (Array.isArray(value)) return value.some(hasContent);
  if (isRecord(value)) return Object.values(value).some(hasContent);
  return true;
}

function elementId(value: unknown): string | null {
  if (!isRecord(value)) return null;
  const id = value.id;
  return typeof id === 'string' || typeof id === 'number' ? String(id) : null;
}

function joinKey(path: string, key: string): string {
  return path === '' ? key : `${path}.${key}`;
}

/** Report every path with content in `file` whose key is absent from `result` (shallowest only). */
function collectDropped(file: unknown, result: unknown, path: string, out: string[]): void {
  if (Array.isArray(file)) {
    if (!Array.isArray(result)) {
      out.push(path);
      return;
    }
    file.forEach((element, index) => {
      if (!hasContent(element)) return;
      const id = elementId(element);
      if (id !== null) {
        const match = result.find((candidate) => elementId(candidate) === id);
        const elementPath = `${path}[${id}]`;
        if (match === undefined) out.push(elementPath);
        else collectDropped(element, match, elementPath, out);
        return;
      }
      const elementPath = `${path}[${index}]`;
      if (index >= result.length) out.push(elementPath);
      else collectDropped(element, result[index], elementPath, out);
    });
    return;
  }
  if (isRecord(file)) {
    if (!isRecord(result)) {
      out.push(path);
      return;
    }
    for (const [key, value] of Object.entries(file)) {
      if (!hasContent(value)) continue;
      const keyPath = joinKey(path, key);
      if (!(key in result)) out.push(keyPath);
      else collectDropped(value, result[key], keyPath, out);
    }
  }
  // A primitive whose key is present in the result is kept: values are not compared.
}

/** Path of a node-level key: `nodes[<id>].<key>`, data keys `nodes[<id>].data.<key>`. */
const NODE_KEY = /^nodes\[[^\]]+\]\.([^.[]+)$/;
const NODE_DATA_KEY = /^nodes\[[^\]]+\]\.data\.([^.[]+)$/;

/**
 * False alarms of the comparison rule, by name. Each is a key the web itself writes (or produces)
 * that its own serializer or parser omits when it holds no design content. `file` is the raw file
 * object; `value` is the file's value at `path`.
 */
const DEFAULT_OMISSIONS: ReadonlyArray<{
  name: string;
  matches(path: string, value: unknown, file: Record<string, unknown>): boolean;
}> = [
  {
    // React Flow writes view state onto the web's own nodes (applyNodeChanges: dimensions,
    // select, position-drag, resize), the serializer saves the nodes as they are, and the parser
    // rebuilds each node from {id, type, position, data}. Not design content in either app.
    name: 'React Flow node view state',
    matches: (path) => {
      const key = NODE_KEY.exec(path)?.[1];
      return (
        key !== undefined &&
        ['measured', 'selected', 'dragging', 'width', 'height', 'resizing'].includes(key)
      );
    },
  },
  {
    // Inspector.tsx writes `flooded` as `true` or absent; `false` is the canonical-absent default.
    name: 'cold-plate flooded: false',
    matches: (path, value) => NODE_DATA_KEY.exec(path)?.[1] === 'flooded' && value === false,
  },
  {
    // serializeDesignFile writes floodVaporH only when > 0; 0 is the absent default.
    name: 'plate.floodVaporH at 0',
    matches: (path, value) => path === 'plate.floodVaporH' && value === 0,
  },
  {
    // serializeChannelsSection writes the phase pair only for a non-default phase; on a two-phase
    // design (absent phase reads as 'twoPhase') neither key is written, whatever the temperature.
    name: 'plate.channels phase pair at two-phase',
    matches: (path, _value, file) => {
      if (path !== 'plate.channels.phase' && path !== 'plate.channels.inletTemperature') {
        return false;
      }
      const plate = file.plate as Record<string, unknown>;
      const phase = (plate.channels as Record<string, unknown>).phase;
      return phase !== 'singlePhase' && phase !== 'supercritical';
    },
  },
  {
    // serializeChannelsSection omits the bath block when every bath key is at its default
    // (isDefaultBathConfig) and bathLoop when it is 'open'.
    name: 'plate.channels bath keys at their defaults',
    matches: (path, value) => {
      const match = /^plate\.channels\.(bath[A-Za-z]*)$/.exec(path);
      if (!match) return false;
      const defaults = defaultPlateChannelsUI() as unknown as Record<string, unknown>;
      return match[1] in defaults && defaults[match[1]] === value;
    },
  },
  {
    // serializeJetSection writes fromCycle only when engaged (literal true); false is absent.
    name: 'plate.jet.fromCycle: false',
    matches: (path, value) => path === 'plate.jet.fromCycle' && value === false,
  },
];

function valueAt(root: unknown, path: string): unknown {
  // Paths are built by collectDropped; walk them back with the same id-or-index rule.
  const tokens = path.match(/[^.[\]]+|\[[^\]]*\]/g) ?? [];
  let node: unknown = root;
  for (const token of tokens) {
    if (token.startsWith('[')) {
      const key = token.slice(1, -1);
      if (!Array.isArray(node)) return undefined;
      const byId = node.find((element) => elementId(element) === key);
      node = byId !== undefined ? byId : node[Number(key)];
    } else {
      node = isRecord(node) ? node[token] : undefined;
    }
  }
  return node;
}

function side(dropped: string[], notSolved: string[] = []): FreezeGuardSide {
  return dropped.length === 0 && notSolved.length === 0
    ? EMPTY_FREEZE_SIDE
    : { dropped, notSolved };
}

function isPlatePath(path: string): boolean {
  return path === 'plate' || path.startsWith('plate.') || path.startsWith('plate[');
}

/** The "not solved" list, read from the web's parse of the file. */
function notSolvedOf(parsed: ReturnType<typeof parseDesignFile>): string[] {
  if (!parsed.ok) return [];
  const plate = parsed.design.plate;
  const out: string[] = [];
  if (hasContent(plate.sourceBodiesRaw)) out.push('plate.sourceBodies');
  if (hasContent(plate.interfacesRaw)) out.push('plate.interfaces');
  if (hasContent(plate.loopRaw)) out.push('plate.loop');
  if (hasContent(plate.transientRaw)) out.push('plate.transient');
  const sources = plate.values.load?.sources ?? [];
  sources.forEach((source, index) => {
    const profile = (source as unknown as { powerProfile?: unknown }).powerProfile;
    if (hasContent(profile)) out.push(`plate.load.sources[${index}].powerProfile`);
  });
  return out;
}

/**
 * Compute both lists for a design file's text. Pure: it depends on the file alone. A file the web
 * cannot parse gives empty lists (the load itself fails). A file below design version 5 gives an
 * empty "dropped" list: the web's reading of an older version renames and drops keys by design.
 */
export function analyzeDesignForFreeze(json: string): FreezeGuard {
  const parsed = parseDesignFile(json);
  if (!parsed.ok) return { graph: EMPTY_FREEZE_SIDE, plate: EMPTY_FREEZE_SIDE };
  const notSolved = notSolvedOf(parsed);
  if (parsed.design.version < CURRENT_DESIGN_VERSION) {
    return { graph: EMPTY_FREEZE_SIDE, plate: side([], notSolved) };
  }

  let dropped: string[];
  try {
    const file = parseRaw(json) as Record<string, unknown>;
    const plan = planDesignAdoption(parsed.design, {
      ambient: { ...FRESH_AMBIENT },
      plate: defaultPlateLabState(),
    });
    const saved = JSON.parse(
      serializeDesignFile({
        nodes: plan.appPatch.nodes,
        edges: plan.appPatch.edges,
        ambient: plan.appPatch.ambient,
        workshop: {
          transforms: plan.workshopPatch.transforms,
          routes: plan.workshopPatch.routes,
        },
        plate: plan.appPatch.plate,
      }),
    ) as unknown;
    const candidates: string[] = [];
    collectDropped(file, saved, '', candidates);
    dropped = candidates.filter(
      (path) =>
        !DEFAULT_OMISSIONS.some((omission) => omission.matches(path, valueAt(file, path), file)),
    );
  } catch (error) {
    // Fail closed: a file the guard could not compare is treated as carrying unknown content.
    const reason = error instanceof Error ? error.message : String(error);
    dropped = [`(the web could not compare this file: ${reason})`];
  }

  return {
    graph: side(dropped.filter((path) => !isPlatePath(path))),
    plate: side(dropped.filter(isPlatePath), notSolved),
  };
}
