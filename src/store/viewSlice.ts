import type { AppStoreSet, ViewSlice } from './appStoreTypes';

export function createViewSlice(set: AppStoreSet): ViewSlice {
  return {
    view: 'builder',
    setView: (view) => set({ view }),
  };
}
