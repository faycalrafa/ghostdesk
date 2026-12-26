// The keys of the remote page as pure functions; the same rules as StickyKeys.kt and KeyRows.kt of the phone app.

export const SHIFT = 1;
export const CTRL = 2;
export const ALT = 4;
export const META = 8;

export type StickyState = 'off' | 'once' | 'locked';
export type Sticky = Readonly<Record<number, StickyState>>;

const NEXT: Record<StickyState, StickyState> = { off: 'once', once: 'locked', locked: 'off' };
export const stateOf = (sticky: Sticky, mod: number): StickyState => sticky[mod] ?? 'off';

/** Tapped once for the next key, tapped twice until it is tapped again. */
export const tapped = (sticky: Sticky, mod: number): Sticky => ({ ...sticky, [mod]: NEXT[stateOf(sticky, mod)] });

/** All that are down, as a key packet carries them. */
export const modsOf = (sticky: Sticky): number =>
  Object.entries(sticky).reduce((sum, [mod, state]) => (state === 'off' ? sum : sum | Number(mod)), 0);

/** A key went with them: those for one key are let go. */
export const used = (sticky: Sticky): Sticky =>
  Object.fromEntries(Object.entries(sticky).map(([mod, state]) => [mod, state === 'once' ? 'off' : state]));

/** The key for one typed character while a modifier is held; null when it is text. */
export function shortcut(text: string, mods: number): [code: string, mods: number] | null {
  if ((mods & ~SHIFT) === 0) return null;
  if (/^[a-z]$/.test(text)) return [`Key${text.toUpperCase()}`, mods];
  if (/^[A-Z]$/.test(text)) return [`Key${text}`, mods | SHIFT];
  if (/^[0-9]$/.test(text)) return [`Digit${text}`, mods];
  if (text === '\n') return ['Enter', mods];
  return text === ' ' ? ['Space', mods] : null;
}

export interface KeySpec { code: string; label: string; repeats?: boolean }

export const ROWS: Record<'normal' | 'fn' | 'f', KeySpec[]> = {
  normal: [
    { code: 'Escape', label: 'Esc' }, { code: 'Tab', label: 'Tab' }, { code: 'ArrowLeft', label: '←', repeats: true },
    { code: 'ArrowUp', label: '↑', repeats: true }, { code: 'ArrowDown', label: '↓', repeats: true },
    { code: 'ArrowRight', label: '→', repeats: true }, { code: 'Delete', label: 'Del', repeats: true },
  ],
  fn: [
    { code: 'Home', label: 'Home' }, { code: 'End', label: 'End' }, { code: 'PageUp', label: 'PgUp' }, { code: 'PageDown', label: 'PgDn' },
    { code: 'Insert', label: 'Ins' }, { code: 'PrintScreen', label: 'PrtSc' }, { code: 'Backspace', label: 'Bksp', repeats: true },
  ],
  f: Array.from({ length: 12 }, (_, i) => ({ code: `F${i + 1}`, label: `F${i + 1}` })),
};
export const MODIFIERS = [[CTRL, 'Ctrl'], [ALT, 'Alt'], [SHIFT, 'Shift'], [META, 'Super']] as const;

const REPEAT_FIRST_MS = 400;
const REPEAT_MS = 80;

export interface PresserOptions {
  key: (code: string, mods: number, down: boolean) => void;
  mods: () => number;
  used: () => void;
  setTimer?: (fn: () => void, ms: number) => unknown;
  clearTimer?: (timer: unknown) => void;
}

/** Holds keys with the modifiers they were pressed with, and repeats those that repeat. */
export function createPresser({
  key, mods, used: spent, setTimer = (fn, ms) => setTimeout(fn, ms), clearTimer = (timer) => clearTimeout(timer as number),
}: PresserOptions) {
  const held = new Map<string, { mods: number; timer: unknown }>();
  function release(code: string) {
    const entry = held.get(code);
    if (!entry) return;
    clearTimer(entry.timer);
    held.delete(code);
    key(code, entry.mods, false);
    spent();
  }
  return {
    press(spec: KeySpec) {
      if (held.has(spec.code)) return;
      const entry = { mods: mods(), timer: undefined as unknown };
      held.set(spec.code, entry);
      key(spec.code, entry.mods, true);
      const again = () => {
        key(spec.code, entry.mods, false);
        key(spec.code, entry.mods, true);
        entry.timer = setTimer(again, REPEAT_MS);
      };
      if (spec.repeats) entry.timer = setTimer(again, REPEAT_FIRST_MS);
    },
    release,
    releaseAll() { for (const code of [...held.keys()]) release(code); },
  };
}
