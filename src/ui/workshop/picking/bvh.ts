/**
 * three-mesh-bvh install + boundsTree lifecycle (PLAN-v2 §2.1, §3.3).
 *
 * Tube geometry is a swept TubeGeometry with hundreds–thousands of triangles;
 * naive per-triangle raycasting for click-picking would be slow and would jank
 * during a drag (the geometry is rebuilt every frame). three-mesh-bvh replaces
 * `BufferGeometry.raycast` with an accelerated BVH traversal.
 *
 * `installAcceleratedRaycast()` is idempotent and patches the THREE prototypes
 * exactly once (adding `computeBoundsTree`/`disposeBoundsTree` to
 * BufferGeometry and swapping Mesh.raycast for `acceleratedRaycast`). The
 * boundsTree helpers own the recompute-on-rebuild / dispose-on-swap discipline
 * the router needs: a fresh TubeGeometry gets a tree built, the old geometry's
 * tree is disposed before the geometry itself is disposed.
 */
import { BufferGeometry, Mesh } from 'three';
import {
  acceleratedRaycast,
  computeBoundsTree,
  disposeBoundsTree,
} from 'three-mesh-bvh';

let installed = false;

/**
 * Patch the THREE prototypes so BufferGeometry can build/dispose a boundsTree
 * and Mesh raycasts through it. Safe to call many times — the patch is applied
 * once (React 19 StrictMode double-mount + multiple layers all call this).
 */
export function installAcceleratedRaycast(): void {
  if (installed) return;
  BufferGeometry.prototype.computeBoundsTree = computeBoundsTree;
  BufferGeometry.prototype.disposeBoundsTree = disposeBoundsTree;
  Mesh.prototype.raycast = acceleratedRaycast;
  installed = true;
}

/** True once the accelerated-raycast patch has been applied (test/inspection aid). */
export function isAcceleratedRaycastInstalled(): boolean {
  return installed;
}

/**
 * (Re)build the boundsTree on a geometry. Disposes any existing tree first so a
 * rebuilt tube (drag frame, gauge change) never leaks the previous BVH. No-op
 * relative safety if the patch is somehow not installed — install first.
 */
export function refreshBoundsTree(geometry: BufferGeometry): void {
  installAcceleratedRaycast();
  if (geometry.boundsTree) geometry.disposeBoundsTree();
  geometry.computeBoundsTree();
}

/**
 * Dispose a geometry's boundsTree (if any) and then the geometry itself. Call
 * this on the OLD geometry when swapping in a rebuilt one, and on unmount, so
 * neither the BVH nor the GPU buffers leak.
 */
export function disposeGeometryWithTree(geometry: BufferGeometry | null | undefined): void {
  if (!geometry) return;
  if (geometry.boundsTree) geometry.disposeBoundsTree();
  geometry.dispose();
}

/**
 * Install a newly built geometry into its mesh/ref owner and release the old
 * geometry with the tree-aware lifecycle above. Whether `next` has a tree is
 * irrelevant: the previous geometry may own one from an earlier rebuild.
 */
export function replaceGeometryWithTree<T extends BufferGeometry>(
  mesh: { geometry: BufferGeometry },
  owned: { current: T | null },
  next: T,
): void {
  const previous = owned.current;
  mesh.geometry = next;
  owned.current = next;
  if (previous && previous !== next) disposeGeometryWithTree(previous);
}
