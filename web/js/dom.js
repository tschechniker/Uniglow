// SPDX-License-Identifier: GPL-3.0-or-later
// Creates an element. Text is always set as text, never parsed as HTML.
//   el('button', { type: 'button', onclick: save }, 'Save')
export function el(name, properties = {}, ...children) {
  const element = document.createElement(name);
  for (const [key, value] of Object.entries(properties)) {
    if (key in element) element[key] = value;
    else element.setAttribute(key, value);
  }
  element.append(...children);
  return element;
}
