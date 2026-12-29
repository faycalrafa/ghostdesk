#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SOURCE_DIR="$(cd "${SCRIPT_DIR}/../../.." && pwd)"
BINARY=""
VERSION=""
ARCH=""
VARIANT="full"
OUT_DIR="."
RELAY_BIN=""

usage() {
    cat <<'EOF'
Usage: build-deb.sh --binary <path> --version <ver> [--variant <full|headless>] [--arch <amd64|arm64>] [--relay-bin <path>] [--out-dir <dir>] [--source-dir <dir>]
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --binary) BINARY="${2:-}"; shift 2 ;;
        --version) VERSION="${2:-}"; shift 2 ;;
        --variant) VARIANT="${2:-}"; shift 2 ;;
        --arch) ARCH="${2:-}"; shift 2 ;;
        --relay-bin) RELAY_BIN="${2:-}"; shift 2 ;;
        --out-dir) OUT_DIR="${2:-}"; shift 2 ;;
        --source-dir) SOURCE_DIR="${2:-}"; shift 2 ;;
        -h|--help) usage; exit 0 ;;
        *) echo "Error: unknown argument: $1" >&2; usage >&2; exit 1 ;;
    esac
done

if [[ -z "$BINARY" || ! -f "$BINARY" ]]; then
    echo "Error: --binary must point to an existing file." >&2
    exit 1
fi
if [[ -n "$RELAY_BIN" && ! -f "$RELAY_BIN" ]]; then
    echo "Error: --relay-bin must point to an existing file." >&2
    exit 1
fi
if [[ "$VARIANT" != "full" && "$VARIANT" != "headless" ]]; then
    echo "Error: --variant must be 'full' or 'headless' (got '${VARIANT}')." >&2
    exit 1
fi

VERSION="${VERSION#v}"
if [[ -z "$VERSION" || ! "$VERSION" =~ ^[0-9][A-Za-z0-9.+:~-]*$ ]]; then
    echo "Error: --version must be a valid Debian version (got '${VERSION}')." >&2
    exit 1
fi

if [[ -z "$ARCH" ]]; then
    if command -v dpkg >/dev/null 2>&1; then
        ARCH="$(dpkg --print-architecture)"
    else
        case "$(uname -m)" in
            x86_64|amd64) ARCH="amd64" ;;
            aarch64|arm64) ARCH="arm64" ;;
            *) echo "Error: unsupported architecture: $(uname -m)" >&2; exit 1 ;;
        esac
    fi
fi

if [[ "$ARCH" != "amd64" && "$ARCH" != "arm64" ]]; then
    echo "Error: --arch must be 'amd64' or 'arm64' (got '${ARCH}')." >&2
    exit 1
fi

command -v dpkg-deb >/dev/null 2>&1 || { echo "Error: dpkg-deb is required." >&2; exit 1; }

if command -v ldd >/dev/null 2>&1; then
    LDD_OUT="$(ldd "$BINARY" 2>&1 || true)"
    if printf '%s\n' "$LDD_OUT" | grep -qiE 'libgtk|libgdk|libQt[0-9]|libwebkit'; then
        echo "Error: unexpected GUI toolkit dependency in ${BINARY}" >&2
        exit 1
    fi
    if printf '%s\n' "$LDD_OUT" | grep -qiE 'libcairo|libpango|libwayland-cursor'; then
        echo "Error: ${VARIANT} build must not link Cairo/Pango/cursor libraries" >&2
        exit 1
    fi
fi

if [[ "$VARIANT" == "full" ]]; then
    PKG_NAME="ghostdesk"
    BIN_NAME="ghostdesk"
    SVC_NAME="app-ghostdesk.service"
    DLOPEN_DEPENDS="curl, libcurl4t64 | libcurl4, libxkbcommon0, libpng16-16t64 | libpng16-16"
    PKG_DESC="Lightsout — native Wayland remote desktop host (Full Desktop)"
else
    PKG_NAME="ghostdesk-headless"
    BIN_NAME="ghostdesk-cli"
    SVC_NAME="ghostdesk-headless.service"
    DLOPEN_DEPENDS="curl, libcurl4t64 | libcurl4, libxkbcommon0, libpng16-16t64 | libpng16-16"
    PKG_DESC="Lightsout — ultra-light headless CLI-only remote desktop host"
fi

