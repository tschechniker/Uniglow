// SPDX-License-Identifier: GPL-3.0-or-later
// Export and import of the whole show, as a file or as text, and updates of the ESP32.
import { sendFirmware } from '../api.js';
import { ask, button, checkbox } from '../controls.js';
import { createDipSwitches } from '../dip-switches.js';
import { el } from '../dom.js';
import { FIXED, lastChannel } from '../fixture-model.js';
import { t } from '../i18n.js';
import { errorText, exportShow, findCollisions, importShow, MAX_FILE_BYTES, readShow } from '../show-file.js';

const MAX_PROBLEMS = 20; // visible ones
const NOTHING = { fixtures: [], groups: [], scenes: [], switches: [] };

function textField(label, properties) {
  return el('textarea', { rows: 8, spellcheck: false, autocomplete: 'off', autocapitalize: 'off', ariaLabel: label, ...properties });
}

function download(text) {
  const now = new Date();
  const date = [now.getFullYear(), now.getMonth() + 1, now.getDate()].map((part) => String(part).padStart(2, '0')).join('-');
  const url = URL.createObjectURL(new Blob([text], { type: 'application/json' }));
  const link = el('a', { href: url, download: `uniglow-show-${date}.json` });
  document.body.append(link); // some browsers need it in the page
  link.click();
  link.remove();
  setTimeout(() => URL.revokeObjectURL(url), 60000); // after slow downloads have started
}

// The modern clipboard only exists with HTTPS, which Uniglow does not have.
function copy(field) {
  field.focus();
  field.select();
  field.setSelectionRange(0, field.value.length);
  try {
    return document.execCommand('copy');
  } catch {
    return false;
  }
}

function createExport() {
  const status = el('p', { className: 'muted', role: 'status' });
  const text = textField(t('export.text'), { readOnly: true });
  const result = el('div', { className: 'stack tight', hidden: true },
    el('div', { className: 'actions' },
      button(t('export.download'), () => download(text.value), 'primary'),
      button(t('export.copy'), () => {
        status.textContent = t(copy(text) ? 'export.copied' : 'export.selected');
      })),
    text);

  async function start() {
    create.disabled = true;
    result.hidden = true;
    try {
      text.value = await exportShow((done, total) => { status.textContent = t('export.progress', { done, total }); });
      status.textContent = t('export.ready');
      result.hidden = false;
      result.querySelector('button').focus();
    } catch (error) {
      status.textContent = errorText(error);
    }
    create.disabled = false;
  }

  const create = button(t('export.create'), start);
  const element = el('section', { className: 'panel' },
    el('h3', {}, t('export.title')),
    el('p', { className: 'muted' }, t('export.hint')),
    create, status, result);
  return { element, start };
}

// The text for AI apps that cannot install the skill. It is large, so it only loads if someone wants it.
function createAiSetup() {
  const status = el('p', { className: 'muted', role: 'status' });
  const text = textField(t('ai.text'), { readOnly: true });
  const copyButton = button(t('export.copy'), () => {
    status.textContent = t(copy(text) ? 'ai.copied' : 'export.selected');
  }, 'primary');
  const result = el('div', { className: 'stack tight', hidden: true }, copyButton, text);
  // A separate step, because browsers only allow copying right after a tap.
  const show = button(t('ai.show'), async () => {
    show.disabled = true;
    try {
      text.value = (await import('../ai-setup.js')).default;
      status.textContent = '';
      show.hidden = true;
      result.hidden = false;
      copyButton.focus();
    } catch {
      status.textContent = t('ai.failed');
    }
    show.disabled = false;
  });
  return el('section', { className: 'panel' },
    el('h3', {}, t('ai.title')),
    el('p', { className: 'muted' }, t('ai.hint')),
    show, status, result);
}

// What the file contains, above all what has to fit the real lights.
function describe(show) {
  const names = (list) => show[list].map(({ name }) => name).join(', ') || t('import.nothing');
  const fixtures = show.fixtures.map((fixture) => {
    const fixed = fixture.channels.filter(({ type }) => type === FIXED);
    const dip = createDipSwitches();
    dip.update(fixture.address);
    return el('li', { className: 'card' },
      el('strong', {}, fixture.name),
      el('span', {}, t('fixtures.channels', { first: fixture.address, last: lastChannel(fixture) })),
      dip.element,
      ...(fixed.length > 0 ? [el('p', { className: 'notice' },
        t('import.fixed', { channels: fixed.map(({ channel, value }) => `${channel} = ${value}`).join(', ') }))] : []));
  });
  return [
    el('h4', {}, `${t('nav.fixtures')} (${fixtures.length})`),
    ...(fixtures.length > 0 ? [el('ul', { className: 'list' }, ...fixtures)] : [el('p', { className: 'muted' }, t('import.nothing'))]),
    ...['groups', 'scenes', 'switches'].flatMap((list) => [
      el('h4', {}, `${t(`nav.${list}`)} (${show[list].length})`), el('p', { className: 'muted' }, names(list))]),
  ];
}

