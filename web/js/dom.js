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

// A drawing of lines in a field of 24 by 24, see the icons in index.html.
export function icon(path) {
  const create = (name) => document.createElementNS('http://www.w3.org/2000/svg', name);
  const svg = create('svg');
  svg.setAttribute('viewBox', '0 0 24 24');
  svg.setAttribute('aria-hidden', 'true');
  const line = create('path');
  line.setAttribute('d', path);
  svg.append(line);
  return svg;
}
