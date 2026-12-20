import { call, on } from './bridge.js';
import { Dial } from './dial.js';
import { formatFrequency, formatGain, formatNumber, getLanguage, setLanguage, t } from './i18n.js';
import {
  GAINLESS, LIMITS, TONES, TYPES, analyse, clamp, cleanProfile, emptyProfile, hashText, isFlat, round, sameSound, toEngineText, toExportText,
} from './model.js';
import { GROUPS, PRESETS } from './presets.js';
import { flattenConfig, parseEqText } from './text.js';
import { loadCorrection, loadIndex, search } from './autoeq.js';

const $ = (id) => document.getElementById(id);
const RELEASES = 'https://github.com/devaldicaliesta/EQaudio/releases/latest';
const SOURCE = 'https://github.com/devaldicaliesta/EQaudio';

let info = { version: '', language: 'id', other: false };
let state = { version: 1, language: null, devices: {}, presets: [] };
let devices = [];
let guid = null;
let selected = null;
let comparing = false;
let busy = false;
let showAll = false;
let live = { running: false, at: 0 };
let heard = { from: 0, at: 0 };
let edit = { key: '', at: 0 };
const history = new Map();

function h(tag, properties = {}, ...children) {
  const element = document.createElement(tag);
  for (const [name, value] of Object.entries(properties)) {
    if (name.startsWith('on')) element.addEventListener(name.slice(2), value);
    else if (name === 'text') element.textContent = value;
    else if (name in element && typeof value !== 'string') element[name] = value;
    else element.setAttribute(name === 'className' ? 'class' : name, value);
  }
  element.append(...children.filter((child) => child !== null && child !== undefined));
  return element;
}

const device = () => devices.find((item) => item.guid === guid) ?? null;
const duplicateNames = () => new Set(devices.map((item) => item.name).filter((name, i, all) => all.indexOf(name) !== i));
const fullName = (item) => (duplicateNames().has(item.name) ? `${item.name} ${item.adapter}` : item.name);
const presetName = (preset) => (preset.builtIn ? t(preset.id) : preset.name);
const allPresets = () => [...PRESETS, ...state.presets];
const findPreset = (id) => allPresets().find((preset) => preset.id === id) ?? null;

function slot(id = guid) {
  if (!id) return { on: true, preset: 'flat', profile: emptyProfile() };
  state.devices[id] ??= { on: true, preset: 'flat', profile: emptyProfile() };
  return state.devices[id];
}

const steps = (id = guid) => {
  if (!history.has(id)) history.set(id, { undo: [], redo: [] });
  return history.get(id);
};

let saveTimer;
function saveSoon() {
  clearTimeout(saveTimer);
  saveTimer = setTimeout(() => call('save', JSON.stringify(state)).catch(() => {}), 250);
}

const rateOf = (id) => devices.find((item) => item.guid === id)?.sampleRate || 48000;
const engineText = (id) => toEngineText(slot(id).profile, { on: slot(id).on, compare: comparing && id === guid, rate: rateOf(id) });

let sendTimer;
let sentAt = 0;
function sendSoon() {
  if (!guid) return;
  clearTimeout(sendTimer);
  const target = guid;
  const send = () => {
    sentAt = performance.now();
    call('engine', target, engineText(target)).catch(() => {});
  };
  const pause = 45 - (performance.now() - sentAt);
  if (pause <= 0) send();
  else sendTimer = setTimeout(send, pause);
}

function remember(key) {
  const now = performance.now();
  if (key !== edit.key || now - edit.at > 900) {
    const { undo, redo } = steps();
    undo.push(structuredClone({ preset: slot().preset, profile: slot().profile }));
    if (undo.length > 100) undo.shift();
    redo.length = 0;
  }
  edit = { key, at: now };
}

function change(key, apply, { animate = false, preset } = {}) {
  if (!guid) return;
  remember(key);
  const next = structuredClone(slot().profile);
  slot().profile = cleanProfile(apply(next) ?? next);
  if (preset !== undefined) slot().preset = preset;
  comparing = false;
  if (selected !== null && selected >= slot().profile.points.length) selected = null;
  commit(animate);
}

function commit(animate = false) {
  sendSoon();
  saveSoon();
  render(animate);
}

