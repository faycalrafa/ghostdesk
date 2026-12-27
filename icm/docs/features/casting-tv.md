# Features: casting and television

Part of the [feature catalog](../features.md), which holds the summary table.

### Casting to a Browser

- **Area / Module:** `linux/`, `web/`
- **Purpose:** Play a video, song or picture of a Linux computer, or an online video, in the browser of another computer, with play, pause and seek from either side.
- **Limits:** From Linux. Own devices at once, friends after a question, five at most. Plain HTTP on the local network, so others on it can see what is cast. Services that protect their videos cannot be cast; some addresses need `yt-dlp`, installed by the owner. A firewall must allow the temporary port from the local network.
- **Tested:** Automated tests over loopback (`test_cast`, `test_cast_relay`, `tests/cast-player.test.mjs`); no real browser, second computer or online service; not tried on real devices yet.
- **Entry points:** `ghostdesk cast <name or code> <file or address>`, `ghostdesk cast stop`, `Cast` in the local hub page.
- **Owning files:** `linux/src/services/gd_cast*.c`, `linux/src/cli_cast.c`, `web/cast/`.
- **Status:** `beta`

### Casting from the Hub

- **Area / Module:** `linux/`, `web/`
- **Purpose:** Cast a file or a link from the hub page of a Linux computer to up to five devices and control it there.
- **Limits:** Own devices and friends, five at most; one cast at a time. Choosing a file needs `kdialog` or `zenity`; some links need `yt-dlp`. Plain HTTP on the local network.
- **Tested:** `tests/hub-cast.test.mjs`; not run on devices.
- **Entry points:** Local hub page `Cast`.
- **Owning files:** `desktop/src/shared/hub/cast-model.js`, `linux/src/services/gd_cast*.c`.
- **Status:** `beta`

### Casting from Android

- **Area / Module:** `android/`
- **Purpose:** Cast a video, song, picture or link from a phone to other devices and control it from the phone.
- **Limits:** Five receivers, one cast at a time. A web page is not a video: no `yt-dlp` on the phone. Protected services do not work. Plain HTTP on the local network. A direct Wi-Fi network is needed over Bluetooth.
- **Tested:** `CastRelayTest`, `CastClockTest`; not run on devices.
- **Entry points:** Device menu `Cast`, the cast screen, Android Share menu.
- **Owning files:** `android/.../cast/`, `android/.../ui/cast/{CastScreen,CastBar}.kt`, `android/.../ui/share/ShareTargetDialog.kt`.
- **Status:** `beta`

### Android Cast Player

- **Area / Module:** `android/`
- **Purpose:** Play what another device casts, in the app itself, with play, pause and seek from either side.
- **Limits:** Own devices start without a question, friends are asked. Formats the device cannot decode end with a notice. From the background it may only show a notification with `Play`.
- **Tested:** No automated test; not run on devices.
- **Entry points:** A cast from another device.
- **Owning files:** `android/.../ui/cast/{PlayerActivity,PlayerControls}.kt`, `android/.../cast/CastArrival.kt`.
- **Status:** `beta`

### Android TV

- **Area / Module:** `android/`, `linux/`, `web/`
- **Purpose:** Run Lightsout on a television as a place to cast to, with a start screen made for it.
- **Limits:** The same app and package, installed by hand. The start screen lists own devices and friends; strangers have no row on it. `Paste to clipboard`, sharing from the TV, the Bluetooth controller and `Receive in the background` (always on) are hidden.
- **Tested:** `test_mdns_browse` (`form=tv`); not run on devices.
- **Entry points:** The TV launcher.
- **Owning files:** `android/.../tv/`, `android/.../ui/tv/`, `android/app/src/main/AndroidManifest.xml`.
- **Status:** `beta`

### TV Remote Navigation

- **Area / Module:** `android/`
- **Purpose:** Use every screen with the remote of a television, including the viewer and the player.
- **Limits:** Some controls keep the system focus mark. The viewer pointer moved with arrows has not been tried against the page. Holding Back to leave the remote screen may not work on Android 16.
- **Tested:** No automated test; not run on devices.
- **Entry points:** A TV remote.
- **Owning files:** `android/.../theme/Focus.kt`, `android/.../ui/viewer/ViewerTvKeys.kt`, `android/.../ui/remote/RemoteScreen.kt`.
- **Status:** `beta`

### Folder Playing on TV

- **Area / Module:** `android/`, `linux/`
- **Purpose:** Play a video, song or picture of a shared folder on the television: the sharing device casts it there.
- **Limits:** Needs a ticked share; refused over Bluetooth and while the sharing device casts something else. Both devices need 2.2.0. A changed share ends the cast.
- **Tested:** `test_share`, `FolderTest`; not run on devices.
- **Entry points:** `Play` in a shared folder on a TV.
- **Owning files:** `linux/src/services/gd_share_serve.c`, `android/.../folders/{FolderHost,FolderVisit}.kt`, `android/.../cast/CastHub.kt`.
- **Status:** `beta`

