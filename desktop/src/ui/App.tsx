import { useEffect, useRef } from 'react';

import { setGhost } from '../../../web/ghost.js';
import { bridge, useAppState } from './bridge.ts';

export function App() {
  const { connection, hub } = useAppState();
  const ghost = useRef<HTMLSpanElement>(null);
  const up = connection === 'up';
  useEffect(() => setGhost(ghost.current, up ? 'happy' : connection === 'starting' ? 'searching' : 'offline'), [connection, up]);
  return (
    <main className="start">
      <span ref={ghost} className="gdGhost" />
      {up ? <h1>{hub?.self.name}</h1> : connection !== 'starting' && (
        <>
          <h1>GhostDesk is not running</h1>
          <p>Start it to reach your devices from this computer.</p>
          <button type="button" onClick={() => void bridge().call('startHost').catch(() => {})}>Start GhostDesk</button>
        </>
      )}
    </main>
  );
}
