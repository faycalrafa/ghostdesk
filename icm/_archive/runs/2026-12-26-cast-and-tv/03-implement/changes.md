# Changes — 2.2.0 casting and Android TV

## Slice 1 — Version 2.2.0 and Linux file picker

- Files: `VERSION`, `linux/CMakeLists.txt`, `android/app/build.gradle.kts`, `linux/src/services/gd_cast_page.c`,
  `gd_cast_internal.h`, `gd_cast.c`.
- Tests: none listed.
- Deviations: none.

## Slice 2 — Hub cast page and bar

- Files: `web/hub/{cast-model.js,cast.js,hub.js,index.html,hub.css}`, `web/i18n.js`, `web/i18n/*.json`,
  `tests/hub-cast.test.mjs`.
- Tests: `tests/hub-cast.test.mjs` (written, tests deferred to slice 17).
- Deviations: extra strings `hub.cast.state.{opening,waiting,loading,playing,paused,ended,lost}` so receiver states
  are translated; `hub.service.cast` already existed and was left as is. The slice's `node --check a b c` cannot pass
  on ES modules (checks one file, as CommonJS); ran `node --experimental-default-type=module --check` on each file.
  `cast.js` is 285 lines. Not opened in a browser.
- Deviation (size cap): the new strings put the eight packs at 523 lines, and JSON cannot take a cap exception, so
  each pack is split: `web/i18n/<lang>.json` (viewer) and `web/i18n/hub/<lang>.json` (`hub.*`). `web/i18n.js` fetches
  and merges both; `scripts/minify-web.py` (hash, export), `.blocks/i18n-add.py` and `tests/i18n.test.mjs` follow.
  `I18N_VERSION` is unchanged by the split; `minify-web.py --check` passes. A custom `__GHOSTDESK_I18N_BASE__` must
  serve `hub/` too.

## Slice 3 — Android cast cache and source

- Files: `android/app/src/main/java/com/ghostdesk/android/cast/{CastNet,CastCache,CastSource}.kt`.
- Tests: none listed (slice 4 covers them).
- Deviations: `CastSource` is an interface (file, ranged and spooled implementations) so the relay test and the
  playlist code can use it without Android; it also has `direct`, `reaches` and `reason`, and
  `openAddress` for playlist parts. `castUrlPrivate` added; `castGet` takes an optional address classifier for tests.
  Temporary files are unlinked as soon as they are opened, so nothing is left to delete when a cast ends or at the
  next start. `CastSource.kt` is 355 lines, `CastNet.kt` 323.

## Slice 4 — Android playlists, server, player assets

- Files: `android/app/src/main/java/com/ghostdesk/android/cast/{CastHls,CastServer}.kt`, `android/app/build.gradle.kts`,
  `android/app/src/test/java/com/ghostdesk/android/CastRelayTest.kt`.
- Tests: `CastRelayTest.kt` (written and compiled, tests deferred to slice 17). It binds a second loopback address
  (127.0.0.2) to stand for a public host.
- Deviations: `CastHls` also has `known(n)` (404 or 503), `done(n, ok)` (failure count; a part in use is never
  dropped) and `close()`; `CastHls.drm` is on the companion. `CastServer` does not close its source, cache or
  playlist table: the caller closes them after it. `CastServer.kt` is 346 lines.

## Slice 5 — Android cast service and clock

- Files: `cast/{CastClock,CastService,CastSending,CastHub}.kt`, `nearby/{NearbyAsk,NearbyHub,LinkHub,NearbyChannel,NearbyIdentity}.kt`,
  `CastClockTest.kt`, `android/CONTEXT.md`.
