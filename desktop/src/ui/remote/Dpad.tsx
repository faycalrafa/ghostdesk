import { t } from '../i18n.ts';
import { Icon } from '../parts/Icon.tsx';
import type { IconName } from '../parts/Icon.tsx';
import { ACTION, action } from '../web.ts';
import { HoldButton } from './HoldButton.tsx';
import type { Sender } from './useRemote.ts';

type Name = keyof typeof ACTION;

const RING: [Name, IconName][] = [['up', 'up'], ['right', 'forward'], ['down', 'down'], ['left', 'back']];
const NAV: [Name, IconName][] = [['back', 'undo'], ['home', 'home'], ['menu', 'menu']];
const MEDIA: [Name, IconName][] = [
  ['volumeDown', 'volumeDown'], ['mute', 'mute'], ['volumeUp', 'sound'], ['previous', 'previous'], ['playPause', 'playPause'], ['next', 'next'],
];

/** The direction ring with OK, then Back, Home and Menu, sound and playing. */
export function Dpad({ sender, disabled }: { sender: Sender; disabled: boolean }) {
  function act(name: Name) {
    const code = ACTION[name];
    if (name === 'home') { // held, it would be pressed again and again
      return { onDown: () => sender.push(action(code, true)), onUp: () => sender.push(action(code, false)) };
    }
    return { onDown: () => sender.hold(`action ${code}`, action(code, true), action(code, false)), onUp: () => sender.release(`action ${code}`) };
  }
  const key = ([name, icon]: [Name, IconName]) => (
    <HoldButton key={name} className="keyCap" label={t(`hub.remote.${name}`)} {...act(name)}><Icon name={icon} /></HoldButton>
  );
  return (
    <div className="dpad" inert={disabled}>
      <div className="ring">
        {RING.map(([name, icon]) => (
          <HoldButton key={name} className={`ringPart ring-${name}`} label={t(`hub.remote.${name}`)} {...act(name)}><Icon name={icon} size={22} /></HoldButton>
        ))}
        <HoldButton className="ringOk" label={t('hub.remote.ok')} {...act('ok')} />
      </div>
      <div className="keyLine">{NAV.map(key)}</div>
      <div className="keyLine mediaLine">{MEDIA.map(key)}</div>
    </div>
  );
}
