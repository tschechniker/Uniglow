// SPDX-License-Identifier: GPL-3.0-or-later
// The part of the scene editor for zoom, focus, gobo, prism and the like. It only
// shows what the scene sets. Everything else stays in the normal position.
import { button } from './controls.js';
import { el } from './dom.js';
import { formatNumber, t } from './i18n.js';
import { PART_CAPABILITIES } from './layers.js';
import { createSlider } from './slider.js';

// The values of new settings, so that there is something to see.
const FIRST = {
  zoom: 0.5, focus: 0.5, iris: 0.6, frost: 0.4, gobo: 0, goboRotation: 0.3, prism: 1, prismRotation: 0.3,
};

// A slider between the two ends of a function, in words instead of DMX values.
export function createBeamSlider(name, value, onInput) {
  const isReversed = name === 'iris'; // the normal position comes first
  const ends = name.endsWith('Rotation')
    ? [t('beam.stop'), t(`beam.${name}.high`)] : [t(`beam.${name}.low`), t(`beam.${name}.high`)];
  if (isReversed) ends.reverse();
  const turn = (percent) => (isReversed ? 100 - percent : percent);
  const slider = createSlider({
    label: t(`function.${name}`),
    min: 0,
    max: 100,
    format: (percent) => ({ 0: ends[0], 100: ends[1] }[percent] ?? `${formatNumber(percent)} %`),
    onInput: (percent) => onInput(turn(percent) / 100),
  });
  slider.set(turn(Math.round(value * 100)));
  slider.element.append(el('span', { className: 'ends', ariaHidden: 'true' }, ...ends.map((end) => el('small', {}, end))));
  return slider.element;
}

// Lights with names for their gobos have a button for each. lists has the named gobos of each light,
// empty for lights without names. Those need the DMX value.
function createGoboControl(label, value, onInput, lists) {
  const slider = createSlider({
    label: lists.some(({ length }) => length > 0) ? t('gobos.dmx') : label,
    min: 0,
    max: 255,
    format: (number) => formatNumber(number),
    onInput: (number) => { last = number; onInput(number); },
  });
  let last = typeof value === 'number' ? value : 0;
  slider.set(last);
  const names = [...new Set(lists.flat().map(({ name }) => name))];
  if (typeof value === 'string' && !names.includes(value)) names.push(value);
  if (names.length === 0) return slider.element;

  const canUseNumber = typeof value === 'number' || lists.some(({ length }) => length === 0);
  const note = el('small', { role: 'status' });
  const chips = [...names, ...(canUseNumber ? [null] : [])].map((name) => {
    const chip = button(name ?? t('gobos.dmx'), () => {
      show(name);
      onInput(name ?? last);
    }, 'chip');
    return [name, chip];
  });
  function show(chosen) {
    for (const [name, chip] of chips) chip.ariaPressed = String(name === chosen);
    slider.element.hidden = chosen !== null;
    const count = lists.filter((gobos) => gobos.some(({ name }) => name === chosen)).length;
    note.textContent = chosen === null || count === lists.length ? ''
      : t(count === 0 ? 'gobos.missing' : 'gobos.partly');
  }
  show(typeof value === 'string' ? value : null);
  return el('div', { className: 'stack tight' }, el('span', {}, label),
    el('div', { className: 'colors', role: 'group', ariaLabel: label }, ...chips.map(([, chip]) => chip)),
    note, slider.element);
}

function createControl(name, value, onInput, lists) {
  const label = t(`function.${name}`);
  if (name === 'gobo') return createGoboControl(label, value, onInput, lists);
  if (name !== 'prism') return createBeamSlider(name, value, onInput);
  const choices = ['low', 'high'].map((end, i) => {
    const choice = button(t(`beam.prism.${end}`), () => {
      choices.forEach((other, k) => { other.ariaPressed = String(k === i); });
      onInput(i);
    }, 'chip');
    choice.ariaPressed = String(value === i);
    return choice;
  });
  return el('div', { className: 'stack tight' }, el('span', {}, label),
    el('div', { className: 'colors', role: 'group', ariaLabel: label }, ...choices));
}

