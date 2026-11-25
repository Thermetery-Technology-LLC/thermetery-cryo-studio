/**
 * E17 W1 — the top bar's freeze notice and the freeze guard's Save/Run refusals, rendered from the
 * real store. Appearance (wrapping, colour, the strip's place on screen) is not checked here.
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
  selectCycleRunFreezeBlock,
  selectSaveFreezeBlock,
} from '../../store/freezeGuardSelectors';
import TopBar from './TopBar';
import { WEB_FREEZE_NOTICE } from './webFreezeNotice';

const INITIAL = useAppStore.getState();

beforeEach(() => {
  useAppStore.setState(INITIAL, true);
  useAppStore.setState({
    engineCoordinator: setEngineAvailability(INITIAL.engineCoordinator, 'ready'),
  });
});

function escapeHtml(text: string): string {
  return text.replace(/&/g, '&amp;').replace(/'/g, '&#x27;').replace(/"/g, '&quot;');
}

function render(): string {
  return renderToStaticMarkup(createElement(TopBar));
}

/** The <button> element whose text ends with `label`. */
function button(html: string, label: string): string {
  const match = [...html.matchAll(/<button[^>]*>.*?<\/button>/g)].find((m) =>
    m[0].replace(/<[^>]+>/g, '').endsWith(label),
  );
  if (!match) throw new Error(`no ${label} button`);
  return match[0];
}

const CAPTUBE_HX = JSON.stringify({
  version: 5,
  app: 'cryo-studio',
  nodes: [
    {
      id: 'ct',
      type: 'captube',
      position: { x: 0, y: 0 },
      data: { kind: 'captube', diameter: 1.1e-3, length: 2, lengthHX: 0.8 },
    },
  ],
  edges: [],
});

describe('TopBar freeze notice', () => {
  it('pins the notice text', () => {
    expect(WEB_FREEZE_NOTICE).toEqual({
      line:
        'Web app frozen as of 2026-11-24: no new features. The desktop app is the current product.',
      title:
        "Numbers here can differ from the desktop app's, because the two engines have diverged.",
    });
  });

  it('shows the notice beside the brand, with the divergence caveat as its title, and no link', () => {
    const html = render();
    const brand = /<div class="brand">.*?<\/div>/.exec(html)?.[0] ?? '';
    expect(brand).toContain(`>${WEB_FREEZE_NOTICE.line}</span>`);
    expect(brand).toContain(`title="${escapeHtml(WEB_FREEZE_NOTICE.title)}"`);
    expect(brand).not.toContain('<a ');
  });
});

describe('TopBar freeze refusals', () => {
  it('a web design leaves Save and Run enabled with no alert', () => {
    const html = render();
    expect(button(html, 'Save')).not.toContain('disabled');
    expect(button(html, 'Run')).not.toContain('disabled');
    expect(html).not.toContain('role="alert"');
  });

  it('a cap tube with lengthHX disables Save and Run with the reasons as titles and alerts', () => {
    expect(useAppStore.getState().loadDesign(CAPTUBE_HX)).toEqual({ ok: true });
    const guard = useAppStore.getState().freezeGuard;
    const save = selectSaveFreezeBlock(guard)!;
    const run = selectCycleRunFreezeBlock(guard)!;
    const html = render();
    expect(button(html, 'Save')).toContain('disabled=""');
    expect(button(html, 'Save')).toContain(`title="${escapeHtml(save)}"`);
    expect(button(html, 'Run')).toContain('disabled=""');
    expect(button(html, 'Run')).toContain(`title="${escapeHtml(run)}"`);
    expect(html).toContain(`<p class="freeze-refusal" role="alert">${escapeHtml(save)}</p>`);
    expect(html).toContain(`<p class="freeze-refusal" role="alert">${escapeHtml(run)}</p>`);
  });
});
