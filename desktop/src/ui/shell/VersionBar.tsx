import type { AppState } from '../../shared/api.ts';
import { act } from '../act.ts';
import { t } from '../i18n.ts';
import { Button } from '../parts/Button.tsx';

/** The host was updated and this window was not: a line on top says what helps. */
export function VersionBar({ app }: { app: AppState }) {
  const version = app.status?.version;
  const system = app.system;
  if (!version || !system || version === system.appVersion) return null;
  return (
    <div className="linkBar" role="status">
      <span>{t(system.stale ? 'desk.versionOld' : 'desk.versionRestart', { version })}</span>
      {system.stale
        ? <Button onClick={() => void act('openPage', 'release')}>{t('desk.versionGet')}</Button>
        : <Button onClick={() => void act('restartApp')}>{t('desk.versionRestartDo')}</Button>}
    </div>
  );
}
