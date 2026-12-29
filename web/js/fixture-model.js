// SPDX-License-Identifier: GPL-3.0-or-later
// What the interface knows about fixtures and DMX addresses.

export const UNIVERSE = 512;
export const MAX_FUNCTIONS = 32;

// Order of the values in a frame, after the fixture id.
export const CAPABILITIES = ['dimmer', 'red', 'green', 'blue', 'white', 'amber', 'uv', 'pan', 'tilt',
  'colorWheel', 'gobo', 'shutter'];
export const EMITTERS = ['red', 'green', 'blue', 'white', 'amber', 'uv'];
const DISCRETE = ['colorWheel', 'gobo', 'shutter'];

// Always sends the same value. A fixture may have several of these.
export const FIXED = 'fixed';

// Everything a channel can do. Fine channels add 16-bit resolution.
export const FUNCTIONS = [...CAPABILITIES.flatMap(
  (name) => (DISCRETE.includes(name) ? [name] : [name, `${name}.fine`])), FIXED];

export const TEMPLATES = {
  dimmer: ['dimmer'],
  rgb: ['red', 'green', 'blue'],
  dimmerRgb: ['dimmer', 'red', 'green', 'blue'],
  dimmerRgbw: ['dimmer', 'red', 'green', 'blue', 'white'],
  dimmerRgbwau: ['dimmer', 'red', 'green', 'blue', 'white', 'amber', 'uv'],
  head8: ['pan', 'tilt', 'dimmer', 'shutter', 'red', 'green', 'blue', 'white'],
  head16: ['pan', 'pan.fine', 'tilt', 'tilt.fine', 'dimmer', 'shutter', 'red', 'green', 'blue', 'white'],
  spot16: ['pan', 'pan.fine', 'tilt', 'tilt.fine', 'dimmer', 'shutter', 'colorWheel', 'gobo'],
};

export function capabilitiesOf(fixture) {
  return CAPABILITIES.filter((name) => fixture.channels.includes(name));
}

export function hasLight(capabilities) {
  return capabilities.some((name) => name === 'dimmer' || EMITTERS.includes(name));
}

export function lastChannel(fixture) {
  return fixture.address + fixture.footprint - 1;
}

// Finds all fixtures that share channels with this one.
export function findOverlaps(fixtures, candidate) {
  return fixtures.filter((other) => other.id !== candidate.id
    && candidate.address <= lastChannel(other) && other.address <= lastChannel(candidate));
}

// The first address with enough free channels, or 0.
export function nextFreeAddress(fixtures, candidate) {
  for (let address = 1; address + candidate.footprint - 1 <= UNIVERSE;) {
    const [blocking] = findOverlaps(fixtures, { ...candidate, address });
    if (!blocking) return address;
    address = lastChannel(blocking) + 1;
  }
  return 0;
}

// The API lists functions with their channels, the editor needs the opposite.
export function toFunctions(fixture) {
  const functions = new Array(fixture.footprint).fill('');
  for (const { type, channel, fine } of fixture.channels) {
    functions[channel - 1] = type;
    if (fine) functions[fine - 1] = `${type}.fine`;
  }
  return functions;
}

// The values of the fixed channels, at the same place as their functions.
export function toFixedValues(fixture) {
  const values = [];
  for (const { type, channel, value } of fixture.channels) {
    if (type === FIXED) values[channel - 1] = value;
  }
  return values;
}

export function fromFunctions(functions, fixedValues) {
  return functions.flatMap((name, i) => {
    if (!name || name.endsWith('.fine')) return [];
    if (name === FIXED) return [{ type: name, channel: i + 1, value: fixedValues[i] }];
    const fine = functions.indexOf(`${name}.fine`) + 1;
    return [{ type: name, channel: i + 1, ...(fine > 0 && { fine }) }];
  });
}
