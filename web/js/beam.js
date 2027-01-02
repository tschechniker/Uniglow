// SPDX-License-Identifier: GPL-3.0-or-later
// The part of the scene editor for zoom, focus, gobo, prism and the like. It only
// shows what the scene sets. Everything else stays in the normal position.
import { button, field, select } from './controls.js';
import { el } from './dom.js';
import { newBeam } from './effects.js';
import { formatNumber, t } from './i18n.js';
import { PART_CAPABILITIES } from './layers.js';
import { createSlider } from './slider.js';

// The values of new settings, so that there is something to see.
const FIRST = {
  zoom: 0.5, focus: 0.5, iris: 0.6, frost: 0.4, gobo: 0, goboRotation: 0.3, prism: 1, prismRotation: 0.3,
};

// A slider between the two ends of a function, in words instead of DMX values.
export function createBeamSlider(name, value, onInput, label = t(`function.${name}`)) {
  const isReversed = name === 'iris'; // the normal position comes first
  const ends = name.endsWith('Rotation')
    ? [t('beam.stop'), t(`beam.${name}.high`)] : [t(`beam.${name}.low`), t(`beam.${name}.high`)];
  if (isReversed) ends.reverse();
  const turn = (percent) => (isReversed ? 100 - percent : percent);
  const slider = createSlider({
    label,
    min: 0,
    max: 100,
    format: (percent) => ({ 0: ends[0], 100: ends[1] }[percent] ?? `${formatNumber(percent)} %`),
    onInput: (percent) => onInput(turn(percent) / 100),
  });
  slider.set(turn(Math.round(value * 100)));
  slider.element.append(el('span', { className: 'ends', ariaHidden: 'true' }, ...ends.map((end) => el('small', {}, end))));
  return slider.element;
}

function createGoboSlider(label, value, onInput) {
  const slider = createSlider({ label, min: 0, max: 255, format: (number) => formatNumber(number), onInput });
  slider.set(value);
  return slider.element;
}

const namesOf = (lists) => [...new Set(lists.flat().map(({ name }) => name))];

// Lights with names for their gobos have a button for each. lists has the named gobos of each light,
// empty for lights without names. Those need the DMX value.
function createGoboControl(label, value, onInput, lists) {
  let last = typeof value === 'number' ? value : 0;
  const names = namesOf(lists);
  const slider = createGoboSlider(names.length > 0 ? t('gobos.dmx') : label, last, (number) => {
    last = number;
    onInput(number);
  });
  if (typeof value === 'string' && !names.includes(value)) names.push(value);
  if (names.length === 0) return slider;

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
    slider.hidden = chosen !== null;
    const count = lists.filter((gobos) => gobos.some(({ name }) => name === chosen)).length;
    note.textContent = chosen === null || count === lists.length ? ''
      : t(count === 0 ? 'gobos.missing' : 'gobos.partly');
  }
  show(typeof value === 'string' ? value : null);
  return el('div', { className: 'stack tight' }, el('span', {}, label),
    el('div', { className: 'colors', role: 'group', ariaLabel: label }, ...chips.map(([, chip]) => chip)),
    note, slider);
}

