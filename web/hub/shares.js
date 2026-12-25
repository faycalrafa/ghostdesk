// "Shared by me": the folders of this computer and who may see them. Names are set with textContent only.

import { t } from '../i18n.js';
import { setGhost } from '../ghost.js';
import { shownName, sortDevices } from './hub-model.js';
import { LEVELS, pickResult, shareName } from './folders-model.js';

function element(tag, className, text) {
  const el = document.createElement(tag);
  if (className) el.className = className;
  if (text !== undefined) el.textContent = text;
  return el;
}

function input(type, key, checked, onChange) {
  const el = element('input');
  el.type = type;
  el.checked = checked;
  el.dataset.key = key;
  el.addEventListener('change', () => onChange(el.checked));
  return el;
}

// `api` is { post(path, body), say(text) }. Returns { update(state), leave() }.
export function mountShares(root, api) {
  let state = null;
  let picking = 0; // the number of the chooser this page waits for

  const title = element('h2');
  title.id = 'sharesTitle';
  title.tabIndex = -1;
  const add = element('button', 'hubButton hubPrimary');
  add.type = 'button';
  const hint = element('p', 'hubHint');
  hint.setAttribute('role', 'status');
  const empty = element('div', 'hubEmpty');
  const ghost = element('span', 'gdGhost');
  const words = element('p');
  empty.append(ghost, words);
  const list = element('ul', 'filesShares');
  const box = element('div', 'files');
  box.append(title, add, hint, empty, list);
  root.replaceChildren(box);

  const folder = () => state?.services?.folder;

  function post(action, body) {
    api.say('');
    return api.post(`folder/${action}`, body).catch((error) => {
      api.say(error.message === 'unavailable' ? t('hub.folders.noDialog') : error.message || t('hub.failed'));
      list.dataset.shown = ''; // a switch shows again what is true
      render();
      return null;
    });
  }

  add.addEventListener('click', async () => {
    const answer = await post('pick', {});
    if (!answer) return;
    picking = answer.n;
    render();
  });

  function levelChoice(share) {
    const set = element('fieldset', 'filesSet');
    set.append(element('legend', '', t('hub.folders.may')));
    for (const level of LEVELS) {
      const label = element('label', 'hubSwitch');
      const radio = input('radio', `${share.id} ${level}`, share.level === level,
        () => post('edit', { id: share.id, level }));
      radio.name = `level ${share.id}`;
      const text = element('span');
      text.append(element('span', '', t(`hub.folders.level.${level}`)),
        element('small', 'filesAbout', t(`hub.folders.levelHint.${level}`)));
      label.append(radio, text);
      set.append(label);
    }
    return set;
  }

  function deviceChoice(share, devices) {
    const set = element('fieldset', 'filesSet');
    set.append(element('legend', '', t('hub.folders.who')));
    const ticked = new Set(devices.filter((d) => share.devices.includes(d.id)).map((d) => d.id));
    for (const device of devices) {
      const label = element('label', 'hubSwitch');
      const toggle = input('checkbox', `${share.id} ${device.id}`, ticked.has(device.id), (on) => {
        const next = new Set(ticked);
        if (on) next.add(device.id);
        else next.delete(device.id);
        post('edit', { id: share.id, devices: [...next] });
      });
      toggle.role = 'switch';
      const name = element('span', '', shownName(device.name));
      name.dir = 'auto';
      label.append(toggle, name);
      set.append(label);
    }
    if (!devices.length) set.append(element('p', 'hubHint', t('hub.folders.noDevices')));
    if (!ticked.size) set.append(element('p', 'filesNobody', t('hub.folders.nobody')));
    return set;
  }

  function item(share, devices) {
    const el = element('li', 'filesShare');
    const name = element('h3', '', shownName(share.name));
    name.dir = 'auto';
    const path = element('p', 'filesAbout', share.path);
    path.dir = 'ltr';
    const stop = element('button', 'hubButton', t('hub.folders.stop'));
    stop.type = 'button';
    stop.dataset.key = `stop ${share.id}`;
    stop.addEventListener('click', () => post('remove', { id: share.id }));
    el.append(name, path, levelChoice(share), deviceChoice(share, devices), stop);
    return el;
  }

  function render() {
    const shares = folder()?.shares;
    if (!shares) return;
    title.textContent = t('hub.folders.mine');
    add.textContent = t('hub.folders.share');
    const pick = folder().pick;
    hint.textContent = picking && pick?.state === 'open' ? t('hub.folders.choosing') : '';
    hint.hidden = !hint.textContent;
    empty.hidden = shares.length > 0;
    if (!shares.length) {
      setGhost(ghost, 'calm');
      words.textContent = t('hub.folders.noShares');
    }
    const devices = sortDevices((state.devices ?? []).filter((d) => d.relation === 'own' || d.relation === 'friend'));
    const known = devices.map((d) => [d.id, d.name]);
    if (list.dataset.shown === JSON.stringify([shares, known, t('hub.folders.stop')])) return;
    const key = list.contains(document.activeElement) ? document.activeElement.dataset.key : '';
    list.dataset.shown = JSON.stringify([shares, known, t('hub.folders.stop')]);
    list.replaceChildren(...shares.map((share) => item(share, devices)));
    if (key) list.querySelector(`[data-key="${CSS.escape(key)}"]`)?.focus();
  }

  return {
    update(next) {
      state = next;
      const result = picking && pickResult(folder()?.pick, picking);
      if (result) {
        picking = 0;
        // Seen by no device until one is ticked.
        if (result.path) post('add', { path: result.path, name: shareName(result.path), level: 'read' });
      }
      render();
    },
    leave() {},
  };
}
