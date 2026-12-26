// Dropping files from the desktop on a part of the window.

import { useRef, useState } from 'react';
import type { DragEvent } from 'react';

import { bridge } from './bridge.ts';

const hasFiles = (event: DragEvent) => event.dataTransfer.types.includes('Files');

/** The handlers for the element, and whether files are held over it. `drop` gets their paths. */
export function useDrop(enabled: boolean, drop: (paths: string[]) => void) {
  const [over, setOver] = useState(false);
  const depth = useRef(0);
  const end = () => {
    depth.current = 0;
    setOver(false);
  };
  return {
    over: over && enabled,
    handlers: {
      onDragEnter(event: DragEvent) {
        if (!hasFiles(event)) return;
        event.preventDefault();
        depth.current += 1;
        setOver(true);
      },
      onDragOver(event: DragEvent) {
        if (!hasFiles(event)) return;
        event.preventDefault();
        event.dataTransfer.dropEffect = enabled ? 'copy' : 'none';
      },
      onDragLeave() {
        depth.current -= 1;
        if (depth.current <= 0) end();
      },
      onDrop(event: DragEvent) {
        if (!hasFiles(event)) return;
        event.preventDefault();
        end();
        const paths = [...event.dataTransfer.files].map((file) => bridge().pathOf(file)).filter(Boolean);
        if (enabled && paths.length) drop(paths);
      },
    },
  };
}
