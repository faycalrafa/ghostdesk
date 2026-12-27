// The other side of a call asks for this screen, or for this screen and control of it.

import type { CallWhat } from '../../shared/api.ts';
import { t } from '../i18n.ts';
import { Dialog } from '../parts/Dialog.tsx';

export function AskScreen({ name, what, onAnswer }: { name: string; what: CallWhat; onAnswer: (yes: boolean) => void }) {
  const control = what === 'control';
  return (
    <Dialog
      title={t(control ? 'desk.wantsControl' : 'desk.wantsScreen', { name })}
      confirm={t(control ? 'desk.callAllowControl' : 'desk.callShareScreen')}
      onClose={() => onAnswer(false)} onConfirm={() => onAnswer(true)}
    />
  );
}
