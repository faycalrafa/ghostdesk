#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VERSION="$(tr -d '[:space:]' < "${ROOT}/VERSION")"
OUT_DIR="${ROOT}/dist"
mkdir -p "$OUT_DIR"

echo "==> Building Lightsout ${VERSION} (Full Desktop)"
cmake -S "${ROOT}/linux" -B "${ROOT}/linux/build-full" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DGHOSTDESK_VERSION="${VERSION}" \
    -DGHOSTDESK_ENABLE_HUB_UI=ON
cmake --build "${ROOT}/linux/build-full"
ctest --test-dir "${ROOT}/linux/build-full" --output-on-failure

echo "==> Building Lightsout ${VERSION} (Headless CLI-only)"
cmake -S "${ROOT}/linux" -B "${ROOT}/linux/build-headless" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DGHOSTDESK_VERSION="${VERSION}" \
    -DGHOSTDESK_ENABLE_HUB_UI=OFF
cmake --build "${ROOT}/linux/build-headless"

echo "==> Packaging .deb files into ${OUT_DIR}"
RELAY_ARGS=()
if command -v docker >/dev/null 2>&1 && docker info >/dev/null 2>&1; then
    echo "==> Building lightsout-relay"
    bash "${ROOT}/scripts/build-relay-bin.sh" --out "${OUT_DIR}/relay"
    RELAY_ARGS=(--relay-bin "${OUT_DIR}/relay/lightsout-relay")
else
    echo "==> Docker is not running: the packages come without the relay program"
fi

bash "${ROOT}/linux/packaging/deb/build-deb.sh" \
    --binary "${ROOT}/linux/build-full/ghostdesk" \
    --version "${VERSION}" \
    --variant full \
    ${RELAY_ARGS[@]+"${RELAY_ARGS[@]}"} \
    --out-dir "${OUT_DIR}"

bash "${ROOT}/linux/packaging/deb/build-deb.sh" \
    --binary "${ROOT}/linux/build-headless/ghostdesk-cli" \
    --version "${VERSION}" \
    --variant headless \
    ${RELAY_ARGS[@]+"${RELAY_ARGS[@]}"} \
    --out-dir "${OUT_DIR}"

if command -v bun >/dev/null 2>&1; then
    echo "==> Building the desktop app ${VERSION}"
    (cd "${ROOT}/desktop" && bun install --frozen-lockfile && bun run types && bun test && bun run build)
    bun "${ROOT}/desktop/node_modules/electron/install.js"
    bash "${ROOT}/linux/packaging/deb/build-desktop-deb.sh" --version "${VERSION}" --out-dir "${OUT_DIR}"
else
    echo "==> Bun is not installed: skipping ghostdesk-desktop"
fi

ls -lh "${OUT_DIR}"/*.deb
