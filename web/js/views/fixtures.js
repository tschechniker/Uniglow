// SPDX-License-Identifier: GPL-3.0-or-later
import { request } from '../api.js';
import {
  ask, button, checkbox, editorBar, field, groupedSelect, isNameValid, MAX_NAME_BYTES, nameInput, numberInput, select,
} from '../controls.js';
import { createDipSwitches } from '../dip-switches.js';
import { el } from '../dom.js';
import {
  BEAM, FILTERS, findOverlaps, FIXED, fromFunctions, FUNCTION_GROUPS, hasLight, lastChannel, loadGobos,
  MAX_FUNCTIONS, MAX_GOBO_BYTES, MAX_GOBOS, MAX_SECTIONS, nextFreeAddress, sectionIds, SHAREABLE, SHARED, TEMPLATES, toFixedValues, toFunctions, toSectionNumbers,
  UNIVERSE,
} from '../fixture-model.js';
import { t } from '../i18n.js';
import { createGroupList } from './groups.js';
import { createLightSearch, forgetSearch, loadChoice } from './light-search.js';
import { createSwitchList } from './switches.js';

const MAX_FOOTPRINT = 128; // more is possible through the API
const RANGES = { pan: 'panRange', tilt: 'tiltRange' }; // in degrees
const DIMMER_RANGE = { dimmerOff: 0, dimmerLow: 0, dimmerHigh: 255 }; // raw DMX values
const MIN_RANGE = 10;
const MAX_RANGE = 1080;

export function functionName(name) {
  if (!name) return t('function.unused');
  const [capability, fine] = name.split('.');
  const text = t(`function.${capability}`);
  return fine ? t('function.fine', { name: text }) : text;
}

export function createFixtureList(app) {
  forgetSearch();
  const sorted = [...app.devices].sort((a, b) => a.address - b.address);
  const items = sorted.map((fixture) => el('li', {},
    el('a', { href: `#/fixtures/${fixture.id}`, className: 'item' },
      el('strong', {}, fixture.name),
      el('span', {}, [
        t('fixtures.channels', { first: fixture.address, last: lastChannel(fixture) }),
        ...(fixture.sections ? [t('fixtures.sectionCount', { count: fixture.sections.length })] : []),
      ].join(' · ')))));
  const used = app.devices.reduce((sum, fixture) => sum + fixture.footprint, 0);
  return {
    element: el('div', { className: 'stack' },
      el('div', { className: 'bar' },
        el('h2', {}, t('nav.fixtures')),
        el('a', { href: '#/fixtures/new', className: 'button primary' }, t('fixtures.add'))),
      el('p', { className: 'muted' }, t('fixtures.used', { used, total: UNIVERSE })),
      items.length > 0
        ? el('ul', { className: 'list' }, ...items)
        : el('p', { className: 'empty' }, t('fixtures.none')),
      createGroupList(app),
      createSwitchList(app)),
  };
}

// A new fixture starts with the search for the light. For others, the search is a step of its own.
export async function openFixture(app, id, path) {
  if (id !== 'new' && path.length === 0) return createFixtureEditor(app, id);
  const choice = await loadChoice(id, path);
  return choice ? createFixtureEditor(app, id, choice) : createLightSearch(app, id, path);
}

// The first name that no fixture has yet: "Spot 3" after "Spot 1" and "Spot 2", otherwise "Spot (2)".
function findFreeName(name, devices) {
  const names = devices.map((device) => device.name);
  if (!names.includes(name)) return shorten(name);
  const [, base, number] = /^(.*\S) (\d+)$/.exec(name) ?? [];
  const isRow = base && names.some((other) => other !== name && other.startsWith(`${base} `)
    && /^\d+$/.test(other.slice(base.length + 1)));
  const stem = isRow ? base : name.replace(/ \(\d+\)$/, '');
  for (let i = isRow ? Number(number) + 1 : 2; ; ++i) {
    const end = isRow ? ` ${i}` : ` (${i})`;
    const result = shorten(stem, end.length) + end;
    if (!names.includes(result)) return result;
  }
}

