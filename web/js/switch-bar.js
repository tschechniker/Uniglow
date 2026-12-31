// SPDX-License-Identifier: GPL-3.0-or-later
// The buttons for switches such as fog, part of the live view.
import { el } from './dom.js';
import { t } from './i18n.js';

// The server turns off a momentary switch when it hears nothing for 1.5 seconds.
const HOLD_MS = 400;

const wait = (ms) => new Promise((resolve) => { setTimeout(resolve, ms); });

// Calls operate(id, state) with "on", "hold" or "off". It returns the new state
// of the show, or throws.
export function createSwitchBar(operate, onError) {
  const element = el('div', { className: 'switches', role: 'group', hidden: true });
  const buttons = new Map();
  const releases = new Set(); // of all switches that are held right now
  let shown = '';
  let state = { switchesOn: [], blackout: false };
  const isOn = (id) => state.switchesOn.includes(id);

  // Requests for one switch wait for each other, so that "off" is never
  // overtaken by an older "on" or "hold".
  function createMomentary(id) {
    let last = Promise.resolve();
    let release = null;

    async function hold(released, isReleased) {
      if (isReleased()) return; // too late, the network was busy
      try {
        let { switchesOn } = await operate(id, 'on');
        // Ends early if the server has already turned it off.
        while (switchesOn.includes(id) && !await Promise.race([released, wait(HOLD_MS)])) {
          ({ switchesOn } = await operate(id, 'hold'));
        }
      } finally {
        await operate(id, 'off');
      }
    }

    function press() {
      if (release) return;
      let isReleased = false;
      const released = new Promise((resolve) => {
        release = () => {
          isReleased = true;
          releases.delete(release);
          release = null;
          resolve(true);
        };
      });
      releases.add(release);
      last = last.then(() => hold(released, () => isReleased)).catch(onError);
    }
    return { press, release: () => release?.() };
  }

  function createButton({ id, name, mode }) {
    const note = el('small');
    const element = el('button', { type: 'button', className: 'scene' }, name, note);
    const created = { element, note, mode };
    if (mode === 'toggle') {
      element.addEventListener('click', () => {
        operate(id, isOn(id) ? 'off' : 'on').catch(onError);
      });
      return created;
    }
    const { press, release } = createMomentary(id);
    element.classList.add('momentary');
    element.addEventListener('pointerdown', (event) => {
      if (event.button !== 0) return;
      element.setPointerCapture(event.pointerId); // the finger may slip off
      press();
    });
    for (const type of ['pointerup', 'pointercancel', 'lostpointercapture', 'blur']) {
      element.addEventListener(type, release);
    }
    const isKey = ({ key }) => key === ' ' || key === 'Enter';
    element.addEventListener('keydown', (event) => {
      if (!isKey(event)) return;
      event.preventDefault();
      if (!event.repeat) press();
    });
    element.addEventListener('keyup', (event) => isKey(event) && release());
    element.addEventListener('contextmenu', (event) => event.preventDefault()); // a long press
    return created;
  }

  // The text says it too, so that color is not the only sign.
  function render() {
    element.ariaLabel = t('nav.switches');
    for (const [id, { element: tile, note, mode }] of buttons) {
      const waits = isOn(id) && state.blackout; // works again when the blackout ends
      tile.ariaPressed = String(isOn(id));
      tile.classList.toggle('waiting', waits);
      const key = waits ? 'waiting' : isOn(id) ? 'on' : mode === 'momentary' ? 'hold' : 'off';
      note.textContent = t(`switches.note.${key}`);
    }
  }

  function releaseAll() {
    for (const release of [...releases]) release();
  }
  addEventListener('blur', releaseAll);
  addEventListener('pagehide', releaseAll);
  document.addEventListener('visibilitychange', () => document.hidden && releaseAll());

  return {
    element,
    releaseAll,
    setSwitches(switches) {
      const next = JSON.stringify(switches.map(({ id, name, mode }) => [id, name, mode]));
      if (next === shown) return; // keeps a button that is held
      shown = next;
      releaseAll();
      buttons.clear();
      for (const entry of switches) buttons.set(entry.id, createButton(entry));
      element.replaceChildren(...[...buttons.values()].map((entry) => entry.element));
      element.hidden = switches.length === 0;
      render();
    },
    showState(next) {
      state = next;
      render();
    },
  };
}
