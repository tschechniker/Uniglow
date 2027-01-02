// SPDX-License-Identifier: GPL-3.0-or-later
// Finds lights in the library from QLC+. library/README.md describes its format.
import { FIXED } from './fixture-model.js';

// What the types of QLC+ are called here, see the texts that start with "light.".
const KINDS = {
  'Moving Head': 'head', Scanner: 'scanner', 'Color Changer': 'spot', 'LED Bar (Beams)': 'bar',
  'LED Bar (Pixels)': 'bar', Strobe: 'strobe', Dimmer: 'dimmer', Flower: 'effect', Effect: 'effect',
};
const ALIASES = { adj: 'american dj', movinghead: 'moving head', ledbar: 'led bar' };
const MIN_FUZZY = 4; // letters, shorter words have too many neighbors

const normalize = (text) => text.toLowerCase().normalize('NFD').replace(/[\u0300-\u036f]/g, '')
  .replace(/[^a-z0-9]+/g, ' ').trim();

export const channelCount = (mode) => mode.tokens.length;
export const hasFunction = (mode, name) => mode.tokens.some((token) => token.split('@')[0] === name);

function readLight([maker, model, type, modes]) {
  const words = normalize(`${maker} ${model}`).split(' ');
  return {
    maker,
    model,
    kind: KINDS[type] ?? 'other',
    words,
    text: words.join(''),
    type: normalize(type),
    modes: modes.map(([name, tokens, extras = {}]) => ({ name, tokens: tokens.split(' '), extras })),
  };
}

let lights = null;

// Only loads the file when someone looks for a light.
export async function loadLights() {
  // The build creates this file from library/fixtures.json.
  lights ??= (await import('./lights.js')).default.map(readLight);
  return lights;
}

// True if one letter is wrong, missing, too much or swapped with the next one.
function isNear(a, b) {
  let i = 0;
  while (i < a.length && a[i] === b[i]) ++i;
  const rest = (skipA, skipB) => a.slice(i + skipA) === b.slice(i + skipB);
  return rest(1, 1) || rest(1, 0) || rest(0, 1)
    || (a[i] === b[i + 1] && a[i + 1] === b[i] && rest(2, 2));
}

// How well a word fits, or 0. kindName is the kind of light in the language of the interface.
function rate(light, word, kindName, isFuzzy) {
  if (light.words.includes(word)) return 6;
  if (light.words.some((own) => own.startsWith(word))) return 4;
  if (word.length > 1 && light.text.includes(word)) return 2;
  if (word.length > 1 && (light.type.includes(word) || kindName.includes(word))) return 1;
  return isFuzzy && word.length >= MIN_FUZZY && light.words.some(
    (own) => isNear(word, own) || isNear(word, own.slice(0, word.length))) ? 1 : 0;
}

// Returns the lights that fit all words, the best first. Forgives small mistakes if nothing fits.
export function searchLights(pool, query, nameOfKind) {
  const words = normalize(query).split(' ').flatMap((word) => (ALIASES[word] ?? word).split(' ')).filter(Boolean);
  if (words.length === 0) return { hits: query.trim() ? [] : pool, isFuzzy: false };
  const find = (isFuzzy) => pool.flatMap((light) => {
    const kindName = normalize(nameOfKind(light.kind));
    const ratings = words.map((word) => rate(light, word, kindName, isFuzzy));
    return ratings.includes(0) ? [] : [{ light, rating: ratings.reduce((sum, rating) => sum + rating) }];
  }).sort((a, b) => b.rating - a.rating).map(({ light }) => light);
  const exact = find(false);
  return exact.length > 0 ? { hits: exact, isFuzzy: false } : { hits: find(true), isFuzzy: true };
}

// The names of the manufacturers with the number of their lights.
export function countMakers(pool) {
  const makers = new Map();
  for (const { maker } of pool) makers.set(maker, (makers.get(maker) ?? 0) + 1);
  return makers;
}

// What the API would return for a fixture with this mode, without its name and address.
export function toFixture({ tokens, extras }) {
  const channels = tokens.flatMap((token, i) => {
    const [type, section] = token.split('@');
    if (type === '-' || type.endsWith('.fine')) return [];
    if (type.startsWith('=')) return [{ type: FIXED, channel: i + 1, value: Number(type.slice(1)) }];
    const fine = tokens.indexOf(section ? `${type}.fine@${section}` : `${type}.fine`) + 1;
    return [{
      type, channel: i + 1, ...(fine > 0 && { fine }), ...(section && { section: Number(section) }),
    }];
  });
  return {
    footprint: tokens.length,
    shutterOpen: 255,
    shutterClosed: 0,
    dimmerOff: 0,
    dimmerLow: 0,
    dimmerHigh: 255,
    panRange: 540,
    tiltRange: 270,
    beam: {},
    ...extras,
    gobos: (extras.gobos ?? []).map(([name, value]) => ({ name, value })),
    sections: extras.sections && Array.from({ length: extras.sections }, () => ({ name: '' })),
    channels,
  };
}
