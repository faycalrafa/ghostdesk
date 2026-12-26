import { test } from 'node:test';
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const ROOT = fileURLToPath(new URL('..', import.meta.url));
const PLACES = ['android/app/src/main', 'desktop/src', 'linux/src', 'linux/packaging', 'web', 'scripts',
  'install.sh', 'README.md', 'SECURITY.md'];

// The old name where a program reads it, or where no user does. Anything else must say Lightsout.
const TECHNICAL = [
  /^[^:]+:\d+:\s*(\/\/|\/\*|\*|<!--)/, // a line that is only a comment
  /(\/\/|\/\*) .*\bGhostDesk\b/, // a comment behind code
  /remote_accessibility\.xml:\d+:.*kept out of GhostDesk itself/, // the second line of an XML comment
  /Theme\.GhostDesk/, // Android style name
  /GhostDesk Remote/, // Bluetooth and uinput device name that paired hosts know
  /GhostDesk-(Direct|Join|%)/, // Wi-Fi and NetworkManager names, and the DNS-SD host name
  /"GhostDesk (\$\w+|%s)"/, // DNS-SD instance name
  /User-Agent|GhostDesk-Android\/|"GhostDesk\/%s"/, // HTTP User-Agent
  /X-GhostDesk-Local/, // header of the local API
  /CN=GhostDesk|"GhostDesk"\.toByteArray|\*\)"GhostDesk"/, // certificate subject
  /"brand", "GhostDesk"/, // field of the status answer
  /Pictures\/GhostDesk|DIRECTORY_PICTURES\}\/GhostDesk|[`"]GhostDesk \$(short|\{device)/, // saved pictures
  /\\?"GhostDesk: (%s|")|GhostDesk: \{name\}/, // PipeWire node.name, and the words that quote it
  /TR_MENU_MARK|SCRIPT_FOLDER "Send to GhostDesk"/, // mark and folder of the file-manager menu on disk
  /Description=GhostDesk remote desktop host \(Faycal Rafa\)/, // unit text that gd_service compares on disk
  /GhostDesk-\$\{version\}/, // release file names
  /getPath\('appData'\), 'GhostDesk'/, // the desktop app's profile on disk
];

test('the old name is only in technical words', () => {
  const found = spawnSync('git', ['grep', '-nE', '\\bGhostDesk\\b', '--', ...PLACES], { cwd: ROOT, encoding: 'utf8' });
  assert.equal(found.status, 0, found.stderr);
  const left = found.stdout.split('\n').filter((line) => line && !TECHNICAL.some((word) => word.test(line)));
  assert.deepEqual(left, []);
});
