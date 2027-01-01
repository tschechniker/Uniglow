// SPDX-License-Identifier: GPL-3.0-or-later
import { request } from '../api.js';
import { createBeamEditor, createBeamSlider } from '../beam.js';
import {
  ask, button, checkbox, editorBar, field, isNameValid, nameInput, numberInput, select,
} from '../controls.js';
import { el } from '../dom.js';
import { capabilitiesOf, loadGobos, sectionIds } from '../fixture-model.js';
import { formatNumber, t } from '../i18n.js';
import {
  capabilitiesOfAll, createLayers, fixturesOfGroups, PART_CAPABILITIES, PARTS, suits, targetNames, usefulParts,
} from '../layers.js';
import { createPreview, routeOf } from '../movement.js';
import { createSlider } from '../slider.js';

const USUAL_MAX_SPEED = 2; // cycles per second
const EXAMPLE_BPM = 120;
const ENERGY_LEVELS = ['calm', 'normal', 'strong'];
const FADE_BEATS = [1, 2, 4, 8, 16];
const COLOR_BEATS = [1, 2, 4, 8, 16];
const CYCLE_BEATS = [1, 2, 4, 8, 16, 32, 64];
const STEP_BEATS = [1, 2, 4, 8];
// The effects of each part: their list in the scene and their name in a target. The beam has none.
const EFFECTS = {
  color: { list: 'gradients', key: 'gradient' },
  brightness: { list: 'dimmers', key: 'dimmer' },
  movement: { list: 'movements', key: 'movement' },
};
const RGB = ['red', 'green', 'blue'];
const letter = (index) => String.fromCharCode(65 + index);
const energyText = ({ energy }) => (energy.length === ENERGY_LEVELS.length
  ? t('energy.all') : energy.map((level) => t(`energy.${level}`)).join(', '));
const percentText = (value) => `${formatNumber(value)} %`;
const degreeText = (value) => `${formatNumber(value)}°`;
const sizeText = (value) => `±${degreeText(value)}`;

let chosenPart = ''; // empty for all, kept while another view is open

export function createSceneList(app) {
  const layers = createLayers(app);
  const items = new Map(app.scenes.map((scene) => {
    const active = el('span', { className: 'badge' });
    const link = el('a', { href: `#/scenes/${scene.id}`, className: 'item' },
      el('strong', {}, scene.name),
      el('span', {}, `${scene.parts.map((part) => t(`part.${part}`)).join(' + ')} · ${targetNames(app, scene)}`),
      ...(scene.automation.enabled ? [el('span', {}, t('scenes.autoEnergy', { levels: energyText(scene.automation) }))] : []),
      active);
    return [scene.id, { item: el('li', {}, link), active, parts: scene.parts }];
  }));
  const parts = ['', ...usefulParts(app)];
  if (!parts.includes(chosenPart)) chosenPart = '';
  const noneHere = el('p', { className: 'empty', role: 'status' });
  const chips = parts.map((part) => button(t(part ? `part.${part}` : 'scenes.allParts'), () => {
    chosenPart = part;
    showPart();
  }, 'chip'));
  function showPart() {
    chips.forEach((chip, i) => { chip.ariaPressed = String(parts[i] === chosenPart); });
    let count = 0;
    for (const { item, parts: controlled } of items.values()) {
      item.hidden = chosenPart !== '' && !controlled.includes(chosenPart);
      if (!item.hidden) ++count;
    }
    noneHere.hidden = count > 0;
    noneHere.textContent = count > 0 ? '' : t('scenes.noneOfPart');
  }
  showPart();
  return {
    element: el('div', { className: 'stack' },
      el('div', { className: 'bar' },
        el('h2', {}, t('nav.scenes')),
        el('a', { href: '#/scenes/new', className: 'button primary' }, t('scenes.add'))),
      ...(items.size > 0
        ? [el('div', { className: 'colors', role: 'group', ariaLabel: t('scenes.filter') }, ...chips),
          el('ul', { className: 'list' }, ...[...items.values()].map(({ item }) => item)), noneHere]
        : [el('p', { className: 'empty' }, t('scenes.none'))])),
    showState(state) {
      for (const [id, { active }] of items) {
        const shown = layers.sceneState(state, id);
        active.hidden = shown === 'false';
        active.textContent = t(shown === 'mixed' ? 'live.partly' : 'scenes.active');
      }
    },
  };
}