function travel(from, to) {
  const track = steps();
  const entry = track[from].pop();
  if (!entry) return;
  track[to].push(structuredClone({ preset: slot().preset, profile: slot().profile }));
  Object.assign(slot(), entry);
  edit = { key: '', at: 0 };
  selected = null;
  comparing = false;
  commit(true);
}

let toastTimer;
function toast(text) {
  $('toast').textContent = text;
  $('toast').classList.add('shown');
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => $('toast').classList.remove('shown'), 3600);
}

const dial = new Dial({
  plot: $('plot'),
  canvas: $('canvas'),
  needle: $('needle'),
  handles: $('handles'),
  onSelect: (index) => select(index),
  onMove: (index, values) =>
    change(`move${index}`, (profile) => {
      Object.assign(profile.points[index], values);
    }),
  onAdd: (f, g) => addPoint(f, round(g, 1)),
  onRemove: (index) => removePoint(index),
  onWidth: (index, factor) =>
    change(`width${index}`, (profile) => {
      profile.points[index].q *= factor;
    }),
});

function select(index) {
  if (selected === index) return;
  selected = index;
  renderDial();
  renderPoints();
}

function addPoint(f = 1000, g = 3) {
  if (slot().profile.points.length >= LIMITS.points) return;
  selected = slot().profile.points.length;
  change(`add${selected}`, (profile) => {
    profile.points.push({ type: 'PK', f, g: Math.abs(g) < 0.5 ? 3 : g, q: 1.2, ch: 'LR' });
  });
}

function removePoint(index) {
  selected = null;
  change(`remove${index}${performance.now()}`, (profile) => {
    profile.points.splice(index, 1);
  });
}

function applyPreset(preset) {
  selected = null;
  change(
    `preset${performance.now()}`,
    (profile) => ({ ...structuredClone(preset.profile), balance: profile.balance, limiter: profile.limiter }),
    { animate: true, preset: preset.id },
  );
}

const soundOf = ({ balance, limiter, ...rest }) => rest;
const isEdited = () => {
  const preset = findPreset(slot().preset);
  return !preset || !sameSound(soundOf(cleanProfile(preset.profile)), soundOf(slot().profile));
};

function refill(container, ...content) {
  const buttons = () => [...container.querySelectorAll('button')];
  const at = buttons().indexOf(document.activeElement);
  container.replaceChildren(...content);
  if (at >= 0) buttons()[Math.min(at, buttons().length - 1)]?.focus({ preventScroll: true });
}

const matters = (item) => item.guid === guid || item.isDefault || item.attached || item.conflict;

function renderDevices() {
  const others = devices.length > 4 ? devices.filter((item) => !matters(item)) : [];
  const shown = showAll ? devices : devices.filter((item) => !others.includes(item));
  refill(
    $('devices'),
    ...shown.map((item) =>
      h(
        'li',
        {},
        h(
          'button',
          { type: 'button', className: `row${item.active ? '' : ' away'}`, 'aria-current': String(item.guid === guid), onclick: () => choose(item.guid) },
          h('b', {}, h('span', { className: `lamp${item.attached ? ' lit' : ''}`, title: item.attached ? t('eqInstalled') : '' }), item.name),
          h('small', { text: !item.active ? `${item.adapter}, ${t('notConnected').toLowerCase()}` : item.isDefault ? `${item.adapter}, ${t('isDefault').toLowerCase()}` : item.adapter }),
        ),
      ),
    ),
  );
  if (!devices.length) $('devices').append(h('li', { className: 'row', text: t('noDevices') }));
  if (others.length) {
    const label = showAll ? t('fewerDevices') : t('moreDevices', { count: others.length });
    const toggle = () => {
      showAll = !showAll;
      renderDevices();
    };
    $('devices').append(h('li', {}, h('button', { type: 'button', className: 'row row-more', 'aria-expanded': String(showAll), text: label, onclick: toggle })));
  }
}

function presetRow(preset) {
  const current = slot().preset === preset.id;
  const row = h('li', {}, h('button', { type: 'button', className: 'row', 'aria-current': String(current), disabled: !guid, onclick: () => applyPreset(preset) }, h('b', { text: presetName(preset) })));
  if (!preset.builtIn) {
    row.append(
      h('button', {
        type: 'button',
        className: 'row-delete',
        title: t('deletePreset', { name: preset.name }),
        'aria-label': t('deletePreset', { name: preset.name }),
        text: '\u00d7',
        onclick: () => {
          state.presets = state.presets.filter((entry) => entry.id !== preset.id);
          saveSoon();
          render();
          toast(t('removed', { name: preset.name }));
        },
      }),
    );
  }
  return row;
}

