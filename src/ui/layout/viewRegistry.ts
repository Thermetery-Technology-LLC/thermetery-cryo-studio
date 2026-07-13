import type { AppView } from '../../store/appStore';

export interface AppViewDescriptor {
  id: AppView;
  stableKey: string;
  tabLabel: string;
  windowTitle: string;
}

// Native ui/view_registry.cpp mirrors this exact order and text.
export const APP_VIEW_REGISTRY = [
  { id: 'builder', stableKey: 'builder', tabLabel: 'Builder', windowTitle: 'Builder' },
  { id: 'workshop', stableKey: 'workshop', tabLabel: 'Workshop', windowTitle: 'Workshop' },
  { id: 'platelab', stableKey: 'platelab', tabLabel: 'Plate Lab', windowTitle: 'Plate Lab' },
  { id: 'results', stableKey: 'results', tabLabel: 'Results', windowTitle: 'Results' },
] as const satisfies readonly AppViewDescriptor[];
