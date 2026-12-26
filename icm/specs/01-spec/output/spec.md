# Specification — GhostDesk 2.2.0: casting and Android TV

Status: approved 2026-12-26 on the owner's blanket instruction (auto-decide, do not stop, test at the end).

## Goal

A file or a link can be cast from the Linux hub page and from the Android app to computers, phones and televisions,
and GhostDesk can be used on an Android TV with its remote alone.

## Requirements

1. Hub: a "Cast" tab chooses a file (system dialog) or takes a link, and up to 5 devices (own and friends). While
   casting it shows title, place, play/pause, seek, 10 s back and forward, each receiver with its state, and "Stop";
   a bar at the bottom of the hub does play/pause and stop from anywhere.
2. Failures are sentences: `drm`, `format`, `off`, `full`, `slow` and the others of the Linux service.
3. Android casts with the same protocol (C9), limits, paths and address checks as Linux, without yt-dlp: a web page
   gives "This is a web page, not a video. Cast it from a computer with yt-dlp."
4. Android is a receiver: a native player (Media3), pictures fitted, sound with title and ghost. Own devices start
   without a question, friends are asked. From the background it starts while allowed, else a notification with
   "Play". While casting a foreground service keeps the phone serving, with "Stop".
5. Android starts a cast from a device's menu, from sharing a video or link to GhostDesk ("Send" or "Cast"), and from
   opening an `http(s)` video link. Nothing starts without a tap on a device.
6. `cast` is fast-only on both systems. Over Bluetooth the direct network is opened first; without it the request
   ends with `slow`, and the phone says to allow "Find devices without Wi-Fi".
7. Android TV: in the launcher with a banner, installs without touchscreen, camera or microphone, also on
   `armeabi-v7a`. Its own start screen with "My devices", "Friends", "On this TV". "Receive in the background" is on
   from the first start. A TV says `form=tv`; its device type on the wire stays `phone`.
8. Every screen works with a remote: visible focus, no focus trap, Back one step out; OK held talks on the
   walkie-talkie; arrows move the viewer's pointer; OK and left/right control the player.
9. On a TV, videos, pictures and sound of a shared folder play through a cast from the sharing device (Linux or
   Android) to the TV.
10. Version 2.2.0 (Android `versionCode` 16); catalog, protocol page, site, contexts and history updated.
11. At the end everything is tested, including what 2.1.0 deferred, and failures are fixed.

## Edge cases

- A receiver older than 2.0.0 answers `invalid`: "Update GhostDesk on <name>."
- A sharing device without `play` ignores it; the TV waits 10 s, then says "Update GhostDesk on <name>."
- A second cast while one runs is refused; a share request answers `busy`.
- A share removed, narrowed or unticked while it is cast ends that cast.
- A content file without random access is first copied to the cache, with progress; too little space fails with a
  sentence; the copy and the block cache are deleted when the cast ends and at the next start.
- Android 8 and 9 (no Bluetooth path), no permission to host, a TV without microphone, camera or Bluetooth.
- A damaged or foreign playlist, a redirect to a private address, a sixth receiver, a wrong token or address.

## Out of scope

- Google Cast, DLNA, queues, playlists chosen by the user; a separate TV app or store listing; translations of the
  Android app (it is English only today).
- Windows (CI and release paused by the owner), a tag or published release, updating the installed host.
- Other pending plans in `icm/docs/`, none of which has a design for 2.2 or earlier: roadmap TODO 1 (companion
  linking over the Internet), TODO 2 (greeter capture), TODO 3 step 4 (desktop drop target and Windows host,
  unversioned, no plan), "Later — Streaming speed". The feasibility studies are not plans.

## Decisions (auto-decided)

1. T1 to T5 are re-cut into 17 slices to meet `icm/_rules/02-auto-plan.md` §3.
2. Android fetches addresses with its own small HTTP client over `Socket`/`SSLSocket` (`CastNet.kt`):
   `HttpURLConnection` cannot connect to a checked address and still verify the host name.
3. The phone's cast server listens on all interfaces; every request is checked for token and receiver address, as a
   receiver may be on the LAN or the direct network.
4. The phone's block cache is at most 512 blocks of 1 MiB and at most half of the free cache space.
5. The plan of 2.0.0 said folder playing needs no new calls, but a receiver cannot start a cast. C7 gets one request,
   `{"t":"play","r","share","path"}`, answered by `ok` or `no`; the TV lets in the cast it asked for without a
   question, for 30 s.
6. `form` is carried from discovery into the device lists, so a TV is labelled "TV" in the hub and has its own icon.
7. `NearbyHub.kt` and `tr_nearby.h` are at 500 lines; slices move code out before they add.
8. Slices only compile. The tests 2.1.0 deferred (`test_bt_services`, `test_hotspot`, `test_link`, CTest, Android unit
   tests, TailRTC, `.deb`, smoke, lint, R8) run with the new ones in the last slice, which may edit any source file to
   fix a failure and records each edit.
9. The last slice also reviews the new and the 2.1.0 network listeners for security, as 2.1.0 never had that review.
10. The owner asked for a push to `main` untested-on-devices at the end; no tag and no release. A blocker that cannot
    be solved here (real devices, network, secrets) is recorded and reported, and the run goes on.

## Acceptance

- The commands of the last slice all exit 0 (or are listed in `verify.md` as impossible on this computer, with why).
- Real-device checks are listed in `verify.md` for the owner; they are not claimed as done.
