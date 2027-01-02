// SPDX-License-Identifier: GPL-3.0-or-later
// A whole show as JSON, see docs/show-format.md. Ids only count within the file:
// each import creates new ones.
import { ApiError, request } from './api.js';
import { ENERGY_LEVELS, newBeam, newDimmer, newGradient, newMovement } from './effects.js';
import { BEAM, FIXED, lastChannel, UNIVERSE } from './fixture-model.js';
import { t } from './i18n.js';

export const MAX_FILE_BYTES = 4 * 1024 * 1024; // more than the largest show
const LISTS = ['fixtures', 'groups', 'scenes', 'switches']; // each only refers to earlier ones
const LIMITS = { fixtures: 64, groups: 16, scenes: 64, switches: 5 };
const MAX_TARGETS = 64;

const isObject = (value) => typeof value === 'object' && value !== null && !Array.isArray(value);
const isId = (value) => Number.isInteger(value) && value > 0;
const arrayOf = (value) => (Array.isArray(value) ? value : []);
const without = (object, ...names) => Object.fromEntries(
  Object.entries(object).filter(([name]) => !names.includes(name)));
// The limit counts each section.
const sizeOf = (fixtures) => fixtures.reduce((sum, { sections }) => sum + (arrayOf(sections).length || 1), 0);

// How messages call an entry, also if it has no usable name.
function labelOf(list, entry, index) {
  return typeof entry.name === 'string' && entry.name
    ? t('import.entry', { list: t(`nav.${list}`), name: entry.name }) : `${t(`nav.${list}`)} ${index + 1}`;
}

export const errorText = ({ code, message, field }) => {
  const key = `error.${code}`;
  const text = t(key);
  return (text === key ? t('error.unknown', { code: code ?? message }) : text) + (field ? ` (${field})` : '');
};

// --- Export ---

// Returns the text of the file. onProgress gets the number of entries that are
// read and their total.
export async function exportShow(onProgress) {
  const revisionsNow = async () => {
    const { format, revisions } = await request('GET', 'api/state');
    return { format, revisions: JSON.stringify(revisions) };
  };
  const { format, revisions } = await revisionsNow();
  const show = {};
  for (const list of LISTS) show[list] = await request('GET', `api/${list}`);
  // These lists leave out details.
  const total = show.fixtures.length + show.scenes.length;
  let done = 0;
  for (const list of ['fixtures', 'scenes']) {
    for (const [i, { id }] of show[list].entries()) {
      show[list][i] = await request('GET', `api/${list}/${id}`);
      onProgress(++done, total);
    }
  }
  const settings = await request('GET', 'api/settings');
  // Entries from before and after an edit may not fit together.
  if ((await revisionsNow()).revisions !== revisions) throw new ApiError('changed');

  // Nothing refers to scenes and switches.
  const clean = { scenes: ['id', 'revision'], switches: ['id', 'revision'] };
  const lists = LISTS.map((list) => {
    const lines = show[list].map((entry) => JSON.stringify(without(entry, ...(clean[list] ?? ['revision']))));
    return `"${list}": [${lines.length > 0 ? `\n${lines.join(',\n')}\n` : ''}]`;
  });
  return `{\n${[`"uniglow": ${format}`, ...lists, `"settings": ${JSON.stringify(without(settings, 'revision'))}`]
    .join(',\n')}\n}\n`;
}

// --- Reading a file ---

// Browsers describe the place of a mistake in different ways, or not at all.
function placeOf(text, { message }) {
  const place = /line (\d+) column (\d+)/.exec(message);
  if (place) return t('import.place', { line: place[1], column: place[2] });
  const position = /position (\d+)/.exec(message);
  if (!position) return '';
  const lines = text.slice(0, Number(position[1])).split('\n');
  return t('import.place', { line: lines.length, column: lines.at(-1).length + 1 });
}

// Adds what a file may leave out. Everything that is wrong stays as it is, so
// that the server finds it.
const complete = {
  fixtures(fixture) {
    const result = { shutterOpen: 255, shutterClosed: 0, channels: [], ...fixture };
    if (isObject(fixture.beam)) {
      result.beam = Object.fromEntries(Object.entries(fixture.beam).map(
        ([name, values]) => [name, isObject(values) && Object.hasOwn(BEAM, name) ? { ...BEAM[name], ...values } : values]));
    }
    if (Array.isArray(fixture.sections)) {
      result.sections = fixture.sections.map((section) => (isObject(section) ? { name: '', ...section } : section));
    }
    return result;
  },
  groups: (group) => ({ fixtures: [], ...group }),
  scenes(scene) {
    // Without a shape or colors, an effect is a mistake.
    const all = (list, usual) => (Array.isArray(list)
      ? list.map((effect) => (isObject(effect) ? { ...usual(effect.function), shape: undefined, ...effect } : effect)) : list);
    const { gradients = [], dimmers = [], movements = [], beams = [], targets = [], automation = {} } = scene;
    return {
      fadeMs: 2000,
      fadeBeats: 4,
      ...scene,
      automation: isObject(automation) ? { enabled: false, energy: ENERGY_LEVELS, ...automation } : automation,
      gradients: all(gradients, newGradient),
      dimmers: all(dimmers, newDimmer),
      movements: all(movements, newMovement),
      beams: all(beams, newBeam),
      targets: Array.isArray(targets) ? targets.map((target) => (isObject(target) ? {
        base: {},
        gradient: null,
        gradientOffset: 0,
        movement: null,
        movementOffset: 0,
        dimmer: null,
        dimmerOffset: 0,
        ...target,
      } : target)) : targets,
    };
  },
  switches: (entry) => entry,
};