const newGradient = (colors) => ({
  colors, cyclesPerSecond: 0.1, beatsPerColor: 4, followsTempo: true, spread: 'alternate',
});
const newDimmer = () => ({
  shape: 'sine',
  low: 0,
  high: 1,
  hold: 0.5,
  fade: 0.2,
  pattern: 'forward',
  width: 1,
  cyclesPerSecond: 0.5,
  beatsPerCycle: 4,
  followsTempo: true,
  spread: 'same',
});
const newMovement = () => ({
  shape: 'circle',
  center: [0, 0],
  size: [15, 15],
  rotation: 0,
  seed: 1,
  hold: 0,
  points: [],
  cyclesPerSecond: 0.1,
  beatsPerCycle: 16,
  followsTempo: true,
  spread: 'alternate',
});

// kind is 'group' or 'fixture'. New targets take part in the first effects.
function newTarget(scene, kind, id, beam = {}) {
  const first = (list) => (scene[list].length > 0 ? 0 : null);
  return {
    [kind]: id,
    base: { dimmer: 1, ...beam },
    gradient: first('gradients'),
    gradientOffset: 0,
    movement: first('movements'),
    movementOffset: 0,
    dimmer: first('dimmers'),
    dimmerOffset: 0,
  };
}

function newScene(app) {
  const scene = {
    name: '',
    parts: ['color'],
    fadeMs: 2000,
    fadeBeats: 4,
    automation: { enabled: false, energy: [...ENERGY_LEVELS] },
    gradients: [newGradient(['#ff8400', '#ff1800'])],
    movements: [],
    dimmers: [],
    targets: [],
  };
  scene.targets = app.groups.length > 0
    ? app.groups.map(({ id }) => newTarget(scene, 'group', id))
    : app.fixtures.map(({ id }) => newTarget(scene, 'fixture', id));
  return scene;
}

// The scene without everything that belongs to parts it does not control.
function withoutUnusedParts(scene) {
  const result = structuredClone(scene);
  for (const part of PARTS) {
    if (scene.parts.includes(part)) continue;
    const { list, key } = EFFECTS[part] ?? {};
    if (list) result[list] = [];
    for (const target of result.targets) {
      if (key) {
        target[key] = null;
        target[`${key}Offset`] = 0;
      }
      for (const name of PART_CAPABILITIES[part]) delete target.base[name];
    }
  }
  return result;
}

// A slider that directly changes a value between 0 and 1.
function fractionSlider(label, value, onInput) {
  const slider = createSlider({
    label, min: 0, max: 100, format: percentText, onInput: (percent) => onInput(percent / 100),
  });
  slider.set(Math.round(value * 100));
  return slider.element;
}

// A slider that directly changes a value in degrees.
function degreeSlider(label, value, [min, max], format, onInput) {
  const slider = createSlider({ label, min, max, format, onInput });
  slider.set(Math.round(value));
  return slider.element;
}

// Chooses a number of beats. first are more options before them.
function beatSelect(label, choices, value, first, onChange) {
  const beats = [...new Set([...choices, value])].filter((n) => n > 0).sort((a, b) => a - b);
  const options = beats.map((n) => [n, t(n === 1 ? 'scenes.oneBeat' : 'scenes.beats', {
    beats: n, seconds: formatNumber(n * 60 / EXAMPLE_BPM, 1), bpm: EXAMPLE_BPM,
  })]);
  return field(label, select([...first, ...options], value, (text) => onChange(Number(text))));
}

