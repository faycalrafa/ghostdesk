// The shared folders of another device. Names from that device are set with textContent only.

import { getLanguage, t } from '../i18n.js';
import { setGhost } from '../ghost.js';
import { shownName } from './hub-model.js';
import {
  allowedActions, crumbs, formatSize, joinPath, needsSecondTick, pickResult, sortEntries, validName,
} from './folders-model.js';

const SLOW_MS = 300; // loading that takes longer shows the ghost
const WHY = ['permission', 'missing', 'exists', 'space', 'name', 'busy', 'storage', 'many'];

function element(tag, className, text) {
  const el = document.createElement(tag);
  if (className) el.className = className;
  if (text !== undefined) el.textContent = text;
  return el;
}

function named(tag, className, text) {
  const el = element(tag, className, shownName(text));
  el.dir = 'auto';
  return el;
}

function button(key, label, onClick, className = 'hubButton') {
  const el = element('button', className, label);
  el.type = 'button';
  el.dataset.key = key;
  el.addEventListener('click', onClick);
  return el;
}

// Rebuilds a part only when what it shows has changed, and keeps the keyboard where it was.
function rebuild(part, signature, build) {
  if (part.dataset.shown === signature) return;
  part.dataset.shown = signature;
  const key = part.contains(document.activeElement) ? document.activeElement.dataset.key : '';
  part.replaceChildren(...build());
  if (key) part.querySelector(`[data-key="${CSS.escape(key)}"]`)?.focus();
}

const why = (word) => t(`hub.folders.why.${WHY.includes(word) ? word : 'storage'}`);

