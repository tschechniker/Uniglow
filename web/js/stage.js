// SPDX-License-Identifier: GPL-3.0-or-later
// The stage preview: shows color, brightness and position of all fixtures.
import { el } from './dom.js';
import { formatNumber, t } from './i18n.js';

// Order of the values in a frame, after the fixture id.
const ORDER = ['dimmer', 'red', 'green', 'blue', 'white', 'amber', 'uv', 'pan', 'tilt', 'colorWheel',
  'gobo', 'shutter'];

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
  const emitters = capabilities.filter((name) => name in SOURCES);
  // Without colored light sources there is only a lamp, seen as white.
  if (emitters.length === 0) light.fill(1);
  for (const name of emitters) {
    SOURCES[name].forEach((part, i) => { light[i] += part * values[name] / 255; });
  }
  const peak = Math.max(...light);
  const open = capabilities.includes('shutter') && values.shutter === 0 ? 0 : 1;
  const hasDimmer = capabilities.includes('dimmer') || emitters.length > 0;
  const dimmer = hasDimmer ? values.dimmer / 255 : 1;
  return {
    color: peak > 0 ? light.map((part) => Math.round(part / peak * 255)) : [0, 0, 0],
    level: Math.min(peak, 1) * dimmer * open,
  };
}

function createTile(fixture) {
  const moves = fixture.capabilities.includes('pan') || fixture.capabilities.includes('tilt');
  const lamp = el('div', { className: 'lamp' });
  const field = el('div', { className: moves ? 'field moving' : 'field', ariaHidden: 'true' }, lamp);
  const level = el('span', { className: 'level' });
  const last = fixture.address + fixture.footprint - 1;
  const tile = el('li', { title: t('live.channels', { first: fixture.address, last }) }, field,
    el('span', { className: 'name' }, fixture.name), level);

  return {
    tile,
    update(values) {
      const { color, level: brightness } = mixLight(fixture.capabilities, values);
      lamp.style.setProperty('--light', `rgb(${color.join(' ')})`);
      // The eye sees half the light as much brighter than half.
      lamp.style.setProperty('--level', Math.sqrt(brightness).toFixed(3));
      if (moves) {
        lamp.style.left = `${values.pan / 65535 * 100}%`;
        lamp.style.top = `${100 - values.tilt / 65535 * 100}%`;
      }
      let text = `${formatNumber(brightness * 100)} %`;
      if (fixture.capabilities.includes('colorWheel')) {
        text += ` · ${t('live.colorWheel', { value: values.colorWheel })}`;
      }
      if (level.textContent !== text) level.textContent = text;
    },
  };
}

export function createStage(fixtures) {
  const tiles = new Map(fixtures.map((fixture) => [fixture.id, createTile(fixture)]));
  const element = el('ul', { className: 'stage', ariaLabel: t('live.stage') },
    ...[...tiles.values()].map(({ tile }) => tile));
  return {
    element,
    update(frame) {
      for (const [id, ...numbers] of frame.fixtures) {
        const values = Object.fromEntries(ORDER.map((name, i) => [name, numbers[i]]));
        tiles.get(id)?.update(values);
      }
    },
  };
}
