// SPDX-License-Identifier: GPL-3.0-or-later
// Building blocks for forms.
import { el } from './dom.js';
import { t } from './i18n.js';

export const MAX_NAME_BYTES = 32;

export function button(text, onclick, className = '') {
  return el('button', { type: 'button', className, onclick }, text);
}

export function field(label, input, hint = '') {
  return el('label', { className: 'field-row' }, el('span', {}, label), input,
    ...(hint ? [el('small', {}, hint)] : []));
}

export function checkbox(label, checked, onChange) {
  const input = el('input', { type: 'checkbox', checked });
  input.addEventListener('change', () => onChange(input.checked));
  return el('label', { className: 'check' }, input, el('span', {}, label));
}

// Options are pairs of value and text.
export function select(options, value, onChange) {
  const element = el('select', {}, ...options.map(([key, text]) => el('option', { value: key }, text)));
  element.value = value;
  element.addEventListener('change', () => onChange(element.value));
  return element;
}

// The options are in groups, each a pair of its name and its options.
export function groupedSelect(first, groups, value, onChange) {
  const element = select([first], '', onChange);
  element.append(...groups.map(([label, options]) => el('optgroup', { label },
    ...options.map(([key, text]) => el('option', { value: key }, text)))));
  element.value = value;
  return element;
}

// Calls onChange with a number, or with NaN if the input is not valid.
export function numberInput({ value, min, max, step = 1, onChange }) {
  const input = el('input', { type: 'number', min, max, step, value, inputMode: 'decimal', required: true });
  input.addEventListener('input', () => {
    onChange(input.validity.valid ? input.valueAsNumber : NaN);
  });
  return input;
}

export function nameInput(value, onChange, maxBytes = MAX_NAME_BYTES) {
  const input = el('input', { type: 'text', value, maxLength: maxBytes, required: true, autocomplete: 'off' });
  input.addEventListener('input', () => {
    const text = input.value.trim();
    const bytes = new TextEncoder().encode(text).length;
    input.setCustomValidity(bytes > maxBytes ? t('form.nameTooLong') : '');
    onChange(text);
  });
  return input;
}

export function isNameValid(name, maxBytes = MAX_NAME_BYTES) {
  return name !== '' && new TextEncoder().encode(name).length <= maxBytes;
}

// A save button that can be switched off. It keeps the keyboard focus then,
// which a disabled button would lose.
export function saveButton(onSave) {
  let enabled = false;
  const element = button(t('form.save'), () => enabled && onSave(), 'primary');
  return {
    element,
    enable(value) {
      enabled = value;
      element.ariaDisabled = String(!value);
    },
  };
}

// The bar at the top of an editor. update() enables saving.
export function editorBar({ title, back, onSave }) {
  const save = saveButton(onSave);
  const heading = el('h2', {}, title);
  return {
    element: el('div', { className: 'bar' },
      el('a', { href: back, className: 'back', ariaLabel: t('form.back') }, '‹'),
      heading, save.element),
    update({ dirty, valid }) {
      save.enable(dirty && valid);
    },
    setTitle(text) {
      heading.textContent = text;
    },
  };
}

// Asks a yes/no question. Resolves to false if the dialog is dismissed.
export function ask({ title, text, action, danger = false }) {
  return new Promise((resolve) => {
    const dialog = el('dialog', { ariaLabel: title },
      el('h2', {}, title),
      el('p', {}, text),
      el('form', { method: 'dialog', className: 'actions' },
        el('button', { value: '' }, t('form.cancel')),
        el('button', { value: 'yes', className: danger ? 'danger' : 'primary' }, action)));
    dialog.addEventListener('close', () => {
      dialog.remove();
      resolve(dialog.returnValue === 'yes');
    });
    document.body.append(dialog);
    dialog.showModal();
  });
}
