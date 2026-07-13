/** Pure formatting and blur policy shared by the Plate Lab NumberField adapter. */
export interface NumberFieldRules {
  readonly digits: number;
  readonly min?: number;
  readonly max?: number;
}

export type NumberFieldBlurResult =
  | { readonly kind: 'unchanged' }
  | { readonly kind: 'invalid' }
  | { readonly kind: 'commit'; readonly value: number };

/** Exact canonical spelling used by NumberField.tsx while inactive. */
export function formatNumberFieldValue(value: number, digits: number): string {
  if (!Number.isFinite(value)) return '';
  return String(Number(value.toFixed(digits)));
}

/** Resolve one blur against the latest value prop, preserving parseFloat prefix semantics. */
export function resolveNumberFieldBlur(
  raw: string,
  currentValue: number,
  rules: NumberFieldRules,
): NumberFieldBlurResult {
  if (raw === formatNumberFieldValue(currentValue, rules.digits)) return { kind: 'unchanged' };
  let value = Number.parseFloat(raw);
  if (!Number.isFinite(value)) return { kind: 'invalid' };
  if (rules.min !== undefined) value = Math.max(rules.min, value);
  if (rules.max !== undefined) value = Math.min(rules.max, value);
  return { kind: 'commit', value };
}
