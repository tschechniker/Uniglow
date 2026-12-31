// SPDX-License-Identifier: GPL-3.0-or-later
// Switches for special functions such as fog. Their list is part of the fixture
// view, their buttons are in the live view, see switch-bar.js.
import { request } from '../api.js';
import {
  ask, button, editorBar, field, isNameValid, nameInput, numberInput, select,
} from '../controls.js';
import { el } from '../dom.js';
import { MAX_SWITCH_CHANNELS, MAX_SWITCHES, sectionName, SHARED } from '../fixture-model.js';
import { t } from '../i18n.js';
import { functionName } from './fixtures.js';

const MODES = ['toggle', 'momentary'];

function targetsOf(app, { channels }) {
  const names = new Map(app.devices.map((device) => [device.id, device.name]));
  return [...new Set(channels.map(({ fixture }) => fixture))].map((id) => names.get(id)).join(', ');
}

export function createSwitchList(app) {
  const items = app.switches.map((entry) => el('li', {},
    el('a', { href: `#/switches/${entry.id}`, className: 'item' },
      el('strong', {}, entry.name),
      el('span', {}, `${t(`switches.${entry.mode}`)} · ${targetsOf(app, entry) || t('switches.unused')}`))));
  const isFull = items.length >= MAX_SWITCHES;
  return el('section', { className: 'stack' },
    el('div', { className: 'bar' },
      el('h2', {}, t('nav.switches')),
      ...(isFull ? [] : [el('a', { href: '#/switches/new', className: 'button primary' }, t('switches.add'))])),
    items.length > 0
      ? el('ul', { className: 'list' }, ...items)
      : el('p', { className: 'empty' }, t('switches.none')),
    ...(isFull ? [el('p', { className: 'muted' }, t('switches.full', { max: MAX_SWITCHES }))] : []));
}

// What a channel usually does, for example "6 · Shutter".
function channelName(device, channel) {
  const number = device.channelSections?.[channel - 1] ?? SHARED;
  const section = number === SHARED ? '' : `${sectionName(device.sections, number)} · `;
  return `${channel} · ${section}${functionName(device.channels[channel - 1])}`;
}

// Most switches do the same with several equal fixtures. So this returns the
// same channel of the next one, or else the next channel that is not used yet.
function suggestChannel(devices, rows) {
  const isFree = (device, channel) => !rows.some(
    (row) => row.fixture === device.id && row.channel === channel);
  const last = rows.at(-1);
  const from = devices.findIndex(({ id }) => id === last?.fixture);
  if (from >= 0) {
    const { footprint, channels } = devices[from];
    const twin = devices.slice(from + 1).find((device) => device.footprint === footprint
      && (device.channels[last.channel - 1] || '') === (channels[last.channel - 1] || '')
      && isFree(device, last.channel));
    if (twin) return { ...last, fixture: twin.id };
  }
  const order = [...devices.slice(Math.max(from, 0)), ...devices.slice(0, Math.max(from, 0))];
  const free = order.flatMap((device) => Array.from({ length: device.footprint }, (_, i) => i + 1)
    .filter((channel) => isFree(device, channel)).map((channel) => ({ device, channel })));
  // The first one is probably for a device such as a fog machine.
  const unused = ({ device, channel }) => !device.channels[channel - 1];
  const next = (last ? null : free.find(unused)) ?? free[0];
  return next && { fixture: next.device.id, channel: next.channel, value: 255 };
}

