#!/usr/bin/env bash
# GhostDesk one-line installer for Debian/Ubuntu/KDE neon.
# Usage:
#   curl -fsSL https://github.com/faycalrafa/ghostdesk/releases/latest/download/install.sh | bash
#   curl -fsSL https://github.com/faycalrafa/ghostdesk/releases/latest/download/install.sh | bash -s -- --headless
set -euo pipefail

REPO="faycalrafa/ghostdesk"
VARIANT="full"
DO_AUTHORIZE=1
PREAPPROVE=0
REQUESTED_VERSION=""
TMPDIR_WORK=""
HAD_DESKTOP=0

cleanup() {
  if [[ -n "${TMPDIR_WORK}" && -d "${TMPDIR_WORK}" ]]; then
    rm -rf "${TMPDIR_WORK}"
  fi
}
trap cleanup EXIT

log()  { printf '[ghostdesk-install] %s\n' "$*" >&2; }
warn() { printf '[ghostdesk-install] WARNING: %s\n' "$*" >&2; }
die()  { printf '[ghostdesk-install] ERROR: %s\n' "$*" >&2; exit 1; }

usage() {
  cat <<'EOF'
GhostDesk installer

Options:
  --headless        Install ghostdesk-headless (CLI daemon only, zero GUI deps)
  --no-authorize    Skip running 'ghostdesk authorize' after install
  --preapprove-portal
                    On KDE, let 'ghostdesk authorize' allow GhostDesk without asking
  --version <ver>   Install a specific release version (e.g. 1.4.0 or v1.4.0)
  -h, --help        Show this help message
EOF
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --headless)
      VARIANT="headless"
      shift
      ;;
    --no-authorize)
      DO_AUTHORIZE=0
      shift
      ;;
    --preapprove-portal)
      PREAPPROVE=1
      shift
      ;;
    --version)
      [[ $# -ge 2 ]] || die "--version requires a value"
      REQUESTED_VERSION="${2#v}"
      shift 2
      ;;
    --version=*)
      REQUESTED_VERSION="${1#--version=}"
      REQUESTED_VERSION="${REQUESTED_VERSION#v}"
      shift
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      die "Unknown option: $1 (try --help)"
      ;;
  esac
done

detect_arch() {
  local machine
  machine="$(uname -m)"
  case "${machine}" in
    x86_64|amd64)   echo "amd64" ;;
    aarch64|arm64)  echo "arm64" ;;
    *) die "Unsupported architecture: ${machine} (supported: amd64, arm64)" ;;
  esac
}

require_cmd() {
  command -v "$1" >/dev/null 2>&1 || die "Required command not found: $1"
}

run_sudo() {
  if [[ "${EUID}" -eq 0 ]]; then
    "$@"
  else
    require_cmd sudo
    sudo "$@"
  fi
}

stop_existing() {
  log "Stopping any running GhostDesk services and processes..."
  if command -v systemctl >/dev/null 2>&1; then
    local unit
    for unit in app-ghostdesk.service ghostdesk-host.service; do
      systemctl --user stop "${unit}" 2>/dev/null || true
      systemctl --user disable "${unit}" 2>/dev/null || true
    done
    systemctl --user stop ghostdesk-panel.service 2>/dev/null || true
  fi
  pkill -x ghostdesk 2>/dev/null || true
  pkill -x ghostdesk-cli 2>/dev/null || true
  sleep 0.5
}

