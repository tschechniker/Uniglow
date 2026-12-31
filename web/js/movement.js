// SPDX-License-Identifier: GPL-3.0-or-later
// Computes movement shapes like lib/core/src/effects.cpp and draws a preview.
import { el } from './dom.js';

const RANDOM_POINTS = 16;
const MAX_HOLD = 0.9;
const WIDTH = 400;
const HEIGHT = 300;
const AXIS_DISTANCE = 5;
const NEAR_AXIS = 10;
const RING = 30; // degrees between two rings of the preview
const RADIANS = Math.PI / 180;
const STAR_INNER_RADIUS = 0.38196601;
const LOOPS = { circle: 0, rectangle: 45, star: 90 }; // and the angle that they start at
const STEPS = 480; // a multiple of 4, 10 and 16, so that the path meets all corners
const RECTANGLE = [[1, 1], [-1, 1], [-1, -1], [1, -1]];
const STAR = Array.from({ length: 10 }, (_, corner) => {
  const angle = (corner / 10 + 0.25) * 2 * Math.PI;
  const radius = corner % 2 === 0 ? 1 : STAR_INNER_RADIUS;
  return [radius * Math.cos(angle), radius * Math.sin(angle)];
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

// How a movement gets along with the pan axis. The core decides the same.
export function routeOf({ shape, center: [, tilt], size: [width, height] }) {
  const isLoop = shape in LOOPS;
  const least = Math.max(width, height) * 0.2;
  const wide = [Math.max(width, least), Math.max(height, least)];
  const innerRadius = Math.min(width, height) * (shape === 'star' ? STAR_INNER_RADIUS : 1);
  if (isLoop && innerRadius >= tilt + AXIS_DISTANCE) return { way: 'around', tilt, size: wide };
  if (tilt < NEAR_AXIS) {
    return {
      way: isLoop ? 'around' : 'through',
      tilt: 0,
      size: shape === 'line' ? [width, height] : wide,
    };
  }
  let reach = Math.hypot(width, height);
  if (shape === 'line') reach = width;
  if (shape === 'circle' || shape === 'star') reach = Math.max(width, height);
  const space = Math.min(tilt, 180 - tilt) - AXIS_DISTANCE;
  const scale = reach > space ? space / reach : 1;
  return { way: 'beside', tilt, size: [width * scale, height * scale], scale };
}

// Where a light points, seen along the pan axis: the distance from the center is
// the tilt in degrees, and pan 0 is at the top.
export const fromAbove = (pan, tilt) => [tilt * Math.sin(pan * RADIANS), tilt * Math.cos(pan * RADIANS)];

// Goes from the center into the direction of the offset, as far as it is long.
function directionAt(centerTilt, [sideways, outwards]) {
  const distance = Math.hypot(sideways, outwards) * RADIANS;
  const part = distance > 0 ? Math.sin(distance) / distance * RADIANS : RADIANS;
  const [y, out, ahead] = [sideways * part, outwards * part, Math.cos(distance)];
  const [sine, cosine] = [Math.sin(centerTilt * RADIANS), Math.cos(centerTilt * RADIANS)];
  const x = sine * ahead + cosine * out;
  return [Math.atan2(y, x) / RADIANS, Math.atan2(Math.hypot(x, y), cosine * ahead - sine * out) / RADIANS];
}

// For a phase of 0 to just below 1: with points, the shares of the pan and tilt
// range, 0..1. Otherwise the direction like fromAbove().
function samplePosition(movement, phase) {
  const { shape, seed, center: [centerPan] } = movement;
  if (shape === 'points') return alongPoints(movement, phase);
  const { way, tilt, size } = routeOf(movement);
  let [x, y] = SHAPES[shape](phase * 2 * Math.PI, phase, movement).map((value, i) => value * size[i]);
  if (way === 'through' && shape === 'random') {
    const [side, along] = randomPath(seed, phase);
    const angle = side * Math.PI / 2;
    const across = Math.hypot(size[1] * Math.cos(angle), size[0] * Math.sin(angle));
    const distance = across > 0 ? along * size[0] * size[1] / across : 0;
    [x, y] = [distance * Math.cos(angle), distance * Math.sin(angle)];
  }
  const angle = movement.rotation * 2 * Math.PI;
  const turned = [x * Math.cos(angle) - y * Math.sin(angle), x * Math.sin(angle) + y * Math.cos(angle)];
  const [pan, distance] = directionAt(tilt, turned);
  return fromAbove(centerPan + pan, distance);
}

// Around the pan axis, a cycle is one round forwards and one back.
function phaseInShape(movement, phase) {
  if (movement.shape === 'points' || routeOf(movement).way !== 'around') return phase;
  const progress = (1 - Math.cos(phase * 2 * Math.PI)) / 2;
  const first = movement.center[0] + 90 - movement.rotation * 360 - LOOPS[movement.shape];
  const turns = first / 360 + progress - 0.5;
  return turns - Math.floor(turns);
}

function svg(name, attributes, ...children) {
  const element = document.createElementNS('http://www.w3.org/2000/svg', name);
  for (const [key, value] of Object.entries(attributes)) element.setAttribute(key, value);
  element.append(...children);
  return element;
}

// Shows where the light goes, seen along the pan axis, or points within the
// whole range of pan and tilt, and a dot that moves along the path. onPick is
// called with a position that someone taps.
export function createPreview(movement, label, onPick) {
  const path = svg('polygon', { class: 'path' });
  const points = svg('g', {});
  const rings = svg('g', { class: 'rings' });
  const dot = svg('circle', { r: 9, class: 'dot' });
  const picture = svg('svg', { viewBox: `0 0 ${WIDTH} ${HEIGHT}`, role: 'img', 'aria-label': label },
    svg('path', { class: 'axes', d: `M0 ${HEIGHT / 2}H${WIDTH}M${WIDTH / 2} 0V${HEIGHT}` }), rings, path, points, dot);
  const element = el('div', { className: 'preview' }, picture);
  const place = ([x, y]) => (movement.shape === 'points' ? [x * WIDTH, (1 - y) * HEIGHT]
    : [WIDTH / 2 + x / edge * HEIGHT / 2, HEIGHT / 2 - y / edge * HEIGHT / 2]);
  let phase = 0;
  let edge = 2 * RING; // degrees between the center and the edge

  picture.addEventListener('click', (event) => {
    if (movement.shape !== 'points') return;
    const box = picture.getBoundingClientRect();
    onPick([
      clamp((event.clientX - box.left) / box.width, 0, 1),
      clamp(1 - (event.clientY - box.top) / box.height, 0, 1),
    ]);
  });

  function showDot() {
    const [x, y] = place(samplePosition(movement, phaseInShape(movement, phase)));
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
      const farthest = isPoints ? 0 : Math.max(...corners.map(([x, y]) => Math.hypot(x, y)));
      edge = Math.max(2, Math.ceil(farthest / RING + 0.1)) * RING;
      rings.replaceChildren(...Array.from({ length: isPoints ? 0 : edge / RING }, (_, i) => svg('circle', {
        cx: WIDTH / 2, cy: HEIGHT / 2, r: (i + 1) * RING / edge * HEIGHT / 2,
      })));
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
      const rounds = movement.shape !== 'points' && routeOf(movement).way === 'around' ? 2 : 1;
      const speed = (beats > 0 ? Math.sign(cyclesPerSecond) * bpm / 60 / beats : cyclesPerSecond) / rounds;
      phase += seconds * speed;
      phase -= Math.floor(phase);
      if (phase >= 1) phase = 0; // rounding of a tiny negative number
      showDot();
    },
  };
}
