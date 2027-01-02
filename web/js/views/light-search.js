// SPDX-License-Identifier: GPL-3.0-or-later
// Finds a light and its mode, so that nobody has to enter the channels by hand.
//
// Each step has an address of its own below the fixture, so that the back button works:
//   search, makers, maker/<name>, light/<maker>/<model>, general
// The last step is the editor: light/<maker>/<model>/<mode>, general/<template>, copy/<fixture>, custom
import { request } from '../api.js';
import { button } from '../controls.js';
import { el, icon } from '../dom.js';
import { EMITTERS, FILTERS, TEMPLATES } from '../fixture-model.js';
import { t } from '../i18n.js';
import {
  channelCount, countMakers, hasFunction, loadLights, searchLights, toFixture,
} from '../light-library.js';
import { functionName } from './fixtures.js';

const FIRST_HITS = 20;
const BIG_MAKERS = 8;
const OWN_LIGHTS = 3;
const ICONS = {
  head: 'M5 21h14M8 21v-3h8v3M6 18V9a6 6 0 0 1 12 0v9M15 10a3 3 0 1 1-6 0 3 3 0 0 1 6 0z',
  scanner: 'M3 9h10v7H3zM13 12h3M17 7l4 9',
  spot: 'M8 4h8l2 9H6zM6 13a6 4 0 0 0 12 0M4 7v8a8 6 0 0 0 16 0V7',
  bar: 'M2 9h20v6H2zM7 12h.01M12 12h.01M17 12h.01',
  strobe: 'm13 2-8 12h6l-1 8 9-13h-7z',
  dimmer: 'M4 20V10M10 20V4M16 20v-7M21 20H3',
  effect: 'M12 3v4M12 17v4M3 12h4M17 12h4M6 6l2.500 2.500M15.500 15.500 18 18M18 6l-2.500 2.500M6 18l2.500-2.500',
};

const kindName = (kind) => t(`light.${kind}`);
const countChannels = (count) => (count === 1 ? t('light.oneChannel') : t('light.channels', { count }));

// The last list with its text, for the way back from a light. A new search starts empty.
let last = { place: '', query: '' };
export const forgetSearch = () => { last = { place: '', query: '' }; };

function address(id, ...path) {
  return ['#', 'fixtures', id, ...path.map(encodeURIComponent)].join('/');
}

const lastList = (id) => (last.place.startsWith(address(id, '')) ? last.place : address(id, 'search'));

// Lights with a single mode need no choice.
function addressOf(id, light) {
  return address(id, 'light', light.maker, light.model, ...(light.modes.length === 1 ? [0] : []));
}

function findLight(lights, maker, model) {
  const light = lights.find((other) => other.maker === maker && other.model === model);
  if (!light) throw Object.assign(new Error('unknown light'), { code: 'not_found' });
  return light;
}

// What the editor starts with at the end of the search, or null if it is not finished.
export async function loadChoice(id, [step, ...path]) {
  if (step === 'custom') return { back: address(id, 'search') };
  if (step === 'copy') {
    const { id: _, revision, name, address: start, ...profile } = await request('GET', `api/fixtures/${Number(path[0])}`);
    return { name, profile: { beam: {}, gobos: [], sections: undefined, ...profile }, back: address(id, 'search') };
  }
  if (step === 'general' && Object.hasOwn(TEMPLATES, path[0] ?? '')) {
    return {
      name: '', profile: toFixture({ tokens: TEMPLATES[path[0]], extras: {} }), back: address(id, 'general'),
    };
  }
  if (step !== 'light' || path.length < 3) return null;
  const light = findLight(await loadLights(), path[0], path[1]);
  const mode = light.modes[path[2]];
  if (!mode) throw Object.assign(new Error('unknown mode'), { code: 'not_found' });
  return {
    name: light.model,
    light,
    mode: isPlainName(mode.name) ? '' : mode.name,
    profile: toFixture(mode),
    back: light.modes.length > 1 ? address(id, 'light', light.maker, light.model) : lastList(id),
  };
}

// True for names that say no more than the number of channels, for example "8 Channel".
const isPlainName = (name) => /^(\d+[ -]*(ch|chan|channels?)?\.?( mode)?|default)$/i.test(name);

