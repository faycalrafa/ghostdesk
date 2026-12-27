# Master plan — Lightsout 3.0.0

- Run slug: `lightsout-people-chat`
- Spec: `icm/_archive/runs/2026-12-27-lightsout/01-spec/spec.md`
- Status: approved 2026-12-26 by Faycal Rafa (`continue`)
- Branch: `lightout`, worktree `.claude/worktrees/lightout`. Never commit on `main` in this run.

## Goal

People instead of devices in chat, one history on all of a person's devices, delivery by the person's computers, a full
messenger look with media, live talk as an option inside a chat, and the name Lightsout.

## Inputs read

- `linux/src/services/gd_chat*.{c,h}`, `gd_services.{c,h}`, `gd_walkie*.{c,h}`, `gd_voice.h`, `gd_audio_io.h`
- `linux/src/nearby/tr_nearby.h`, `tr_nearby_{account,friends,trust,identity,channel}.h`, `tr_nearby_friends.c`
- `linux/src/host/tr_host_hub.c`, `linux/CMakeLists.txt`, `linux/tests/test_chat.c`, `linux/packaging/`
- `android/…/chat/*`, `nearby/Nearby{Hub,Services,Trust,Friends,Account,Needs,Notifications}.kt`, `walkie/Walkie{Service,Sound,Codec}.kt`,
  `AppNav.kt`, `AppRoutes.kt`, `ui/chat/*`, `ui/walkie/*`, `ui/shell/*`, `ui/share/ShareTargetDialog.kt`, `theme/*`
- `desktop/src/main/*`, `desktop/src/shared/*`, `desktop/src/ui/{chat,walkie,shell,parts,theme}/*`, `desktop/test/chat.test.tsx`
- `icm/docs/nearby-services.md`, `icm/_rules/{02,04,07,08,10,11,13,15}*.md`, `icm/docs/ui-kit.md`

## How to read this plan