# A build folder keeps the GHOSTDESK_VERSION it was first configured with. A binary for another processor says nothing here.
BUILT="$("$BINARY" --version 2>/dev/null | awk 'NR == 1 {print $2}' || true)"
if [[ -n "$BUILT" && "$BUILT" != "$VERSION" ]]; then
    echo "The program says version ${BUILT}, not ${VERSION}: configure with -DGHOSTDESK_VERSION=${VERSION} and build again." >&2
    exit 1
fi

WORK_DIR="$(mktemp -d)"
STAGE_DIR="${WORK_DIR}/pkg"
SHLIB_DIR="${WORK_DIR}/shlib"
trap 'rm -rf "$WORK_DIR"' EXIT
mkdir -p "$STAGE_DIR" "$SHLIB_DIR"

install -Dm755 "$BINARY" "${STAGE_DIR}/usr/bin/${BIN_NAME}"
if command -v strip >/dev/null 2>&1; then
    strip --strip-all -R .comment -R .note.gnu.gold-version -R .note.ABI-tag \
        "${STAGE_DIR}/usr/bin/${BIN_NAME}"
fi

if [[ -n "$RELAY_BIN" ]]; then
    install -Dm755 "$RELAY_BIN" "${STAGE_DIR}/usr/lib/${PKG_NAME}/lightsout-relay"
fi

install -Dm644 "${SOURCE_DIR}/linux/packaging/${SVC_NAME}" \
    "${STAGE_DIR}/usr/lib/systemd/user/${SVC_NAME}"
if [[ "$VARIANT" == "full" ]]; then
    # An enabled old name still starts the new unit.
    ln -s "$SVC_NAME" "${STAGE_DIR}/usr/lib/systemd/user/ghostdesk-host.service"
    ln -s "$BIN_NAME" "${STAGE_DIR}/usr/bin/lightsout"
fi

install -Dm644 "${SOURCE_DIR}/linux/packaging/60-ghostdesk-uinput.rules" \
    "${STAGE_DIR}/usr/lib/udev/rules.d/60-ghostdesk-uinput.rules"

install -dm755 "${STAGE_DIR}/usr/share/ghostdesk/web"
cp -a "${SOURCE_DIR}/web/." "${STAGE_DIR}/usr/share/ghostdesk/web/"
rm -f "${STAGE_DIR}/usr/share/ghostdesk/web/CONTEXT.md"
if [[ -f "${SOURCE_DIR}/scripts/minify-web.py" ]]; then
    python3 "${SOURCE_DIR}/scripts/minify-web.py" "${STAGE_DIR}/usr/share/ghostdesk/web"
fi

if [[ "$VARIANT" == "full" ]]; then
    install -Dm644 "${SOURCE_DIR}/linux/packaging/ghostdesk.desktop" \
        "${STAGE_DIR}/usr/share/applications/ghostdesk.desktop"
    install -dm755 "${STAGE_DIR}/usr/share/icons/hicolor/scalable/apps"
    ln -s /usr/share/ghostdesk/web/icon.svg \
        "${STAGE_DIR}/usr/share/icons/hicolor/scalable/apps/ghostdesk.svg"
    if [[ -f "${SOURCE_DIR}/linux/packaging/ghostdesk-tray.svg" ]]; then
        install -Dm644 "${SOURCE_DIR}/linux/packaging/ghostdesk-tray.svg" \
            "${STAGE_DIR}/usr/share/icons/hicolor/scalable/apps/ghostdesk-tray.svg"
    fi
    if [[ -f "${SOURCE_DIR}/web/icon-512.png" ]]; then
        install -Dm644 "${SOURCE_DIR}/web/icon-512.png" \
            "${STAGE_DIR}/usr/share/icons/hicolor/512x512/apps/ghostdesk.png"
    fi
fi

install -dm755 "${STAGE_DIR}/usr/share/doc/${PKG_NAME}"
cat > "${STAGE_DIR}/usr/share/doc/${PKG_NAME}/copyright" <<'EOF'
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
EOF
if [[ -n "$RELAY_BIN" ]]; then
    cat >> "${STAGE_DIR}/usr/share/doc/${PKG_NAME}/copyright" <<EOF

Files: usr/lib/${PKG_NAME}/lightsout-relay
Copyright: 2026 Faycal Rafa and the authors of the Rust crates in relay/Cargo.toml
License: AGPL-3.0-only and MIT and Apache-2.0 and ISC
EOF
fi
chmod 0644 "${STAGE_DIR}/usr/share/doc/${PKG_NAME}/copyright"

