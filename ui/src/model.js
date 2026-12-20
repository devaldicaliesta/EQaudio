import { curve, logSpace, loudnessChange } from './dsp.js';

export const TONES = [
  { id: 'deep', from: 20, to: 80, filter: { type: 'LS', f: 70, q: 0.7 } },
  { id: 'warm', from: 80, to: 420, filter: { type: 'PK', f: 190, q: 0.7 } },
  { id: 'voice', from: 420, to: 3200, filter: { type: 'PK', f: 1700, q: 0.7 } },
  { id: 'detail', from: 3200, to: 8000, filter: { type: 'PK', f: 5200, q: 1.1 } },
  { id: 'air', from: 8000, to: 20000, filter: { type: 'HS', f: 11000, q: 0.7 } },
];

export const TYPES = ['PK', 'LS', 'HS', 'LP', 'HP', 'NO', 'BP'];
export const GAINLESS = new Set(['LP', 'HP', 'NO', 'BP', 'AP']);
export const LIMITS = { gain: 18, tone: 9, points: 40, minQ: 0.1, maxQ: 20 };

const GRID = logSpace(480);
const FILE_TYPES = { PK: 'PK', LS: 'LSC', HS: 'HSC', LP: 'LPQ', HP: 'HPQ', NO: 'NO', BP: 'BP', AP: 'AP' };

export const clamp = (value, low, high) => Math.min(Math.max(value, low), high);
export const round = (value, digits) => Number(value.toFixed(digits));

export function emptyProfile() {
  return {
    tone: { deep: 0, warm: 0, voice: 0, detail: 0, air: 0 },
    points: [],
    graphic: null,
    headroom: 'auto',
    crossfeed: 0,
    limiter: true,
    balance: 0,
    precise: true,
  };
}

export function cleanProfile(input) {
  const base = emptyProfile();
  const source = input && typeof input === 'object' ? input : {};
  const number = (value, fallback) => (Number.isFinite(Number(value)) && value !== null && value !== '' ? Number(value) : fallback);
  for (const { id } of TONES) base.tone[id] = round(clamp(number(source.tone?.[id], 0), -LIMITS.tone, LIMITS.tone), 1);
  base.points = (Array.isArray(source.points) ? source.points : [])
    .filter((p) => p && (TYPES.includes(p.type) || p.type === 'AP') && Number.isFinite(Number(p.f)))
    .slice(0, LIMITS.points)
    .map((p) => ({
      type: p.type,
      f: round(clamp(Number(p.f), 10, 22000), 1),
      g: GAINLESS.has(p.type) ? 0 : round(clamp(number(p.g, 0), -LIMITS.gain, LIMITS.gain), 2),
      q: round(clamp(number(p.q, 1), LIMITS.minQ, LIMITS.maxQ), 3),
      ch: p.ch === 'L' || p.ch === 'R' ? p.ch : 'LR',
    }));
  if (Array.isArray(source.graphic) && source.graphic.length) {
    base.graphic = source.graphic
      .filter((p) => Array.isArray(p) && Number.isFinite(p[0]) && Number.isFinite(p[1]) && p[0] > 0)
      .slice(0, 512)
      .sort((a, b) => a[0] - b[0]);
    if (!base.graphic.length) base.graphic = null;
  }
  base.headroom = source.headroom === 'auto' || source.headroom === undefined ? 'auto' : round(clamp(number(source.headroom, 0), -30, 6), 1);
  base.crossfeed = Math.round(clamp(number(source.crossfeed, 0), 0, 100));
  base.limiter = source.limiter !== false;
  base.balance = Math.round(clamp(number(source.balance, 0), -100, 100));
  base.precise = source.precise !== false;
  return base;
}

export function toneFilters(profile) {
  return TONES.filter(({ id }) => profile.tone[id] !== 0).map(({ id, filter }) => ({ ...filter, g: profile.tone[id], ch: 'LR' }));
}

