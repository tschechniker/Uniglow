// SPDX-License-Identifier: GPL-3.0-or-later
import { request } from '../api.js';
import {
  ask, button, checkbox, editorBar, field, isNameValid, nameInput, numberInput, select,
} from '../controls.js';
import { el } from '../dom.js';
import { capabilitiesOf, hasLight } from '../fixture-model.js';
import { formatNumber, t } from '../i18n.js';
import { createPreview } from '../movement.js';
import { createSlider } from '../slider.js';
import { spread, SPREAD_NAMES } from '../spread.js';

const USUAL_MAX_SPEED = 2; // cycles per second
const EXAMPLE_BPM = 120;
const FADE_BEATS = [1, 2, 4, 8, 16];
const COLOR_BEATS = [1, 2, 4, 8, 16];
const CYCLE_BEATS = [1, 2, 4, 8, 16, 32, 64];
const STEP_BEATS = [1, 2, 4, 8];
// Which fixtures an effect can act on.
const SUITS = {
  gradient: (capabilities) => ['red', 'green', 'blue'].some((name) => capabilities.includes(name)),
  dimmer: hasLight,
  movement: (capabilities) => ['pan', 'tilt'].some((name) => capabilities.includes(name)),
};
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
    dimmers: [],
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
    dimmer: null,
    dimmerOffset: 0,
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

