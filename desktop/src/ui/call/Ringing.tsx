// Somebody calls: the frame of a request, with a ring tone until it is answered or over.

import { useEffect, useState } from 'react';

import { act } from '../act.ts';
import { t } from '../i18n.ts';
import { Button } from '../parts/Button.tsx';
import { Avatar } from '../parts/Avatar.tsx';

const SETTLE_MS = 500; // a request that has just appeared takes no click

/** Two tones for one second, then two of silence. The system's volume decides whether it is heard. */
function useRingTone() {
  useEffect(() => {
    const audio = new AudioContext();
    const ring = () => {
      const end = audio.currentTime + 1;
      const volume = audio.createGain();
      volume.gain.value = 0.08;
      volume.connect(audio.destination);
      for (const hertz of [440, 480]) {
        const tone = audio.createOscillator();
        tone.frequency.value = hertz;
        tone.connect(volume);
        tone.start();
        tone.stop(end);
      }
    };
    ring();
    const timer = setInterval(ring, 3000);
    return () => {
      clearInterval(timer);
      void audio.close();
    };
  }, []);
}

export function Ringing({ name, person, face }: { name: string; person?: string; face?: string }) {
  const [ready, setReady] = useState(false);
  useRingTone();
  useEffect(() => {
    const timer = setTimeout(() => setReady(true), SETTLE_MS);
    return () => clearTimeout(timer);
  }, []);
  return (
    <section className="request" role="alertdialog" aria-labelledby="ringingTitle">
      <Avatar name={name} person={person} face={face} />
      <div className="requestWords">
        <h2 id="ringingTitle" dir="auto">{t('desk.calling', { name })}</h2>
      </div>
      <div className={ready ? 'requestButtons' : 'requestButtons settling'}>
        <Button aria-disabled={!ready} onClick={() => { if (ready) void act('callDecline'); }}>{t('desk.callDecline')}</Button>
        <Button kind="primary" aria-disabled={!ready} onClick={() => { if (ready) void act('callTake'); }}>{t('desk.callAnswer')}</Button>
      </div>
    </section>
  );
}
