# Verification

- Cause of the silent call proven with a probe on the real phones: before the change no Wi-Fi candidate
  (`BindSocketToNetwork got error: -1`) and `connected=false`; after it connected both ways, emulator and Pixel 5 with the
  OnePlus 8T, Tailscale on. The probe is not in the repository; `CallPeerTest` is.
- Signed 3.1.1 candidate on the OnePlus 8T: asked for notifications by itself; card, page and the three ways work.
- OnePlus forced into deep idle with the screen off: a message from the Pixel came with its notification, a call woke it
  and rang. The video call stayed connected past 30 s, pictures decoded on both sides. The Pixel still had 3.1.0.
- Not tried: with a lock code set; mobile data; leaving Wi-Fi during a call; the Pixel's own settings (left to its owner).
- Android unit tests, lint; the other checks: see the release commit's CI.

## Decisions made

- The battery exemption is asked for by the owner's tap only, never by itself.
- Missed calls already left a notification; nothing changed there.

## Verdict

pass
