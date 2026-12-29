// SPDX-License-Identifier: GPL-3.0-or-later
import { request } from '../api.js';
import {
  ask, button, editorBar, field, isNameValid, nameInput, numberInput, select,
} from '../controls.js';
import { el } from '../dom.js';
import {
  findOverlaps, FIXED, fromFunctions, FUNCTIONS, hasLight, lastChannel, MAX_FUNCTIONS, nextFreeAddress,
  TEMPLATES, toFixedValues, toFunctions, UNIVERSE,
} from '../fixture-model.js';
import { t } from '../i18n.js';
import { createGroupList } from './groups.js';

const MAX_FOOTPRINT = 64; // more is possible through the API

export function functionName(name) {
  if (!name) return t('function.unused');
  const [capability, fine] = name.split('.');
  const text = t(`function.${capability}`);
  return fine ? t('function.fine', { name: text }) : text;
}

export function createFixtureList(app) {
  const sorted = [...app.fixtures].sort((a, b) => a.address - b.address);
  const items = sorted.map((fixture) => el('li', {},
    el('a', { href: `#/fixtures/${fixture.id}`, className: 'item' },
      el('strong', {}, fixture.name),
      el('span', {}, t('fixtures.channels', { first: fixture.address, last: lastChannel(fixture) })))));
  const used = app.fixtures.reduce((sum, fixture) => sum + fixture.footprint, 0);
  return {
    element: el('div', { className: 'stack' },
      el('div', { className: 'bar' },
        el('h2', {}, t('nav.fixtures')),
        el('a', { href: '#/fixtures/new', className: 'button primary' }, t('fixtures.add'))),
      el('p', { className: 'muted' }, t('fixtures.used', { used, total: UNIVERSE })),
      items.length > 0
        ? el('ul', { className: 'list' }, ...items)
        : el('p', { className: 'empty' }, t('fixtures.none')),
      createGroupList(app)),
  };
}

