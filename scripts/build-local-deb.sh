#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VERSION="$(tr -d '[:space:]' < "${ROOT}/VERSION")"
OUT_DIR="${ROOT}/dist"
mkdir -p "$OUT_DIR"

echo "==> Building GhostDesk ${VERSION} (Full Desktop)"
cmake -S "${ROOT}/linux" -B "${ROOT}/linux/build-full" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DTAILREMOTE_VERSION="${VERSION}" \
    -DGHOSTDESK_ENABLE_HUB_UI=ON
cmake --build "${ROOT}/linux/build-full"
ctest --test-dir "${ROOT}/linux/build-full" --output-on-failure

echo "==> Building GhostDesk ${VERSION} (Headless CLI-only)"
cmake -S "${ROOT}/linux" -B "${ROOT}/linux/build-headless" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DTAILREMOTE_VERSION="${VERSION}" \
    -DGHOSTDESK_ENABLE_HUB_UI=OFF
cmake --build "${ROOT}/linux/build-headless"

echo "==> Packaging .deb files into ${OUT_DIR}"
bash "${ROOT}/linux/packaging/deb/build-deb.sh" \
    --binary "${ROOT}/linux/build-full/ghostdesk" \
    --version "${VERSION}" \
    --variant full \
    --out-dir "${OUT_DIR}"

bash "${ROOT}/linux/packaging/deb/build-deb.sh" \
    --binary "${ROOT}/linux/build-headless/ghostdesk-cli" \
    --version "${VERSION}" \
    --variant headless \
    --out-dir "${OUT_DIR}"

ls -lh "${OUT_DIR}"/*.deb