// The functions of a mode in a few words.
function describe(mode) {
  const has = (name) => hasFunction(mode, name);
  const parts = [];
  if (mode.extras.sections) parts.push(t('fixtures.sectionCount', { count: mode.extras.sections }));
  if (has('pan') || has('tilt')) parts.push(t(has('pan.fine') || has('tilt.fine') ? 'light.move16' : 'light.move8'));
  const colors = EMITTERS.filter(has);
  if (colors.length > 3 || ['red', 'green', 'blue'].every(has)) {
    const letters = { red: 'R', green: 'G', blue: 'B', white: 'W', amber: 'A' };
    parts.push(colors.map((name) => letters[name] ?? '').join('') + (has('uv') ? ' + UV' : ''));
  } else {
    parts.push(...colors.map(functionName));
  }
  if (Object.keys(FILTERS).every(has)) parts.push('CMY');
  if (has('gobo')) parts.push(t('light.gobos', { count: mode.extras.gobos.length }));
  parts.push(...['colorWheel', 'dimmer', 'zoom', 'focus', 'prism', 'iris', 'frost'].filter(has).map(functionName));
  return parts.join(', ') || t('function.shutter');
}

// Shows which part of a name was found.
function highlight(text, query) {
  const words = query.toLowerCase().split(/[^\p{L}\p{N}]+/u).filter((word) => word.length > 1);
  const result = el('strong', {});
  const lower = text.toLowerCase();
  let position = 0;
  while (position < text.length) {
    const places = words.map((word) => [lower.indexOf(word, position), word.length]).filter(([at]) => at >= 0);
    if (places.length === 0) break;
    const [start, length] = places.reduce((a, b) => (b[0] < a[0] ? b : a));
    result.append(text.slice(position, start), el('mark', {}, text.slice(start, start + length)));
    position = start + length;
  }
  result.append(text.slice(position));
  return result;
}

const section = (title, ...children) => el('section', {}, el('h3', {}, title), ...children);
const list = (items) => el('ul', { className: 'list' }, ...items.map((item) => el('li', {}, item)));
const chip = (href, text) => el('a', { href, className: 'button chip' }, text);

function lightItem(href, kind, title, subtitle, channels) {
  return el('a', { href, className: 'item light' }, icon(ICONS[kind] ?? ICONS.spot),
    title, el('span', {}, subtitle), el('small', {}, channels));
}

function createItem(id, light, query) {
  const counts = [...new Set(light.modes.map(channelCount))];
  const channels = counts.length > 3
    ? t('light.channels', { count: `${counts[0]}–${counts.at(-1)}` })
    : countChannels(counts.length === 1 ? counts[0] : counts.join(' / '));
  return lightItem(addressOf(id, light), light.kind, highlight(light.model, query),
    `${light.maker} · ${kindName(light.kind)}`, channels);
}

function createOtherWays(id) {
  return section(t('light.missing'), el('div', { className: 'colors' },
    chip(address(id, 'general'), t('light.general')),
    ...(id === 'new' ? [chip(address(id, 'custom'), t('light.custom'))] : [])));
}

// Lights of the same type often come in pairs. Equal ones appear once.
function createOwnLights(app, id) {
  const types = new Map();
  for (const device of app.devices) {
    if (String(device.id) === id || device.channels.length === 0) continue;
    const key = JSON.stringify([device.footprint, device.channels, device.sections?.length]);
    if (!types.has(key)) types.set(key, device);
  }
  const items = [...types.values()].slice(-OWN_LIGHTS).reverse().map((device) => lightItem(
    address(id, 'copy', device.id), device.channels.includes('pan') ? 'head' : device.sections ? 'bar' : 'spot',
    el('strong', {}, device.name), t('light.copy'), countChannels(device.footprint)));
  return items.length > 0 ? [section(t('light.own'), list(items))] : [];
}

function createStart(app, id, lights) {
  const makers = [...countMakers(lights)];
  const big = makers.sort((a, b) => b[1] - a[1]).slice(0, BIG_MAKERS).map(([maker]) => maker)
    .sort((a, b) => a.localeCompare(b));
  return [
    ...createOwnLights(app, id),
    ...(lights.length > 0 ? [section(t('light.makers'), el('div', { className: 'colors' },
      ...big.map((maker) => chip(address(id, 'maker', maker), maker)),
      chip(address(id, 'makers'), t('light.allMakers', { count: makers.length }))))]
      : [el('p', { className: 'notice', role: 'status' }, t('light.failed'))]),
    createOtherWays(id),
    ...(lights.length > 0 ? [el('small', {}, t('light.source', { count: lights.length }))] : []),
  ];
}

