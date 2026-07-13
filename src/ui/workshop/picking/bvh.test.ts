import { describe, expect, it, vi } from 'vitest';
import { BufferGeometry } from 'three';
import { replaceGeometryWithTree } from './bvh';

function trackedGeometry(withTree: boolean, events: string[], name: string): BufferGeometry {
  const geometry = new BufferGeometry();
  geometry.boundsTree = withTree ? ({} as NonNullable<BufferGeometry['boundsTree']>) : undefined;
  geometry.disposeBoundsTree = vi.fn(() => {
    events.push(`${name}:tree`);
    geometry.boundsTree = undefined;
  });
  geometry.dispose = vi.fn(() => {
    events.push(`${name}:geometry`);
  });
  return geometry;
}

describe('replaceGeometryWithTree', () => {
  it('disposes a previous tree before its geometry even when the replacement has no tree', () => {
    const events: string[] = [];
    const previous = trackedGeometry(true, events, 'previous');
    const next = trackedGeometry(false, events, 'next');
    const mesh = { geometry: previous };
    const owned = { current: previous as BufferGeometry | null };

    replaceGeometryWithTree(mesh, owned, next);

    expect(events).toEqual(['previous:tree', 'previous:geometry']);
    expect(previous.disposeBoundsTree).toHaveBeenCalledOnce();
    expect(previous.dispose).toHaveBeenCalledOnce();
    expect(next.disposeBoundsTree).not.toHaveBeenCalled();
    expect(next.dispose).not.toHaveBeenCalled();
    expect(mesh.geometry).toBe(next);
    expect(owned.current).toBe(next);
  });

  it('disposes a previous geometry that has no tree', () => {
    const events: string[] = [];
    const previous = trackedGeometry(false, events, 'previous');
    const next = trackedGeometry(false, events, 'next');

    replaceGeometryWithTree(
      { geometry: previous },
      { current: previous as BufferGeometry | null },
      next,
    );

    expect(events).toEqual(['previous:geometry']);
    expect(previous.disposeBoundsTree).not.toHaveBeenCalled();
    expect(previous.dispose).toHaveBeenCalledOnce();
  });

  it('does not dispose when the owner is re-pointed at the same geometry', () => {
    const events: string[] = [];
    const geometry = trackedGeometry(true, events, 'same');
    const mesh = { geometry };
    const owned = { current: geometry as BufferGeometry | null };

    replaceGeometryWithTree(mesh, owned, geometry);

    expect(events).toEqual([]);
    expect(geometry.disposeBoundsTree).not.toHaveBeenCalled();
    expect(geometry.dispose).not.toHaveBeenCalled();
  });

  it('keeps every consecutive throttled-style replacement leak-free', () => {
    const events: string[] = [];
    const withTree = trackedGeometry(true, events, 'with-tree');
    const firstWithoutTree = trackedGeometry(false, events, 'first-no-tree');
    const secondWithoutTree = trackedGeometry(false, events, 'second-no-tree');
    const mesh = { geometry: withTree };
    const owned = { current: withTree as BufferGeometry | null };

    replaceGeometryWithTree(mesh, owned, firstWithoutTree);
    replaceGeometryWithTree(mesh, owned, secondWithoutTree);

    expect(events).toEqual([
      'with-tree:tree',
      'with-tree:geometry',
      'first-no-tree:geometry',
    ]);
    expect(mesh.geometry).toBe(secondWithoutTree);
    expect(owned.current).toBe(secondWithoutTree);
  });
});