// capabilitiesOf, nameOf and gobosOf tell about a target of the scene. gobosOf returns the list of
// named gobos for each light with a gobo.
export function createBeamEditor({ scene, capabilitiesOf, nameOf, gobosOf, changed }) {
  const functions = PART_CAPABILITIES.beam;
  // What applies to all targets, also to those that are added later.
  const shared = new Map(functions.flatMap((name) => {
    const target = scene.targets.find(({ base }) => base[name] !== undefined);
    return target ? [[name, target.base[name]]] : [];
  }));
  const used = () => functions.filter((name) => shared.has(name));
  const targetsWith = (name) => scene.targets.filter((target) => capabilitiesOf(target).includes(name));
  let isChoosing = false;
  const notes = new Map();

  const settings = el('div', { className: 'stack' });
  const actions = el('div', { className: 'stack tight' });
  const single = el('div', { className: 'stack' });
  const details = el('details', { className: 'card' },
    el('summary', {}, el('strong', {}, t('scenes.beamSingle'))), single);
  const hint = el('small');
  const element = el('section', { className: 'panel' },
    el('h3', {}, t('part.beam')), hint, settings, actions, details);

  function showNotes() {
    for (const [name, note] of notes) {
      const differs = targetsWith(name).some(({ base }) => base[name] !== shared.get(name));
      const text = differs ? t('scenes.beamDiffers') : '';
      if (note.textContent !== text) note.textContent = text;
    }
  }

  function setAll(name, value) {
    shared.set(name, value);
    for (const { base } of scene.targets) base[name] = value;
  }

  function firstValue(name) {
    const gobos = name === 'gobo' ? scene.targets.flatMap(gobosOf).flat() : [];
    return (gobos.find(({ value }) => value > 0) ?? gobos[0])?.name ?? FIRST[name];
  }

  function add(name) {
    setAll(name, firstValue(name));
    isChoosing = false;
    render();
    settings.querySelector(`[data-key="${name}"] :is(input, button)`).focus();
    changed();
  }

  function remove(name) {
    shared.delete(name);
    for (const { base } of scene.targets) delete base[name];
    render();
    actions.querySelector('button')?.focus();
    changed();
  }

  function createSetting(name) {
    const label = t('scenes.removeEffect', { name: t(`function.${name}`) });
    const close = button('×', () => remove(name), 'quiet');
    close.ariaLabel = close.title = label;
    const note = el('small', { role: 'status' });
    notes.set(name, note);
    const setting = el('div', { className: 'setting' }, createControl(name, shared.get(name), (value) => {
      setAll(name, value);
      renderSingle();
      showNotes();
      changed();
    }, scene.targets.flatMap(gobosOf)), close, note);
    setting.dataset.key = name;
    return setting;
  }

  function renderActions() {
    const free = functions.filter((name) => !shared.has(name) && targetsWith(name).length > 0);
    if (!isChoosing) {
      actions.replaceChildren(...(free.length > 0 ? [button(t('scenes.addBeam'), () => {
        isChoosing = true;
        renderActions();
        actions.querySelector('button').focus();
      })] : []));
      return;
    }
    actions.replaceChildren(el('div', { className: 'colors', role: 'group', ariaLabel: t('scenes.addBeam') },
      ...free.map((name) => button(t(`function.${name}`), () => add(name), 'chip')),
      button(t('form.cancel'), () => {
        isChoosing = false;
        renderActions();
        actions.querySelector('button')?.focus();
      }, 'quiet')));
  }

  // The same settings again for each target that has them.
  function renderSingle() {
    const able = scene.targets.filter((target) => used().some((name) => capabilitiesOf(target).includes(name)));
    details.hidden = able.length < 2;
    single.replaceChildren(...(details.hidden ? [] : able.map((target) => el('div', { className: 'stack', role: 'group', ariaLabel: nameOf(target) },
      el('strong', {}, nameOf(target)),
      ...used().filter((name) => capabilitiesOf(target).includes(name)).map(
        (name) => createControl(name, target.base[name] ?? shared.get(name), (value) => {
          target.base[name] = value;
          showNotes();
          changed();
        }, gobosOf(target)))))));
  }

  function render() {
    element.hidden = !scene.parts.includes('beam');
    notes.clear();
    settings.replaceChildren(...used().map(createSetting));
    settings.hidden = shared.size === 0;
    hint.textContent = t(shared.size > 0 ? 'scenes.beamHint' : 'scenes.beamEmpty');
    renderActions();
    renderSingle();
    showNotes();
  }

  return { element, render, values: () => Object.fromEntries(shared) };
}
