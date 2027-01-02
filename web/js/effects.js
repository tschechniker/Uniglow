// SPDX-License-Identifier: GPL-3.0-or-later
// New effects, and what an imported one uses for everything that it does not say.
export const ENERGY_LEVELS = ['calm', 'normal', 'strong'];

export const newGradient = (colors) => ({
  colors, cyclesPerSecond: 0.1, beatsPerColor: 4, followsTempo: true, spread: 'alternate',
});
export const newDimmer = () => ({
  shape: 'sine',
  low: 0,
  high: 1,
  hold: 0.5,
  fade: 0.2,
  pattern: 'forward',
  width: 1,
  cyclesPerSecond: 0.5,
  beatsPerCycle: 4,
  followsTempo: true,
  spread: 'same',
});
// name is the function of the beam. The gobos and the prism change in steps.
export const newBeam = (name) => ({
  function: name,
  ...({ gobo: { order: 'forward', seed: 1 }, prism: {} }[name] ?? { shape: 'sine', low: 0.2, high: 0.8 }),
  cyclesPerSecond: 0.1,
  beatsPerCycle: name === 'gobo' || name === 'prism' ? 4 : 8,
  followsTempo: true,
  spread: 'same',
});
export const newMovement = () => ({
  shape: 'circle',
  center: [0, 0],
  size: [15, 15],
  rotation: 0,
  seed: 1,
  hold: 0,
  points: [],
  cyclesPerSecond: 0.1,
  beatsPerCycle: 16,
  followsTempo: true,
  spread: 'alternate',
});