function renderPresets() {
  refill($('presets'), ...GROUPS.flatMap((group) => [h('h2', { text: t(group) }), h('ul', { className: 'rail-list' }, ...PRESETS.filter((preset) => preset.group === group).map(presetRow))]));
  refill($('own-presets'), ...state.presets.map(presetRow));
  $('own-title').hidden = state.presets.length === 0;
}

function renderTop() {
  const item = device();
  const current = slot();
  const preset = findPreset(current.preset);
  $('device-name').textContent = item ? item.name : 'EQaudio';
  const name = preset ? (isEdited() ? t('edited', { name: presetName(preset) }) : presetName(preset)) : t('custom');
  $('preset-state').textContent = item ? `${item.adapter}. ${t('preset')}: ${name}` : t('noDevices');
  $('undo').disabled = !guid || !steps().undo.length;
  $('redo').disabled = !guid || !steps().redo.length;
  for (const id of ['undo', 'redo']) {
    $(id).title = t(id);
    $(id).setAttribute('aria-label', t(id));
  }
  $('save').disabled = !guid || !isEdited();
  $('compare').disabled = !guid || !current.on || !item?.attached;
  $('compare').textContent = t(comparing ? 'comparing' : 'compare');
  $('compare').setAttribute('aria-pressed', String(comparing));
  const working = current.on && Boolean(item?.attached);
  $('power').setAttribute('aria-checked', String(working));
  $('power').setAttribute('aria-label', t('power'));
  $('power').disabled = !item?.attached;
  $('power-text').textContent = t(working ? 'on' : 'off');
}

function renderNotice() {
  const item = device();
  const needed = Boolean(item) && item.active && (!item.attached || item.conflict || item.effectsDisabled);
  $('notice').hidden = !needed;
  if (!needed) return;
  const name = fullName(item);
  $('notice-title').textContent = t('attachTitle', { name });
  $('notice-text').textContent = t(item.conflict ? 'attachConflict' : item.attached ? 'effectsDisabled' : 'attachText');
  $('attach').textContent = busy ? t('attaching') : t('attach', { name: item.name });
  $('attach').disabled = busy;
  $('notice-import').hidden = !item.conflict || !info.other;
}

function renderDial(animate = false) {
  dial.set({ profile: slot().profile, rate: guid ? rateOf(guid) : 48000, selected, animate });
  $('dial').classList.toggle('dark', !slot().on || comparing);
}

function buildTones() {
  const span = Math.log(1000);
  $('tones').replaceChildren(
    ...TONES.map(({ id, from, to }) => {
      const cell = h('div', { className: 'tone', style: `flex: ${(Math.log(to / from) / span).toFixed(5)} 1 0` });
      const input = h('input', { type: 'range', id: `tone-${id}`, min: String(-LIMITS.tone), max: String(LIMITS.tone), step: '0.5' });
      const light = (active) => {
        cell.classList.toggle('active', active);
        dial.highlight(active ? id : null);
      };
      input.addEventListener('input', () =>
        change(`tone-${id}`, (profile) => {
          profile.tone[id] = Number(input.value);
        }),
      );
      input.addEventListener('dblclick', () =>
        change(`tone-${id}-zero`, (profile) => {
          profile.tone[id] = 0;
        }),
      );
      cell.addEventListener('pointerenter', () => light(true));
      cell.addEventListener('pointerleave', () => light(false));
      input.addEventListener('focus', () => light(true));
      input.addEventListener('blur', () => light(false));
      cell.append(h('label', { for: input.id }), h('output', { for: input.id }), input);
      return cell;
    }),
  );
}

function renderTones() {
  for (const { id } of TONES) {
    const input = $(`tone-${id}`);
    const value = slot().profile.tone[id];
    input.value = String(value);
    input.disabled = !guid;
    input.setAttribute('aria-valuetext', formatGain(value));
    input.parentElement.title = t(`${id}Hint`);
    input.parentElement.querySelector('label').textContent = t(id);
    input.parentElement.querySelector('output').textContent = formatGain(value);
  }
}

function field(label, control) {
  return h('label', { className: 'field' }, label, control);
}

