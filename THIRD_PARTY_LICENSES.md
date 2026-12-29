# Third-Party Licenses

Lightsout (package name `ghostdesk`, https://github.com/faycalrafa/ghostdesk) is licensed under the **GNU Affero General Public License v3.0 only (AGPL-3.0-only)**, see [LICENSE](LICENSE).

## Based on TailRemote

Lightsout is a modified version of **[TailRemote](https://github.com/LewisOrton/tailremote)** by **[Lewis Orton](https://lewiso.com/about)**, licensed under AGPL-3.0. Copyright (C) 2025-2026 Lewis Orton for the original parts, Copyright (C) 2026 Faycal Rafa for the changes.

- **Taken from TailRemote** (ported on 2026-12-23 for GhostDesk v1.0.0): the WebRTC engine `tailrtc/`, the HTTP server and `TailOpus` in `shared/`, the foundations of the Linux host (`linux/`) and Windows host (`windows/`), and the browser viewer (`web/`).
- **Changed since then**: the macOS code was removed, and Lightsout added its own sessions, nearby sharing, chat, calls, Internet reach, Android app, desktop app and relay. The dated list of changes is in [`icm/docs/history.md`](icm/docs/history.md) and the git history.
- Lightsout is a separate project. TailRemote and its author do not maintain, support or endorse it.

## Included or linked components

| Component | Platform | License | Source |
|---|---|---|---|
| **Mbed TLS** | Windows | Apache-2.0 OR GPL-2.0-or-later | https://github.com/Mbed-TLS/mbedtls |
| **OpenSSL 3** | Linux | Apache-2.0 | https://www.openssl.org |
| **jsQR 1.4.0** (reads QR pictures) | Desktop app | Apache-2.0 | https://github.com/cozmo/jsQR |
| **@noble/secp256k1 1.7.1** (signs the control link's messages, `site/r/vendor/`) | Control page | MIT | https://github.com/paulmillr/noble-secp256k1 |
| **Opus / libopus** (tables and algorithms in `shared/TailOpus.c`) | Linux, Windows | BSD-3-Clause | https://opus-codec.org |
| **Monocypher 4.0.3** (`shared/third_party/monocypher/`) | Linux, Android | BSD-2-Clause OR CC0-1.0 | https://github.com/LoupVaillant/Monocypher |
| **KCP 2.1.1** (`shared/third_party/kcp/`) | Linux, Android | MIT | https://github.com/skywind3000/kcp |
| **libsecp256k1 0.8.0** (`shared/third_party/secp256k1/`) | Linux, Android | MIT | https://github.com/bitcoin-core/secp256k1 |
| **hls.js 1.6.19** (`web/cast/`, notice in [`THIRD_PARTY.md`](web/cast/THIRD_PARTY.md)) | Cast player | Apache-2.0 | https://github.com/video-dev/hls.js |
| **React 19** | Desktop app | MIT | https://github.com/facebook/react |
| **Electron** | Desktop app | MIT | https://github.com/electron/electron |
| **ZXing core 3.6.0** (QR codes) | Android | Apache-2.0 | https://github.com/zxing/zxing |
| **WebRTC** (`webrtc-sdk/android` build) | Android | BSD-3-Clause, MIT (build) | https://github.com/webrtc-sdk/android |
| **AndroidX, Jetpack Compose, Media3, CameraX, kotlinx.serialization** | Android | Apache-2.0 | https://github.com/androidx/androidx, https://github.com/Kotlin/kotlinx.serialization |
| **Tokio, axum, tokio-tungstenite, rustls, RustCrypto, serde** and the other crates in `relay/Cargo.toml` | Relay | MIT, Apache-2.0 or ISC (each crate names its own) | https://crates.io |
| **Wayland protocol files** (`linux/protocols/`; notices are inside the files, `wlr-layer-shell-unstable-v1.xml` is Copyright (C) 2017 Drew DeVault) | Linux | MIT or HPND-style | https://gitlab.freedesktop.org/wlroots/wlr-protocols, https://gitlab.freedesktop.org/wayland/wayland-protocols |

Exact versions and checksums of the vendored C libraries are in [`shared/third_party/README.md`](shared/third_party/README.md), with each licence text next to its source.

### Loaded by the website, not bundled

- **Tailwind CSS** (MIT, https://github.com/tailwindlabs/tailwindcss) and **Font Awesome Free** (icons CC BY 4.0, fonts SIL OFL 1.1, code MIT, https://github.com/FortAwesome/Font-Awesome).

### Followed as a reference

- **Tailscale** (BSD-3-Clause, https://github.com/tailscale/tailscale): the host-name rules in `linux/src/tr_tailscale.c` and `windows/host/Tailnet.h` match its `util/dnsname`.
- **QR-Code-generator** by Project Nayuki (MIT, https://github.com/nayuki/QR-Code-generator): the QR code tests compare with its output.

### Optional Runtime Downloads (Not Bundled)

- **Virtual Display Driver** (Windows, MIT, https://github.com/VirtualDrivers/Virtual-Display-Driver): optionally downloaded and installed on demand when the user enables virtual displays.
- **libpam.so.0** (Linux, dynamically loaded only when using `POST /api/session/unlock`): system PAM library for authenticated Win+L screen unlock.

---

### @noble/secp256k1 MIT License Notice

```text
The MIT License (MIT)

Copyright (c) 2019 Paul Miller (https://paulmillr.com)

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the “Software”), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED “AS IS”, WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.
```

---

### Opus / RFC 6716 BSD-3-Clause License Notice

`shared/TailOpus.c` incorporates CELT reference tables and range-coding / bit-allocation algorithms derived from Opus / RFC 6716:

```text
Copyright 2001-2011 Xiph.Org, Skype Limited, Octasic,
                    Jean-Marc Valin, Timothy B. Terriberry,
                    CSIRO, Gregory Maxwell, Mark Borgerding,
                    Erik de Castro Lopo

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:

- Redistributions of source code must retain the above copyright
notice, this list of conditions and the following disclaimer.

- Redistributions in binary form must reproduce the above copyright
notice, this list of conditions and the following disclaimer in the
documentation and/or other materials provided with the distribution.

- Neither the name of Internet Society, IETF or IETF Trust, nor the
names of specific contributors, may be used to endorse or promote
products derived from this software without specific prior written
permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
``AS IS'' AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER
OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```
