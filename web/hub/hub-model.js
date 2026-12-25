// What the local hub page shows, as pure functions: no DOM, no network.

const RELATION_ORDER = { own: 0, friend: 1, stranger: 2 };

// A name chosen by another device, without the characters that hide or reorder text.
export function shownName(name) {
  return String(name ?? '').replace(/[\p{Cc}\u061C\u200B-\u200F\u2028-\u202E\u2060-\u2069\uFEFF]/gu, '').trim();
}

// Online first, then own devices, friends and others, then by name. The list is not changed.
export function sortDevices(devices) {
  return [...(devices ?? [])].sort((a, b) => Number(b.online) - Number(a.online)
    || (RELATION_ORDER[a.relation] ?? 3) - (RELATION_ORDER[b.relation] ?? 3)
    || shownName(a.name).localeCompare(shownName(b.name))
    || String(a.id).localeCompare(String(b.id)));
}

// What can be done with a device from its page.
export function deviceActions(device) {
  if (!device) return [];
  if (device.relation === 'friend') return ['friend-remote', 'friend-end'];
  if (device.relation === 'stranger' && device.online) return ['friend-ask'];
  return [];
}