function numberField(key, value, { min, max, step, digits }) {
  const input = h('input', { type: 'number', min: String(min), max: String(max), step: String(step) });
  input.value = String(round(value, digits));
  input.dataset.key = key;
  input.addEventListener('input', () => {
    const next = input.valueAsNumber;
    if (!Number.isFinite(next) || next < min || next > max) return;
    const index = selected;
    change(`${key}${index}`, (profile) => {
      profile.points[index][key] = next;
    });
  });
  input.addEventListener('change', () => renderPoints(true));
  return input;
}

function choiceField(key, value, options) {
  const control = h(
    'select',
    {
      onchange: () => {
        const index = selected;
        change(`${key}${index}`, (profile) => {
          profile.points[index][key] = control.value;
        });
        renderPoints(true);
      },
    },
    ...options.map(([id, label]) => h('option', { value: id, text: label })),
  );
  control.value = value;
  return control;
}

let editorShape = '';
function renderPoints(force = false) {
  const { points } = slot().profile;
  $('add-point').disabled = !guid || points.length >= LIMITS.points;
  if (!points.length) {
    $('point-tabs').replaceChildren();
    $('point-editor').replaceChildren(h('p', { className: 'empty', text: t('pointsEmpty') }));
    editorShape = '';
    return;
  }
  refill(
    $('point-tabs'),
    ...points.map((point, index) =>
      h('button', {
        type: 'button',
        'aria-pressed': String(index === selected),
        text: `${formatFrequency(point.f)} ${GAINLESS.has(point.type) ? t(point.type) : formatGain(point.g)}`,
        onclick: () => select(index),
      }),
    ),
  );
  const point = points[selected];
  if (!point) {
    $('point-editor').replaceChildren();
    editorShape = '';
    return;
  }
  const shape = `${selected}${point.type}${point.ch}${points.length}${getLanguage()}`;
  if (!force && shape === editorShape) {
    for (const input of $('point-editor').querySelectorAll('input[data-key]')) {
      if (input !== document.activeElement) input.value = String(round(point[input.dataset.key], input.dataset.key === 'f' ? 1 : 2));
    }
    return;
  }
  editorShape = shape;
  const types = point.type === 'AP' ? [...TYPES, 'AP'] : TYPES;
  const index = selected;
  const gain = numberField('g', point.g, { min: -LIMITS.gain, max: LIMITS.gain, step: 0.5, digits: 2 });
  gain.disabled = GAINLESS.has(point.type);
  $('point-editor').replaceChildren(
    h(
      'div',
      { className: 'fields' },
      field(t('type'), choiceField('type', point.type, types.map((type) => [type, t(type)]))),
      field(`${t('frequency')} Hz`, numberField('f', point.f, { min: 10, max: 22000, step: 1, digits: 1 })),
      field(`${t('gain')} dB`, gain),
      field(t('width'), numberField('q', point.q, { min: LIMITS.minQ, max: LIMITS.maxQ, step: 0.1, digits: 2 })),
      field(t('channel'), choiceField('ch', point.ch, [['LR', t('both')], ['L', t('left')], ['R', t('right')]])),
      h('button', { type: 'button', className: 'button quiet', text: t('delete'), title: t('removePoint'), onclick: () => removePoint(index) }),
    ),
  );
}

function sliderLine(label, hint, { id, min, max, step, value, text, apply }) {
  const output = h('output', { text });
  const input = h('input', { type: 'range', id, min: String(min), max: String(max), step: String(step), 'aria-label': label });
  input.value = String(value);
  input.addEventListener('input', () => change(id, (profile) => apply(profile, Number(input.value))));
  return h('div', { className: 'slider-line', title: hint }, h('span', { text: label }), output, input);
}

function switchLine(label, hint, key) {
  const value = slot().profile[key];
  return h(
    'div',
    { className: 'switch-line', title: hint },
    h('span', { text: label }),
    h('button', {
      type: 'button',
      className: 'switch',
      role: 'switch',
      id: `switch-${key}`,
      'aria-checked': String(value),
      'aria-label': label,
      onclick: () =>
        change(key, (profile) => {
          profile[key] = !profile[key];
        }),
    }),
  );
}

const balanceText = (value) => (value === 0 ? t('centre') : `${t(value < 0 ? 'left' : 'right')} ${Math.abs(value)}%`);

