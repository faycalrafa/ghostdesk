// The way to a device when there is no network, as pure functions: no DOM, no network.

const SENTENCES = { busy: 'hub.link.busy', denied: 'hub.link.denied', radio: 'hub.link.radio', timeout: 'hub.link.timeout' };
// `node` is not here: the caller says who passes on.
const ROUTES = {
  lan: 'hub.route.lan', tailnet: 'hub.route.tailnet', internet: 'hub.route.internet', router: 'hub.route.router',
  direct: 'hub.route.direct', bluetooth: 'hub.route.bluetooth',
};

// The i18n key of the way to a device; '' for a word we do not know.
export function routeKey(device) {
  return Object.hasOwn(ROUTES, device?.route) ? ROUTES[device.route] : '';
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
