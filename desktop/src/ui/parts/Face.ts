// Pictures of people. Each is asked for once and kept as an object URL under its sha.

import { useEffect, useState } from 'react';

import type { HubState } from '../../shared/api.ts';
import { bridge } from '../bridge.ts';

export const FACES_KEPT = 200;

interface Kept { url?: string; wanted: Promise<string | undefined> }
/** The least recently used one first. */
const kept = new Map<string, Kept>();

function leave(sha: string) {
  const entry = kept.get(sha);
  kept.delete(sha);
  if (entry?.url) URL.revokeObjectURL(entry.url);
}

export function faceUrl(person: string, sha: string): Promise<string | undefined> {
  const held = kept.get(sha);
  if (held) {
    kept.delete(sha);
    kept.set(sha, held);
    return held.wanted;
  }
  const entry: Kept = { wanted: Promise.resolve(undefined) };
  kept.set(sha, entry);
  while (kept.size > FACES_KEPT) leave(kept.keys().next().value!);
  entry.wanted = bridge().face(person).then((bytes) => {
    if (kept.get(sha) !== entry) return undefined; // it left while it was on the way
    entry.url = URL.createObjectURL(new Blob([new Uint8Array(bytes)], { type: 'image/jpeg' }));
    return entry.url;
  }, () => {
    if (kept.get(sha) === entry) kept.delete(sha); // the next look asks again
    return undefined;
  });
  return entry.wanted;
}

/** The address of a person's picture, or nothing while there is none to show. */
export function useFace(person?: string, sha?: string): string | undefined {
  const [shown, setShown] = useState<{ sha: string; url: string }>();
  useEffect(() => {
    let here = true;
    if (person && sha) void faceUrl(person, sha).then((url) => { if (here && url) setShown({ sha, url }); });
    return () => { here = false; };
  }, [person, sha]);
  if (!person || !sha) return undefined;
  return shown?.sha === sha ? shown.url : kept.get(sha)?.url;
}

/** The sha of the picture of whoever `id` names: a conversation, a friend or a request. */
export function faceOf(hub: HubState | null | undefined, id: string): string | undefined {
  return hub?.services.chat?.threads.find((thread) => thread.id === id)?.face
    || hub?.friends?.find((friend) => friend.key === id)?.face;
}