export async function createFixtureEditor(app, id) {
  const isNew = id === 'new';
  const fixture = isNew
    ? { name: '', address: 1, footprint: 4, shutterOpen: 255, shutterClosed: 0, channels: [] }
    : await request('GET', `api/fixtures/${id}`);
  const model = {
    name: fixture.name,
    address: fixture.address,
    functions: isNew ? [...TEMPLATES.dimmerRgb] : toFunctions(fixture),
    fixedValues: toFixedValues(fixture),
    shutterOpen: fixture.shutterOpen,
    shutterClosed: fixture.shutterClosed,
  };
  let { revision } = fixture;
  if (isNew) model.address = nextFreeAddress(app.fixtures, { footprint: model.functions.length }) || 1;
  let saved = isNew ? '' : JSON.stringify(model);

  const candidate = () => ({
    id: fixture.id, address: model.address, footprint: model.functions.length,
  });

  function findProblems() {
    const { address, footprint } = candidate();
    const problems = [];
    if (!isNameValid(model.name)) problems.push(t('form.nameMissing'));
    if (!Number.isInteger(address)) {
      problems.push(t('fixtures.addressInvalid'));
    } else if (address + footprint - 1 > UNIVERSE) {
      problems.push(t('fixtures.beyondEnd', { last: address + footprint - 1 }));
    } else {
      for (const other of findOverlaps(app.fixtures, candidate())) {
        problems.push(t('fixtures.overlap', {
          first: Math.max(address, other.address),
          last: Math.min(address + footprint - 1, lastChannel(other)),
          name: other.name,
        }));
      }
    }
    const functions = model.functions.filter((name) => name && name !== FIXED);
    const main = functions.filter((name) => !name.endsWith('.fine'));
    if (main.length === 0) problems.push(t('fixtures.noFunction'));
    if (main.length > MAX_FUNCTIONS) problems.push(t('fixtures.tooManyFunctions'));
    for (const name of new Set(functions)) {
      if (functions.filter((other) => other === name).length > 1) {
        problems.push(t('fixtures.duplicate', { name: functionName(name) }));
      }
      if (name.endsWith('.fine') && !functions.includes(name.replace('.fine', ''))) {
        problems.push(t('fixtures.fineAlone', { name: functionName(name) }));
      }
    }
    model.functions.forEach((name, i) => {
      if (name === FIXED && !Number.isInteger(model.fixedValues[i])) {
        problems.push(t('fixtures.fixedInvalid', { number: i + 1 }));
      }
    });
    if (functions.includes('shutter')
        && !(Number.isInteger(model.shutterOpen) && Number.isInteger(model.shutterClosed))) {
      problems.push(t('fixtures.shutterInvalid'));
    }
    return problems;
  }

  const warnings = el('div', { className: 'warnings', role: 'status' });
  const range = el('p', { className: 'muted' });
  const channels = el('ol', { className: 'channels' });
  const shutter = el('div', { className: 'columns' });
  const fixedHint = el('p', { className: 'muted' }, t('fixtures.fixedHint'));
  const darkHint = el('p', { className: 'muted', role: 'status' });

  const address = numberInput({
    value: model.address,
    min: 1,
    max: UNIVERSE,
    onChange: (value) => { model.address = value; update(); },
  });
  const footprint = numberInput({
    value: model.functions.length,
    min: 1,
    max: Math.max(MAX_FOOTPRINT, model.functions.length),
    onChange: (value) => {
      if (!Number.isInteger(value)) return;
      // Keep what is cut off out of sight, it only counts up to the new size.
      model.functions = Array.from({ length: value }, (_, i) => model.functions[i] ?? '');
      renderChannels();
      update();
    },
  });
  const template = select(
    [['', t('fixtures.chooseTemplate')], ...Object.keys(TEMPLATES).map((key) => [key, t(`template.${key}`)])],
    '',
    (key) => {
      if (!key) return;
      model.functions = [...TEMPLATES[key]];
      footprint.value = model.functions.length;
      template.value = '';
      renderChannels();
      update();
    },
  );

  function renderChannels() {
    const options = [['', functionName('')], ...FUNCTIONS.map((name) => [name, functionName(name)])];
    channels.replaceChildren(...model.functions.map((name, i) => {
      const choice = select(options, name, (value) => {
        model.functions[i] = value;
        renderValue();
        renderShutter();
        update();
      });
      const row = el('li', {}, el('label', {}, el('span', { className: 'number' }), choice));
      function renderValue() {
        row.querySelector('.fixed')?.remove();
        if (model.functions[i] !== FIXED) return;
        model.fixedValues[i] ??= 0;
        row.append(el('label', { className: 'fixed' }, el('span', {}, t('fixtures.fixedValue')),
          numberInput({
            value: model.fixedValues[i],
            min: 0,
            max: 255,
            onChange: (number) => { model.fixedValues[i] = number; update(); },
          })));
      }
      renderValue();
      return row;
    }));
    renderShutter();
  }

  function renderShutter() {
    shutter.hidden = !model.functions.includes('shutter');
    if (shutter.childElementCount > 0) return;
    const value = (key) => numberInput({
      value: model[key], min: 0, max: 255, onChange: (number) => { model[key] = number; update(); },
    });
    shutter.append(
      field(t('fixtures.shutterOpen'), value('shutterOpen')),
      field(t('fixtures.shutterClosed'), value('shutterClosed')));
  }

  const isDirty = () => JSON.stringify(model) !== saved;

  function update() {
    const problems = findProblems();
    const { footprint: size, address: start } = candidate();
    warnings.replaceChildren(...problems.map((text) => el('p', {}, text)));
    const free = nextFreeAddress(app.fixtures, candidate());
    const blocked = !Number.isInteger(start) || start + size - 1 > UNIVERSE
      || findOverlaps(app.fixtures, candidate()).length > 0;
    if (blocked) {
      warnings.append(free
        ? button(t('fixtures.useFree', { address: free }), () => {
          model.address = free;
          address.value = free;
          update();
          address.focus();
        })
        : el('p', {}, t('fixtures.noSpace')));
    }
    range.textContent = Number.isInteger(start)
      ? t('fixtures.channels', { first: start, last: start + size - 1 }) : '';
    [...channels.children].forEach((row, i) => {
      row.querySelector('.number').textContent = Number.isInteger(start)
        ? t('fixtures.channelNumber', { number: i + 1, dmx: start + i }) : i + 1;
    });
    const hasFixed = model.functions.includes(FIXED);
    fixedHint.hidden = !hasFixed;
    // Without a light source or a shutter, nothing is left that could turn it off.
    const staysOn = hasFixed && !model.functions.includes('shutter') && !hasLight(model.functions);
    darkHint.textContent = staysOn ? t('fixtures.staysOn') : '';
    bar.update({ dirty: isDirty(), valid: problems.length === 0 });
  }

  async function save() {
    const body = {
      ...(isNew ? {} : { revision }),
      name: model.name,
      address: model.address,
      footprint: model.functions.length,
      shutterOpen: model.shutterOpen,
      shutterClosed: model.shutterClosed,
      channels: fromFunctions(model.functions, model.fixedValues),
    };
    const result = isNew
      ? await app.save('POST', 'api/fixtures', body)
      : await app.save('PUT', `api/fixtures/${id}`, body);
    if (!result) return;
    revision = result.revision;
    saved = JSON.stringify(model);
    app.navigate('#/fixtures');
  }

  async function remove() {
    const users = [...app.scenes, ...app.groups].filter((user) => user.fixtures.includes(fixture.id));
    const text = users.length > 0
      ? t('fixtures.deleteUsed', { names: users.map((user) => user.name).join(', ') })
      : t('fixtures.deleteUnused');
    const yes = await ask({
      title: t('form.deleteTitle', { name: fixture.name }), text, action: t('form.delete'), danger: true,
    });
    if (!yes || !await app.save('DELETE', `api/fixtures/${id}`)) return;
    saved = JSON.stringify(model);
    app.navigate('#/fixtures');
  }

  const bar = editorBar({
    title: isNew ? t('fixtures.new') : fixture.name, back: '#/fixtures', onSave: save,
  });
  const element = el('div', { className: 'stack' },
    bar.element,
    warnings,
    el('section', { className: 'panel' },
      field(t('form.name'), nameInput(model.name, (name) => { model.name = name; update(); })),
      el('div', { className: 'columns' },
        field(t('fixtures.address'), address, t('fixtures.addressHint')),
        field(t('fixtures.footprint'), footprint)),
      range),
    el('section', { className: 'panel' },
      el('h3', {}, t('fixtures.layout')),
      field(t('fixtures.template'), template),
      channels,
      fixedHint,
      darkHint,
      shutter),
    ...(isNew ? [] : [button(t('form.delete'), remove, 'danger')]));
  renderChannels();
  update();
  return { element, isDirty };
}
