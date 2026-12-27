// SPDX-License-Identifier: GPL-3.0-or-later
import de from '../lang/de.js';
import en from '../lang/en.js';
import { loadPreference, savePreference } from './storage.js';

const languages = { de, en };

function initialLanguage() {
  const saved = loadPreference('language');
  if (Object.hasOwn(languages, saved ?? '')) return saved;
  const known = navigator.languages.map((tag) => tag.slice(0, 2)).find((tag) => tag in languages);
  return known ?? 'en';
}

let current = initialLanguage();
document.documentElement.lang = current;

export const language = () => current;

export function setLanguage(name) {
  current = name;
  document.documentElement.lang = name;
  savePreference('language', name);
}

// Returns the text for a key and fills in {placeholders}.
export function t(key, values = {}) {
  const text = languages[current][key] ?? en[key] ?? key;
  return text.replace(/\{(\w+)\}/g, (match, name) => values[name] ?? match);
}

export function formatNumber(value, digits = 0) {
  return value.toLocaleString(current, {
    minimumFractionDigits: digits,
    maximumFractionDigits: digits,
  });
}
