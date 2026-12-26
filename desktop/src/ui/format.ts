// Sizes and dates in the language of the window.

import { formatSize } from '../../../web/hub/folders-model.js';
import { language } from './i18n.ts';

export const size = (bytes: number): string => formatSize(bytes, language());
export const day = (ms: number) => new Intl.DateTimeFormat(language(), { dateStyle: 'medium' }).format(ms);
export const fullDay = (ms: number) => new Intl.DateTimeFormat(language(), { dateStyle: 'full' }).format(ms);
export const time = (ms: number) => new Intl.DateTimeFormat(language(), { timeStyle: 'short' }).format(ms);

/** The time today, else the date: what a list has room for. */
export function shortWhen(ms: number, now = Date.now()): string {
  const today = new Date(now).toDateString() === new Date(ms).toDateString();
  return today ? time(ms) : new Intl.DateTimeFormat(language(), { day: 'numeric', month: 'short' }).format(ms);
}
