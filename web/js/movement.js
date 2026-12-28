// SPDX-License-Identifier: GPL-3.0-or-later
// Computes movement shapes like lib/core/src/effects.cpp and draws a preview.
import { el } from './dom.js';

const RANDOM_POINTS = 16;
const MAX_HOLD = 0.9;
const WIDTH = 400;
const HEIGHT = 300;
const STEPS = 480; // a multiple of 4, 5 and 16, so that the path meets all corners
const RECTANGLE = [[1, 1], [-1, 1], [-1, -1], [1, -1]];
const STAR = [0, 2, 4, 1, 3].map((tip) => {
  const angle = (tip / 5 + 0.25) * 2 * Math.PI;
  return [Math.cos(angle), Math.sin(angle)];
});

const clamp = (value, low, high) => Math.min(Math.max(value, low), high);
const mix = (from, to, part) => from.map((value, i) => value + (to[i] - value) * part);

function edges(corners, phase) {
  const position = phase * corners.length;
  const index = Math.floor(position);
  return mix(corners[index], corners[(index + 1) % corners.length], position - index);
}

function randomPoint(seed, index) {
  let bits = seed * RANDOM_POINTS + index % RANDOM_POINTS + 1;
  for (let round = 0; round < 3; round += 1) bits = Math.imul(bits ^ bits >>> 15, 0x9E3779B1);
  bits ^= bits >>> 16;
  return [bits & 0xFFFF, bits >>> 16].map((part) => part / 32767.5 - 1);
}

function randomPath(seed, phase) {
  const index = Math.floor(phase * RANDOM_POINTS);
  const t = phase * RANDOM_POINTS - index;
  const [a, b, c, d] = [RANDOM_POINTS - 1, 0, 1, 2].map((step) => randomPoint(seed, index + step));
  return b.map((value, i) => clamp(value + 0.5 * t * (c[i] - a[i]
    + t * (2 * a[i] - 5 * value + 4 * c[i] - d[i] + t * (3 * (value - c[i]) + d[i] - a[i]))), -1, 1));
}

const SHAPES = {
  line: (angle) => [Math.cos(angle), 0],
  eight: (angle) => [Math.sin(angle), Math.sin(2 * angle)],
  rectangle: (angle, phase) => edges(RECTANGLE, phase),
  star: (angle, phase) => edges(STAR, phase),
  random: (angle, phase, movement) => randomPath(movement.seed, phase),
  circle: (angle) => [Math.cos(angle), Math.sin(angle)],
};

function alongPoints({ points, hold, cyclesPerSecond }, phase) {
  const position = phase * points.length;
  const index = Math.floor(position);
  const travel = 1 - Math.min(hold, MAX_HOLD);
  const start = cyclesPerSecond < 0 ? 0 : 1 - travel;
  const way = clamp((position - index - start) / travel, 0, 1);
  return mix(points[index], points[(index + 1) % points.length], way * way * (3 - 2 * way));
}

// Pan and tilt, 0..1, for a phase of 0 to just below 1.
export function samplePosition(movement, phase) {
  if (movement.shape === 'points') return alongPoints(movement, phase);
  const offset = SHAPES[movement.shape](phase * 2 * Math.PI, phase, movement);
  const [pan, tilt] = offset.map((value, i) => value * movement.radius[i]);
  const angle = movement.rotation * 2 * Math.PI;
  return [
    clamp(movement.center[0] + pan * Math.cos(angle) - tilt * Math.sin(angle), 0, 1),
    clamp(movement.center[1] + pan * Math.sin(angle) + tilt * Math.cos(angle), 0, 1),
  ];
}

function svg(name, attributes, ...children) {
  const element = document.createElementNS('http://www.w3.org/2000/svg', name);
  for (const [key, value] of Object.entries(attributes)) element.setAttribute(key, value);
  element.append(...children);
  return element;
}

// Shows the path within the whole range of pan and tilt, and a dot that moves
// along it. onPick is called with a position that someone taps.
export function createPreview(movement, label, onPick) {
  const path = svg('polygon', { class: 'path' });
  const points = svg('g', {});
  const dot = svg('circle', { r: 9, class: 'dot' });
  const picture = svg('svg', { viewBox: `0 0 ${WIDTH} ${HEIGHT}`, role: 'img', 'aria-label': label },
    svg('path', { class: 'axes', d: `M0 ${HEIGHT / 2}H${WIDTH}M${WIDTH / 2} 0V${HEIGHT}` }), path, points, dot);
  const element = el('div', { className: 'preview' }, picture);
  const place = ([pan, tilt]) => [pan * WIDTH, (1 - tilt) * HEIGHT];
  let phase = 0;

  picture.addEventListener('click', (event) => {
    if (movement.shape !== 'points') return;
    const box = picture.getBoundingClientRect();
    onPick([
      clamp((event.clientX - box.left) / box.width, 0, 1),
      clamp(1 - (event.clientY - box.top) / box.height, 0, 1),
    ]);
  });

  function showDot() {
    const [x, y] = place(samplePosition(movement, phase));
    dot.setAttribute('cx', x);
    dot.setAttribute('cy', y);
  }

  return {
    element,
    // selected is the index of the chosen point.
    draw(selected) {
      const isPoints = movement.shape === 'points';
      const corners = isPoints ? movement.points
        : Array.from({ length: STEPS }, (_, i) => samplePosition(movement, i / STEPS));
      path.setAttribute('points', corners.map((corner) => place(corner).map((n) => n.toFixed(1))).join(' '));
      points.replaceChildren(...(isPoints ? movement.points : []).map((point, i) => {
        const [x, y] = place(point);
        const text = svg('text', { x, y });
        text.textContent = i + 1;
        return svg('g', { class: i === selected ? 'point selected' : 'point' },
          svg('circle', { cx: x, cy: y, r: 15 }), text);
      }));
      picture.classList.toggle('pickable', isPoints);
      showDot();
    },
    advance(seconds, bpm) {
      const { beatsPerCycle, cyclesPerSecond } = movement;
      const beats = beatsPerCycle * (movement.shape === 'points' ? movement.points.length : 1);
      const speed = beats > 0 ? Math.sign(cyclesPerSecond) * bpm / 60 / beats : cyclesPerSecond;
      phase += seconds * speed;
      phase -= Math.floor(phase);
      if (phase >= 1) phase = 0; // rounding of a tiny negative number
      showDot();
    },
  };
}
