import test from 'node:test';
import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';

const root = fileURLToPath(new URL('..', import.meta.url));
const mastersPath = root + 'relay/masters.json';
const headerPath = root + 'linux/src/net/gd_masters_list.h';

test('gd_masters_list.h matches relay/masters.json', () => {
  const out = execFileSync(
    'python3',
    ['.blocks/masters-header.py', '--json', mastersPath, '--out', headerPath, '--check'],
    { cwd: root, encoding: 'utf8' },
  );
  const parsed = JSON.parse(out.trim());
  assert.equal(parsed.changed, false);
});

test('relay/masters.json satisfies R16 rules', () => {
  const raw = readFileSync(mastersPath);
  assert.ok(raw.length <= 8000, 'masters.json must be at most 8000 bytes');
  const data = JSON.parse(raw.toString('utf8'));
  assert.equal(data.version, 1);
  assert.ok(Array.isArray(data.masters));
  assert.ok(data.masters.length <= 32, 'at most 32 masters allowed');

  const ids = new Set();
  for (const m of data.masters) {
    assert.match(m.id, /^[a-z0-9-]{1,32}$/);
    assert.ok(!ids.has(m.id), `duplicate id: ${m.id}`);
    ids.add(m.id);
    assert.match(m.region, /^[a-z0-9-]{1,32}$/);
    assert.ok(typeof m.signal_url === 'string' && m.signal_url.startsWith('wss://'));
    assert.ok(typeof m.api_url === 'string' && m.api_url.startsWith('https://'));

    const sigUrl = new URL(m.signal_url);
    const apiUrl = new URL(m.api_url);
    assert.equal(sigUrl.username, '');
    assert.equal(sigUrl.password, '');
    assert.equal(sigUrl.search, '');
    assert.equal(sigUrl.hash, '');
    assert.equal(apiUrl.username, '');
    assert.equal(apiUrl.password, '');
    assert.equal(apiUrl.search, '');
    assert.equal(apiUrl.hash, '');
    assert.ok(!sigUrl.hostname.toLowerCase().endsWith('example.com'), `disallowed host: ${sigUrl.hostname}`);
    assert.ok(!apiUrl.hostname.toLowerCase().endsWith('example.com'), `disallowed host: ${apiUrl.hostname}`);
  }
});
