// SPDX-License-Identifier: GPL-3.0-or-later
import { createSender, LiveEvents, request } from './api.js';
import { language, setLanguage, t } from './i18n.js';
import { savePreference } from './storage.js';
import { createLiveView } from './views/live.js';

const page = {
  body: document.body,
  view: document.getElementById('view'),
  connection: document.getElementById('connection'),
  lost: document.getElementById('lost'),
  language: document.getElementById('language'),
  theme: document.getElementById('theme'),
  blackout: document.getElementById('blackout'),
};

let connection = 'connecting';
let state = null;
let show = null; // scenes and fixtures
let view = null;

const sender = createSender(
  (change) => request('PATCH', 'api/state', change).then(showState),
  (error) => {
    showProblem(error);
    if (state) showState(state);
  },
);

function showProblem(error) {
  const known = t(`error.${error.code}`);
  page.lost.textContent = known === `error.${error.code}` ? t('error.unknown', { code: error.code }) : known;
  page.lost.hidden = false;
  clearTimeout(showProblem.timer);
  showProblem.timer = setTimeout(showConnection, 4000);
}

function showConnection() {
  const online = connection === 'on';
  clearTimeout(showProblem.timer);
  page.body.classList.toggle('offline', !online);
  page.connection.textContent = t(`connection.${connection === 'lost' ? 'off' : connection}`);
  page.lost.textContent = t('connection.lost');
  page.lost.hidden = connection !== 'lost';
  // Nothing may look as if it still worked.
  page.view.inert = !online;
  page.blackout.disabled = !online;
}

function showState(newState) {
  if (state && newState.revision < state.revision) return; // an old answer
  state = newState;
  page.blackout.setAttribute('aria-pressed', state.blackout);
  page.blackout.textContent = t(state.blackout ? 'blackout.on' : 'blackout.off');
  page.body.classList.toggle('blackout', state.blackout);
  view?.showState(state);
}

function render() {
  page.language.textContent = language() === 'de' ? 'EN' : 'DE';
  page.language.ariaLabel = page.language.title = t('language.switch');
  page.theme.ariaLabel = page.theme.title = t('theme.switch');
  page.blackout.textContent = t(state?.blackout ? 'blackout.on' : 'blackout.off');
  showConnection();
  if (!show) return;
  view = createLiveView({ ...show, change: (change) => sender.push(change) });
  page.view.replaceChildren(view.element);
  if (state) view.showState(state);
}

const events = new LiveEvents();

events.addEventListener('connected', async () => {
  state = null; // the program may have been restarted
  try {
    const [scenes, fixtures] = await Promise.all([
      request('GET', 'api/scenes'), request('GET', 'api/fixtures')]);
    show = { scenes, fixtures };
  } catch {
    return; // the events report the lost connection
  }
  connection = 'on';
  render();
});
events.addEventListener('lost', () => {
  connection = 'lost';
  showConnection();
});
events.addEventListener('state', ({ detail }) => showState(detail));
events.addEventListener('frame', ({ detail }) => view?.showFrame(detail));

page.blackout.addEventListener('click', () => {
  if (state) sender.push({ blackout: !state.blackout });
});
page.language.addEventListener('click', () => {
  setLanguage(language() === 'de' ? 'en' : 'de');
  render();
});
page.theme.addEventListener('click', () => {
  const root = document.documentElement;
  root.dataset.theme = root.dataset.theme === 'light' ? 'dark' : 'light';
  savePreference('theme', root.dataset.theme);
});

render();
events.start();
