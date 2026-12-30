import type { ReactNode } from 'react';

import type { AppState } from '../../shared/api.ts';
import { t } from '../i18n.ts';
import { useNav, SETTING_PARENTS } from '../nav.ts';
import type { IconName } from '../parts/Icon.tsx';
import { Row } from '../parts/Row.tsx';
import { ListPane, PageTitle } from '../shell/Layout.tsx';
import { shownName } from '../web.ts';
import { About } from './About.tsx';
import { Account } from './Account.tsx';
import { AddCode } from './AddCode.tsx';
import { DirectLink } from './DirectLink.tsx';
import { Internet } from './Internet.tsx';
import { Node, nodeLine } from './Node.tsx';
import { Privacy } from './Privacy.tsx';
import { Servers } from './Servers.tsx';
import { Startup } from './Startup.tsx';
import { Updates, updateLine } from './Updates.tsx';

interface Page { id: string; icon: IconName; title: string; text: (app: AppState) => string; body: (app: AppState) => ReactNode }

export const PAGES: Page[] = [
  {
    id: 'account', icon: 'person', title: 'desk.account', body: (app) => <Account app={app} />,
    text: ({ nearby }) => (nearby?.account ? `${shownName(nearby.account.user)} · ${t('desk.deviceCount', { count: nearby.pairedDevices.length })}` : t('desk.notSetUp')),
  },
  { id: 'privacy', icon: 'shield', title: 'desk.privacy', body: (app) => <Privacy app={app} />, text: ({ nearby }) => t(`desk.who.${nearby?.who ?? 'everyone'}`) },
  {
    id: 'link', icon: 'link', title: 'desk.directLink', body: (app) => <DirectLink app={app} />,
    text: ({ status }) => t(status?.direct?.enabled ? 'hub.walkie.entryOn' : 'hub.walkie.entryOff'),
  },
  {
    id: 'internet', icon: 'node', title: 'desk.net', body: (app) => <Internet app={app} />,
    text: ({ hub }) => t(hub?.services.net?.on ? 'hub.walkie.entryOn' : 'hub.walkie.entryOff'),
  },
  { id: 'code', icon: 'qr', title: 'desk.addByCode', body: (app) => <AddCode app={app} />, text: () => t('desk.addByCodeText') },
  { id: 'node', icon: 'node', title: 'desk.node', body: (app) => <Node app={app} />, text: nodeLine },
  {
    id: 'startup', icon: 'power', title: 'desk.thisComputer', body: (app) => <Startup app={app} />,
    text: ({ system }) => t(system?.startAtLogin ? 'desk.startsAtLogin' : 'desk.startsByHand'),
  },
  { id: 'updates', icon: 'update', title: 'desk.updates', body: (app) => <Updates app={app} />, text: updateLine },
  { id: 'about', icon: 'info', title: 'desk.about', body: (app) => <About app={app} />, text: () => 'AGPL-3.0' },
];

const SERVERS_PAGE: Page = {
  id: 'servers', icon: 'node', title: 'desk.servers', body: (app) => <Servers app={app} />, text: () => '',
};

export const pageOf = (id: string): Page => (id === 'servers' ? SERVERS_PAGE : PAGES.find((page) => page.id === id) ?? PAGES[0]!);

export function SettingsList({ app, chosen }: { app: AppState; chosen: string }) {
  const { go } = useNav();
  const active = SETTING_PARENTS[chosen] ?? chosen;
  return (
    <ListPane title={t('desk.settings')}>
      <div>
        {PAGES.map((page) => (
          <Row key={page.id} icon={page.icon} title={t(page.title)} text={page.text(app)} current={page.id === active} onClick={() => go({ setting: page.id })} />
        ))}
      </div>
    </ListPane>
  );
}

export function SettingsPage({ app, page }: { app: AppState; page: Page }) {
  const { go } = useNav();
  const parent = SETTING_PARENTS[page.id];
  return (
    <div className="page">
      <PageTitle title={t(page.title)} {...(parent ? { onBack: () => go({ setting: parent }) } : {})} />
      <div className="pageBody">{page.body(app)}</div>
    </div>
  );
}
