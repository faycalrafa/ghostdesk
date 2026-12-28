import { useEffect, useRef, useState } from 'react';

import { say } from '../act.ts';
import { bridge } from '../bridge.ts';
import { t } from '../i18n.ts';
import { Dialog } from '../parts/Dialog.tsx';

const length = (text: string) => [...text].length;

/** What is still missing, or nothing. The host checks it again and knows more about weak passkeys. */
export function accountProblem(user: string, passkey: string, repeated: string): string {
  if (length(user.trim()) < 2 || length(user.trim()) > 32) return 'desk.userLength';
  if (length(passkey) < 8 || length(passkey) > 64) return 'desk.passkeyLength';
  return passkey === repeated ? '' : 'desk.passkeyRepeat';
}

/** The passkey lives in this component until it was sent, and nowhere else. */
export function AccountDialog({ user: first, changing, onClose }: { user: string; changing: boolean; onClose: () => void }) {
  const [user, setUser] = useState(first);
  const [passkey, setPasskey] = useState('');
  const [repeated, setRepeated] = useState('');
  const [error, setError] = useState('');
  const [busy, setBusy] = useState(false);
  const field = useRef<HTMLInputElement>(null);
  useEffect(() => { if (first) field.current?.focus(); }, [first]);
  const problem = accountProblem(user, passkey, repeated);
  const started = passkey !== '' && repeated !== '';

  async function save() {
    setBusy(true);
    setError('');
    try {
      await bridge().call('account', user.trim(), passkey);
      setPasskey('');
      setRepeated('');
      say(t('desk.accountSaved'));
      onClose();
    } catch (failure) {
      setError((failure as Error).message || t('hub.failed'));
      setBusy(false);
    }
  }
  const input = (value: string, set: (text: string) => void, label: string, more: object) => (
    <label className="field">
      <span className="fieldLabel">{label}</span>
      <input className="input" value={value} autoComplete="off" spellCheck={false} onChange={(event) => { set(event.target.value); setError(''); }} {...more} />
    </label>
  );
  return (
    <Dialog title={t(changing ? 'desk.accountChange' : 'desk.setUpTitle')} confirm={t(busy ? 'desk.saving' : 'hub.folders.save')} ready={!problem && !busy} onClose={onClose} onConfirm={save}>
      <p>{t(changing ? 'desk.accountChangeText' : 'desk.accountText')}</p>
      {input(user, setUser, t('desk.username'), { autoFocus: !first })}
      {!changing && <p className="fieldHint">{t('desk.reachNote')}</p>}
      {input(passkey, setPasskey, t('desk.passkey'), { type: 'password', ref: field })}
      {input(repeated, setRepeated, t('desk.passkeyAgain'), { type: 'password' })}
      <p className={error || (started && problem) ? 'fieldError' : 'fieldHint'} role="status">{error || t(problem && started ? problem : 'desk.passkeyLength')}</p>
    </Dialog>
  );
}
