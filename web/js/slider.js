// SPDX-License-Identifier: GPL-3.0-or-later
import { el } from './dom.js';

const HOLD_MS = 500; // answers to older movements may still arrive

// A labeled slider. onInput is called while it moves. set() shows a value from
// the server. While someone is moving the slider, that value waits.
export function createSlider({ label, min, max, step = 1, format, onInput }) {
  let holdTimer = 0;
  let waiting = null;
  const output = el('output');
  const input = el('input', { type: 'range', min, max, step });
  const note = el('small');

  function show(value) {
    output.textContent = format(value);
    input.setAttribute('aria-valuetext', format(value));
    input.style.setProperty('--fill', `${(value - min) / (max - min) * 100}%`);
  }
  function apply(value) {
    input.value = value;
    show(value);
  }
  function release() {
    holdTimer = 0;
    if (waiting !== null) apply(waiting);
    waiting = null;
  }
  input.addEventListener('input', () => {
    clearTimeout(holdTimer);
    holdTimer = setTimeout(release, HOLD_MS);
    show(input.valueAsNumber);
    onInput(input.valueAsNumber);
  });

  return {
    element: el('label', { className: 'slider' }, el('span', {}, label), output, input, note),
    note,
    set(value) {
      if (holdTimer) waiting = value;
      else apply(value);
    },
  };
}
