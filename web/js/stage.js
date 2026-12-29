// SPDX-License-Identifier: GPL-3.0-or-later
// The stage preview: shows color, brightness and position of all fixtures.
import { el } from './dom.js';
import { CAPABILITIES, capabilitiesOf, EMITTERS, hasLight, lastChannel } from './fixture-model.js';
import { formatNumber, t } from './i18n.js';

// Approximate screen colors of the light sources, 0..1.
const SOURCES = {
  red: [1, 0, 0],
  green: [0, 1, 0],
  blue: [0, 0, 1],
  white: [1, 1, 1],
  amber: [1, 0.6, 0],
  uv: [0.45, 0, 1],
};

// Returns the color at full brightness and the brightness, 0..1.
function mixLight(capabilities, values) {
  const light = [0, 0, 0];
  const emitters = capabilities.filter((name) => EMITTERS.includes(name));
  // Without colored light sources there is only a lamp, seen as white.
  if (emitters.length === 0) light.fill(1);
  for (const name of emitters) {
    SOURCES[name].forEach((part, i) => { light[i] += part * values[name] / 255; });
  }
  const peak = Math.max(...light);
  const open = capabilities.includes('shutter') && values.shutter === 0 ? 0 : 1;
  const dimmer = hasLight(capabilities) ? values.dimmer / 255 : 1;
  return {
    color: peak > 0 ? light.map((part) => Math.round(part / peak * 255)) : [0, 0, 0],
    level: Math.min(peak, 1) * dimmer * open,
  };
}

// The light of a fixture or of one of its sections.
function createField(capabilities) {
  const moves = capabilities.includes('pan') || capabilities.includes('tilt');
  const lamp = el('div', { className: 'lamp' });
  const field = el('div', { className: moves ? 'field moving' : 'field', ariaHidden: 'true' }, lamp);
  return {
    field,
    // Returns the brightness.
    update(values) {
      const { color, level: brightness } = mixLight(capabilities, values);
      lamp.style.setProperty('--light', `rgb(${color.join(' ')})`);
      // The eye sees half the light as much brighter than half.
      lamp.style.setProperty('--level', Math.sqrt(brightness).toFixed(3));
      if (moves) {
        lamp.style.left = `${values.pan / 65535 * 100}%`;
        lamp.style.top = `${100 - values.tilt / 65535 * 100}%`;
      }
      return brightness;
    },
  };
}

function createTile(device) {
  const sections = device.sections ?? [{ id: device.id, capabilities: capabilitiesOf(device) }];
  const fields = new Map(sections.map(({ id, capabilities }) => [id, createField(capabilities)]));
  const level = el('span', { className: 'level' });
  const range = t('fixtures.channels', { first: device.address, last: lastChannel(device) });
  const elements = [...fields.values()].map(({ field }) => field);
  const tile = el('li', { title: range },
    device.sections ? el('div', { className: 'sections' }, ...elements) : elements[0],
    el('span', { className: 'name' }, device.name), level);
  const levels = new Map();

  return {
    tile,
    ids: [...fields.keys()],
    update(id, values) {
      levels.set(id, fields.get(id).update(values));
      let text = `${formatNumber(Math.max(...levels.values()) * 100)} %`;
      if (!device.sections && device.channels.includes('colorWheel')) {
        text += ` · ${t('live.colorWheel', { value: values.colorWheel })}`;
      }
      if (level.textContent !== text) level.textContent = text;
    },
  };
}

export function createStage(devices) {
  const all = devices.map(createTile);
  const tiles = new Map(all.flatMap((entry) => entry.ids.map((id) => [id, entry])));
  const element = el('ul', { className: 'stage', ariaLabel: t('live.stage') },
    ...all.map(({ tile }) => tile));
  return {
    element,
    update(frame) {
      for (const [id, ...numbers] of frame.fixtures) {
        const values = Object.fromEntries(CAPABILITIES.map((name, i) => [name, numbers[i]]));
        tiles.get(id)?.update(id, values);
      }
    },
  };
}
