// SPDX-License-Identifier: GPL-3.0-or-later
import { el } from '../dom.js';
import { formatNumber, t } from '../i18n.js';
import { createSlider } from '../slider.js';
import { createStage } from '../stage.js';

export function createLiveView({ scenes, fixtures, change }) {
  const stage = createStage(fixtures);
  const buttons = new Map(scenes.map((scene) => [scene.id, el('button', {
    type: 'button',
    className: 'scene',
    onclick: () => change({ scene: scene.id }),
  }, scene.name)]));

  const master = createSlider({
    label: t('live.master'),
    min: 0,
    max: 100,
    step: 1,
    format: (value) => `${formatNumber(value)} %`,
    onInput: (value) => change({ master: value / 100 }),
  });
  const speed = createSlider({
    label: t('live.speed'),
    min: 0,
    max: 4,
    step: 0.05,
    format: (value) => `${formatNumber(value, 2)}×`,
    onInput: (value) => change({ speed: value }),
  });
  let baseSpeed = 1;

  const element = el('div', { className: 'live' },
    el('h2', { className: 'visually-hidden' }, t('live.title')),
    fixtures.length > 0 ? stage.element : el('p', {}, t('live.noFixtures')),
    el('section', {},
      el('h3', {}, t('live.scenes')),
      scenes.length > 0
        ? el('div', { className: 'scenes' }, ...buttons.values())
        : el('p', {}, t('live.noScenes'))),
    el('section', { className: 'panel' }, master.element, speed.element));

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
      const differs = Math.abs(frame.speed - baseSpeed) > 0.015;
      const note = differs ? t('live.speedNow', { value: formatNumber(frame.speed, 2) }) : '';
      if (speed.note.textContent !== note) speed.note.textContent = note;
    },
  };
}
