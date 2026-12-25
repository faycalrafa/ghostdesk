// The GhostDesk ghost: inline SVG for each mood, animated by ghost.css.
// Geometry follows drawing.md of the mascot pack (icm/_rules/14-mascot.md). Each drawing's own
// attributes are its still frame, which is what reduced motion shows.

export const GHOST_MOODS = [
  'calm', 'read', 'happy', 'sleep', 'boo', 'umbrella', 'poof', 'pop', 'held',
  'peek_keyboard', 'thinking', 'working', 'listening', 'searching', 'offline', 'talking', 'casting',
];

const INK = '#0F1626';
const SKY = '#38BDF8';
const PAPER = '#F4F4F5';

const TRAITS = {
  read: { glasses: true },
  happy: { eyes: 'happy', arms: [20, -20], cheeks: true },
  held: { eyes: 'happy', arms: [20, -20], cheeks: true },
  sleep: { eyes: 'closed', extra: zzz },
  boo: { mouth: 'o', arms: [60, -60], still: around(32, 38.4, 'rotate(3) scale(1.6)') },
  umbrella: { eyes: 'happy', arms: [0, -70], above: umbrella },
  peek_keyboard: { peek: true },
  thinking: { back: () => ring('spin', 'stroke-dasharray="30.6 69.4"') },
  working: { back: () => ring('fill', 'stroke-dasharray="100 100" stroke-dashoffset="35" transform="rotate(-90 32 32)"') },
  listening: { back: halo },
  searching: { back: radar },
  offline: { eyes: 'half', mouth: 'flat', dim: 0.55, amp: 0.5 },
  talking: { mouth: 'talk', back: voice },
  casting: { eyes: 'happy', extra: screen },
};

function around(x, y, what) {
  return `translate(${x} ${y}) ${what} translate(${-x} ${-y})`;
}

const num = (value) => String(Math.round(value * 100) / 100);

// Body outline with its three-scallop hem at time t (seconds).
function body(t, amp) {
  const y = (x, base) => num(base + Math.sin(t * 4.2 + x * 0.2) * amp);
  return `M32 5C18.75 5 8 15.75 8 29L8 ${y(8, 54.2)}C8 ${y(8, 57.05)} 11.12 ${y(11, 58.8)} 13.55 ${y(13.5, 57.32)}`
    + `L19.1 ${y(19, 53.92)}C20.88 ${y(21, 52.83)} 23.12 ${y(23, 52.83)} 24.9 ${y(25, 53.92)}`
    + `L29.1 ${y(29, 56.5)}C30.88 ${y(31, 57.59)} 33.12 ${y(33, 57.59)} 34.9 ${y(35, 56.5)}`
    + `L39.1 ${y(39, 53.92)}C40.88 ${y(41, 52.83)} 43.12 ${y(43, 52.83)} 44.9 ${y(45, 53.92)}`
    + `L50.45 ${y(50.5, 57.32)}C52.88 ${y(53, 58.8)} 56 ${y(56, 57.05)} 56 ${y(56, 54.2)}`
    + 'L56 29C56 15.75 45.25 5 32 5Z';
}

function gradient(id, [x1, y1, x2, y2], stops) {
  const inner = stops.map(([offset, color]) => `<stop offset="${offset}" stop-color="${color}"/>`).join('');
  return `<linearGradient id="${id}" gradientUnits="userSpaceOnUse" x1="${x1}" y1="${y1}" x2="${x2}" y2="${y2}">${inner}</linearGradient>`;
}

function arm(side, degrees) {
  const [x, pivot, fill] = side === 'L' ? [1.5, 11.5, '#1E8FD0'] : [52.5, 52.5, '#2563EB'];
  return `<g class="gdgArm${side}" transform="rotate(${degrees} ${pivot} 36)">`
    + `<ellipse cx="${x + 5}" cy="36" rx="5" ry="3.6" fill="${fill}"/></g>`;
}

