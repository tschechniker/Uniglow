// SPDX-License-Identifier: GPL-3.0-or-later
// Shifts of several fixtures within the cycle of an effect, 0..1. A larger shift
// is further ahead, so a fixture that follows later gets a smaller one.

// The API stores five decimals.
const rounded = (value) => Math.round(value * 1e5) / 1e5;
const behind = (step, steps) => rounded((steps - step) % steps / steps);

const SPREADS = {
  same: () => 0,
  row: (i, count) => behind(i, count),
  center: (i, count) => behind(Math.floor(Math.abs(i - (count - 1) / 2)), Math.ceil(count / 2)),
  alternate: (i) => (i % 2) / 2,
  random: () => rounded(Math.random()),
};

export const SPREAD_NAMES = Object.keys(SPREADS);

// Returns one shift for each of the fixtures, in their order.
export function spread(name, count) {
  return Array.from({ length: count }, (_, i) => SPREADS[name](i, count));
}