function renderExtras() {
  const { profile } = slot();
  const focused = document.activeElement?.id;
  const sliders = { crossfeed: `${profile.crossfeed}%`, balance: balanceText(profile.balance) };
  if (focused && sliders[focused] && $('extras').contains(document.activeElement)) {
    document.activeElement.value = String(profile[focused]);
    document.activeElement.parentElement.querySelector('output').textContent = sliders[focused];
    return;
  }
  if (focused === 'headroom-value') return;
  const mode = h(
    'select',
    {
      id: 'headroom-mode',
      'aria-label': t('headroom'),
      onchange: () =>
        change('headroom', (value) => {
          value.headroom = mode.value === 'auto' ? 'auto' : analyse(value, rateOf(guid)).preamp;
        }),
    },
    h('option', { value: 'auto', text: t('automatic') }),
    h('option', { value: 'manual', text: t('manual') }),
  );
  mode.value = profile.headroom === 'auto' ? 'auto' : 'manual';
  let amount = null;
  if (profile.headroom !== 'auto') {
    amount = h('input', { type: 'number', id: 'headroom-value', min: '-30', max: '6', step: '0.5', 'aria-label': `${t('headroom')} dB` });
    amount.value = String(profile.headroom);
    amount.addEventListener('input', () => {
      if (Number.isFinite(amount.valueAsNumber)) {
        change('headroom-value', (value) => {
          value.headroom = clamp(amount.valueAsNumber, -30, 6);
        });
      }
    });
  }
  $('extras').replaceChildren(
    h(
      'div',
      { className: 'extras-grid' },
      sliderLine(t('crossfeed'), t('crossfeedHint'), { id: 'crossfeed', min: 0, max: 100, step: 5, value: profile.crossfeed, text: sliders.crossfeed, apply: (p, v) => void (p.crossfeed = v) }),
      sliderLine(t('balance'), '', { id: 'balance', min: -100, max: 100, step: 5, value: profile.balance, text: sliders.balance, apply: (p, v) => void (p.balance = v) }),
      switchLine(t('limiter'), t('limiterHint'), 'limiter'),
      switchLine(t('precise'), t('preciseHint'), 'precise'),
      h('div', { className: 'switch-line headroom-line' }, h('span', { text: t('headroom') }), h('div', { className: 'headroom' }, amount, mode)),
    ),
  );
  if (focused && $(focused) && $('extras').contains($(focused))) $(focused).focus();
}

function renderStatus() {
  const item = device();
  const current = slot();
  const now = performance.now();
  const fresh = live.running && now - live.at < 1600;
  const bypassed = !fresh && now - heard.at < 1000 && now - Math.max(heard.from, live.at) > 4000;
  let engine = '';
  if (item) {
    if (!item.attached) engine = t('enginePreview');
    else if (!current.on) engine = t('engineOff');
    else if (fresh) engine = t('engineRunning', { rate: formatNumber(live.sampleRate / 1000) });
    else engine = t(bypassed ? 'engineBypassed' : 'engineIdle');
  }
  const { preamp, clips } = analyse(current.profile, guid ? rateOf(guid) : 48000);
  const level = { className: '', textContent: '' };
  const holding = fresh && live.limiter < -0.3;
  const risk = current.on && clips && !current.profile.limiter;
  level.className = risk ? 'risk' : '';
  if (!item || !current.on) level.textContent = '';
  else if (risk) level.textContent = t('headroomRisk');
  else if (holding) level.textContent = t('limiterWorking', { db: formatNumber(-live.limiter) });
  else level.textContent = preamp < 0 ? t('headroomLower', { db: formatNumber(-preamp) }) : t('headroomNone');
  $('status-engine').textContent = engine;
  $('status-engine').className = item?.attached && current.on && bypassed ? 'risk' : '';
  Object.assign($('status-level'), level);
}

function render(animate = false) {
  renderDevices();
  renderPresets();
  renderTop();
  renderNotice();
  renderDial(animate);
  renderTones();
  renderPoints();
  renderExtras();
  renderStatus();
}

function renderLabels() {
  for (const element of document.querySelectorAll('[data-t]')) element.textContent = t(element.dataset.t);
  $('plot').setAttribute('role', 'group');
  $('plot').setAttribute('aria-label', t('dialLabel'));
}

async function choose(next) {
  if (next === guid) return;
  guid = next;
  selected = null;
  comparing = false;
  live = { running: false, at: 0 };
  heard = { from: 0, at: 0 };
  dial.spectrum = null;
  edit = { key: '', at: 0 };
  if (guid) {
    slot();
    call('monitor', guid).catch(() => {});
  }
  render(true);
}

