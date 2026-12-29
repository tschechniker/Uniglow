// SPDX-License-Identifier: GPL-3.0-or-later
// Chooses the music source: an input, what the computer plays or the simulation.
import { request } from './api.js';
import { select } from './controls.js';
import { el } from './dom.js';
import { t } from './i18n.js';

const KINDS = ['input', 'playback'];

export async function createSourceChoice(app) {
  let offer = await request('GET', 'api/audio/sources');
  let shown = ''; // an open list closes when its options change, so avoid that

  const choice = select([], '', async (id) => {
    try {
      app.showState(await request('PUT', 'api/audio/source', { id: id || null }));
    } catch (error) {
      app.showError(error); // also returns to the real source
    }
  });
  choice.ariaLabel = t('audio.source');
  const status = el('p', { className: 'muted', role: 'status' });

  function showOptions(current) {
    const sources = [...offer.sources];
    if (current && !sources.some(({ id }) => id === current.id)) {
      sources.push({ ...current, name: t('audio.notFound', { name: current.name }) });
    }
    const wanted = JSON.stringify(sources);
    if (wanted !== shown) {
      shown = wanted;
      const groups = KINDS.map((kind) => [kind, sources.filter((source) => source.kind === kind)]);
      choice.replaceChildren(
        ...groups.filter(([, members]) => members.length > 0).map(([kind, members]) =>
          el('optgroup', { label: t(`audio.${kind}`) },
            ...members.map(({ id, name }) => el('option', { value: id }, name)))),
        el('option', { value: '' }, t('audio.simulation')));
    }
    choice.value = current?.id ?? '';
  }

  function show({ source, state }) {
    showOptions(source);
    const isSimulated = state === 'simulated' && offer.service !== 'running';
    const text = t(isSimulated ? `audio.service.${offer.service}` : `audio.state.${state}`);
    if (status.textContent !== text) status.textContent = text; // announce it once
  }

  async function reload() {
    try {
      offer = await request('GET', 'api/audio/sources');
    } catch {
      return; // the next state tries again
    }
    show(app.state.audio);
  }

  return {
    element: el('div', { className: 'stack tight' },
      ...(offer.service === 'none' ? [] : [choice]), status),
    showState({ audio }) {
      show(audio);
      if (audio.sourcesRevision !== offer.revision) reload();
    },
  };
}
