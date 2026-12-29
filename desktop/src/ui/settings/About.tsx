import type { AppState } from '../../shared/api.ts';
import { act, copy } from '../act.ts';
import { t } from '../i18n.ts';
import { Button } from '../parts/Button.tsx';
import { Ghost } from '../parts/Ghost.tsx';
import { Icon } from '../parts/Icon.tsx';
import { Card, Row } from '../parts/Row.tsx';

/** What helps somebody who looks into a problem. The session code and the addresses are left out. */
export function reportText({ status, system, nearby }: AppState): string {
  const direct = status?.direct;
  return [
    `Lightsout: v${status?.version ?? '?'} (desktop app v${system?.appVersion ?? '?'})`,
    `Direct link: ${direct?.enabled ? `on, port ${direct.port}` : 'off'}`,
    `Direct error: ${direct?.error || 'none'}`,
    `Network error: ${status?.networkError || 'none'}`,
    `Displays: ${status?.displays.length ?? 0}`,
    `Reachable by: ${nearby?.who ?? '?'}`,
    `Update: ${status?.update.state ?? '?'}${status?.update.error ? `, ${status.update.error}` : ''}`,
    'Log: ~/.config/ghostdesk/host.log',
  ].join('\n');
}

export function About({ app }: { app: AppState }) {
  const open = <Icon name="external" size={18} />;
  return (
    <>
      <section className="aboutHead">
        <Ghost mood="happy" />
        <div>
          <h2>Lightsout {app.status?.version}</h2>
          <p>{t('desk.aboutText')}</p>
          <p className="aboutBy">Faycal Rafa</p>
        </div>
      </section>
      <Card>
        <Row icon="link" title={t('desk.source')} text="github.com/faycalrafa/ghostdesk" end={open} onClick={() => void act('openPage', 'repository')} />
        <Row icon="file" title={t('desk.licence')} text="AGPL-3.0-only" end={open} onClick={() => void act('openPage', 'licence')} />
        <Row icon="info" title={t('desk.basedOn')} text="TailRemote · Lewis Orton · AGPL-3.0" end={open} onClick={() => void act('openPage', 'credits')} />
        <Row icon="info" title={t('desk.report')} text={t('desk.reportText')} end={<Button icon="copy" onClick={() => void copy(reportText(app))}>{t('desk.copy')}</Button>} />
      </Card>
    </>
  );
}