async function loadDevices() {
  devices = JSON.parse(await call('devices'));
  devices.sort((a, b) => b.isDefault - a.isDefault || b.active - a.active || b.attached - a.attached || a.name.localeCompare(b.name));
  if (!devices.some((item) => item.guid === guid)) {
    await choose((devices.find((item) => item.isDefault) ?? devices[0])?.guid ?? null);
  }
}

async function attach() {
  const item = device();
  if (!item || busy) return;
  busy = true;
  render();
  const name = fullName(item);
  try {
    await call('engine', item.guid, engineText(item.guid));
    await call('attach', item.guid);
    toast(t('attached', { name }));
  } catch (error) {
    if (error.code === 'denied') toast(t('denied'));
    else if (error.code === '11') toast(t('serviceFailed'));
    else toast(t('attachFailed', { code: error.code ?? '?' }));
  }
  busy = false;
  await loadDevices().catch(() => {});
  call('monitor', guid).catch(() => {});
  render();
}

async function detach() {
  const item = device();
  if (!item || busy) return;
  busy = true;
  try {
    await call('detach', item.guid);
    toast(t('detached', { name: fullName(item) }));
  } catch (error) {
    toast(error.code === 'denied' ? t('denied') : t('attachFailed', { code: error.code ?? '?' }));
  }
  busy = false;
  await loadDevices().catch(() => {});
  render();
}

function useImported({ profile, found, skipped }, name) {
  if (!found) {
    toast(t('importNothing'));
    return;
  }
  selected = null;
  change(`import${performance.now()}`, () => profile, { animate: true, preset: null });
  toast(skipped ? `${t('imported', { name })}. ${t('importSkipped', { count: skipped })}` : t('imported', { name }));
}

async function importFile() {
  const result = await call('import').catch(() => '');
  if (!result) return;
  const at = result.indexOf('\n');
  useImported(parseEqText(result.slice(at + 1)), result.slice(0, at));
}

async function importOther() {
  const item = device();
  if (!item) return;
  const read = (name) => call('other', name);
  const text = await read('config.txt')
    .then((content) => flattenConfig(content, item, read))
    .catch(() => '');
  const parsed = parseEqText(text);
  if (!parsed.found) toast(t('importOtherNone', { name: fullName(item) }));
  else useImported(parsed, 'Equalizer APO');
}

async function exportFile() {
  const name = `${presetName(findPreset(slot().preset) ?? { name: 'EQ' })}.txt`;
  const result = await call('export', name, toExportText(slot().profile)).catch(() => '');
  if (result) toast(t('exported'));
}

function openDialog(...content) {
  const dialog = $('dialog');
  dialog.replaceChildren(...content);
  if (!dialog.open) dialog.showModal();
}

const closeButton = (label = t('close')) => h('button', { type: 'button', className: 'button quiet', text: label, onclick: () => $('dialog').close() });

function savePreset() {
  const current = findPreset(slot().preset);
  const input = h('input', { className: 'text-input', type: 'text', maxlength: '40', required: true, 'aria-label': t('presetName') });
  input.value = current && !current.builtIn ? current.name : '';
  input.placeholder = t('presetName');
  const submit = h('button', { type: 'submit', className: 'button strong', text: t('save') });
  const existing = () => state.presets.find((preset) => preset.name.toLowerCase() === input.value.trim().toLowerCase());
  input.addEventListener('input', () => (submit.textContent = existing() ? t('replace') : t('save')));
  if (existing()) submit.textContent = t('replace');
  const form = h(
    'form',
    {
      method: 'dialog',
      onsubmit: (event) => {
        event.preventDefault();
        const name = input.value.trim();
        if (!name) return;
        const preset = existing() ?? { id: `own-${Date.now().toString(36)}` };
        Object.assign(preset, { name, profile: structuredClone(slot().profile) });
        if (!state.presets.includes(preset)) state.presets.push(preset);
        slot().preset = preset.id;
        $('dialog').close();
        saveSoon();
        render();
        toast(t('saved', { name }));
      },
    },
    h('h2', { text: t('saveAs') }),
    h('p', {}),
    input,
    h('div', { className: 'dialog-actions' }, submit, closeButton(t('cancel'))),
  );
  openDialog(form);
  input.select();
}