The executor reads its slice **and the Contract sections (K1–K9) the slice names**; both are part of the slice. `A/` stands for
`android/app/src/main/java/com/ghostdesk/android/`. `JAVA_HOME` is `/home/faycal/Android/jdk`.
Once per worktree, before slice 3:

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON
(cd desktop && bun install --frozen-lockfile)
# Android needs two files that git ignores: links to the owner's own, never copies, never another key.
ln -sfn /home/faycal/perso/ghostdesk/android/local.properties android/local.properties
mkdir -p android/app/keystore && ln -sfn /home/faycal/perso/ghostdesk/android/app/keystore/release.keystore android/app/keystore/release.keystore
```

## Slice checklist

- [x] Slice 1 — Version, protocol document, test vectors
- [x] Slice 2 — Logo and icons
- [x] Slice 3 — Visible name Lightsout
- [x] Slice 4 — Linux: person key and card
- [x] Slice 5 — Linux: chat store by person
- [x] Slice 6 — Linux: chat wire version 2
- [x] Slice 7 — Linux: media and large files
- [x] Slice 8 — Linux: history sync service
- [x] Slice 9 — Linux: voice messages, live talk, hub API
- [x] Slice 10 — Android: person and store
- [x] Slice 11 — Android: wire, media, large files
- [x] Slice 12 — Android: sync, voice, live talk
- [x] Slice 13 — End-to-end check across both
- [x] Slice 14 — Desktop: bridge and types
- [x] Slice 15 — Desktop: conversation and composer
- [x] Slice 16 — Desktop: talk strip, channels, tabs
- [x] Slice 17 — Android: conversation, composer, tabs
- [x] Slice 18 — Ask from a chat (assumed requirement 19)
- [x] Slice 19 — Docs, site, contexts
- [x] Slice 20 — Hand test on phone and desktop (emulator and hosts passed, no blocker; real Pixel 5 not run: locked)

---

# Contract

## K1 — Person and card

- **Person key**: a random P-256 key pair, one per person, on every own device. **Person id**: first 32 lower-case hex digits
  of SHA-256 over the 65-byte uncompressed public point. **Contact id** in chat: the person id, or the device id of a peer without a card.
- `person.json` (0600, atomic; Linux in the config folder, Android in `noBackupFilesDir/nearby`):
  `{"v":1,"secret":64 hex,"since":unix seconds,"gen":int,"was":[{"key":130 hex,"to":130 hex,"sig":hex}],"dropped":[{"id","n":int}],"card":{…}}`.
  Damaged: set aside as `person.json.damaged` and a new key is made. `secret` is never logged, never in the hub state.
- **Card**, public: `{"key":130 hex,"name":1–63 bytes,"at":unix seconds,"devices":[1–64 ids, sorted],"was":[at most 4 {"key","to","sig"}],"sig":hex}`.
  `sig` is ECDSA-SHA256, DER, lower-case hex, by the person key over the ASCII/UTF-8 bytes
  `lightsout-card-v1\n<key>\n<name>\n<at>\n<devices joined with ",">`. `name` is the username, else the device name, cleaned like a device name.
- `was`: earlier keys, oldest first, each with the key it moved `to`: the `key` of a **later** entry or the card's own. `sig` is by the **earlier** key over
  `lightsout-move-v1\n<key>\n<to>`. An entry therefore stays valid when the present key changes again. A fifth entry pushes out the first.
- A card is **valid from a peer** when: every field has its form, `sig` and every entry of `was` verify, and the TLS peer id is in `devices`. A stored card is replaced
  only by one of the same key with a larger `at`, or by one whose `was` proves the stored key; a second different successor of one key is refused.
- **Issuing**: `devices` = this device ∪ devices of the present card ∪ paired devices − `dropped`. A new card (with `at` = max(now, old `at` + 1)) is made
  when that set or the name differs from the present card.
- **Merging two person keys of one owner** (K6): the key with the larger `gen` stays, so that a removal is never undone; at the same `gen` the one with the smaller (`since`, person id). The other device signs the move with its old
  secret, then takes the new one.
- **An own device is removed here** (`tr_nearby_trust_block`, `NearbyTrust.block`), or it says it **left** (`{"v":1,"type":"unpair","left":true}`, sent when its account is set or removed): it is noted in `dropped`, a new key pair is made with
  `since` = now and `gen` one higher, the old key signs the move, a new card is issued. **Account set to another one or removed**: a new key pair, empty `was` and `dropped`, `gen` 0,
  `since` = max(now, old `since` + 1).
- **This device is removed by another one** (`unpair` without `"left":true`, which is also what older versions send): it becomes a new person as after an account change, and drops nobody;
  devices still paired are on its new card. It must never drop the device that removed it: with a key of the same or a higher `gen` it would win at a third device that it meets first, and that one would remove the remover.
  An innocent device takes its old person back from any own device it is still paired with, as `gen` 0 with a later `since` gives way.
- **`dropped`**: `{"id","n"}`, at most 64, each id once. Odd `n`: removed; even: allowed again. Removing takes the next odd number, `Pair again` the next even one
  (without a new key); of two lists the larger `n` of each id holds. A device learns from another own device that one was removed → it removes it here too (`tr_nearby_trust_block`,
  `NearbyTrust.block`). If the side whose key stays learns of a removal it did not know, it makes a new key once more, since the removed device may have that key.

## K2 — Message

`{"t":"msg","id":32 hex,"at":ms,"kind":"text"|"file"|"voice"|"react"|"ask","text":…,"reply":id?,"file":{…}?}`

- `kind` absent = `text`. Unknown kind: stored as text when it has `text`, acknowledged, else only acknowledged.
- `text`: 1–4000 code points for `text`; 0–1000 (a caption) for `file`; for `react` one emoji of at most 32 bytes, or empty to take it back, and `reply` is the
  target; for `ask` one of `control`, `screen`, `folders`.
- `file`: `{"name":1–255 bytes,"mime":3–100 of [a-z0-9.+/-],"size":1–2^53−1,"sha":64 hex?,"w":int?,"h":int?,"ms":int?,"thumb":base64 JPEG ≤ 12288 bytes decoded?,"holder":device id?}`.
  `size` ≤ `MEDIA_SMALL` (1 048 576): `sha` is required and there is no `holder`. Larger: an offer; `holder` is required, `sha` absent.
- Voice: `mime` `audio/x-lightsout-voice`; content: repeated `[16-bit big-endian length 1–400][Opus packet]`, 20 ms each, 16 kHz mono, at most 15 000 packets; `ms` = packets × 20.
- Names are shown and saved only after the present cleaning (`nearbySavedName`, `tr_transfer_sanitize`).

## K3 — Chat channel, version 2

- Asker's `args`: `{"v":2,"person":card}`; `accept` args the same. Absent or invalid on either side: version 1, contact = device id, only `text` messages; a version 1 peer
  gets no other kind (send refused with "Update the app on <name>'s device.").
- One message at a time, the oldest waiting first; the next follows the `ack` (as today).
- `{"t":"ack","id"}` after the message **and its small media** are on disk. A repeated message is acknowledged again.
- Small media not yet here: `{"t":"want","id"}` → `{"t":"blob","id","size"}`, packets kind `0x70` of at most 65 536 bytes (4096 over Bluetooth), `{"t":"end","id"}`; or `{"t":"none","id"}`.
  A hash that differs: `want` once more; then the message is stored with `lost` and acknowledged. 20 s without a packet ends the wait like `none`.
- `{"t":"seen","ids":[1–200]}` for messages read here and not yet told; answer `{"t":"seenok","ids"}` sets `told`. Only for contacts that are not blocked.
- **Large file**: a channel of its own, `args` `{"v":2,"person":card,"fetch":message id}`, never over Bluetooth (`slow`). Let in only when the asker's person has that message in its
  conversation and this device is its `holder`, else `missing`; one per device, else `busy`. Then `{"t":"blob","id","size"}`, `0x70` packets of at most 262 143 bytes, `bye` `ended`.
  The file's size and mtime must be those noted when it was sent, else `missing`.

## K4 — Who may open `chat`

In this order: contact or device blocked → turn away `hidden`; own device → turn away `invalid`; friend, accepted contact, or a valid card of a person of whom a friend device is on the
card → let in; else ask the owner once and remember the **contact**. With `who` = `paired`, `welcomes` also admits, for the service `chat` only, a device on the stored card of a friend's person.

## K5 — Store

Folder `chat/` as today. Contact file `<contact id>.jsonl`, one message a line:
`{"id","out":bool,"text","at":ms,"state":"waiting"|"delivered"|"seen"|"new"|"read","kind"?,"reply"?,"file"?,"sort":ms,"told":bool?,"gone":bool?,"lost":bool?,"held":bool?,"c":int}`

- Lines without `sort`: `sort` = `at`. Lines without `c`: 0, and they get numbers at the first load. Every change gives the line the next number of the store.
- `sort` of an own message = `at`; of a received one = min(`at`, time of arrival). Order: (`sort`, `id`).
- Out states rise `waiting` < `delivered` < `seen`; in states `new` < `read`. A state never goes back.
- `gone`: deleted here; `text` and `file` are emptied, the line stays. `held`: an own computer has it; only local, never synced.
- At most 1000 messages in a contact after a trim (from 1200 lines); a synced message older than the oldest of a full contact is dropped.
- `contacts.json`: `{"v":2,"epoch":16 hex,"c":int,"contacts":[{"id","name","accepted":bool,"blocked":bool,"cleared":ms,"talk":"ask"|"on"|"off","card":card?,"to":contact id?,"ver":int,"dev":device id,"c":int}]}`.
  `ver` rises by one with each change here; the larger (`ver`, `dev`) wins whole, except that the card follows K1. `to`: this contact was joined into another one. Messages with `sort` ≤ `cleared` are removed.
- `chat/media/<sha>`: small media, 0600. Limit 2 GiB on Linux, 512 MiB on Android: the least recently used go first, never one of a waiting message.
- `offers.json` (local): `{"v":1,"files":{message id: {"path" or "uri","size","mtime"}}}`; `saved.json` (local): `{message id: path or uri}` of saved files.
- **From version 1** (no `contacts.json`): `chat.json` gives `accepted`, `blocked`, `names`; every file stays under its device id. Files of paired devices move to `chat/own/`. `chat.json` stays as it is.
- **Joining**: a valid card arrives from device D or lists D, and a contact with id D, or with the id of a key in `was`, exists → its messages go to the person's file, `to` is set, its
  `accepted` and `blocked` are kept if set on either.

## K6 — Service `sync`

- Only OWN and not in `dropped`, else `unpaired`. `quiet` 15 s. Also over Bluetooth, there without blobs. Opened when an own device appears and at each change, also of the person, while none is open;
  a new person key ends an open channel, so that the next one begins with it.
- `args` and `accept` args: `{"v":1,"epoch":16 hex,"person":{"id","since","gen"}}`.
- Person ids differ → before all else the side whose key stays (K1) sends `{"t":"person","secret","since","gen","was","dropped","devices"}`; the other signs its move, stores, and answers
  `{"t":"moved","was":[its own earlier entries, then its move],"dropped","devices"}`; the first unites the lists and both issue a card. Equal ids: `{"t":"person","was","dropped","devices"}` both ways; the lists are
  united: each `key` once, ordered so that every `to` comes later.
- Then each side sends `{"t":"have","epoch":the other's epoch as known here,"since":its number up to which we have all}`; an epoch that is not the other's own counts as `since` 0.
- `{"t":"rec","c":int,"list":[…]}` at most 60 000 bytes, in rising `c`; the receiver merges, saves, notes (`epoch`, `c`) for that device in `sync.json`, answers `{"t":"got","c"}`; then the next.
  Message record: the line of K5 without `held`, `lost`, `c`, plus `"r":"m","p":contact id`. Contact record: the entry of K5 without `c`, plus `"r":"c"`.
- Merge of a message: unknown → added; known → higher state, `told` or, `gone` or, smaller `sort`. Only a real change gets a new number, so nothing circles.
- `got` from a computer sets `held` on own waiting messages up to that number.
- `{"t":"want","sha"}` → `{"t":"blob","sha","size"}`, `0x70`, `{"t":"end","sha"}`, or `{"t":"none","sha"}`. One at a time, asked after the records.
- After each merge the chat delivers what waits (`waiting`, not `gone`) to every device of the contact in reach.

## K7 — Live talk

- `walkie` `invite` gets `"direct":true`. The asked device answers by the contact's `talk`: `on` → let in, `off` → `off`, `ask` → the present question. The walkie switch does not matter for it.
- The caller makes a channel of its own named after itself, invites every device of the contact in reach; the first that joins stays, the other invitations end. The channel closes when the other leaves.
- Everything else is C6 unchanged. While a talk of another channel runs: "You are already in a channel."

## K8 — Local hub API

`<contact>` is a contact id. All errors are sentences.

| Call | Body | Answer |
|---|---|---|
| `chat/open` | `{"id":contact or "","limit":100–1000?}` | |
| `chat/send` | `{"id","text","reply"?}` | |
| `chat/file` | `{"id","path","text"?,"photo":bool,"w"?,"h"?,"thumb"?,"mime"?}` | |
| `chat/react` | `{"id","message","emoji"}` | |
| `chat/remove` | `{"id","message"}` | |
| `chat/fetch`, `chat/fetch-stop` | `{"id","message"}` | |
| `chat/save` | `{"id","message"}` | copies small media to Downloads |
| `chat/record` | `{"id","on":bool,"send":bool}` | |
| `chat/play` | `{"id","message","on":bool}` | |
| `chat/talk` | `{"id","talk"}` | |
| `chat/clear`, `chat/block`, `chat/unblock` | `{"id"}` | |
| `walkie/direct` | `{"id"}` | |
| `GET /api/hub/chat/media/<contact>/<message>` | | bytes of `image/jpeg`, `image/png`, `image/webp`, `image/gif` only; else 404 |

State `services.chat`: `{"threads":[{"id","name","unread","blocked","talk","online":bool,"devices":[ids in reach],"ids":[every device of the contact],"v2":bool,"last":message|null}],
"open":{"id","more":bool,"messages":[…]},"recording":{"id","ms","level"}|null,"playing":{"message","ms"}|null,"fetches":[{"message","done","total","state":"waiting"|"running"|"failed","why"}],"voice":bool}`.
Message: K5 without `c`, `told`, `sort`; `react` messages are not listed but folded into their target as `"mine"` and `"theirs"` (emoji or ""); `file` gets `"here":bool,"saved":bool`.

## K9 — Look of a conversation

Both platforms; tokens by `icm/_rules/13-design-language.md`, components by `icm/docs/ui-kit.md`.

| Part | Look |
|---|---|
| Avatar | new kit component: circle, `active` fill, first letter of the name, body text colour, weight 600; 36 desktop, 44 Android list, 36 Android bar; presence dot as in `Tile` |
| Bubble | present shapes; text, then in the same bubble at its end: time and tick, `labelSmall`/11.5px, dim |
| Ticks | clock = waiting; one tick = `held`; two ticks dim = delivered; two ticks in body text colour = seen. Accessible names "Waiting", "On your computer", "Delivered", "Read" |
| Quote | above the text: 2px bar in `--text-muted`/`onSurfaceVariant`, writer (600), one line of the text |
| Photo | fills the bubble with 3px margin, radius 13 desktop, 10 Android; longest side 280; keeps w:h from the message before it is loaded; `thumb` until then |
| File | row in the bubble: file icon tile, name (one line), size; at its end: download, progress ring with stop, or check |
| Voice | play/pause icon button, progress line, `m:ss` |
| Reaction | pill at the lower edge overlapping by 10: `elevated` fill, hairline; both emoji side by side |
| Only 1–3 emoji | no bubble, 40px/sp |
| Day | present centred label |
| Composer | one field with hairline: attach button inside at its start; emoji (desktop) and microphone at its end; when there is text the microphone becomes the present send button |
| Recording | the composer's content is replaced: red dot, time, "Slide to cancel" (Android) or a trash button (desktop), then send |
| Talk strip | directly above the composer, full width, `chrome` fill, one divider at its top: state words, level line, hold button 48 high, close icon. On air: the state words in `--status-warn`/`warning`, nothing else coloured |

---

## Slice 1 — Version, protocol document, test vectors

Contract: K1–K7.

**Files and symbols**

| Path | Action | Symbols / sections |
|---|---|---|
| `VERSION`, `linux/CMakeLists.txt`, `desktop/package.json`, `android/app/build.gradle.kts` | edit | version `3.0.0`; `versionCode` = present + 1 |
| `icm/docs/nearby-services.md` | edit | C2 table, C4, C6; new `## C11 — sync`, `## C12 — People` |
| `.blocks/person-vectors.py`, `.blocks/INDEX.md` | create, edit | block `person-vectors` |
| `tests/fixtures/person-cards.json` | create | output of the block |

**Edit instructions**

1. Set the four version values; run `node --test tests/version.test.mjs`.
2. In `nearby-services.md` replace C4 by K2, K3, K4; add C11 = K6 and C12 = K1; in C6 add K7; in the C2 table change the row `chat` to `turned away (invalid) | let in | ask once, then remembered for the
   person`, and add the row `sync`: `let in | unpaired | unpaired`. Keep the text of K-sections; drop only what is about local files.
3. `person-vectors.py`: params `--write`; signs with the `openssl` command line from two fixed secrets (32 bytes `01…01` and `02…02`), and writes
   `{"valid":[{"card","peer","person"}],"moved":[{"card","old","new"}],"invalid":[{"card","peer","why"}]}`. Invalid ones: changed name, peer not in `devices`, unsorted devices, 65 devices, wrong `was` signature,
   key not on the curve, name with a line break, upper-case hex. Without `--write` it verifies the fixture with `openssl` and prints `{"ok":true,"valid":n,"invalid":m}`.

**Do not touch** — code under `linux/src`, `android/app/src`, `desktop/src`; `site/`.

**Verification**

```bash
node --experimental-default-type=module --test tests/version.test.mjs && python3 .blocks/person-vectors.py && python3 -I icm/_tools/links.py
```

Pass when: exit 0, `"ok": true`, `0 broken`.

**Line cap**: `nearby-services.md` is a doc, no cap. **Rollback**: `git checkout -- .` before the commit.

## Slice 2 — Logo and icons

The owner's choice stands in the line `Logo:` of `icm/_archive/runs/2026-12-27-lightsout/02-plan/logo/CHOICE.md`; without that file use `lightsout-b-lights-out.svg`.

**Files and symbols**

| Path | Action | Symbols |
|---|---|---|
| `web/icon.svg`, `web/icon-512.png`, `web/icon-180.png`, `web/favicon-32.png`, `assets/ghostdesk-icon.png` | replace | the chosen drawing |
| `linux/packaging/ghostdesk-tray.svg` | replace | one colour, 22 units: ghost outline with the lantern as a hole |
| `android/app/src/main/res/drawable/ic_launcher.xml`, `tv_banner.xml` | replace | |
| `site/index.html` | edit | the inline logo `<svg>` in the header; a short section `id="next" data-after="2.5.1"` (`tests/site.test.mjs` wants it once the version is raised) |
| `.blocks/icon-render.py`, `.blocks/INDEX.md` | create, edit | block `icon-render` |

**Edit instructions**

1. `icon-render.py`: `--svg FILE --out DIR --sizes 512,180,32` renders PNGs with headless Chrome (`find_chrome`, as `desktop-shots.py`) with a transparent page; for size 32 it removes the halo circle and
   scales the ghost by 1.15 round the centre. Prints `{"files":[…]}`.
2. `web/icon.svg`: the drawing on its dark tile, ids prefixed `lo-`, no `<text>`. PNGs from the block. `assets/ghostdesk-icon.png` = the 512 picture.
3. `ic_launcher.xml`: background and foreground of an adaptive icon in `mipmap-anydpi-v26` is **not** introduced; keep one vector as today: first path `M0,0H96V96H0Z` in `#111113`, then the drawing in a group scaled 0.72 round
   (48, 48), so that a round mask cuts nothing. Gradients as `aapt:attr`. `tv_banner.xml`: the same drawing left, the word `Lightsout` as paths right.
4. Look at all sizes on `#111113`, `#fafafa` and a photo.

**UI** — Sibling: the present icon · Recipe: none · Components: none. Colours of the logo are the exception of `icm/_rules/14-mascot.md` §Colours.

**Do not touch** — `web/ghost.js`, `ui/ghost/`: the mascot in the app keeps its moods.

**Verification**

```bash
python3 .blocks/icon-render.py --svg web/icon.svg --out dist/icons --sizes 512,180,32 && xmllint --noout web/icon.svg linux/packaging/ghostdesk-tray.svg && (cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew -q :app:processDebugResources) && node --experimental-default-type=module --test tests/site.test.mjs
```

Pass when: exit 0. **Rollback**: `git checkout -- web assets linux/packaging android/app/src/main/res site`.

## Slice 3 — Visible name Lightsout

**Files and symbols**: every file that `git grep -lE '\bGhostDesk\b' -- android/app/src/main desktop/src linux/src linux/packaging web scripts install.sh README.md SECURITY.md` lists, in string literals, resources and prose only; plus:

| Path | Action | Symbols |
|---|---|---|
| `tests/name.test.mjs` | create | test `the old name is only in technical words` |
| `linux/packaging/deb/build-deb.sh` | edit | link `/usr/bin/lightsout` → `ghostdesk`; package `Description` |
| `linux/packaging/deb/build-desktop-deb.sh`, `linux/packaging/*.desktop` | edit | `Name=Lightsout`, `GenericName=Chat and remote desktop`; `Keywords` keeps `ghostdesk` and gets `lightsout;chat;` |
| `desktop/package.json` | edit | `productName`: `Lightsout`, `description` |

**Edit instructions**

1. Replace the word `GhostDesk` by `Lightsout` where a person can read it: labels, titles, notifications, tray, CLI output, `strings.xml`, `web/i18n.js`, `web/i18n/**`, `desktop/src/ui/words/*.json`, manifest, page titles, README.
   In every language the name is `Lightsout`, untranslated; look at each changed French, German, Korean and Japanese sentence for its article or particle.
2. Leave as they are: identifiers, class and file names, packages, CSS names, `window.GhostDeskAndroid`, `window.ghostdesk`, `X-GhostDesk-Local`, environment variables, `GhostDesk Remote` (Bluetooth name: paired hosts
   know it), Wi-Fi names `GhostDesk-…`, NetworkManager connections, PipeWire `node.name`, the DNS-SD instance `GhostDesk <id>`, `User-Agent`, KDF and HKDF words, release file names, unit names, tests about those words.
3. `NearbyWire`/`tr_nearby_wire.c`: the fallback display name of a nameless device becomes `Lightsout`; a peer's own name is never changed.
4. The refusal sentence "Update GhostDesk on <name>." becomes "Update the app on <name>."
5. `tests/name.test.mjs`: runs the `git grep` above, skips lines that match the list in 2 (an array `TECHNICAL` of regular expressions with a comment each), and expects none left.

**UI** — Sibling: each present screen · Recipe: unchanged · Components: unchanged. State to look at: the longest title on 420px and on the phone.

**Do not touch** — `windows/`, `site/` (slice 19), `icm/_archive/`, wire formats.

**Verification**

```bash
node --experimental-default-type=module --test tests/*.test.mjs && cmake --build linux/build-full && ctest --test-dir linux/build-full --output-on-failure -j4 -R 'cli|notify|tray|service|nearby_wire' && (cd desktop && bun run types && bun test) && (cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew -q :app:testDebugUnitTest)
```

Pass when: every command exits 0. This slice touches more than 10 files because it is one word. **Rollback**: `git checkout -- .`.

## Slice 4 — Linux: person key and card

Contract: K1.

| Path | Action | Symbols |
|---|---|---|
| `linux/src/nearby/tr_person.h`, `tr_person.c` | create | below |
| `linux/tests/test_person.c`, `linux/CMakeLists.txt` | create, edit | `test_person`; add `src/nearby/tr_person.c` after each of the six lines `src/nearby/tr_nearby_friends.c` |

**Edit instructions**

1. Public interface, all safe from any thread:

```c
#define TR_PERSON_WAS_MAX 4
typedef struct { char key[131], to[131], sig[145]; } tr_person_was_t;
typedef struct {
    char id[TR_NEARBY_ID_LEN + 1], key[131], name[64], sig[145];
    int64_t at;
    char devices[64][TR_NEARBY_ID_LEN + 1]; size_t count;
    tr_person_was_t was[TR_PERSON_WAS_MAX]; size_t was_count;
} tr_card_t;
bool tr_card_parse(const tr_jv_t *v, tr_card_t *out);          /* form, signature, every `was` */
bool tr_card_names(const tr_card_t *c, const char *device_id);
void tr_card_json(tr_jb_t *jb, const tr_card_t *c);            /* writes the object */
bool tr_card_replaces(const tr_card_t *next, const tr_card_t *stored); /* the rule of K1 */
typedef struct tr_person tr_person_t;
tr_person_t *tr_person_open(const char *dir, const char *own_id);
void tr_person_close(tr_person_t *p);                          /* wipes the secret */
void tr_person_card(tr_person_t *p, tr_card_t *out);
bool tr_person_refresh(tr_person_t *p, const char *name, const char (*paired)[TR_NEARBY_ID_LEN + 1], size_t count); /* true: a new card */
bool tr_person_drop(tr_person_t *p, const char *device_id);    /* new key, signed move, new card */
bool tr_person_renew(tr_person_t *p);                          /* another account */
bool tr_person_allow(tr_person_t *p, const char *device_id);   /* paired again */
bool tr_person_dropped(tr_person_t *p, const char *device_id);
/* sync (K6): the caller wipes the whole struct */
typedef struct { char id[TR_NEARBY_ID_LEN + 1]; uint32_t n; } tr_person_drop_t;
typedef struct {
    char id[TR_NEARBY_ID_LEN + 1], secret[65]; int64_t since; uint32_t gen;
    tr_person_was_t was[TR_PERSON_WAS_MAX]; size_t was_count;
    tr_person_drop_t dropped[64]; size_t dropped_count;
    char devices[64][TR_NEARBY_ID_LEN + 1]; size_t count;
} tr_person_share_t;
void tr_person_share(tr_person_t *p, tr_person_share_t *out);
bool tr_person_stays(const tr_person_share_t *ours, const char *id, int64_t since, uint32_t gen); /* whose key stays */
/* The other side's key stays. False, with nothing changed, unless `theirs` really wins. */
bool tr_person_adopt(tr_person_t *p, const tr_person_share_t *theirs);
/* Ours stays, or both are the same: unites the lists; a new key when a removal was news. `theirs->secret` is ignored. */
bool tr_person_unite(tr_person_t *p, const tr_person_share_t *theirs);
```

2. Use OpenSSL `EVP_PKEY` with group `prime256v1`; check the point with `EVP_PKEY_public_check`. Hex must be lower case. Buffers with the secret end with `OPENSSL_cleanse`.
3. A failed write returns false and leaves the old state, as `commit()` in `tr_nearby_friends.c` does.
4. `test_person.c`: every entry of `tests/fixtures/person-cards.json`; refresh with the same set gives no new card; drop changes the id and the new card proves the old key; after two more drops the last card still proves the first key; adopt of an older key; a
   damaged file is set aside; file mode 0600.

**Do not touch** — `tr_nearby_account.c`, `tr_nearby_identity.c`, `tr_nearby_trust.c`.

**Verification**

```bash
cmake -S linux -B linux/build-full && cmake --build linux/build-full && ctest --test-dir linux/build-full -R '^test_person$' --output-on-failure
```

Pass when: `1 tests passed, 0 tests failed out of 1`. **Caps**: `tr_person.c` ~420; if over 480 move card functions to `tr_card.c`. Imports: `tr_json`, `tr_settings`, OpenSSL; nothing from `services/`.
**Sync**: none (slice 19). **Rollback**: delete the new files, restore `CMakeLists.txt`.

## Slice 5 — Linux: chat store by person

Contract: K5.

| Path | Action | Symbols |
|---|---|---|
| `linux/src/services/gd_chat_store.h`, `.c` | edit | `gd_chat_state_t` gets `GD_CHAT_SEEN` after `GD_CHAT_DELIVERED`; `gd_chat_msg_t` new fields; `gd_chat_log_add`, `gd_chat_log_merge`, `gd_chat_log_set`, `gd_chat_msg_json`, `gd_chat_msg_parse` |
| `linux/src/services/gd_chat_contacts.h`, `.c` | create | `gd_contact_t`, `gd_contacts_t` |
| `linux/tests/test_chat_store.c`, `linux/tests/test_chat.c`, `linux/CMakeLists.txt` | create, edit | move `test_store` here and extend it |

**Edit instructions**

1. `gd_chat_msg_t` gets `kind` (enum `GD_KIND_TEXT, _FILE, _VOICE, _REACT, _ASK`), `reply[33]`, `gd_chat_file_t *file` (fields of K2), `int64_t sort`, `uint64_t c`, `bool told, gone, lost, held`. The text rules per kind are K2.
2. The number `c` comes from a `uint64_t *clock` that the log gets at `gd_chat_log_load(dir, device, clock, log)`; loading raises `*clock` to the largest one seen, then numbers lines without one.
3. `gd_chat_log_merge(dir, log, const gd_chat_msg_t *m, bool *changed)`: K6 "Merge of a message", insertion by (`sort`, `id`) with a binary search. `gd_chat_log_set(dir, log, index)`: new number, whole file by way of a new file.
   Appending at the end still appends one line; anything else rewrites.
4. `gd_contacts_open(dir, own_id)`, `_find`, `_get` (makes one), `_changed(contact)` (raises `ver`, sets `dev`, `c`), `_merge(record, *changed)`, `_join(from, to)`, `_save`, `_epoch`, `_clock`; at most 256 contacts: beyond that the oldest
   one without messages, not blocked and not accepted goes; else false.
5. The move from version 1 as K5 says, after copying `chat/` to `chat.before-3/`, run once in `gd_contacts_open`, with the list of paired ids as argument; a failure in the middle leaves `contacts.json` unwritten, so it runs again.
6. Tests: lines of version 1 load; order and trim; merge twice changes nothing; state never falls; `gone` empties; joining two logs; the move incl. `own/`; a cut last line; a full store.

**Do not touch** — `gd_chat.c` beyond the calls whose signature changed; the wire.

**Verification**

```bash
cmake -S linux -B linux/build-full && cmake --build linux/build-full && ctest --test-dir linux/build-full -R '^test_chat(_store)?$' --output-on-failure
```

Pass when: `100% tests passed`. **Caps**: `gd_chat_store.c` would pass 500: put parsing and JSON of a message into `gd_chat_msg.c` (~250). **Rollback**: restore the listed files.

## Slice 6 — Linux: chat wire version 2

Contract: K1, K2, K3 (without media and fetch), K4, K5.

| Path | Action | Symbols |
|---|---|---|
| `linux/src/services/gd_chat.c`, `gd_chat_internal.h` | edit | `judge`, `on_open`, `on_packet`, `gd_chat_new`; threads by contact |
| `linux/src/services/gd_chat_deliver.c` | create | `gd_chat_deliver`, `flush`, `acknowledged`, `seen`, `gd_chat_devices_changed` |
| `linux/src/nearby/tr_nearby.h`, `tr_nearby.c` | edit | `tr_nearby_person(n)`, `tr_nearby_set_welcome_hook` |
| `linux/src/nearby/tr_nearby_service.c` | edit | the check of `who` for the service `chat` |
| `linux/src/host/tr_host_nearby.c` | edit | open and close `tr_person_t`; refresh on pairing changes, drop on unpair, allow on `Pair again`, renew on account change |
| `linux/tests/test_chat.c` | edit | |

**Edit instructions**

1. `thread_t` is found by contact id; `gd_chat_contact_of(c, device_id)` gives the contact whose card names the device, else the contact with that id. All own devices give none.
2. Opening: `args` of K3 built with `tr_card_json`; `judge` reads `ask->args`, puts its own `args` in `answer_args`. `on_open` stores a better card (`tr_card_replaces`), joins (K5), remembers per channel whether it is version 2.
3. `gd_chat_deliver(c, thread)`: for every device in reach that belongs to the contact: over its open channel, else ask for one, once. `flush` skips `gone`; a version 1 channel gets only `text` without `reply`.
4. `seen` is sent after `flush` finds nothing to send and at each `mark_read`.
5. The welcome hook: `bool (*fn)(void *user, const char *device_id)`, set by the chat, true for a device on the stored card of a person one of whose devices is a friend. `tr_nearby_service.c` asks it only when `who` is `paired` and the
   service is `chat`; no lock of the engine is held during the call.
6. Tests with three sides (A phone, B, A2 computer): version 1 peer; one conversation for two devices of B; no answer to an own device; the same message by two devices stored once and acknowledged twice; block holds for the second device; `paired` lets the second device chat and refuses it `walkie`; seen comes back.

**Do not touch** — `tr_nearby_friends.c`, the services `remote`, `folder`, `av`, `cast`, `screen`.

**Verification**

```bash
cmake --build linux/build-full && ctest --test-dir linux/build-full -R '^test_(chat|chat_store|nearby.*|host_nearby|host_hub)$' --output-on-failure -j4
```

Pass when: `100% tests passed`. **Caps**: `gd_chat.c` ≤ 420, `gd_chat_deliver.c` ~250. **Rollback**: restore the listed files.

## Slice 7 — Linux: media and large files

Contract: K2, K3, K5 (media), K8 (`chat/file`, `fetch`, `save`).

| Path | Action | Symbols |
|---|---|---|
| `linux/src/services/gd_chat_media.h`, `.c` | create | the folder `chat/media` |
| `linux/src/services/gd_chat_blob.c` | create | `want`, `blob`, `0x70`, `end`, `none` on the chat channel |
| `linux/src/services/gd_chat_fetch.c` | create | large files: serving and fetching |
| `linux/src/services/gd_chat.c`, `gd_chat_internal.h`, `linux/CMakeLists.txt` | edit | hook-up |
| `linux/tests/test_chat_media.c` | create | |

**Edit instructions**

1. `gd_media_begin(dir, sha, size)` → handle writing `<sha>.part` with `O_EXCL|O_NOFOLLOW`, `gd_media_write`, `gd_media_finish` (checks length and SHA-256, renames), `gd_media_drop`; `gd_media_open(sha)` read only and marks as used (`futimens`);
   `gd_media_add(path, out_sha, out_size)` copies a file of at most 1 048 576 bytes; `gd_media_trim(dir, limit, keep(sha))`.
2. A received `file` or `voice` message with small media: store the message in memory, `want`, and only after `finish` add it to the log and `ack`. The next message waits, since the writer sends one at a time.
3. Fetch: `gd_chat_fetch_start(contact, message)`: the device `holder` in reach → `tr_nearby_channel_open` with `fetch`; else state `waiting`, tried again in `gd_chat_devices_changed`. Writing goes through `tr_transfer_begin_upload(…, "downloads", …)`,
   `tr_transfer_finish_upload` and `tr_transfer_abort_upload` of `transfer/tr_transfer.h`, as `save_file()` in `tr_nearby_receive.c` does; they clean the name and find a free one. Needs 64 MiB spare space, else `failed` with `space`. At most 4 at a time.
4. Serving: a thread per fetch reads and sends while `tr_nearby_channel_backlog` < 1 MiB, sleeping 20 ms otherwise.
5. Tests: small file arrives and is acknowledged after the file; wrong hash asked twice, then `lost`; 1 048 577 bytes is an offer; fetch by a stranger, for an unknown id and after the file changed is `missing`; a name `../../x` is saved inside Downloads; trim keeps waiting ones.

**Do not touch** — `tr_nearby_receive.c`, `tr_nearby_send.c`, `linux/src/transfer/`.

**Verification**

```bash
cmake -S linux -B linux/build-full && cmake --build linux/build-full && ctest --test-dir linux/build-full -R '^test_(chat.*|nearby_arrival|nearby|transfer_sanitize)$' --output-on-failure -j4
```

Pass when: `100% tests passed`. **Caps**: each new file ≤ 300. **Rollback**: delete new files, restore edited ones.

## Slice 8 — Linux: history sync service

Contract: K1 (merging), K5, K6.

| Path | Action | Symbols |
|---|---|---|
| `linux/src/services/gd_sync.h`, `.c` | create | `gd_sync_new(services, trust, chat)`, `gd_sync_serve`, `gd_sync_changed` |
| `linux/src/services/gd_sync_store.c` | create | `sync.json`: `{"v":1,"devices":{id:{"epoch","since"}}}` |
| `linux/src/services/gd_chat_sync.c` | create | `gd_chat_records(since, …)`, `gd_chat_merge(record)`, `gd_chat_held(upto)`: with the chat's lock |
| `linux/src/services/gd_services.c`, `.h`, `linux/CMakeLists.txt` | edit | weak symbols and start, as for `gd_link` |
| `linux/src/services/gd_chat.c`, `gd_chat_deliver.c`, `gd_chat_page.c`, `gd_chat_internal.h` | edit | calls of `gd_sync_changed`; hooks for merge and `held` |
| `linux/tests/test_sync.c` | create | |

**Edit instructions**

1. `judge`: OWN and not dropped → let in with the args of K6; else `unpaired`. A removal learned here goes through `tr_nearby_unpair`, after the packet was handled and without a lock. `on_open` does the person step first, then `have`; records only after the person ids are equal.
2. Lock order: chat, then sync; no lock is held while a packet is sent or `gd_services_changed` runs. `gd_sync_changed` is called by the chat after each change and opens at most one channel per own device in reach.
3. A record that breaks K2 or K5 is skipped and counted, never fatal; `since` still moves. A `secret` is accepted only in the first packets of a channel whose relation is OWN and is wiped after use.
4. After a merge: `gd_chat_deliver` for each contact with waiting messages; one notification per contact for new messages, only if their `sort` is within the last hour.
5. Tests: two own devices with different keys end with one, and a contact's stored card follows; histories merge both ways and a second run sends nothing; three own devices in a chain; A writes and leaves, A2 delivers to B, A returns and sees `delivered`; a message to A comes
   to A2 while A is away and is on A after return; clear and block travel; a new epoch sends all again; media follow; a friend asking for `sync` gets `unpaired`; **after A removes X, A2 (which still has the old key and is still paired with X) meets A: the new key stays, A2 has it, X is removed on A2 too and gets neither key nor records; the same when A2 meets X first and A afterwards; `Pair again` lets X back in.**
6. From earlier slices:
   - `tr_person_adopt` and `_unite` block nothing: block each id that `tr_person_dropped` newly reports. The person of the engine is `tr_nearby_person_of`; its setter is `tr_nearby_set_person`.
   - After `gd_contacts_join`, load the logs in memory again. `gd_contacts_merge` removes no messages: apply a raised `cleared` with `gd_chat_log_cut`.
   - A block that arrives by sync calls `gd_chat_files_recheck`.
   - `seen` for a message that two devices sent reaches only the one that hears first; the merge of the higher state carries it.
   - `gd_chat.c` is at 482 of 500 lines: new chat code goes to `gd_chat_sync.c`.

**Do not touch** — wire of `chat`.

**Verification**

```bash
cmake -S linux -B linux/build-full && cmake --build linux/build-full && ctest --test-dir linux/build-full -R '^test_(sync|chat.*|person|service)$' --output-on-failure -j4
```

Pass when: `100% tests passed`. **Caps**: `gd_sync.c` ≤ 400. **Rollback**: delete new files, restore edited ones.

## Slice 9 — Linux: voice messages, live talk, hub API

Contract: K2 (voice), K7, K8.

| Path | Action | Symbols |
|---|---|---|
| `linux/src/services/gd_chat_voice.h`, `.c` | create | record and play on a thread with a 20 ms clock (`gd_tick.h`), `gd_walkie_sound_*`, `gd_voice_*` |
| `linux/src/services/gd_chat_page.c`, `gd_chat_actions.c` | edit, create | state and actions of K8 |
| `linux/src/services/gd_walkie.c`, `gd_walkie_channel.c`, `gd_walkie_page.c`, `gd_walkie_internal.h` | edit | `direct` |
| `linux/src/host/tr_host_hub.c` | edit | `GET chat/media/…` as `screen/picture/` |
| `linux/src/services/gd_chat_internal.h`, `linux/CMakeLists.txt` | edit | hook-up |
| `linux/tests/test_walkie.c`, `test_chat.c`, `test_host_hub.c`, `tests/hub-chat.test.mjs` | edit | |

**Edit instructions**

1. Recording: refused while the walkie-talkie records or without libopus ("Voice messages need libopus on this computer."); stops by itself at 5 minutes and stays ready to send; under 0.5 s nothing is sent; sent as K2 `voice` through `gd_media_add`.
2. Playing: one at a time; a walkie talk pauses it; packets longer than 400 bytes or that do not decode are skipped.
3. Actions and state exactly as K8; unknown contact → 404 "This chat is no longer here."; a file that cannot be read → 400 "This file cannot be read."; a version 1 contact → 409 "Update the app on <name>'s device."
4. `chat/file`: at most 1 048 576 bytes → media; larger → offer with this device as `holder` and an entry in `offers.json`. `mime` from the caller only if it has the form of K2, else `application/octet-stream`. `thumb` is checked for size and JPEG start bytes.
5. Media route: the first bytes must fit the type; `Content-Type` from the list in K8, `Cache-Control: no-store`; the lock is not held while sending.
6. `gd_walkie_state`: `channel` gets `"direct":contact id or ""`. `judge` of the walkie-talkie: with `direct` true use the contact's `talk` (`gd_chat_talk_of(chat, device_id)`), before the check of `w->on`. `gd_walkie_direct(contact)` as K7; the pending entries get `bool direct`.
7. Tests: state folds reactions; 1000 messages with `limit`; media route refuses an HTML file named `x.png`, a foreign `Host` and a missing key; `direct` with ask, on, off; the second device's invitation ends.
8. From earlier slices: `gd_chat_page.c` already holds `chat/file`, `save`, `fetch` and `fetch-stop` (slice 7) and has 359 lines: move the actions to `gd_chat_actions.c` to meet the cap, and check them against steps 3 and 4 instead of writing them again. The state still lacks `fetches`, `here` and `saved`.

**Do not touch** — C6 packets, floor rules.

**Verification**

```bash
cmake -S linux -B linux/build-full && cmake --build linux/build-full && ctest --test-dir linux/build-full -R '^test_(chat.*|walkie.*|voice|host_hub|sync)$' --output-on-failure -j4 && node --experimental-default-type=module --test tests/hub-chat.test.mjs
```

Pass when: all pass. **Caps**: `gd_chat_page.c` ≤ 250, `gd_chat_actions.c` ≤ 350. **Rollback**: restore the listed files.

## Slice 10 — Android: person and store

Contract: K1, K5. The Kotlin twins of slices 4 and 5; behaviour and tests are the same, sentence by sentence.

| Path | Action | Symbols |
|---|---|---|
| `A/nearby/PersonCard.kt` | create | `PersonCard` (`@Serializable`), `PersonCard.parse(JsonObject): PersonCard?`, `names(id)`, `replaces(stored)` |
| `A/nearby/Person.kt` | create | `Person(folder, ownId)`: `card: StateFlow<PersonCard>`, `refresh`, `drop`, `renew`, `parted(id, why)`, `allow`, `share`, `adopt`, `united` |
| `A/chat/ChatStore.kt`, `A/chat/ChatMessage.kt`, `A/chat/ChatContacts.kt` | edit, create, create | `ChatMessage` with the fields of K5, `ChatKind`, `ChatFile`; `ChatLog.merge`; `ChatContacts` |
| `android/app/src/test/java/com/ghostdesk/android/PersonTest.kt`, `ChatStoreTest.kt`, `ChatTest.kt` | create, create, edit | |

**Edit instructions**

1. `java.security` with `secp256r1`, `SHA256withECDSA`; the key is made in software (it must be shared), not in the Android Keystore. Check that a point is on the curve before use.
2. `ChatState` gets `SEEN` (`"seen"`) after `DELIVERED`; the rule in `ChatLog.parse` that compares with `DELIVERED` becomes `state <= SEEN`.
3. Reading keeps `ignoreUnknownKeys`; a file of version 1 is moved as K5 says, with `NearbyTrust.devices` as the paired list.
4. `PersonTest` reads `tests/fixtures/person-cards.json` the way `NearbyAccount`'s test reads its fixture.
5. `parted` is `tr_person_parted`: `HERE` and `LEFT` drop, `THERE` (this phone was removed) renews and drops nobody, `ACCOUNT` does nothing. `renew` sets `since` = max(now, old `since` + 1).

**Do not touch** — `NearbyIdentity.kt`, `NearbyTrust.kt`, screens.

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest --tests '*PersonTest' --tests '*ChatStoreTest' --tests '*ChatTest')
```

Pass when: `BUILD SUCCESSFUL`. **Caps**: every file ≤ 350. **Rollback**: restore the listed files.

## Slice 11 — Android: wire, media, large files

Contract: K2, K3, K4, K5. The twins of slices 6 and 7.

| Path | Action | Symbols |
|---|---|---|
| `A/chat/ChatService.kt` | edit | contacts, version 2, `send(contact, text, reply)`, `react`, `remove`, `setTalk` |
| `A/chat/ChatDelivery.kt`, `ChatMedia.kt`, `ChatBlobs.kt`, `ChatFetch.kt` | create | as `gd_chat_deliver.c`, `gd_chat_media.c`, `gd_chat_blob.c`, `gd_chat_fetch.c` |
| `A/chat/ChatPhotos.kt` | create | `prepare(uri): PreparedPhoto` |
| `A/nearby/NearbyHub.kt`, `NearbyServices.kt` | edit | `person`; `welcomes` for the service `chat` |
| `A/nearby/NearbyWireAccess.kt`, `NearbyAccess.kt`, `NearbyReceive.kt`, `NearbyPairer.kt` | edit | `left` in the `unpair` message (K1) |
| `A/nearby/NearbyNotifications.kt`, `NearbyService.kt` | edit | chat notification by contact; pictures named "Photo", voice "Voice message" |
| `android/app/src/test/java/com/ghostdesk/android/ChatTest.kt`, `ChatMediaTest.kt` | edit, create | |

**Edit instructions**

1. `ChatThread` gets `online`, `devices`, `v2`, `talk`; `ChatScreen` and `ChatListScreen` keep compiling with contact ids (looks change in slice 17). `NearbyHub.kt` has 499 lines: move the chat set-up into `A/chat/ChatHub.kt` (`createChat(...)`) first.
2. `ChatPhotos.prepare`: `BitmapFactory` with `inJustDecodeBounds`, then `inSampleSize`, longest side 1600, EXIF turn applied, JPEG quality 82, then 70, 55, 40 until ≤ 1 048 576 bytes; `thumb` longest side 160, quality 50, ≤ 12 288 bytes. Not a picture → sent as a file.
3. Offers: `takePersistableUriPermission` when the grant allows it; otherwise the offer lasts until the app ends, and later answers `missing`.
4. Saving through `NearbyStorage.create`. A fetch keeps `NearbyService` running (`NearbyNeeds.busy`).
5. Tests as in slices 6 and 7, plus: all file and network work off the main thread.
6. Raise `PROMPT_ARGS_MAX` (1024 in `NearbyServices.kt`) to 8192, as slice 6 did on Linux. A person card does not fit in 1024 bytes, so strangers' cards would be refused.
7. Add `"missing"` to the known reasons in `NearbyWire.kt`, as slice 7 did in `tr_nearby_wire.c`, or a fetch waits instead of failing.
8. Blocking a contact, from the chat or from the nearby request, ends what is being sent to it or fetched from it.
9. `unpair` (K1): `applyAccount` sends `"left":true`, `NearbyHub.unpair` does not. Received with it → `person.parted(id, LEFT)`, without it → `THERE`; `NearbyHub.unpair` → `HERE`. Then `refresh` with the
   devices still paired. Without `left` from the phone, signing out there makes a computer another person. Test: both forms, and that a removed phone drops nobody.

**Do not touch** — `NearbyTransfer.kt`, the other services.

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:assembleDebug) && python3 -I icm/_tools/check_caps.py
```

