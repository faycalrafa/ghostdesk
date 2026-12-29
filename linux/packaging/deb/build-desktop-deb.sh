#!/usr/bin/env bash
# The package ghostdesk-desktop: Electron's runtime and the built desktop app.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SOURCE_DIR="$(cd "${SCRIPT_DIR}/../../.." && pwd)"
VERSION=""
ARCH=""
OUT_DIR="."
PKG="ghostdesk-desktop"
# The languages of icm/_rules/11-stack-adapters.md, by the names Chromium gives them.
LOCALES="en-US en-GB zh-CN zh-TW ja ko de fr es es-419 pt-BR pt-PT"

usage() {
    cat <<'EOF'
Usage: build-desktop-deb.sh --version <ver> [--arch <amd64|arm64>] [--out-dir <dir>] [--source-dir <dir>]

Before it, in desktop/: bun install --frozen-lockfile && bun node_modules/electron/install.js && bun run build
EOF
}

die() { echo "Error: $*" >&2; exit 1; }

while [[ $# -gt 0 ]]; do
    case "$1" in
        --version) VERSION="${2:-}"; shift 2 ;;
        --arch) ARCH="${2:-}"; shift 2 ;;
        --out-dir) OUT_DIR="${2:-}"; shift 2 ;;
        --source-dir) SOURCE_DIR="${2:-}"; shift 2 ;;
        -h|--help) usage; exit 0 ;;
        *) usage >&2; die "unknown argument: $1" ;;
    esac
done

VERSION="${VERSION#v}"
[[ "$VERSION" =~ ^[0-9][A-Za-z0-9.+:~-]*$ ]] || die "--version must be a valid Debian version (got '${VERSION}')."
ARCH="${ARCH:-$(dpkg --print-architecture)}"

APP="${SOURCE_DIR}/desktop"
RUNTIME="${APP}/node_modules/electron/dist"
[[ -x "${RUNTIME}/electron" ]] || die "Electron's runtime is missing; run: bun desktop/node_modules/electron/install.js"
[[ -f "${APP}/dist/main.cjs" && -f "${APP}/dist/preload.cjs" && -f "${APP}/dist/ui/index.html" ]] \
    || die "the app is not built; run: (cd desktop && bun run build)"

# e_machine of the ELF header: the runtime is downloaded for the computer that builds.
case "${ARCH}:$(od -An -tu2 -j18 -N2 "${RUNTIME}/electron" | tr -d ' ')" in
    amd64:62|arm64:183) ;;
    amd64:*|arm64:*) die "Electron's runtime in ${RUNTIME} is not for ${ARCH}." ;;
    *) die "--arch must be 'amd64' or 'arm64' (got '${ARCH}')." ;;
esac

WORK_DIR="$(mktemp -d)"
trap 'rm -rf "$WORK_DIR"' EXIT
STAGE="${WORK_DIR}/pkg"
LIB="${STAGE}/usr/lib/${PKG}"
DOC="${STAGE}/usr/share/doc/${PKG}"
APPS="${STAGE}/usr/share/applications"
umask 022
mkdir -p "$LIB/locales" "$LIB/resources/app" "$DOC" "$APPS" "${STAGE}/usr/bin" "${STAGE}/DEBIAN"

# ---- the runtime ----

for file in "$RUNTIME"/*; do
    case "${file##*/}" in
        electron|locales|resources|LICENSE*|version) ;; # each has its own place below
        *.so|*.so.*|*.pak|*.dat|*.bin|*.json) install -m644 "$file" "$LIB/" ;;
        *) install -m755 "$file" "$LIB/" ;;
    esac
done
# Under the name `electron` it would take itself for a development build.
install -m755 "${RUNTIME}/electron" "${LIB}/${PKG}"
chmod 4755 "${LIB}/chrome-sandbox"
for locale in $LOCALES; do
    install -m644 "${RUNTIME}/locales/${locale}.pak" "${LIB}/locales/"
done
ln -s "../lib/${PKG}/${PKG}" "${STAGE}/usr/bin/${PKG}"

# ---- the app ----

cp -r "${APP}/dist" "${LIB}/resources/app/dist"
python3 -I - "${APP}/package.json" "$VERSION" > "${LIB}/resources/app/package.json" <<'EOF'
import json, sys
source = json.load(open(sys.argv[1], encoding="utf-8"))
kept = ("name", "productName", "desktopName", "description", "author", "license", "type", "main")
print(json.dumps({**{key: source[key] for key in kept}, "version": sys.argv[2]}, indent=2))
EOF
chmod -R u=rwX,go=rX "${LIB}/resources"

# While this package is here, its entry is the one in the menu. The host's entry stays for the
# desktop portal, which knows the host by the name `ghostdesk`, but is not shown.
install -m644 "${SOURCE_DIR}/linux/packaging/${PKG}.desktop" "$APPS/"
{ cat "${SOURCE_DIR}/linux/packaging/ghostdesk.desktop"; echo "NoDisplay=true"; } > "${APPS}/ghostdesk.desktop"
install -Dm644 "${SOURCE_DIR}/web/icon.svg" "${STAGE}/usr/share/icons/hicolor/scalable/apps/${PKG}.svg"
install -Dm644 "${SOURCE_DIR}/web/icon-512.png" "${STAGE}/usr/share/icons/hicolor/512x512/apps/${PKG}.png"

