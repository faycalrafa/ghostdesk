import { useState } from 'react';

import type { AppState, NodeCheckState, NodeLimit, NodeMonth, NodeState } from '../../shared/api.ts';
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
import { NodeCheck } from './NodeCheck.tsx';
import { LogRows, NodeLog } from './NodeLog.tsx';
import { Traffic } from './Traffic.tsx';

const LIMITS = ['50', '200', '1000'] as const;
const MONTHS = ['50', '200', '500'] as const;

function whyNot(check: NodeCheckState | undefined, chore: 'cache' | 'relay'): string {
  if (!check || check.state === 'none') return t('desk.nodeNeedsCheck');
  if (check.state === 'running') return t('desk.checkRunning');
  const failed = check.items.find((one) => !one.ok && (
    chore === 'relay' || one.id === 'disk' || one.id === 'memory' || one.id === 'metered' ||
    (check.wan && (one.id === 'master' || one.id === 'uplink'))
  ));
  if (failed) return t(`desk.nodeWhy.${failed.id}`);
  return chore === 'relay' ? t('desk.nodeWhy.uplink') : t('desk.nodeNeedsCheck');
}

/** The line under "Node" in the list of the settings. */
export function nodeLine({ hub }: AppState): string {
  const node = hub?.services.node;
  if (!node?.on && !node?.chores?.relay.on) return t('desk.nodeOff');
  if (!node?.on) return t('desk.dirRelay');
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

function MonthLimit({ node }: { node: NodeState }) {
  const value = `${node.monthGb ?? 200}` as (typeof MONTHS)[number];
  return (
    <Card title={t('desk.nodeMonth')}>
      <Choice<(typeof MONTHS)[number]>
        name={t('desk.nodeMonth')} value={value} onChange={(monthGb) => void act('nodeSet', { monthGb: Number(monthGb) as NodeMonth })}
        options={MONTHS.map((m) => ({ value: m, label: size(Number(m) * 1e9) }))}
      />
    </Card>
  );
}

export function Node({ app }: { app: AppState }) {
  const { hub, system } = app;
  const { go } = useNav();
  const [all, setAll] = useState(false);
  const node = hub?.services.node;
  const chores = node?.chores;
  const keepOn = Boolean(chores ? chores.cache.on : node?.on);
  const relayOn = Boolean(chores?.relay.on);
  const keepDisabled = !node || Boolean(chores && !chores.cache.allowed && !keepOn);
  const relayDisabled = !node || Boolean(chores && !chores.relay.allowed && !relayOn);
  const keepText = chores && !chores.cache.allowed && !keepOn ? whyNot(node.check, 'cache') : t('desk.nodeKeepText');
  const relayText = chores && !chores.relay.allowed && !relayOn ? whyNot(node.check, 'relay') : t('desk.nodeRelayText');
  return (
    <>
      <Card title={t('desk.nodeTitle')}>
        {chores ? (
          <>
            <SwitchRow label={t('desk.nodeKeep')} text={keepText} on={keepOn} disabled={keepDisabled} onChange={(on) => void act('nodeSet', { on })} />
            <SwitchRow label={t('desk.nodeRelay')} text={relayText} on={relayOn} disabled={relayDisabled} onChange={(relay) => void act('nodeSet', { relay })} />
          </>
        ) : (
          <SwitchRow label={t('desk.nodeSwitch')} text={t('desk.nodeText')} on={Boolean(node?.on)} disabled={!node} onChange={(on) => void act('nodeSet', { on })} />
        )}
        {system && !system.startAtLogin && (
          <Row icon="power" title={t('desk.nodeByHand')} end={<Icon name="forward" size={18} />} onClick={() => go({ setting: 'startup' })} />
        )}
      </Card>
      {chores && (keepOn || relayOn) && <Traffic />}
      {node && (relayOn || node.monthGb !== undefined) && <MonthLimit node={node} />}
      {node?.check && <NodeCheck check={node.check} />}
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
