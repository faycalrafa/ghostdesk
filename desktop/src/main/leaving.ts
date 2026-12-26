// What this window has begun and has to end when it goes away, however it goes: a closed or crashed
// window cannot do it itself. Nothing that another page began is touched.

import type { CallName } from '../shared/api.ts';

export type Ending = [name: CallName, ...values: unknown[]];

export function createLeaving() {
  const endings = new Map<string, Ending>();
  return {
    /** After the host agreed to a call. */
    note(name: string, values: unknown[], answer: unknown) {
      const [first] = values;
      if (name === 'remoteOpen') endings.set(`remote ${first}`, ['remoteClose', first]);
      else if (name === 'remoteClose') endings.delete(`remote ${first}`);
      else if (name === 'walkieTalk' && first) endings.set('talk', ['walkieTalk', false]);
      else if (name === 'walkieTalk') endings.delete('talk');
      else if (name === 'chatOpen' && first) endings.set('chat', ['chatOpen', '']);
      else if (name === 'chatOpen') endings.delete('chat');
      else if (name === 'screenShoot') {
        const channel = (answer as { channel?: string } | null)?.channel;
        if (channel) endings.set(`screen ${channel}`, ['screenDrop', channel]);
      } else if (name === 'screenDrop') endings.delete(`screen ${first}`);
    },
    /** Everything still to be ended, once. */
    take(): Ending[] {
      const all = [...endings.values()];
      endings.clear();
      return all;
    },
  };
}
