import { cleanProfile, emptyProfile, GAINLESS } from './model.js';

const TYPES = {
  PK: ['PK', 1],
  PEQ: ['PK', 1],
  MODAL: ['PK', 1],
  LS: ['LS', null],
  LSC: ['LS', null],
  HS: ['HS', null],
  HSC: ['HS', null],
  LP: ['LP', Math.SQRT1_2],
  LPQ: ['LP', Math.SQRT1_2],
  HP: ['HP', Math.SQRT1_2],
  HPQ: ['HP', Math.SQRT1_2],
  NO: ['NO', 30],
  BP: ['BP', Math.SQRT1_2],
  AP: ['AP', Math.SQRT1_2],
};

const NUMBER = '([+-]?\\d+(?:[.,]\\d+)?)';
const toNumber = (text) => Number(text.replace(',', '.'));

function shelfQ(gain, slope) {
  const a = 10 ** (gain / 40);
  return 1 / Math.sqrt((a + 1 / a) * (1 / slope - 1) + 2);
}

function parseFilter(value, channel) {
  const match = value.match(/^ON\s+([A-Z]+)(?:\s+(\d+(?:\.\d+)?)\s*dB)?\b/i);
  if (!match) return null;
  const kind = match[1].toUpperCase();
  const entry = TYPES[kind];
  if (!entry) return null;
  const frequency = value.match(new RegExp(`\\bFc\\s+${NUMBER}\\s*(k?)`, 'i'));
  if (!frequency) return null;
  const gain = value.match(new RegExp(`\\bGain\\s+${NUMBER}`, 'i'));
  const q = value.match(new RegExp(`\\bQ\\s+${NUMBER}`, 'i'));
  const width = value.match(new RegExp(`\\bBW\\s+Oct\\s+${NUMBER}`, 'i'));
  const [type, defaultQ] = entry;
  const point = { type, f: toNumber(frequency[1]) * (frequency[2] ? 1000 : 1), g: gain && !GAINLESS.has(type) ? toNumber(gain[1]) : 0, q: defaultQ, ch: channel };
  if (q) {
    point.q = toNumber(q[1]);
  } else if (width && toNumber(width[1]) > 0) {
    const power = 2 ** toNumber(width[1]);
    point.q = Math.sqrt(power) / (power - 1);
  } else if (type === 'LS' || type === 'HS') {
    const slope = match[2] ? Number(match[2]) / 12 : 0.9;
    point.q = shelfQ(point.g, slope);
    if (kind === 'LS' || kind === 'HS') {
      const shift = 10 ** (Math.abs(point.g) / 80 / slope);
      point.f = kind === 'LS' ? point.f * shift : point.f / shift;
    }
  }
  return point.f > 0 && point.q > 0 ? point : null;
}

function parseChannel(value) {
  const names = value.toUpperCase().split(/\s+/).filter(Boolean);
  if (names.includes('ALL')) return 'LR';
  const left = names.includes('L') || names.includes('1');
  const right = names.includes('R') || names.includes('2');
  if (left && right) return 'LR';
  return left ? 'L' : right ? 'R' : null;
}

export function parseEqText(text) {
  const profile = emptyProfile();
  profile.precise = false;
  let channel = 'LR';
  let preamp = null;
  const side = { L: 0, R: 0 };
  let skipped = 0;
  let found = 0;
  for (const raw of text.replace(/^\uFEFF/, '').split(/\r?\n/)) {
    const line = raw.trim();
    if (!line || line.startsWith('#')) continue;
    const at = line.indexOf(':');
    if (at < 0) continue;
    const key = line.slice(0, at).trim().toLowerCase();
    const value = line.slice(at + 1).trim();
    if (key === 'channel') {
      channel = parseChannel(value);
    } else if (channel === null) {
      continue;
    } else if (key.startsWith('filter')) {
      if (/^OFF\b/i.test(value) || /^ON\s+None\b/i.test(value)) continue;
      const point = parseFilter(value, channel);
      if (point) {
        profile.points.push(point);
        found++;
      } else {
        skipped++;
      }
    } else if (key === 'preamp') {
      const match = value.match(new RegExp(`^${NUMBER}`));
      if (!match) continue;
      if (channel === 'LR') preamp = (preamp ?? 0) + toNumber(match[1]);
      else side[channel] += toNumber(match[1]);
      found++;
    } else if (key === 'graphiceq') {
      const points = value
        .split(';')
        .map((pair) => pair.trim().split(/\s+/).map((item) => Number(item.replace(',', '.'))))
        .filter(([f, g]) => Number.isFinite(f) && Number.isFinite(g) && f > 0);
      if (points.length) {
        profile.graphic = points.map(([f, g]) => [f, g]);
        found++;
      }
    } else if (!['device', 'include', 'stage', 'precision', 'limiter', 'crossfeed'].includes(key)) {
      skipped++;
    } else if (key === 'precision') {
      profile.precise = /^matched/i.test(value);
    } else if (key === 'limiter') {
      profile.limiter = /^on/i.test(value);
    } else if (key === 'crossfeed') {
      profile.crossfeed = Number.parseFloat(value) || 0;
    }
  }
  const difference = side.L - side.R;
  if (Math.abs(difference) > 0.05) {
    const share = Math.round((1 - 10 ** (-Math.abs(difference) / 20)) * 100);
    profile.balance = difference > 0 ? -share : share;
  }
  return { profile: cleanProfile(profile), preamp, found, skipped };
}

export function matchesDevice(pattern, device) {
  const description = `${device.name} ${device.adapter} ${device.guid}`.toLowerCase();
  return pattern
    .toLowerCase()
    .split(';')
    .map((part) => part.trim())
    .filter(Boolean)
    .some((part) => part === 'all' || part.split(/\s+/).every((word) => description.includes(word)));
}

export async function flattenConfig(text, device, readFile, depth = 0) {
  if (depth > 5) return '';
  const lines = [];
  let active = true;
  for (const raw of text.replace(/^\uFEFF/, '').split(/\r?\n/)) {
    const line = raw.trim();
    const at = line.indexOf(':');
    const key = at < 0 || line.startsWith('#') ? '' : line.slice(0, at).trim().toLowerCase();
    const value = at < 0 ? '' : line.slice(at + 1).trim();
    if (key === 'device') {
      active = matchesDevice(value, device);
    } else if (active && key === 'include') {
      const content = await readFile(value).catch(() => null);
      if (content !== null) lines.push(await flattenConfig(content, device, readFile, depth + 1));
    } else if (active && key) {
      lines.push(line);
    }
  }
  return lines.join('\n');
}
