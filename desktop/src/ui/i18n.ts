// The words of the viewer and the hub page, with `desk.*` for this window. The page has no network, so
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
import { getLanguage, initLanguage, onLanguageChange, t as translate } from '../../../web/i18n.js';

const PACKS: Record<string, object> = {
  '/i18n/de.json': de, '/i18n/es.json': es, '/i18n/fr.json': fr, '/i18n/ja.json': ja, '/i18n/ko.json': ko, '/i18n/pt.json': pt,
  '/i18n/zh-Hans.json': hans, '/i18n/zh-Hant.json': hant, '/i18n/hub/de.json': hubDe, '/i18n/hub/es.json': hubEs,
  '/i18n/hub/fr.json': hubFr, '/i18n/hub/ja.json': hubJa, '/i18n/hub/ko.json': hubKo, '/i18n/hub/pt.json': hubPt,
  '/i18n/hub/zh-Hans.json': hubHans, '/i18n/hub/zh-Hant.json': hubHant,
};

export const t = translate as (key: string, vars?: Record<string, string | number>) => string;
export const language = getLanguage as () => string;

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
