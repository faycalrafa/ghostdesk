import { useState } from 'react';

import type { AppState, NodeLimit, NodeState } from '../../shared/api.ts';
import { act } from '../act.ts';
import { size } from '../format.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Button } from '../parts/Button.tsx';
import { Dialog } from '../parts/Dialog.tsx';
import { Icon } from '../parts/Icon.tsx';
import { Card, Row } from '../parts/Row.tsx';
import { Choice, SwitchRow } from '../parts/Switch.tsx';
import { shownName } from '../web.ts';
import { LogRows, NodeLog } from './NodeLog.tsx';

const LIMITS = ['50', '200', '1000'] as const;

/** The line under "Node" in the list of the settings. */
export function nodeLine({ hub }: AppState): string {
  const node = hub?.services.node;
  if (!node?.on) return t('desk.nodeOff');
  return node.jobs === 1 ? t('desk.nodeOnOne') : t('desk.nodeOnMany', { count: node.jobs });
}

function Storage({ node }: { node: NodeState }) {
  const [clearing, setClearing] = useState(false);
  const used = t('desk.nodeUsed', { used: size(node.used), limit: size(node.limit * 1e6) });
  return (
    <Card title={t('desk.nodeStorage')}>
      <Choice<(typeof LIMITS)[number]>
        name={t('desk.nodeStorage')} value={`${node.limit}`} onChange={(limit) => void act('nodeSet', { limit: Number(limit) as NodeLimit })}
        options={LIMITS.map((value) => ({ value, label: size(Number(value) * 1e6) }))}
      />
      <Row title={used} text={<progress className="progress" aria-label={used} max={node.limit * 1048576} value={node.used} />} />
      <div className="row">
        <Button kind="danger" onClick={() => setClearing(true)}>{t('desk.nodeClear')}</Button>
      </div>
      {clearing && (
        <Dialog title={t('desk.nodeClearAsk')} confirm={t('desk.nodeDelete')} danger onClose={() => setClearing(false)} onConfirm={() => { setClearing(false); void act('nodeClear'); }}>
          <p>{t('desk.nodeClearText')}</p>
        </Dialog>
      )}
    </Card>
  );
}

export function Node({ app }: { app: AppState }) {
  const { hub, system } = app;
  const { go } = useNav();
  const [all, setAll] = useState(false);
  const node = hub?.services.node;
  return (
    <>
      <Card title={t('desk.nodeTitle')}>
        <SwitchRow label={t('desk.nodeSwitch')} text={t('desk.nodeText')} on={Boolean(node?.on)} disabled={!node} onChange={(on) => void act('nodeSet', { on })} />
        {system && !system.startAtLogin && (
          <Row icon="power" title={t('desk.nodeByHand')} end={<Icon name="forward" size={18} />} onClick={() => go({ setting: 'startup' })} />
        )}
      </Card>
      {node?.on && (
        <>
          <Storage node={node} />
          <Card title={t('desk.nodeOthers')}>
            {node.nodes.length === 0 && <Row title={t('desk.nodeNoOthers')} dim />}
            {node.nodes.map((other) => (
              <Row key={other.id} icon="node" title={shownName(other.name)} presence={other.online ? 'on' : 'off'} dim={!other.online} />
            ))}
          </Card>
        </>
      )}
      {node && (
        <Card title={t('desk.nodeLog')}>
          {node.log.length === 0 ? <Row title={t('desk.nodeEmpty')} dim /> : (
            <>
              <LogRows lines={node.log.slice(-20).reverse()} hub={hub} />
              <div className="row">
                <Button onClick={() => setAll(true)}>{t('desk.nodeShowAll')}</Button>
              </div>
            </>
          )}
        </Card>
      )}
      {all && node && <NodeLog app={app} log={node.log} onClose={() => setAll(false)} />}
    </>
  );
}
