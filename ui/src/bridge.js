const SEPARATOR = '\u001f';
const listeners = new Map();
const waiting = new Map();
let nextId = 1;

const native = window.chrome?.webview;

export class BridgeError extends Error {
  constructor(code) {
    super(code);
    this.code = code;
  }
}

export function on(name, listener) {
  listeners.set(name, [...(listeners.get(name) ?? []), listener]);
}

export function emit(name, payload) {
  for (const listener of listeners.get(name) ?? []) listener(payload);
}

if (native) {
  native.addEventListener('message', (event) => {
    const text = String(event.data);
    const first = text.indexOf(SEPARATOR);
    const second = text.indexOf(SEPARATOR, first + 1);
    const kind = text.slice(0, first);
    const name = text.slice(first + 1, second);
    const payload = text.slice(second + 1);
    if (kind === 'event') {
      emit(name, payload);
      return;
    }
    const request = waiting.get(Number(kind));
    if (!request) return;
    waiting.delete(Number(kind));
    if (name === 'ok') request.resolve(payload);
    else request.reject(new BridgeError(payload));
  });
}

export async function call(command, ...values) {
  if (!native) {
    const { respond } = await import('./preview.js');
    return respond(command, values);
  }
  return new Promise((resolve, reject) => {
    const id = nextId++;
    waiting.set(id, { resolve, reject });
    native.postMessage([id, command, ...values].join(SEPARATOR));
  });
}
