// The folders of another device: asking for them, moving in them, and deleting one thing after another.

import { useCallback, useEffect, useRef, useState } from 'react';

import type { AppState, Entry, FolderMove, Visit } from '../../shared/api.ts';
import { act } from '../act.ts';
import { joinPath } from '../web.ts';

interface Removing { share: string; path: string; names: Entry[]; since: number }

export interface VisitView {
  visit: Visit | null;
  /** A transfer with another device keeps this one waiting: the host visits one device at a time. */
  busyElsewhere: boolean;
  closed: boolean;
  transfer: FolderMove | null;
  browse: () => void;
  open: (share: string, path: string) => void;
  remove: (entries: Entry[]) => void;
}

export function useVisit(app: AppState, device: string): VisitView {
  const folder = app.hub?.services.folder;
  const visit = folder?.visit?.device === device ? folder.visit : null;
  const busyElsewhere = !visit && folder?.transfer?.state === 'running';
  const [failed, setFailed] = useState(false);
  const asked = useRef(false);
  const removing = useRef<Removing | null>(null);
  const version = app.hub?.version ?? 0;

  const browse = useCallback(() => {
    asked.current = true;
    setFailed(false);
    void act('folderBrowse', device).then((answer) => setFailed(!answer));
  }, [device]);

  // Once on entry, unless this device is open already or another one is still being served.
  useEffect(() => {
    if (asked.current || busyElsewhere) return;
    asked.current = true;
    if (!visit || visit.state === 'closed') browse();
  }, [browse, busyElsewhere, visit]);

  const step = useCallback((job: Removing) => {
    const [entry] = job.names;
    if (!entry) return;
    void act('folderDelete', job.share, joinPath(job.path, entry.name), entry.dir).then((answer) => {
      if (!answer && removing.current === job) removing.current = null;
    });
  }, []);

  // The next deletion when the one before has left the list; it stops at the first that failed.
  useEffect(() => {
    const job = removing.current;
    if (!job) return;
    if (!visit || visit.share !== job.share || visit.path !== job.path) {
      removing.current = null;
      return;
    }
    if (visit.working || visit.loading || version <= job.since) return;
    if (visit.entries.some((entry) => entry.name === job.names[0]?.name)) {
      if (visit.note) removing.current = null;
      return;
    }
    job.names.shift();
    job.since = version;
    if (job.names.length) step(job);
    else removing.current = null;
  }, [visit, version, step]);

  return {
    visit,
    busyElsewhere,
    closed: failed || visit?.state === 'closed',
    transfer: visit ? folder?.transfer ?? null : null,
    browse,
    open: (share, path) => void act('folderList', share, path),
    remove(entries) {
      if (!visit) return;
      removing.current = { share: visit.share, path: visit.path, names: [...entries], since: version };
      step(removing.current);
    },
  };
}
