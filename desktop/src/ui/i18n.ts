// The words of the viewer and the hub page, and in words/ those only this window has (`desk.*`). The page has no network, so
// the language packs are part of the program and are handed to web/i18n.js where it would fetch them.

import { useSyncExternalStore } from 'react';

import de from '../../../web/i18n/de.json';
import es from '../../../web/i18n/es.json';
import fr from '../../../web/i18n/fr.json';
import hubDe from '../../../web/i18n/hub/de.json';
import hubEs from '../../../web/i18n/hub/es.json';
import hubFr from '../../../web/i18n/hub/fr.json';
import hubJa from '../../../web/i18n/hub/ja.json';
import hubKo from '../../../web/i18n/hub/ko.json';
import hubPt from '../../../web/i18n/hub/pt.json';
import hubHans from '../../../web/i18n/hub/zh-Hans.json';
import hubHant from '../../../web/i18n/hub/zh-Hant.json';
import ja from '../../../web/i18n/ja.json';
import ko from '../../../web/i18n/ko.json';
import pt from '../../../web/i18n/pt.json';
import hans from '../../../web/i18n/zh-Hans.json';
import hant from '../../../web/i18n/zh-Hant.json';
import deskDe from './words/de.json';
import deskEn from './words/en.json';
import deskEs from './words/es.json';
import deskFr from './words/fr.json';
import deskJa from './words/ja.json';
import deskKo from './words/ko.json';
import deskPt from './words/pt.json';
import deskHans from './words/zh-Hans.json';
import deskHant from './words/zh-Hant.json';
import extraDe from './words/extra/de.json';
import extraEn from './words/extra/en.json';
import extraEs from './words/extra/es.json';
import extraFr from './words/extra/fr.json';
import extraJa from './words/extra/ja.json';
import extraKo from './words/extra/ko.json';
import extraPt from './words/extra/pt.json';
import extraHans from './words/extra/zh-Hans.json';
import extraHant from './words/extra/zh-Hant.json';
import { getLanguage, initLanguage, onLanguageChange, t as translate } from '../../../web/i18n.js';

const PACKS: Record<string, object> = {
  '/i18n/de.json': de, '/i18n/es.json': es, '/i18n/fr.json': fr, '/i18n/ja.json': ja, '/i18n/ko.json': ko, '/i18n/pt.json': pt,
  '/i18n/zh-Hans.json': hans, '/i18n/zh-Hant.json': hant, '/i18n/hub/de.json': hubDe, '/i18n/hub/es.json': hubEs,
  '/i18n/hub/fr.json': hubFr, '/i18n/hub/ja.json': hubJa, '/i18n/hub/ko.json': hubKo, '/i18n/hub/pt.json': hubPt,
  '/i18n/hub/zh-Hans.json': hubHans, '/i18n/hub/zh-Hant.json': hubHant,
};

export const DESK: Record<string, Record<string, string>> = {
  en: { ...deskEn, ...extraEn }, de: { ...deskDe, ...extraDe }, es: { ...deskEs, ...extraEs },
  fr: { ...deskFr, ...extraFr }, ja: { ...deskJa, ...extraJa }, ko: { ...deskKo, ...extraKo },
  pt: { ...deskPt, ...extraPt }, 'zh-Hans': { ...deskHans, ...extraHans }, 'zh-Hant': { ...deskHant, ...extraHant },
};

type Vars = Record<string, string | number>;
export const language = getLanguage as () => string;

export function t(key: string, vars: Vars = {}): string {
  if (!key.startsWith('desk.')) return (translate as (key: string, vars?: Vars) => string)(key, vars);
  const text = DESK[language()]?.[key] ?? DESK.en![key] ?? key;
  return Object.entries(vars).reduce((all, [name, value]) => all.replaceAll(`{${name}}`, () => String(value)), text);
}

/** Once, before the first picture. */
export async function initWords(): Promise<void> {
  const packs = async (url: unknown) => {
    const pack = PACKS[String(url).split('?')[0] ?? ''];
    return pack ? Response.json(pack) : new Response('', { status: 404 });
  };
  globalThis.fetch = packs as typeof fetch; // the policy of this page lets nothing else through anyway
  await initLanguage();
}

/** Draws again when the language of the system changes. */
export const useLanguage = () => useSyncExternalStore(onLanguageChange as (fn: () => void) => () => void, language, language);
