// SPDX-License-Identifier: GPL-3.0-or-later
// Shows the tempo of the music and flashes on every beat.
import { el } from './dom.js';
import { formatNumber, t } from './i18n.js';

export function createTempo(...children) {
  const beat = el('span', { className: 'beat', ariaHidden: 'true' });
  const text = el('strong');
  let beats = null;
  return {
    element: el('p', { className: 'tempo' }, beat, text, ...children),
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
    },
  };
}