function eyes(kind) {
  const line = `fill="none" stroke="${INK}" stroke-linecap="round"`;
  if (kind === 'happy') return `<path d="M17.5 33C19 28 26 28 27.5 33M36.5 33C38 28 45 28 46.5 33" ${line} stroke-width="3"/>`;
  if (kind === 'closed') return `<path d="M17.5 32C20 35 25 35 27.5 32M36.5 32C39 35 44 35 46.5 32" ${line} stroke-width="2.6"/>`;
  if (kind === 'half') {
    return [17, 36].map((x) => `<path d="M${x} 31H${x + 11}V33C${x + 11} 40.33 ${x} 40.33 ${x} 33Z" fill="${INK}"/>`).join('')
      + [22.5, 41.5].map((x) => `<circle cx="${x}" cy="34" r="1.8" fill="#FFFFFF"/>`).join('');
  }
  const whites = [17, 36].map((x) => `<rect x="${x}" y="23.5" width="11" height="15" rx="5.5" fill="${INK}"/>`).join('');
  const pupils = [22.5, 41.5].map((x) => `<circle cx="${x}" cy="31" r="2.3" fill="#FFFFFF"/>`).join('');
  return `<g class="gdgBlink">${whites}<g class="gdgGaze">${pupils}</g></g>`;
}

function mouth(kind) {
  if (kind === 'o') return `<ellipse cx="32" cy="45" rx="4.6" ry="5.6" fill="${INK}"/>`;
  if (kind === 'flat') return `<path d="M30 43H34" stroke="${INK}" stroke-width="2" stroke-linecap="round"/>`;
  if (kind === 'talk') return `<ellipse class="gdgTalk" cx="32" cy="43.5" rx="3.4" ry="2.5" fill="${INK}"/>`;
  return `<path d="M29.5 41.5C30.5 43.6 33.5 43.6 34.5 41.5" fill="none" stroke="${INK}" stroke-width="2" stroke-linecap="round"/>`;
}

function glasses() {
  const lens = [22.5, 41.5].map((x) => `<circle cx="${x}" cy="31" r="9" fill="#FFFFFF" fill-opacity=".12" stroke="${PAPER}" stroke-width="1.8"/>`);
  return `${lens.join('')}<path d="M31 30.5C31.6 29.6 32.4 29.6 33 30.5" fill="none" stroke="${PAPER}" stroke-width="1.8" stroke-linecap="round"/>`;
}

function ring(motion, dash, id) {
  const circle = 'cx="32" cy="32" r="36" fill="none"';
  return `<circle ${circle} stroke="${SKY}" stroke-width="2.6" opacity=".16"/>`
    + `<g class="${motion === 'spin' ? 'gdgSpin' : ''}"><circle class="${motion === 'fill' ? 'gdgFill' : ''}" ${circle} `
    + `stroke="url(#RING)" stroke-width="2.8" stroke-linecap="round" pathLength="100" ${dash}/></g>`;
}

function halo() {
  return `<circle class="gdgHalo" cx="32" cy="32" r="36" fill="none" stroke="${SKY}" stroke-width="2.2" opacity=".22"/>`
    + '<circle class="gdgGlow" cx="32" cy="32" r="33" fill="none" stroke="#93C5FD" stroke-width="1.4" opacity=".26"/>';
}

function radar() {
  return [5, 9, 13].map((r, i) => {
    const [dx, dy] = [r * 0.77, r * 0.64];
    return `<path class="gdgPing gdgLate${i}" d="M${num(32 - dx)} ${num(2 - dy)}A${r} ${r} 0 0 1 ${num(32 + dx)} ${num(2 - dy)}" `
      + `fill="none" stroke="${SKY}" stroke-width="2" stroke-linecap="round"/>`;
  }).join('');
}

function voice() {
  return [[60, 6], [65, 10]].map(([x, h], i) => `<path class="gdgSay gdgLate${i}" d="M${x} ${36 - h}Q${x + 5} 36 ${x} ${36 + h}" `
    + `fill="none" stroke="${SKY}" stroke-width="2" stroke-linecap="round"/>`).join('');
}

function umbrella() {
  return '<g class="gdgOpen"><path d="M36 -20V8" stroke="#E4E4E7" stroke-width="2" stroke-linecap="round"/>'
    + '<path d="M4 -8C6 -25 22 -31 36 -31C50 -31 66 -25 68 -8C63 -12 57 -12 52 -8C47 -12 41 -12 36 -8'
    + `C31 -12 25 -12 20 -8C15 -12 9 -12 4 -8Z" fill="${PAPER}"/>`
    + '<path d="M20 -8C22 -20 28 -28 36 -31C44 -28 50 -20 52 -8" fill="none" stroke="#111113" stroke-width="1.2" opacity=".25"/></g>';
}

