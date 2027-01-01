// SPDX-License-Identifier: GPL-3.0-or-later
import { request } from './api.js';
import { button } from './controls.js';
import { el, icon } from './dom.js';
import { t } from './i18n.js';
import { usefulParts } from './layers.js';

const NEXT = 'M5 5v14l9-7zM18 5v14';
const LOCK = 'M6 11h12v9H6zM9 11V8a3 3 0 0 1 6 0v3';

// Buttons for the header. They choose who changes scenes: only people, or
// Uniglow as well.
export function createAutomation(app) {
  let isAutomatic = false;
  let held = [];
  const isUsable = app.scenes.some(({ automation }) => automation.enabled);

  const mode = el('small');
  const toggle = el('button', {
    type: 'button', className: 'mode', onclick: () => app.change({ automatic: !isAutomatic }),
  }, t('auto.name'), mode);
  const iconButton = (path, label) => el('button', { type: 'button', ariaLabel: label, title: label }, icon(path));
  const next = iconButton(NEXT, t('auto.next'));
  next.addEventListener('click', () => request('POST', 'api/layers/next', {}).catch(app.showError));

  const holds = usefulParts(app).map((part) => [part, button(t(`part.${part}`), () => {
    held = held.includes(part) ? held.filter((other) => other !== part) : [...held, part];
    showHeld();
    app.change({ held });
  }, 'chip')]);
  const menu = el('div', { popover: 'auto', className: 'menu', role: 'dialog', ariaLabel: t('auto.hold') },
    el('h3', {}, t('auto.hold')),
    el('div', { className: 'colors' }, ...holds.map(([, chip]) => chip)),
    el('small', {}, t('auto.onHint')));
  const hold = iconButton(LOCK, t('auto.hold'));
  hold.popoverTargetElement = menu;
  const problem = el('small', { role: 'status' });

  function showHeld() {
    for (const [part, chip] of holds) chip.ariaPressed = String(held.includes(part));
    hold.classList.toggle('active', held.length > 0);
    const names = held.map((part) => t(`part.${part}`)).join(', ');
    hold.ariaLabel = hold.title = names ? `${t('auto.hold')}: ${names}` : t('auto.hold');
  }

  return {
    elements: [toggle, next, hold, menu, problem],
    showState(state) {
      isAutomatic = state.automatic;
      toggle.ariaPressed = String(isAutomatic);
      toggle.title = t(isAutomatic ? 'auto.onHint' : 'auto.offHint');
      mode.textContent = t(isAutomatic ? 'auto.on' : 'auto.off');
      held = state.held;
      showHeld();
      next.hidden = hold.hidden = !isAutomatic || !isUsable;
      if (hold.hidden && menu.matches(':popover-open')) menu.hidePopover();
      const text = isAutomatic && !isUsable ? t('auto.noScenes') : '';
      if (problem.textContent !== text) problem.textContent = text;
    },
  };
}
