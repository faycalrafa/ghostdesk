#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT_DIR="${ROOT}/dist/relay"

usage() {
    cat <<'EOF'
Usage: build-relay-bin.sh [--out <dir>]
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --out) OUT_DIR="${2:-}"; shift 2 ;;
        -h|--help) usage; exit 0 ;;
        *) echo "Error: unknown argument: $1" >&2; usage >&2; exit 1 ;;
    esac
done

if ! command -v docker >/dev/null 2>&1; then
    echo "Docker is needed to build lightsout-relay." >&2
    exit 1
fi

mkdir -p "$OUT_DIR"
docker build --target bin --output "type=local,dest=${OUT_DIR}" -f "${ROOT}/relay/Dockerfile" "${ROOT}/relay"

BIN_PATH="${OUT_DIR}/lightsout-relay"
if [[ ! -f "$BIN_PATH" ]]; then
    echo "Error: expected ${BIN_PATH} after Docker build." >&2
    exit 1
fi

FILE_OUT="$(file "$BIN_PATH")"
if ! printf '%s\n' "$FILE_OUT" | grep -qE 'statically linked|static-pie linked'; then
    echo "Error: ${BIN_PATH} is not statically linked (${FILE_OUT})." >&2
    exit 1
fi

echo "$BIN_PATH"
