import test from 'node:test';
import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';

const root = fileURLToPath(new URL('..', import.meta.url));
const read = (path) => readFileSync(root + path, 'utf8');
const git = (...args) => execFileSync('git', args, { cwd: root, encoding: 'utf8' }).trim();
const GRADLE = 'android/app/build.gradle.kts';
const RUNTIME = ['web', 'linux', 'windows', 'android', 'desktop', 'shared', 'tailrtc', 'install.sh',
  ':!*.md', ':!*/tests/*', ':!desktop/test/*', ':!*/src/test/*', ':!*/src/sharedTest/*', ':!*/src/androidTest/*'];

const version = read('VERSION').trim();
const versionCode = (gradle) => Number(gradle.match(/versionCode = (\d+)/)[1]);

function isNewer(a, b) {
  const [x, y] = [a, b].map((value) => value.split('.').map(Number));
  const i = x.findIndex((part, index) => part !== y[index]);
  return i >= 0 && x[i] > y[i];
}

test('every version file agrees', () => {
  assert.match(version, /^\d+\.\d+\.\d+$/);
  assert.equal(read('linux/CMakeLists.txt').match(/set\(GHOSTDESK_VERSION "([^"]+)"\)/)[1], version);
  assert.equal(JSON.parse(read('desktop/package.json')).version, version);
  assert.equal(read(GRADLE).match(/versionName = "([^"]+)"/)[1], version);
});

test('runtime changes since the last release raise the version', (t) => {
  let tag = '';
  try {
    tag = git('tag', '--list', 'v*', '--sort=-v:refname').split('\n')[0];
  } catch { /* not a git checkout */ }
  if (!tag) return t.skip('no release tags here');
  const changed = git('diff', '--name-only', tag, '--', ...RUNTIME);
  if (!changed) return;
  assert.ok(isNewer(version, tag.slice(1)), `runtime code changed since ${tag}; raise the version above it`);
  assert.ok(versionCode(read(GRADLE)) > versionCode(git('show', `${tag}:${GRADLE}`)), 'raise Android versionCode too');
});
