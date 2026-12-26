import { useState } from 'react';

import type { AppState, Entry, FolderMove } from '../../shared/api.ts';
import { act } from '../act.ts';
import { bridge } from '../bridge.ts';
import { Progress } from '../devices/Activity.tsx';
import type { Known } from '../devices/deviceModel.ts';
import { useDrop } from '../drop.ts';
import { day, size } from '../format.ts';
import { language, t } from '../i18n.ts';
import { Button, IconButton } from '../parts/Button.tsx';
import { Empty } from '../parts/Empty.tsx';
import { Icon } from '../parts/Icon.tsx';
import { Row } from '../parts/Row.tsx';
import { PageTitle } from '../shell/Layout.tsx';
import { allowedActions, crumbs, joinPath, shownName, sortEntries } from '../web.ts';
import { DeleteDialog, NameDialog } from './FileDialogs.tsx';
import { useVisit } from './useVisit.ts';

const WHY = ['permission', 'missing', 'exists', 'space', 'name', 'busy', 'storage', 'many'];
export const whyText = (word: string) => t(`hub.folders.why.${WHY.includes(word) ? word : 'storage'}`);

function MoveBar({ move }: { move: FolderMove }) {
  const name = shownName(move.name);
  const put = move.op === 'put';
  if (move.state === 'running') {
    const label = t(put ? 'hub.folders.sending' : 'hub.folders.getting', { name });
    return (
      <div className="moveBar" role="status">
        <div className="rowWords">
          <span className="rowTitle" dir="auto">{label}</span>
          <span className="rowText">{[`${size(move.done)} / ${size(move.total)}`, move.left > 0 && t('hub.folders.left', { count: move.left })].filter(Boolean).join(' · ')}</span>
          <Progress label={label} done={move.done} total={move.total} />
        </div>
        <Button onClick={() => void act('folderCancel')}>{t('hub.folders.cancel')}</Button>
      </div>
    );
  }
  const text = move.state === 'done' ? t(put ? 'hub.folders.sent' : 'hub.folders.got', { name })
    : move.state === 'failed' ? `${name}: ${whyText(move.why)}` : t('hub.folders.cancelled');
  return (
    <div className="moveBar" role="status">
      <Icon name={move.state === 'done' ? 'check' : 'warning'} size={18} />
      <span className="rowWords"><span className="rowTitle" dir="auto">{text}</span></span>
      {move.state === 'done' && !put && <Button onClick={() => void act('revealDownloads')}>{t('desk.showFile')}</Button>}
    </div>
  );
}

type Asking = { kind: 'mkdir' } | { kind: 'rename' | 'delete'; entries: Entry[] } | null;