// How the music influences an effect, its tempo and its direction. beats tells
// what the speed counts, usually whole cycles.
function speedControls(effect, beats, changed) {
  const size = Math.abs(effect.cyclesPerSecond);
  let speed = size;
  let backwards = effect.cyclesPerSecond < 0;
  let lastBeats = effect[beats.key] || beats.usual;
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
  const choice = beatSelect(t(beats.label), beats.choices, lastBeats, [], (value) => {
    lastBeats = effect[beats.key] = value;
    apply();
  });
  const influence = () => {
    if (effect[beats.key] > 0) return 'beats';
    return effect.followsTempo ? 'tempo' : 'none';
  };
  const hint = el('small', { role: 'status' });
  const show = () => {
    choice.hidden = influence() !== 'beats';
    slider.element.hidden = !choice.hidden;
    hint.textContent = t(`influence.${influence()}Hint`, { bpm: EXAMPLE_BPM });
  };
  const music = select(['beats', 'tempo', 'none'].map((name) => [name, t(`influence.${name}`)]), influence(), (name) => {
    effect[beats.key] = name === 'beats' ? lastBeats : 0;
    effect.followsTempo = name !== 'none';
    // The direction is the sign of the speed, so a stopped effect needs one.
    if (name === 'beats' && speed === 0) {
      speed = 0.1;
      slider.set(speed);
    }
    show();
    apply();
  });
  show();
  return [field(t('scenes.influence'), music), choice, slider.element, hint,
    checkbox(t('scenes.backwards'), backwards, (checked) => {
      backwards = checked;
      apply();
    })];
}

function hexPart(value) {
  return Math.round((value ?? 0) * 255).toString(16).padStart(2, '0');
}

