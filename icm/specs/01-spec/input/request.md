# Request — 2026-12-25

Verbatim:

> read well my request and detail the plan into slices before starting:
>
> remove the extra testing that's hidring dev speed and in one run there should be only one release fix these rules, only once you are completly done and pushed to main do you ask the user if he wants to test the new features and state them.
>
> since we have auto discovery no need for qr in both apps keep only the share link as the user might want to use the browser, read ghostassist and use that mascot ghost in this app, not as a flying companion since we already have that but in loading screens etc use cute animations for that , also document the uses of that companion in icm template as it will be part of the identity of all our apps documents it's different states, moods etc with assets , add a rule every time a new mood / state is introduced it's has to be documented in the icmtemplate .
>
> now see how to add a chat to chat with anyone in the same network whom have the app,
>
> add a remote mouse/keyboard mode, and a remote controller mode (like the one used in android tvs but it gotta work for media control on both linux and windows as well for simple cmds general ones like vol up down , next back play pause etc..., the remote mode should also have trackpad and a keyboard for quick typing as well)
> the remote controller is the default when triggering this feature you press the 3 dots on the paired device even if it's an android android device (if possible) , and it would as if you connected a bluetooth controller
>
> add also the gamining controller mode it would as if you plugin the controller without the remote control part. also in all devices linux windows and android. windows dev can wait for now.
>
> add a talky walky like feature as well so two devices can also act as that when user press to send a vocal message that message is streamed directly instead of waiting for the user to accept like a audio call would. only if paired and this mode is on by both users , it would show if the user has the walky talky mode on many devices can join the same channel , and voice would only get sent when the user is pressing the button , make it's ui neat looking and in theme with a touch of military feel. on the same channel a user can invite other devices / people.
>
> shared folder / folders feature user can add a folder to be shared when an allowed device has permission he can view / download or edit that folder meaning upload or delete files , based on the user's setting for that folder , the user can just make it read only meaning paird users can only download form it. or only download and upload no remove
>
> user can connect to a remote device and use it like a speaker , or like webcam / mic .
>
> the app can cast a media to another device that device would either open it in the app or in a browser , (for example the computers would open it in the browser) casting videos or streaming a online video from the device doing the casting to the device receiving it, so the device doing the casting would be the only one downloading the media from the internet and sharing it on the local network with up to 5 people (devices) .
>
> make this app android tv compatible meaning it would run on android tvs and make use of their big screen.
>
> i know this is a massive update so do ask me about anything you didn't understand and do respect the icm guidelines make a very detailed planned for each slice , and make as many slices as needed . go ahead

## Answers given on 2026-12-25

| Question | Answer |
|---|---|
| How do other people's devices take part? | Add a friends list |
| How does a phone control another Android phone or TV? | Both ways: accessibility service over the network, and real Bluetooth |
| Which online videos can be cast? | Direct links and HLS from every device, plus yt-dlp on Linux when the owner installed it |
| What happens after the plan is written? | Show the plan first; after approval run every slice, push to main, one release |

Later the same day, during planning:

> once you're done with planning auto proceed, and don't stop until you ship it to main auto decide on any blocker , and report to me the decision made at the end


---

## Revision, Audit, and Scope Cut Request — 2026-12-25

Verbatim follow-up requests:

> read in the folder perso there is a copy of /home/faycal/perso/Sunshine/ and sunshine translator layer to webrtc /home/faycal/perso/moonlight-web-stream/, for gaming speed , is it advisable to intergrate it's core technology into our project , also do make a plan impliment our version of /home/faycal/perso/open-quickshare/ for pairing file sharing and the rest if no local network is availlible .
>
> check this earlier audit take from it what you can and leave the rest :
>
> GhostDesk (~/perso/ghostdesk): the 2.0.0 "Together" run should be finished. First confirm that: all slices, 04-verify, the release, and the run archived. If not, tell me what is left and stop.
>
> Then revise that work. An earlier review covered the main code up to slice 34 and found the points below. Check each against the current code, say whether it is confirmed, already fixed or wrong, and review slices 35-44 the same way. Then write a spec and master plan and WAIT FOR MY APPROVAL. No source edits before that. This overrides auto-proceed.
>
> A. PROBLEMS FOUND
> 1. Walkie-talkie drops sound (playback clock slow: `usleep(20 ms)` in `gd_walkie.c`, `scheduleWithFixedDelay` in `WalkieService.kt`).
> 2. Walkie-talkie sound is uncompressed (256 kbit/s) and queues up to 512 packets (~10 s). Drop old voice by age and add negotiated Opus (`2.0.0` PCM compatibility).
> 3. Chat connections never close after delivery; Android keeps `"Transferring files"` notification and 10 s ping alive.
> 4. One computer can still show as two cards (`MachineRepository.upsert` matches by address, `hubGroups` joins one entry). Keep one entry per device ID with several addresses, expose host ID to signed-in clients, merge duplicates without losing tokens, and pick fastest address automatically.
> 5. Android backup: `allowBackup` is true with no exclusion rules and `machines.json` holds access tokens.
> 6. Shared folders on Linux do disk work under one global lock (`gd_share.c`).
> 7. `test_nearby_pairing` failed once under load (`"Another pairing is running"`).
>
> B. MY TWO MAIN PROBLEMS
> 8. The KDE permission popup returns for paired devices (multiple app identities / portal 1.18.4 lacks `Registry.Register` / `ghostdesk-host.service` name). Make every start go through one correctly named service, and let the installer ask before pre-approving (`flatpak permission-set kde-authorized remote-desktop ghostdesk yes`).
> 9. Speed has never been measured. Ask whether connecting, input lag or choppy video is the problem, then plan before any fix.
>
> C. REAL-DEVICE TEST
> 10. Short checklist for phone and computer: pairing, chat, files, remote both ways, walkie-talkie with screen off, shared folders, webcam/mic, casting, on Wi-Fi and on Tailscale over mobile data.
>
> D. AFTER THAT, as separate later runs
> 11. With no shared network: Bluetooth for chat, voice, control and small files, then Wi-Fi Direct or a hotspot for large files (`~/perso/open-quickshare` lessons, own pairing & encryption, no Rust).
>
> read the current status of the project it has stopped it's run and based on what i told you make a very granular fine plan to finish what's left and to do the above chages also fix the kde perrmission popup , if you have quastion ask them before writing the final masterplan specs and slices..

## Owner Answers on 2026-12-25 (Revision Gate)

| Question | Answer |
|---|---|
| 1. What is the streaming speed symptom (connecting, input lag, or choppy video), and when do physical Pixel 5 tests happen? | Choppy stuttering — used to be very low ms even on 4G, now slow and shows `"Slow connection"` / `"Check relay"` even on the same LAN. Fix it; Pixel 5 will be connected for physical testing, **keep physical tests at the very end**. |
| 2. Should `v2.0.0` finish Slices 39–43 (Hub Cast UI, Android Cast, Android TV) or cut `v2.0.0` now and defer them? | **Option B:** fix what is already built and ship `v2.0.0`; leave Android TV and unfinished cast slices (39–43) for a future version. |
| 3. How should the No-Shared-Network (`open-quickshare`-inspired) mode be planned and ordered? | Write the detailed plan for it now; implement **No-Shared-Network (`2.1.0`) BEFORE Android TV (`2.2.0`)**. |
| 4. Should `install.sh` and `ghostdesk authorize` interactively ask `[Y/n]` before running `flatpak permission-set kde-authorized remote-desktop ghostdesk yes` on KDE? | **Yes.** |
