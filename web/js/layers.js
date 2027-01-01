// SPDX-License-Identifier: GPL-3.0-or-later
// Which scenes control which part of which fixture.
import { ALL_CAPABILITIES, capabilitiesOf, hasLight } from './fixture-model.js';
import { t } from './i18n.js';

// Order of the layers in the state, after the fixture id.
export const PARTS = ['color', 'brightness', 'movement', 'beam'];
export const PART_CAPABILITIES = {
  color: ['red', 'green', 'blue', 'white', 'amber', 'uv', 'colorWheel', 'colorTemperature'],
  brightness: ['dimmer', 'shutter'],
  movement: ['pan', 'tilt'],
  beam: ['zoom', 'focus', 'iris', 'frost', 'gobo', 'goboRotation', 'prism', 'prismRotation'],
};
const OFF = 0; // instead of the id of a scene

// Whether fixtures with these capabilities have such a part. Everything that
// lights up has a brightness, even without a dimmer.
export function suits(part, capabilities) {
  return PART_CAPABILITIES[part].some((name) => capabilities.includes(name))
    || (part === 'brightness' && hasLight(capabilities));
}

// Many lights have nothing for the beam. Then nobody has to know about it.
export function usefulParts({ fixtures, scenes }) {
  return PARTS.filter((part) => part !== 'beam' || scenes.some(({ parts }) => parts.includes(part))
    || fixtures.some((fixture) => suits(part, capabilitiesOf(fixture))));
}

// The capabilities of all these fixtures together.
export function capabilitiesOfAll(fixtures) {
  const all = new Set(fixtures.flatMap(capabilitiesOf));
  return ALL_CAPABILITIES.filter((name) => all.has(name));
}

export function fixturesOfGroups(groups, ids) {
  return groups.filter((group) => ids.includes(group.id)).flatMap((group) => group.fixtures);
}

// Tells what the scenes do right now, for the fixtures of one group or for all.
export function createLayers({ scenes, fixtures, groups }, groupId = 0) {
  const scope = groupId ? fixturesOfGroups(groups, [groupId]) : fixtures.map(({ id }) => id);
  const able = new Map(PARTS.map((part) => [part,
    fixtures.filter(({ id }) => scope.includes(id)).filter((fixture) => suits(part, capabilitiesOf(fixture)))
      .map(({ id }) => id)]));
  // For each scene, pairs of a fixture and the index of a part.
  const uses = new Map(scenes.map((scene) => {
    const members = [...scene.fixtures, ...fixturesOfGroups(groups, scene.groups)];
    return [scene.id, scene.parts.flatMap(
      (part) => able.get(part).filter((id) => members.includes(id)).map((id) => [id, PARTS.indexOf(part)]))];
  }));
  return {
    has: (part) => able.get(part).length > 0,
    // Whether starting the scene would change anything here.
    concerns: (scene) => uses.get(scene).length > 0,
    // 'true', 'false' or 'mixed', like aria-pressed.
    sceneState({ layers }, scene) {
      const rows = new Map(layers.map(([id, ...row]) => [id, row]));
      const all = uses.get(scene);
      const count = all.filter(([id, part]) => rows.get(id)?.[part] === scene).length;
      if (count === 0) return 'false';
      return count === all.length ? 'true' : 'mixed';
    },
    // Whether no scene controls the part. The brightness has to be off then.
    isClear({ layers }, part) {
      const value = part === 'brightness' ? OFF : null;
      const rows = layers.filter(([id]) => able.get(part).includes(id));
      return rows.length > 0 && rows.every((row) => row[1 + PARTS.indexOf(part)] === value);
    },
  };
}

export function targetNames({ fixtures, groups }, scene) {
  const names = [
    ...groups.filter(({ id }) => scene.groups.includes(id)),
    ...fixtures.filter(({ id }) => scene.fixtures.includes(id)),
  ].map(({ name }) => name);
  return names.join(', ') || t('scenes.noTargets');
}
