import type { ButtonHTMLAttributes, Ref } from 'react';

import { say } from '../act.ts';
import { Icon } from './Icon.tsx';
import type { IconName } from './Icon.tsx';

type Native = Omit<ButtonHTMLAttributes<HTMLButtonElement>, 'type'>;

interface ButtonProps extends Native {
  kind?: 'primary' | 'plain' | 'quiet' | 'danger';
  icon?: IconName;
  size?: 'normal' | 'large';
  why?: string | null;
  ref?: Ref<HTMLButtonElement>;
}

export function Button({ kind = 'plain', icon, size = 'normal', className = '', why, onClick, children, ...rest }: ButtonProps) {
  return (
    <button
      type="button" className={`button ${kind} ${size} ${className}`} {...rest}
      aria-disabled={why ? true : rest['aria-disabled']} title={why || rest.title}
      onClick={why ? () => say(why) : onClick}
    >
      {icon && <Icon name={icon} size={size === 'large' ? 20 : 18} />}
      {children && <span className="buttonText">{children}</span>}
    </button>
  );
}

interface IconButtonProps extends Native { icon: IconName; label: string; size?: number; why?: string | null; ref?: Ref<HTMLButtonElement> }

/** A sign alone: `label` is its name for a screen reader and its tip. */
export function IconButton({ icon, label, size = 20, className = '', why, onClick, ...rest }: IconButtonProps) {
  return (
    <button
      type="button" className={`iconButton ${className}`} aria-label={label} {...rest}
      aria-disabled={why ? true : rest['aria-disabled']} title={why || label}
      onClick={why ? () => say(why) : onClick}
    >
      <Icon name={icon} size={size} />
    </button>
  );
}
