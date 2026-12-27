// SPDX-License-Identifier: GPL-3.0-or-later
import { el } from '../dom.js';
import { formatNumber, t } from '../i18n.js';
import { createSlider } from '../slider.js';
import { createStage } from '../stage.js';
import { createTempo } from '../tempo.js';

export function createLiveView(app) {
  const { scenes, fixtures } = app;
  const stage = createStage(fixtures);
  const tempo = createTempo(
    el('a', { href: '#/audio', className: 'badge' }, t('audio.simulation')));
  const buttons = new Map(scenes.map((scene) => [scene.id, el('button', {
    type: 'button',
    className: 'scene',
    onclick: () => app.change({ scene: scene.id }),
  }, scene.name)]));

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
    tempo.element,
    fixtures.length > 0 ? stage.element : el('p', { className: 'empty' }, t('fixtures.none')),
    el('section', {},
      el('h3', {}, t('nav.scenes')),
      scenes.length > 0
        ? el('div', { className: 'scenes' }, ...buttons.values())
        : el('p', { className: 'empty' }, t('scenes.none'))),
    el('section', { className: 'panel columns' }, master.element, speed.element));

  return {
    element,
    showState(state) {
      for (const [id, button] of buttons) button.setAttribute('aria-pressed', id === state.scene);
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
  };
}
