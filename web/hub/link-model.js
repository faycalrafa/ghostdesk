// The way to a device when there is no network, as pure functions: no DOM, no network.

const SENTENCES = { busy: 'hub.link.busy', denied: 'hub.link.denied', radio: 'hub.link.radio', timeout: 'hub.link.timeout' };
const ROUTES = { bluetooth: 'hub.route.bluetooth', direct: 'hub.route.direct' };

// The i18n key of a device's route badge; '' on the local network and elsewhere.
export function routeKey(device) {
  return ROUTES[device?.route] ?? '';
}

// What the banner of the direct connection says: null for nothing. `opening` can be cancelled.
export function linkBanner(link) {
  if (!link) return null;
  if (link.state === 'asking' || link.state === 'starting') return { key: 'hub.link.opening', opening: true };
  if (link.state === 'off' && SENTENCES[link.why]) return { key: SENTENCES[link.why], opening: false };
  return null;
}

// What the Bluetooth section says below its switch: '' while it works or is switched off.
export function bluetoothKey(ble) {
  if (!ble) return '';
  if (ble.state === 'unavailable') return 'hub.bt.unavailable';
  if (ble.on && ble.state === 'off') return 'hub.bt.off';
  return '';
}
