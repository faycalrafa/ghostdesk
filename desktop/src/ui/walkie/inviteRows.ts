// Who can be invited to a channel, as InviteSheet.kt of the phone app sorts it.

import type { Member } from '../../shared/api.ts';
import type { Known } from '../devices/deviceModel.ts';
import { shownName } from '../web.ts';

export type InviteState = 'can' | 'asked' | 'inside' | 'offline';
export interface InviteRow { device: Known; name: string; state: InviteState }

const ORDER: InviteState[] = ['can', 'asked', 'inside', 'offline'];
const CALLSIGN_MAX = 16;
const cut = (text: string) => [...shownName(text)].slice(0, CALLSIGN_MAX).join('').trim().toLowerCase();

/** A member is known only by its callsign: a device counts as inside when that is its name or its user's. */
export function inviteRows(devices: Known[], members: Member[], asked: string[]): InviteRow[] {
  const inside = new Set(members.filter((member) => !member.you).map((member) => cut(member.callsign)));
  return devices.filter((device) => device.relation !== 'stranger').map((device): InviteRow => {
    const present = inside.has(cut(device.name)) || (device.user !== '' && device.relation === 'friend' && inside.has(cut(device.user)));
    const state = present ? 'inside' : !device.online ? 'offline' : asked.includes(device.id) ? 'asked' : 'can';
    return { device, name: shownName(device.name), state };
  }).sort((a, b) => ORDER.indexOf(a.state) - ORDER.indexOf(b.state) || a.name.localeCompare(b.name));
}

/** Two letters for a round sign: "Karim B" gives KB, "studio" gives ST. */
export function initials(name: string): string {
  const words = shownName(name).split(/[\s\-_.]+/).filter(Boolean);
  const [first, second] = words;
  const letters = second ? [...first!][0]! + [...second][0]! : [...(first ?? '?')].slice(0, 2).join('');
  return letters.toUpperCase();
}
