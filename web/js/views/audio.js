// SPDX-License-Identifier: GPL-3.0-or-later
import { createSender, request } from '../api.js';
import { createSourceChoice } from '../audio-source.js';
import { checkbox, field, numberInput, saveButton } from '../controls.js';
import { el } from '../dom.js';
import { formatNumber, t } from '../i18n.js';
import { createSlider } from '../slider.js';
import { createTempo } from '../tempo.js';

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
  const [settings, source] = await Promise.all([request('GET', 'api/settings'), createSourceChoice(app)]);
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

  const simulation = el('section', { className: 'panel simulation' },
    el('h3', {}, t('audio.simulation')),
    el('p', { className: 'muted' }, t('audio.simulationHint')),
    el('div', { className: 'columns' }, bpm.element, level.element),
    silence);

  // --- Display ---

  const meters = Object.fromEntries(['level', 'bass', 'mid', 'treble', 'energy', 'soundChange'].map((name) => [name, createMeter(name)]));
  const details = el('span', { className: 'muted' });
  const tempo = createTempo(details);
  const realHint = el('p', { className: 'muted' }, t('audio.realHint'));

  // --- Rules ---

  const { tempoSpeed, automation } = settings;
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
  const wrongOrder = el('p', { className: 'notice', role: 'status' });
  const update = () => {
    checkTimes();
    save.enable(isDirty() && numbers.every((input) => input.validity.valid));
  };
  const toggle = (text, target) => checkbox(t(text), target.enabled, (checked) => {
    target.enabled = checked;
    update();
  });

  const followEnergy = checkbox(t('auto.followEnergy'), automation.followEnergy, (checked) => {
    automation.followEnergy = checked;
    update();
  });
  const minutes = (text, key, min) => number(text, automation, key, { min, max: 60, step: 0.25 }, 60000);
  const minLook = minutes('auto.minLook', 'minLookMs', 0.25);
  const maxLook = minutes('auto.maxLook', 'maxLookMs', 0.25);
  const minSound = number('auto.minSound', automation, 'minSoundChange', { min: 0, max: 100 }, 0.01);
  // The order of the two times matters, whichever of them was changed.
  function checkTimes() {
    const isWrong = automation.minLookMs > automation.maxLookMs;
    maxLook.querySelector('input').setCustomValidity(isWrong ? t('auto.wrongOrder') : '');
    wrongOrder.textContent = isWrong ? t('auto.wrongOrder') : '';
  }

  const element = el('div', { className: 'stack' },
    el('h2', {}, t('nav.audio')),
    el('section', { className: 'panel' }, el('h3', {}, t('audio.source')), source.element),
    simulation,
    el('section', { className: 'panel' },
      el('h3', {}, t('audio.analysis')),
      tempo.element,
      ...Object.values(meters).map((meter) => meter.element),
      realHint),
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
        el('legend', {}, t('auto.title')),
        el('small', {}, t('auto.timesHint')),
        el('div', { className: 'columns' }, minLook, maxLook,
          minutes('auto.variation', 'variationMs', 0), minSound),
        el('small', {}, t('auto.minSoundHint')),
        followEnergy,
        el('small', {}, t('auto.followEnergyHint')),
        wrongOrder),
      el('fieldset', { className: 'card' },
        el('legend', {}, t('audio.safety')),
        number('audio.maxFlash', settings, 'maxFlashHz', { min: 0.5, max: 3, step: 0.1 }),
        el('small', {}, t('audio.maxFlashHint'))),
      save.element));
  update();

  return {
    element,
    isDirty,
    showState(state) {
      source.showState(state);
      const isSimulated = !state.audio.source;
      simulation.hidden = !isSimulated;
      realHint.hidden = isSimulated;
      bpm.set(state.simulation.bpm);
      level.set(Math.round(state.simulation.level * 100));
      silence.querySelector('input').checked = state.simulation.silence;
    },
    showFrame({ audio, speed }) {
      for (const [name, meter] of Object.entries(meters)) meter.set(audio[name]);
      tempo.update(audio);
      details.textContent = t('audio.details', {
        confidence: formatNumber(audio.confidence * 100), speed: formatNumber(speed, 2),
      });
    },
  };
}
