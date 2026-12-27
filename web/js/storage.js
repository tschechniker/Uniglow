// SPDX-License-Identifier: GPL-3.0-or-later
// Preferences of this browser. Works without storage, for example in strict
// privacy modes, but then forgets them.
export function loadPreference(name) {
  try {
    return localStorage.getItem(name);
  } catch {
    return null;
  }
}

export function savePreference(name, value) {
  try {
    localStorage.setItem(name, value);
  } catch {
    // Not saved, still active until the page is closed.
  }
}
