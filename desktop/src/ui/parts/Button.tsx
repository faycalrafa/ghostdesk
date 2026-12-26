import type { ButtonHTMLAttributes, Ref } from 'react';

import { Icon } from './Icon.tsx';
import type { IconName } from './Icon.tsx';

type Native = Omit<ButtonHTMLAttributes<HTMLButtonElement>, 'type'>;

interface ButtonProps extends Native {
  kind?: 'primary' | 'plain' | 'quiet' | 'danger';
  icon?: IconName;
  size?: 'normal' | 'large';
  ref?: Ref<HTMLButtonElement>;
}

export function Button({ kind = 'plain', icon, size = 'normal', className = '', children, ...rest }: ButtonProps) {
  return (
    <button type="button" className={`button ${kind} ${size} ${className}`} {...rest}>
      {icon && <Icon name={icon} size={size === 'large' ? 20 : 18} />}
      {children && <span className="buttonText">{children}</span>}
    </button>
  );
}

interface IconButtonProps extends Native { icon: IconName; label: string; size?: number; ref?: Ref<HTMLButtonElement> }

/** A sign alone: `label` is its name for a screen reader and its tip. */
export function IconButton({ icon, label, size = 20, className = '', ...rest }: IconButtonProps) {
  return (
    <button type="button" className={`iconButton ${className}`} aria-label={label} title={label} {...rest}>
      <Icon name={icon} size={size} />
    </button>
  );
}
