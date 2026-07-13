/** Presence-aware optional field; unlike `T | undefined`, absence is explicit. */
export type OptionalField<T> =
  | { present: false }
  | { present: true; value: T };
