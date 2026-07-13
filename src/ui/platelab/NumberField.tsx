/**
 * Numeric input that edits in DISPLAY units and commits finite, clamped values
 * only — the store never sees NaN. Local text state while focused so partial
 * input ("0.", "-") doesn't fight the caller.
 */
import { useEffect, useState } from 'react';

import { formatNumberFieldValue, resolveNumberFieldBlur } from './numberFieldModel';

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
  const [text, setText] = useState(() => formatNumberFieldValue(value, digits));
  const [focused, setFocused] = useState(false);

  useEffect(() => {
    if (!focused) setText(formatNumberFieldValue(value, digits));
  }, [value, digits, focused]);

  const commit = (raw: string) => {
    const result = resolveNumberFieldBlur(raw, value, { digits, min, max });
    if (result.kind === 'commit') onCommit(result.value);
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
          // Commit only here (and via Enter → blur): committing per keystroke
          // clamps partial input like "0.7" at "0" before the user finishes.
          // Untouched focus+blur doesn't re-commit; the !focused effect above
          // re-syncs the text afterwards.
          commit(e.currentTarget.value);
        }}
        onChange={(e) => setText(e.currentTarget.value)}
        onKeyDown={(e) => {
          if (e.key === 'Enter') e.currentTarget.blur();
          else if (e.key === 'Escape') setText(formatNumberFieldValue(value, digits)); // revert draft
        }}
      />
      {suffix ? <span className="nf-suffix">{suffix}</span> : null}
    </span>
  );
}