function findHeadphone() {
  const input = h('input', { className: 'text-input', type: 'search', placeholder: t('searchPlaceholder'), 'aria-label': t('searchTitle'), spellcheck: 'false' });
  const list = h('ul', { className: 'rail-list results' });
  const note = h('p', { className: 'hint', role: 'status', text: t('searchReplaces') });
  let timer;
  const show = async () => {
    const query = input.value.trim();
    if (query.length < 2) {
      list.replaceChildren();
      note.textContent = t('searchReplaces');
      return;
    }
    note.textContent = t('searchLoading');
    let items;
    try {
      items = await loadIndex();
    } catch {
      note.replaceChildren(t('searchFailed'), ' ', h('button', { type: 'button', className: 'button quiet', text: t('tryAgain'), onclick: show }));
      return;
    }
    if (query !== input.value.trim()) return;
    const found = search(items, query);
    note.textContent = found.length ? `${t('searchCount', { count: found.length })}. ${t('searchReplaces')}` : t('searchNone', { query });
    list.replaceChildren(
      ...found.slice(0, 60).map((item) =>
        h(
          'li',
          {},
          h('button', { type: 'button', className: 'row', onclick: () => pick(item) }, h('b', { text: item.name }), h('small', { text: t('measuredBy', { source: item.source }) })),
        ),
      ),
    );
  };
  const pick = async (item) => {
    try {
      const { profile, found } = parseEqText(await loadCorrection(item));
      if (!found) throw new Error('empty');
      $('dialog').close();
      selected = null;
      change(
        `correction${performance.now()}`,
        (current) => {
          current.points = profile.points;
          current.graphic = null;
        },
        { animate: true, preset: null },
      );
      toast(t('corrected', { name: item.name }));
    } catch {
      note.textContent = t('searchFailed');
    }
  };
  input.addEventListener('input', () => {
    clearTimeout(timer);
    timer = setTimeout(show, 160);
  });
  openDialog(h('h2', { text: t('searchTitle') }), h('p', { text: t('searchText') }), input, list, note, h('div', { className: 'dialog-actions' }, closeButton()));
  input.focus();
}

function newer(latest, current) {
  const parts = (text) => text.replace(/^v/, '').split('.').map(Number);
  const [a, b] = [parts(latest), parts(current)];
  for (let i = 0; i < 3; i++) if ((a[i] || 0) !== (b[i] || 0)) return (a[i] || 0) > (b[i] || 0);
  return false;
}

function about() {
  const note = h('p', { className: 'hint', role: 'status' });
  const check = h('button', {
    type: 'button',
    className: 'button',
    text: t('checkUpdate'),
    onclick: async () => {
      try {
        const response = await fetch('https://api.github.com/repos/devaldicaliesta/EQaudio/releases/latest');
        if (!response.ok) throw new Error(String(response.status));
        const { tag_name: latest } = await response.json();
        if (newer(latest, info.version)) {
          note.replaceChildren(t('updateFound', { version: latest.replace(/^v/, '') }), ' ', h('button', { type: 'button', className: 'button strong', text: t('openDownload'), onclick: () => call('open', RELEASES) }));
        } else {
          note.textContent = t('upToDate');
        }
      } catch {
        note.textContent = t('updateFailed');
      }
    },
  });
  openDialog(
    h('h2', { text: 'EQaudio' }),
    h('p', { text: `${t('aboutText')} ${t('aboutEngine')}` }),
    h('p', { text: `${t('version', { version: info.version })}. ImDev` }),
    h('div', { className: 'dialog-actions' }, check, h('button', { type: 'button', className: 'button', text: t('sourceCode'), onclick: () => call('open', SOURCE) }), closeButton()),
    note,
  );
}

function toggleMenu(open = $('menu').hidden) {
  const item = device();
  $('menu').hidden = !open;
  $('more').setAttribute('aria-expanded', String(open));
  if (!open) return;
  const entry = (label, action) =>
    h('button', {
      type: 'button',
      role: 'menuitem',
      text: label,
      onclick: () => {
        toggleMenu(false);
        action();
      },
    });
  $('menu').replaceChildren(
    ...[
      item && entry(t('importFile'), importFile),
      item && info.other && entry(t('importOther'), importOther),
      item && entry(t('exportFile'), exportFile),
      item?.attached && entry(t('detach'), detach),
      entry(t('language'), switchLanguage),
      entry(t('about'), about),
    ].filter(Boolean),
  );
  $('menu').firstElementChild.focus();
}

