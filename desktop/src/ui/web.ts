// Everything the window takes from the viewer and the hub page, with its types: one place to see it.

import {
  groupByDay as days, lengthText as length, linkParts as parts, onlyEmoji as emoji, sizeText as sized, tickOf as tick, unreadTotal as unread,
} from '../shared/hub/chat-model.js';
import { shownName as shown, sortDevices as sort } from '../shared/hub/hub-model.js';
import { bluetoothKey as btKey, linkBanner as banner, routeKey as route } from '../shared/hub/link-model.js';
import { setGhost as draw } from '../../../web/ghost.js';
import type { ChatMessage, Device, HubState, Thread } from '../shared/api.ts';

export type Mood = 'calm' | 'happy' | 'sleep' | 'searching' | 'offline' | 'listening' | 'talking' | 'casting' | 'working' | 'thinking';

export const setGhost = draw as (element: Element | null, mood: Mood) => void;

/** A name chosen by another device, without the characters that hide or reorder text. */
export const shownName = shown as (name: string | undefined) => string;
export const sortDevices = sort as <T extends Pick<Device, 'id' | 'name' | 'online' | 'relation'>>(devices: T[] | undefined) => T[];
export const routeKey = route as (device: { route?: string } | undefined) => string;
export const bluetoothKey = btKey as (ble: HubState['ble']) => string;
export const linkBanner = banner as (link: HubState['services']['link']) => { key: string; opening: boolean } | null;

export const unreadTotal = unread as (threads: Thread[] | undefined) => number;
export const linkParts = parts as (text: string) => { text: string; href?: string }[];
export const groupByDay = days as (messages: ChatMessage[]) => { day: string; at: number; messages: ChatMessage[] }[];

export { ACTION, KIND, action, button, createRemoteSender, key, pad, pointPacket, scroll, text } from '../shared/hub/remote-wire.js';
export { createTrackpad, createTyping } from '../shared/hub/remote-pad.js';
export { createGamepadSender } from '../../../web/gamepad-wire.js';
export { createPhysicalPad } from '../../../web/gamepad-physical.js';
export { padState } from '../../../web/gamepad-logic.js';
export { mountPad } from '../../../web/pad/pad.js';

import { castChoices as choices, castState as castOf, castWhyKey as castWhy, timeText as clock } from '../shared/hub/cast-model.js';
import {
  allowedActions as allowed, crumbs as steps, joinPath as join, needsSecondTick as secondTick, shareName as nameOf, sortEntries as sorted, validName as valid,
} from '../shared/hub/folders-model.js';
import type { Cast, Entry, Level } from '../shared/api.ts';
export { COUNT_FROM, TEXT_MAX } from '../shared/hub/chat-model.js';

export type Tick = 'waiting' | 'held' | 'delivered' | 'seen' | '';
export const tickOf = tick as (message: ChatMessage) => Tick;
export const onlyEmoji = emoji as (text: string) => boolean;
export const sizeText = sized as (bytes: number, language?: string) => string;
export const lengthText = length as (ms: number) => string;
export { LEVELS } from '../shared/hub/folders-model.js';

export const castState = castOf as (cast: Cast | undefined) => Pick<Cast, 'phase' | 'title' | 'playing' | 'pos' | 'dur' | 'live' | 'receivers'> & { here: Cast['playing_here'] };
export const castChoices = choices as <T extends Pick<Device, 'id' | 'online' | 'relation'>>(devices: T[] | undefined) => T[];
export const castWhyKey = castWhy as (why: string) => string;
export const timeText = clock as (ms: number) => string;

export const allowedActions = allowed as (level: Level | undefined) => Record<'download' | 'upload' | 'mkdir' | 'rename' | 'delete', boolean>;
export const crumbs = steps as (path: string) => { name: string; path: string }[];
export const joinPath = join as (dir: string, name: string) => string;
export const needsSecondTick = secondTick as (entries: Entry[]) => boolean;
export const shareName = nameOf as (path: string) => string;
export const sortEntries = sorted as (entries: Entry[], language?: string) => Entry[];
export const validName = valid as (name: string) => boolean;

import { avChoices as avWhich, avSession as avOf } from '../shared/hub/av-model.js';
import type { AvMode, AvSession } from '../shared/api.ts';
export const avChoices = avWhich as (device: Device, sessions: AvSession[]) => { modes: AvMode[]; reason: string };
export const avSession = avOf as (sessions: AvSession[], id: string, mode: AvMode, seen: Set<string>) => AvSession | null;

import { holdToTalk as hold, radioState as radio, timeLeft as left } from '../shared/hub/walkie-model.js';
import type { Member, Walkie } from '../shared/api.ts';
export { SCAN_MS } from '../shared/hub/walkie-model.js';

export type KeyState = 'ready' | 'asking' | 'air' | 'receiving' | 'busy' | 'wait';
export interface RadioState {
  view: 'off' | 'lobby' | 'joining' | 'channel'; note?: string; key?: KeyState; members?: Member[]; speaker?: string; callsign?: string; level?: number;
}
export interface Talk { readonly held: boolean; has(source: string): boolean; press(source: string): void; release(source: string): void; releaseAll(): void }
export const radioState = radio as (walkie: Walkie | undefined, holding: boolean) => RadioState;
export const holdToTalk = hold as (send: (on: boolean) => unknown) => Talk;
export const timeLeft = left as (since: number, now: number) => number;
