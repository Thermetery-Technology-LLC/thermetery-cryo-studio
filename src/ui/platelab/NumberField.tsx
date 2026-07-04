/**
 * Numeric input that edits in DISPLAY units and commits finite, clamped values
 * only — the store never sees NaN. Local text state while focused so partial
 * input ("0.", "-") doesn't fight the caller.
 */
import { useEffect, useState } from 'react';

export interface NumberFieldProps {
  /** Current value in display units. */
  value: number;
  /** Called with a finite, clamped value in display units. */
  onCommit: (v: number) => void;
  min?: number;
  max?: number;
  step?: number | 'any';
  /** Decimal places used when (re)formatting the field. */
  digits?: number;
  suffix?: string;
  disabled?: boolean;
  title?: string;
  ariaLabel?: string;
}

function fmtNum(v: number, digits: number): string {
  if (!Number.isFinite(v)) return '';
  return String(Number(v.toFixed(digits)));
}

export default function NumberField({
  value,
  onCommit,
  min,
  max,
  step = 'any',
  digits = 3,
  suffix,
  disabled,
  title,
  ariaLabel,
}: NumberFieldProps) {
  const [text, setText] = useState(() => fmtNum(value, digits));
  const [focused, setFocused] = useState(false);

  useEffect(() => {
    if (!focused) setText(fmtNum(value, digits));
  }, [value, digits, focused]);

  const commit = (raw: string) => {
    let v = Number.parseFloat(raw);
    if (!Number.isFinite(v)) return;
    if (min !== undefined) v = Math.max(min, v);
    if (max !== undefined) v = Math.min(max, v);
    onCommit(v);
  };

  return (
    <span className="nf">
      <input
        type="number"
        value={text}
        min={min}
        max={max}
        step={step}
        disabled={disabled}
        title={title}
        aria-label={ariaLabel}
        onFocus={() => setFocused(true)}
        onBlur={(e) => {
          setFocused(false);
          commit(e.currentTarget.value);
        }}
        onChange={(e) => {
          setText(e.currentTarget.value);
          commit(e.currentTarget.value);
        }}
        onKeyDown={(e) => {
          if (e.key === 'Enter') e.currentTarget.blur();
        }}
      />
      {suffix ? <span className="nf-suffix">{suffix}</span> : null}
    </span>
  );
}
