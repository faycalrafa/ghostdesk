# Specification — Lightsout 3.1.1: calls between phones, and notifications that arrive

Status: approved 2026-12-28 by Faycal Rafa ("make a plan to fix these issues and install the release on both device after you released it")

## Findings (measured on a Pixel 5, Android 14, and a OnePlus 8T, Android 17, both 3.1.0, one Wi-Fi, one tailnet)

- F1. A call between the phones opens and ends after 15 s with "No direct way". UDP passes between them on Wi-Fi and
  Tailscale, also for the app itself. WebRTC's network monitor ties each socket to one Android network; Android refuses
  that for Wi-Fi while a VPN that cannot be bypassed (Tailscale) is on (`BindSocketToNetwork got error: -1`), so the
  phone offers no address that works. With a computer at the other end the computer's Tailscale address still did.
- F2. The OnePlus may not post notifications, and was never asked: the app asks only when a file is sent.
- F3. Android 14 and later do not give `USE_FULL_SCREEN_INTENT` by itself: a call does not ring on the locked screen.
- F4. Neither phone excepts the app from battery optimisation: asleep, it has no network, and a message waits.
- F5. Also found in 3.1.0 on the Pixel (`icm/_archive/runs/2026-12-28-reach-and-calls/04-verify/verify.md`): friends
  lost through a removed device, names of new and cleared chats, a yes to a screen question lost after 30 s. Fixed.

## Requirements

1. Two phones connect a call with and without Tailscale on, in both directions.
2. The app asks for notifications once by itself, and shows above the chats while something keeps messages or calls back.
3. Settings › Notifications shows the three things Android wants, whether each is allowed, and the way to it.
4. Nothing of this on a television. A phone that does not receive in the background is not asked for the battery exemption.
5. One release, 3.1.1, installed on both phones and this computer.
