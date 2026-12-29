// SPDX-License-Identifier: GPL-3.0-or-later
// Shows the tempo of the music, flashes on every beat, and shows the energy that
// scenes are chosen by.
import { el } from './dom.js';
import { formatNumber, t } from './i18n.js';

const LEVELS = ['calm', 'normal', 'strong'];

function createEnergy() {
  const bars = el('span', { className: 'bars', ariaHidden: 'true' }, ...LEVELS.map(() => el('i')));
  const hidden = el('span', { className: 'visually-hidden' }, `${t('audio.energy')}: `);
  const text = el('span', { className: 'word' });
  let shown;
  return {
    element: el('span', { className: 'energy', title: t('audio.energy') }, bars, hidden, text),
    update(level) {
      if (level === shown) return;
      shown = level;
      const count = LEVELS.indexOf(level) + 1; // 0: not known
      [...bars.children].forEach((bar, index) => bar.classList.toggle('on', index < count));
      text.textContent = count > 0 ? t(`energy.${level}`) : '–';
    },
  };
}

export function createTempo(...children) {
  const beat = el('span', { className: 'beat', ariaHidden: 'true' });
  const text = el('strong');
  const energy = createEnergy();
  let beats = null;
  return {
    element: el('p', { className: 'tempo' }, beat, text, energy.element, ...children),
    update(audio) {
      if (beats !== null && audio.beats !== beats) {
        beat.classList.remove('hit');
        void beat.offsetWidth; // restarts the animation
        beat.classList.add('hit');
      }
      beats = audio.beats;
      let value = `${formatNumber(audio.bpm)} BPM`;
      if (audio.silence) value = t('audio.isSilent');
      else if (audio.bpm === 0) value = t('audio.noTempo');
      if (text.textContent !== value) text.textContent = value;
      energy.update(audio.energyLevel);
    },
  };
}
