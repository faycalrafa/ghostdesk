import { useEffect, useRef } from 'react';

import { button, createGamepadSender, createPhysicalPad, key, mountPad, pad, padState } from '../web.ts';
import type { Sender } from './useRemote.ts';

const STANDARD_BITS: Record<number, number> = { 0: 0, 1: 1, 2: 2, 3: 3, 4: 4, 5: 5, 8: 6, 9: 7, 16: 8, 10: 9, 11: 10, 12: 11, 13: 12, 14: 13, 15: 14 };

interface Output {
  pad: (json: string, type: number) => void; key: (code: string, down: boolean) => void; mouse: (i: number, down: boolean) => void;
  preset: (name: string) => void; close: () => void;
}
interface Mounted { box: HTMLElement; pad: { setPhysical: (on: boolean) => void; back: () => boolean } | null }

// web/pad/pad.js listens to the window and has no end, so it is made once and moves with its place.
let output: Output | null = null;
let mounted: Mounted | null = null;

function place(parent: HTMLElement): Mounted {
  if (!mounted) {
    const box = document.createElement('div');
    box.className = 'padBox';
    const bar = Object.assign(document.createElement('div'), { id: 'padBar' });
    const layer = Object.assign(document.createElement('div'), { id: 'gamepadLayer' });
    box.append(bar, layer);
    mounted = { box, pad: null };
  }
  parent.append(mounted.box);
  if (mounted.pad) window.dispatchEvent(new Event('resize'));
  else {
    const [bar, layer] = mounted.box.children as unknown as [HTMLElement, HTMLElement];
    mounted.pad = mountPad({
      layer, bar, preset: 'xbox',
      bridge: {
        pad: (json: string, type: number) => output?.pad(json, type), key: (code: string, down: boolean) => output?.key(code, down),
        mouse: (i: number, down: boolean) => output?.mouse(i, down), vibrate() {}, preset: (name: string) => output?.preset(name),
        close: () => output?.close(),
      },
    });
  }
  return mounted;
}

/** What the browser knows about a controller of this computer, as gamepad-physical.js reads it. */
export function controllerState(source: Pick<Gamepad, 'buttons' | 'axes'>) {
  let buttons = 0;
  for (const [from, bit] of Object.entries(STANDARD_BITS)) if (source.buttons[Number(from)]?.pressed) buttons |= 1 << bit;
  const [lx = 0, ly = 0, rx = 0, ry = 0] = source.axes.map((value) => (Math.abs(value) < 0.08 ? 0 : value));
  return { connected: true, buttons, lx, ly, rx, ry, lt: source.buttons[6]?.value ?? 0, rt: source.buttons[7]?.value ?? 0 };
}

/** A state of the pad page (sticks -1 to 1, triggers 0 to 1) in the units of the wire. */
export function wireState(json: string) {
  const { buttons, lx, ly, rx, ry, lt, rt } = JSON.parse(json) as Record<string, number>;
  const axis = (value = 0) => Math.round(value * 32767);
  return { buttons, lx: axis(lx), ly: axis(ly), rx: axis(rx), ry: axis(ry), lt: Math.round((lt ?? 0) * 255), rt: Math.round((rt ?? 0) * 255) };
}

/** The viewer's own controller. A real controller takes its place while it is connected. */
export function Pad({ sender, onClose }: { sender: Sender; onClose: () => void }) {
  const parent = useRef<HTMLDivElement>(null);
  const close = useRef(onClose);
  close.current = onClose;
  useEffect(() => {
    const wire = createGamepadSender({ channel: { readyState: 'open', send: (bytes: Uint8Array) => sender.push(pad(bytes)) } } as never);
    let type = 0;
    let real = '';
    let frame = 0;
    const become = (next: number) => {
      if (next === type) return;
      if (type) wire.disconnect();
      type = next;
      if (type) wire.connect(type);
    };
    let chosen = 'xbox';
    const chosenType = () => ({ xbox: 1, playstation: 2 }[chosen] ?? 0); // the generic one is keys
    output = {
      pad: (json) => wire.update(wireState(json)),
      key: (code, down) => (down ? sender.hold(`key ${code}`, key(true, 0, code), key(false, 0, code)) : sender.release(`key ${code}`)),
      mouse: (i, down) => (down ? sender.hold(`click ${i}`, button(i, true), button(i, false)) : sender.release(`click ${i}`)),
      preset(name) {
        chosen = name;
        if (!real) become(chosenType());
      },
      close: () => close.current(),
    };
    const stored = localStorage.getItem('ghostdesk.gamepad.preset');
    if (stored) chosen = stored;
    const view = place(parent.current!);
    become(chosenType());

    const physical = createPhysicalPad({
      isActive: () => true, isPaused: () => !document.hasFocus(), onFirstPress() {},
      onInput: (snapshot: never) => wire.update(padState(snapshot)), onLost: () => wire.neutral(),
    });
    function poll() {
      const source = navigator.getGamepads().find((entry) => entry?.connected) ?? null;
      const id = source?.id ?? '';
      if (id !== real) {
        if (real) physical.receive({ connected: false } as never);
        real = id;
        view.pad?.setPhysical(Boolean(id));
        become(id ? (/054c|dualsense|dualshock|playstation/i.test(id) ? 2 : 1) : chosenType());
      }
      if (source) physical.receive(controllerState(source) as never);
      frame = requestAnimationFrame(poll);
    }
    poll();
    return () => {
      cancelAnimationFrame(frame);
      window.dispatchEvent(new Event('blur')); // the pad page lets everything go
      if (real) view.pad?.setPhysical(false);
      view.pad?.back();
      become(0);
      output = null;
      view.box.remove();
    };
  }, [sender]);
  return <div ref={parent} className="padPlace" />;
}
