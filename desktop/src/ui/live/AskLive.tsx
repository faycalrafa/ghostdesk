// Asking to share this screen or a window, and (on X11) picking which one in the same dialog.

import { useEffect, useState } from 'react';

import type { LiveWant, ShareKind, ShareSource } from '../../shared/api.ts';
import { t } from '../i18n.ts';
import { Dialog } from '../parts/Dialog.tsx';
import { Row } from '../parts/Row.tsx';
import { Choice } from '../parts/Switch.tsx';
import { shownName } from '../web.ts';

interface AskLiveProps {
  name: string;
  want: LiveWant;
  sources: ShareSource[] | null;
  onAccept: (kind: ShareKind) => void;
  onPick: (id: string) => void;
  onCancel: () => void;
}

export function AskLive({ name, want, sources, onAccept, onPick, onCancel }: AskLiveProps) {
  const [kind, setKind] = useState<ShareKind>('screen');
  const [picked, setPicked] = useState('');
  const control = want === 'control';

  useEffect(() => {
    setPicked(sources?.[0]?.id ?? '');
  }, [sources]);

  if (sources && sources.length > 0) {
    return (
      <Dialog
        title={t('desk.shareWhich')}
        confirm={t('desk.callShareScreen')}
        ready={Boolean(picked)}
        onClose={onCancel}
        onConfirm={() => { if (picked) onPick(picked); }}
      >
        <div className="shareGrid">
          {sources.map((source) => (
            <Row
              key={source.id}
              current={source.id === picked}
              lead={<img className="shareThumb" src={source.picture} alt="" />}
              title={shownName(source.name)}
              onClick={() => setPicked(source.id)}
            />
          ))}
        </div>
      </Dialog>
    );
  }

  return (
    <Dialog
      title={t(control ? 'desk.liveWantsControl' : 'desk.liveWants', { name })}
      confirm={t(control ? 'desk.callAllowControl' : 'desk.callShareScreen')}
      onClose={onCancel}
      onConfirm={() => onAccept(control ? 'screen' : kind)}
    >
      {control ? (
        <p>{t('desk.shareWholeOnly')}</p>
      ) : (
        <Choice
          name={t('desk.shareWhich')}
          value={kind}
          onChange={setKind}
          options={[
            { value: 'screen', label: t('desk.shareWhole') },
            { value: 'window', label: t('desk.shareWindow') },
          ]}
        />
      )}
    </Dialog>
  );
}
