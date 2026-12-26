// Asks the main process for something, and says so when it did not work.

import { useSyncExternalStore } from 'react';

import type { Answer, CallName, Calls } from '../shared/api.ts';
import { bridge } from './bridge.ts';
import { t } from './i18n.ts';

export interface Said { n: number; text: string; bad: boolean }

let said: Said | null = null;
let count = 0;
let timer: ReturnType<typeof setTimeout> | undefined;
const listeners = new Set<() => void>();

function tell(next: Said | null) {
  said = next;
  for (const listener of listeners) listener();
}

export function say(text: string, bad = false) {
  clearTimeout(timer);
  tell({ n: ++count, text, bad });
  timer = setTimeout(() => tell(null), bad ? 6000 : 3000);
}

export const hush = () => {
  clearTimeout(timer);
  tell(null);
};

export const useSaid = () => useSyncExternalStore((listener) => {
  listeners.add(listener);
  return () => { listeners.delete(listener); };
}, () => said, () => said);

/** The answer, or null after the reason was shown. */
export async function act<K extends CallName>(name: K, ...values: Parameters<Calls[K]>): Promise<Answer<K> | null> {
  try {
    return await bridge().call(name, ...values);
  } catch (error) {
    say((error instanceof Error && error.message) || t('hub.failed'), true);
    return null;
  }
}

/** For what repeats by itself or ends something that may be over. */
export function quietly<K extends CallName>(name: K, ...values: Parameters<Calls[K]>) {
  void bridge().call(name, ...values).catch(() => {});
}

export async function copy(text: string) {
  await bridge().copy(text).then(() => say(t('desk.copied')), () => say(t('hub.failed'), true));
}
