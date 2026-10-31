/** E16 compatibility: preserve authored requests, never silently change their method. */
export function webPlateDiscretizationBlock(value: unknown): string | null {
  if (value === undefined) return null;
  if (value !== null && typeof value === 'object' && !Array.isArray(value)) {
    const request = value as Record<string, unknown>;
    if (request.version === 1 && request.mode === 'uniform') {
      if (!('adaptive' in request)) return null;
      const policy = request.adaptive;
      if (policy !== null && typeof policy === 'object' && !Array.isArray(policy)) {
        const p = policy as Record<string, unknown>;
        const positive = (v: unknown): v is number =>
          typeof v === 'number' && Number.isFinite(v) && v > 0;
        if (positive(p.minCellSize) && positive(p.maxCellSize) &&
            p.maxCellSize >= p.minCellSize && positive(p.temperatureTolerance) &&
            positive(p.maxCells) && Number.isSafeInteger(p.maxCells) &&
            positive(p.maxRefinementPasses) && Number.isSafeInteger(p.maxRefinementPasses)) return null;
      }
    }
  }
  return 'This plate discretization is unsupported by the web engine. Adaptive discretization ' +
    'is native-only; malformed or future discretization requests cannot run here. ' +
    'The authored block is preserved. Open this design in native Cryo Studio or explicitly select ' +
    'a supported uniform discretization there.';
}

export function assertWebPlateDiscretization(value: unknown): void {
  const reason = webPlateDiscretizationBlock(value);
  if (reason !== null) throw new Error(reason);
}