INSTALLED_SIZE="$(du -sk "${STAGE_DIR}" | awk '{print $1}')"

SHLIBS_DEPENDS=""
if command -v dpkg-shlibdeps >/dev/null 2>&1; then
    mkdir -p "${SHLIB_DIR}/debian"
    cat > "${SHLIB_DIR}/debian/control" <<EOF
Source: ${PKG_NAME}

Package: ${PKG_NAME}
Architecture: ${ARCH}
EOF
    SHLIBS_OUT="$(cd "$SHLIB_DIR" && dpkg-shlibdeps -O "${STAGE_DIR}/usr/bin/${BIN_NAME}" 2>/dev/null || true)"
    SHLIBS_DEPENDS="$(printf '%s\n' "$SHLIBS_OUT" | sed -n 's/^shlibs:Depends=//p' | head -n 1)"
fi

if [[ -n "$SHLIBS_DEPENDS" ]]; then
    DEPENDS="${SHLIBS_DEPENDS}, ${DLOPEN_DEPENDS}"
else
    DEPENDS="libc6, libssl3t64 | libssl3, libwayland-client0, libpipewire-0.3-0t64 | libpipewire-0.3-0, libsystemd0, libei1, ${DLOPEN_DEPENDS}"
fi

if [[ "$ARCH" == "amd64" ]]; then
    RECOMMENDS="libva2, libva-drm2, mesa-va-drivers, intel-media-va-driver, libx264-164 | libx264-163 | libopenh264-7, xdg-desktop-portal, xdg-desktop-portal-kde | xdg-desktop-portal-gnome, kscreen, wl-clipboard, libopus0, fonts-noto-color-emoji"
else
    RECOMMENDS="libva2, libva-drm2, mesa-va-drivers, libx264-164 | libx264-163 | libopenh264-7, xdg-desktop-portal, xdg-desktop-portal-kde | xdg-desktop-portal-gnome, kscreen, wl-clipboard, libopus0, fonts-noto-color-emoji"
fi

install -dm755 "${STAGE_DIR}/DEBIAN"
cat > "${STAGE_DIR}/DEBIAN/control" <<EOF
Package: ${PKG_NAME}
Version: ${VERSION}
Section: net
Priority: optional
Architecture: ${ARCH}
Maintainer: Faycal Rafa <rafafaycal@gmail.com>
Homepage: https://github.com/faycalrafa/ghostdesk
Installed-Size: ${INSTALLED_SIZE}
Depends: ${DEPENDS}
Recommends: ${RECOMMENDS}
Suggests: tailscale, libnotify-bin, libpam0g
Description: ${PKG_DESC}
 Lightweight pure-C11 P2P remote desktop host for Ubuntu, KDE neon, and Debian
 Wayland sessions with hardware VA-API/NVENC 720p30/60 game streaming,
 screen-off virtual sessions, and Win+L PAM remote unlock.
 A Faycal Rafa project (https://github.com/faycalrafa/ghostdesk).
EOF
chmod 0644 "${STAGE_DIR}/DEBIAN/control"

cat > "${STAGE_DIR}/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
if [ "$1" = "configure" ]; then
    command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database -q /usr/share/applications || true
    command -v gtk-update-icon-cache >/dev/null 2>&1 && gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor || true
    command -v modprobe >/dev/null 2>&1 && modprobe uinput || true
    command -v udevadm >/dev/null 2>&1 && udevadm control --reload || true
    command -v udevadm >/dev/null 2>&1 && udevadm trigger --sysname-match=uinput || true
fi
EOF
chmod 0755 "${STAGE_DIR}/DEBIAN/postinst"

cat > "${STAGE_DIR}/DEBIAN/postrm" <<'EOF'
#!/bin/sh
set -e
if [ "$1" = "remove" ] || [ "$1" = "purge" ]; then
    command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database -q /usr/share/applications || true
    command -v gtk-update-icon-cache >/dev/null 2>&1 && gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor || true
fi
EOF
chmod 0755 "${STAGE_DIR}/DEBIAN/postrm"

mkdir -p "$OUT_DIR"
DEB_PATH="${OUT_DIR}/${PKG_NAME}_${VERSION}_${ARCH}.deb"
dpkg-deb --build --root-owner-group -Zxz -z9 -Sextreme "$STAGE_DIR" "$DEB_PATH"

DEB_BYTES="$(wc -c < "$DEB_PATH" | tr -d ' ')"
echo "Built ${DEB_PATH} (${DEB_BYTES} bytes)"