function createImport(app, startExport) {
  let show = null; // checked, without problems of its own
  let replace = false;
  let withSettings = false;
  let isBusy = false;

  const status = el('p', { className: 'muted', role: 'status' });
  const problems = el('div', { className: 'warnings', role: 'alert' });
  const preview = el('div', { className: 'stack tight', hidden: true });
  const file = el('input', { type: 'file', accept: '.json,application/json', ariaLabel: t('import.file') });
  const text = textField(t('import.text'), { placeholder: t('import.text') });

  function showProblems(list) {
    const hidden = list.length - MAX_PROBLEMS;
    problems.replaceChildren(...list.slice(0, MAX_PROBLEMS).map((problem) => el('p', {}, problem)),
      ...(hidden > 0 ? [el('p', {}, t('import.more', { count: hidden }))] : []));
  }

  function setBusy(busy) {
    isBusy = busy;
    for (const control of element.querySelectorAll('button, input, textarea')) control.disabled = busy;
  }

  function forget() {
    show = null;
    preview.hidden = true;
    showProblems([]);
    status.textContent = '';
  }

  const collisions = () => findCollisions(show, replace ? NOTHING : {
    fixtures: app.devices, groups: app.groups, scenes: app.scenes, switches: app.switches,
  });

  // Whether the file fits depends on what stays.
  function update() {
    const found = collisions();
    showProblems(found);
    for (const choice of modes.children) choice.ariaPressed = String((choice.dataset.mode === 'replace') === replace);
    modeHint.textContent = t(replace ? 'import.replaceHint' : 'import.addHint');
    backup.hidden = !replace;
    start.disabled = found.length > 0;
  }

  const modes = el('div', { className: 'segments', role: 'group', ariaLabel: t('import.mode') },
    ...['add', 'replace'].map((mode) => {
      const choice = button(t(`import.${mode}`), () => {
        replace = mode === 'replace';
        update();
      });
      choice.dataset.mode = mode;
      return choice;
    }));
  const modeHint = el('small', { role: 'status' });
  const backup = button(t('import.backup'), startExport);
  const start = button(t('import.start'), run, 'primary');

  async function check() {
    forget();
    if (!text.value.trim()) return;
    setBusy(true);
    try {
      const result = await readShow(text.value, app.state.format,
        (done, total) => { status.textContent = t('import.checking', { done, total }); });
      if (result.problems.length > 0) {
        status.textContent = '';
        showProblems(result.problems);
        return;
      }
      ({ show } = result);
      status.textContent = t('import.checked');
      withSettings = false;
      preview.replaceChildren(...describe(show),
        ...(show.settings ? [checkbox(t('import.withSettings', { hz: show.settings.maxFlashHz }), false,
          (checked) => { withSettings = checked; })] : []),
        modes, modeHint, backup, start);
      preview.hidden = false;
    } catch (error) {
      status.textContent = '';
      showProblems([errorText(error)]);
    } finally {
      setBusy(false);
      if (show) update();
    }
  }

  async function run() {
    update(); // someone may have changed the current show
    if (start.disabled) return;
    if (replace && !await ask({
      title: t('import.replaceTitle'), text: t('import.replaceText'), action: t('import.replace'), danger: true,
    })) return;
    setBusy(true);
    try {
      const { error, missing } = await app.edit(() => importShow({ show, replace, withSettings },
        (done, total) => { status.textContent = t('import.progress', { done, total }); }));
      if (error) {
        forget();
        showProblems([t('import.stopped', { entry: missing[0], reason: errorText(error) }),
          t('import.missing', { names: missing.join(', ') })]);
      } else {
        text.value = file.value = '';
        forget();
        status.textContent = t('import.done');
      }
    } catch (error) {
      status.textContent = '';
      showProblems([errorText(error)]);
    } finally {
      setBusy(false);
      if (show) update();
    }
  }

  file.addEventListener('change', async () => {
    const [chosen] = file.files;
    if (!chosen) return;
    forget();
    if (chosen.size > MAX_FILE_BYTES) {
      showProblems([t('import.fileTooLarge')]);
      return;
    }
    try {
      text.value = await chosen.text();
    } catch {
      showProblems([t('import.unreadable')]);
      return;
    }
    await check();
  });
  text.addEventListener('input', forget);

  const element = el('section', { className: 'panel' },
    el('h3', {}, t('import.title')),
    el('p', { className: 'muted' }, t('import.hint')),
    file, text, button(t('import.check'), check), status, problems, preview);
  return { element, isDirty: () => isBusy || text.value !== '' };
}

// Only the ESP32 installs updates itself.
function createUpdate() {
  let isBusy = false;
  const version = el('p', {});
  const status = el('p', { className: 'muted', role: 'status' });
  const file = el('input', { type: 'file', accept: '.bin', ariaLabel: t('update.file') });
  const start = button(t('update.start'), async () => {
    const [chosen] = file.files;
    if (!chosen) {
      file.click();
      return;
    }
    if (!await ask({ title: t('update.ask'), text: t('update.askText', { name: chosen.name }), action: t('update.start') })) return;
    isBusy = file.disabled = start.disabled = true;
    try {
      await sendFirmware(chosen, (percent) => { status.textContent = t(percent < 100 ? 'update.progress' : 'update.checking', { percent }); });
      status.textContent = t('update.done');
      file.value = '';
    } catch (error) {
      status.textContent = errorText(error);
    }
    isBusy = file.disabled = start.disabled = false;
  }, 'primary');
  const element = el('section', { className: 'panel', hidden: true },
    el('h3', {}, t('update.title')), version, el('p', { className: 'muted' }, t('update.hint')), file, start, status);
  return {
    element,
    isDirty: () => isBusy,
    showState(state) {
      element.hidden = !state.updatable;
      version.textContent = t('update.version', { version: state.version });
    },
  };
}

export function createAdvancedView(app) {
  const exporting = createExport();
  const importing = createImport(app, () => {
    exporting.element.scrollIntoView();
    exporting.start();
  });
  const updating = createUpdate();
  return {
    element: el('div', { className: 'stack' },
      el('div', { className: 'bar' }, el('h2', {}, t('nav.advanced'))),
      exporting.element, importing.element, createAiSetup(), updating.element),
    isDirty: () => importing.isDirty() || updating.isDirty(),
    showState: updating.showState,
    keepsContent: true, // an export, also while a phone changes the Wi-Fi
  };
}