export function responses(profile, frequencies = GRID, rate = 48000) {
  const shared = [...toneFilters(profile), ...profile.points.filter((p) => p.ch === 'LR')];
  const both = curve(shared, profile.graphic, frequencies, rate, profile.precise);
  const side = (channel) => {
    const own = profile.points.filter((p) => p.ch === channel);
    if (!own.length) return both;
    const extra = curve(own, null, frequencies, rate, profile.precise);
    return both.map((value, i) => value + extra[i]);
  };
  return { left: side('L'), right: side('R') };
}

export function analyse(profile, rate = 48000) {
  const { left, right } = responses(profile, GRID, rate);
  let peak = 0;
  for (let i = 0; i < GRID.length; i++) peak = Math.max(peak, left[i], right[i]);
  const automatic = peak > 0.04 ? -Math.ceil(peak * 10 + 0.5) / 10 : 0;
  const preamp = profile.headroom === 'auto' ? automatic : profile.headroom;
  const mean = left.map((value, i) => (value + right[i]) / 2 + preamp);
  return { peak, preamp, loudness: loudnessChange(mean, GRID), clips: peak + preamp > 0.05 };
}

const number = (value, digits) => String(round(value, digits));

function filterLine(point, index) {
  const gain = GAINLESS.has(point.type) ? '' : ` Gain ${number(point.g, 2)} dB`;
  return `Filter ${index}: ON ${FILE_TYPES[point.type]} Fc ${number(point.f, 1)} Hz${gain} Q ${number(point.q, 3)}`;
}

export function toEngineText(profile, { on = true, compare = false, rate = 48000 } = {}) {
  if (!on) return '';
  const { preamp, loudness } = analyse(profile, rate);
  if (compare) return `Preamp: ${number(Math.min(loudness, 0), 2)} dB\n`;
  const lines = [];
  if (profile.precise) lines.push('Precision: Matched');
  if (preamp !== 0) lines.push(`Preamp: ${number(preamp, 2)} dB`);
  let index = 1;
  for (const filter of toneFilters(profile)) lines.push(filterLine(filter, index++));
  for (const point of profile.points.filter((p) => p.ch === 'LR')) lines.push(filterLine(point, index++));
  if (profile.graphic) lines.push(`GraphicEQ: ${profile.graphic.map(([f, g]) => `${number(f, 2)} ${number(g, 2)}`).join('; ')}`);
  for (const channel of ['L', 'R']) {
    const own = profile.points.filter((p) => p.ch === channel);
    const quieter = channel === 'L' ? Math.max(profile.balance, 0) : Math.max(-profile.balance, 0);
    if (!own.length && !quieter) continue;
    lines.push(`Channel: ${channel}`);
    if (quieter) lines.push(`Preamp: ${number(quieter >= 100 ? -100 : 20 * Math.log10(1 - quieter / 100), 2)} dB`);
    for (const point of own) lines.push(filterLine(point, index++));
  }
  if (lines.some((line) => line.startsWith('Channel:'))) lines.push('Channel: all');
  if (profile.crossfeed) lines.push(`Crossfeed: ${profile.crossfeed} %`);
  if (profile.limiter) lines.push('Limiter: ON');
  return `${lines.join('\n')}\n`;
}

export function toExportText(profile) {
  return toEngineText({ ...profile, precise: false })
    .split('\n')
    .filter((line) => !/^(Precision|Crossfeed|Limiter):/.test(line))
    .join('\n');
}

export function isFlat(profile) {
  return toneFilters(profile).length === 0 && profile.points.every((p) => p.g === 0 && !GAINLESS.has(p.type)) && !profile.graphic;
}

export const sameSound = (a, b) => JSON.stringify(a) === JSON.stringify(b);

export function hashText(text) {
  let hash = 1469598103934665603n;
  for (const byte of new TextEncoder().encode(text)) {
    hash ^= BigInt(byte);
    hash = (hash * 1099511628211n) & 0xffffffffffffffffn;
  }
  return hash.toString();
}
