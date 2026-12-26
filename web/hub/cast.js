// The "Cast" tab and the bar at the bottom of the hub. The host reads the file or the link and serves
// it: this page only says what to do. Names and titles are set with textContent only.

import { t } from '../i18n.js';
import { shownName } from './hub-model.js';
import { castChoices, castState, castWhyKey, timeText } from './cast-model.js';

const MOST = 5;
const STATES = ['opening', 'waiting', 'loading', 'playing', 'paused', 'ended', 'lost'];

function element(tag, className, text) {
  const el = document.createElement(tag);
  if (className) el.className = className;
  if (text !== undefined) el.textContent = text;
  return el;
}

// Written only when it changes, so that a live region says it once.
function write(el, text) {
  if (el.textContent !== text) el.textContent = text;
}

function button(className, onClick) {
  const el = element('button', className);
  el.type = 'button';
  el.addEventListener('click', onClick);
  return el;
}

// `api` is { post(path, body), say(text) }.
function poster(api, failed) {
  return (name, body) => {
    api.say('');
    return api.post(`cast/${name}`, body).catch((error) => {
      const words = error.message === 'unavailable' ? t('hub.folders.noDialog') : error.message;
      api.say(words || t('hub.failed'));
      failed?.();
      return null;
    });
  };
}

// Returns { update(device, state), leave() }.
export function mountCast(root, api, device) {
  let current = device;
  let state = null;
  let service = null;
  let at = 0; // when the service state arrived, to move the time on
  let timer = 0;
  let picking = 0; // the number of the file dialog this page waits for
  let seeking = false;
  const chosen = new Set([device.id]);
  const post = poster(api, () => render());

  const box = element('div', 'cast');
  const problem = element('p', 'castProblem');
  problem.setAttribute('role', 'status');

  const form = element('div', 'castPart');
  const choose = button('hubButton', async () => {
    const answer = await post('pick', {});
    if (answer) picking = answer.n;
    render();
  });
  const linkLabel = element('label', 'castField');
  const linkText = element('span');
  const link = element('input', 'filesInput');
  link.type = 'text';
  link.dir = 'ltr';
  link.autocomplete = 'off';
  link.spellcheck = false;
  linkLabel.append(linkText, link);
  const set = element('fieldset', 'filesSet');
  const legend = element('legend');
  const switches = element('div');
  const full = element('p', 'filesNobody');
  full.setAttribute('role', 'status');
  set.append(legend, switches, full);
  const cast = button('hubButton hubPrimary', () => {
    const ids = castChoices(state?.devices).map((d) => d.id).filter((id) => chosen.has(id));
    post('start', { devices: ids, what: link.value.trim() });
  });
  link.addEventListener('input', () => render());
  form.append(choose, linkLabel, set, cast);

  const playing = element('div', 'castPart');
  const title = element('h3');
  title.dir = 'auto';
  const times = element('p', 'hubHint');
  const range = element('input', 'avVolume');
  range.type = 'range';
  range.min = 0;
  range.addEventListener('input', () => { seeking = true; });
  range.addEventListener('change', () => {
    seeking = false;
    post('cmd', { do: 'seek', pos: Number(range.value) });
  });
  const row = element('div', 'avRow');
  const back = button('hubButton', () => post('cmd', { do: 'seek', pos: Math.max(0, now() - 10000) }));
  const toggle = button('hubButton hubPrimary', () => post('cmd', { do: castState(service).playing ? 'pause' : 'play' }));
  const forward = button('hubButton', () => post('cmd', { do: 'seek', pos: now() + 10000 }));
  row.append(back, toggle, forward);
  const receivers = element('ul', 'castList');
  const add = button('hubButton', () => post('add', { device: current.id }));
  const stop = button('hubButton', () => post('stop', {}));
  playing.append(title, times, range, row, receivers, add, stop);

  const here = element('ul', 'castList');
  box.append(problem, form, playing, here);
  root.replaceChildren(box);

  // Where the cast is now; the host says it only when something changes.
  function now() {
    const shown = castState(service);
    const pos = shown.pos + (shown.playing ? performance.now() - at : 0);
    return Math.round(shown.dur > 0 ? Math.min(pos, shown.dur) : pos);
  }

  function clock() {
    const { dur, live } = castState(service);
    const pos = now();
    write(times, live || !dur ? timeText(pos) : `${timeText(pos)} / ${timeText(dur)}`);
    if (!seeking) range.value = pos;
    range.setAttribute('aria-valuetext', timeText(pos));
  }

  // Rebuilds a list only when what it shows has changed, and keeps the keyboard where it was.
  function rebuild(list, signature, build) {
    if (list.dataset.shown === signature) return;
    list.dataset.shown = signature;
    const key = list.contains(document.activeElement) ? document.activeElement.dataset.key : '';
    list.replaceChildren(...build());
    if (key) list.querySelector(`[data-key="${CSS.escape(key)}"]`)?.focus();
  }

  function deviceSwitch(d) {
    const label = element('label', 'hubSwitch');
    const input = element('input');
    input.type = 'checkbox';
    input.role = 'switch';
    input.checked = chosen.has(d.id);
    input.dataset.key = d.id;
    input.addEventListener('change', () => {
      const on = castChoices(state?.devices).filter((c) => chosen.has(c.id)).length;
      full.dataset.full = '';
      if (input.checked && on >= MOST) {
        input.checked = false;
        full.dataset.full = 'yes';
      } else if (input.checked) chosen.add(d.id);
      else chosen.delete(d.id);
      render();
    });
    const name = element('span', '', shownName(d.name));
    name.dir = 'auto';
    label.append(input, name);
    return label;
  }

  function receiver(r) {
    const item = element('li', 'filesRow');
    const words = element('span', 'filesName', shownName(r.name));
    words.dir = 'auto';
    const about = [STATES.includes(r.state) ? t(`hub.cast.state.${r.state}`) : '', r.error].filter(Boolean);
    words.append(element('small', 'filesAbout', about.join(' · ')));
    item.append(words);
    if (r.state !== 'closed') {
      const remove = button('hubButton', () => post('drop', { device: r.id }));
      remove.textContent = t('hub.cast.remove');
      remove.dataset.key = r.id;
      item.append(remove);
    }
    return item;
  }

  function shownHere(entry) {
    const item = element('li', 'filesRow');
    const words = element('span', 'filesName', shownName(entry.name));
    words.dir = 'auto';
    words.append(element('small', 'filesAbout', `${t('hub.cast.here')} · ${entry.title}`));
    const end = button('hubButton', () => post('stop', { channel: entry.channel }));
    end.textContent = t('hub.cast.stop');
    end.dataset.key = entry.channel;
    item.append(words, end);
    return item;
  }

  function render() {
    if (!state?.services?.cast) return;
    const shown = castState(service);
    const busy = shown.phase === 'opening' || shown.phase === 'casting';
    const choices = castChoices(state.devices);
    const why = castWhyKey(service.why);
    write(problem, shown.phase === 'failed' ? service.error || (why && t(why)) || t('hub.failed') : '');
    form.hidden = busy;
    playing.hidden = !busy;

    write(choose, t('hub.cast.choose'));
    write(linkText, t('hub.cast.link'));
    write(legend, t('hub.cast.devices'));
    write(cast, t('hub.cast.cast'));
    const count = choices.filter((d) => chosen.has(d.id)).length;
    write(full, full.dataset.full ? t('hub.cast.why.full') : '');
    cast.disabled = !link.value.trim() || !count;
    rebuild(switches, JSON.stringify(choices.map((d) => [d.id, d.name, chosen.has(d.id)])),
      () => choices.map(deviceSwitch));

    write(title, shown.title);
    const casting = shown.phase === 'casting';
    times.hidden = row.hidden = !casting;
    range.hidden = !casting || shown.live || !shown.dur;
    back.hidden = forward.hidden = shown.live;
    range.max = shown.dur;
    range.setAttribute('aria-label', t('hub.cast.seek'));
    write(back, t('hub.cast.back10'));
    write(forward, t('hub.cast.forward10'));
    write(toggle, t(shown.playing ? 'hub.cast.pause' : 'hub.cast.play'));
    write(stop, t('hub.cast.stop'));
    write(add, t('hub.cast.add'));
    add.hidden = !casting || !choices.some((d) => d.id === current.id)
      || shown.receivers.some((r) => r.id === current.id && r.state !== 'closed');
    rebuild(receivers, JSON.stringify([busy ? shown.receivers : [], t('hub.cast.remove')]),
      () => (busy ? shown.receivers : []).map(receiver));
    rebuild(here, JSON.stringify([shown.here, t('hub.cast.here')]), () => shown.here.map(shownHere));
    if (casting) clock();
    if (casting && shown.playing && !timer) timer = setInterval(clock, 500);
    if (!(casting && shown.playing)) stopTimer();
  }

  function stopTimer() {
    clearInterval(timer);
    timer = 0;
  }

  return {
    update(next, nextState) {
      // The panel is shared by the tabs and the devices.
      if (box.parentNode !== root) root.replaceChildren(box);
      if (next.id !== current.id) {
        chosen.clear();
        chosen.add(next.id);
        full.dataset.full = '';
      }
      current = next;
      state = nextState;
      if (state?.services?.cast !== service) {
        service = state?.services?.cast;
        at = performance.now();
      }
      const pick = service?.pick;
      if (picking && pick?.n === picking && pick.state !== 'open') {
        if (pick.state === 'done') link.value = pick.path ?? '';
        picking = 0;
      }
      render();
    },
    leave() {
      stopTimer();
      box.remove();
    },
  };
}

// The cast that runs, from anywhere in the hub. Returns { update(state) }.
export function mountCastBar(root, api) {
  const post = poster(api);
  let playing = false;
  const title = element('span', 'castBarTitle');
  title.dir = 'auto';
  const toggle = button('hubButton hubPrimary', () => post('cmd', { do: playing ? 'pause' : 'play' }));
  const stop = button('hubButton', () => post('stop', {}));
  root.replaceChildren(title, toggle, stop);

  return {
    update(state) {
      const cast = castState(state?.services?.cast);
      root.hidden = cast.phase !== 'casting';
      if (root.hidden) return;
      playing = cast.playing;
      root.setAttribute('aria-label', t('hub.cast.title'));
      write(title, cast.title);
      write(toggle, t(playing ? 'hub.cast.pause' : 'hub.cast.play'));
      write(stop, t('hub.cast.stop'));
    },
  };
}
