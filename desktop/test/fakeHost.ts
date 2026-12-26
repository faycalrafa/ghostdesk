// A small stand-in for GhostDesk on a free port of 127.0.0.1, with a key of its own in a scratch folder.

import { mkdtempSync, rmSync, writeFileSync } from 'node:fs';
import { createServer } from 'node:http';
import type { IncomingHttpHeaders } from 'node:http';
import type { AddressInfo } from 'node:net';
import { tmpdir } from 'node:os';
import { join } from 'node:path';

export interface Seen { method: string; path: string; headers: IncomingHttpHeaders; body: string }
export interface Reply { status?: number; type?: string; body: string | Uint8Array }

export async function fakeHost(answer: (seen: Seen) => Reply | null | Promise<Reply | null>, port = 0) {
  const dir = mkdtempSync(join(tmpdir(), 'ghostdesk-desktop-'));
  const key = 'ab12'.repeat(16);
  writeFileSync(join(dir, 'local.key'), `${key}\n`, { mode: 0o600 });
  const requests: Seen[] = [];
  const server = createServer(async (req, res) => {
    let body = '';
    for await (const part of req) body += part;
    const seen = { method: req.method ?? '', path: req.url ?? '', headers: req.headers, body };
    requests.push(seen);
    const reply = await answer(seen);
    if (!reply) {
      res.destroy();
      return;
    }
    res.writeHead(reply.status ?? 200, { 'Content-Type': reply.type ?? 'application/json' });
    res.end(reply.body);
  });
  await new Promise<void>((done) => { server.listen(port, '127.0.0.1', done); });
  return {
    key,
    dir,
    requests,
    port: (server.address() as AddressInfo).port,
    settings: join(dir, 'settings.json'),
    stop() {
      server.closeAllConnections();
      server.close();
      rmSync(dir, { recursive: true, force: true });
    },
  };
}