- Tests: `CastClockTest.kt` (compiled, tests deferred to slice 17).
- Deviations: `createCastService` also registers the service and takes a `changed` callback, which keeps `NearbyHub.kt`
  at 500 lines. The source side runs on one thread per cast. `CastShown` also has `at` and `wanted()` for the player.
  The reason `declined` (the Android owner's refusal) reads as `refused`. `CastSending.kt` is 427 lines. The cache
  folder is emptied when the service is created.

## Slice 6 — Android player and receiving

- Files: `ui/cast/{PlayerActivity,PlayerControls}.kt`, `cast/{CastArrival,CastHub}.kt`, `nearby/NearbyHub.kt`,
  `AndroidManifest.xml`, `libs.versions.toml`, `app/build.gradle.kts` (Media3 1.8.0).
- Tests: none listed.
- Deviations: `nearby/NearbyHub.kt` (not listed) passes `{ needs.app }` to `createCastService`, one line. The controls
  are in `PlayerControls.kt` from the start; `PlayerActivity.kt` is 324 lines. The player binds a direct network as the
  viewer does, and a cast that another replaces on the screen is ended.

## Slice 7 — Android cast screen and control

- Files: `ui/cast/{CastScreen,CastBar}.kt`, `cast/{CastForegroundService,CastHub}.kt`, `AppRoutes.kt`, `AppNav.kt`,
  `ui/hub/{DeviceCard,HubScreen}.kt`, `AndroidManifest.xml`.
- Tests: none listed.
- Deviations: `cast/CastHub.kt` (not listed) starts the foreground service when a cast from here begins.

## Slice 8 — Android share and link intents

- Files: `ui/share/ShareTargetDialog.kt`, `MainActivity.kt`, `AndroidManifest.xml`.
- Tests: none listed.
- Deviations: none in files. `AppNav.kt` needed no edit (`ShareFlow` keeps its signature). "Send" and "Cast" are two
  chips in the dialog; the cast is started by the dialog, which shows the problem or "Casting to <name>".

## Slice 9 — Android TV manifest and mode

- Files: `AndroidManifest.xml`, `res/drawable/tv_banner.xml`, `app/build.gradle.kts`, `tv/TvMode.kt`,
  `data/SettingsRepository.kt`.
- Tests: none listed.
- Deviations: none.

## Slice 10 — TV form from phone to hub

- Files: `nearby/NearbyDiscovery.kt`, `ui/hub/DeviceCard.kt`, `mdns/tr_mdns_browse.{c,h}`,
  `nearby/{tr_nearby.h,tr_nearby_devices.c,tr_nearby_transfer.h}`, `services/gd_services.c`, `web/hub/hub.js`,
  `web/i18n.js`, `web/i18n/hub/*.json`.
- Tests: `linux/tests/test_mdns_browse.c` (`form=tv`, `form=x`); tests deferred to slice 17.
- Deviations: the moved block includes `tr_nearby_state_t`, which the transfer struct needs.

## Slice 11 — TV start screen

- Files: `ui/tv/{TvHome,TvParts}.kt`, `AppNav.kt`, `MainActivity.kt`, `ui/account/AccountScreen.kt`,
  `ui/cast/CastScreen.kt`.
- Tests: none listed.
- Deviations: `TvHome` also takes the focus key (held in `AppNav`, which outlives the screen) and the message line.
  `CastScreen.kt` (not listed) no longer crashes on a TV without a file picker. Strangers have no row, as specified.

## Slice 12 — Remote focus: chat, settings, walkie

- Files: `theme/Focus.kt`, `ui/chat/ChatScreen.kt`, `ui/settings/SettingsSheet.kt`, `ui/nearby/PromptDialog.kt`,
  `ui/walkie/WalkieScreen.kt`, `ui/folders/FolderScreen.kt`.
- Tests: none listed.
- Deviations: `Focus.kt` also has `tvFieldExit`, so a text field does not keep the remote. Settings has no Bluetooth
  controller switch; "Use Bluetooth when there is no network" stays, a cast over a direct link may need it. Controls
  drawn by files not listed (`FolderParts`, `PairedDevices`, `RemoteSettings`) keep Material's own focus mark.

## Slice 13 — Remote keys and wide layout

- Files: `ui/remote/RemoteScreen.kt`, `ui/viewer/{ViewerActivity,ViewerTvKeys}.kt`, `ui/cast/{PlayerActivity,PlayerControls}.kt`,
  `ui/chat/ChatListScreen.kt`, `ui/folders/FolderScreen.kt`.
- Tests: none listed.
- Deviations: `PlayerControls.kt` (not listed) marks the focused control. The viewer's "menu" is the page's button
  that shows its toolbar, pressed by script; `web/**` is unchanged. A held Back needs Back key events, which Android
  16 may not give with predictive back; then a press leaves the remote screen as anywhere else. The pointer made from
  the TV remote is not tried against the page yet.

## Slice 14 — Linux shares cast to asker

- Files: `linux/src/services/gd_share_{serve,page}.c`, `gd_cast{,_page,_source}.c`, `gd_cast{,_internal,_source}.h`,
  `gd_services.{c,h}`, `linux/tests/test_share.c`, `icm/docs/nearby-services.md`.
- Tests: `test_share.c` (`play` outside the share is refused; `missing` without the cast service); tests deferred to
  slice 17.
- Deviations: a removed or edited share ends the cast from `gd_share_action`, after the lock, not inside
  `remove_share` and `add_or_edit`. Any edit ends it, not only one that narrows.

## Slice 15 — Android folders play on TV

- Files: `folders/{FolderHost,FolderVisit}.kt`, `ui/folders/{FolderScreen,FolderParts}.kt`,
  `cast/{CastService,CastSource,CastSending,CastHub}.kt`, `nearby/NearbyHub.kt`, `FolderTest.kt`.
- Tests: `FolderTest.everyRefusal` (`play` refused outside the share, `missing` without a cast); tests deferred to
  slice 17.
- Deviations: `CastSending.kt` and `FolderParts.kt` (not listed) hold the shared source's end and the "Play" menu
  entry. On a TV, OK on a media file also plays it. `createCastService` got the device lookup, so a peer that is not
  in the device list is answered `busy`. When Android refuses the cast's foreground service because the sharing
  phone is in the background, the cast still runs on the nearby service; not tried on a device.

## Slice 16 — Docs, site, catalog, contexts

- Files: `icm/docs/{features.md,site-coverage.json,nearby-services.md,history.md,roadmap-todos.md,cast-and-tv-plan.md}`,
  `site/{index,features}.html`, `icm/_rules/11-stack-adapters.md`, `{android,linux,web,tests}/CONTEXT.md`.
- Tests: the slice's `site`, `version` and `i18n` tests were run and pass (7 of 7).
- Deviations: the older "Casting to a Browser" entry and site line no longer say "by command only".

## Slice 17 — Test everything and fix failures

- Files: `linux/src/nearby/tr_nearby_wire.c`, `android/.../nearby/NearbyWire.kt`: the refusal reason `radio` was not
  in the list of known reasons, so a `link` refusal arrived as `unavailable`.
- Files: `linux/src/services/gd_link_peer.c`, `linux/tests/test_link.c`, `icm/docs/nearby-services.md` (security): a
  friend could make a computer leave its in-use Wi-Fi and join the friend's network without a question. Now the owner
  is asked, as for hosting; only own devices join unasked.
- File: `android/.../ui/share/ShareTargetDialog.kt` (security): a cast link is shown in the dialog, since any web
  page can open the app with one.
- File: `android/.../ui/cast/PlayerActivity.kt`: lint errors (theme read in composition; `RestrictedApi`
  suppressed on `dispatchKeyEvent`, as in the other two activities).
- Test faults fixed, no assertion weakened: `test_link.c` and `test_bt_services_util.h` passed a folder where
  `tr_nearby_identity_load` takes a key file; `test_bt_services.c` read the member list as the `bye`, watched the
  `av` channel, whose close goes to `gd_av`, not to the test (it now uses its own `fast_only` service and drains all
  five closes first); `BtServicesTest.kt` never accepted the unpaired offer it expected to finish.
- Deviations: every suite ran with D-Bus pointed nowhere and `GHOSTDESK_NMCLI=/bin/false`, so no test could reach
  this computer's Bluetooth or Wi-Fi. `build-local-deb.sh` runs `test_mdns` too, which fails on the real network
  (it hears the installed host), so the script ran inside `unshare -rn`. The live health check on a test host was
  not run: no route or startup path changed, and `.blocks` live checks run only when the owner asks.

### Security review (by reading): accepted, not changed

- Low: the Android cast server caps connections in all (24), not per address, so another host of the network can
  keep receivers waiting during a cast.
- Low: cast traffic is plain HTTP on the local network; a token is bound to one address.
- Low: the headless host prints the address of an incoming cast, token included, to its log; the source serves it to
  this computer's address only.
- Low: Bluetooth discovery dials peers that advertise; a flood of random addresses can cause many short dials while
  the app or page is looking.
- Checked: cast tokens (256 bit, constant-time, bound to the receiver's address), `Origin` on state posts, both
  address classifiers (same ranges, redirects and playlist parts checked), receiver address taken from the channel,
  friends asked before a cast, `play` only with `get` rights and a checked path, the `VIEW` intent sends nothing
  without a tap, `nmcli` gets no shell and the password goes by a 0600 file.

### Real-device checklist (nothing below was tried)

- Airplane mode with only Bluetooth: pair, chat, remote, walkie-talkie, a 200 kB picture.
- A 500 MB file opens the direct network; speed noted; the computer is back in its Wi-Fi within 15 s. Screen over
  the direct network. Phone to phone. Bluetooth lost in the middle. A crash while hosting restores the Wi-Fi.
- A friend asks for the direct network while this computer is on Wi-Fi: the question appears.
- Cast computer to phone, phone to computer; the friend question; a cast that arrives with the app in the background.
- TV: install, every screen with a remote (D-pad focus), viewer pointer from the remote, held Back on Android 16.
- Folder play on the TV, also with the sharing phone in the background (Android may refuse the cast's foreground
  service; the cast then runs on the nearby service).
