/**
 * Per-solve memoization wrapper around PropsAPI. The Newton solver, its
 * finite-difference Jacobian and the bisection fallback repeatedly evaluate
 * overlapping states (same Pc while scanning Pe, re-evaluation of the base
 * point, final decoration at the solved point), so caching cuts CoolProp
 * call counts by a large factor. Failures (PropsError) are cached too, so a
 * known-bad state is never retried. Purely functional: results are identical
 * with or without the cache — determinism is preserved.
 */
import { PropsError, type PropsAPI } from '../props/api';

const MAX_ENTRIES = 100_000;

type Entry = { v: number } | { e: PropsError };

export function makeCachedProps(base: PropsAPI): PropsAPI {
  const cache = new Map<string, Entry>();

  const memo = (key: string, compute: () => number): number => {
    const hit = cache.get(key);
    if (hit) {
      if ('e' in hit) throw hit.e;
      return hit.v;
    }
    if (cache.size >= MAX_ENTRIES) cache.clear();
    try {
      const v = compute();
      cache.set(key, { v });
      return v;
    } catch (err) {
      if (err instanceof PropsError) cache.set(key, { e: err });
      throw err;
    }
  };

  return {
    props: (o, n1, v1, n2, v2, f) =>
      memo(`p|${o}|${n1}|${v1}|${n2}|${v2}|${f}`, () => base.props(o, n1, v1, n2, v2, f)),
    TdewAtP: (f, P) => memo(`td|${f}|${P}`, () => base.TdewAtP(f, P)),
    TbubbleAtP: (f, P) => memo(`tb|${f}|${P}`, () => base.TbubbleAtP(f, P)),
    PdewAtT: (f, T) => memo(`pd|${f}|${T}`, () => base.PdewAtT(f, T)),
    PbubbleAtT: (f, T) => memo(`pb|${f}|${T}`, () => base.PbubbleAtT(f, T)),
    Tcrit: (f) => memo(`tc|${f}`, () => base.Tcrit(f)),
    Pcrit: (f) => memo(`pc|${f}`, () => base.Pcrit(f)),
    Tmin: (f) => memo(`tn|${f}`, () => base.Tmin(f)),
    Pmin: (f) => memo(`pn|${f}`, () => base.Pmin(f)),
    saturationDome: (f, n) => base.saturationDome(f, n),
    fluids: () => base.fluids(),
  };
}