export async function createSwitchEditor(app, id) {
  const isNew = id === 'new';
  const loaded = isNew
    ? { name: '', mode: MODES[0], channels: [] } : await request('GET', `api/switches/${id}`);
  const entry = { name: loaded.name, mode: loaded.mode, channels: loaded.channels.map((row) => ({ ...row })) };
  const rows = entry.channels;
  const devices = [...app.devices].sort((a, b) => a.address - b.address);
  const deviceOf = ({ fixture }) => devices.find((device) => device.id === fixture);
  let saved = isNew ? '' : JSON.stringify(entry);

  const isDirty = () => JSON.stringify(entry) !== saved;

  function findProblems() {
    const problems = [];
    if (!isNameValid(entry.name)) problems.push(t('form.nameMissing'));
    const seen = new Set();
    for (const row of rows) {
      const device = deviceOf(row);
      const names = { fixture: device?.name, channel: row.channel };
      const key = `${row.fixture}/${row.channel}`;
      if (!device || row.channel > device.footprint) problems.push(t('switches.channelMissing', names));
      else if (seen.has(key)) problems.push(t('switches.duplicate', names));
      else if (!Number.isInteger(row.value)) problems.push(t('switches.valueInvalid', names));
      seen.add(key);
    }
    return [...new Set(problems)];
  }

  const modeHint = el('small', { role: 'status' });
  const modes = MODES.map((mode) => button(t(`switches.${mode}`), () => {
    entry.mode = mode;
    update();
  }));
  const warnings = el('div', { className: 'warnings', role: 'status' });
  const list = el('ul', { className: 'switch-channels' });
  const headings = el('div', { className: 'headings', ariaHidden: 'true' },
    ...['switches.fixture', 'switches.channel', 'switches.value'].map((key) => el('span', {}, t(key))));
  const nothing = el('p', { className: 'muted' }, t(devices.length > 0 ? 'switches.noChannels' : 'fixtures.none'));
  const add = button(t('switches.addChannel'), () => {
    rows.push(suggestChannel(devices, rows));
    renderRows();
    list.lastChild.querySelector('select').focus();
  });

  function createRow(row, index) {
    const value = numberInput({
      value: row.value, min: 0, max: 255, onChange: (number) => { row.value = number; update(); },
    });
    value.ariaLabel = t('switches.value');
    const channel = el('div');
    function renderChannel() {
      const device = deviceOf(row);
      const options = Array.from({ length: device?.footprint ?? 0 }, (_, i) => [i + 1, channelName(device, i + 1)]);
      if (row.channel > options.length) options.push([row.channel, t('switches.lost', { channel: row.channel })]);
      const choice = select(options, row.channel, (number) => { row.channel = Number(number); update(); });
      choice.ariaLabel = t('switches.channel');
      channel.replaceChildren(choice);
    }
    const fixture = select(devices.map((device) => [device.id, device.name]), row.fixture, (chosen) => {
      row.fixture = Number(chosen);
      if (row.channel > deviceOf(row).footprint) row.channel = 1;
      renderChannel();
      update();
    });
    fixture.ariaLabel = t('switches.fixture');
    const remove = button('×', () => {
      rows.splice(index, 1);
      renderRows();
      (list.children[Math.min(index, rows.length - 1)]?.querySelector('button') ?? add).focus();
    }, 'quiet');
    remove.ariaLabel = remove.title = t('switches.removeChannel');
    renderChannel();
    return el('li', {}, fixture, channel, value, remove);
  }

  function renderRows() {
    list.replaceChildren(...rows.map(createRow));
    update();
  }

  function update() {
    MODES.forEach((mode, i) => { modes[i].ariaPressed = String(mode === entry.mode); });
    modeHint.textContent = t(`switches.${entry.mode}Hint`);
    headings.hidden = rows.length === 0;
    nothing.hidden = rows.length > 0;
    add.hidden = rows.length >= MAX_SWITCH_CHANNELS || !suggestChannel(devices, rows);
    const problems = findProblems();
    warnings.replaceChildren(...problems.map((text) => el('p', {}, text)));
    bar.update({ dirty: isDirty(), valid: problems.length === 0 });
  }

  async function save() {
    const result = isNew
      ? await app.save('POST', 'api/switches', entry)
      : await app.save('PUT', `api/switches/${id}`, { ...entry, revision: loaded.revision });
    if (!result) return;
    saved = JSON.stringify(entry);
    app.navigate('#/fixtures');
  }

  async function remove() {
    const yes = await ask({
      title: t('form.deleteTitle', { name: loaded.name }),
      text: t('switches.deleteText'),
      action: t('form.delete'),
      danger: true,
    });
    if (!yes || !await app.save('DELETE', `api/switches/${id}`)) return;
    saved = JSON.stringify(entry);
    app.navigate('#/fixtures');
  }

  const bar = editorBar({
    title: isNew ? t('switches.new') : loaded.name, back: '#/fixtures', onSave: save,
  });
  const element = el('div', { className: 'stack' },
    bar.element,
    warnings,
    el('section', { className: 'panel columns' },
      field(t('form.name'), nameInput(entry.name, (name) => { entry.name = name; update(); })),
      el('div', { className: 'field-row' },
        el('span', {}, t('switches.mode')),
        el('div', { className: 'segments', role: 'group', ariaLabel: t('switches.mode') }, ...modes),
        modeHint)),
    el('section', { className: 'panel' },
      el('h3', {}, t('switches.sends')),
      nothing,
      headings,
      list,
      add,
      el('p', { className: 'muted' }, t('switches.warning'))),
    ...(isNew ? [] : [button(t('form.delete'), remove, 'danger')]));
  renderRows();
  return { element, isDirty };
}