function createResults(id, pool, query, limit) {
  const { hits, isFuzzy } = searchLights(pool, query, kindName);
  if (hits.length === 0) return [el('p', {}, t('light.nothing', { query })), createOtherWays(id)];
  const text = isFuzzy ? t('light.fuzzy') : hits.length === 1 ? t('light.oneHit') : t('light.hits', { count: hits.length });
  const items = list(hits.slice(0, limit).map((light) => createItem(id, light, query)));
  if (hits.length > limit) {
    items.append(el('li', {}, button(t('light.more', { count: hits.length - limit }), () => {
      items.lastElementChild.replaceWith(...list(hits.slice(limit).map((light) => createItem(id, light, query))).children);
      items.children[limit].firstElementChild.focus();
    }, 'wide')));
  }
  return [el('p', { className: 'muted' }, text), items, createOtherWays(id)];
}

function createSearch(app, id, lights, maker) {
  const pool = maker ? lights.filter((light) => light.maker === maker) : lights;
  const place = maker ? address(id, 'maker', maker) : address(id, 'search');
  if (last.place !== place) last = { place, query: '' };
  const results = el('div', { className: 'stack' });
  const status = el('p', { className: 'visually-hidden', role: 'status' });
  const input = el('input', {
    type: 'search', value: last.query, autocomplete: 'off', autocapitalize: 'off', spellcheck: false,
    placeholder: maker ? t('light.searchIn', { maker }) : t('light.search'),
    ariaLabel: maker ? t('light.searchIn', { maker }) : t('light.search'),
  });
  const show = () => {
    const query = last.query = input.value;
    results.replaceChildren(...(query.trim() || maker
      ? createResults(id, pool, query, maker && !query.trim() ? pool.length : FIRST_HITS)
      : createStart(app, id, lights)));
    status.textContent = query.trim() ? results.firstElementChild.textContent : '';
  };
  input.addEventListener('input', show);
  input.addEventListener('keydown', (event) => {
    const first = input.value.trim() && results.querySelector('.light');
    if (!first) return;
    if (event.key === 'Enter') first.click();
    if (event.key === 'ArrowDown') {
      event.preventDefault();
      first.focus();
    }
  });
  show();
  return [...(lights.length > 0 ? [input] : []), status, results];
}

function createMakers(id, lights) {
  const makers = [...countMakers(lights)].sort(([a], [b]) => a.localeCompare(b));
  return [list(makers.map(([maker, count]) => el('a', { href: address(id, 'maker', maker), className: 'item' },
    el('strong', {}, maker), el('small', {}, String(count)))))];
}

function createModes(id, light) {
  return [
    el('p', {}, t('light.chooseMode')),
    list(light.modes.map((mode, i) => el('a', {
      href: address(id, 'light', light.maker, light.model, i), className: 'item light mode-item',
    },
    el('b', { ariaLabel: countChannels(channelCount(mode)) }, String(channelCount(mode))),
    el('strong', {}, describe(mode)), el('span', {}, isPlainName(mode.name) ? '' : mode.name)))),
    el('small', {}, t('light.modeHint')),
  ];
}

function createTemplates(id) {
  return [list(Object.entries(TEMPLATES).map(([key, functions]) => el('a', {
    href: address(id, 'general', key), className: 'item',
  }, el('strong', {}, t(`template.${key}`)), el('small', {}, countChannels(functions.length)))))];
}

export async function createLightSearch(app, id, [step = 'search', ...path]) {
  const create = {
    search: async () => [t('light.title'), createSearch(app, id, await loadLights().catch(() => []))],
    makers: async () => [t('light.makers'), createMakers(id, await loadLights())],
    maker: async () => [path[0], createSearch(app, id, await loadLights(), path[0])],
    general: () => [t('light.general'), createTemplates(id)],
    light: async () => {
      const light = findLight(await loadLights(), ...path);
      return [light.model, createModes(id, light)];
    },
  }[step];
  if (!create) throw Object.assign(new Error('unknown step'), { code: 'not_found' });
  const [title, children] = await create();
  const back = { search: id === 'new' ? '#/fixtures' : address(id), light: lastList(id) }[step] ?? address(id, 'search');
  return {
    element: el('div', { className: 'stack' },
      el('div', { className: 'bar' },
        el('a', { href: back, className: 'back', ariaLabel: t('form.back') }, '‹'),
        el('h2', { className: 'full' }, title)),
      ...children),
    keepsContent: true, // otherwise, an edit in another browser would interrupt the typing
  };
}
