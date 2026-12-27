// SPDX-License-Identifier: GPL-3.0-or-later
// Runs before the first paint, so that the page does not flash in the wrong
// colors. Dark is the default, because Uniglow is often used in dark rooms.
try {
  if (localStorage.getItem('theme') === 'light') document.documentElement.dataset.theme = 'light';
} catch {
  // Storage is blocked: keep the default.
}
