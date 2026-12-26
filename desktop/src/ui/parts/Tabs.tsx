import type { KeyboardEvent } from 'react';

import { Icon } from './Icon.tsx';
import type { IconName } from './Icon.tsx';

interface TabsProps<T extends string> {
  label: string; value: T; options: { value: T; label: string; icon?: IconName }[]; onChange: (value: T) => void;
}

/** A row of parts, one of which is shown. The arrow keys move between them. */
export function Tabs<T extends string>({ label, value, options, onChange }: TabsProps<T>) {
  function move(event: KeyboardEvent<HTMLDivElement>) {
    const step = { ArrowRight: 1, ArrowLeft: -1 }[event.key];
    if (!step) return;
    event.preventDefault();
    const at = options.findIndex((option) => option.value === value);
    const next = options[(at + step + options.length) % options.length]!;
    onChange(next.value);
    event.currentTarget.querySelector<HTMLElement>(`[data-value="${next.value}"]`)?.focus();
  }
  return (
    <div className="tabs" role="tablist" aria-label={label} onKeyDown={move}>
      {options.map((option) => (
        <button
          key={option.value} type="button" role="tab" className="tab" data-value={option.value}
          aria-selected={option.value === value} tabIndex={option.value === value ? 0 : -1} onClick={() => onChange(option.value)}
        >
          {option.icon && <Icon name={option.icon} size={18} />}
          <span>{option.label}</span>
        </button>
      ))}
    </div>
  );
}