// Returns the show, or what is wrong with the text as a whole.
function parse(text, format) {
  let file;
  try {
    file = JSON.parse(text);
  } catch (error) {
    return { problem: [t('import.noJson'), placeOf(text, error)].filter(Boolean).join(' ') };
  }
  if (!isObject(file) || !Object.hasOwn(file, 'uniglow')) return { problem: t('import.noShow') };
  if (file.uniglow !== format) {
    return { problem: t('import.otherFormat', { found: JSON.stringify(file.uniglow), format }) };
  }
  for (const [name, value] of Object.entries(file)) {
    if (name === 'uniglow') continue;
    if (LISTS.includes(name) ? !Array.isArray(value) || !value.every(isObject) : name !== 'settings' || !isObject(value)) {
      return { problem: t('import.badPart', { name }) };
    }
  }
  const show = { settings: file.settings };
  for (const list of LISTS) show[list] = (file[list] ?? []).map(complete[list]);
  return { show };
}

// What the entries of a file can refer to.
function collectIds(show) {
  const ids = { lights: new Set(), fixtures: new Map(), groups: new Set() };
  const problems = [];
  const all = new Set();
  const add = (id, label) => {
    if (!isId(id)) problems.push(`${label}: ${t('import.badId')}`);
    else if (all.has(id)) problems.push(`${label}: ${t('import.sameId', { id })}`);
    else return Boolean(all.add(id));
    return false;
  };
  show.fixtures.forEach((fixture, i) => {
    const label = labelOf('fixtures', fixture, i);
    const isLight = arrayOf(fixture.channels).some((channel) => isObject(channel) && channel.type !== FIXED);
    if (fixture.id !== undefined && add(fixture.id, label)) {
      ids.fixtures.set(fixture.id, fixture);
      if (isLight) ids.lights.add(fixture.id);
    }
    arrayOf(fixture.sections).filter(isObject).forEach((section, k) => {
      // The fixture has the id of its first section.
      if (section.id === undefined || (k === 0 && section.id === fixture.id)) return;
      if (add(section.id, label) && isLight) ids.lights.add(section.id);
    });
  });
  all.clear();
  show.groups.forEach((group, i) => {
    if (group.id !== undefined && add(group.id, labelOf('groups', group, i))) ids.groups.add(group.id);
  });
  return { ids, problems };
}

// The server cannot check what refers to entries that do not exist yet.
function findLostReferences(show) {
  const { ids, problems } = collectIds(show);
  const check = (label, references) => {
    const seen = new Set();
    for (const { kind, id, known } of references) {
      const key = `${kind} ${id}`;
      if (!known) problems.push(`${label}: ${t(`import.unknown.${kind}`, { id: JSON.stringify(id) ?? '–' })}`);
      else if (seen.has(key)) problems.push(`${label}: ${t('import.twice', { id })}`);
      seen.add(key);
    }
  };
  show.groups.forEach((group, i) => check(labelOf('groups', group, i),
    arrayOf(group.fixtures).map((id) => ({ kind: 'fixture', id, known: ids.lights.has(id) }))));
  show.scenes.forEach((scene, i) => {
    const label = labelOf('scenes', scene, i);
    const targets = arrayOf(scene.targets).filter(isObject);
    check(label, targets.map(({ group, fixture }) => (group !== undefined
      ? { kind: 'group', id: group, known: ids.groups.has(group) }
      : { kind: 'fixture', id: fixture, known: ids.lights.has(fixture) })));
    if (targets.length > MAX_TARGETS) problems.push(`${label}: ${t('import.tooMany', { count: targets.length, max: MAX_TARGETS })}`);
  });
  show.switches.forEach((entry, i) => {
    const label = labelOf('switches', entry, i);
    const channels = arrayOf(entry.channels).filter(isObject);
    for (const { fixture, channel } of channels) {
      if (!ids.fixtures.has(fixture)) check(label, [{ kind: 'fixture', id: fixture, known: false }]);
      else if (channel > ids.fixtures.get(fixture).footprint) {
        problems.push(`${label}: ${t('import.noChannel', { channel })}`);
      }
    }
    const used = channels.map(({ fixture, channel }) => `${fixture} ${channel}`);
    if (new Set(used).size < used.length) problems.push(`${label}: ${t('import.sameChannel')}`);
  });
  return problems;
}