uninstall_existing_packages() {
  # ghostdesk-desktop needs exactly its own ghostdesk, so it leaves with it and comes back afterwards.
  if [[ "${VARIANT}" == "full" && "$(dpkg-query -W -f='${db:Status-Status}' ghostdesk-desktop 2>/dev/null)" == "installed" ]]; then
    HAD_DESKTOP=1
  fi
  local to_purge=()
  for pkg in ghostdesk ghostdesk-headless; do
    if dpkg -s "${pkg}" >/dev/null 2>&1; then
      to_purge+=("${pkg}")
    fi
  done
  if [[ ${#to_purge[@]} -gt 0 ]]; then
    log "Removing existing package(s): ${to_purge[*]}"
    run_sudo apt-get purge -y "${to_purge[@]}" || run_sudo dpkg --purge "${to_purge[@]}" || true
  fi

  local ota_dir="${XDG_DATA_HOME:-${HOME}/.local/share}/ghostdesk/ota"
  if [[ -d "${ota_dir}" ]]; then
    log "Clearing previous user-space OTA staging directory..."
    rm -rf "${ota_dir}"
  fi
}

resolve_version() {
  if [[ -n "${REQUESTED_VERSION}" ]]; then
    echo "${REQUESTED_VERSION}"
    return
  fi
  local api_url="https://api.github.com/repos/${REPO}/releases/latest"
  local tag=""
  tag="$(curl -fsSL -H 'Accept: application/vnd.github+json' "${api_url}" \
    | sed -n 's/.*"tag_name"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' \
    | head -n1)"
  [[ -n "${tag}" ]] || die "Failed to determine latest release tag from ${api_url}"
  echo "${tag#v}"
}

download_and_verify() {
  local ver="$1"
  local arch="$2"
  local deb_name="$3_${ver}_${arch}.deb"
  local base_url="https://github.com/${REPO}/releases/download/v${ver}"

  TMPDIR_WORK="$(mktemp -d)"
  log "Downloading ${deb_name} (v${ver})..."
  curl -fL --progress-bar -o "${TMPDIR_WORK}/${deb_name}" "${base_url}/${deb_name}" \
    || die "Could not download ${base_url}/${deb_name}"

  log "Downloading SHA256SUMS.txt..."
  curl -fsSL -o "${TMPDIR_WORK}/SHA256SUMS.txt" "${base_url}/SHA256SUMS.txt" \
    || die "Could not download ${base_url}/SHA256SUMS.txt"

  local expected actual
  expected="$(grep -E "[[:space:]]\*?${deb_name}$" "${TMPDIR_WORK}/SHA256SUMS.txt" | awk '{print $1}' | head -n1)"
  [[ -n "${expected}" ]] || die "No SHA-256 entry found for ${deb_name} in SHA256SUMS.txt"

  actual="$(sha256sum "${TMPDIR_WORK}/${deb_name}" | awk '{print $1}')"
  if [[ "${expected}" != "${actual}" ]]; then
    die "SHA-256 mismatch for ${deb_name}: expected ${expected}, got ${actual}"
  fi
  log "Checksum verified (${actual:0:12}...)"
  echo "${TMPDIR_WORK}/${deb_name}"
}

install_package() {
  local deb_path="$1"
  log "Installing ${deb_path}..."
  if ! run_sudo apt-get install -y "${deb_path}"; then
    warn "apt-get install failed; retrying with dpkg -i && apt-get install -f -y"
    run_sudo dpkg -i "${deb_path}" || true
    run_sudo apt-get install -f -y
  fi
}

start_service() {
  local bin_name="ghostdesk"
  if [[ "${VARIANT}" == "headless" ]]; then
    bin_name="ghostdesk-cli"
  fi
  require_cmd "${bin_name}"

  if [[ "${VARIANT}" == "full" ]] && command -v systemctl >/dev/null 2>&1; then
    if systemctl --user show-environment >/dev/null 2>&1; then
      log "Enabling and starting app-ghostdesk.service..."
      systemctl --user daemon-reload || true
      if systemctl --user enable --now app-ghostdesk.service; then
        sleep 1
        return
      fi
      warn "Could not start via systemd --user; falling back to '${bin_name} up'"
    fi
  fi

  log "Starting GhostDesk via '${bin_name} up'..."
  "${bin_name}" up || warn "'${bin_name} up' returned a non-zero status"
  sleep 1
}

maybe_authorize() {
  if [[ "${VARIANT}" == "headless" || "${DO_AUTHORIZE}" -eq 0 ]]; then
    return
  fi
  if [[ -z "${WAYLAND_DISPLAY:-}" ]]; then
    log "No Wayland display detected; skipping interactive 'ghostdesk authorize'."
    log "Run 'ghostdesk authorize' inside your desktop session when ready."
    return
  fi
  local args=()
  if [[ "${PREAPPROVE}" -eq 1 ]]; then
    args+=(--preapprove)
  fi
  if [[ -t 0 || -r /dev/tty ]]; then
    log "Running one-time desktop portal authorization ('ghostdesk authorize')..."
    if [[ -t 0 ]]; then
      ghostdesk authorize ${args[@]+"${args[@]}"} || warn "Authorization skipped or cancelled; run 'ghostdesk authorize' later."
    else
      ghostdesk authorize ${args[@]+"${args[@]}"} </dev/tty || warn "Authorization skipped or cancelled; run 'ghostdesk authorize' later."
    fi
  else
    log "Non-interactive shell; run 'ghostdesk authorize' inside your desktop session."
  fi
}

main() {
  require_cmd curl
  require_cmd dpkg
  require_cmd sha256sum
  require_cmd awk
  require_cmd sed

  local arch ver deb_path bin_name package="ghostdesk"
  [[ "${VARIANT}" == "headless" ]] && package="ghostdesk-headless"
  arch="$(detect_arch)"
  ver="$(resolve_version)"
  log "Target: GhostDesk ${VARIANT} v${ver} (${arch})"

  stop_existing
  uninstall_existing_packages
  deb_path="$(download_and_verify "${ver}" "${arch}" "${package}")"
  install_package "${deb_path}"
  if [[ "${HAD_DESKTOP}" -eq 1 ]]; then
    if deb_path="$(download_and_verify "${ver}" "${arch}" ghostdesk-desktop)"; then
      install_package "${deb_path}"
    else
      warn "The desktop app was not installed again; its package is on the release page."
    fi
  fi
  start_service
  maybe_authorize

  if [[ "${VARIANT}" == "headless" ]]; then
    bin_name="ghostdesk-cli"
  else
    bin_name="ghostdesk"
  fi

  printf '\n'
  log "GhostDesk v${ver} installation complete!"
  printf '\n'
  "${bin_name}" status || true
  printf '\n'
  "${bin_name}" code || true
}

main
