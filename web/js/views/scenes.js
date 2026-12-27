// SPDX-License-Identifier: GPL-3.0-or-later
import { request } from '../api.js';
import {
  ask, button, checkbox, editorBar, field, isNameValid, nameInput, numberInput, select,
} from '../controls.js';
import { el } from '../dom.js';
import { capabilitiesOf, hasLight } from '../fixture-model.js';
import { formatNumber, t } from '../i18n.js';
import { createSlider } from '../slider.js';

const USUAL_MAX_SPEED = 2; // cycles per second
const EXAMPLE_BPM = 120;
const FADE_BEATS = [1, 2, 4, 8, 16];
const COLOR_BEATS = [1, 2, 4, 8, 16];
const CYCLE_BEATS = [1, 2, 4, 8, 16, 32, 64];
const letter = (index) => String.fromCharCode(65 + index);
const percentText = (value) => `${formatNumber(value)} %`;

export function createSceneList(app) {
  const items = new Map(app.scenes.map((scene) => {
    const active = el('span', { className: 'badge' }, t('scenes.active'));
    const link = el('a', { href: `#/scenes/${scene.id}`, className: 'item' },
      el('strong', {}, scene.name),
      el('span', {}, t(scene.fadeBeats > 0 ? 'scenes.summaryBeats' : 'scenes.summary', {
        fixtures: scene.fixtures.length,
        fade: scene.fadeBeats || formatNumber(scene.fadeMs / 1000, 1),
      })),
      active);
    return [scene.id, { link, active }];
  }));
  return {
    element: el('div', { className: 'stack' },
      el('div', { className: 'bar' },
        el('h2', {}, t('nav.scenes')),
        el('a', { href: '#/scenes/new', className: 'button primary' }, t('scenes.add'))),
      items.size > 0
        ? el('ul', { className: 'list' }, ...[...items.values()].map(({ link }) => el('li', {}, link)))
        : el('p', { className: 'empty' }, t('scenes.none'))),
    showState(state) {
      for (const [id, { active }] of items) active.hidden = id !== state.scene;
    },
  };
}

function newScene(app) {
  return {
    name: '',
    fadeMs: 2000,
    fadeBeats: 4,
    followsTempo: true,
    changesOnBeats: true,
    gradients: [{ colors: ['#ff8400', '#ff1800'], cyclesPerSecond: 0.1, beatsPerColor: 4 }],
    movements: [],
    fixtures: app.fixtures.map((fixture) => ({
      ...newAssignment(fixture),
      gradient: capabilitiesOf(fixture).includes('red') ? 0 : null,
    })),
  };
}

function newAssignment(fixture) {
  return {
    id: fixture.id,
    base: hasLight(capabilitiesOf(fixture)) ? { dimmer: 1 } : {},
    gradient: null,
    gradientOffset: 0,
    movement: null,
    movementOffset: 0,
  };
}

// A slider that directly changes a value between 0 and 1.
function fractionSlider(label, value, onInput) {
  const slider = createSlider({
    label, min: 0, max: 100, format: percentText, onInput: (percent) => onInput(percent / 100),
  });
  slider.set(Math.round(value * 100));
  return slider.element;
}

// Chooses a number of beats, or 0 for a time that does not follow the music.
function beatSelect(label, choices, value, freeText, onChange) {
  const beats = [...new Set([...choices, value])].filter((n) => n > 0).sort((a, b) => a - b);
  const options = beats.map((n) => [n, t(n === 1 ? 'scenes.oneBeat' : 'scenes.beats', {
    beats: n, seconds: formatNumber(n * 60 / EXAMPLE_BPM, 1), bpm: EXAMPLE_BPM,
  })]);
  return field(label, select([[0, freeText], ...options], value, (text) => onChange(Number(text))));
}

