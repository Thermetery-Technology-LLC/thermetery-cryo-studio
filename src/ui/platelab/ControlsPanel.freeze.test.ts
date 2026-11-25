/**
 * E17 W1 — the plate Run refusal of the freeze guard and the "not used" line, rendered from the
 * real store. Appearance is not checked here.
 */
import { createElement } from 'react';
import { renderToStaticMarkup } from 'react-dom/server';
import { beforeEach, describe, expect, it, vi } from 'vitest';

vi.mock('../../engine/worker/client', () => ({
  getEngine: () => {
    throw new Error('not used');
  },
}));

// Server rendering reads a Zustand store's initial state; render the current state instead.
vi.mock('../../store/appStore', async (importActual) => {
  const actual = await importActual<typeof import('../../store/appStore')>();
  const hook = (selector: (state: ReturnType<typeof actual.useAppStore.getState>) => unknown) =>
    selector(actual.useAppStore.getState());
  return { ...actual, useAppStore: Object.assign(hook, actual.useAppStore) };
});

import { useAppStore } from '../../store/appStore';
import { setEngineAvailability } from '../../store/engineCoordinator';
import {
  selectPlateIgnoredNote,
  selectPlateRunFreezeBlock,
} from '../../store/freezeGuardSelectors';
import ControlsPanel from './ControlsPanel';

const INITIAL = useAppStore.getState();

beforeEach(() => {
  useAppStore.setState(INITIAL, true);
  useAppStore.setState({
    engineCoordinator: setEngineAvailability(INITIAL.engineCoordinator, 'ready'),
  });
  useAppStore
    .getState()
    .setPlateMesh({ positions: new Float32Array([0, 0, 0, 0.01, 0, 0, 0, 0.02, 0]) }, 'plate.stl');
});

function escapeHtml(text: string): string {
  return text.replace(/&/g, '&amp;').replace(/'/g, '&#x27;').replace(/"/g, '&quot;');
}

function design(plate: Record<string, unknown>): string {
  return JSON.stringify({
    version: 5,
    app: 'cryo-studio',
    nodes: [],
    edges: [],
    plate: {
      load: { sources: [{ x: 0, y: 0, w: 0.01, d: 0.01, power: 50, label: 'die' }] },
      ...plate,
    },
  });
}

function runButton(html: string): string {
  return /<button type="button" class="run-btn"[^>]*>/.exec(html)?.[0] ?? '';
}

describe('ControlsPanel freeze guard', () => {
  it('a web plate leaves Run plate sim enabled with no refusal or note', () => {
    const html = renderToStaticMarkup(createElement(ControlsPanel));
    expect(runButton(html)).not.toContain('disabled');
    expect(html).not.toContain('Plate run is refused');
    expect(html).not.toContain('this app does not use');
  });

  it('source bodies disable Run plate sim with the reason as its title and an alert', () => {
    useAppStore.getState().loadDesign(design({ sourceBodies: [{ id: 'b1', power: 80 }] }));
    const reason = selectPlateRunFreezeBlock(useAppStore.getState().freezeGuard)!;
    const html = renderToStaticMarkup(createElement(ControlsPanel));
    expect(runButton(html)).toContain('disabled=""');
    expect(runButton(html)).toContain(`title="${escapeHtml(reason)}"`);
    expect(html).toContain(`<p class="warn-text" role="alert">${escapeHtml(reason)}</p>`);
  });

  it('a loop and a transient block show one line and do not disable the run', () => {
    useAppStore
      .getState()
      .loadDesign(design({ loop: { enabled: true }, transient: { durationS: 1 } }));
    const note = selectPlateIgnoredNote(useAppStore.getState().freezeGuard)!;
    const html = renderToStaticMarkup(createElement(ControlsPanel));
    expect(html).toContain(`<p class="hint">${escapeHtml(note)}</p>`);
    expect(note).toContain('plate.loop, plate.transient');
    expect(runButton(html)).not.toContain('disabled');
  });
});
