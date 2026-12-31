// SPDX-License-Identifier: GPL-3.0-or-later
import { LiveEvents } from '../api.js';
import { el } from '../dom.js';
import { lastChannel, sectionName, SHARED, UNIVERSE } from '../fixture-model.js';
import { t } from '../i18n.js';
import { functionName } from './fixtures.js';

function describe(fixture, channel) {
  const number = fixture.channelSections?.[channel] ?? SHARED;
  const section = number === SHARED ? '' : ` · ${sectionName(fixture.sections, number)}`;
  return `${fixture.name}${section}: ${functionName(fixture.channels[channel])}`;
}

export function createDmxView(app) {
  const values = new Uint8Array(UNIVERSE);
  const owners = new Array(UNIVERSE).fill(null);
  for (const fixture of app.devices) {
    for (let number = fixture.address; number <= lastChannel(fixture); ++number) {
      owners[number - 1] = fixture;
    }
  }

  const cells = owners.map((owner, i) => el('button', {
    type: 'button',
    className: owner ? 'channel used' : 'channel',
    tabIndex: i === 0 ? 0 : -1,
    ariaLabel: t('dmx.channel', { number: i + 1 }),
  }, el('small', {}, i + 1), el('span', {}, '0')));
  const grid = el('div', { className: 'dmx', role: 'group', ariaLabel: t('dmx.grid') }, ...cells);
  const title = el('strong');
  const value = el('output');
  const owner = el('span', { className: 'muted' });
  const output = el('span', { className: 'badge' });
  const hint = el('p', { className: 'muted' });
  let selected = 0;

  function showValue() {
    value.textContent = `${values[selected]} · ${Math.round(values[selected] / 255 * 100)} %`;
  }
  function choose(index) {
    cells[selected].tabIndex = -1;
    cells[selected].removeAttribute('aria-current');
    selected = index;
    cells[selected].tabIndex = 0;
    cells[selected].setAttribute('aria-current', 'true');
    title.textContent = t('dmx.channel', { number: selected + 1 });
    const fixture = owners[selected];
    owner.textContent = fixture ? describe(fixture, selected + 1 - fixture.address) : t('dmx.free');
    const switches = app.switches.filter(({ channels }) => channels.some(
      ({ fixture: id, channel }) => id === fixture?.id && fixture.address + channel - 1 === selected + 1));
    if (switches.length > 0) {
      owner.append(` · ${t('dmx.switches', { names: switches.map(({ name }) => name).join(', ') })}`);
    }
    showValue();
  }

  grid.addEventListener('focusin', (event) => choose(cells.indexOf(event.target)));
  // Some browsers do not focus a button that is clicked.
  grid.addEventListener('click', (event) => {
    const index = cells.indexOf(event.target.closest('.channel'));
    if (index >= 0) choose(index);
  });
  grid.addEventListener('keydown', (event) => {
    const columns = getComputedStyle(grid).gridTemplateColumns.split(' ').length;
    const steps = {
      ArrowLeft: -1, ArrowRight: 1, ArrowUp: -columns, ArrowDown: columns, Home: -selected, End: UNIVERSE - 1 - selected,
    };
    if (!(event.key in steps)) return;
    event.preventDefault();
    const target = selected + steps[event.key];
    if (target >= 0 && target < UNIVERSE) cells[target].focus();
  });

  // This data only flows while the monitor is open.
  const events = new LiveEvents('api/events/dmx', ['dmx']);
  events.addEventListener('dmx', ({ detail }) => {
    for (let i = 0; i < UNIVERSE; ++i) {
      const number = parseInt(detail.slice(i * 2, i * 2 + 2), 16);
      if (number === values[i]) continue;
      values[i] = number;
      cells[i].lastChild.textContent = number;
      cells[i].style.setProperty('--fill', number / 255);
    }
    showValue();
  });
  events.start();
  choose(0);

  return {
    element: el('div', { className: 'stack' },
      el('h2', {}, t('dmx.title'), ' ', output),
      hint,
      el('p', { className: 'panel detail' }, title, value, owner),
      grid),
    showState({ dmx }) {
      output.textContent = t(`dmx.${dmx}`);
      hint.textContent = t(`dmx.${dmx}Hint`);
    },
    destroy: () => events.stop(),
  };
}
