/**
 * N8/W3 cross-side gate: `validation/designs/native-workshop-edited.design.json`
 * is a design file produced by the NATIVE app's real interaction machine (moved
 * part, inserted+dragged waypoint, gauge change to '1/2', deleted+reconnected
 * tube, router-authored segmented line specs) — this file proves it is a
 * first-class citizen of the WEB app too, per the pinned six-assertion
 * contract (docs/PLAN-E3-kickoff.md "N8"):
 *
 *  1. loadDesign(fixtureJson) succeeds (appStore) — no error, version accepted.
 *  2. sanitizeWorkshop over the fixture's workshop section (with the loaded
 *     node/edge ids) drops nothing — transforms/routes counts and contents
 *     survive exactly (the native emitter writes only web-valid data).
 *  3. workshopStore.syncToGraph(nodes, edges) after load is a no-op (nothing
 *     seeded, nothing pruned, selection untouched) — the native save is
 *     already a fixpoint; detected via the store's set-on-change contract
 *     (workshopStore.ts syncToGraph only calls `set` when `changed`).
 *  4. compileGraph(nodes, edges) -> 0 errors and a spec whose loops[0].lines
 *     carries all four roles (the reconnected graph is a valid loop with
 *     router specs).
 *  5. Re-serializing (serializeDesign) and JSON.parse: the nodes/edges/workshop
 *     subtrees deep-equal the fixture's. Byte-identity of the WHOLE document
 *     is a native-side guarantee only — the web writer owns its own top-level
 *     key order/wrapper (version/app/plate), so this test pins the STRONGEST
 *     achievable level: full structural (toEqual) equality of the three
 *     subtrees the fixture and the web writer both produce independently.
 *     Verified empirically: sanitizeNode's key set (Object.keys(defaultPartData))
 *     matches the fixture's authored keys exactly for every node kind present,
 *     and every edge's LineSpec.segments passes cleanLineSegments' 0.1%
 *     aggregate-consistency check, so nothing is silently dropped en route.
 *  6. "<=1 migration write": run the routeSync pass headlessly (createRouteWriteback
 *     with a 0 debounce + flush over the loaded state), exactly like
 *     scripts/generate-goldens.mjs's bootstrapWorkshopRoutedCases — count
 *     setEdgeLine writes that actually CHANGE an edge's line (appStore's own
 *     setEdgeLine no-ops, without a new `edges` array identity, on a deep-equal
 *     spec). A changed write is detected the same set-on-change way as
 *     assertion 3: capture the `edges` array reference before/after each
 *     writeback-driven setEdgeLine call. Pass 1 allows at most one changed
 *     write per edge (cross-libm float noise between the native and web route
 *     math); pass 2 over the (possibly once-migrated) state must write zero —
 *     the anti-loop fixpoint routeSync.ts's own header documents.
 *
 * Read alongside: src/store/workshopState.ts (sanitizeWorkshop) and
 * src/store/workshopStore.ts (syncToGraph),
 * src/store/designFile.ts + persistenceSlice.ts + graphActions.ts,
 * src/ui/workshop/tubes/routeSync.ts + writeback.ts, scripts/generate-goldens.mjs
 * (bootstrapWorkshopRoutedCases — the headless-pass precedent this test's
 * assertion 6 mirrors).
 */
import { readFileSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { beforeEach, describe, expect, it } from 'vitest';
import { useAppStore } from './appStore';
import { sanitizeWorkshop, useWorkshopStore } from './workshopStore';
import { compileGraph } from '../domain/graph/compile';
import { createRouteWriteback } from '../ui/workshop/tubes/writeback';
import { syncRoutesToEngine } from '../ui/workshop/tubes/routeSync';
import type { LineSpec } from '../engine/types';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = path.resolve(HERE, '..', '..');
const FIXTURE_PATH = path.join(
  REPO_ROOT,
  'validation',
  'designs',
  'native-workshop-edited.design.json',
);

const fixtureJson = readFileSync(FIXTURE_PATH, 'utf8');
const fixtureData = JSON.parse(fixtureJson) as {
  nodes: unknown[];
  edges: unknown[];
  workshop: { transforms: Record<string, unknown>; routes: Record<string, unknown> };
};

const initialPlate = useAppStore.getState().plate;
const initialAmbient = useAppStore.getState().ambient;

beforeEach(() => {
  useAppStore.setState({
    nodes: [],
    edges: [],
    selectedNodeId: null,
    cycleResult: null,
    cycleStale: false,
    compileErrors: [],
    plate: { ...initialPlate },
    ambient: { ...initialAmbient },
  });
  useWorkshopStore.setState({ transforms: {}, routes: {}, selected: null, collisions: [] });
});

describe('native-workshop-edited.design.json — cross-side gate', () => {
  it('1. loadDesign succeeds — no error, version accepted', () => {
    const res = useAppStore.getState().loadDesign(fixtureJson);
    expect(res.error).toBeUndefined();
    expect(res.ok).toBe(true);
  });

  it('2. sanitizeWorkshop over the loaded node/edge ids drops nothing', () => {
    const res = useAppStore.getState().loadDesign(fixtureJson);
    expect(res.ok).toBe(true);

    const { nodes, edges } = useAppStore.getState();
    const nodeIds = new Set(nodes.map((n) => n.id));
    const edgeIds = new Set(edges.map((e) => e.id));

    const sanitized = sanitizeWorkshop(fixtureData.workshop, nodeIds, edgeIds);

    // counts survive exactly
    expect(Object.keys(sanitized.transforms)).toHaveLength(
      Object.keys(fixtureData.workshop.transforms).length,
    );
    expect(Object.keys(sanitized.routes)).toHaveLength(
      Object.keys(fixtureData.workshop.routes).length,
    );
    // contents survive exactly (nothing coerced/dropped)
    expect(sanitized.transforms).toEqual(fixtureData.workshop.transforms);
    expect(sanitized.routes).toEqual(fixtureData.workshop.routes);
  });

  it('3. workshopStore.syncToGraph after load is a no-op', () => {
    const res = useAppStore.getState().loadDesign(fixtureJson);
    expect(res.ok).toBe(true);

    const { nodes, edges } = useAppStore.getState();
    const before = useWorkshopStore.getState();
    // deep-equal snapshot (structuredClone since transforms/routes are plain data)
    const beforeSnapshot = structuredClone({
      transforms: before.transforms,
      routes: before.routes,
      selected: before.selected,
    });

    useWorkshopStore.getState().syncToGraph(nodes, edges);

    const after = useWorkshopStore.getState();
    // set-on-change contract: an unchanged pass never calls `set`, so the
    // slice references themselves are untouched — the strongest no-op proof.
    expect(after.transforms).toBe(before.transforms);
    expect(after.routes).toBe(before.routes);
    expect(after.selected).toBe(before.selected);
    // deep-equal before/after, as the plan's contract calls for.
    expect({
      transforms: after.transforms,
      routes: after.routes,
      selected: after.selected,
    }).toEqual(beforeSnapshot);
  });

  it('4. compileGraph -> 0 errors, all four loop.lines roles present', () => {
    const res = useAppStore.getState().loadDesign(fixtureJson);
    expect(res.ok).toBe(true);

    const { nodes, edges } = useAppStore.getState();
    const { spec, errors } = compileGraph(nodes, edges);

    expect(errors).toEqual([]);
    expect(spec).not.toBeNull();
    const lines = spec!.loops[0]?.lines;
    expect(lines).toBeDefined();
    expect(lines?.suction).toBeDefined();
    expect(lines?.discharge).toBeDefined();
    expect(lines?.liquid).toBeDefined();
    expect(lines?.twoPhase).toBeDefined();
  });

  it('5. serializeDesign round-trip: nodes/edges/workshop subtrees deep-equal the fixture', () => {
    const res = useAppStore.getState().loadDesign(fixtureJson);
    expect(res.ok).toBe(true);

    const json = useAppStore.getState().serializeDesign();
    const reparsed = JSON.parse(json) as {
      nodes: unknown[];
      edges: unknown[];
      workshop: unknown;
    };

    // Strongest achievable equality level for this pair of independent writers
    // (native emitter vs. web's serializeDesign): full structural equality of
    // the three subtrees the app contract actually owns end-to-end. Byte
    // identity of the WHOLE document is NOT pinned here — the web writer picks
    // its own top-level key order/wrapper (version/app/plate), which is a
    // web-internal concern the fixture never promises to match.
    expect(reparsed.nodes).toEqual(fixtureData.nodes);
    expect(reparsed.edges).toEqual(fixtureData.edges);
    expect(reparsed.workshop).toEqual(fixtureData.workshop);
  });

  it('6. headless routeSync pass: at most one changed-line write per edge, and pass 2 writes zero', () => {
    const res = useAppStore.getState().loadDesign(fixtureJson);
    expect(res.ok).toBe(true);

    // Mirrors scripts/generate-goldens.mjs bootstrapWorkshopRoutedCases steps
    // 2-4: syncToGraph (a no-op here per assertion 3) then a 0-debounce
    // writeback + flush over syncRoutesToEngine.
    {
      const { nodes, edges } = useAppStore.getState();
      useWorkshopStore.getState().syncToGraph(nodes, edges);
    }

    /**
     * Run one headless routeSync pass, returning the edge ids whose line
     * actually CHANGED — detected the same set-on-change way as assertion 3:
     * appStore.setEdgeLine no-ops (no new `edges` array identity) when the
     * derived spec is deep-equal to the current one, so a reference change
     * across the call is exactly "a write landed".
     */
    function runRoutePass(): string[] {
      const changedEdgeIds: string[] = [];
      const wrappedSetEdgeLine = (edgeId: string, line: LineSpec | undefined): void => {
        const before = useAppStore.getState().edges;
        useAppStore.getState().setEdgeLine(edgeId, line);
        const after = useAppStore.getState().edges;
        if (after !== before) changedEdgeIds.push(edgeId);
      };
      const writeback = createRouteWriteback(wrappedSetEdgeLine, 0);
      const { nodes, edges } = useAppStore.getState();
      const nodeById = new Map(nodes.map((n) => [n.id, n]));
      const ws = useWorkshopStore.getState();
      syncRoutesToEngine({
        edges,
        routes: ws.routes,
        nodeById,
        transforms: ws.transforms,
        setRoute: useWorkshopStore.getState().setRoute,
        writeback,
        setCollisions: useWorkshopStore.getState().setCollisions,
      });
      writeback.flush();
      return changedEdgeIds;
    }

    const pass1 = runRoutePass();
    // A single syncRoutesToEngine call visits each edge exactly once, so a
    // per-edge duplicate write within one pass is structurally impossible;
    // assert it explicitly anyway (documents the invariant, not just relies
    // on it) alongside the "at most one write per edge" ceiling.
    expect(new Set(pass1).size).toBe(pass1.length);
    expect(pass1.length).toBeLessThanOrEqual(4);

    const pass2 = runRoutePass();
    // Anti-loop fixpoint (routeSync.ts's own header): whatever pass 1 did
    // (zero writes, or up to one per edge migrating cross-libm float noise),
    // pass 2 over the now-settled state must write zero.
    expect(pass2).toEqual([]);

    // RESULT (recorded after running against the fixture): pass 1 produced
    // ZERO changed-line writes — the native-derived LineSpecs already equal
    // the web router's derivation bit-for-bit (lineSpecEquals), so this ran
    // the "0 writes" branch, not the "one-shot migration" branch.
  });
});
