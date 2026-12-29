import type { NodeCheckState } from '../../shared/api.ts';
import { act } from '../act.ts';
import { fullDay } from '../format.ts';
import { t } from '../i18n.ts';
import { Button } from '../parts/Button.tsx';
import { Icon } from '../parts/Icon.tsx';
import { Card, Row } from '../parts/Row.tsx';

function resultTitle(check: NodeCheckState): string {
  if (check.state === 'running') return t('desk.checkRunning');
  if (check.state === 'none') return t('desk.checkNone');
  if (check.tier === 'full') return t('desk.checkFull');
  if (check.tier === 'cache') return t('desk.checkCache');
  return t('desk.checkNo');
}

/** The self-test of this computer for relaying and keeping messages. */
export function NodeCheck({ check }: { check: NodeCheckState }) {
  const running = check.state === 'running';
  const none = check.state === 'none';
  const summaryText = running
    ? <progress className="progress" aria-label={t('desk.checkRunning')} max={7} value={check.items.length} />
    : check.state === 'done' && check.at ? fullDay(check.at) : undefined;
  return (
    <Card title={t('desk.checkTitle')}>
      <Row
        title={resultTitle(check)}
        text={summaryText}
        end={<Button kind={none ? 'primary' : 'plain'} disabled={running} onClick={() => void act('nodeCheck')}>{t('desk.checkRun')}</Button>}
      />
      {check.items.map((item) => (
        <Row
          key={item.id}
          title={t(`desk.check.${item.id}`)}
          text={!item.ok && item.id === 'ports' ? t('desk.checkPortsHelp') : item.value}
          end={item.ok ? <Icon name="check" size={18} /> : <span className="rowText">{t('desk.checkFail')}</span>}
        />
      ))}
    </Card>
  );
}
