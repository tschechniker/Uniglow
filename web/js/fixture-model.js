// SPDX-License-Identifier: GPL-3.0-or-later
// What the interface knows about fixtures and DMX addresses.
import { request } from './api.js';

export const UNIVERSE = 512;
export const MAX_FUNCTIONS = 128;
export const MAX_SECTIONS = 16;
export const MAX_SWITCHES = 5;
export const MAX_SWITCH_CHANNELS = 32;
export const SHARED = 0; // instead of the number of a section
export const SHAREABLE = ['dimmer', 'shutter'];

// The order of the values in a frame after the fixture id. The preview does not show the beam.
export const CAPABILITIES = ['dimmer', 'red', 'green', 'blue', 'white', 'amber', 'uv', 'pan', 'tilt',
  'colorWheel', 'gobo', 'shutter'];
export const EMITTERS = ['red', 'green', 'blue', 'white', 'amber', 'uv'];
// Filters that take a color away. To everything but the channel, they are red, green and blue.
export const FILTERS = { cyan: 'red', magenta: 'green', yellow: 'blue' };
// Always sends the same value. A fixture may have several of these.
export const FIXED = 'fixed';

// Everything a channel can do. Fine channels add 16-bit resolution.
const withFine = (...names) => names.flatMap((name) => [name, `${name}.fine`]);
export const FUNCTION_GROUPS = {
  light: [...withFine('dimmer'), 'shutter'],
  color: [...withFine('red', 'green', 'blue', ...Object.keys(FILTERS), 'white', 'amber', 'uv'),
    'colorWheel', 'colorTemperature'],
  beam: ['gobo', 'goboRotation', 'prism', 'prismRotation', ...withFine('zoom', 'focus'), 'iris', 'frost'],
  movement: withFine('pan', 'tilt'),
  other: [FIXED],
};

// The values of each function that shapes the beam, with what most lights use: DMX values and, for
// rest, a part of the range between low and high.
export const BEAM = {
  zoom: { low: 0, high: 255, rest: 0.5 },
  focus: { low: 0, high: 255, rest: 0.5 },
  iris: { high: 0, low: 255 },
  frost: { low: 0, high: 255 },
  goboRotation: { stop: 0, low: 0, high: 255 },
  prism: { low: 0, high: 255 },
  prismRotation: { stop: 0, low: 0, high: 255 },
  colorTemperature: { low: 255, high: 0, rest: 1 },
};
export const MAX_GOBOS = 16; // with a name, per fixture
export const MAX_GOBO_BYTES = 24;
// Everything that scenes control.
export const ALL_CAPABILITIES = [...CAPABILITIES, ...Object.keys(BEAM)];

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

// How a section is called, without the name of its fixture.
export const sectionName = (sections, number) => sections[number - 1].name || String(number);

// Groups, scenes and effects treat each section like a fixture.
export function splitIntoSections(devices) {
  return devices.flatMap((device) => (device.sections ?? [null]).map((section, i) => (section ? {
    id: section.id,
    name: `${device.name} · ${sectionName(device.sections, i + 1)}`,
    channels: section.capabilities,
  } : device)));
}

export const sectionIds = (device) => device.sections?.map(({ id }) => id) ?? [device.id];

export function capabilitiesOf(fixture) {
  const names = fixture.channels.map((name) => FILTERS[name] ?? name);
  return ALL_CAPABILITIES.filter((name) => names.includes(name));
}

// The named gobos of each fixture that has some, also by the ids of its sections.
export async function loadGobos(devices) {
  const lists = new Map((await request('GET', 'api/gobos')).map(({ fixture, gobos }) => [
    fixture, gobos.map(([name, value]) => ({ name, value }))]));
  return new Map(devices.filter(({ id }) => lists.has(id)).flatMap(
    (device) => sectionIds(device).map((id) => [id, lists.get(device.id)])));
}

export function hasLight(capabilities) {
  return capabilities.some((name) => name === 'dimmer' || EMITTERS.includes(name));
}

export function lastChannel(fixture) {
  return fixture.address + fixture.footprint - 1;
}

// Most devices have ten switches. The first nine set the address in binary.
export const DIP_SWITCHES = 10;
const ADDRESS_SWITCHES = 9;

// The numbers of the switches that are on for this address. Empty if they cannot set it, as for 512.
export function addressSwitches(address) {
  if (!Number.isInteger(address) || address < 1 || address >= 2 ** ADDRESS_SWITCHES) return [];
  return Array.from({ length: ADDRESS_SWITCHES }, (_, i) => i + 1)
    .filter((number) => address & (1 << (number - 1)));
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

// The number of the section for each channel.
export function toSectionNumbers(fixture) {
  const numbers = new Array(fixture.footprint).fill(1);
  if (!fixture.sections) return numbers;
  for (const { channel, fine, section = SHARED } of fixture.channels) {
    numbers[channel - 1] = section;
    if (fine) numbers[fine - 1] = section;
  }
  return numbers;
}

export function fromFunctions({ functions, fixedValues, sections, sectionNames }) {
  const hasSections = sectionNames.length > 1;
  return functions.flatMap((name, i) => {
    if (!name || name.endsWith('.fine')) return [];
    if (name === FIXED) return [{ type: name, channel: i + 1, value: fixedValues[i] }];
    const fine = functions.findIndex(
      (other, k) => other === `${name}.fine` && sections[k] === sections[i]) + 1;
    return [{
      type: name,
      channel: i + 1,
      ...(fine > 0 && { fine }),
      ...(hasSections && sections[i] !== SHARED && { section: sections[i] }),
    }];
  });
}