// Tempo and direction of an effect. beats describes how it follows the music.
function speedControls(effect, beats, changed) {
  const size = Math.abs(effect.cyclesPerSecond);
  let speed = size;
  let backwards = effect.cyclesPerSecond < 0;
  const apply = () => {
    effect.cyclesPerSecond = backwards ? -speed : speed;
    changed();
  };
  const slider = createSlider({
    label: t('scenes.effectSpeed'),
    min: 0,
    max: Math.max(USUAL_MAX_SPEED, Math.ceil(size)),
    step: 0.01,
    format: (value) => (value > 0
      ? t('scenes.secondsPerCycle', { seconds: formatNumber(1 / value, value > 0.5 ? 2 : 1) })
      : t('scenes.stopped')),
    onInput: (value) => { speed = value; apply(); },
  });
  slider.set(size);
  const showSlider = () => { slider.element.hidden = effect[beats.key] > 0; };
  showSlider();
  const choice = beatSelect(t(beats.label), beats.choices, effect[beats.key], t('scenes.free'), (value) => {
    effect[beats.key] = value;
    // The direction is the sign of the speed, so a stopped effect needs one.
    if (value > 0 && speed === 0) {
      speed = 0.1;
      slider.set(speed);
    }
    showSlider();
    apply();
  });
  return [choice, slider.element, checkbox(t('scenes.backwards'), backwards, (checked) => {
    backwards = checked;
    apply();
  })];
}

function hexPart(value) {
  return Math.round((value ?? 0) * 255).toString(16).padStart(2, '0');
}

