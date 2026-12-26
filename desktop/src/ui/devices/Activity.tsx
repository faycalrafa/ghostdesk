import type { AppState, HostSession, Transfer } from '../../shared/api.ts';
import { act } from '../act.ts';
import { size } from '../format.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Button, IconButton } from '../parts/Button.tsx';
import { Card, Row } from '../parts/Row.tsx';
import { shownName } from '../web.ts';
import { contactOf, outcome } from './deviceModel.ts';
import type { Known } from './deviceModel.ts';

const RECENT = 2; // transfers that ended, newest first as the host lists them

export function Progress({ label, done, total }: { label: string; done: number; total: number }) {
  return <progress className="progress" aria-label={label} value={total ? done : undefined} max={total || 1} />;
}

function Move({ move }: { move: Transfer }) {
  const file = shownName(move.file);
  const title = move.count > 1 ? t('desk.filesAnd', { file, count: move.count - 1 }) : file;
  if (move.state === 'active') {
    return (
      <div className="row moveRow">
        <span className="rowWords">
          <span className="rowTitle" dir="auto">{title}</span>
          <span className="rowText">{t(move.incoming ? 'desk.receivingOf' : 'desk.sendingOf', { done: size(move.done), total: size(move.total) })}</span>
          <Progress label={title} done={move.done} total={move.total} />
        </span>
        <span className="rowEnd"><IconButton icon="close" label={t('hub.folders.cancel')} onClick={() => void act('transferCancel', move.id)} /></span>
      </div>
    );
  }
  const waiting = move.state === 'waiting';
  return (
    <Row
      title={title} text={waiting ? t('desk.waitingAccept') : outcome('transfer', move)}
      end={waiting
        ? <Button onClick={() => void act('transferCancel', move.id)}>{t('hub.folders.cancel')}</Button>
        : move.incoming && move.state === 'done' && <Button onClick={() => void act('revealDownloads')}>{t('desk.showFile')}</Button>}
    />
  );
}

export function SessionRow({ session, title }: { session: HostSession; title: string }) {
  const up = session.connectionState === 'connected';
  const picture = up && session.width ? `${session.width}×${session.height} · ${session.fps} fps` : '';
  return (
    <Row
      icon="control" title={title} text={[t(up ? 'desk.controlsThis' : 'hub.folders.connecting'), picture].filter(Boolean).join(' · ')}
      end={<Button kind="danger" onClick={() => void act('disconnect', session.id)}>{t('desk.disconnect')}</Button>}
    />
  );
}

/** What is going on with this device: control, files, and the last message. */
export function Activity({ app: { hub, nearby, status }, device }: { app: AppState; device: Known }) {
  const { go } = useNav();
  const name = shownName(device.name);
  const sessions = (status?.sessions ?? []).filter((session) => session.deviceId === device.id);
  const controls = hub?.services.remote?.controllers.some((entry) => entry.id === device.id);
  const moves = (nearby?.transfers ?? []).filter((move) => move.peerId === device.id && !(move.incoming && move.state === 'waiting'));
  const running = moves.filter((move) => move.state === 'active' || move.state === 'waiting');
  const ended = moves.filter((move) => !running.includes(move)).slice(0, Math.max(0, RECENT - running.length));
  const asked = (nearby?.access ?? []).filter((a) => a.peerId === device.id && !a.incoming && a.state === 'waiting');
  const contact = contactOf(hub?.services.chat?.threads, device.id);
  const thread = device.relation === 'own' ? undefined : hub?.services.chat?.threads.find((entry) => entry.id === contact);
  const lines = [
    ...asked.map((a) => (
      <Row
        key={a.id} icon="control" title={t('desk.askingName', { name })} text={t('desk.askingText')}
        end={<Button onClick={() => void act('accessCancel', a.id)}>{t('hub.folders.cancel')}</Button>}
      />
    )),
    ...sessions.map((session) => <SessionRow key={session.id} session={session} title={name} />),
    ...(controls ? [(
      <Row
        key="remote" icon="remote" title={name} text={t('desk.remoteHere')}
        end={<Button kind="danger" onClick={() => void act('remoteStop', device.id)}>{t('hub.cast.stop')}</Button>}
      />
    )] : []),
    ...[...running, ...ended].map((move) => <Move key={move.id} move={move} />),
    ...(thread?.last?.text && !thread.blocked ? [(
      <Row
        key="chat" icon="chat" title={thread.last.text} text={thread.last.out ? t('desk.youWrote') : t('desk.lastMessage')}
        onClick={() => go({ tab: 'chats', chat: contact })}
      />
    )] : []),
  ];
  return lines.length ? <Card title={t('desk.now')}>{lines}</Card> : null;
}
