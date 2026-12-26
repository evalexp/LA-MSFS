// Thin CommBus adapter. The panel only depends on this small interface; the
// browser preview swaps in a demo bridge.

import { parsePayload } from './protocol';

export type EventHandler = (payload: unknown) => void;

export interface Bridge {
  on(event: string, handler: EventHandler): void;
  send(command: string, payload?: unknown): void;
  dispose(): void;
}

declare const Coherent: {
  call?: (name: string, ...args: unknown[]) => unknown;
  trigger?: (name: string, ...args: unknown[]) => unknown;
  isViewLoaded?: boolean;
};
declare function RegisterViewListener(name: string, callback?: () => void): CommBusView;

interface CommBusView {
  on(event: string, callback: (raw: unknown) => void): void;
  call(event: string, ...args: unknown[]): unknown;
}

export interface CommBusOptions {
  // In the toolbar page the shared sim scripts load late; this mirrors the
  // documented workaround of re-announcing the listener once it is loaded.
  forceTriggerListener?: boolean;
}

export function createCommBusBridge(opts: CommBusOptions = {}): Bridge {
  const handlers = new Map<string, EventHandler[]>();
  const subscribed = new Set<string>();
  const queue: Array<{ command: string; payload: unknown }> = [];
  let bus: CommBusView | null = null;
  let ready = false;
  let disposed = false;

  const dispatch = (event: string, raw: unknown): void => {
    const payload = parsePayload(raw);
    if (payload === null) return;
    const list = handlers.get(event);
    if (!list) return;
    for (const handler of list) {
      try {
        handler(payload);
      } catch (err) {
        console.error(`[LA-MSFS] handler failed for ${event}`, err);
      }
    }
  };

  const subscribe = (event: string): void => {
    if (!bus || subscribed.has(event)) return;
    subscribed.add(event);
    bus.on(event, (raw) => dispatch(event, raw));
  };

  const flush = (): void => {
    if (!bus) return;
    while (queue.length > 0) {
      const item = queue.shift()!;
      try {
        bus.call('COMM_BUS_WASM_CALLBACK', item.command, JSON.stringify(item.payload ?? {}));
      } catch (err) {
        console.error(`[LA-MSFS] command failed: ${item.command}`, err);
      }
    }
  };

  const onReady = (): void => {
    if (disposed) return;
    ready = true;
    for (const event of handlers.keys()) subscribe(event);
    flush();
  };

  try {
    if (typeof RegisterViewListener !== 'function') {
      throw new Error('RegisterViewListener is not available in this context');
    }
    bus = RegisterViewListener('JS_LISTENER_COMM_BUS', onReady);
    if (opts.forceTriggerListener && typeof Coherent !== 'undefined' && Coherent.isViewLoaded !== true) {
      Coherent.trigger?.('ADD_VIEW_LISTENER', 'JS_LISTENER_COMM_BUS', window.location.pathname);
    }
  } catch (err) {
    console.error('[LA-MSFS] CommBus registration failed', err);
  }

  return {
    on(event, handler) {
      if (disposed) return;
      const list = handlers.get(event);
      if (list) list.push(handler);
      else handlers.set(event, [handler]);
      if (ready) subscribe(event);
    },
    send(command, payload) {
      if (disposed) return;
      if (ready && bus) {
        try {
          bus.call('COMM_BUS_WASM_CALLBACK', command, JSON.stringify(payload ?? {}));
        } catch (err) {
          console.error(`[LA-MSFS] command failed: ${command}`, err);
        }
        return;
      }
      if (queue.length < 32) queue.push({ command, payload });
    },
    dispose() {
      disposed = true;
      queue.length = 0;
      handlers.clear();
      subscribed.clear();
    },
  };
}

export function isDemoMode(): boolean {
  try {
    if ((window as unknown as { __LA_PREVIEW__?: boolean }).__LA_PREVIEW__) return true;
    return new URLSearchParams(window.location.search).get('demo') === '1';
  } catch {
    return false;
  }
}

