// The banner of the direct Wi-Fi connection and the Bluetooth section of the list.
// Names of other devices are set with textContent only.

import { t } from '../i18n.js';
import { shownName } from './hub-model.js';
import { bluetoothKey, linkBanner } from './link-model.js';

export function mountLink({ banner, bluetooth }, { post, say }) {
  let dismissed = '';
  let shown = '';
  const send = (path, body) => post(path, body).catch((error) => say(error.message || t('hub.failed')));

  const button = (label, key, onClick) => {
    const el = document.createElement('button');
    el.type = 'button';
    el.className = 'hubButton';
    el.textContent = label;
    el.dataset.key = key;
    el.addEventListener('click', onClick);
    return el;
  };

  const text = document.createElement('p');
  const close = button('', 'link-close', () => {
    if (close.dataset.opening) {
      send('link/cancel', {});
    } else {
      dismissed = shown;
      banner.hidden = true;
    }
  });
  banner.append(text, close);

  const label = document.createElement('label');
  label.className = 'hubSwitch';
  const box = document.createElement('input');
  box.type = 'checkbox';
  box.addEventListener('change', () => send('link/bluetooth', { on: box.checked }));
  const caption = document.createElement('span');
  label.append(box, caption);
  const status = document.createElement('p');
  status.className = 'hubHint';
  const power = button('', 'bluetooth-on', () => send('link/bluetooth-on', {}));
  bluetooth.append(label, status, power);

  function renderBanner(state) {
    const link = state?.services?.link;
    const said = linkBanner(link);
    const name = shownName(link?.name || state?.devices?.find((d) => d.id === link?.device)?.name);
    shown = said && !said.opening ? `${link.device} ${link.why}` : '';
    if (said?.opening) dismissed = '';
    banner.hidden = !said || (Boolean(shown) && shown === dismissed);
    if (!said) return;
    const sentence = t(said.key, { name });
    if (text.textContent !== sentence) text.textContent = sentence;
    close.textContent = t(said.opening ? 'conn.cancel' : 'toast.dismiss');
    close.dataset.opening = said.opening ? '1' : '';
  }

  function renderBluetooth(ble) {
    bluetooth.hidden = !ble;
    if (!ble) return;
    caption.textContent = t('hub.bt.switch');
    box.checked = Boolean(ble.on);
    box.disabled = ble.state === 'unavailable';
    const key = bluetoothKey(ble);
    status.hidden = !key;
    status.textContent = key ? t(key) : '';
    power.hidden = !(ble.on && ble.state === 'off');
    power.textContent = t('hub.bt.turnOn');
  }

  return {
    update(state) {
      renderBanner(state);
      renderBluetooth(state?.ble);
    },
  };
}