export async function createSceneEditor(app, id) {
  const isNew = id === 'new';
  const [effects, namedGobos, loaded] = await Promise.all([
    request('GET', 'api/effects'), loadGobos(app.devices), isNew ? newScene(app) : request('GET', `api/scenes/${id}`)]);
  const { id: sceneId, revision: loadedRevision, ...scene } = loaded;
  let revision = loadedRevision;
  let saved = isNew ? '' : JSON.stringify(withoutUnusedParts(scene));
  const [gradientLimits, movementLimits, dimmerLimits] = ['gradient', 'movement', 'dimmer'].map(
    (type) => effects.find((effect) => effect.type === type));

  const content = () => JSON.stringify(withoutUnusedParts(scene));
  const isDirty = () => content() !== saved;
  const problem = el('p', { className: 'notice', role: 'status' });
  const changed = () => {
    let text = '';
    if (scene.parts.length === 0) text = t('scenes.needsPart');
    else if (scene.targets.length === 0) text = t('scenes.needsTarget');
    else if (scene.automation.energy.length === 0) text = t('scenes.needsEnergy');
    if (problem.textContent !== text) problem.textContent = text;
    bar.update({
      dirty: isDirty(), valid: text === '' && isNameValid(scene.name) && Number.isFinite(scene.fadeMs),
    });
  };

  const fixtureIdsOf = (target) => (target.group === undefined
    ? [target.fixture] : fixturesOfGroups(app.groups, [target.group]));
  const targetCapabilities = (target) => {
    const ids = fixtureIdsOf(target);
    return capabilitiesOfAll(app.fixtures.filter(({ id: fixture }) => ids.includes(fixture)));
  };

  const gobosOf = (target) => {
    const ids = fixtureIdsOf(target);
    return app.fixtures.filter((fixture) => ids.includes(fixture.id) && capabilitiesOf(fixture).includes('gobo'))
      .map((fixture) => namedGobos.get(fixture.id) ?? []);
  };

  // --- Effects ---

  // Removes an effect and corrects the targets that refer to it or to later ones.
  function removeEffect(list, key, index) {
    scene[list].splice(index, 1);
    for (const assignment of scene.targets) {
      if (assignment[key] === index) assignment[key] = null;
      else if (assignment[key] > index) assignment[key] -= 1;
    }
    renderEffects();
    renderTargets();
    changed();
  }

  function effectCard(title, onRemove, ...content) {
    return el('fieldset', { className: 'card' },
      el('legend', {}, title), ...content, button(t('scenes.removeEffect', { name: title }), onRemove, 'quiet'));
  }

  // Lets all targets without an effect of this type use this one.
  function useOnFreeTargets(key, index) {
    for (const target of scene.targets) target[key] ??= index;
  }

  function spreadControl(effect, limits) {
    const choice = select(limits.spreads.map((name) => [name, t(`spread.${name}`)]), effect.spread, (name) => {
      effect.spread = name;
      changed();
    });
    return field(t('scenes.spread'), choice, t('scenes.spreadHint'));
  }

  // Only shown if there are fixtures with sections.
  function unitControl(effect) {
    if (!effect.wholeFixtures && !app.devices.some((device) => device.sections)) return [];
    return [field(t('scenes.unit'), select(
      ['section', 'fixture'].map((name) => [name, t(`unit.${name}`)]),
      effect.wholeFixtures ? 'fixture' : 'section',
      (name) => {
        if (name === 'fixture') effect.wholeFixtures = true;
        else delete effect.wholeFixtures;
        changed();
      }))];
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
      // A single color has nothing that could change.
      ...(gradient.colors.length > 1 ? [...speedControls(gradient, {
        key: 'beatsPerColor', label: 'scenes.beatsPerColor', choices: COLOR_BEATS, usual: 4,
      }, changed), spreadControl(gradient, gradientLimits), ...unitControl(gradient)] : []));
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
    const previewHint = el('small');
    const routeHint = el('p', { className: 'notice', role: 'status' });
    const showRoute = () => {
      previewHint.textContent = movement.shape === 'points' ? '' : t('scenes.previewHint');
      routeHint.textContent = '';
      if (movement.shape === 'points') return;
      const { way, tilt, scale = 1 } = routeOf(movement);
      const hints = [];
      if (tilt !== movement.center[1]) hints.push(t('scenes.movedToAxis'));
      if (way === 'around') hints.push(t('scenes.aroundAxis'));
      if (scale < 1) hints.push(t('scenes.shapeSmaller', { percent: percentText(Math.round(scale * 100)) }));
      routeHint.textContent = hints.join(' ');
    };
    const draw = () => {
      preview.draw(selectedPoints.get(movement));
      showRoute();
    };
    const update = () => {
      draw();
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
      const degrees = (key, axis, text, range, format) => degreeSlider(t(text), movement[key][axis], range, format,
        (value) => { movement[key][axis] = value; update(); });
      const controls = [
        degrees('center', 0, 'scenes.centerPan', movementLimits.centerPan, degreeText),
        degrees('center', 1, 'scenes.centerTilt', movementLimits.centerTilt, degreeText),
        degrees('size', 0, 'scenes.shapeWidth', movementLimits.size, sizeText)];
      if (movement.shape !== 'line') {
        controls.push(degrees('size', 1, 'scenes.shapeHeight', movementLimits.size, sizeText));
      }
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
        format: degreeText,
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
        usual: movement.shape === 'points' ? 4 : 16,
      }, update));
      draw();
      if (focusKey) content.querySelector(`[data-key="${focusKey}"]`)?.focus();
    }
    render();
    return effectCard(title, () => removeEffect('movements', 'movement', index),
      field(t('scenes.shape'), choice), preview.element, previewHint, routeHint, content, spreadControl(movement, movementLimits),
      ...unitControl(movement));
  }

  function dimmerCard(dimmer, index) {
    const title = t('scenes.dimmerName', { letter: letter(index) });
    const content = el('div', { className: 'stack' });
    const spreading = spreadControl(dimmer, dimmerLimits);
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
        renderTargets(); // the place in a chase replaces the shift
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
          usual: isChase ? 1 : 4,
        }, changed));
      if (focusKey) content.querySelector(`[data-key="${focusKey}"]`)?.focus();
    }
    render();
    return effectCard(title, () => removeEffect('dimmers', 'dimmer', index),
      field(t('scenes.shape'), choice), content, spreading, ...unitControl(dimmer));
  }

  const gradients = el('section', { className: 'panel' });
  const dimmers = el('section', { className: 'panel' });
  const movements = el('section', { className: 'panel' });

  function renderEffects() {
    previews = [];
    const section = (part, createCard, limits, create) => {
      const { list } = EFFECTS[part];
      const add = button(t('scenes.addEffect'), () => {
        scene[list].push(create());
        useOnFreeTargets(EFFECTS[part].key, scene[list].length - 1);
        renderEffects();
        renderTargets();
        changed();
      });
      add.disabled = scene[list].length >= limits.maxPerScene;
      return [el('h3', {}, t(`part.${part}`)), ...scene[list].map(createCard), add];
    };
    gradients.replaceChildren(...section('color', gradientCard, gradientLimits,
      () => newGradient(['#ffffff', '#0020ff'])), el('small', {}, t('scenes.flashHint')));
    dimmers.replaceChildren(...section('brightness', dimmerCard, dimmerLimits, newDimmer),
      el('small', {}, t('scenes.dimmerHint')));
    movements.replaceChildren(...section('movement', movementCard, movementLimits, newMovement));
    gradients.hidden = !scene.parts.includes('color');
    dimmers.hidden = !scene.parts.includes('brightness');
    movements.hidden = !scene.parts.includes('movement');
  }

  // --- What and for whom ---

  function toggle(text, pressed, onChange) {
    const element = button(text, () => {
      const on = element.ariaPressed !== 'true';
      element.ariaPressed = String(on);
      onChange(on);
    }, 'chip');
    element.ariaPressed = String(pressed);
    return element;
  }

  function setPart(part, on) {
    scene.parts = PARTS.filter((name) => (name === part ? on : scene.parts.includes(name)));
    const { list, key } = EFFECTS[part] ?? {};
    if (on && part === 'brightness') {
      for (const target of scene.targets) target.base.dimmer ??= 1;
    } else if (on && list && scene[list].length === 0) {
      scene[list].push(part === 'color' ? newGradient(['#ff8400', '#ff1800']) : newMovement());
      useOnFreeTargets(key, 0);
    }
    renderEffects();
    beam.render();
    renderTargets();
    changed();
  }

  const hasTarget = (kind, targetId) => scene.targets.some((target) => target[kind] === targetId);

  function setTargets(kind, ids, on) {
    scene.targets = on
      ? [...scene.targets, ...ids.filter((id) => !hasTarget(kind, id)).map((id) => newTarget(scene, kind, id, beam.values()))]
      : scene.targets.filter((target) => !ids.includes(target[kind]));
    beam.render();
    renderTargets();
    changed();
  }

  // Entries have a name and the ids that they stand for.
  function targetToggles(kind, entries) {
    const isPressed = ({ ids }) => ids.every((id) => hasTarget(kind, id));
    const toggles = entries.map((entry) => toggle(entry.name, isPressed(entry), (on) => {
      setTargets(kind, entry.ids, on);
      // A fixture and its sections depend on each other.
      toggles.forEach((other, i) => { other.ariaPressed = String(isPressed(entries[i])); });
    }));
    return el('div', { className: 'colors' }, ...toggles);
  }
  const names = new Map(app.fixtures.map(({ id, name }) => [id, name]));
  const singleFixtures = targetToggles('fixture', app.devices.flatMap((device) => {
    const ids = sectionIds(device);
    const single = ids.map((id) => ({ name: names.get(id), ids: [id] }));
    if (ids.length === 1) return single;
    return [{ name: t('fixtures.allSections', { name: device.name, count: ids.length }), ids }, ...single];
  }));

  // --- Settings for each target ---

  const targetList = el('div', { className: 'stack tight' });
  const targetPanel = el('section', { className: 'panel' },
    el('h3', {}, t('scenes.perTarget')), el('small', {}, t('scenes.perTargetHint')), targetList);
  const cannot = el('p', { className: 'notice', role: 'status' });
  const open = new Set();

  function baseControls(assignment, capabilities) {
    const { base } = assignment;
    const has = (name) => capabilities.includes(name)
      && scene.parts.some((part) => PART_CAPABILITIES[part].includes(name));
    const set = (name) => (value) => { base[name] = value; changed(); };
    const controls = [];
    const fraction = (name, initial = 0) => controls.push(
      fractionSlider(t(`function.${name}`), base[name] ?? initial, set(name)));

    // Without a dimmer channel, the colors get darker instead.
    if (scene.parts.includes('brightness') && suits('brightness', capabilities)) fraction('dimmer');
    if (assignment.gradient === null && RGB.some(has)) {
      const input = el('input', {
        type: 'color', value: `#${hexPart(base.red)}${hexPart(base.green)}${hexPart(base.blue)}`,
      });
      input.addEventListener('input', () => {
        RGB.forEach((name, i) => {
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
    if (has('colorTemperature')) {
      // Without a choice, each fixture uses its own normal one.
      const show = () => {
        slider.hidden = base.colorTemperature === undefined;
      };
      let last = base.colorTemperature ?? 0.5;
      const slider = createBeamSlider('colorTemperature', last, (value) => {
        last = value;
        set('colorTemperature')(value);
      });
      show();
      controls.push(checkbox(t('scenes.setColorTemperature'), base.colorTemperature !== undefined, (checked) => {
        if (checked) base.colorTemperature = last;
        else delete base.colorTemperature;
        show();
        changed();
      }), slider);
    }
    if (has('colorWheel')) {
      const slider = createSlider({
        label: t('function.colorWheel'), min: 0, max: 255, format: (value) => formatNumber(value), onInput: set('colorWheel'),
      });
      slider.set(base.colorWheel ?? 0);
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
      renderTargets(keyOf(assignment), key);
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

  const keyOf = (target) => (target.group === undefined ? `fixture${target.fixture}` : `group${target.group}`);

  function nameOf(target) {
    const list = target.group === undefined ? app.fixtures : app.groups;
    return list.find((entry) => entry.id === (target.group ?? target.fixture))?.name ?? '';
  }

  const beam = createBeamEditor({ scene, capabilitiesOf: targetCapabilities, nameOf, gobosOf, changed });

  function targetCard(target) {
    const capabilities = targetCapabilities(target);
    const can = (part) => scene.parts.includes(part) && suits(part, capabilities);
    const content = [];
    if (can('color') && RGB.some((color) => capabilities.includes(color))) {
      content.push(...effectControls(target, 'gradient', 'gradients', 'scenes.noGradient', 'scenes.gradientName'));
    }
    if (can('brightness')) {
      content.push(...effectControls(target, 'dimmer', 'dimmers', 'scenes.noDimmer', 'scenes.dimmerName',
        (effect) => effect.shape !== 'chase'));
    }
    if (can('movement')) {
      content.push(...effectControls(target, 'movement', 'movements', 'scenes.noMovement', 'scenes.movementName'));
    }
    content.push(...baseControls(target, capabilities));
    const key = keyOf(target);
    const details = el('details', { className: 'card', open: open.has(key) },
      el('summary', {}, el('strong', {}, nameOf(target))),
      ...(content.length > 0 ? content : [el('p', { className: 'muted' }, t('scenes.nothingToSet'))]));
    details.dataset.target = key;
    details.addEventListener('toggle', () => {
      if (details.open) open.add(key);
      else open.delete(key);
    });
    return details;
  }

  // After a change, the focus returns to the control that caused it.
  function renderTargets(focusTarget, focusKey) {
    targetList.replaceChildren(...scene.targets.map(targetCard));
    targetPanel.hidden = scene.targets.length === 0 || scene.parts.every((part) => part === 'beam');
    const all = [...new Set(scene.targets.flatMap(targetCapabilities))];
    cannot.textContent = scene.targets.length > 0
      ? scene.parts.filter((part) => !suits(part, all)).map((part) => t(`scenes.cannot.${part}`)).join(' ') : '';
    if (focusTarget === undefined) return;
    targetList.querySelector(
      `[data-target="${focusTarget}"] [data-key="${focusKey}"] :is(select, input)`)?.focus();
  }

  // --- Actions ---

  async function save() {
    const body = withoutUnusedParts(scene);
    const result = isNew
      ? await app.save('POST', 'api/scenes', body)
      : await app.save('PUT', `api/scenes/${id}`, { ...body, revision });
    if (!result) return;
    revision = result.revision;
    saved = JSON.stringify(body);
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
      text: t(app.state && layers.sceneState(app.state, sceneId) !== 'false' ? 'scenes.deleteActive' : 'scenes.deleteText'),
      action: t('form.delete'),
      danger: true,
    });
    if (!yes || !await app.save('DELETE', `api/scenes/${id}`)) return;
    saved = content();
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

  const { automation } = scene;
  const levels = el('div', { className: 'stack' },
    el('div', { className: 'colors', role: 'group', ariaLabel: t('scenes.energy') },
      ...ENERGY_LEVELS.map((level) => toggle(t(`energy.${level}`), automation.energy.includes(level), (on) => {
        automation.energy = ENERGY_LEVELS.filter(
          (other) => (other === level ? on : automation.energy.includes(other)));
        changed();
      }))),
    el('small', {}, t('scenes.energyHint')));
  function showLevels() {
    levels.hidden = !automation.enabled;
  }
  showLevels();

  const layers = createLayers(app);
  const activate = button(t('scenes.activate'), () => app.changeLayers({ scene: sceneId }));
  const bar = editorBar({
    title: isNew ? t('scenes.new') : loaded.name, back: '#/scenes', onSave: save,
  });
  const element = el('div', { className: 'stack' },
    bar.element,
    ...(isNew ? [] : [el('div', { className: 'actions' }, activate,
      button(t('scenes.duplicate'), duplicate), button(t('form.delete'), remove, 'danger'))]),
    problem,
    el('section', { className: 'panel' },
      field(t('form.name'), nameInput(scene.name, (name) => { scene.name = name; changed(); }))),
    el('section', { className: 'panel' },
      el('h3', {}, t('scenes.what')),
      el('div', { className: 'colors', role: 'group', ariaLabel: t('scenes.what') },
        ...usefulParts(app).map((part) => toggle(t(`part.${part}`), scene.parts.includes(part), (on) => setPart(part, on)))),
      el('small', {}, t('scenes.whatHint'))),
    el('section', { className: 'panel' },
      el('h3', {}, t('scenes.forWhom')),
      app.groups.length > 0
        ? targetToggles('group', app.groups.map(({ id, name }) => ({ name, ids: [id] }))) : el('p', { className: 'muted' }, t('groups.none')),
      app.fixtures.length > 0
        ? el('details', { className: 'card', open: scene.targets.some((target) => target.fixture !== undefined) },
          el('summary', {}, el('strong', {}, t('scenes.singleFixtures'))), singleFixtures)
        : el('p', { className: 'muted' }, t('fixtures.none')),
      cannot),
    gradients,
    dimmers,
    movements,
    beam.element,
    targetPanel,
    el('section', { className: 'panel' },
      beatSelect(t('scenes.fade'), FADE_BEATS, scene.fadeBeats, [[0, t('scenes.inSeconds')]], (beats) => {
        scene.fadeBeats = beats;
        showFadeTime();
        changed();
      }),
      fadeTime),
    el('section', { className: 'panel' },
      el('h3', {}, t('auto.title')),
      checkbox(t('scenes.automatic'), automation.enabled, (checked) => {
        automation.enabled = checked;
        // A hidden choice must not block saving.
        if (!checked && automation.energy.length === 0) {
          automation.energy = [...ENERGY_LEVELS];
          levels.querySelectorAll('[aria-pressed]').forEach((item) => item.setAttribute('aria-pressed', 'true'));
        }
        showLevels();
        changed();
      }),
      levels));
  renderEffects();
  beam.render();
  renderTargets();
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
      if (isNew) return;
      const isActive = layers.sceneState(state, sceneId) === 'true';
      activate.disabled = isActive;
      activate.textContent = t(isActive ? 'scenes.isActive' : 'scenes.activate');
    },
  };
}