function shorten(name, reserved = 0) {
  const letters = [...name];
  while (letters.length > 0 && !isNameValid(letters.join(''), MAX_NAME_BYTES - reserved)) letters.pop();
  return letters.join('').trim();
}

// The choice is the result of the search for a light, see loadChoice().
async function createFixtureEditor(app, id, choice = null) {
  const isNew = id === 'new';
  const stored = isNew
    ? { name: choice.name ? findFreeName(choice.name, app.devices) : '', address: 1, footprint: 4, shutterOpen: 255, shutterClosed: 0, ...DIMMER_RANGE, panRange: 540, tiltRange: 270, channels: [] }
    : await request('GET', `api/fixtures/${id}`);
  // The names of the sections belong to this fixture and stay.
  const fixture = choice?.profile ? { ...stored, ...choice.profile, sections: choice.profile.sections?.map(
    (section, i) => ({ name: section.name || stored.sections?.[i]?.name || '' })) } : stored;
  const isKnown = Boolean(choice?.profile) && isNew; // so the layout needs no attention
  const otherGobos = await loadGobos(app.devices.filter((device) => device.id !== fixture.id));
  const model = {
    name: fixture.name,
    address: fixture.address,
    functions: isNew && !isKnown ? [...TEMPLATES.dimmerRgb] : toFunctions(fixture),
    sections: isNew && !isKnown ? [] : toSectionNumbers(fixture), // the number of the section for each channel
    sectionNames: fixture.sections?.map((section) => section.name) ?? [''],
    fixedValues: toFixedValues(fixture),
    shutterOpen: fixture.shutterOpen,
    shutterClosed: fixture.shutterClosed,
    ...Object.fromEntries(Object.keys(DIMMER_RANGE).map((key) => [key, fixture[key]])),
    panRange: fixture.panRange,
    tiltRange: fixture.tiltRange,
    beam: Object.fromEntries(Object.entries(BEAM).map(([name, usual]) => [name, { ...usual, ...fixture.beam?.[name] }])),
  };
  model.gobos = (fixture.gobos ?? []).map((gobo) => ({ ...gobo }));
  let { revision } = fixture;
  let sectionCount = model.sectionNames.length;
  const savedCount = isNew ? 0 : stored.sections?.length ?? 1;
  let hasSharedDimmer = true; // for templates
  if (isNew) model.address = nextFreeAddress(app.devices, { footprint: model.functions.length }) || 1;

  // The model keeps what belongs to sections beyond the number, because that
  // number changes with every digit that is typed.
  const sectionOf = (i) => {
    const number = model.sections[i] ?? 1;
    return number === SHARED && sectionCount === 1 ? 1 : number;
  };
  const functionOf = (i) => {
    const name = model.functions[i];
    return name === FIXED || sectionOf(i) <= sectionCount ? name : '';
  };
  const layout = () => ({
    functions: model.functions.map((_, i) => functionOf(i)),
    sections: model.functions.map((_, i) => sectionOf(i)),
    sectionNames: model.sectionNames.slice(0, sectionCount),
    fixedValues: model.fixedValues,
  });
  const content = () => {
    const current = layout();
    return {
      name: model.name,
      address: model.address,
      footprint: model.functions.length,
      shutterOpen: model.shutterOpen,
      shutterClosed: model.shutterClosed,
      ...Object.fromEntries([...Object.keys(DIMMER_RANGE), ...Object.values(RANGES)].map(
        (key) => [key, Number.isInteger(model[key]) ? model[key] : fixture[key]])),
      beam: Object.fromEntries(beamFunctions(current.functions).map((name) => [name, model.beam[name]])),
      ...(current.functions.includes('gobo') && { gobos: model.gobos }),
      ...(sectionCount > 1 && { sections: current.sectionNames.map((name) => ({ name })) }),
      channels: fromFunctions(current),
    };
  };
  const hasDimmerRange = () => Object.entries(DIMMER_RANGE).some(([key, value]) => model[key] !== value);
  const beamFunctions = (functions) => Object.keys(BEAM).filter((name) => functions.includes(name));
  const sectionText = (number) => model.sectionNames[number - 1] || String(number);
  let saved = choice && !isNew ? '' : JSON.stringify(content());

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
      for (const other of findOverlaps(app.devices, candidate())) {
        problems.push(t('fixtures.overlap', {
          first: Math.max(address, other.address),
          last: Math.min(address + footprint - 1, lastChannel(other)),
          name: other.name,
        }));
      }
    }
    const current = layout();
    const { functions } = current;
    const main = functions.filter((name) => name && name !== FIXED && !name.endsWith('.fine'));
    if (main.length > MAX_FUNCTIONS) problems.push(t('fixtures.tooManyFunctions'));
    for (let section = sectionCount > 1 ? SHARED : 1; section <= sectionCount; ++section) {
      const own = functions.filter((name, i) => name && name !== FIXED && current.sections[i] === section);
      if (own.length === 0 && section !== SHARED && sectionCount > 1) {
        problems.push(t('fixtures.sectionEmpty', { name: sectionText(section) }));
      }
      if (own.some((name) => name in FILTERS) && own.some((name) => Object.values(FILTERS).includes(name))) {
        problems.push(t('fixtures.mixedColors'));
      }
      for (const name of new Set(own)) {
        if (own.filter((other) => other === name).length > 1) {
          problems.push(t(sectionCount > 1 && section !== SHARED ? 'fixtures.duplicateIn' : 'fixtures.duplicate',
            { name: functionName(name), section: sectionText(section) }));
        }
        if (name.endsWith('.fine') && !own.includes(name.replace('.fine', ''))) {
          problems.push(t('fixtures.fineAlone', { name: functionName(name) }));
        }
      }
    }
    if (!model.sectionNames.slice(0, sectionCount).every((name) => name === '' || isNameValid(name))) {
      problems.push(t('form.nameTooLong'));
    }
    functions.forEach((name, i) => {
      if (name === FIXED && !Number.isInteger(model.fixedValues[i])) {
        problems.push(t('fixtures.fixedInvalid', { number: i + 1 }));
      }
    });
    if (functions.includes('shutter')
        && !(Number.isInteger(model.shutterOpen) && Number.isInteger(model.shutterClosed))) {
      problems.push(t('fixtures.shutterInvalid'));
    }
    if (functions.includes('dimmer')) {
      if (!Object.keys(DIMMER_RANGE).every((key) => Number.isInteger(model[key]))) {
        problems.push(t('fixtures.dimmerInvalid'));
      } else if (functions.includes('dimmer.fine') && hasDimmerRange()) {
        problems.push(t('fixtures.dimmerFine'));
      }
    }
    for (const name of beamFunctions(functions)) {
      if (!Object.values(model.beam[name]).every(Number.isFinite)) {
        problems.push(t('fixtures.beamInvalid', { name: functionName(name) }));
      }
    }
    if (functions.includes('gobo')) {
      if (!model.gobos.every(({ name, value }) => isNameValid(name, MAX_GOBO_BYTES) && Number.isInteger(value))) {
        problems.push(t('fixtures.goboInvalid'));
      }
      const names = model.gobos.map(({ name }) => name);
      const twice = names.find((name, i) => name && names.indexOf(name) !== i);
      if (twice) problems.push(t('fixtures.goboTwice', { name: twice }));
    }
    // An invalid number is only a problem while its field is visible.
    if (Object.entries(RANGES).some(([name, key]) => functions.includes(name) && !Number.isInteger(model[key]))) {
      problems.push(t('fixtures.rangeInvalid', { min: MIN_RANGE, max: MAX_RANGE }));
    }
    return problems;
  }

  const lightAddress = el('output', {});
  const warnings = el('div', { className: 'warnings', role: 'status' });
  const range = el('p', { className: 'muted' });
  const channels = el('ol', { className: 'channels' });
  const shutter = el('div', { className: 'columns' });
  const dimmerRange = el('details', { className: 'card', open: hasDimmerRange() },
    el('summary', {}, el('strong', {}, t('fixtures.dimmerRange'))),
    el('small', {}, t('fixtures.dimmerHint')),
    el('div', { className: 'columns' }, ...Object.keys(DIMMER_RANGE).map((key) => field(t(`fixtures.${key}`),
      numberInput({
        value: model[key], min: 0, max: 255, onChange: (number) => { model[key] = number; update(); },
      })))));
  const motion = el('div', { className: 'columns' }, ...Object.entries(RANGES).map(([name, key]) => {
    const input = numberInput({
      value: model[key], min: MIN_RANGE, max: MAX_RANGE, onChange: (value) => { model[key] = value; update(); },
    });
    const element = field(t(`fixtures.${key}`), input);
    element.dataset.function = name;
    return element;
  }));
  const motionHint = el('small', {}, t('fixtures.rangeHint'));
  const fixedHint = el('p', { className: 'muted' }, t('fixtures.fixedHint'));
  const noFunctionHint = el('p', { className: 'muted' }, t('fixtures.noFunction'));
  const fewerHint = el('p', { className: 'notice', role: 'status' });
  const filterHint = el('p', { className: 'muted', role: 'status' });
  const darkHint = el('p', { className: 'muted', role: 'status' });

  const address = numberInput({
    value: model.address,
    min: 1,
    max: UNIVERSE,
    onChange: (value) => { model.address = value; update(); },
  });
  const dip = createDipSwitches();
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
  const sections = numberInput({
    value: sectionCount,
    min: 1,
    max: MAX_SECTIONS,
    onChange: (value) => {
      if (!Number.isInteger(value)) return;
      sectionCount = value;
      while (model.sectionNames.length < value) model.sectionNames.push('');
      renderSectionNames();
      renderChannels();
      update();
    },
  });
  const sectionNames = el('div', { className: 'columns' });
  const nameDetails = el('details', { className: 'card', open: model.sectionNames.some(Boolean) },
    el('summary', {}, el('strong', {}, t('fixtures.sectionNames'))), sectionNames);
  const sharedDimmer = checkbox(t('fixtures.sharedDimmer'), hasSharedDimmer, (checked) => {
    hasSharedDimmer = checked;
  });
  const templateHint = el('small', {}, t('fixtures.templateHint'));

  function renderSectionNames() {
    nameDetails.hidden = sharedDimmer.hidden = templateHint.hidden = sectionCount === 1;
    sectionNames.replaceChildren(...model.sectionNames.slice(0, sectionCount).map((name, i) => {
      const input = el('input', { type: 'text', value: name, maxLength: 32, autocomplete: 'off' });
      input.addEventListener('input', () => {
        model.sectionNames[i] = input.value.trim();
        renderChannels(); // the sections to choose from have other names
        update();
      });
      return field(t('fixtures.sectionLabel', { number: i + 1 }), input);
    }));
  }

  const template = select(
    [['', t('fixtures.chooseTemplate')], ...Object.keys(TEMPLATES).map((key) => [key, t(`template.${key}`)])],
    '',
    (key) => {
      if (!key) return;
      const front = sectionCount > 1 && hasSharedDimmer ? ['dimmer'] : [];
      model.functions = [...front];
      model.sections = front.map(() => SHARED);
      for (let section = 1; section <= sectionCount; ++section) {
        model.functions.push(...TEMPLATES[key]);
        model.sections.push(...TEMPLATES[key].map(() => section));
      }
      footprint.max = Math.max(MAX_FOOTPRINT, model.functions.length);
      footprint.value = model.functions.length;
      template.value = '';
      renderChannels();
      update();
    },
  );

  function renderChannels() {
    const groups = Object.entries(FUNCTION_GROUPS).map(([group, names]) => [
      t(`functions.${group}`), names.map((name) => [name, functionName(name)])]);
    const sectionOptions = Array.from({ length: sectionCount }, (_, i) => [i + 1, sectionText(i + 1)]);
    const canShare = (name) => SHAREABLE.includes(name.split('.')[0]);
    channels.replaceChildren(...model.functions.map((_, i) => {
      const choice = groupedSelect(['', functionName('')], groups, functionOf(i), (value) => {
        const number = sectionOf(i);
        if (number > sectionCount || (number === SHARED && !canShare(value))) model.sections[i] = 1;
        model.functions[i] = value;
        renderValue();
        renderSection();
        renderBeam();
        renderShutter();
        update();
      });
      const row = el('li', {}, el('label', {}, el('span', { className: 'number' }), choice));
      function renderValue() {
        row.querySelector('.fixed')?.remove();
        if (functionOf(i) !== FIXED) return;
        model.fixedValues[i] ??= 0;
        row.append(el('label', { className: 'fixed' }, el('span', {}, t('fixtures.fixedValue')),
          numberInput({
            value: model.fixedValues[i],
            min: 0,
            max: 255,
            onChange: (number) => { model.fixedValues[i] = number; update(); },
          })));
      }
      function renderSection() {
        row.querySelector('.section')?.remove();
        const name = functionOf(i);
        if (sectionCount === 1 || !name || name === FIXED) return;
        const all = canShare(name) ? [[SHARED, t('fixtures.shared')], ...sectionOptions] : sectionOptions;
        row.append(el('label', { className: 'section' }, el('span', {}, t('fixtures.channelSection')),
          select(all, sectionOf(i), (value) => { model.sections[i] = Number(value); update(); })));
      }
      renderValue();
      renderSection();
      return row;
    }));
    renderBeam();
    renderShutter();
  }

  // The values apply to all channels with this function, so only the first one shows them.
  function renderBeam() {
    const functions = model.functions.map((_, i) => functionOf(i));
    [...channels.children].forEach((row, i) => {
      const name = functions[i];
      const shown = (name in BEAM || name === 'gobo') && functions.indexOf(name) === i ? name : '';
      const current = row.querySelector('.beam');
      if ((current?.dataset.function ?? '') === shown) return;
      current?.remove();
      if (shown) row.append(shown === 'gobo' ? createGobos() : createBeamValues(shown));
    });
  }

  function createBeamValues(name) {
    const values = model.beam[name];
    const label = (key) => t(key === 'rest' || key === 'stop' ? `beam.${key}` : `beam.${name}.${key}`);
    // Percent with one decimal are about as fine as a channel with 8 bits.
    const shown = (key) => (key === 'rest' ? Math.round(values.rest * 1000) / 10 : values[key]);
    const summary = el('span', {});
    const describe = () => {
      summary.textContent = Object.keys(values).map((key) => {
        const value = Number.isFinite(values[key]) ? shown(key) : '?';
        return `${label(key)} ${value}${key === 'rest' ? ' %' : ''}`;
      }).join(' · ');
    };
    describe();
    const element = el('details', { className: 'beam' },
      el('summary', {}, summary),
      el('small', {}, t('rest' in values ? 'beam.restHint' : 'beam.hint', { low: label('low'), high: label('high') })),
      ...Object.keys(values).map((key) => el('label', {},
        el('span', {}, key === 'rest' ? t('beam.restPercent') : label(key)),
        numberInput({
          value: shown(key),
          min: 0,
          max: key === 'rest' ? 100 : 255,
          step: key === 'rest' ? 0.1 : 1,
          onChange: (number) => {
            values[key] = key === 'rest' ? Math.round(number * 10) / 1000 : number;
            describe();
            update();
          },
        }))));
    element.dataset.function = name;
    return element;
  }

  // The names of the gobos, so that scenes can offer them instead of numbers.
  function createGobos() {
    const summary = el('span', {});
    const list = el('div', { className: 'stack tight' });
    const suggestions = el('datalist', { id: 'gobo-names' }, ...[...new Set(
      [...otherGobos.values()].flat().map(({ name }) => name))].map((name) => el('option', { value: name })));
    const describe = () => {
      summary.textContent = model.gobos.length > 0
        ? model.gobos.map(({ name, value }) => `${name || '?'} ${Number.isInteger(value) ? value : '?'}`).join(' · ')
        : t('gobos.none');
      copy.element.hidden = copy.lists.every((gobos) => JSON.stringify(gobos) === JSON.stringify(model.gobos));
      add.hidden = model.gobos.length >= MAX_GOBOS;
    };
    const changed = () => {
      describe();
      update();
    };
    const add = button(t('gobos.add'), () => {
      model.gobos.push({ name: '', value: NaN });
      renderList();
      changed();
      list.lastElementChild.querySelector('input').focus();
    });
    const copy = createGoboCopy(() => {
      renderList();
      changed();
      add.focus();
    });

    function renderList() {
      list.replaceChildren(...model.gobos.map((gobo, i) => {
        const name = nameInput(gobo.name, (text) => { gobo.name = text; changed(); }, MAX_GOBO_BYTES);
        name.setAttribute('list', suggestions.id);
        name.placeholder = t('form.name');
        name.ariaLabel = t('gobos.name', { number: i + 1 });
        const value = numberInput({
          value: Number.isInteger(gobo.value) ? gobo.value : '',
          min: 0,
          max: 255,
          onChange: (number) => { gobo.value = number; changed(); },
        });
        value.placeholder = 'DMX';
        value.ariaLabel = t('gobos.value', { number: i + 1 });
        const remove = button('×', () => {
          model.gobos.splice(i, 1);
          renderList();
          changed();
          add.focus();
        }, 'quiet');
        remove.ariaLabel = remove.title = t('gobos.remove', { number: i + 1 });
        return el('div', { className: 'gobo' }, name, value, remove);
      }));
    }

    const element = el('details', { className: 'beam' }, el('summary', {}, summary),
      el('div', { className: 'stack tight' }, el('small', {}, t('gobos.hint')), list, add, copy.element, suggestions));
    element.dataset.function = 'gobo';
    renderList();
    describe();
    return element;
  }

  // Lights of the same type have the same gobos, so each list appears once.
  function createGoboCopy(onCopy) {
    const choices = new Map();
    for (const device of app.devices) {
      const gobos = otherGobos.get(device.id);
      if (!gobos) continue;
      const key = JSON.stringify(gobos);
      choices.set(key, { gobos, names: [...(choices.get(key)?.names ?? []), device.name] });
    }
    const entries = [...choices.values()];
    const choice = select(
      [['', t('gobos.copy')], ...entries.map(({ names }, i) => [i, names.join(', ')])], '', (i) => {
        if (i === '') return;
        model.gobos = entries[i].gobos.map((gobo) => ({ ...gobo }));
        choice.value = '';
        onCopy();
      });
    choice.ariaLabel = t('gobos.copy');
    return { element: choice, lists: entries.map(({ gobos }) => gobos) };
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

  const isDirty = () => JSON.stringify(content()) !== saved;

  function update() {
    const problems = findProblems();
    const { footprint: size, address: start } = candidate();
    warnings.replaceChildren(...problems.map((text) => el('p', {}, text)));
    const free = nextFreeAddress(app.devices, candidate());
    const blocked = !Number.isInteger(start) || start + size - 1 > UNIVERSE
      || findOverlaps(app.devices, candidate()).length > 0;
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
    dip.update(start);
    range.textContent = Number.isInteger(start)
      ? t('fixtures.channels', { first: start, last: start + size - 1 }) : '';
    [...channels.children].forEach((row, i) => {
      row.querySelector('.number').textContent = Number.isInteger(start)
        ? t('fixtures.channelNumber', { number: i + 1, dmx: start + i }) : i + 1;
    });
    const hasFixed = model.functions.includes(FIXED);
    fixedHint.hidden = !hasFixed;
    // Without a light source or a shutter, nothing is left that could turn it off.
    const { functions } = layout();
    for (const element of motion.children) element.hidden = !functions.includes(element.dataset.function);
    dimmerRange.hidden = !functions.includes('dimmer');
    motion.hidden = motionHint.hidden = [...motion.children].every((element) => element.hidden);
    const staysOn = hasFixed && !functions.includes('shutter') && !hasLight(functions)
      && !functions.some((name) => name in FILTERS);
    // Such a device is only for switches. Sections always need a function.
    noFunctionHint.hidden = sectionCount > 1 || functions.some((name) => name && name !== FIXED);
    fewerHint.textContent = sectionCount < savedCount ? t('fixtures.fewerSections') : '';
    filterHint.textContent = functions.some((name) => name in FILTERS)
      && !functions.includes('dimmer') && !functions.includes('shutter') ? t('fixtures.filtersOnly') : '';
    darkHint.textContent = staysOn ? t('fixtures.staysOn') : '';
    lightAddress.textContent = Number.isInteger(start) ? start : '–';
    bar.update({ dirty: isNew || isDirty(), valid: problems.length === 0 });
  }

  async function save() {
    const body = { ...(isNew ? {} : { revision }), ...content() };
    const result = isNew
      ? await app.save('POST', 'api/fixtures', body)
      : await app.save('PUT', `api/fixtures/${id}`, body);
    if (!result) return;
    revision = result.revision;
    saved = JSON.stringify(content());
    app.navigate('#/fixtures');
  }

  async function remove() {
    const ids = sectionIds(fixture);
    const users = [
      ...[...app.scenes, ...app.groups].filter((user) => user.fixtures.some((used) => ids.includes(used))),
      ...app.switches.filter(({ channels: used }) => used.some((channel) => channel.fixture === fixture.id)),
    ];
    const text = users.length > 0
      ? t('fixtures.deleteUsed', { names: users.map((user) => user.name).join(', ') })
      : t('fixtures.deleteUnused');
    const yes = await ask({
      title: t('form.deleteTitle', { name: fixture.name }), text, action: t('form.delete'), danger: true,
    });
    if (!yes || !await app.save('DELETE', `api/fixtures/${id}`)) return;
    saved = JSON.stringify(content());
    app.navigate('#/fixtures');
  }

  const bar = editorBar({
    title: choice?.light?.model ?? (isNew ? t('fixtures.new') : fixture.name),
    back: choice?.back ?? '#/fixtures',
    onSave: save,
  });
  // The same has to be set on the light itself.
  const onLight = choice?.light ? [el('section', { className: 'panel on-light' },
    el('h3', {}, t('light.setUp')),
    el('dl', {},
      el('dt', {}, t('light.mode')),
      el('dd', {}, t(fixture.footprint === 1 ? 'light.oneChannel' : 'light.channels', { count: fixture.footprint })),
      el('dt', {}, t('light.address')), el('dd', {}, lightAddress)),
    ...(choice.mode ? [el('small', {}, t('light.modeName', { name: choice.mode }))] : []),
    el('small', {}, t('light.check')))] : [];
  const size = [
    field(t('fixtures.footprint'), footprint),
    field(t('fixtures.sections'), sections, t('fixtures.sectionsHint')),
  ];
  const layoutPanel = [
    ...(isNew ? [] : [el('a', { href: `#/fixtures/${id}/search`, className: 'button' }, t('light.find'))]),
    sharedDimmer,
    field(t('fixtures.template'), template),
    templateHint,
    channels,
    noFunctionHint,
    fixedHint,
    filterHint,
    darkHint,
    dimmerRange,
    shutter,
    motion,
    motionHint,
  ];
  const element = el('div', { className: 'stack' },
    bar.element,
    warnings,
    ...onLight,
    el('section', { className: 'panel' },
      field(t('form.name'), nameInput(model.name, (name) => { model.name = name; update(); })),
      el('div', { className: 'columns' },
        el('div', { className: 'field-row' },
          field(t('fixtures.address'), address, t('fixtures.addressHint')),
          dip.element),
        ...(isKnown ? [] : size)),
      range,
      fewerHint,
      nameDetails),
    isKnown
      ? el('details', { className: 'panel' },
        el('summary', {}, el('strong', {}, t('fixtures.layout'))),
        el('div', { className: 'stack' }, el('div', { className: 'columns' }, ...size), ...layoutPanel))
      : el('section', { className: 'panel' }, el('h3', {}, t('fixtures.layout')), ...layoutPanel),
    ...(isNew ? [] : [button(t('form.delete'), remove, 'danger')]));
  renderSectionNames();
  renderChannels();
  update();
  return { element, isDirty };
}
