import { useState } from 'react';

import type { DirNode, DirState } from '../../shared/api.ts';
import { t } from '../i18n.ts';
import { Button } from '../parts/Button.tsx';
import { Card, Row } from '../parts/Row.tsx';

function mergeNodes(dir: DirState): DirNode[] {
  const byId = new Map<string, DirNode>();
  const out: DirNode[] = [];
  for (const node of [...dir.relays, ...dir.caches]) {
    const seen = byId.get(node.id);
    if (seen) {
      for (const cap of node.caps) if (!seen.caps.includes(cap)) seen.caps.push(cap);
      if (!seen.endpoint && node.endpoint) seen.endpoint = node.endpoint;
      if (seen.rtt === null && node.rtt !== null) seen.rtt = node.rtt;
      continue;
    }
    const copy = { ...node, caps: [...node.caps] };
    byId.set(node.id, copy);
    out.push(copy);
  }
  return out;
}

function nodeText(node: DirNode): string {
  const roles: string[] = [];
  if (node.caps.includes('turn') || node.caps.includes('stun')) roles.push(t('desk.dirRelay'));
  if (node.caps.includes('cache_node')) roles.push(t('desk.dirCache'));
  return [node.region, ...roles].filter(Boolean).join(' · ');
}

/** The master server and the ranked relays and message nodes from the host. */
export function Directory({ dir }: { dir: DirState }) {
  const [all, setAll] = useState(false);
  const nodes = mergeNodes(dir);
  const shown = all ? nodes : nodes.slice(0, 8);
  const master = dir.source ? [dir.source.id, dir.source.region].filter(Boolean).join(' · ') : t('desk.dirNone');
  return (
    <Card title={t('desk.dirTitle')} note={t('desk.dirNote')}>
      <Row icon="node" title={t('desk.dirMaster')} text={master} />
      {shown.map((node) => (
        <Row
          key={node.id}
          title={node.endpoint || node.id}
          text={nodeText(node)}
          dim={node.rtt === null}
          end={node.rtt === null ? <span className="rowText">{t('desk.dirSilent')}</span> : <span className="secret">{node.rtt} ms</span>}
        />
      ))}
      {!all && nodes.length > 8 && (
        <div className="row">
          <Button onClick={() => setAll(true)}>{t('desk.nodeShowAll')}</Button>
        </div>
      )}
    </Card>
  );
}
