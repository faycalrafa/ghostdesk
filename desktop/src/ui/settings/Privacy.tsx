import type { AppState, Who } from '../../shared/api.ts';
import { act } from '../act.ts';
import { deviceIcon } from '../devices/deviceModel.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Icon } from '../parts/Icon.tsx';
import { Card, Row } from '../parts/Row.tsx';
import { Choice } from '../parts/Switch.tsx';
import { shownName } from '../web.ts';

const WHO: Who[] = ['everyone', 'paired', 'nobody'];

export function Privacy({ app: { nearby, hub } }: { app: AppState }) {
  const { go } = useNav();
  const allowed = (hub?.devices ?? []).filter((device) => device.relation === 'friend' && device.remote);
  return (
    <>
      <Card title={t('desk.whoTitle')} note={t('desk.whoNote')}>
        <Choice<Who>
          name={t('desk.whoTitle')} value={nearby?.who ?? 'everyone'} onChange={(who) => void act('who', who)}
          options={WHO.map((value) => ({ value, label: t(`desk.whoName.${value}`), text: t(`desk.whoText.${value}`) }))}
        />
      </Card>
      <Card title={t('desk.controlTitle')} note={t('desk.controlNote')}>
        <Row icon="devices" title={t('desk.myDevices')} text={t('desk.deviceCount', { count: nearby?.pairedDevices.length ?? 0 })} end={<Icon name="forward" size={18} />} onClick={() => go({ setting: 'account' })} />
        {allowed.map((device) => (
          <Row key={device.id} icon={deviceIcon(device)} title={shownName(device.name)} text={t('hub.friend')} end={<Icon name="forward" size={18} />} onClick={() => go({ tab: 'devices', device: device.id })} />
        ))}
      </Card>
    </>
  );
}
