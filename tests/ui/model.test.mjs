import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { mkdtempSync, readdirSync, readFileSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import test from 'node:test';
import { logSpace } from '../../ui/src/dsp.js';
import { parseIndex, search } from '../../ui/src/autoeq.js';
import { dictionaries } from '../../ui/src/i18n.js';
import { TONES, analyse, cleanProfile, emptyProfile, hashText, isFlat, responses, toEngineText, toExportText } from '../../ui/src/model.js';
import { GROUPS, PRESETS } from '../../ui/src/presets.js';
import { presetFiles } from '../../tools/presets.mjs';
import { flattenConfig, matchesDevice, parseEqText } from '../../ui/src/text.js';

const engine = process.env.ENGINE_TESTS;

const profiles = {
  ...Object.fromEntries(PRESETS.map((preset) => [preset.id, preset.profile])),
  steep: cleanProfile({
    points: [
      { type: 'PK', f: 14000, g: 9, q: 0.6 },
      { type: 'HS', f: 9000, g: -8, q: 0.8 },
      { type: 'LS', f: 120, g: 7, q: 1.1 },
      { type: 'HP', f: 30, q: 0.7 },
      { type: 'LP', f: 17000, q: 0.7 },
      { type: 'NO', f: 60, q: 12 },
      { type: 'PK', f: 3000, g: -5, q: 4, ch: 'L' },
      { type: 'BP', f: 900, q: 0.3, ch: 'R' },
    ],
  }),
  classic: cleanProfile({ precise: false, balance: 30, points: [{ type: 'PK', f: 15000, g: 6, q: 0.7 }], tone: { deep: 5, air: -4 } }),
  graphic: cleanProfile({ graphic: [[20, 4], [200, -3], [1000, 0], [8000, 5], [20000, -6]], headroom: -8 }),
};

test('the curve on screen matches the sound engine', { skip: engine ? false : 'set ENGINE_TESTS to the engine_tests program' }, () => {
  const folder = mkdtempSync(join(tmpdir(), 'eqaudio-'));
  for (const [name, profile] of Object.entries(profiles)) {
    const file = join(folder, `${name}.txt`);
    writeFileSync(file, toEngineText(profile));
    const rows = JSON.parse(execFileSync(engine, ['--dump', file], { encoding: 'utf8', maxBuffer: 1 << 24 }));
    assert.ok(rows.length > 100);
    const { preamp } = analyse(profile);
    const quieter = profile.balance ? 20 * Math.log10(1 - Math.abs(profile.balance) / 100) : 0;
    let worst = 0;
    for (const rate of new Set(rows.map((row) => row[0]))) {
      const part = rows.filter((row) => row[0] === rate);
      const { left, right } = responses(profile, part.map((row) => row[1]), rate);
      part.forEach(([, , engineLeft, engineRight], i) => {
        const wantedLeft = left[i] + preamp + (profile.balance > 0 ? quieter : 0);
        const wantedRight = right[i] + preamp + (profile.balance < 0 ? quieter : 0);
        worst = Math.max(worst, Math.abs(wantedLeft - engineLeft), Math.abs(wantedRight - engineRight));
      });
    }
    assert.ok(worst < 0.02, `${name} differs by ${worst.toFixed(4)} dB`);
  }
});

test('automatic volume never lets a preset clip', () => {
  for (const [name, profile] of Object.entries(profiles)) {
    if (profile.headroom !== 'auto') continue;
    const { peak, preamp, clips } = analyse(profile);
    assert.ok(!clips && peak + preamp <= 0, `${name}: peak ${peak}, preamp ${preamp}`);
  }
});

test('comparing without EQ keeps the same loudness and never adds volume', () => {
  for (const profile of Object.values(profiles)) {
    const text = toEngineText(profile, { compare: true });
    const match = text.match(/^Preamp: (-?[\d.]+) dB\n$/);
    assert.ok(match, text);
    assert.ok(Number(match[1]) <= 0);
  }
  assert.equal(toEngineText(profiles.flat, { compare: true }), 'Preamp: 0 dB\n');
});

test('switching off sends an empty profile', () => {
  assert.equal(toEngineText(profiles.bass, { on: false }), '');
});

test('every built-in preset is clean and only Flat is flat', () => {
  for (const preset of PRESETS) {
    assert.deepEqual(cleanProfile(preset.profile), preset.profile);
    assert.equal(isFlat(preset.profile), preset.id === 'flat', preset.id);
  }
});

test('presets sound different, stay moderate and have a name', () => {
  const frequencies = logSpace(200, 40, 16000);
  const curves = PRESETS.map(({ profile }) => {
    const values = responses(profile, frequencies).left;
    const mean = values.reduce((sum, value) => sum + value, 0) / values.length;
    return values.map((value) => value - mean);
  });
  PRESETS.forEach((preset, i) => {
    assert.ok(GROUPS.includes(preset.group) && dictionaries.id[preset.id] && dictionaries.en[preset.id], preset.id);
    assert.ok(analyse(preset.profile).peak <= 6, preset.id);
    for (let j = 0; j < i; j++) {
      const distance = Math.sqrt(curves[i].reduce((sum, value, k) => sum + (value - curves[j][k]) ** 2, 0) / frequencies.length);
      assert.ok(distance > 0.6, `${preset.id} and ${PRESETS[j].id} differ by only ${distance.toFixed(2)} dB`);
    }
  });
});

test('preset files for Equalizer APO match the app and never clip', () => {
  const folder = new URL('../../presets/', import.meta.url);
  const files = presetFiles();
  assert.deepEqual(readdirSync(folder).sort(), Object.keys(files).sort());
  for (const [name, text] of Object.entries(files)) {
    assert.equal(readFileSync(new URL(name, folder), 'utf8').replaceAll('\r\n', '\n'), text, name);
    const { profile, preamp, skipped } = parseEqText(text);
    const { left } = responses({ ...profile, precise: false });
    assert.ok(skipped === 0 && Math.max(...left) + (preamp ?? 0) <= 0.01, name);
  }
});

test('damaged saved data becomes a usable profile', () => {
  for (const broken of [null, 5, 'x', [], { tone: { deep: 'abc', air: 900 }, points: [null, { type: 'XX', f: 5 }, { type: 'PK', f: 'NaN' }, { type: 'PK', f: 1e9, g: 1e9, q: -4 }], headroom: {}, graphic: [['a', 1]], crossfeed: -5 }]) {
    const profile = cleanProfile(broken);
    assert.ok(Math.abs(profile.tone.air) <= 9 && profile.points.every((p) => p.f <= 22000 && p.q > 0 && Math.abs(p.g) <= 18));
    assert.ok(!/NaN|undefined|Infinity/.test(toEngineText(profile)));
  }
});

test('an exported file can be imported again without changing the sound', () => {
  const profile = { ...profiles.steep, precise: false };
  const { profile: copy, skipped } = parseEqText(toExportText(profile));
  assert.equal(skipped, 0);
  const a = responses(profile);
  const b = responses(copy);
  assert.ok(a.left.every((value, i) => Math.abs(value - b.left[i]) < 0.01) && a.right.every((value, i) => Math.abs(value - b.right[i]) < 0.01));
});

test('reads AutoEq and Equalizer APO text', () => {
  const { profile, preamp, found } = parseEqText(
    '\uFEFF# comment\r\nPreamp: -6.4 dB\r\nFilter 1: ON LSC Fc 105 Hz Gain 5.5 dB Q 0.70\r\nFilter 2: ON PK Fc 2.5 kHz Gain -3,5 dB Q 1.41\r\nFilter 3: OFF PK Fc 100 Hz Gain 9 dB Q 1\r\nFilter 4: ON HS 12 dB Fc 8000 Hz Gain 3 dB\r\nFilter: ON None\r\nGraphicEQ: 25 1; 40 -2; 63 0\r\n',
  );
  assert.equal(preamp, -6.4);
  assert.equal(found, 5);
  assert.deepEqual(profile.points.map(({ type, f, g }) => [type, f, g]), [['LS', 105, 5.5], ['PK', 2500, -3.5], ['HS', 7338.2, 3]]);
  assert.equal(profile.graphic.length, 3);
  assert.equal(profile.precise, false);
  assert.equal(parseEqText('hello\nworld: yes').found, 0);
});

test('keeps separate left and right filters and balance', () => {
  const { profile } = parseEqText('Channel: L\nFilter: ON PK Fc 1000 Hz Gain 2 dB Q 1\nPreamp: -6.0206 dB\nChannel: R\nFilter: ON PK Fc 2000 Hz Gain 3 dB Q 1\nChannel: C\nFilter: ON PK Fc 3000 Hz Gain 3 dB Q 1\n');
  assert.deepEqual(profile.points.map((p) => p.ch), ['L', 'R']);
  assert.equal(profile.balance, 50);
});

test('finds the Equalizer APO settings of one device', async () => {
  const files = { 'iem.txt': 'Filter: ON PK Fc 100 Hz Gain 1 dB Q 1', 'speaker.txt': 'Filter: ON PK Fc 200 Hz Gain 2 dB Q 1', 'loop.txt': 'Include: loop.txt' };
  const read = async (name) => {
    if (!(name in files)) throw new Error('missing');
    return files[name];
  };
  const config = 'Device: {aaa}\nInclude: iem.txt\nDevice: Speakers Realtek; other\nInclude: speaker.txt\nInclude: missing.txt\nInclude: loop.txt\nDevice: all\nPreamp: -2 dB\n';
  const iem = { name: 'Headphones', adapter: 'Realtek(R) Audio', guid: '{aaa}' };
  const speaker = { name: 'Speakers', adapter: 'Realtek(R) Audio', guid: '{bbb}' };
  assert.equal(parseEqText(await flattenConfig(config, iem, read)).profile.points[0].f, 100);
  assert.equal(parseEqText(await flattenConfig(config, speaker, read)).profile.points[0].f, 200);
  assert.ok(matchesDevice('all', iem) && !matchesDevice('Speakers', iem));
});

test('searches the headphone list', () => {
  const items = parseIndex('# Results\n- [CCA CRA](./crinacle/711%20in-ear/CCA%20CRA) by crinacle on 711\n- [CCA CRA+](./Harpo/in-ear/CCA%20CRA%2B) by Harpo\n- [Sony WH-1000XM4 (ANC on)](./x/over-ear/Sony) by oratory1990 on GRAS\nnot a row\n');
  assert.equal(items.length, 3);
  assert.deepEqual(search(items, 'cca cra').map((item) => item.name), ['CCA CRA', 'CCA CRA+']);
  assert.equal(search(items, 'xm4 sony')[0].source, 'oratory1990');
  assert.equal(search(items, '  ').length, 0);
});

test('both languages have the same texts', () => {
  assert.deepEqual(Object.keys(dictionaries.id).sort(), Object.keys(dictionaries.en).sort());
  for (const key of Object.keys(dictionaries.id)) {
    const names = (text) => [...text.matchAll(/\{(\w+)\}/g)].map((match) => match[1]).sort();
    assert.deepEqual(names(dictionaries.id[key]), names(dictionaries.en[key]), key);
  }
});

test('tone regions cover the whole dial without gaps', () => {
  assert.equal(TONES[0].from, 20);
  assert.equal(TONES.at(-1).to, 20000);
  TONES.slice(1).forEach((tone, i) => assert.equal(tone.from, TONES[i].to));
  assert.ok(isFlat(emptyProfile()));
});

test('text fingerprint matches the engine', () => {
  assert.equal(hashText(''), '1469598103934665603');
});
