import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const read = (path) => readFileSync(new URL('../' + path, import.meta.url), 'utf8');

test('the Android signing key is the permanent one', () => {
  assert.equal(read('android/signing-cert.sha256').trim(),
    '3615a5bb5e23bf5350a8c50bf739299411cc72c2291e8e9a35031bfe523f502e',
    'never change the signing key: installed apps could not update');
});

test('the release never makes its own key and checks the finished APK', () => {
  const workflow = read('.github/workflows/release.yml');
  assert.doesNotMatch(workflow, /genkey/i);
  assert.match(workflow, /secrets\.ANDROID_KEYSTORE_B64/);
  assert.match(workflow, /apksigner" verify[\s\S]*signing-cert\.sha256/);
  assert.match(read('android/app/build.gradle.kts'), /validateSigning[^\n]*dependsOn\(verifySigningKey\)/);
});
