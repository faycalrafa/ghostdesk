// Everything the window takes from the viewer and the hub page, with its types: one place to see it.

import { linkParts as parts, groupByDay as days, unreadTotal as unread } from '../../../web/hub/chat-model.js';
import { shownName as shown, sortDevices as sort } from '../../../web/hub/hub-model.js';
import { bluetoothKey as btKey, linkBanner as banner, routeKey as route } from '../../../web/hub/link-model.js';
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

export { ACTION, KIND, action, button, createRemoteSender, key, pad } from '../../../web/hub/remote-wire.js';
export { createTrackpad, createTyping } from '../../../web/hub/remote-pad.js';
export { createGamepadSender } from '../../../web/gamepad-wire.js';
export { createPhysicalPad } from '../../../web/gamepad-physical.js';
export { padState } from '../../../web/gamepad-logic.js';
export { mountPad } from '../../../web/pad/pad.js';