export async function createSceneEditor(app, id) {
  const isNew = id === 'new';
  const [effects, loaded] = await Promise.all([
    request('GET', 'api/effects'), isNew ? newScene(app) : request('GET', `api/scenes/${id}`)]);
  const { id: sceneId, revision: loadedRevision, ...scene } = loaded;
  let revision = loadedRevision;
  let saved = isNew ? '' : JSON.stringify(scene);
  const [gradientLimits, movementLimits] = ['gradient', 'circle'].map(
    (type) => effects.find((effect) => effect.type === type));

  const isDirty = () => JSON.stringify(scene) !== saved;
  const changed = () => bar.update({
    dirty: isDirty(), valid: isNameValid(scene.name) && Number.isFinite(scene.fadeMs),
  });

  // --- Effects ---

  // Removes an effect and corrects the fixtures that refer to it or to later ones.
  function removeEffect(list, key, index) {
    scene[list].splice(index, 1);
    for (const assignment of scene.fixtures) {
      if (assignment[key] === index) assignment[key] = null;
      else if (assignment[key] > index) assignment[key] -= 1;
    }
    renderEffects();
    renderFixtures();
    changed();
  }

  function effectCard(title, onRemove, ...content) {
    return el('fieldset', { className: 'card' },
      el('legend', {}, title), ...content, button(t('scenes.removeEffect', { name: title }), onRemove, 'quiet'));
  }

  function gradientCard(gradient, index) {
    const title = t('scenes.gradientName', { letter: letter(index) });
    const strip = el('div', { className: 'gradient', ariaHidden: 'true' });
    const showStrip = () => {
      strip.style.background = `linear-gradient(90deg, ${[...gradient.colors, gradient.colors[0]].join(', ')})`;
    };
    const colors = gradient.colors.map((color, i) => {
      const input = el('input', {
        type: 'color', value: color, ariaLabel: t('scenes.color', { number: i + 1 }),
      });
      input.addEventListener('input', () => {
        gradient.colors[i] = input.value;
        showStrip();
        changed();
      });
      return input;
    });
    const resize = (change) => () => {
      change();
      renderEffects();
      changed();
    };
    const add = button('+', resize(() => gradient.colors.push(gradient.colors.at(-1))));
    add.ariaLabel = t('scenes.addColor');
    add.disabled = gradient.colors.length >= gradientLimits.maxColors;
    const remove = button('−', resize(() => gradient.colors.pop()));
    remove.ariaLabel = t('scenes.removeColor');
    remove.disabled = gradient.colors.length <= 1;
    showStrip();
    return effectCard(title, () => removeEffect('gradients', 'gradient', index),
      strip, el('div', { className: 'colors' }, ...colors, add, remove), 
      ...speedControls(gradient, {
        key: 'beatsPerColor', label: 'scenes.beatsPerColor', choices: COLOR_BEATS,
      }, changed));
  }

  function movementCard(movement, index) {
    const title = t('scenes.movementName', { letter: letter(index) });
    const part = (key, axis, text) => fractionSlider(t(text), movement[key][axis], (value) => {
      movement[key][axis] = value;
      changed();
    });
    return effectCard(title, () => removeEffect('movements', 'movement', index),
      el('div', { className: 'columns' },
        part('center', 0, 'scenes.centerPan'), part('center', 1, 'scenes.centerTilt'),
        part('radius', 0, 'scenes.radiusPan'), part('radius', 1, 'scenes.radiusTilt')),
      ...speedControls(movement, {
        key: 'beatsPerCycle', label: 'scenes.beatsPerCycle', choices: CYCLE_BEATS,
      }, changed));
  }

  const gradients = el('section', { className: 'panel' });
  const movements = el('section', { className: 'panel' });

  function renderEffects() {
    const section = (title, list, createCard, limits, create) => {
      const add = button(t('scenes.addEffect'), () => {
        scene[list].push(create());
        renderEffects();
        renderFixtures();
        changed();
      });
      add.disabled = scene[list].length >= limits.maxPerScene;
      return [el('h3', {}, title), ...scene[list].map(createCard), add];
    };
    gradients.replaceChildren(...section(t('scenes.gradients'), 'gradients', gradientCard,
      gradientLimits, () => ({ colors: ['#ffffff', '#0020ff'], cyclesPerSecond: 0.1, beatsPerColor: 4 })),
    el('small', {}, t('scenes.flashHint')));
    movements.replaceChildren(...section(t('scenes.movements'), 'movements', movementCard,
      movementLimits, () => ({ center: [0.5, 0.5], radius: [0.15, 0.1], cyclesPerSecond: 0.1, beatsPerCycle: 16 })));
  }

  // --- Fixtures ---

  const fixtureList = el('div', { className: 'stack tight' });
  const open = new Set();

  function baseControls(assignment, capabilities) {
    const { base } = assignment;
    const has = (name) => capabilities.includes(name);
    const set = (name) => (value) => { base[name] = value; changed(); };
    const controls = [];
    const fraction = (name, initial = 0) => controls.push(
      fractionSlider(t(`function.${name}`), base[name] ?? initial, set(name)));

    if (hasLight(capabilities)) fraction('dimmer');
    if (assignment.gradient === null && ['red', 'green', 'blue'].some(has)) {
      const input = el('input', {
        type: 'color', value: `#${hexPart(base.red)}${hexPart(base.green)}${hexPart(base.blue)}`,
      });
      input.addEventListener('input', () => {
        ['red', 'green', 'blue'].forEach((name, i) => {
          base[name] = parseInt(input.value.slice(1 + i * 2, 3 + i * 2), 16) / 255;
        });
        changed();
      });
      controls.push(field(t('scenes.fixedColor'), input));
    }
    for (const name of ['white', 'amber', 'uv']) if (has(name)) fraction(name);
    if (assignment.movement === null) {
      for (const name of ['pan', 'tilt']) if (has(name)) fraction(name, 0.5);
    }
    for (const name of ['colorWheel', 'gobo']) {
      if (!has(name)) continue;
      const slider = createSlider({
        label: t(`function.${name}`), min: 0, max: 255, format: (value) => formatNumber(value), onInput: set(name),
      });
      slider.set(base[name] ?? 0);
      controls.push(slider.element);
    }
    if (has('shutter')) {
      controls.push(checkbox(t('scenes.shutterOpen'), base.shutter !== 0, (checked) => {
        set('shutter')(checked ? 1 : 0);
      }));
    }
    return controls;
  }

  function effectControls(assignment, key, list, noneText, nameKey) {
    if (scene[list].length === 0) return [];
    const options = [['', t(noneText)], ...scene[list].map((_, i) => [i, t(nameKey, { letter: letter(i) })])];
    const controls = [field(t(`scenes.${key}Choice`), select(options, assignment[key] ?? '', (value) => {
      assignment[key] = value === '' ? null : Number(value);
      renderFixtures(assignment.id, key);
      changed();
    }))];
    controls[0].dataset.key = key;
    if (assignment[key] !== null) {
      controls.push(fractionSlider(t(`scenes.${key}Offset`), assignment[`${key}Offset`], (value) => {
        assignment[`${key}Offset`] = value;
        changed();
      }));
    }
    return controls;
  }

  function fixtureCard(fixture) {
    const capabilities = capabilitiesOf(fixture);
    const assignment = scene.fixtures.find((entry) => entry.id === fixture.id);
    const join = checkbox(t('scenes.takesPart'), Boolean(assignment), (checked) => {
      if (checked) scene.fixtures.push(newAssignment(fixture));
      else scene.fixtures = scene.fixtures.filter((entry) => entry.id !== fixture.id);
      renderFixtures(fixture.id, 'join');
      changed();
    });
    join.dataset.key = 'join';
    const content = [join];
    if (assignment) {
      if (['red', 'green', 'blue'].some((name) => capabilities.includes(name))) {
        content.push(...effectControls(assignment, 'gradient', 'gradients', 'scenes.noGradient', 'scenes.gradientName'));
      }
      if (['pan', 'tilt'].some((name) => capabilities.includes(name))) {
        content.push(...effectControls(assignment, 'movement', 'movements', 'scenes.noMovement', 'scenes.movementName'));
      }
      content.push(...baseControls(assignment, capabilities));
    }
    const details = el('details', { className: 'card', open: open.has(fixture.id) },
      el('summary', {}, el('strong', {}, fixture.name),
        el('span', { className: 'muted' }, t(assignment ? 'scenes.on' : 'scenes.dark'))),
      ...content);
    details.dataset.fixture = fixture.id;
    details.addEventListener('toggle', () => {
      if (details.open) open.add(fixture.id);
      else open.delete(fixture.id);
    });
    return details;
  }

  // After a change, the focus returns to the control that caused it.
  function renderFixtures(focusFixture, focusKey) {
    fixtureList.replaceChildren(...app.fixtures.map(fixtureCard));
    if (focusFixture === undefined) return;
    fixtureList.querySelector(
      `[data-fixture="${focusFixture}"] [data-key="${focusKey}"] :is(select, input)`)?.focus();
  }

  // --- Actions ---

  async function save() {
    const result = isNew
      ? await app.save('POST', 'api/scenes', scene)
      : await app.save('PUT', `api/scenes/${id}`, { ...scene, revision });
    if (!result) return;
    revision = result.revision;
    saved = JSON.stringify(scene);
    bar.setTitle(scene.name);
    changed();
    if (isNew) app.navigate(`#/scenes/${result.id}`);
  }
  async function duplicate() {
    const copy = await app.save('POST', `api/scenes/${id}/duplicate`, {});
    if (copy) app.navigate(`#/scenes/${copy.id}`);
  }
  async function remove() {
    const yes = await ask({
      title: t('form.deleteTitle', { name: scene.name }),
      text: t(app.state?.scene === sceneId ? 'scenes.deleteActive' : 'scenes.deleteText'),
      action: t('form.delete'),
      danger: true,
    });
    if (!yes || !await app.save('DELETE', `api/scenes/${id}`)) return;
    saved = JSON.stringify(scene);
    app.navigate('#/scenes');
  }

  const fadeInput = numberInput({
    value: scene.fadeMs / 1000,
    min: 0,
    max: 60,
    step: 0.1,
    onChange: (seconds) => { scene.fadeMs = Math.round(seconds * 1000); changed(); },
  });
  const fadeTime = field(t('scenes.fadeSeconds'), fadeInput);
  function showFadeTime() {
    fadeTime.hidden = scene.fadeBeats > 0;
    // A hidden invalid number must not block saving.
    if (fadeTime.hidden && !Number.isFinite(scene.fadeMs)) {
      scene.fadeMs = 2000;
      fadeInput.value = 2;
    }
  }
  showFadeTime();

  const activate = button(t('scenes.activate'), () => app.change({ scene: sceneId }));
  const bar = editorBar({
    title: isNew ? t('scenes.new') : loaded.name, back: '#/scenes', onSave: save,
  });
  const element = el('div', { className: 'stack' },
    bar.element,
    ...(isNew ? [] : [el('div', { className: 'actions' }, activate,
      button(t('scenes.duplicate'), duplicate), button(t('form.delete'), remove, 'danger'))]),
    el('section', { className: 'panel' },
      field(t('form.name'), nameInput(scene.name, (name) => { scene.name = name; changed(); })),
      beatSelect(t('scenes.fade'), FADE_BEATS, scene.fadeBeats, t('scenes.inSeconds'), (beats) => {
        scene.fadeBeats = beats;
        showFadeTime();
        changed();
      }),
      fadeTime,
      checkbox(t('scenes.followsTempo'), scene.followsTempo, (checked) => {
        scene.followsTempo = checked;
        changed();
      }),
      checkbox(t('scenes.changesOnBeats'), scene.changesOnBeats, (checked) => {
        scene.changesOnBeats = checked;
        changed();
      })),
    gradients,
    movements,
    el('section', { className: 'panel' },
      el('h3', {}, t('nav.fixtures')),
      app.fixtures.length > 0 ? fixtureList : el('p', { className: 'empty' }, t('fixtures.none'))));
  renderEffects();
  renderFixtures();
  changed();
  return {
    element,
    isDirty,
    showState(state) {
      const isActive = state.scene === sceneId;
      activate.disabled = isActive;
      activate.textContent = t(isActive ? 'scenes.isActive' : 'scenes.activate');
    },
  };
}
