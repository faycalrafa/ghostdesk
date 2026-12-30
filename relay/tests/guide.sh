#!/usr/bin/env bash
# Starts what DEPLOY.md describes, with test values and Caddy's own authority, and checks it from outside.
# Needs Docker and free ports 80, 443, 3478/udp, 8080, 49160-49415/udp. Usage: bash relay/tests/guide.sh [--keep]
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
WORK="$(mktemp -d)"
HOST="relay.guide.test"
export RELAY_IMAGE="lightsout-relay:guide" CADDYFILE="${WORK}/Caddyfile" COMPOSE_PROJECT_NAME="lightsout-guide"

compose() { docker compose --env-file "${WORK}/.env" -f "${ROOT}/docker-compose.yml" "$@"; }
cleanup() {
    [[ "${1:-}" == "keep" ]] || compose down -v --remove-orphans >/dev/null 2>&1 || true
    rm -rf "$WORK"
}
trap cleanup EXIT

ok() { echo "ok: $1"; }
fail() { echo "FAIL: $1" >&2; compose logs --tail 20 >&2 || true; exit 1; }
want() { [[ "$2" == "$3" ]] && ok "$1" || fail "$1 (got '$2', want '$3')"; }

cat > "${WORK}/.env" <<EOF
NODE_PUBLIC_IP=198.51.100.7
PUBLIC_URL=https://${HOST}
MASTER_ID=guide-1
NODE_REGION=eu
ACCESS=owner
SETUP_CODE=guide-setup-code
ADMIN_TOKEN=guide-admin-token
EOF
chmod 600 "${WORK}/.env"
{ printf '{\n\tlocal_certs\n\tskip_install_trust\n}\n'; cat "${ROOT}/Caddyfile"; } > "$CADDYFILE"

docker build -q -t "$RELAY_IMAGE" -f "${ROOT}/Dockerfile" "$ROOT" >/dev/null
compose up -d >/dev/null 2>&1 || fail "docker compose up"

req() { curl -sk --max-time 5 --resolve "${HOST}:443:127.0.0.1" "$@"; }
for _ in $(seq 60); do req -o /dev/null "https://${HOST}/healthz" && break; sleep 0.5; done

req "https://${HOST}/healthz" | grep -q '"status":"ok"' && ok "healthz over 443" || fail "healthz over 443"
code() { req -o /dev/null -w '%{http_code}' "$@" || true; }
want "admin is closed over 443" "$(code "https://${HOST}/admin")" 404
want "admin pages are closed over 443" "$(code "https://${HOST}/admin/api/stats")" 404
want "admin asks for the token on this machine" "$(curl -s -o /dev/null -w '%{http_code}' http://127.0.0.1:8080/admin)" 401

WS=(--http1.1 -H "Connection: Upgrade" -H "Upgrade: websocket" -H "Sec-WebSocket-Version: 13" -H "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==" --max-time 2)
want "server at /ws" "$(code "${WS[@]}" "https://${HOST}/ws")" 101
want "tunnel at /relay" "$(code "${WS[@]}" "https://${HOST}/relay")" 101

python3 - <<'EOF' && ok "STUN on 3478" || fail "STUN on 3478"
import os, socket
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.settimeout(3)
tid = os.urandom(12)
s.sendto(b"\x00\x01\x00\x00\x21\x12\xa4\x42" + tid, ("127.0.0.1", 3478))
a = s.recv(512)
assert a[:2] == b"\x01\x01" and a[8:20] == tid
EOF

other="$(ip -4 -o addr show scope global | awk '{split($4, a, "/"); print a[1]; exit}')"
if [[ -n "$other" ]]; then
    curl -s --max-time 2 -o /dev/null "http://${other}:8080/healthz" && fail "8080 answers on another address" || ok "8080 answers on this machine alone"
fi

pid="$(docker inspect -f '{{.State.Pid}}' "$(compose ps -q relay)")"
want "runs as 10001" "$(awk '/^Uid:/ {print $2}' "/proc/${pid}/status")" 10001
want "has no capabilities" "$(awk '/^CapEff:|^CapBnd:/ {print $2}' "/proc/${pid}/status" | sort -u)" 0000000000000000
want "gets no new rights" "$(awk '/^NoNewPrivs:/ {print $2}' "/proc/${pid}/status")" 1

[[ "${1:-}" != "--keep" ]] || trap 'cleanup keep' EXIT
