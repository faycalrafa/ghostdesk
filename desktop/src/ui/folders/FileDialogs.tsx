import { useEffect, useRef, useState } from 'react';

import type { Entry } from '../../shared/api.ts';
import { t } from '../i18n.ts';
import { Dialog } from '../parts/Dialog.tsx';
import { needsSecondTick, shownName, validName } from '../web.ts';

const SHOWN = 8; // names in the question

export function NameDialog({ title, value, onClose, onName }: { title: string; value: string; onClose: () => void; onName: (name: string) => void }) {
  const [name, setName] = useState(value);
  const field = useRef<HTMLInputElement>(null);
  useEffect(() => { // the part before the ending, which mostly stays
    const dot = value.lastIndexOf('.');
    field.current?.focus();
    field.current?.setSelectionRange(0, dot > 0 ? dot : value.length);
  }, [value]);
  return (
    <Dialog
      title={title} confirm={t('hub.folders.save')} ready={validName(name) && name !== value} onClose={onClose}
      onConfirm={() => {
        onClose();
        onName(name);
      }}
    >
      <input ref={field} className="input" value={name} aria-label={t('hub.folders.name')} autoComplete="off" onChange={(event) => setName(event.target.value)} />
    </Dialog>
  );
}

/** Everything is deleted for good, so more than one file needs a second tick. */
export function DeleteDialog({ entries, onClose, onDelete }: { entries: Entry[]; onClose: () => void; onDelete: () => void }) {
  const [sure, setSure] = useState(false);
  const second = needsSecondTick(entries);
  return (
    <Dialog
      title={t('hub.folders.deleteTitle')} confirm={t('hub.folders.delete')} danger ready={!second || sure} onClose={onClose}
      onConfirm={() => {
        onClose();
        onDelete();
      }}
    >
      <ul className="deleteNames">
        {entries.slice(0, SHOWN).map((entry) => (
          <li key={entry.name} dir="auto">{shownName(entry.name)}{entry.dir && <small> {t('hub.folders.folder')}</small>}</li>
        ))}
        {entries.length > SHOWN && <li>{t('desk.moreWaiting', { count: entries.length - SHOWN })}</li>}
      </ul>
      {second && (
        <label className="sureLine">
          <input type="checkbox" className="tick" checked={sure} onChange={(event) => setSure(event.target.checked)} />
          <span>{t('hub.folders.deleteSure')}</span>
        </label>
      )}
    </Dialog>
  );
}