Pass when: `BUILD SUCCESSFUL`, `0 violations`. **Rollback**: restore the listed files.

## Slice 12 — Android: sync, voice, live talk

Contract: K2 (voice), K6, K7. The twins of slices 8 and 9.

| Path | Action | Symbols |
|---|---|---|
| `A/chat/SyncService.kt`, `SyncStore.kt` | create | service `sync` |
| `A/chat/ChatVoice.kt` | create | `record(contact)`, `finish(send)`, `play(message)`, `state: StateFlow<VoiceState>` on `WalkieAudio` and `WalkieCodec` |
| `A/walkie/WalkieService.kt`, `WalkieLine.kt` | edit | `direct(contact)`; `judge` with `direct` |
| `A/nearby/NearbyHub.kt`, `A/chat/ChatHub.kt` | edit | registration; `sync.changed()` on chat changes and in `mergeDevices` |
| `android/app/src/test/java/com/ghostdesk/android/SyncTest.kt`, `WalkieTest.kt` | create, edit | |

**Edit instructions**

1. `SyncService.quietMs` = 15 000. With `receiveInBackground` the service also runs without the app on screen; nothing new wakes the phone.
2. Sending: `ChatService.send` calls `sync.changed()` before it looks for the other person, so that a phone that leaves at once has handed the message on first.
3. `ChatVoice`: only while the app is on screen; `RECORD_AUDIO` is asked by the screen; without `codec.available` `canRecord` is false.
4. Tests: the list of slice 8 and of slice 9 that is not about the hub.
5. A removal learned by `sync` goes through `NearbyHub.unpair`, so the removed device is told without `left`. Test it with the third device away while the removed one hears of it, in both orders (`told` in `test_sync.c`).

