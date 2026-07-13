import { describe, expect, it } from 'vitest';
import { APP_VIEW_REGISTRY } from './viewRegistry';

describe('application view registry', () => {
  it('pins the mirrored tab order, stable keys, labels, and window titles', () => {
    expect(APP_VIEW_REGISTRY).toEqual([
      { id: 'builder', stableKey: 'builder', tabLabel: 'Builder', windowTitle: 'Builder' },
      { id: 'workshop', stableKey: 'workshop', tabLabel: 'Workshop', windowTitle: 'Workshop' },
      { id: 'platelab', stableKey: 'platelab', tabLabel: 'Plate Lab', windowTitle: 'Plate Lab' },
      { id: 'results', stableKey: 'results', tabLabel: 'Results', windowTitle: 'Results' },
    ]);
  });
});