export function Browse({ app, device }: { app: AppState; device: Known }) {
  const { visit, busyElsewhere, closed, transfer, browse, open, remove } = useVisit(app, device.id);
  const [home, setHome] = useState(false);
  const [chosen, setChosen] = useState<{ at: string; names: string[] }>({ at: '', names: [] });
  const [asking, setAsking] = useState<Asking>(null);

  const name = shownName(device.name);
  const share = visit?.state === 'open' && !home ? visit.shares.find((entry) => entry.id === visit.share) : undefined;
  const may = allowedActions(share?.level);
  const path = visit?.path ?? '';
  const here = share ? `${share.id}/${path}` : '';
  const entries = share && visit ? sortEntries(visit.entries, language()) : [];
  const picked = entries.filter((entry) => chosen.at === here && chosen.names.includes(entry.name));
  const put = (files: string[]) => { if (share && files.length) void act('folderPut', share.id, path, files); };
  const { over, handlers } = useDrop(may.upload, put);

  const enter = (id: string, to: string) => {
    setHome(false);
    open(id, to);
  };
  const tick = (entry: Entry, on: boolean) => {
    const names = picked.map((item) => item.name).filter((item) => item !== entry.name);
    setChosen({ at: here, names: on ? [...names, entry.name] : names });
  };

  let body;
  if (busyElsewhere) body = <Empty mood="working" title={t('hub.folders.busyOther')} />;
  else if (closed) {
    body = (
      <Empty mood="offline" title={t(visit?.why === 'unpaired' ? 'hub.folders.unpaired' : 'hub.folders.closed')}>
        <Button kind="primary" size="large" icon="refresh" onClick={browse}>{t('hub.folders.retry')}</Button>
      </Empty>
    );
  } else if (!visit || visit.state === 'opening') {
    body = <Empty mood="searching" title={t('hub.folders.connecting')} text={device.relation === 'friend' ? t('desk.allowThere', { name }) : undefined} />;
  } else if (!share) {
    body = visit.shares.length === 0 ? <Empty mood="calm" title={t('hub.folders.none')} text={t('desk.noneShared', { name })} /> : (
      <div className="pageBody">
        <div className="card">
          {visit.shares.map((entry) => (
            <Row
              key={entry.id} icon="folder" title={shownName(entry.name)} text={t(`hub.folders.level.${entry.level}`)} end={<Icon name="forward" size={18} />}
              onClick={() => enter(entry.id, '')}
            />
          ))}
        </div>
      </div>
    );
  } else {
    const steps = [{ name: shownName(share.name), path: '' }, ...crumbs(path).map((step) => ({ ...step, name: shownName(step.name) }))];
    body = (
      <>
        <div className="pathBar">
          <nav className="path" aria-label={t('hub.folders.path')}>
            <button type="button" className="pathStep" title={t('hub.folders.root')} aria-label={t('hub.folders.root')} onClick={() => setHome(true)}><Icon name="home" size={18} /></button>
            {steps.map((step, i) => (
              <span key={step.path} className="pathPart">
                <Icon name="forward" size={14} />
                <button type="button" className="pathStep" dir="auto" aria-current={i === steps.length - 1 ? 'location' : undefined} onClick={() => enter(share.id, step.path)}>{step.name}</button>
              </span>
            ))}
          </nav>
          {picked.length > 0 && <Button kind="danger" icon="trash" onClick={() => setAsking({ kind: 'delete', entries: picked })}>{t('hub.folders.deleteSelected', { count: picked.length })}</Button>}
        </div>
        {visit.note && <p className="folderNote warn" role="status">{whyText(visit.note)}</p>}
        <div className="fileList">
          {entries.length === 0 && !visit.loading && !visit.note && <Empty mood="calm" title={t('hub.folders.empty')} text={may.upload ? t('desk.dropUpload') : undefined} />}
          {entries.length > 0 && (
            <table className={visit.loading ? 'files loading' : 'files'}>
              <thead>
                <tr><th scope="col">{t('hub.folders.name')}</th><th scope="col">{t('desk.size')}</th><th scope="col">{t('desk.date')}</th><th aria-label={t('hub.chat.more')} /></tr>
              </thead>
              <tbody>
                {entries.map((entry) => {
                  const to = joinPath(path, entry.name);
                  const label = shownName(entry.name);
                  return (
                    <tr key={entry.name} className={picked.includes(entry) ? 'picked' : ''} onDoubleClick={() => { if (entry.dir) enter(share.id, to); }}>
                      <td>
                        <span className="fileName">
                          {may.delete && (
                            <label className="tickPlace"><input type="checkbox" className="tick" checked={picked.includes(entry)} aria-label={t('hub.folders.select', { name: label })} onChange={(e) => tick(entry, e.target.checked)} /></label>
                          )}
                          <Icon name={entry.dir ? 'folder' : 'file'} />
                          {entry.dir ? <button type="button" className="fileOpen" dir="auto" onClick={() => enter(share.id, to)}>{label}</button>
                            : <span className="fileLabel" dir="auto">{label}<small>{size(entry.size)}</small></span>}
                        </span>
                      </td>
                      <td className="number">{entry.dir ? '—' : size(entry.size)}</td>
                      <td className="number">{entry.mtime ? day(entry.mtime * 1000) : ''}</td>
                      <td>
                        <span className="fileActions">
                          {may.rename && <IconButton icon="edit" size={18} label={`${t('hub.folders.rename')} ${label}`} onClick={() => setAsking({ kind: 'rename', entries: [entry] })} />}
                          {may.delete && <IconButton icon="trash" size={18} label={`${t('hub.folders.delete')} ${label}`} onClick={() => setAsking({ kind: 'delete', entries: [entry] })} />}
                          {may.download && !entry.dir && <IconButton icon="download" size={18} label={`${t('hub.folders.download')} ${label}`} onClick={() => void act('folderGet', share.id, to)} />}
                        </span>
                      </td>
                    </tr>
                  );
                })}
              </tbody>
            </table>
          )}
          {visit.more && <Button className="moreFiles" onClick={() => void act('folderList', share.id, path, visit.entries.at(-1)?.name ?? '')}>{t('hub.folders.more')}</Button>}
        </div>
      </>
    );
  }

  const target = asking && asking.kind !== 'mkdir' ? asking.entries : [];
  return (
    <div className={over ? 'page dropping' : 'page'} {...handlers}>
      <PageTitle
        title={share ? shownName(share.name) : name} text={share ? `${name} · ${t(`hub.folders.level.${share.level}`)}` : t('hub.folders.root')}
        end={may.upload && (
          <>
            {may.mkdir && <IconButton icon="plus" label={t('hub.folders.mkdir')} onClick={() => setAsking({ kind: 'mkdir' })} />}
            <Button kind="primary" icon="send" onClick={() => void bridge().pickFiles().then(put)}>{t('hub.folders.upload')}</Button>
          </>
        )}
      />
      {body}
      {transfer && <MoveBar move={transfer} />}
      {over && <div className="dropOver"><Icon name="send" size={28} /><strong>{t('desk.dropUploadNow')}</strong></div>}
      {share && asking?.kind === 'mkdir' && (
        <NameDialog title={t('hub.folders.mkdir')} value="" onClose={() => setAsking(null)} onName={(next) => void act('folderMkdir', share.id, joinPath(path, next))} />
      )}
      {share && asking?.kind === 'rename' && target[0] && (
        <NameDialog
          title={t('hub.folders.rename')} value={target[0].name} onClose={() => setAsking(null)}
          onName={(next) => void act('folderRename', share.id, joinPath(path, target[0]!.name), joinPath(path, next))}
        />
      )}
      {share && asking?.kind === 'delete' && (
        <DeleteDialog
          entries={target} onClose={() => setAsking(null)}
          onDelete={() => {
            setChosen({ at: '', names: [] });
            remove(target);
          }}
        />
      )}
    </div>
  );
}
