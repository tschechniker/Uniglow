// SPDX-License-Identifier: GPL-3.0-or-later
import { request } from './api.js';
import { button } from './controls.js';
import { el } from './dom.js';
import { t } from './i18n.js';
import { PARTS } from './layers.js';

// Chooses who changes scenes: only people, or Uniglow as well.
export function createAutomation(app) {
  const chips = (label, ...children) => el('div', { className: 'colors', role: 'group', ariaLabel: label }, ...children);
  const modes = [false, true].map((automatic) => [automatic, button(
    t(automatic ? 'auto.on' : 'auto.off'), () => app.change({ automatic }), 'chip')]);
  let held = [];
  const holds = PARTS.map((part) => [part, button(t(`part.${part}`), () => {
    held = held.includes(part) ? held.filter((other) => other !== part) : [...held, part];
    showHeld();
    app.change({ held });
  }, 'chip')]);
  const next = button(t('auto.next'),
    () => request('POST', 'api/layers/next', {}).catch(app.showError), 'primary');
  const hint = el('small', { role: 'status' });
  const isUsable = app.scenes.some(({ automation }) => automation.enabled);
  const details = el('div', { className: 'stack tight' },
    next, el('span', { className: 'muted' }, t('auto.hold')),
    chips(t('auto.hold'), ...holds.map(([, chip]) => chip)));

  function showHeld() {
    for (const [part, chip] of holds) chip.ariaPressed = String(held.includes(part));
  }

  return {
    element: el('section', { className: 'panel' },
      el('h3', {}, t('auto.title')),
      chips(t('auto.title'), ...modes.map(([, chip]) => chip)), hint, details),
    showState(state) {
      for (const [automatic, chip] of modes) chip.ariaPressed = String(automatic === state.automatic);
      held = state.held;
      showHeld();
      details.hidden = !state.automatic || !isUsable;
      const text = t(!state.automatic ? 'auto.offHint' : isUsable ? 'auto.onHint' : 'auto.noScenes');
      if (hint.textContent !== text) hint.textContent = text;
    },
  };
}
