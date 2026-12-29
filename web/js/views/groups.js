// SPDX-License-Identifier: GPL-3.0-or-later
// Groups of fixtures. Their list is part of the fixture view.
import { request } from '../api.js';
import { ask, button, editorBar, field, isNameValid, nameInput } from '../controls.js';
import { el } from '../dom.js';
import { sectionIds } from '../fixture-model.js';
import { t } from '../i18n.js';

export function createGroupList(app) {
  const names = new Map(app.fixtures.map((fixture) => [fixture.id, fixture.name]));
  const items = app.groups.map((group) => el('li', {},
    el('a', { href: `#/groups/${group.id}`, className: 'item' },
      el('strong', {}, group.name),
      el('span', {}, group.fixtures.map((id) => names.get(id)).join(', ') || t('groups.empty')))));
  return el('section', { className: 'stack' },
    el('div', { className: 'bar' },
      el('h2', {}, t('nav.groups')),
      el('a', { href: '#/groups/new', className: 'button primary' }, t('groups.add'))),
    items.length > 0
      ? el('ul', { className: 'list' }, ...items)
      : el('p', { className: 'empty' }, t('groups.none')));
}

export async function createGroupEditor(app, id) {
  const isNew = id === 'new';
  const loaded = isNew ? { name: '', fixtures: [] } : await request('GET', `api/groups/${id}`);
  const group = { name: loaded.name, fixtures: loaded.fixtures };
  let { revision } = loaded;
  let saved = isNew ? '' : JSON.stringify(group);
  const nameOf = (fixture) => app.fixtures.find((entry) => entry.id === fixture)?.name ?? '';

  const isDirty = () => JSON.stringify(group) !== saved;
  const changed = () => bar.update({ dirty: isDirty(), valid: isNameValid(group.name) });

  const members = el('ol', { className: 'list' });
  const others = el('div', { className: 'colors' });
  const allUsed = el('p', { className: 'muted' }, t('groups.allUsed'));
  const noMembers = el('p', { className: 'muted' }, t('groups.empty'));
  const status = el('p', { className: 'visually-hidden', role: 'status' });

  function iconButton(text, label, key, onclick) {
    const element = button(text, onclick, 'quiet');
    element.ariaLabel = element.title = label;
    element.dataset.key = key;
    return element;
  }

  function memberRow(fixture, index) {
    const name = nameOf(fixture);
    const move = (step) => () => {
      group.fixtures.splice(index, 1);
      group.fixtures.splice(index + step, 0, fixture);
      status.textContent = t('groups.moved', {
        name, place: index + step + 1, total: group.fixtures.length,
      });
      render([`${step < 0 ? 'up' : 'down'}${fixture}`, `${step < 0 ? 'down' : 'up'}${fixture}`]);
    };
    const up = iconButton('↑', t('groups.up', { name }), `up${fixture}`, move(-1));
    up.disabled = index === 0;
    const down = iconButton('↓', t('groups.down', { name }), `down${fixture}`, move(1));
    down.disabled = index === group.fixtures.length - 1;
    const remove = iconButton('×', t('groups.remove', { name }), `remove${fixture}`, () => {
      group.fixtures.splice(index, 1);
      const next = group.fixtures[Math.min(index, group.fixtures.length - 1)];
      render([`remove${next}`, `add${fixture}`]);
    });
    return el('li', { className: 'member' },
      el('span', { className: 'number' }, String(index + 1)), el('strong', {}, name), up, down, remove);
  }

  // Afterwards, the first of these controls that can be used gets the focus.
  function render(focusKeys = []) {
    const free = app.fixtures.filter((fixture) => !group.fixtures.includes(fixture.id));
    members.replaceChildren(...group.fixtures.map(memberRow));
    const wholeFixtures = app.devices.filter((device) => device.sections).flatMap((device) => {
      const ids = sectionIds(device).filter((section) => !group.fixtures.includes(section));
      if (ids.length < 2) return [];
      return [button(`+ ${t('fixtures.allSections', { name: device.name, count: ids.length })}`, () => {
        group.fixtures.push(...ids);
        render([`remove${ids[0]}`]);
      })];
    });
    others.replaceChildren(...wholeFixtures, ...free.map((fixture, i) => {
      const add = button(`+ ${fixture.name}`, () => {
        group.fixtures.push(fixture.id);
        const next = free[i + 1] ?? free[i - 1];
        render([`add${next?.id}`, `remove${fixture.id}`]);
      });
      add.dataset.key = `add${fixture.id}`;
      return add;
    }));
    noMembers.hidden = group.fixtures.length > 0;
    allUsed.hidden = free.length > 0;
    changed();
    for (const key of focusKeys) {
      const target = element.querySelector(`[data-key="${key}"]:enabled`);
      if (target) {
        target.focus();
        break;
      }
    }
  }

  async function save() {
    const result = isNew
      ? await app.save('POST', 'api/groups', group)
      : await app.save('PUT', `api/groups/${id}`, { ...group, revision });
    if (!result) return;
    revision = result.revision;
    saved = JSON.stringify(group);
    app.navigate('#/fixtures');
  }

  async function remove() {
    const yes = await ask({
      title: t('form.deleteTitle', { name: loaded.name }),
      text: t('groups.deleteText'),
      action: t('form.delete'),
      danger: true,
    });
    if (!yes || !await app.save('DELETE', `api/groups/${id}`)) return;
    saved = JSON.stringify(group);
    app.navigate('#/fixtures');
  }

  const bar = editorBar({
    title: isNew ? t('groups.new') : loaded.name, back: '#/fixtures', onSave: save,
  });
  const element = el('div', { className: 'stack' },
    bar.element,
    status,
    el('section', { className: 'panel' },
      field(t('form.name'), nameInput(group.name, (name) => { group.name = name; changed(); }))),
    el('section', { className: 'panel' },
      el('h3', {}, t('groups.members')), noMembers, members),
    el('section', { className: 'panel' },
      el('h3', {}, t('groups.others')),
      app.fixtures.length > 0 ? allUsed : el('p', { className: 'muted' }, t('fixtures.none')),
      others),
    ...(isNew ? [] : [button(t('form.delete'), remove, 'danger')]));
  render();
  return { element, isDirty };
}