// Tempo and direction of an effect. beats describes how it follows the music and
// what the speed counts, usually whole cycles.
function speedControls(effect, beats, changed) {
  const size = Math.abs(effect.cyclesPerSecond);
  let speed = size;
  let backwards = effect.cyclesPerSecond < 0;
  const apply = () => {
    effect.cyclesPerSecond = backwards ? -speed : speed;
    changed();
  };
  const slider = createSlider({
    label: t(beats.speedLabel ?? 'scenes.effectSpeed'),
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
  const [gradientLimits, movementLimits, dimmerLimits] = ['gradient', 'movement', 'dimmer'].map(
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

  // The fixtures of this scene with an effect, or with none, in the order of the
  // list. The scene can have another order.
  function fixturesWith(key, index) {
    return app.fixtures
      .filter((fixture) => SUITS[key](capabilitiesOf(fixture)))
      .map(({ id: fixture }) => scene.fixtures.find((entry) => entry.id === fixture))
      .filter((assignment) => assignment?.[key] === index);
  }

  // Lets all fixtures without an effect of this type use this one.
  function useOnFreeFixtures(key, index) {
    for (const assignment of fixturesWith(key, null)) assignment[key] = index;
  }

  // Buttons that set the shifts of all fixtures with this effect at once.
  function spreadControls(key, index) {
    const result = el('small', { role: 'status' }, t('scenes.spreadHint'));
    const apply = (name) => () => {
      if (fixturesWith(key, index).length === 0) useOnFreeFixtures(key, index);
      const users = fixturesWith(key, index);
      spread(name, users.length).forEach((offset, i) => { users[i][`${key}Offset`] = offset; });
      result.textContent = users.length > 0
        ? t('scenes.spreadDone', { name: t(`spread.${name}`), fixtures: users.length })
        : t('scenes.spreadNone');
      renderFixtures();
      changed();
    };
    return el('div', { className: 'stack tight', role: 'group', ariaLabel: t('scenes.spread') },
      el('span', {}, t('scenes.spread')),
      el('div', { className: 'colors' }, ...SPREAD_NAMES.map((name) => button(t(`spread.${name}`), apply(name)))),
      result);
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
      }, changed), spreadControls('gradient', index));
  }

  // The selected point of each movement, kept while the card is drawn again.
  const selectedPoints = new WeakMap();
  let previews = [];

  function pointControls(movement, render) {
    const { points } = movement;
    const selected = selectedPoints.get(movement);
    const change = (index, focusKey) => {
      selectedPoints.set(movement, index);
      render(focusKey);
      changed();
    };
    const choices = points.map((_, i) => {
      const choice = button(String(i + 1), () => change(i, `point${i}`));
      choice.ariaLabel = t('scenes.point', { number: i + 1 });
      choice.ariaPressed = String(i === selected);
      choice.dataset.key = `point${i}`;
      return choice;
    });
    const add = button('+', () => {
      points.splice(selected + 1, 0, [...points[selected]]);
      change(selected + 1, `point${selected + 1}`);
    });
    add.ariaLabel = t('scenes.addPoint');
    add.disabled = points.length >= movementLimits.maxPoints;
    const remove = button('−', () => {
      points.splice(selected, 1);
      const next = Math.min(selected, points.length - 1);
      change(next, `point${next}`);
    });
    remove.ariaLabel = t('scenes.removePoint', { number: selected + 1 });
    remove.disabled = points.length <= movementLimits.minPoints;
    return el('div', { className: 'colors points' }, ...choices, add, remove);
  }

  function movementCard(movement, index) {
    const title = t('scenes.movementName', { letter: letter(index) });
    const preview = createPreview(movement, t('scenes.path', { name: title }), (position) => {
      const { points } = movement;
      // The picture is 4:3, so distances count more along pan.
      const distances = points.map(([pan, tilt]) => Math.hypot((pan - position[0]) * 4, (tilt - position[1]) * 3));
      const nearest = distances.indexOf(Math.min(...distances));
      if (distances[nearest] < 0.25) selectedPoints.set(movement, nearest);
      else points[selectedPoints.get(movement)] = position.map((value) => Math.round(value * 100) / 100);
      render();
      changed();
    });
    previews.push(preview);
    const update = () => {
      preview.draw(selectedPoints.get(movement));
      changed();
    };
    const part = (values, axis, text) => fractionSlider(t(text), values[axis], (value) => {
      values[axis] = value;
      update();
    });
    const content = el('div', { className: 'stack' });

    const choice = select(movementLimits.shapes.map((shape) => [shape, t(`shape.${shape}`)]), movement.shape, (shape) => {
      const usedPoints = movement.shape === 'points';
      movement.shape = shape;
      if (shape === 'points' && movement.points.length < movementLimits.minPoints) {
        movement.points = [[0.35, 0.4], [0.65, 0.4], [0.5, 0.6]];
        movement.hold = 0.5;
      }
      // The beats now count for one point or for a whole round.
      if (movement.beatsPerCycle > 0 && usedPoints !== (shape === 'points')) {
        movement.beatsPerCycle = shape === 'points' ? 4 : 16;
      }
      render();
      changed();
    });

    function shapeControls() {
      if (movement.shape === 'points') {
        const point = movement.points[selectedPoints.get(movement)];
        const hold = createSlider({
          label: t('scenes.hold'),
          min: 0,
          max: movementLimits.hold[1] * 100,
          format: percentText,
          onInput: (percent) => { movement.hold = percent / 100; update(); },
        });
        hold.set(Math.round(movement.hold * 100));
        return [el('small', {}, t('scenes.pointsHint')), pointControls(movement, render),
          el('div', { className: 'columns' },
            part(point, 0, 'function.pan'), part(point, 1, 'function.tilt'), hold.element)];
      }
      const controls = [part(movement.center, 0, 'scenes.centerPan'), part(movement.center, 1, 'scenes.centerTilt'),
        part(movement.radius, 0, 'scenes.radiusPan')];
      if (movement.shape !== 'line') controls.push(part(movement.radius, 1, 'scenes.radiusTilt'));
      if (movement.shape === 'random') {
        return [button(t('scenes.shuffle'), () => {
          movement.seed = Math.floor(Math.random() * 65536);
          update();
        }), el('div', { className: 'columns' }, ...controls)];
      }
      const rotation = createSlider({
        label: t('scenes.rotation'),
        min: 0,
        max: 355,
        step: 5,
        format: (value) => `${formatNumber(value)}°`,
        onInput: (degrees) => { movement.rotation = degrees / 360; update(); },
      });
      rotation.set(Math.round(movement.rotation * 360));
      return [el('div', { className: 'columns' }, ...controls, rotation.element)];
    }

    // After a change, the focus returns to the control that caused it.
    function render(focusKey) {
      const last = Math.max(movement.points.length - 1, 0);
      selectedPoints.set(movement, Math.min(selectedPoints.get(movement) ?? 0, last));
      content.replaceChildren(...shapeControls(), ...speedControls(movement, {
        key: 'beatsPerCycle',
        label: movement.shape === 'points' ? 'scenes.beatsPerPoint' : 'scenes.beatsPerCycle',
        choices: CYCLE_BEATS,
      }, update));
      preview.draw(selectedPoints.get(movement));
      if (focusKey) content.querySelector(`[data-key="${focusKey}"]`)?.focus();
    }
    render();
    return effectCard(title, () => removeEffect('movements', 'movement', index),
      field(t('scenes.shape'), choice), preview.element, content, spreadControls('movement', index));
  }

  function dimmerCard(dimmer, index) {
    const title = t('scenes.dimmerName', { letter: letter(index) });
    const content = el('div', { className: 'stack' });
    const spreading = spreadControls('dimmer', index);
    const part = (name, label) => fractionSlider(t(label), dimmer[name], (value) => {
      dimmer[name] = value;
      changed();
    });
    const choice = select(dimmerLimits.shapes.map((shape) => [shape, t(`wave.${shape}`)]), dimmer.shape, (shape) => {
      const wasChase = dimmer.shape === 'chase';
      dimmer.shape = shape;
      if (wasChase !== (shape === 'chase')) {
        // The beats now count for one step or for a whole cycle.
        if (dimmer.beatsPerCycle > 0) dimmer.beatsPerCycle = wasChase ? 4 : 1;
        renderFixtures(); // the place in a chase replaces the shift
      }
      render();
      changed();
    });

    function shapeControls() {
      if (dimmer.shape === 'chase') {
        const width = createSlider({
          label: t(dimmer.pattern === 'center' ? 'scenes.widthPerSide' : 'scenes.width'),
          min: 1,
          max: Math.max(2, app.fixtures.length, dimmer.width),
          format: formatNumber,
          onInput: (value) => { dimmer.width = value; changed(); },
        });
        width.set(dimmer.width);
        const pattern = select(dimmerLimits.patterns.map((name) => [name, t(`pattern.${name}`)]), dimmer.pattern, (name) => {
          dimmer.pattern = name;
          render('pattern');
          changed();
        });
        pattern.dataset.key = 'pattern';
        return [el('small', {}, t('scenes.chaseHint')), field(t('scenes.pattern'), pattern),
          el('div', { className: 'columns' }, width.element, part('fade', 'scenes.softness'))];
      }
      if (dimmer.shape !== 'pulse') return [];
      const hold = createSlider({
        label: t('scenes.pulseHold'),
        min: 5,
        max: dimmerLimits.hold[1] * 100,
        step: 5,
        format: percentText,
        onInput: (percent) => { dimmer.hold = percent / 100; changed(); },
      });
      hold.set(Math.round(dimmer.hold * 100));
      return [el('div', { className: 'columns' }, hold.element, part('fade', 'scenes.softness'))];
    }

    // After a change, the focus returns to the control that caused it.
    function render(focusKey) {
      const isChase = dimmer.shape === 'chase';
      spreading.hidden = isChase;
      content.replaceChildren(...shapeControls(),
        el('div', { className: 'columns' }, part('low', 'scenes.darkest'), part('high', 'scenes.brightest')),
        ...speedControls(dimmer, {
          key: 'beatsPerCycle',
          label: isChase ? 'scenes.beatsPerStep' : 'scenes.beatsPerWave',
          speedLabel: isChase ? 'scenes.stepSpeed' : 'scenes.effectSpeed',
          choices: isChase ? STEP_BEATS : CYCLE_BEATS,
        }, changed));
      if (focusKey) content.querySelector(`[data-key="${focusKey}"]`)?.focus();
    }
    render();
    return effectCard(title, () => removeEffect('dimmers', 'dimmer', index),
      field(t('scenes.shape'), choice), content, spreading);
  }

  const gradients = el('section', { className: 'panel' });
  const dimmers = el('section', { className: 'panel' });
  const movements = el('section', { className: 'panel' });

  function renderEffects() {
    previews = [];
    const section = (title, list, createCard, limits, create) => {
      const add = button(t('scenes.addEffect'), () => {
        scene[list].push(create());
        if (list === 'dimmers') useOnFreeFixtures('dimmer', scene.dimmers.length - 1);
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
    dimmers.replaceChildren(...section(t('scenes.dimmers'), 'dimmers', dimmerCard,
      dimmerLimits, () => ({
        shape: 'sine',
        low: 0,
        high: 1,
        hold: 0.5,
        fade: 0.2,
        pattern: 'forward',
        width: 1,
        cyclesPerSecond: 0.5,
        beatsPerCycle: 4,
      })), el('small', {}, t('scenes.dimmerHint')));
    movements.replaceChildren(...section(t('scenes.movements'), 'movements', movementCard,
      movementLimits, () => ({
        shape: 'circle',
        center: [0.5, 0.5],
        radius: [0.15, 0.1],
        rotation: 0,
        seed: 1,
        hold: 0,
        points: [],
        cyclesPerSecond: 0.1,
        beatsPerCycle: 16,
      })));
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

  function effectControls(assignment, key, list, noneText, nameKey, hasOffset = () => true) {
    if (scene[list].length === 0) return [];
    const options = [['', t(noneText)], ...scene[list].map((_, i) => [i, t(nameKey, { letter: letter(i) })])];
    const controls = [field(t(`scenes.${key}Choice`), select(options, assignment[key] ?? '', (value) => {
      assignment[key] = value === '' ? null : Number(value);
      renderFixtures(assignment.id, key);
      changed();
    }))];
    controls[0].dataset.key = key;
    if (assignment[key] !== null && hasOffset(scene[list][assignment[key]])) {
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
      if (SUITS.gradient(capabilities)) {
        content.push(...effectControls(assignment, 'gradient', 'gradients', 'scenes.noGradient', 'scenes.gradientName'));
      }
      if (SUITS.dimmer(capabilities)) {
        content.push(...effectControls(assignment, 'dimmer', 'dimmers', 'scenes.noDimmer', 'scenes.dimmerName',
          (effect) => effect.shape !== 'chase'));
      }
      if (SUITS.movement(capabilities)) {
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
    dimmers,
    movements,
    el('section', { className: 'panel' },
      el('h3', {}, t('nav.fixtures')),
      app.fixtures.length > 0 ? fixtureList : el('p', { className: 'empty' }, t('fixtures.none'))));
  renderEffects();
  renderFixtures();
  changed();

  // --- Preview ---

  let bpm = EXAMPLE_BPM;
  let lastTime = null;
  let animation = 0;
  const calm = matchMedia('(prefers-reduced-motion: reduce)');
  function animate(time) {
    const seconds = lastTime === null ? 0 : (time - lastTime) / 1000;
    lastTime = time;
    if (!calm.matches) previews.forEach((preview) => preview.advance(seconds, bpm));
    animation = requestAnimationFrame(animate);
  }
  animation = requestAnimationFrame(animate);

  return {
    element,
    isDirty,
    destroy() { cancelAnimationFrame(animation); },
    showFrame({ audio }) {
      bpm = audio.bpm > 0 ? audio.bpm : EXAMPLE_BPM;
    },
    showState(state) {
      const isActive = state.scene === sceneId;
      activate.disabled = isActive;
      activate.textContent = t(isActive ? 'scenes.isActive' : 'scenes.activate');
    },
  };
}
