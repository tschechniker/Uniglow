// SPDX-License-Identifier: GPL-3.0-or-later
import { createSender, LiveEvents, request } from './api.js';
import { ask } from './controls.js';
import { capabilitiesOf, splitIntoSections } from './fixture-model.js';
import { language, setLanguage, t } from './i18n.js';
import { savePreference } from './storage.js';
import { createSwitchBar } from './switch-bar.js';
import { createAdvancedView } from './views/advanced.js';
import { createAudioView } from './views/audio.js';
import { createDmxView } from './views/dmx.js';
import { createFixtureList, openFixture } from './views/fixtures.js';
import { createGroupEditor } from './views/groups.js';
import { createLiveView } from './views/live.js';
import { createSceneEditor, createSceneList } from './views/scenes.js';
import { createSwitchEditor } from './views/switches.js';

const MESSAGE_MS = 5000;
const page = Object.fromEntries(
  ['view', 'connection', 'lost', 'unsaved', 'fault', 'language', 'theme', 'blackout', 'navigation', 'message',
    'tools', 'controls', 'sliders']
    .map((id) => [id, document.getElementById(id)]));

// Each view returns its element and, if needed, tools for the header, controls
// for the footer, showState(), showFrame(), isDirty() and destroy(). One with
// keepsContent does not depend on the show and stays when the show changes.
const views = {
  live: createLiveView,
  scenes: (context, id) => (id ? createSceneEditor(context, id) : createSceneList(context)),
  fixtures: (context, id, ...path) => (id ? openFixture(context, id, path) : createFixtureList(context)),
  // The lists of groups and switches are part of the fixture list.
  groups: (context, id) => (id ? createGroupEditor(context, id) : createFixtureList(context)),
  switches: (context, id) => (id ? createSwitchEditor(context, id) : createFixtureList(context)),
  audio: createAudioView,
  dmx: createDmxView,
  advanced: createAdvancedView,
};

let connection = 'connecting';
let version = ''; // of the program that this page belongs to
let isFull = false; // too many browsers
let view = null;
let route = null; // the address of the visible view
let opening = 0; // counts attempts, so that only the latest one is shown
let loadedRevisions = '';
let saving = 0; // own edits in progress
let messageTimer = 0;
let layerChanges = Promise.resolve(); // one after the other, because the last one wins

// What the views may use.
const app = {
  state: null,
  scenes: [],
  devices: [], // as they are patched
  fixtures: [], // what scenes and groups can use, with an entry for each section
  groups: [],
  switches: [],
  switchBar: null,
  change: createSender((change) => request('PATCH', 'api/state', change).then(showState), showError),
  // Starts a scene or clears a part.
  changeLayers(change) {
    layerChanges = layerChanges
      .then(() => request('POST', 'api/layers', change)).then(showState).catch(showError);
  },
  showState,
  showError,
  navigate(hash) {
    if (location.hash === hash) openView();
    else location.hash = hash;
  },
  // Sends an edit. Returns the answer, or null after showing the problem.
  async save(method, path, body) {
    ++saving;
    try {
      const result = await request(method, path, body);
      showMessage(t(method === 'DELETE' ? 'form.deleted' : 'form.saved'));
      await loadShow();
      return result;
    } catch (error) {
      if (error.code === 'conflict') await resolveConflict();
      else showError(error);
      return null;
    } finally {
      --saving;
    }
  },
  // For many edits in a row. Returns the result of the function.
  async edit(run) {
    ++saving;
    try {
      const result = await run();
      await loadShow().catch(showError); // without a connection, it happens later
      return result;
    } finally {
      --saving;
    }
  },
};

const switchBar = app.switchBar = createSwitchBar(async (id, state) => {
  const result = await request('PUT', `api/switches/${id}/state`, { state });
  showState(result);
  return result;
}, showError);

// --- Messages and connection ---

function showMessage(text, isError = false) {
  page.message.textContent = text;
  page.message.classList.toggle('error', isError);
  clearTimeout(messageTimer);
  messageTimer = setTimeout(() => { page.message.textContent = ''; }, MESSAGE_MS);
}

function showError(error) {
  const key = `error.${error.code}`;
  const text = t(key);
  showMessage(text === key ? t('error.unknown', { code: error.code ?? error.message }) : text, true);
  if (app.state) showState(app.state); // controls return to the real values
}

function showConnection() {
  const online = connection === 'on';
  document.body.classList.toggle('offline', !online);
  page.connection.textContent = t(`connection.${connection === 'lost' ? 'off' : connection}`);
  page.lost.textContent = t(isFull ? 'connection.full' : 'connection.lost');
  page.lost.hidden = connection !== 'lost';
  // Nothing may look as if it still worked.
  page.view.inert = !online;
  page.navigation.inert = !online;
  page.tools.inert = !online;
  page.controls.inert = !online;
  page.blackout.disabled = !online;
  if (!online) switchBar.releaseAll();
}

// --- State and show ---

// Says that changes are lost, and why.
function showStorage() {
  if (!app.state) return;
  const { savesShow, storage } = app.state;
  page.unsaved.hidden = savesShow;
  page.unsaved.textContent = t(`storage.${storage}`);
}

// The lights do not follow the interface, so every view says it.
function showFault() {
  if (!app.state) return;
  page.fault.hidden = app.state.dmx !== 'failed';
  const text = t('dmx.fault');
  if (page.fault.textContent !== text) page.fault.textContent = text; // announce it once
}

function showState(state) {
  if (app.state && state.revision < app.state.revision) return; // an old answer
  app.state = state;
  showStorage();
  showFault();
  page.blackout.setAttribute('aria-pressed', state.blackout);
  page.blackout.textContent = t(state.blackout ? 'blackout.on' : 'blackout.off');
  view?.showState?.(state);
}

