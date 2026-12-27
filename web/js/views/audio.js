// SPDX-License-Identifier: GPL-3.0-or-later
import { createSender, request } from '../api.js';
import { checkbox, field, numberInput, saveButton } from '../controls.js';
import { el } from '../dom.js';
import { formatNumber, t } from '../i18n.js';
import { createSlider } from '../slider.js';

function createMeter(name) {
  const bar = el('div', { className: 'meter', ariaHidden: 'true' });
  const value = el('span', { className: 'value' });
  return {
    element: el('div', { className: 'meter-row' }, el('span', {}, t(`audio.${name}`)), bar, value),
    set(level) {
      bar.style.setProperty('--fill', level);
      value.textContent = `${formatNumber(level * 100)} %`;
    },
  };
}

export async function createAudioView(app) {
  const settings = await request('GET', 'api/settings');
  let saved = JSON.stringify(settings);

  // --- Simulation ---

  const simulate = createSender(
    (change) => request('PATCH', 'api/simulation', change).then(app.showState), app.showError);
  const bpm = createSlider({
    label: t('audio.tempo'),
    min: 40,
    max: 240,
    format: (value) => `${formatNumber(value)} BPM`,
    onInput: (value) => simulate({ bpm: value }),
  });
  const level = createSlider({
    label: t('audio.level'),
    min: 0,
    max: 100,
    format: (value) => `${formatNumber(value)} %`,
    onInput: (value) => simulate({ level: value / 100 }),
  });
  const silence = checkbox(t('audio.silence'), false, (checked) => simulate({ silence: checked }));

  // --- Display ---

  const meters = Object.fromEntries(['level', 'bass', 'mid', 'treble'].map((name) => [name, createMeter(name)]));
  const beat = el('span', { className: 'beat', ariaHidden: 'true' });
  const tempo = el('strong');
  const details = el('span', { className: 'muted' });
  let beats = null;

  // --- Rules ---

  const { tempoSpeed, beatScene } = settings;
  const numbers = [];
  const number = (text, target, key, options, factor = 1) => {
    const input = numberInput({
      ...options,
      value: target[key] / factor,
      onChange: (value) => { target[key] = Math.round(value * factor * 1000) / 1000; update(); },
    });
    numbers.push(input);
    return field(t(text), input);
  };
  const save = saveButton(async () => {
    const result = await app.save('PUT', 'api/settings', settings);
    if (!result) return;
    settings.revision = result.revision;
    saved = JSON.stringify(settings);
    update();
  });
  const isDirty = () => JSON.stringify(settings) !== saved;
  const update = () => {
    save.enable(isDirty() && numbers.every((input) => input.validity.valid));
  };
  const toggle = (text, target) => checkbox(t(text), target.enabled, (checked) => {
    target.enabled = checked;
    update();
  });

  const element = el('div', { className: 'stack' },
    el('h2', {}, t('nav.audio')),
    el('section', { className: 'panel simulation' },
      el('h3', {}, el('span', { className: 'badge' }, t('audio.simulation')), ` ${t('audio.source')}`),
      el('p', { className: 'muted' }, t('audio.simulationHint')),
      el('div', { className: 'columns' }, bpm.element, level.element),
      silence),
    el('section', { className: 'panel' },
      el('h3', {}, t('audio.analysis')),
      el('p', { className: 'tempo' }, beat, tempo, details),
      ...Object.values(meters).map((meter) => meter.element)),
    el('section', { className: 'panel' },
      el('h3', {}, t('audio.rules')),
      el('fieldset', { className: 'card' },
        el('legend', {}, t('audio.tempoRule')),
        el('small', {}, t('audio.tempoRuleHint')),
        toggle('audio.enabled', tempoSpeed),
        el('div', { className: 'columns' },
          number('audio.referenceBpm', tempoSpeed, 'referenceBpm', { min: 40, max: 240 }),
          number('audio.smoothing', tempoSpeed, 'smoothingMs', { min: 0.2, max: 10, step: 0.1 }, 1000),
          number('audio.minFactor', tempoSpeed, 'minFactor', { min: 0.1, max: 1, step: 0.05 }),
          number('audio.maxFactor', tempoSpeed, 'maxFactor', { min: 1, max: 4, step: 0.05 }),
          number('audio.minConfidence', tempoSpeed, 'minConfidence', { min: 0, max: 100 }, 0.01))),
      el('fieldset', { className: 'card' },
        el('legend', {}, t('audio.beatRule')),
        el('small', {}, t('audio.beatRuleHint')),
        toggle('audio.enabled', beatScene),
        el('div', { className: 'columns' },
          number('audio.beats', beatScene, 'beats', { min: 1, max: 256 }),
          number('audio.minDuration', beatScene, 'minDurationMs', { min: 1, max: 600, step: 0.5 }, 1000))),
      el('fieldset', { className: 'card' },
        el('legend', {}, t('audio.safety')),
        number('audio.maxFlash', settings, 'maxFlashHz', { min: 0.5, max: 3, step: 0.1 }),
        el('small', {}, t('audio.maxFlashHint'))),
      save.element));
  update();

  return {
    element,
    isDirty,
    showState({ simulation }) {
      bpm.set(simulation.bpm);
      level.set(Math.round(simulation.level * 100));
      silence.querySelector('input').checked = simulation.silence;
    },
    showFrame({ audio, speed }) {
      for (const [name, meter] of Object.entries(meters)) meter.set(audio[name]);
      if (beats !== null && audio.beats !== beats) {
        beat.classList.remove('hit');
        void beat.offsetWidth; // restarts the animation
        beat.classList.add('hit');
      }
      beats = audio.beats;
      tempo.textContent = audio.silence ? t('audio.isSilent') : `${formatNumber(audio.bpm)} BPM`;
      details.textContent = t('audio.details', {
        confidence: formatNumber(audio.confidence * 100), beats: audio.beats, speed: formatNumber(speed, 2),
      });
    },
  };
}
