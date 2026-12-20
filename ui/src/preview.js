import { BridgeError, emit } from './bridge.js';
import { hashText } from './model.js';

const scenario = new URLSearchParams(location.search).get('scenario') ?? 'ready';
const texts = new Map();
let monitored = null;

const devices = [
  { guid: '{11111111-0000-0000-0000-000000000001}', name: 'Headphones', adapter: 'Realtek(R) Audio', active: true, isDefault: true, attached: !['new', 'conflict', 'denied'].includes(scenario), conflict: scenario === 'conflict', effectsDisabled: false, formFactor: 3, sampleRate: 48000, bits: 16, channels: 2 },
  { guid: '{11111111-0000-0000-0000-000000000002}', name: 'Speakers', adapter: 'Realtek(R) Audio', active: true, isDefault: false, attached: true, conflict: false, effectsDisabled: false, formFactor: 1, sampleRate: 48000, bits: 16, channels: 2 },
  { guid: '{11111111-0000-0000-0000-000000000003}', name: 'Headphones', adapter: 'soundcore Q20i', active: false, isDefault: false, attached: true, conflict: false, effectsDisabled: false, formFactor: 3, sampleRate: 44100, bits: 16, channels: 2 },
];
if (scenario === 'many') {
  const names = ['Voicemeeter Input', 'Voicemeeter AUX Input', 'Voicemeeter VAIO3 Input', 'Voicemeeter In 1', 'Voicemeeter In 2', 'CABLE Input', 'CABLE In 16ch', 'FxSound Speakers'];
  names.forEach((name, i) => devices.push({ guid: `{22222222-0000-0000-0000-00000000000${i}}`, name, adapter: name.split(' ')[0], active: true, isDefault: false, attached: false, conflict: false, effectsDisabled: false, formFactor: 1, sampleRate: 48000, bits: 16, channels: 2 }));
}

const otherConfig = {
  'config.txt': 'Device: Headphones Realtek\nInclude: iem.txt\nDevice: all\n',
  'iem.txt': 'Preamp: -3.2 dB\nFilter 1: ON LSC Fc 55 Hz Gain 3 dB Q 0.7\nFilter 2: ON PK Fc 220 Hz Gain -1.8 dB Q 1\nFilter 3: ON PK Fc 2700 Hz Gain 2 dB Q 1.4\nFilter 4: ON HSC Fc 11500 Hz Gain 2 dB Q 0.7\n',
};

setInterval(() => {
  if (!monitored || scenario === 'quiet') return;
  const now = performance.now() / 1000;
  const bins = Array.from({ length: 96 }, (_, i) => {
    const x = i / 95;
    const shape = -22 - 26 * x - 10 * Math.max(0, 0.08 - x) * 12;
    return (shape + 7 * Math.sin(i * 0.9 + now * 3.1) * Math.sin(i * 0.23 - now * 2.3) + 4 * Math.sin(now * 7.7 + i * 2.1)).toFixed(1);
  });
  emit('spectrum', bins.join(','));
}, 40);

setInterval(() => {
  const device = devices.find((item) => item.guid === monitored);
  if (!device?.attached || scenario === 'quiet' || scenario === 'bypassed') return;
  emit('status', JSON.stringify({ running: true, sampleRate: device.sampleRate, channels: 2, hash: hashText(texts.get(monitored) ?? ''), limiter: 0, load: 0.004 }));
}, 400);

const wait = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

const commands = {
  start: () => JSON.stringify({ version: '1.1.0', language: 'id', other: true }),
  load: () => localStorage.getItem('eqaudio') ?? '',
  save: (text) => localStorage.setItem('eqaudio', text) ?? '',
  devices: () => JSON.stringify(scenario === 'empty' ? [] : devices),
  engine: (guid, text) => texts.set(guid, text) && '',
  monitor: (guid) => ((monitored = guid), ''),
  attach: async (guid) => {
    await wait(900);
    if (scenario === 'denied') throw new BridgeError('denied');
    Object.assign(
      devices.find((item) => item.guid === guid),
      { attached: true, conflict: false },
    );
    return '';
  },
  detach: async (guid) => {
    await wait(500);
    devices.find((item) => item.guid === guid).attached = false;
    return '';
  },
  other: (name) => {
    if (!(name in otherConfig)) throw new BridgeError('missing');
    return otherConfig[name];
  },
  import: () => `contoh.txt\n${otherConfig['iem.txt']}`,
  export: () => 'saved',
  open: () => '',
};

export async function respond(command, values) {
  if (!(command in commands)) throw new BridgeError('unknown');
  return (await commands[command](...values)) ?? '';
}