**Do not touch** — `WalkieRoom.kt`, `JitterBuffer.kt`.

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:lintDebug) && python3 -I icm/_tools/check_caps.py
```

Pass when: `BUILD SUCCESSFUL`, `0 violations`. **Rollback**: restore the listed files.

## Slice 13 — End-to-end check across both

| Path | Action | Symbols |
|---|---|---|
| `.blocks/nearby-e2e.py`, `.blocks/INDEX.md` | edit | `--chat`: hosts `alice-pc`, `alice-laptop`, `bob-pc` |
| `android/app/src/test/java/com/ghostdesk/android/NearbyInteropTest.kt` | edit | `chatThroughTheComputer` |

**Edit instructions**

1. `--chat`, through `POST /api/hub/*` with the local key: accounts for Alice on two hosts; Bob friend of `alice-pc` only. Stop Bob; write from the laptop; wait for `held`; stop the laptop; start Bob; Bob has it once; start the laptop: `delivered`. Bob answers while the laptop is
   off; it is there after its start. A 1 048 576-byte file arrives by itself; one byte more is an offer and is fetched only while its holder runs. The two hosts of Alice list no chat with each other.
2. `chatThroughTheComputer`: the Android code as Alice's phone, `alice-pc` a real host, a second Android peer as Bob: the same story with a photo.
3. The block's file is at 466 lines: put the chat part into `.blocks/nearby_e2e_chat.py`, imported, with a header that says it is part of `nearby-e2e`.

**Verification**

```bash
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless && python3 .blocks/nearby-e2e.py --bin linux/build-headless/ghostdesk-cli --chat && JAVA_HOME=/home/faycal/Android/jdk python3 .blocks/nearby-e2e.py --bin linux/build-headless/ghostdesk-cli --android
```

Pass when: both print an object without `error` and exit 0. **Do not touch** — product code: a fault found here is `fail: slice 13 — <what>`. **Rollback**: restore the listed files.

## Slice 14 — Desktop: bridge and types

Contract: K8.

| Path | Action | Symbols |
|---|---|---|
| `desktop/src/shared/state.ts`, `api.ts` | edit | `ChatMessage`, `ChatFile`, `Thread`, `Services.chat`; the calls of K8 |
| `desktop/src/main/calls.ts`, `host.ts`, `main.ts`, `system.ts` | edit | builders; `fetchMedia`; `sendPhoto`; `linkOf` |
| `desktop/src/preload/preload.ts` | edit | `media(contact, message)`, `sendPhoto(contact, bytes, info)` |
| `desktop/src/shared/hub/chat-model.js`, `desktop/src/ui/web.ts` | edit | `tickOf(message)`, `onlyEmoji(text)`, `sizeText(bytes)`, `lengthText(ms)` |
| `desktop/test/host.test.ts`, `sample-state.json`, `fakeHost.ts`, `tests/hub-chat.test.mjs` | edit | |

**Edit instructions**

1. Call names: `chatFile(id, path, text, info)`, `chatReact`, `chatRemove`, `chatFetch`, `chatFetchStop`, `chatSave`, `chatRecord(id, on, send)`, `chatPlay`, `chatTalk`, `walkieDirect`; `chatOpen(id, limit?)`, `chatSend(id, text, reply?)`. Each value is checked as in the present builders.
2. `fetchMedia` refuses more than 1 048 576 bytes and anything whose first bytes are not JPEG, PNG, WebP or GIF; the page makes a `blob:` address of it. The content policy stays as it is.
3. `sendPhoto`: at most 1 048 576 bytes starting `FF D8 FF`; written as `photo.jpg` into a new folder `mkdtemp(app.getPath('temp')/lightsout-)`, mode 0600, sent by `chat/file`, then deleted in `finally`.
4. `onlyEmoji`: 1–3 graphemes by `Intl.Segmenter`, each `\p{Extended_Pictographic}` or a flag. `sample-state.json`: one contact with every kind of message and every tick, one version 1 contact, one blocked.

**Do not touch** — `window.ts` policy, `keyPath`, the calls of other features.

**Verification**

```bash
(cd desktop && bun run types && bun test test/host.test.ts test/chat.test.tsx) && node --experimental-default-type=module --test tests/hub-chat.test.mjs
```

Pass when: exit 0. **Rollback**: restore the listed files.

## Slice 15 — Desktop: conversation and composer

Contract: K9, and K8 for the names.

| Path | Action | Symbols |
|---|---|---|
| `desktop/src/ui/parts/Avatar.tsx`, `parts/Popover.tsx`, `parts/Icon.tsx`, `theme/parts.css` | create, create, edit, edit | `Avatar`; `Popover`; paths `attach`, `smile`, `clock`, `tick`, `ticks`, `reply`, `photo` |
| `desktop/src/ui/chat/ChatList.tsx`, `Thread.tsx`, `chat.css` | edit | |
| `desktop/src/ui/chat/Bubble.tsx`, `Media.tsx`, `Composer.tsx`, `EmojiPicker.tsx`, `photo.ts` | create | |
| `desktop/src/ui/devices/{DevicePage,Activity,DeviceList}.tsx`, `deviceModel.ts`, `desktop/test/devices.test.tsx` | edit | where a device leads to a chat |
| `web/emoji.json` | create | 8 groups, 30–40 emoji each: `[{"id":"faces","list":["😀",…]}]` |
| `desktop/src/ui/words/*.json`, `web/i18n.js`, `web/i18n/hub/*.json` | edit with `i18n-add` | strings below |
| `desktop/test/chat.test.tsx`, `icm/docs/ui-kit.md` | edit | rows `Avatar`, `Popover`, `EmojiPicker` |

**UI**

- Sibling: `chat/Thread.tsx` as it is now, and `chat/ChatList.tsx` · Recipe: Conversation, List
- Components: `PageHead`, `Avatar`, `IconButton`, `Menu`, `Empty`, `Dialog`, `Badge`, `Row` (gets the optional prop `lead?: ReactNode`, which replaces the tile), `Popover` (the present `.menu` box, for reactions and emoji)
- List row: `Avatar` with presence; name; "You: " + text, or an icon of 14 with "Photo", the file name, "Voice message 0:12"; time and unread at the end. Own devices are not in either section
- Bar: `Avatar`, name, "Online" or "Offline"; `IconButton radio` "Talk live" (slice 16), `Menu`: "Talk live: ask / let in / off" as `Dialog` with `Choice`, "Clear history", "Block"
- On pointer over or focus in a bubble: `IconButton smile` and `Menu` (Reply, Copy, Save, Delete) beside it at 28px, target 44; the same menu by the context-menu key. Reactions offered: 👍 ❤️ 😂 😮 😢 🙏
- New strings: `desk.photo` "Photo", `desk.voiceMessage` "Voice message", `desk.attach` "Attach", `desk.emoji` "Emoji", `desk.reply` "Reply", `desk.react` "React", `desk.sendAsFile` "Send as file", `desk.recordVoice` "Record a voice message",
  `desk.throwAway` "Throw away", `desk.held` "On your computer", `desk.read` "Read", `desk.waitingDevice` "Waiting for {name}'s device", `desk.lostMedia` "No longer available", `desk.updateTheirs` "Update the app on {name}'s device.",
  `desk.deleteMessage` "Delete this message?", `desk.deleteMessageText` "It is deleted on your devices only.", `desk.older` "Show older messages"
- States: empty chat (present one); loading photo (its thumb at full place); lost media; offer waiting, running, failed; blocked (composer disabled, sentence above); host gone (present page); 60-character name; nine languages

**Edit instructions**

1. `Thread.tsx` keeps `ThreadPage` and the list of messages; `Bubble.tsx` draws one message by `kind`; `Media.tsx` holds `Photo`, `FileRow`, `VoiceRow`. A photo opens in the present picture viewer styles of `screen/zoom.ts` inside `Dialog` `Frame` with class `photoView`; Escape closes.
2. `photo.ts`: `createImageBitmap`, canvas, longest side 1600, JPEG 0.82 then lower until ≤ 1 MB, `thumb` as slice 11. Paste and drop of one or more files: pictures as photos, others by `bridge().pathOf`. More than 10 at once: the first 10 and a `say()` about it.
3. Enter sends, Shift+Enter breaks the line, Escape leaves a quote; the draft and the quote survive a change of chat. A failed send puts the text back.
4. The list scrolls to the end only when it was there; else a round `IconButton down` with the count of new messages. "Show older messages" asks for 100 more and keeps the place.
5. A device leads to its person's chat: the contact whose `devices` hold its id, else the id itself. An own device has no Chat tile, no unread badge and no chat line under "Now".
6. `react` messages are never bubbles. Tests: every kind renders; hostile file name and text stay text; ticks have names; no `href`; own devices absent.

**Do not touch** — `parts/Dialog.tsx` behaviour, other pages, content policy.

**Verification**

```bash
(cd desktop && bun run types && bun test && bun run build) && node --experimental-default-type=module --test tests/i18n.test.mjs tests/hub-chat.test.mjs && python3 .blocks/desktop-shots.py --out dist/shots/chat --steps desktop/test/shots-chat.json && python3 -I icm/_tools/check_ui.py --base main --tokens web/tokens.css site/index.html
```

(`desktop/test/shots-chat.json` is made here: list, conversation, photo open, emoji picker, quote, recording, blocked.) Pass when: exit 0, no page errors, no overflow, no small targets, `"ok": true`, and the pictures were compared with the sibling's (rule 15 §7).
**Caps**: each `.tsx` ≤ 250. **Rollback**: restore the listed files.

## Slice 16 — Desktop: talk strip, channels, tabs

Contract: K7, K9.

| Path | Action | Symbols |
|---|---|---|
| `desktop/src/ui/nav.ts`, `shell/Rail.tsx`, `shell/Shell.tsx` | edit | `TABS` = `chats, devices, folders, settings`; `START.tab` = `chats`; `Place.channels: boolean` |
| `desktop/src/ui/chat/TalkStrip.tsx` | create | |
| `desktop/src/ui/walkie/{Lobby,Channel,Walkie}.tsx`, `walkie.css` | edit | plain tokens; as page "Channels" of the Chats tab |
| `desktop/src/ui/chat/ChatList.tsx`, `Thread.tsx` | edit | |
| words files, `desktop/test/walkie.test.tsx`, `keys.test.tsx`, `icm/docs/ui-kit.md` | edit | |

**UI**

- Sibling: `cast/CastBar.tsx` for the strip, `chat/ChatList.tsx` for channels · Recipe: Conversation, List, Detail
- `ListPane` of Chats gets the action `IconButton radio` "Channels"; while in a channel a `Row` with presence `busy` stands first in the list. The dot of the former tab goes to the Chats tab
- Strip: `useTalk` for the button (`Button` `plain`, icon `mic`, "Hold to talk"), words "Asking {name}…", "{name} can hear you", "{name} is talking", "Ended"; `IconButton close` "End". Space talks only while the strip's button has the focus
- `walkie.css`: every olive value goes; the talk key uses `--bg-active`, `--border-strong`, on air a 2px border in `--status-warn`
- New strings: `desk.talkLive` "Talk live", `desk.holdToTalk` "Hold to talk", `desk.talkAsk` "Ask me each time", `desk.talkOn` "Let {name} talk at once", `desk.talkOff` "Off", `desk.channels` "Channels", `desk.canHear` "{name} can hear you"
- States: asking, refused, off there, other channel running, offline (button disabled, "Offline" stands beside it), no microphone

**Edit instructions**

1. Ctrl+1 to Ctrl+4 follow `TABS`. A stored or old place `walkie` opens Chats with `channels`.
2. `TalkStrip` shows when `walkie.channel.direct` is the open contact (from slice 9).
3. Leaving the conversation keeps the talk; a `LinkBar`-like line on top names it and leads back.
4. Tests: tab order and keys; strip per state; no colour literal in `walkie.css`.

**Do not touch** — `useTalk.ts` release rules (every way of losing sight still lets go).

**Verification**

```bash
(cd desktop && bun run types && bun test && bun run build) && node --experimental-default-type=module --test tests/i18n.test.mjs tests/hub-walkie.test.mjs && python3 .blocks/desktop-shots.py --out dist/shots/talk --steps desktop/test/shots-talk.json && python3 -I icm/_tools/check_ui.py --base main --tokens web/tokens.css site/index.html
```

Pass when: as slice 15. **Rollback**: restore the listed files.

## Slice 17 — Android: conversation, composer, tabs

Contract: K9.

| Path | Action | Symbols |
|---|---|---|
| `A/ui/shell/Avatar.kt` | create | `Avatar(name, online, size)` |
| `A/ui/chat/ChatListScreen.kt`, `ChatScreen.kt` | edit | |
| `A/ui/chat/ChatBubble.kt`, `ChatMedia.kt`, `ChatComposer.kt`, `ChatMessageSheet.kt`, `PhotoScreen.kt`, `TalkStrip.kt` | create | |
| `A/AppRoutes.kt`, `AppNav.kt`, `A/ui/shell/MainShell.kt`, `SidePages.kt` | edit, edit, edit, delete | `MainTab` = `CHATS, DEVICES, FOLDERS, SETTINGS`; `FeatureRoutes.PHOTO` |
| `A/ui/walkie/*.kt`, `A/theme/RadioTokens.kt` | edit, delete | plain colour scheme; opened from Chats as `FeatureRoutes.WALKIE` titled "Channels" |
| `A/ui/share/ShareTargetDialog.kt` | edit | people first, then devices |
| `A/ui/hub/DeviceSheet.kt`, `A/ui/tv/TvHome.kt`, `android/app/src/test/java/com/ghostdesk/android/DeviceSheetTest.kt` | edit | where a device leads to a chat |
| `android/app/src/androidTest/java/com/ghostdesk/android/{MainScreensTest,WalkieScreensTest}.kt`, `icm/docs/ui-kit.md` | edit | |

**UI**

- Sibling: `ui/chat/ChatScreen.kt` as it is now; `ui/hub/DeviceSheet.kt` for sheets · Recipe: Conversation, List, Sheet
- Components: `PageBar` (gets the optional slot `lead`), `Avatar`, `AppSheet` with `ActionTile` and `ActionRow` (made `internal`), `GhostState`, `Badge`, `Segments`, `tvFocus()`
- Attach button (`Icons.Outlined.Add`) opens `AppSheet` "Attach": tiles Photos (`PickVisualMedia`, several), Camera (`TakePicture` into the cache), File (`OpenMultipleDocuments`)
- Long press on a bubble: `AppSheet`: a row of the six reactions of slice 15 at 48dp, then `ActionRow` Reply, Copy, Save, Delete. Swipe to the right on a bubble answers it
- Microphone: hold to record, slide left past 96dp to throw away, let go to send, vibration at start; a tap records until a second tap (TalkBack). `KeyboardOptions` keep the emoji key
- Strings: the English ones of slices 15 and 16, word for word
- States: as slices 15 and 16; microphone refused ("The microphone is not allowed."); large type; light theme; TV without attach and microphone

**Edit instructions**

1. `MainTab` order decides the start tab; `routeOf` keeps old words working. Back leads to Chats first. `SidePages` and its handle go, with their tests.
2. The chat list has `PageBar("Chats")` with one action `Icons.Outlined.SettingsInputAntenna` "Channels". Below the conversations: people one could write to, under the label "New chat".
3. Pictures load off the main thread with `inSampleSize` for their place, in an `LruCache` of 1/8 of the memory; no picture library is added.
4. Photo page: `ZoomPicture` from `ui/screen/`, Save, and Share through the present `FileProvider` with its `pictures/` cache path.
5. `onChat` in `AppNav.itemActions` opens the contact of the device (as slice 15, instruction 5) and is null for an own device.
6. The walkie screens use `MaterialTheme.colorScheme`; `StencilText` becomes plain `Text` with the typography of rule 13.

**Do not touch** — `chat/`, `walkie/` and `nearby/` packages.

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:lintDebug :app:assembleDebug :app:assembleDebugAndroidTest) && python3 -I icm/_tools/check_caps.py && python3 -I icm/_tools/check_ui.py --base main --tokens web/tokens.css site/index.html 'android/app/src/main/java/com/ghostdesk/android/theme/*.kt' && python3 .blocks/android-shots.py --out dist/shots/android
```

Pass when: `BUILD SUCCESSFUL`, `0 violations`, `"ok": true`, screen tests pass, pictures compared (rule 15 §7), dark and light. **Rollback**: restore the listed files.

## Slice 18 — Ask from a chat

Contract: K2 (`ask`), K8. Confirmed by the owner 2026-12-26 (`go ahead`).

| Path | Action | Symbols |
|---|---|---|
| `desktop/src/ui/chat/Composer.tsx`, `Bubble.tsx`, words files | edit | attach menu, line in the chat |
| `A/ui/chat/ChatComposer.kt`, `ChatBubble.kt` | edit | the same |
| `linux/src/services/gd_chat_actions.c`, `A/chat/ChatService.kt` | edit | `chat/ask {id, what}`, `ask(contact, what)` |

**Edit instructions**

1. The attach menu ends with "Ask to control their computer", "Ask to see their screen", "Open their shared folders"; only those that the contact's devices in reach can do (a computer; not a stranger). More than one fitting device: a `Sheet` to choose.
2. Choosing sends an `ask` message and starts the present request: `connect`, `screenShoot`, `folderBrowse` on desktop; `viewModel.connect.start`, `FeatureRoutes.SCREEN`, `FeatureRoutes.FOLDERS` on Android. The rights and questions there do not change.
3. The line in the chat is a centred label like the day: "You asked to see Samira's screen", "Samira asked to see your screen". It has no button: answering stays in the present request, which guards against early taps.

**UI** — Sibling: the day label and the attach menu · Recipe: Conversation · Components: `Menu`/`AppSheet`. States: nobody in reach (entries absent), refused (present toast).

**Do not touch** — who may do what (C2).

**Verification**

```bash
cmake --build linux/build-full && ctest --test-dir linux/build-full -R '^test_chat' --output-on-failure && (cd desktop && bun run types && bun test) && (cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest)
```

Pass when: all pass. **Rollback**: restore the listed files.

## Slice 19 — Docs, site, contexts

| Path | Action | Sections |
|---|---|---|
| `site/index.html`, `site/features.html`, `icm/docs/site-coverage.json` | edit | name, logo, the section `id="next"` (there since slice 2) lists what is new: chat, own computers deliver, live talk |
| `README.md`, `AGENTS.md`, `CONTEXT.md`, `{linux,android,desktop,web,site,shared,tailrtc,scripts,tests}/CONTEXT.md`, `icm/_rules/11-stack-adapters.md`, `icm/_rules/14-mascot.md` | edit | name; new modules; hub API; D1 as a table "Old name in technical words" |
| `icm/docs/features.md`, `history.md`, `roadmap-todos.md`, `ui-kit.md` | edit | chat, sync, live talk, name; exception about the olive palette goes; TODO 1 names chat |
| `linux/packaging/deb/build-deb.sh` | edit | `Recommends` gets `fonts-noto-color-emoji` |

**Edit instructions**

1. Say plainly on the site and in `features.md`: people meet on the same network, over Tailscale, Bluetooth or direct Wi-Fi; there is no server on the Internet; files above 1 MB need both devices on.
2. The banner `id="next"` stays until the release: with it, a push to `main` publishes nothing (`.github/workflows/release.yml`).

**UI** — Sibling: the present sections of `site/features.html` · Recipe: unchanged · Components: the page's own classes.

**Verification**

```bash
node --experimental-default-type=module --test tests/*.test.mjs && python3 -I icm/_tools/links.py && python3 -I icm/_tools/check_caps.py && python3 -I icm/_tools/check_icm.py
```

Pass when: exit 0 for all. **Rollback**: restore the listed files.

## Slice 20 — Hand test on phone and desktop

No code. Needs: this computer, the Pixel 5, and a device of a second person (an emulator with its own account is enough). The debug app and a host on a test port and config folder are used, so that the installed app and its data stay as they are.
Installing over the real app only after the owner says so.

1. `python3 .blocks/desktop-start.py --out dist/shots/start.png`; `.blocks/phone-shots.py` over: chats, conversation, attach, photo, talk strip, channels, settings.
2. Story 1: phone writes to B while B is off; one tick; phone in flight mode; B on; B has it; flight mode off; two ticks without touching the chat; B's answer is there.
3. Story 2: photo both ways; a 3 MB file: offer, holder off → "Waiting", holder on → fetched, opened from Downloads.
4. Story 3: voice message both ways; live talk with ask, then with let in; end it.
5. Story 4: phone and computer show the same chats; neither shows the other as a contact; read on one, no badge on the other.
6. Story 5: an installed 2.5.1 updated to 3.0.0 on both: chats, friends, account, folders are there; icon and name are new.

Each story: `pass` or what was seen, in `icm/specs/04-verify/output/verify.md`, with pictures. What cannot be run is written down as not run.

## Final gated step (irreversible — fresh explicit approval required)

- [ ] The owner has tested phone and desktop and says so.
- [ ] `git merge main` into `lightout`, all checks again; then merge into `main` and push. The other tool on this computer also pushes to `main`: fetch first.
- [ ] Release 3.0.0: remove the banner `id="next"`, push, watch CI, update this computer (`icm/_rules/09-deployment.md`).
- [ ] Owner only, optional: rename the GitHub repository.

## Risks

- **A shared person key.** Whoever takes an unlocked own device can speak as the person until it is removed on another one; then contacts follow the new key. Two successors of one key: the first wins, the second is another person.
- **Mixed versions.** 2.x peers keep text chat. 2.x own devices do not sync: update all own devices.
- **Merging histories cannot be undone.** The files of version 1 are not deleted; a copy of `chat/` is kept as `chat.before-3/` until 3.1.
- **Battery.** `sync` closes after 15 s of quiet; slice 20 looks at the battery page after a night.
- **Two writers in this repository.** Another tool commits to `main`; this run stays in its worktree.
- **Size.** Slices 8 and 12 carry the hardest logic: give them to the stronger model; all others are written for a smaller one.
