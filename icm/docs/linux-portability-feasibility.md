# Linux Portability Feasibility Study

Can one GhostDesk release install on any Wayland distribution and work as it does on KDE neon?
Studied 2026-12-24 against v1.4.2 and the local `linux/build-full/ghostdesk` binary.

## 1. Verdict

- **Installable on mainstream Wayland distributions: feasible.** The host is plain C with few
  linked libraries, the capture and input backends already cover KDE, GNOME, and wlroots, and the
  release already includes a relocatable bundle (`ghostdesk-ota_<ver>_<arch>.tar.gz`).
- **Literally any distribution: no.** musl systems, systems without systemd, and glibc older than
  the build baseline need separate builds or code.
- **Identical behaviour everywhere: no.** Screen-off, virtual displays, and unlock depend on the
  compositor. Hardware encoding depends on the distribution's codec policy.

## 2. What blocks it today

| Blocker | Evidence | Fix | Size |
|---|---|---|---|
| Installer is Debian-only | `install.sh` requires `dpkg` and `apt-get` | Detect the package family; fall back to the bundle | Medium |
| Installer fails after download | `log` writes to stdout inside `download_and_verify`, so `deb_path` captures log lines as well as the path; the old package is already removed by then | Send `log` to stderr | Small |
| No Fedora, openSUSE, or Arch package is built | `release.yml` only builds `.deb`, although `linux/README.md` documents a `.pkg.tar.zst` | Add packages, or point those users to the bundle | Medium |
| Non-Debian systems get Arch commands | `tr_update_platform_key()` returns `linux-arch-x86_64` for everything else | Use the OTA path for unknown systems | Small |
| `libei` and `libsystemd` are hard-linked | Both are `NEEDED` entries, so the program will not start without them | Load `libei` with `dlopen`, like VA-API and Cairo already are | Medium |
| glibc 2.38 or newer is required | `__isoc23_*` symbols from building on Ubuntu 24.04 | Build on an older baseline | Medium |
| Fixed `/usr` paths | systemd unit `ExecStart`, web directory, desktop entry | Generate the unit from the install prefix | Small |

## 3. Expected result by distribution

"Expected" means derived from code and library requirements. Only KDE neon is running here; no other
distribution was booted for this study.

| Distribution | Install | Notes |
|---|---|---|
| Ubuntu 24.04+, KDE neon, Debian 13 | Works or expected with today's `.deb` | glibc is new enough |
| Fedora KDE / Workstation | Expected with an `.rpm` or the bundle | Stock Mesa omits H.264/H.265 acceleration; AMD users need RPM Fusion's driver or fall back to CPU encoding |
| Arch, CachyOS, EndeavourOS, Omarchy | Expected with a package or the bundle | Closest match after Ubuntu |
| openSUSE Tumbleweed | Expected with an `.rpm` or the bundle | Codec packages need checking |
| Bazzite, SteamOS, Silverblue | Likely with the bundle in `~/.local` | Read-only `/usr`; the gamepad rule goes in `/etc` |
| Debian 12 | Needs the older baseline | glibc 2.36 |
| NixOS | Needs a Nix package | No standard library paths |
| Alpine, postmarketOS | Separate build | musl |
| Void, Artix, Gentoo with OpenRC | Not planned | No systemd user services or `libsystemd` |

## 4. Expected result by desktop

| Feature | KDE Plasma 6 | GNOME | Hyprland / Sway | Others (COSMIC, Niri, River) |
|---|---|---|---|---|
| Stream, input, audio | Yes | Yes | Yes | Depends on portal or wlroots support |
| Virtual display | Plasma 6.5+ | Yes, after approval | Yes | Not guaranteed |
| Physical screen off | Yes | **Missing:** no GNOME branch in `tr_kde_power.c` | Yes | Missing |
| Isolated new session | Yes (`kwin_wayland`) | Only if KWin or Sway is installed | Sway; Hyprland needs Sway or KWin | Only if KWin or Sway is installed |
| Remote unlock | Yes | Needs testing | Needs testing | Needs testing |
| Virtual gamepad | Yes | Yes | Yes | Yes; it is a kernel feature |

COSMIC's support for remote input through its portal could not be confirmed.

## 5. Packaging options

| Option | Decision | Reason |
|---|---|---|
| Portable bundle in `~/.local` plus a universal `install.sh` | **Recommended base** | Reuses the OTA bundle and updater; works on read-only systems |
| Native `.deb`, `.rpm`, and Arch packages | **Recommended on top** | Installs dependencies and the gamepad udev rule properly |
| AppImage | Skip | Same library limits as the bundle, and still needs a service and udev rule |
| Flatpak | Skip | The sandbox conflicts with `uinput`, PAM unlock, KScreen, and compositor launching |
| Fully static binary | Not possible | GPU encoders and PAM must load from the host system |

## 6. Recommended path

1. Fix `install.sh` now; it affects current Debian and Ubuntu users.
2. Make `libei` optional at runtime and choose the glibc baseline.
3. Make the bundle self-installing, with a unit file generated for its location.
4. Teach `install.sh` to choose `.deb`, `.rpm`, Arch package, or bundle, and to report missing
   codecs, portal, or PipeWire before finishing.
5. Add install-and-start checks in CI containers for Debian, Fedora, Arch, and openSUSE. Containers
   prove installation and library loading only.
6. Test streaming in real GNOME, Fedora KDE, and Arch sessions before calling them supported.
7. Add GNOME screen-off.

Steps 1–5 make GhostDesk installable. Steps 6–7 support the claim that it works as it does now.

## 7. Sources

- Local evidence: `readelf -d` and `readelf -V` on the v1.4.2 build, and the files named above.
- [Fedora Hardware Video Acceleration](https://fedoraproject.org/wiki/Hardware_Video_Acceleration)
- [Fedora discussion: codecs not accelerated on AMD since Fedora 37](https://discussion.fedoraproject.org/t/proprietary-video-codecs-are-no-longer-hardware-accelerated-by-default-on-amd-gpus-since-fedora-37/73723)
- [Debian package tracker: libei](https://tracker.debian.org/pkg/libei)
