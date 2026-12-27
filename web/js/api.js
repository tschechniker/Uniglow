// SPDX-License-Identifier: GPL-3.0-or-later
// Everything that talks to the server: requests and live events.

const REQUEST_TIMEOUT_MS = 5000;
const RETRY_MS = 1000;
const SILENCE_MS = 3000; // events arrive 20 times per second

export class ApiError extends Error {
  constructor(code, status = 0, field = '') {
    super(code);
    this.code = code;
    this.status = status;
    this.field = field;
  }
}

export async function request(method, path, body) {
  const options = { method, signal: AbortSignal.timeout(REQUEST_TIMEOUT_MS) };
  if (body !== undefined) {
    options.headers = { 'Content-Type': 'application/json' };
    options.body = JSON.stringify(body);
  }
  let response;
  let content;
  try {
    response = await fetch(path, options);
    content = await response.json();
  } catch {
    throw new ApiError('network');
  }
  if (!response.ok) {
    throw new ApiError(content?.error?.code ?? 'unknown', response.status, content?.error?.field);
  }
  return content;
}

// Sends changes while a control is moved: one request at a time, and always
// the latest values. Values that were replaced in the meantime are never sent.
export function createSender(send, onError) {
  let waiting = null;
  let busy = false;

  async function run() {
    busy = true;
    while (waiting) {
      const change = waiting;
      waiting = null;
      try {
        await send(change);
      } catch (error) {
        onError(error);
      }
    }
    busy = false;
  }

  return {
    push(change) {
      waiting = { ...waiting, ...change };
      if (!busy) run();
    },
    get busy() {
      return busy;
    },
  };
}

// Receives live events and reconnects on its own. Closes the connection while
// the page is hidden, because browsers only allow about six per server.
export class LiveEvents extends EventTarget {
  #source = null;
  #retry = 0;
  #watchdog = 0;

  start() {
    document.addEventListener('visibilitychange', () => this.#update());
    // Pages can return from the back/forward cache with a dead connection.
    addEventListener('pageshow', (event) => event.persisted && this.#update());
    addEventListener('pagehide', () => this.#close());
    this.#update();
  }

  #update() {
    this.#close();
    if (!document.hidden) this.#open();
  }

  #open() {
    const source = new EventSource('api/events');
    this.#source = source;
    this.#expectData();
    for (const name of ['state', 'frame']) {
      source.addEventListener(name, (event) => {
        this.#expectData();
        this.#emit(name, JSON.parse(event.data));
      });
    }
    source.addEventListener('open', () => this.#emit('connected'));
    source.addEventListener('error', () => this.#lost());
  }

  #expectData() {
    clearTimeout(this.#watchdog);
    this.#watchdog = setTimeout(() => this.#lost(), SILENCE_MS);
  }

  #lost() {
    this.#close();
    this.#emit('lost');
    this.#retry = setTimeout(() => this.#open(), RETRY_MS);
  }

  #close() {
    clearTimeout(this.#watchdog);
    clearTimeout(this.#retry);
    this.#source?.close();
    this.#source = null;
  }

  #emit(name, detail) {
    this.dispatchEvent(new CustomEvent(name, { detail }));
  }
}