// `api` is { post(path, body), say(text) }. Returns { update(device, state), leave() }.
export function mountFolders(root, api) {
  const box = element('div', 'files');
  const move = element('div', 'filesMove');
  const bar = element('nav', 'filesPath');
  const tools = element('div', 'hubActions');
  const note = element('p', 'hubHint');
  note.setAttribute('role', 'status');
  const empty = element('div', 'hubEmpty');
  const ghost = element('span', 'gdGhost');
  const words = element('p');
  empty.append(ghost, words);
  const list = element('ul', 'filesList');
  const dialog = element('dialog', 'hubPrompt');
  box.append(move, bar, tools, note, empty, list, dialog);

  let device = null;
  let state = null;
  let asked = ''; // the device whose folders were asked for
  let refused = false; // the asking failed
  let home = false; // the shares are shown, not the folder the host still holds
  let picking = null; // an upload that waits for the file chooser
  let removing = null; // the deletions still to be done
  let selected = new Set();
  let place = ''; // the folder the selection belongs to
  let timer = 0;
  let slow = false;

  const folder = () => state?.services?.folder;
  const visit = () => (folder()?.visit?.device === device?.id ? folder().visit : null);

  function post(action, body) {
    api.say('');
    return api.post(`folder/${action}`, body).catch((error) => {
      api.say(error.message === 'unavailable' ? t('hub.folders.noDialog') : error.message || t('hub.failed'));
      return null;
    });
  }

  async function browse() {
    const id = device.id;
    asked = id;
    refused = false;
    home = false;
    const answer = await post('browse', { device: id });
    if (device?.id !== id) return;
    refused = !answer;
    render();
  }

  function open(share, path) {
    home = false;
    post('list', { share, path });
    render();
  }

  async function upload(share, path) {
    const id = device.id;
    const answer = await post('pick', { files: true });
    if (!answer || device?.id !== id) return;
    picking = { n: answer.n, device: id, share, path };
    render();
  }

  // The chosen files go only to the device and folder that were shown when they were asked for.
  function sendPicked() {
    const result = picking && pickResult(folder()?.pick, picking.n);
    if (!result) return;
    const { device: id, share, path } = picking;
    picking = null;
    if (result.files.length && visit()?.device === id) post('put', { share, path, files: result.files });
  }

  // One deletion at a time: the next when the one before has left the list.
  async function removeNext() {
    const job = removing;
    const entry = job.entries[0];
    job.current = entry;
    job.since = state.version;
    const answer = await post('delete', {
      share: job.share, path: joinPath(job.path, entry.name), recursive: entry.dir,
    });
    if (!answer && removing === job) removing = null;
  }

  function continueRemoving() {
    const v = visit();
    if (!removing) return;
    if (!v || v.share !== removing.share || v.path !== removing.path) {
      removing = null;
      return;
    }
    if (v.working || v.loading || state.version <= removing.since) return;
    if (v.entries.some((e) => e.name === removing.current.name)) {
      if (v.note) removing = null;
      return;
    }
    removing.entries.shift();
    if (removing.entries.length) removeNext();
    else removing = null;
  }

  function ask(title, body, confirm, onConfirm) {
    const form = element('form');
    form.method = 'dialog';
    const buttons = element('div', 'hubPromptButtons');
    const done = element('button', 'hubButton hubPrimary', confirm);
    done.type = 'submit';
    buttons.append(button('cancel', t('hub.folders.cancel'), () => dialog.close()), done);
    const heading = element('h2', '', title);
    heading.id = 'filesAsk';
    dialog.setAttribute('aria-labelledby', heading.id);
    form.append(heading, ...body(done), buttons);
    form.addEventListener('submit', onConfirm);
    dialog.replaceChildren(form);
    dialog.showModal();
  }

  function askName(title, value, onName) {
    const input = element('input', 'filesInput');
    input.value = value;
    input.required = true;
    input.autocomplete = 'off';
    input.setAttribute('aria-label', t('hub.folders.name'));
    ask(title, (done) => {
      const check = () => { done.disabled = !validName(input.value); };
      input.addEventListener('input', check);
      check();
      return [input];
    }, t('hub.folders.save'), () => {
      if (validName(input.value) && input.value !== value) onName(input.value);
    });
    input.select();
  }

  function askDelete(share, path, entries) {
    ask(t('hub.folders.deleteTitle'), (done) => {
      const names = element('ul', 'filesNames');
      for (const entry of entries) {
        const item = named('li', '', entry.name);
        if (entry.dir) item.append(element('small', '', ` ${t('hub.folders.folder')}`));
        names.append(item);
      }
      if (!needsSecondTick(entries)) return [names];
      const label = element('label', 'hubSwitch');
      const tick = element('input');
      tick.type = 'checkbox';
      tick.addEventListener('change', () => { done.disabled = !tick.checked; });
      done.disabled = true;
      label.append(tick, element('span', '', t('hub.folders.deleteSure')));
      return [names, label];
    }, t('hub.folders.delete'), () => {
      removing = { share, path, entries: [...entries] };
      selected = new Set();
      removeNext();
    });
  }

  function card(share) {
    const item = element('li');
    const open_ = button(share.id, undefined, () => open(share.id, ''), 'hubDevice');
    open_.append(named('span', '', share.name), element('small', '', t(`hub.folders.level.${share.level}`)));
    item.append(open_);
    return item;
  }

  function row(v, entry, may, day) {
    const item = element('li', 'filesRow');
    const path = joinPath(v.path, entry.name);
    if (may.delete) {
      const tick = element('input');
      tick.type = 'checkbox';
      tick.checked = selected.has(entry.name);
      tick.dataset.key = `tick ${entry.name}`;
      tick.setAttribute('aria-label', t('hub.folders.select', { name: shownName(entry.name) }));
      tick.addEventListener('change', () => {
        if (tick.checked) selected.add(entry.name);
        else selected.delete(entry.name);
        render();
      });
      item.append(tick);
    }
    const name = entry.dir
      ? button(`open ${entry.name}`, shownName(entry.name), () => open(v.share, path), 'filesName filesDir')
      : element('span', 'filesName', shownName(entry.name));
    name.dir = 'auto';
    const about = [entry.dir ? t('hub.folders.folder') : formatSize(entry.size, getLanguage()),
      entry.mtime ? day.format(entry.mtime * 1000) : ''].filter(Boolean).join(' · ');
    item.append(name, element('small', 'filesAbout', about));
    const actions = element('span', 'filesActions');
    if (may.download && !entry.dir) {
      actions.append(button(`get ${entry.name}`, t('hub.folders.download'), () => post('get', { share: v.share, path })));
    }
    if (may.rename) {
      actions.append(button(`rename ${entry.name}`, t('hub.folders.rename'), () => {
        askName(t('hub.folders.rename'), entry.name,
          (next) => post('rename', { share: v.share, path, to: joinPath(v.path, next) }));
      }));
    }
    if (may.delete) {
      actions.append(button(`delete ${entry.name}`, t('hub.folders.delete'), () => askDelete(v.share, v.path, [entry])));
    }
    item.append(actions);
    return item;
  }

  function renderMove() {
    const transfer = visit() && folder().transfer;
    const choosing = picking && folder()?.pick?.state === 'open';
    move.hidden = !transfer && !choosing;
    rebuild(move, JSON.stringify([transfer, choosing, t('hub.folders.cancel')]), () => {
      if (!transfer) return choosing ? [element('p', 'hubHint', t('hub.folders.choosing'))] : [];
      const name = shownName(transfer.name);
      if (transfer.state !== 'running') {
        let text = t('hub.folders.cancelled');
        if (transfer.state === 'done') text = t(`hub.folders.${transfer.op === 'put' ? 'sent' : 'got'}`, { name });
        if (transfer.state === 'failed') text = `${name}: ${why(transfer.why)}`;
        return [element('p', 'hubHint', text)];
      }
      const label = element('p', '', t(`hub.folders.${transfer.op === 'put' ? 'sending' : 'getting'}`, { name }));
      const bar_ = element('progress');
      bar_.max = transfer.total || 1;
      bar_.value = transfer.done;
      bar_.setAttribute('aria-label', label.textContent);
      const parts = [label, bar_];
      if (transfer.left) parts.push(element('small', 'hubHint', t('hub.folders.left', { count: transfer.left })));
      parts.push(button('stop', t('hub.folders.cancel'), () => post('cancel', {})));
      return parts;
    });
  }

  function waiting(loading) {
    if (loading && !timer && !slow) {
      timer = setTimeout(() => {
        timer = 0;
        slow = true;
        render();
      }, SLOW_MS);
    } else if (!loading) {
      clearTimeout(timer);
      timer = 0;
      slow = false;
    }
  }

  function render() {
    if (!device) return;
    const v = visit();
    const other = folder()?.visit?.device !== device.id && folder()?.transfer?.state === 'running';
    const closed = !other && (v ? v.state === 'closed' : refused);
    const connecting = !other && !closed && (!v || v.state === 'opening');
    const share = v?.state === 'open' && !home ? v.shares.find((s) => s.id === v.share) : undefined;
    const may = allowedActions(share?.level);
    const loading = connecting || Boolean(share && v.loading);
    waiting(loading);

    const here = share ? `${share.id}/${v.path}` : '';
    if (here !== place) {
      place = here;
      selected = new Set();
      if (dialog.open) dialog.close();
    }
    const entries = share ? sortEntries(v.entries, getLanguage()) : [];
    selected = new Set(entries.filter((e) => selected.has(e.name)).map((e) => e.name));

    let text = '';
    if (other) text = t('hub.folders.busyOther');
    else if (closed) text = v ? t(v.why === 'unpaired' ? 'hub.folders.unpaired' : 'hub.folders.closed') : '';
    else if (share && v.note) text = why(v.note);
    note.textContent = text;
    note.hidden = !text;

    let mood = '';
    if (loading) mood = slow ? 'searching' : '';
    else if (v?.state === 'open' && !share && !v.shares.length) mood = 'calm';
    else if (share && !entries.length && !v.note) mood = 'calm';
    empty.hidden = !mood;
    if (mood) {
      setGhost(ghost, mood);
      if (loading) words.textContent = t(connecting ? 'hub.folders.connecting' : 'hub.folders.loading');
      else words.textContent = t(share ? 'hub.folders.empty' : 'hub.folders.none');
    }

    bar.hidden = !share;
    bar.setAttribute('aria-label', t('hub.folders.path'));
    rebuild(bar, JSON.stringify([share, share && v.path, t('hub.folders.root')]), () => {
      if (!share) return [];
      const steps = [{ name: t('hub.folders.root'), go: () => { home = true; render(); } },
        { name: shownName(share.name), go: () => open(share.id, '') },
        ...crumbs(v.path).map((c) => ({ name: shownName(c.name), go: () => open(share.id, c.path) }))];
      return steps.map((step, i) => {
        const el = button(`step ${i}`, step.name, step.go, 'filesStep');
        el.dir = 'auto';
        if (i === steps.length - 1) el.setAttribute('aria-current', 'location');
        return el;
      });
    });

    rebuild(tools, JSON.stringify([closed, share?.id, v?.path, may, selected.size, share && v.more, t('hub.folders.upload')]), () => {
      const out = [];
      if (closed) out.push(button('retry', t('hub.folders.retry'), browse));
      if (may.upload) out.push(button('upload', t('hub.folders.upload'), () => upload(v.share, v.path), 'hubButton hubPrimary'));
      if (may.mkdir) {
        out.push(button('mkdir', t('hub.folders.mkdir'), () => askName(t('hub.folders.mkdir'), '',
          (name) => post('mkdir', { share: v.share, path: joinPath(v.path, name) }))));
      }
      if (selected.size) {
        out.push(button('deleteSelected', t('hub.folders.deleteSelected', { count: selected.size }),
          () => askDelete(v.share, v.path, sortEntries(visit().entries).filter((e) => selected.has(e.name)))));
      }
      if (share && v.more) {
        out.push(button('more', t('hub.folders.more'), () => post('list', {
          share: v.share, path: v.path, after: visit().entries.at(-1)?.name ?? '',
        })));
      }
      return out;
    });

    const day = new Intl.DateTimeFormat(getLanguage(), { dateStyle: 'medium' });
    const shares = v?.state === 'open' && !share ? v.shares : [];
    rebuild(list, JSON.stringify([shares, entries, may, [...selected], getLanguage(), t('hub.folders.download')]),
      () => (share ? entries.map((entry) => row(v, entry, may, day)) : shares.map(card)));
    renderMove();
  }

  return {
    update(nextDevice, nextState) {
      if (nextDevice.id !== device?.id) {
        asked = '';
        refused = false;
        picking = null;
        removing = null;
      }
      device = nextDevice;
      state = nextState;
      if (box.parentNode !== root) root.replaceChildren(box);
      const v = folder()?.visit;
      const busy = v?.device !== device.id && folder()?.transfer?.state === 'running';
      if (folder() && asked !== device.id && !busy) {
        asked = device.id;
        if (v?.device !== device.id || v.state === 'closed') browse();
      }
      sendPicked();
      continueRemoving();
      render();
    },
    leave() {
      if (!device) return;
      if (dialog.open) dialog.close();
      box.remove();
      device = null;
      asked = '';
      picking = null;
      removing = null;
      waiting(false);
    },
  };
}
