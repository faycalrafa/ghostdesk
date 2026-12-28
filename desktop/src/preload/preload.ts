// The bridge between the window and the main process: the functions of `Bridge` and nothing else.

import { contextBridge, ipcRenderer, webUtils } from 'electron';

import { CHANNEL } from '../shared/api.ts';
import type { AppState, Bridge, Reply } from '../shared/api.ts';

async function ask<T>(channel: string, ...values: unknown[]): Promise<T> {
  const reply = await ipcRenderer.invoke(channel, ...values) as Reply;
  if ('error' in reply) throw new Error(reply.error);
  return reply.value as T;
}

const bridge: Bridge = {
  call: (name, ...values) => ask(CHANNEL.call, name, ...values),
  onState(fn) {
    const listen = (_event: unknown, state: AppState) => fn(state);
    ipcRenderer.on(CHANNEL.state, listen);
    void ask<AppState | undefined>(CHANNEL.ready).then((state) => { if (state) fn(state); }, () => {});
    return () => { ipcRenderer.off(CHANNEL.state, listen); };
  },
  pickFiles: () => ask(CHANNEL.files),
  pickFolder: () => ask(CHANNEL.folder),
  pathOf: (file) => webUtils.getPathForFile(file),
  copy: (text) => ask(CHANNEL.copy, text),
  media: (contact, message) => ask(CHANNEL.media, contact, message),
  face: (person) => ask(CHANNEL.face, person),
  sendPhoto: (contact, bytes, info) => ask(CHANNEL.sendPhoto, contact, bytes, info),
  picture: (channel) => ask(CHANNEL.picture, channel),
  copyPicture: (bytes) => ask(CHANNEL.copyPicture, bytes),
  savePicture: (bytes, name) => ask(CHANNEL.savePicture, bytes, name),
};

contextBridge.exposeInMainWorld('ghostdesk', bridge);
