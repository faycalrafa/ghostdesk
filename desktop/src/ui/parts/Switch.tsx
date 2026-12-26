import type { ReactNode } from 'react';

interface SwitchProps { label: string; text?: ReactNode; on: boolean; disabled?: boolean; onChange: (on: boolean) => void }

/** A line with a switch; the whole line is the target. */
export function SwitchRow({ label, text, on, disabled = false, onChange }: SwitchProps) {
  return (
    <label className={disabled ? 'row switchRow dim' : 'row switchRow'}>
      <span className="rowWords">
        <span className="rowTitle" dir="auto">{label}</span>
        {text && <span className="rowText">{text}</span>}
      </span>
      <input type="checkbox" role="switch" className="switch" checked={on} disabled={disabled} onChange={(e) => onChange(e.target.checked)} />
    </label>
  );
}

interface ChoiceProps<T extends string> {
  name: string; value: T; options: { value: T; label: string; text?: string }[]; onChange: (value: T) => void;
}

/** One of a few, each with its sentence. */
export function Choice<T extends string>({ name, value, options, onChange }: ChoiceProps<T>) {
  return (
    <div role="radiogroup" aria-label={name}>
      {options.map((option) => (
        <label key={option.value} className="row switchRow">
          <input type="radio" className="radio" name={name} checked={option.value === value} onChange={() => onChange(option.value)} />
          <span className="rowWords">
            <span className="rowTitle">{option.label}</span>
            {option.text && <span className="rowText">{option.text}</span>}
          </span>
        </label>
      ))}
    </div>
  );
}