function zzz() {
  return [[50, 8, 11], [58, -2, 9]].map(([x, y, size], i) => `<text class="gdgZ gdgLate${i}" x="${x}" y="${y}" `
    + `font-family="monospace" font-weight="700" font-size="${size}" fill="#E4E4E7">z</text>`).join('');
}

function screen() {
  return `<rect x="19" y="45" width="26" height="14" rx="2" fill="${INK}" stroke="${PAPER}" stroke-width="1.6"/>`
    + `<g class="gdgCast" transform="${around(21, 0, 'scale(.5 1)')}"><rect x="21" y="47" width="22" height="10" fill="#7DD3FC"/></g>`;
}

function puffs() {
  return [0, 1, 2, 3, 4, 5].map((i) => {
    const angle = (i * Math.PI) / 3;
    return `<g class="gdgPuff gdgPuff${i}"><circle cx="${num(32 + Math.cos(angle) * 25.5)}" cy="${num(32 + Math.sin(angle) * 25.5)}" `
      + 'r="1.6" fill="#93C5FD"/></g>';
  }).join('');
}

let drawn = 0;

export function ghostSvg(mood) {
  const name = GHOST_MOODS.includes(mood) ? mood : 'calm';
  const traits = TRAITS[name] || {};
  const id = `gdg${++drawn}`;
  const open = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 64 64" focusable="false">';
  if (name === 'poof') return `${open}${puffs()}</svg>`;

  let defs = gradient(`${id}-main`, [8, 6, 54, 58], [[0, SKY], [0.55, '#0284C7'], [1, '#1D4ED8']])
    + gradient(`${id}-facet`, [20, 6, 56, 48], [[0, '#7DD3FC'], [1, '#2563EB']])
    + `<clipPath id="${id}-body"><path class="gdgHem" d="${body(0, traits.amp ?? 1.5)}"/></clipPath>`;
  let back = traits.back ? traits.back() : '';
  if (back.includes('url(#RING)')) {
    defs += gradient(`${id}-ring`, [-4, -4, 68, 68], [[0, SKY], [0.5, '#1D4ED8'], [1, '#7DD3FC']]);
    back = back.replace('RING', `${id}-ring`);
  }

  const [left, right] = traits.arms || [0, 0];
  let torso = arm('L', left) + arm('R', right)
    + `<g clip-path="url(#${id}-body)"><rect width="64" height="64" fill="url(#${id}-main)"/>`
    + `<path d="M12 0H64V52Z" fill="url(#${id}-facet)" opacity=".58"/><path d="M0 34L40 64H0Z" fill="#1E3A8A" opacity=".34"/></g>`;
  if (traits.dim) torso = `<g opacity="${traits.dim}">${torso}</g>`;

  let art = (traits.above ? traits.above() : '') + torso;
  if (traits.cheeks) {
    art += '<path d="M12.4 41a3.6 2 0 1 0 7.2 0a3.6 2 0 1 0-7.2 0M44.4 41a3.6 2 0 1 0 7.2 0a3.6 2 0 1 0-7.2 0" fill="#F9A8D4"/>';
  }
  art += eyes(traits.eyes) + (traits.glasses ? glasses() : '') + mouth(traits.mouth) + (traits.extra ? traits.extra() : '');
  art = `<g class="gdgBody"${traits.still ? ` transform="${traits.still}"` : ''}>${art}</g>`;
  if (traits.peek) {
    defs += `<clipPath id="${id}-edge"><rect width="64" height="54"/></clipPath>`;
    art = `<g clip-path="url(#${id}-edge)"><g class="gdgPeek" transform="translate(0 14)">${art}</g></g>`
      + '<path d="M4 55H60" stroke="#93C5FD" stroke-width="2" stroke-linecap="round"/>';
  }
  return `${open}<defs>${defs}</defs>${back}${art}</svg>`;
}

export function setGhost(element, mood) {
  if (!element) return;
  const name = GHOST_MOODS.includes(mood) ? mood : 'calm';
  if (element.getAttribute('data-mood') === name) return;
  element.setAttribute('data-mood', name);
  element.setAttribute('aria-hidden', 'true');
  element.innerHTML = ghostSvg(name);
}
