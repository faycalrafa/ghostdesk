# Security, authorization, and secrets

Canonical source for caller trust, tenant/scope isolation, input safety, and secret hygiene.

## 1. Server-side authority only

- Every protected route, command, job, and handler authenticates the caller and authorizes the
  action on the server. Never trust client-supplied role, tenant, scope, owner, price, payment
  mode, or payment state.
- Resolve the tenant or scope server-side from a verified identity or host. Never default an
  empty scope to a hardcoded one.
- Public routes are limited to health, auth handshakes, and strictly validated read-only assets.
  A public route never mutates money, stock, identities, or access.

## 2. Isolation

- Every read and write filters by the resolved tenant/scope. Cross-tenant returns are forbidden.
- A caller may read another tenant's data only through an explicitly authorized admin path, and
  that path is tested.
- Privileged provisioning, role changes, and cross-tenant listings require a server-side admin
  check.

## 3. Input, crypto, and content

- Escape user input before building regexes or queries; validate identifiers and sizes.
- Use a cryptographically secure random source for tokens, OTPs, challenges, and IDs; never a
  time/seed-based generator.
- OTPs and one-time tokens are single-use, expiring, and rate-limited; auth errors must not reveal
  account existence.
- Sanitize any rendered HTML with an allowlist. Do not trust `innerHTML`/`dangerouslySetInnerHTML`
  input.
- Verify `postMessage` origins against an allowlist. Never accept tokens in URL query parameters.
- Uploads validate decoded size and magic bytes; generate server-side keys; reject executables,
  SVG, and HTML where images are expected.
- The desktop window may use microphone, camera and screen only for its own page and only while a call is
  `open` or `ringing_out` (`mayUseMedia` in `desktop/src/main/calls.ts`); every other permission stays refused.
- An own device controls an own phone without a question (`ownControl`, on by default), only while the phone is
  unlocked and its accessibility service is on; a notification with `Stop` stays up. Friends and strangers never get this.
- All files access (`MANAGE_EXTERNAL_STORAGE`) on Android is used only in `My files`; `localPathOk` checks canonical containment and blocks `Android/data`, `Android/obb`, app private dirs, and symlinks on every list, open, share, and send.
- A picture (R14) is taken only with a head signed by the person it is of, and only when it is a 256 px JPEG of at
  most 48 KB without metadata (`gd_face_jpeg_ok`, checked for own and foreign ones before storing); strangers get
  `unpaired`, blocked people `hidden`.

## 4. Money and state transitions

- Payment/order callbacks are authenticated: a shared-secret signature or a server-side
  verification with the payment provider. A public unsigned callback is forbidden.
- Amounts, fees, currency, payment mode, and references are computed or generated server-side.
- State transitions are idempotent and gated on the current state; concurrent retries must not
  double-charge, double-refund, or double-decrement.
- Stock or inventory changes are atomic with the order state. If the platform cannot guarantee
  that, the gap is documented and tested.

## 5. Secrets and environment

- Never commit `.env`, database URIs, API keys, JWT secrets, tokens, or credentials. Keep an
  `.env.example` with placeholders only.
- Never bake secrets into images or client bundles.
- Production runs with production mode, debug bypasses disabled, least-privilege credentials, and
  high-entropy secrets. Rotate any credential that was ever committed.

## 6. Android signing key

- Every APK, local or released, is signed with one permanent key. It lives in exactly two places:
  `android/app/keystore/release.keystore` on the owner's computer (never committed) and the
  `ANDROID_KEYSTORE_B64` secret of the GitHub repository. Both hold the same file.
- Its certificate fingerprint is pinned in `android/signing-cert.sha256`. The Gradle build and the
  release workflow stop when the key is missing or does not match.
- Never generate, replace or add a signing key, and never change the pinned fingerprint. Android
  refuses an update signed with another key, so users would have to remove the app and lose their
  saved computers.
- If one copy is lost, restore it from the other. GitHub never shows a secret again, so the local
  file is the only readable copy: keep a private backup. If the key leaks or both copies are gone,
  stop and ask the owner.

## 7. Verification

Add or extend tests for auth gates, tenant scoping, validation, and money/state transitions
whenever a route or handler changes. Security fixes are release-critical.

## 8. Reach me over the internet

On by default since 3.2.0 by the owner's decision (run `desktop-parity`); it sends nothing before an
account exists. Off means no socket, name lookup or packet (`test_net`, `net-e2e` story `off`).
While on, and only with an account, this leaves the device (contract R6, `icm/docs/reach.md`):

- to the DHT, sealed with a key from username and device code: the public and local addresses, the device
  key and id, and the ids of up to two nodes. Anyone who knows username and code can read and overwrite it.
- to STUN and DHT servers, and to relays: the public address, as with any connection.
- to relays, sealed, under a fresh random signing key for each event: knocks (name, username, addresses)
  and messages (end-to-end sealed for the person). Relays see the receiver's relay key, size and time.
- to a device that was met: the ordinary nearby TLS connection. A stranger who knocks is answered only
  while `who` is `everyone`, is not listed here, and gets no list of other devices.

The code that finds a person (R13), which its owner copies and sends, tells every reader: the device
id, username and name, the addresses of its own networks, of Tailscale and the public one, and the ids
and public addresses of up to two nodes. It holds no secret and lets nobody in.

Never log an address, name or code from this path. Publishing and answering stop while `who` is `nobody`.

A computer that relays shows its owner, live and only while the page is open, the addresses and device codes of what it carries (`node/traffic`); they are never stored or logged. A master sees the address and device id of everybody who is connected to it, and which device leaves a job for which.

The control link of a browser (R15) works also while the switch is off: making the link is the consent.
It holds 32 random bytes after `#`, which never reach a web server; the phone keeps them in memory only.
Who has it can ask, and nothing is shown or done before the owner's yes and Android's question, every
time. The relays see the two relay keys of this link, sizes and times; names, descriptions and addresses
of the connection are sealed for the link. STUN servers see the public address; phone and browser learn
each other's addresses. The browser counts as a friend for input (C5).
