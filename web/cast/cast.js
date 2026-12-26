// The cast player: it follows the clock of the casting device (icm/docs/nearby-services.md, C9).
// How a receiver that is `diff` ms behind the clock gets right again, having played at `rate`.
export function correction(diff, rate = 1) {
  const off = Math.abs(diff);
  if (off > 1500) return { jump: true, rate: 1 };
  if (off > 300) return { jump: false, rate: diff > 0 ? 1.05 : 0.95 };
  const closing = rate > 1 ? diff > 50 : rate < 1 && diff < -50;
  return { jump: false, rate: closing ? rate : 1 };
}

export function timeText(ms) {
  const s = Math.max(0, Math.floor(ms / 1000));
  const two = (n) => String(n).padStart(2, '0');
  const hours = Math.floor(s / 3600);
  return `${hours ? `${hours}:${two(Math.floor(s / 60) % 60)}` : Math.floor(s / 60)}:${two(s % 60)}`;
}

const KEYS = ['play', 'pause', 'seek', 'volume', 'mute', 'unmute', 'full', 'tap', 'lost', 'ended', 'format', 'title'];
const TEXTS = {
  en: ['Play', 'Pause', 'Seek', 'Volume', 'Mute', 'Unmute', 'Full screen', 'Tap to play', 'Connection lost', 'The cast has ended', 'This device cannot play this kind of file', 'Cast'],
  de: ['Abspielen', 'Pause', 'Spulen', 'Lautstärke', 'Stumm', 'Ton an', 'Vollbild', 'Zum Abspielen tippen', 'Verbindung verloren', 'Die Übertragung ist beendet', 'Dieses Gerät kann diese Art von Datei nicht abspielen', 'Übertragung'],
  es: ['Reproducir', 'Pausa', 'Buscar', 'Volumen', 'Silenciar', 'Activar sonido', 'Pantalla completa', 'Toca para reproducir', 'Conexión perdida', 'La transmisión ha terminado', 'Este dispositivo no puede reproducir este tipo de archivo', 'Transmisión'],
  fr: ['Lire', 'Pause', 'Position', 'Volume', 'Couper le son', 'Rétablir le son', 'Plein écran', 'Toucher pour lire', 'Connexion perdue', 'La diffusion est terminée', 'Cet appareil ne peut pas lire ce type de fichier', 'Diffusion'],
  ja: ['再生', '一時停止', 'シーク', '音量', 'ミュート', 'ミュート解除', '全画面', 'タップして再生', '接続が切れました', 'キャストは終了しました', 'このデバイスはこの種類のファイルを再生できません', 'キャスト'],
  ko: ['재생', '일시중지', '탐색', '음량', '음소거', '음소거 해제', '전체 화면', '탭하여 재생', '연결이 끊어졌습니다', '전송이 끝났습니다', '이 기기는 이 종류의 파일을 재생할 수 없습니다', '전송'],
  pt: ['Reproduzir', 'Pausar', 'Procurar', 'Volume', 'Silenciar', 'Ativar som', 'Tela cheia', 'Toque para reproduzir', 'Conexão perdida', 'A transmissão terminou', 'Este dispositivo não reproduz este tipo de arquivo', 'Transmissão'],
  'zh-Hans': ['播放', '暂停', '进度', '音量', '静音', '取消静音', '全屏', '点按播放', '连接已断开', '投放已结束', '此设备无法播放这类文件', '投放'],
  'zh-Hant': ['播放', '暫停', '進度', '音量', '靜音', '取消靜音', '全螢幕', '點一下播放', '連線已中斷', '投放已結束', '此裝置無法播放這類檔案', '投放'],
};

export function textsFor(language) {
  const tag = String(language || 'en').toLowerCase();
  const chinese = /^zh-(hant|tw|hk|mo)/.test(tag) ? 'zh-Hant' : 'zh-Hans';
  const name = tag.startsWith('zh') ? chinese : tag.slice(0, 2);
  const list = TEXTS[name] || TEXTS.en;
  return Object.fromEntries(KEYS.map((key, i) => [key, list[i]]));
}

// What a page tells the casting device about itself; `hidden` gives a background tab more time.
export function stateBody(at, pos, dur, hidden) {
  return { t: 'state', at, pos, dur, hidden };
}

