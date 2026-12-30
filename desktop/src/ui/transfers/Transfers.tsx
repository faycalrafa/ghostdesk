import type { AppState } from '../../shared/api.ts';
import { act } from '../act.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { IconButton } from '../parts/Button.tsx';
import { Empty } from '../parts/Empty.tsx';
import { Menu } from '../parts/Menu.tsx';
import type { MenuItem } from '../parts/Menu.tsx';
import { Card, Row } from '../parts/Row.tsx';
import { PageHead } from '../shell/Layout.tsx';
import { Progress } from '../devices/Activity.tsx';
import { shownName } from '../web.ts';
import { sortTransfers, transferActions, transferLine } from './transfersModel.ts';
import './transfers.css';

export function TransfersPage({ app }: { app: AppState }) {
  const { go } = useNav();
  const list = sortTransfers(app.hub?.services.transfers?.list ?? []);
  const names = new Map((app.hub?.devices ?? []).map((d) => [d.id, shownName(d.name)]));
  return (
    <div className="page">
      <PageHead onBack={() => go({ view: 'home' })}>
        <div className="headWords"><h1>{t('desk.transfers')}</h1></div>
        <Menu label={t('desk.transfers')} items={[{ label: t('desk.clearFinished'), icon: 'trash', onClick: () => void act('transferAction', 'clear') }]} />
      </PageHead>
      <div className="pageBody">
        {list.length === 0 ? (
          <Empty mood="calm" title={t('desk.transfersNone')} text={t('desk.transfersNoneText')} />
        ) : (
          <Card>
            {list.map((entry) => {
              const peer = names.get(entry.peer) ?? t('desk.device');
              const can = transferActions(entry);
              const more: MenuItem[] = [
                ...(can.cancel ? [{ label: t('hub.folders.cancel'), icon: 'close' as const, danger: true, onClick: () => void act('transferAction', 'cancel', entry.id) }] : []),
                ...(can.remove ? [{ label: t('desk.removeFromList'), icon: 'trash' as const, onClick: () => void act('transferAction', 'remove', entry.id) }] : []),
              ];
              const title = entry.count > 1 ? t('desk.filesAnd', { file: shownName(entry.name), count: entry.count - 1 }) : shownName(entry.name);
              return (
                <div key={entry.id} className="transferRow">
                  <Row
                    icon={entry.out ? 'send' : 'download'} title={title} text={transferLine(entry, peer)}
                    end={(
                      <>
                        {can.pause && <IconButton icon="pause" label={t('desk.pause')} onClick={() => void act('transferAction', 'pause', entry.id)} />}
                        {can.resume && <IconButton icon="play" label={t('desk.goOn')} onClick={() => void act('transferAction', 'resume', entry.id)} />}
                        {can.again && <IconButton icon="refresh" label={t('hub.folders.retry')} onClick={() => void act('transferAction', 'again', entry.id)} />}
                        {can.show && <IconButton icon="folder" label={t('desk.showFile')} onClick={() => void act('transferShow', entry.id)} />}
                        {more.length > 0 && <Menu label={`${t('hub.chat.more')}: ${title}`} items={more} />}
                      </>
                    )}
                  />
                  {['running', 'paused', 'waiting'].includes(entry.state) && entry.size > 0 && <Progress label={title} done={entry.done} total={entry.size} />}
                </div>
              );
            })}
          </Card>
        )}
      </div>
    </div>
  );
}