async function loadShow() {
  const [scenes, fixtures, groups, switches, state] = await Promise.all(
    ['api/scenes', 'api/fixtures', 'api/groups', 'api/switches', 'api/state'].map((path) => request('GET', path)));
  app.scenes = scenes;
  app.devices = fixtures;
  app.fixtures = splitIntoSections(fixtures).filter((fixture) => capabilitiesOf(fixture).length > 0);
  app.groups = groups;
  app.switches = switches;
  switchBar.setSwitches(switches);
  loadedRevisions = JSON.stringify(state.revisions);
  showState(state);
}

// Someone, maybe in another browser, has edited the show.
async function followEdits() {
  if (connection !== 'on' || saving > 0 || JSON.stringify(app.state.revisions) === loadedRevisions) return;
  loadedRevisions = JSON.stringify(app.state.revisions);
  await loadShow();
  await refreshView();
}

async function resolveConflict() {
  const reload = await ask({
    title: t('conflict.title'), text: t('conflict.text'), action: t('conflict.reload'),
  });
  if (!reload) return;
  await loadShow();
  await openView();
}

// --- Views ---

const isDirty = () => Boolean(view?.isDirty?.());

function parseRoute() {
  const [, name, id, ...path] = location.hash.split('/');
  if (!Object.hasOwn(views, name ?? '')) return { name: 'live', id: undefined, path: [] };
  return { name, id: id || undefined, path };
}

// Shows new data, but never at the cost of unsaved input.
async function refreshView() {
  if (isDirty() || (view?.keepsContent && route === location.hash)) return;
  await openView(true);
}

async function openView(isRefresh = false) {
  const attempt = ++opening;
  const { name, id, path } = parseRoute();
  let next;
  try {
    next = await views[name](app, id, ...path.map(decodeURIComponent));
  } catch (error) {
    if (attempt !== opening) return;
    showError(error);
    if (id) location.replace(`#/${name}`);
    return;
  }
  if (attempt !== opening || (isRefresh && isDirty())) {
    next.destroy?.();
    return;
  }
  view?.destroy?.();
  view = next;
  const isNewPlace = route !== location.hash;
  route = location.hash;
  page.view.replaceChildren(view.element);
  page.tools.replaceChildren(...(view.tools ?? []));
  page.controls.replaceChildren(...(view.controls ?? []));
  page.sliders.hidden = !view.controls;
  if (app.state) view.showState?.(app.state);
  for (const link of page.navigation.querySelectorAll('a')) {
    if (link.hash === `#/${['groups', 'switches'].includes(name) ? 'fixtures' : name}`) link.setAttribute('aria-current', 'page');
    else link.removeAttribute('aria-current');
  }
  document.title = `${t(`nav.${name}`)} · Uniglow`;
  if (isNewPlace) {
    scrollTo(0, 0);
    page.view.focus({ preventScroll: true });
  }
}

const mayDiscard = async () => !isDirty() || ask({
  title: t('discard.title'), text: t('discard.text'), action: t('discard.action'), danger: true,
});

addEventListener('hashchange', async () => {
  if (location.hash === route) return;
  const target = location.hash;
  if (isDirty()) {
    history.replaceState(null, '', route || '#/live');
    if (!await mayDiscard()) return;
    view = { ...view, isDirty: () => false };
    history.replaceState(null, '', target);
  }
  await openView();
});
addEventListener('beforeunload', (event) => {
  if (isDirty()) event.preventDefault();
});

// --- Start ---

function showTexts() {
  const isGerman = language() === 'de';
  page.language.textContent = isGerman ? 'EN' : 'DE';
  page.language.ariaLabel = page.language.title = t('language.switch');
  page.theme.ariaLabel = page.theme.title = t('theme.switch');
  page.blackout.textContent = t(app.state?.blackout ? 'blackout.on' : 'blackout.off');
  page.sliders.ariaLabel = page.sliders.title = t('live.sliders');
  page.navigation.ariaLabel = t('nav.label');
  showStorage();
  showFault();
  for (const text of page.navigation.querySelectorAll('[data-text]')) {
    text.textContent = t(text.dataset.text);
  }
  showConnection();
}

const events = new LiveEvents('api/events', ['state', 'frame']);

events.addEventListener('connected', async () => {
  app.state = null; // the program may have been restarted
  try {
    await loadShow();
  } catch {
    return; // the events report the lost connection
  }
  // After an update, the page is from the old version.
  if (version && version !== app.state.version) location.reload();
  version = app.state.version;
  connection = 'on';
  showConnection();
  await refreshView();
});
events.addEventListener('lost', ({ detail }) => {
  isFull = detail.isFull;
  connection = 'lost';
  showConnection();
});
events.addEventListener('state', ({ detail }) => {
  showState(detail);
  followEdits().catch(showError);
});
events.addEventListener('frame', ({ detail }) => view?.showFrame?.(detail));

page.blackout.addEventListener('click', () => {
  if (app.state) app.change({ blackout: !app.state.blackout });
});
// Only on narrow screens, wide ones always show the controls.
page.sliders.addEventListener('click', () => {
  const isOpen = page.controls.classList.toggle('open');
  page.sliders.ariaExpanded = String(isOpen);
});
page.language.addEventListener('click', async () => {
  if (!await mayDiscard()) return;
  setLanguage(language() === 'de' ? 'en' : 'de');
  showTexts();
  if (connection === 'on') await openView();
});
page.theme.addEventListener('click', () => {
  const root = document.documentElement;
  root.dataset.theme = root.dataset.theme === 'light' ? 'dark' : 'light';
  savePreference('theme', root.dataset.theme);
});

showTexts();
events.start();