function createControl(name, value, onInput, lists, label = t(`function.${name}`)) {
  if (name === 'gobo') return createGoboControl(label, value, onInput, lists);
  if (name !== 'prism') return createBeamSlider(name, value, onInput, label);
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

// The list of gobos, and their order. render() draws it again.
function createGoboSteps(effect, lists, limits, render, changed) {
  const { gobos } = effect;
  const names = [...new Set([...namesOf(lists), ...gobos.filter((gobo) => typeof gobo === 'string')])];
  // Lights without names need the DMX value.
  const canUseNumber = lists.some(({ length }) => length === 0) || gobos.some((gobo) => typeof gobo === 'number');
  const options = [...names.map((name) => [name, name]), ...(canUseNumber || names.length === 0 ? [['', t('gobos.dmx')]] : [])];
  const update = (key, change) => {
    change();
    render(key);
    changed();
  };
  const steps = gobos.flatMap((gobo, i) => {
    const label = t('beam.gobo', { number: i + 1 });
    const isNumber = typeof gobo === 'number';
    const choice = select(options, isNumber ? '' : gobo, (name) => update(`gobo${i}`, () => { gobos[i] = name || 0; }));
    choice.dataset.key = `gobo${i}`;
    return [
      ...(names.length > 0 ? [field(label, choice)] : []),
      ...(isNumber ? [createGoboSlider(names.length > 0 ? `${label}: ${t('gobos.dmx')}` : label, gobo, (value) => {
        gobos[i] = value;
        changed();
      })] : [])];
  });
  const resize = (text, label, isPossible, change) => {
    const element = button(text, () => update(label, change));
    element.ariaLabel = element.title = t(label);
    element.dataset.key = label;
    element.disabled = !isPossible;
    return element;
  };
  const isPartly = gobos.some((gobo) => typeof gobo === 'string' && !lists.every((list) => list.some(({ name }) => name === gobo)));
  return [
    el('div', { className: 'columns' }, ...steps),
    el('div', { className: 'colors' },
      resize('+', 'beam.addGobo', gobos.length < limits.maxGobos, () => gobos.push(names.find((name) => !gobos.includes(name)) ?? gobos[0])),
      resize('−', 'beam.removeGobo', gobos.length > limits.minGobos, () => gobos.pop())),
    ...(isPartly ? [el('small', {}, t('beam.gobosPartly'))] : []),
    field(t('beam.order'), select(limits.orders.map((name) => [name, t(`order.${name}`)]), effect.order, (order) => {
      effect.order = order;
      effect.seed = Math.floor(Math.random() * 65536);
      changed();
    }))];
}

function createWave(effect, limits, changed) {
  const end = (key) => createBeamSlider(effect.function, effect[key], (value) => {
    effect[key] = value;
    changed();
  }, t(`beam.${key}`));
  return [
    field(t('scenes.shape'), select(limits.shapes.map((name) => [name, t(`beam.${name}`)]), effect.shape, (shape) => {
      effect.shape = shape;
      changed();
    })),
    el('div', { className: 'columns' }, end('low'), end('high'))];
}

// capabilitiesOf, nameOf and gobosOf tell about a target of the scene. gobosOf returns the list of
// named gobos for each light with a gobo. timing returns controls for the speed of an effect.
export function createBeamEditor({ scene, limits, capabilitiesOf, nameOf, gobosOf, timing, changed }) {
  const functions = PART_CAPABILITIES.beam;
  // What applies to all targets, also to those that are added later.
  const shared = new Map(functions.flatMap((name) => {
    const target = scene.targets.find(({ base }) => base[name] !== undefined);
    return target ? [[name, target.base[name]]] : [];
  }));
  const effectOf = (name) => scene.beams.find((effect) => effect.function === name);
  for (const { function: name } of scene.beams) shared.delete(name);
  const fixed = () => functions.filter((name) => shared.has(name));
  const used = () => functions.filter((name) => shared.has(name) || effectOf(name));
  const lastEffects = new Map(); // in case that somebody only tries the fixed value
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
      const differs = shared.has(name) && targetsWith(name).some(({ base }) => base[name] !== shared.get(name));
      const text = differs ? t('scenes.beamDiffers') : '';
      if (note.textContent !== text) note.textContent = text;
    }
  }

  function setAll(name, value) {
    shared.set(name, value);
    for (const { base } of scene.targets) base[name] = value;
  }

  // Names of gobos, first those that are not the open position.
  function firstGobos() {
    const gobos = scene.targets.flatMap(gobosOf).flat();
    return [...new Set([...gobos.filter(({ value }) => value > 0), ...gobos].map(({ name }) => name))];
  }

  const firstValue = (name) => (name === 'gobo' && firstGobos()[0]) || FIRST[name];

  function createEffect(name) {
    const effect = newBeam(name);
    if (name === 'gobo') {
      const names = firstGobos();
      effect.gobos = names.length < limits.minGobos ? [names[0] ?? 0, 10] : names.slice(0, 3);
    }
    return effect;
  }

  function setMode(name, isEffect) {
    if (isEffect) {
      shared.delete(name);
      for (const { base } of scene.targets) delete base[name];
      scene.beams.push(lastEffects.get(name) ?? createEffect(name));
    } else {
      lastEffects.set(name, effectOf(name));
      scene.beams = scene.beams.filter((effect) => effect.function !== name);
      setAll(name, firstValue(name));
    }
    render();
    settings.querySelector(`[data-key="${name}"] [aria-pressed="true"]`).focus();
    changed();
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
    scene.beams = scene.beams.filter((effect) => effect.function !== name);
    for (const { base } of scene.targets) delete base[name];
    render();
    actions.querySelector('button')?.focus();
    changed();
  }

  function createEffectControls(effect) {
    const hasSteps = ['gobo', 'prism'].includes(effect.function);
    const content = el('div', { className: 'stack' });
    // After a change, the focus returns to the control that caused it.
    const draw = (key) => {
      content.replaceChildren(
        ...(effect.function === 'gobo' ? createGoboSteps(effect, scene.targets.flatMap(gobosOf), limits, draw, changed) : []),
        ...(hasSteps ? [el('small', {}, t('beam.stepsHint'))] : createWave(effect, limits, changed)),
        ...timing(effect, hasSteps));
      if (key) content.querySelector(`[data-key="${key}"]:enabled`)?.focus();
    };
    draw();
    return content;
  }

  function createSetting(name) {
    const title = t(`function.${name}`);
    const effect = effectOf(name);
    const modes = ['beam.fixed', 'beam.effect'].map((text, i) => {
      const mode = button(t(text), () => mode.ariaPressed === 'true' || setMode(name, i === 1), 'chip');
      mode.ariaPressed = String((i === 1) === Boolean(effect));
      return mode;
    });
    const label = t('scenes.removeEffect', { name: title });
    const close = button('×', () => remove(name), 'quiet');
    close.ariaLabel = close.title = label;
    const note = el('small', { role: 'status' });
    notes.set(name, note);
    const control = effect ? createEffectControls(effect) : createControl(name, shared.get(name), (value) => {
      setAll(name, value);
      renderSingle();
      showNotes();
      changed();
    }, scene.targets.flatMap(gobosOf), t('beam.value'));
    const setting = el('div', { className: 'setting', role: 'group', ariaLabel: title },
      el('div', { className: 'colors' }, el('strong', {}, title), ...modes), close, control, note);
    setting.dataset.key = name;
    return setting;
  }

  function renderActions() {
    const free = functions.filter((name) => !used().includes(name) && targetsWith(name).length > 0);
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
    const able = scene.targets.filter((target) => fixed().some((name) => capabilitiesOf(target).includes(name)));
    details.hidden = able.length < 2;
    single.replaceChildren(...(details.hidden ? [] : able.map((target) => el('div', { className: 'stack', role: 'group', ariaLabel: nameOf(target) },
      el('strong', {}, nameOf(target)),
      ...fixed().filter((name) => capabilitiesOf(target).includes(name)).map(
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
    settings.hidden = used().length === 0;
    hint.textContent = t(used().length > 0 ? 'scenes.beamHint' : 'scenes.beamEmpty');
    renderActions();
    renderSingle();
    showNotes();
  }

  return { element, render, values: () => Object.fromEntries(shared) };
}