function switchLanguage() {
  setLanguage(getLanguage() === 'id' ? 'en' : 'id');
  state.language = getLanguage();
  saveSoon();
  renderLabels();
  editorShape = '';
  render();
}

function togglePower() {
  if (!guid) return;
  slot().on = !slot().on;
  comparing = false;
  commit();
}

function toggleCompare() {
  comparing = !comparing;
  sendSoon();
  renderTop();
  renderDial();
}

$('power').addEventListener('click', togglePower);
$('compare').addEventListener('click', toggleCompare);
$('undo').addEventListener('click', () => travel('undo', 'redo'));
$('redo').addEventListener('click', () => travel('redo', 'undo'));
$('save').addEventListener('click', savePreset);
$('attach').addEventListener('click', attach);
$('notice-import').addEventListener('click', importOther);
$('add-point').addEventListener('click', () => addPoint());
$('find-headphone').addEventListener('click', findHeadphone);
$('more').addEventListener('click', (event) => {
  event.stopPropagation();
  toggleMenu();
});
$('dialog').addEventListener('click', (event) => {
  if (event.target === $('dialog')) $('dialog').close();
});
document.addEventListener('click', (event) => {
  if (!$('menu').hidden && !$('menu').contains(event.target)) toggleMenu(false);
});
document.addEventListener('keydown', (event) => {
  const typing = event.target.matches('input[type="text"], input[type="search"], input[type="number"]');
  if (event.key === 'Escape' && !$('menu').hidden) {
    toggleMenu(false);
    $('more').focus();
  } else if (!$('menu').hidden && (event.key === 'ArrowDown' || event.key === 'ArrowUp')) {
    event.preventDefault();
    const items = [...$('menu').children];
    const at = items.indexOf(document.activeElement);
    items[(at + (event.key === 'ArrowDown' ? 1 : -1) + items.length) % items.length].focus();
  } else if (event.ctrlKey && !typing && !$('dialog').open) {
    const key = event.key.toLowerCase();
    if (key === 'z' && !event.shiftKey) travel('undo', 'redo');
    else if (key === 'y' || (key === 'z' && event.shiftKey)) travel('redo', 'undo');
    else if (key === 's' && !$('save').disabled) savePreset();
    else return;
    event.preventDefault();
  }
});

on('spectrum', (payload) => {
  const bins = payload.split(',').map(Number);
  const now = performance.now();
  if (Math.max(...bins) > -70) heard = { from: now - heard.at > 1000 ? now : heard.from, at: now };
  dial.hear(bins);
});
on('status', (payload) => {
  const status = JSON.parse(payload);
  if (status.running) live = { ...status, at: performance.now() };
  renderStatus();
});
on('devices', async () => {
  if (busy) return;
  await loadDevices().catch(() => {});
  render();
});
setInterval(renderStatus, 1000);

async function start() {
  info = JSON.parse(await call('start'));
  try {
    const saved = JSON.parse(await call('load'));
    if (saved && typeof saved === 'object') {
      state.language = saved.language === 'en' || saved.language === 'id' ? saved.language : null;
      state.presets = (Array.isArray(saved.presets) ? saved.presets : [])
        .filter((preset) => preset && typeof preset.name === 'string' && typeof preset.id === 'string')
        .map((preset) => ({ id: preset.id, name: preset.name.slice(0, 40), profile: cleanProfile(preset.profile) }));
      for (const [id, entry] of Object.entries(saved.devices ?? {})) {
        state.devices[id] = { on: entry?.on !== false, preset: typeof entry?.preset === 'string' ? entry.preset : null, profile: cleanProfile(entry?.profile) };
      }
    }
  } catch {
    state = { version: 1, language: null, devices: {}, presets: [] };
  }
  setLanguage(state.language ?? info.language);
  renderLabels();
  buildTones();
  await document.fonts.load('500 13px Saira').catch(() => {});
  await loadDevices();
  for (const item of devices) if (state.devices[item.guid]) call('engine', item.guid, engineText(item.guid)).catch(() => {});
  render();
  document.documentElement.dataset.ready = 'true';
}

window.eqaudio = { state: () => state, isFlat: () => isFlat(slot().profile), hash: () => hashText(engineText(guid)) };
start();