async function start() {
  // Beside the player where it is served; not there in the source tree, where tests import this file.
  const { setGhost } = await import('./ghost.js');
  const $ = (id) => document.getElementById(id);
  const stage = $('stage'), video = $('video'), picture = $('picture'), card = $('card'), ghost = $('ghost');
  const controls = $('controls'), playButton = $('play'), seek = $('seek'), volume = $('volume'), tap = $('tap');
  const t = textsFor(navigator.language);
  document.documentElement.lang = navigator.language || 'en';

  let clock = null, clockAt = 0, loaded = false, blocked = false, broken = '', over = false;
  let failedSince = 0, hideTimer = 0, hls = null, seeking = false;

  for (const [element, label] of [[seek, t.seek], [volume, t.volume], [$('full'), t.full]]) {
    element.setAttribute('aria-label', label);
  }
  $('full').textContent = '⛶';
  tap.textContent = t.tap;

  const post = (body) => fetch('state', { method: 'POST', body: JSON.stringify(body) }).catch(() => {});
  const image = () => clock && clock.kind === 'image';
  const wanted = () => clock.pos + (clock.playing ? performance.now() - clockAt : 0);
  const command = (what, pos) => {
    if (over) return;
    post({ t: 'cmd', do: what, pos: Math.round(pos || 0) });
  };
  const toggle = () => clock && command(clock.playing ? 'pause' : 'play');
  const jumpBy = (ms) => clock && !clock.live && command('seek', Math.max(0, wanted() + ms));
  const full = () => {
    if (document.fullscreenElement) document.exitFullscreen();
    else (stage.requestFullscreen || (() => video.webkitEnterFullscreen?.())).call(stage);
  };
  const mute = () => { video.muted = !video.muted; show(); };

  function show() {
    const paused = !clock || !clock.playing;
    playButton.textContent = paused ? '▶' : '⏸';
    playButton.setAttribute('aria-label', paused ? t.play : t.pause);
    $('mute').textContent = video.muted ? '🔇' : '🔊';
    $('mute').setAttribute('aria-label', video.muted ? t.unmute : t.mute);
  }

  function wake() {
    stage.classList.remove('idle');
    clearTimeout(hideTimer);
    hideTimer = setTimeout(() => stage.classList.add('idle'), 3000);
  }

  // What is over the picture: nothing while a video or a picture plays.
  function cover() {
    let mood = '', message = '';
    if (over) [mood, message] = ['calm', t.ended];
    else if (failedSince) [mood, message] = ['offline', t.lost];
    else if (broken === 'format') [mood, message] = ['offline', t.format];
    else if (blocked) mood = 'casting';
    else if (!clock || clock.kind === 'audio') mood = 'casting';
    card.hidden = !mood;
    if (mood) setGhost(ghost, mood);
    $('status').textContent = message;
    tap.hidden = !blocked || over || !!failedSince;
    const gone = over || !!failedSince;
    video.hidden = gone || !!image();
    picture.hidden = gone || !image();
    controls.hidden = gone || !clock;
    for (const element of [playButton, seek, $('time'), $('mute'), volume]) element.hidden = !!image();
    if (clock && clock.live) seek.hidden = true;
  }

  function attach() {
    loaded = true;
    broken = '';
    if (image()) {
      picture.src = 'media';
      return;
    }
    const playlist = clock.mime === 'application/vnd.apple.mpegurl';
    if (!playlist || video.canPlayType('application/vnd.apple.mpegurl') !== '') {
      video.src = 'media';
      return;
    }
    const script = document.createElement('script');
    script.src = 'hls.light.min.js';
    script.onload = () => {
      if (!window.Hls || !window.Hls.isSupported()) { broken = 'format'; return; }
      hls?.destroy();
      hls = new window.Hls();
      hls.on(window.Hls.Events.ERROR, (_, data) => {
        if (data.fatal) broken = data.type === window.Hls.ErrorTypes.NETWORK_ERROR ? 'lost' : 'format';
      });
      hls.loadSource('media');
      hls.attachMedia(video);
    };
    script.onerror = () => { loaded = false; script.remove(); };
    document.head.append(script);
  }

  function follow() {
    if (image() || broken || blocked) return;
    const diff = wanted() - video.currentTime * 1000;
    const ready = video.readyState >= 1 && !video.seeking;
    if (!clock.playing) {
      if (!video.paused) video.pause();
      if (ready && !clock.live && Math.abs(diff) > 300) video.currentTime = wanted() / 1000;
      return;
    }
    if (video.ended && clock.dur && wanted() >= clock.dur - 1500) return;
    if (video.paused) {
      video.play().catch((error) => {
        if (error.name === 'NotAllowedError') { blocked = true; cover(); }
      });
    }
    if (clock.live || !ready) return;
    const next = correction(diff, video.playbackRate);
    if (next.jump) video.currentTime = wanted() / 1000;
    video.playbackRate = next.rate;
  }

  function at() {
    if (broken) return broken;
    if (image()) return picture.complete && picture.naturalWidth ? 'playing' : 'loading';
    if (video.ended) return 'ended';
    if (blocked || (clock && !clock.playing)) return 'paused';
    return video.readyState < 3 ? 'loading' : 'playing';
  }

  function report() {
    const dur = Number.isFinite(video.duration) ? Math.round(video.duration * 1000) : 0;
    post(stateBody(at(), Math.round(video.currentTime * 1000), dur, document.hidden));
  }

  function finish() {
    over = true;
    hls?.destroy();
    video.removeAttribute('src');
    video.load();
    picture.removeAttribute('src');
  }

  async function poll() {
    try {
      const sent = performance.now();
      const answer = await fetch('clock', { cache: 'no-store', signal: AbortSignal.timeout(3000) });
      if (!answer.ok) throw new Error(String(answer.status));
      clock = await answer.json();
      clockAt = (sent + performance.now()) / 2;
      if (failedSince || broken === 'lost') loaded = false;
      failedSince = 0;
      if (clock.stop) {
        finish();
      } else {
        if (!loaded) attach();
        const name = clock.title || t.title;
        $('title').textContent = name;
        picture.alt = name;
        document.title = `${name} — GhostDesk`;
        if (!seeking) {
          seek.max = String(clock.dur || 0);
          seek.value = String(clock.pos);
        }
        $('time').textContent = clock.live ? '' : clock.dur ? `${timeText(clock.pos)} / ${timeText(clock.dur)}` : timeText(clock.pos);
        follow();
        report();
      }
    } catch {
      failedSince ||= performance.now();
      video.pause();
    }
    show();
    cover();
    // Lost: tries for 30 s, then stays offline.
    if (!over && !(failedSince && performance.now() - failedSince > 30000)) setTimeout(poll, 1000);
  }

  tap.addEventListener('click', () => {
    blocked = false;
    video.play().catch(() => { blocked = true; cover(); });
    cover();
  });
  playButton.addEventListener('click', toggle);
  $('mute').addEventListener('click', mute);
  $('full').addEventListener('click', full);
  video.addEventListener('click', toggle);
  video.addEventListener('error', () => {
    if (over || !video.getAttribute('src')) return;
    broken = video.error?.code === 2 ? 'lost' : 'format';
  });
  picture.addEventListener('error', () => { if (!over && picture.getAttribute('src')) broken = 'format'; });
  seek.addEventListener('input', () => { seeking = true; });
  seek.addEventListener('change', () => { seeking = false; command('seek', Number(seek.value)); });
  volume.addEventListener('input', () => { video.volume = Number(volume.value) / 100; video.muted = false; show(); });
  for (const type of ['pointermove', 'pointerdown', 'focusin', 'keydown']) document.addEventListener(type, wake);
  document.addEventListener('keydown', (event) => {
    if (event.ctrlKey || event.altKey || event.metaKey) return;
    const onControl = event.target instanceof HTMLInputElement || event.target instanceof HTMLButtonElement;
    const key = event.key.toLowerCase();
    if (key === 'f') full();
    else if (key === 'm') mute();
    else if (onControl) return;
    else if (key === ' ') toggle();
    else if (key === 'arrowleft') jumpBy(-10000);
    else if (key === 'arrowright') jumpBy(10000);
    else if (key === 'arrowup' || key === 'arrowdown') {
      video.volume = Math.min(1, Math.max(0, video.volume + (key === 'arrowup' ? 0.05 : -0.05)));
      volume.value = String(Math.round(video.volume * 100));
    } else return;
    event.preventDefault();
  });
  // At once: a hidden tab's next poll may be a minute away.
  document.addEventListener('visibilitychange', () => { if (clock && !over) report(); });
  window.addEventListener('pagehide', (event) => {
    if (event.persisted === false) navigator.sendBeacon('state', JSON.stringify({ t: 'bye' }));
  });

  wake();
  show();
  cover();
  poll();
}

if (typeof document !== 'undefined') start();