// Returns the show if the text can be used at all, and everything that is wrong
// with it. Changes nothing.
export async function readShow(text, format, onProgress) {
  const { show, problem } = parse(text, format);
  if (problem) return { problems: [problem] };
  // Otherwise, a wrong file could cause any number of requests.
  const tooMany = LISTS.filter((list) => show[list].length > LIMITS[list]);
  if (tooMany.length > 0) {
    return {
      problems: tooMany.map((list) => `${t(`nav.${list}`)}: ${t('import.tooMany', { count: show[list].length, max: LIMITS[list] })}`),
    };
  }
  const entries = LISTS.flatMap((list) => show[list].map(
    (entry, i) => ({ list, label: labelOf(list, entry, i), body: toBody(list, entry) })));
  if (show.settings) entries.push({ list: 'settings', label: t('import.settings'), body: show.settings });
  const problems = [];
  let done = 0;
  for (const { list, label, body } of entries) {
    try {
      await request('POST', `api/check/${list}`, body);
    } catch (error) {
      if (error.code === 'network') throw error;
      problems.push(`${label}: ${errorText(error)}`);
    }
    onProgress(++done, entries.length);
  }
  return { show, problems: [...problems, ...findLostReferences(show)] };
}

// What does not fit next to the show that stays. It is empty if all of it goes.
export function findCollisions(show, existing) {
  const problems = [];
  const placed = existing.fixtures.map((fixture) => ({ fixture, label: fixture.name }));
  show.fixtures.forEach((fixture, i) => {
    if (!isId(fixture.address) || !isId(fixture.footprint)) return; // already reported
    const label = labelOf('fixtures', fixture, i);
    if (lastChannel(fixture) > UNIVERSE) problems.push(`${label}: ${t('error.out_of_range')}`);
    for (const other of placed) {
      if (fixture.address <= lastChannel(other.fixture) && other.fixture.address <= lastChannel(fixture)) {
        problems.push(`${label}: ${t('import.overlap', { other: other.label })}`);
      }
    }
    placed.push({ fixture, label });
  });
  for (const list of LISTS) {
    const size = list === 'fixtures' ? sizeOf : (entries) => entries.length;
    const count = size(show[list]) + size(existing[list]);
    if (count > LIMITS[list]) problems.push(`${t(`nav.${list}`)}: ${t('import.tooMany', { count, max: LIMITS[list] })}`);
  }
  return problems;
}

// --- Import ---

// What the API expects for a new entry. newIds translates those of the file.
function toBody(list, entry, newIds = null) {
  const light = (id) => newIds?.lights.get(id) ?? id;
  const mapAll = (values, change) => (Array.isArray(values)
    ? values.map((value) => (isObject(value) ? change(value) : value)) : values);
  const body = without(entry, 'id', 'revision');
  if (list === 'fixtures' && body.sections) body.sections = mapAll(body.sections, (section) => without(section, 'id'));
  if (!newIds) return body;
  if (list === 'groups') body.fixtures = body.fixtures.map(light);
  if (list === 'switches') body.channels = mapAll(body.channels, (channel) => ({ ...channel, fixture: light(channel.fixture) }));
  if (list === 'scenes') {
    body.targets = mapAll(body.targets, (target) => (target.group === undefined
      ? { ...target, fixture: light(target.fixture) } : { ...target, group: newIds.groups.get(target.group) }));
  }
  return body;
}

// Creates everything in a show without problems. With replace, the current show
// is deleted first. If something fails, it stops and returns the error and what
// is missing.
export async function importShow({ show, replace, withSettings }, onProgress) {
  const newIds = { lights: new Map(), groups: new Map() };
  const steps = [];
  if (replace) {
    for (const list of [...LISTS].reverse()) {
      for (const { id, name } of await request('GET', `api/${list}`)) {
        steps.push({ label: t('import.deleting', { name }), run: () => request('DELETE', `api/${list}/${id}`) });
      }
    }
  }
  for (const list of LISTS) {
    show[list].forEach((entry, i) => steps.push({
      label: labelOf(list, entry, i),
      async run() {
        const created = await request('POST', `api/${list}`, toBody(list, entry, newIds));
        if (list === 'groups') newIds.groups.set(entry.id, created.id);
        if (list !== 'fixtures') return;
        newIds.lights.set(entry.id, created.id);
        entry.sections?.forEach((section, k) => newIds.lights.set(section.id, created.sections[k].id));
      },
    }));
  }
  if (withSettings) {
    steps.push({
      label: t('import.settings'),
      async run() {
        const { revision } = await request('GET', 'api/settings');
        await request('PUT', 'api/settings', { ...show.settings, revision });
      },
    });
  }
  for (const [i, step] of steps.entries()) {
    try {
      await step.run();
    } catch (error) {
      return { error, missing: steps.slice(i).map(({ label }) => label) };
    }
    onProgress(i + 1, steps.length);
  }
  return { missing: [] };
}