# ---- licences ----

install -m644 "${RUNTIME}/LICENSE" "${DOC}/LICENSE.electron"
gzip -9nc "${RUNTIME}/LICENSES.chromium.html" > "${DOC}/LICENSES.chromium.html.gz"
install -m644 "${APP}/node_modules/react/LICENSE" "${DOC}/LICENSE.react"
install -m644 "${APP}/node_modules/jsqr/LICENSE" "${DOC}/LICENSE.jsqr"
cat > "${DOC}/copyright" <<EOF
Format: https://www.debian.org/doc/packaging-manuals/copyright-format/1.0/
Upstream-Name: ghostdesk
Source: https://github.com/faycalrafa/ghostdesk

Files: *
Copyright: 2026 Faycal Rafa
           2025-2026 Lewis Orton (TailRemote, https://github.com/LewisOrton/tailremote)
License: AGPL-3.0-only
 This program is free software: you can redistribute it and/or modify
 it under the terms of the GNU Affero General Public License version 3
 as published by the Free Software Foundation.
 .
 See https://www.gnu.org/licenses/agpl-3.0.en.html for the full license text.

Files: usr/lib/${PKG}/*
Copyright: Electron contributors, GitHub Inc., The Chromium Authors and others
License: Expat and others
 Electron $(cat "${RUNTIME}/version"), unchanged except for its file name and fewer languages.
 Its licence is in LICENSE.electron, those of Chromium, Node.js, FFmpeg and
 the other parts are in LICENSES.chromium.html.gz, both in this folder.

Files: usr/lib/${PKG}/resources/app/*
Copyright: 2026 Faycal Rafa; Meta Platforms, Inc. and affiliates (React); Cosmo Wolfe (jsQR); Lewis Orton (TailRemote)
License: AGPL-3.0-only and Expat and Apache-2.0
 React is included under the licence in LICENSE.react in this folder,
 jsQR (which reads QR pictures) under the one in LICENSE.jsqr.
EOF
chmod 644 "${DOC}/copyright"

# ---- control ----

# What Electron links to (dpkg-shlibdeps on Ubuntu 24.04), and xdg-open for web addresses. Written down
# because the computers that build this have no desktop.
DEPENDS="ghostdesk (= ${VERSION}), libasound2t64 | libasound2, libatk-bridge2.0-0t64 | libatk-bridge2.0-0"
DEPENDS+=", libatk1.0-0t64 | libatk1.0-0, libatspi2.0-0t64 | libatspi2.0-0, libc6 (>= 2.34), libcairo2"
DEPENDS+=", libcups2t64 | libcups2, libdbus-1-3, libexpat1, libgbm1, libgcc-s1, libglib2.0-0t64 | libglib2.0-0"
DEPENDS+=", libgtk-3-0t64 | libgtk-3-0, libnspr4, libnss3 (>= 2:3.30), libpango-1.0-0, libudev1, libx11-6, libxcb1"
DEPENDS+=", libxcomposite1, libxdamage1, libxext6, libxfixes3, libxkbcommon0, libxrandr2, xdg-utils"

cat > "${STAGE}/DEBIAN/control" <<EOF
Package: ${PKG}
Version: ${VERSION}
Section: net
Priority: optional
Architecture: ${ARCH}
Maintainer: Faycal Rafa <rafafaycal@gmail.com>
Homepage: https://github.com/faycalrafa/ghostdesk
Installed-Size: $(du -sk --exclude=DEBIAN "$STAGE" | cut -f1)
Depends: ${DEPENDS}
Description: Lightsout — the desktop app
 A window for the Lightsout host on this computer: devices, remote control,
 pictures of their screens, files, chat, sound, casting and walkie-talkie.
 This package provides the desktop UI for Lightsout.
EOF

cat > "${STAGE}/DEBIAN/preinst" <<'EOF'
#!/bin/sh
set -e
if [ "$1" = "install" ] || [ "$1" = "upgrade" ]; then
    dpkg-divert --package ghostdesk-desktop --add --rename \
        --divert /usr/share/applications/ghostdesk.desktop.distrib /usr/share/applications/ghostdesk.desktop
fi
EOF
cat > "${STAGE}/DEBIAN/postrm" <<'EOF'
#!/bin/sh
set -e
if [ "$1" = "remove" ] || [ "$1" = "abort-install" ] || [ "$1" = "disappear" ]; then
    dpkg-divert --package ghostdesk-desktop --remove --rename \
        --divert /usr/share/applications/ghostdesk.desktop.distrib /usr/share/applications/ghostdesk.desktop
fi
EOF
chmod 755 "${STAGE}/DEBIAN/preinst" "${STAGE}/DEBIAN/postrm"
# The menu and the icon cache are refreshed by the triggers of desktop-file-utils and hicolor-icon-theme.

mkdir -p "$OUT_DIR"
DEB="${OUT_DIR}/${PKG}_${VERSION}_${ARCH}.deb"
dpkg-deb --build --root-owner-group -Zxz -z9 "$STAGE" "$DEB"
echo "Built ${DEB} ($(wc -c < "$DEB" | tr -d ' ') bytes)"
