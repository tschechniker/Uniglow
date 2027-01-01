// SPDX-License-Identifier: GPL-3.0-or-later
import { createAutomation } from '../automation.js';
import { button } from '../controls.js';
import { el } from '../dom.js';
import { capabilitiesOf } from '../fixture-model.js';
import { formatNumber, t } from '../i18n.js';
import { createLayers, PARTS, targetNames } from '../layers.js';
import { createSlider } from '../slider.js';
import { createStage } from '../stage.js';
import { createTempo } from '../tempo.js';

let chosenGroup = 0; // 0 for all, kept while another view is open

// The buttons for the scenes, sorted by what they control.
function createScenePad(app) {
  const element = el('div', { className: 'stack' });
  const group = () => (chosenGroup ? { group: chosenGroup } : {});
  let updates = [];

  // The text changes with the state, so that color is not the only sign.
  function sceneButton(layers, scene) {
    const note = el('small');
    const tile = el('button', {
      type: 'button',
      className: 'scene',
      onclick: () => app.changeLayers({ scene: scene.id, ...group() }),
    }, scene.name, note);
    updates.push((state) => {
      const pressed = layers.sceneState(state, scene.id);
      tile.ariaPressed = pressed;
      note.textContent = pressed === 'mixed' ? t('live.partly') : targetNames(app, scene);
    });
    return tile;
  }

  function clearButton(layers, part) {
    const tile = el('button', {
      type: 'button',
      className: 'scene',
      onclick: () => app.changeLayers({ clear: part, ...group() }),
    }, t(`live.clear.${part}`), el('small', {}, t(`live.clearHint.${part}`)));
    updates.push((state) => { tile.ariaPressed = String(layers.isClear(state, part)); });
    return tile;
  }

  function section(title, tiles) {
    return el('section', {}, el('h3', {}, title), tiles.length > 0
      ? el('div', { className: 'scenes' }, ...tiles)
      : el('p', { className: 'muted' }, t('live.notPossible')));
  }

  function render() {
    updates = [];
    const layers = createLayers(app, chosenGroup);
    const scenes = app.scenes.filter((scene) => layers.concerns(scene.id));
    const mixed = scenes.filter((scene) => scene.parts.length > 1);
    // Without a scene for the beam, there is nothing to choose.
    const parts = PARTS.filter((part) => part !== 'beam' || scenes.some((scene) => scene.parts.includes(part)));
    element.replaceChildren(
      ...(app.scenes.length > 0 ? [] : [el('p', { className: 'empty' }, t('scenes.none'))]),
      ...parts.map((part) => section(t(`part.${part}`), layers.has(part)
        ? [...scenes.filter((scene) => scene.parts.length === 1 && scene.parts[0] === part)
          .map((scene) => sceneButton(layers, scene)), clearButton(layers, part)]
        : [])),
      ...(mixed.length > 0
        ? [section(t('live.mixed'), mixed.map((scene) => sceneButton(layers, scene)))] : []));
    if (app.state) update(app.state);
  }

  function update(state) {
    for (const show of updates) show(state);
  }

  render();
  return { element, render, update };
}

function createGroupChoice(app, onChange) {
  const hint = el('small', { role: 'status' });
  const chips = [{ id: 0, name: t('live.allGroups') }, ...app.groups].map(({ id, name }) => {
    const chip = button(name, () => {
      chosenGroup = id;
      show();
      onChange();
    }, 'chip');
    return { id, name, chip };
  });
  function show() {
    for (const { id, chip } of chips) chip.ariaPressed = String(id === chosenGroup);
    hint.textContent = chosenGroup
      ? t('live.onlyGroup', { name: chips.find(({ id }) => id === chosenGroup).name })
      : t('live.allGroupsHint');
  }
  show();
  return el('div', { className: 'stack tight' },
    el('div', { className: 'colors', role: 'group', ariaLabel: t('live.chooseGroup') },
      ...chips.map(({ chip }) => chip)),
    hint);
}

export function createLiveView(app) {
  const { groups, switchBar } = app;
  // Leaves out fog machines and the like, which only have switches.
  const devices = app.devices.filter((device) => capabilitiesOf(device).length > 0);
  if (!groups.some(({ id }) => id === chosenGroup)) chosenGroup = 0;
  const stage = createStage(devices);
  const source = el('a', { href: '#/audio', className: 'source' });
  const tempo = createTempo(source);
  const pad = createScenePad(app);
  const automation = createAutomation(app);

  const master = createSlider({
    label: t('live.master'),
    min: 0,
    max: 100,
    format: (value) => `${formatNumber(value)} %`,
    onInput: (value) => app.change({ master: value / 100 }),
  });
  const speed = createSlider({
    label: t('live.speed'),
    min: 0,
    max: 4,
    step: 0.05,
    format: (value) => `${formatNumber(value, 2)}×`,
    onInput: (value) => app.change({ speed: value }),
  });
  let baseSpeed = 1;

  const element = el('div', { className: 'stack' },
    el('h2', { className: 'visually-hidden' }, t('nav.live')),
    ...(devices.length > 0
      ? [stage.element, switchBar.element, ...(groups.length > 0 ? [createGroupChoice(app, pad.render)] : []), pad.element]
      : [el('p', { className: 'empty' }, t('fixtures.none')), switchBar.element]));

  return {
    element,
    tools: [tempo.element, ...automation.elements],
    controls: [master.element, speed.element],
    showState(state) {
      pad.update(state);
      switchBar.showState(state);
      automation.showState(state);
      const { audio } = state;
      source.textContent = t(
        audio.state === 'running' && audio.source ? `audio.${audio.source.kind}` : `audio.badge.${audio.state}`);
      master.set(Math.round(state.master * 100));
      speed.set(state.speed);
      baseSpeed = state.speed;
    },
    showFrame(frame) {
      stage.update(frame);
      tempo.update(frame.audio);
      const differs = Math.abs(frame.speed - baseSpeed) > 0.015;
      const note = differs ? t('live.speedNow', { value: formatNumber(frame.speed, 2) }) : '';
      if (speed.note.textContent !== note) speed.note.textContent = note;
    },
    destroy: switchBar.releaseAll,
  };
}
