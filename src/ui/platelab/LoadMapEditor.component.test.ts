import { createElement } from 'react';
import { renderToStaticMarkup } from 'react-dom/server';
import { describe, expect, it, vi } from 'vitest';
import type { IhsBlockSpec } from '../../engine/types';
import LoadMapEditor from './LoadMapEditor';

interface MockEditorState {
  plate: {
    meshBounds: [[number, number, number], [number, number, number]];
    load: { sources: Array<{ x: number; y: number; w: number; d: number; power: number; label: string }> };
    ihsBlock: IhsBlockSpec | undefined;
    voxelSize: number;
  };
  nodes: [];
  applyLoadSources: () => void;
  setPlate: () => void;
}

const mockStore = vi.hoisted(() => ({ current: null as MockEditorState | null }));

vi.mock('../../store/appStore', () => ({
  useAppStore: (selector: (state: MockEditorState) => unknown) => selector(mockStore.current!),
}));

function renderEditor(withIhs: boolean): string {
  mockStore.current = {
    plate: {
      meshBounds: [
        [0, 0, 0],
        [0.06, 0.05, 0.006],
      ],
      load: {
        sources: [{ x: 0.02, y: 0.015, w: 0.01, d: 0.008, power: 100, label: 'die' }],
      },
      ihsBlock: withIhs
        ? { x: 0.01, y: 0.005, w: 0.04, d: 0.035, thicknessMm: 2 }
        : undefined,
      voxelSize: 0.001,
    },
    nodes: [],
    applyLoadSources: () => {},
    setPlate: () => {},
  };
  return renderToStaticMarkup(createElement(LoadMapEditor));
}

describe('LoadMapEditor IHS presentation', () => {
  it('paints the enabled IHS before sources and exposes the centering affordance', () => {
    const html = renderEditor(true);
    const ihs = html.indexOf('class="lm-ihs"');
    const source = html.indexOf('class="lm-rect"');
    expect(ihs).toBeGreaterThan(-1);
    expect(source).toBeGreaterThan(ihs);
    expect(html).toContain('Meshed IHS footprint beneath the heat sources');
    expect(html).toContain('aria-label="Center IHS block on plate"');
    expect(html).toContain('Center the IHS footprint on the plate; x/y remain its minimum corner');
    expect(html).toContain('>Center IHS</button>');
  });

  it('states the min-corner convention and labels the upper-right source grip', () => {
    const html = renderEditor(true).replaceAll('&#x27;', "'");
    expect(html).toContain("x min / y min locate each footprint's lower-left (minimum) corner");
    expect(html).toContain('x min / y min = lower-left (minimum) corner');
    expect(html).toContain('aria-label="Source 1 cyan upper-right resize-only handle"');
    expect(html).toContain(
      'Cyan upper-right handle: resize only; drag the source body to move it',
    );
    expect(html).toContain(
      "title=\"x is measured to the source footprint's lower-left (minimum) corner\"><span>x min</span>",
    );
    expect(html).toContain(
      "title=\"y is measured to the source footprint's lower-left (minimum) corner\"><span>y min</span>",
    );
    expect(html).toContain("y is measured to the IHS footprint's lower-left (minimum) corner");
  });

  it('omits both the 2D slab and its center button when IHS is disabled', () => {
    const html = renderEditor(false);
    expect(html).not.toContain('class="lm-ihs"');
    expect(html).not.toContain('aria-label="Center IHS block on plate"');
  });
});
