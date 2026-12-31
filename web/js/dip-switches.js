// SPDX-License-Identifier: GPL-3.0-or-later
// A small picture of the DIP switches that set the start address of a device.
import { el } from './dom.js';
import { addressSwitches, DIP_SWITCHES } from './fixture-model.js';
import { t } from './i18n.js';

export function createDipSwitches() {
  const switches = Array.from({ length: DIP_SWITCHES }, (_, i) => el('span', {}, el('i'), String(i + 1)));
  const picture = el('span', { className: 'switch-row', ariaHidden: 'true' }, ...switches);
  const text = el('span');
  const element = el('div', { className: 'dip' }, picture, text);

  function update(address) {
    const on = addressSwitches(address);
    element.classList.toggle('unknown', on.length === 0);
    switches.forEach((item, i) => item.classList.toggle('on', on.includes(i + 1)));
    if (on.length > 0) {
      text.replaceChildren(t('fixtures.dipOn', { numbers: on.join(', ') }), el('br'), t('fixtures.dipLast'));
    } else {
      // The editor already warns about an invalid address.
      text.textContent = Number.isInteger(address) ? t('fixtures.dipImpossible') : '';
    }
  }

  return { element, update };
}
