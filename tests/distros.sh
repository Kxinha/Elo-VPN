#!/bin/bash
# Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE.
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Installs, uses, updates from inside the app and removes Elo in every distro,
# each one in a container with its own systemd: distros.sh [DISTRO...]
# The packages are real builds, signed with a key made only for this test.
cd "$(dirname "$0")" || exit 1
all="arch debian:12 debian:13 ubuntu:22.04 ubuntu:24.04 ubuntu:26.04 fedora:43 fedora:44 fedora:45 leap:15.6 leap:16.0 tumbleweed alma:9 alma:10"
[ $# -gt 0 ] || set -- $all
w=${TMPDIR:-/tmp}/elo-distros; mkdir -p "$w"
mkdir -p "$w"; if [ ! -e "$w/bad/SHA256SUMS.sig" ] || [ -n "$REBUILD" ]; then
  rm -rf "${w:?}"/*; umask 022
  openssl genpkey -algorithm ed25519 -out "$w/key.pem"
  k=$(openssl pkey -in "$w/key.pem" -pubout -outform DER | tail -c 32 | xxd -p -c 64)
  WINDOWS=0 ELO_KEY=$k OUT=$w/old ../packaging/build.sh >/dev/null && ELO_KEY=$k ELO_AS=9.9.9 OUT=$w/new ../packaging/build.sh >/dev/null || exit 1
  for d in old new; do ../packaging/sign.sh "$w/$d" "$w/key.pem"; done
  cp -r "$w/new" "$w/bad"; for f in "$w"/bad/elo-vpn[-_]*; do echo x >>"$f"; done   # changed after it was signed
  cp -r "$w/new" "$w/forged"; openssl genpkey -algorithm ed25519 -out "$w/other.pem"; ../packaging/sign.sh "$w/forged" "$w/other.pem"
fi
make -s -C .. build/samples.ok && rm -rf "$w/samples" && cp -r ../build/samples "$w/" && cp distro.sh "$w/" || exit 1
image() { # a base system with systemd and curl, nothing of what Elo needs
  local apt='apt-get update -qq && DEBIAN_FRONTEND=noninteractive apt-get install -yqq --no-install-recommends systemd systemd-sysv dbus curl ca-certificates openssl polkitd procps' from run
  case $1 in
    arch) from=docker.io/archlinux/archlinux:base run='pacman -Syu --noconfirm --needed systemd curl openssl procps-ng polkit' ;;
    ubuntu:22.04) from=docker.io/library/$1 run="${apt/polkitd/policykit-1}" ;;
    debian:*|ubuntu:*) from=docker.io/library/$1 run="$apt" ;;
    fedora:*) from=registry.fedoraproject.org/$1 run='dnf install -y systemd curl openssl polkit procps-ng dbus-daemon' ;;
    leap:*) from=registry.opensuse.org/opensuse/$1 run='zypper --non-interactive install systemd curl openssl polkit procps dbus-1 gawk; zypper --non-interactive install dbus-1-daemon || :' ;;
    tumbleweed) from=registry.opensuse.org/opensuse/tumbleweed run='zypper --non-interactive install systemd curl openssl polkit procps dbus-1 dbus-1-daemon gawk' ;;
    alma:9) from=docker.io/library/almalinux:9 run='dnf install -y systemd openssl polkit procps-ng dbus-daemon epel-release && dnf install -y qt6-qtbase-gui' ;;
    alma:10) from=docker.io/library/almalinux:10 run='dnf install -y systemd openssl polkit procps-ng dbus-daemon qt6-qtbase-gui authselect pam libpwquality && authselect select local --force' ;;
  esac
  printf 'FROM %s\nRUN %s\nSTOPSIGNAL SIGRTMIN+3\nCMD ["/bin/sh","-c","exec $(command -v /usr/lib/systemd/systemd || echo /sbin/init)"]\n' "$from" "$run" | podman build -q -t "elo-distro-${1/:/-}" - >"$w/image-${1/:/-}.log" 2>&1
}
one() {
  local n=elo-d-${1//[:.]/-}
  podman image exists "elo-distro-${1/:/-}" || image "$1" || { echo "FAIL $1: base image"; return; }
  podman rm -ft0 "$n" >/dev/null 2>&1
  podman run -d --name "$n" --systemd=always --cap-add NET_ADMIN,NET_RAW,SYS_ADMIN,AUDIT_WRITE,AUDIT_CONTROL,SYS_RESOURCE -v "$w:/t:ro" "elo-distro-${1/:/-}" >/dev/null || { echo "FAIL $1: container"; return; }
  timeout "${LIMIT:-280}" podman exec "$n" bash /t/distro.sh "$1" 2>&1
  [ -n "$KEEP" ] || podman rm -ft0 "$n" >/dev/null
}
for d; do one "$d" >"$w/out-${d/:/-}" & done; wait
bad=0; for d; do o=$w/out-${d/:/-}; grep -E '^(FAIL|INFO)' "$o"; f=$(grep -c ^FAIL "$o"); p=$(grep -c ^PASS "$o"); printf '%-14s %s passed, %s failed\n' "$d" "$p" "$f"; [ "$f" = 0 ] && [ "$p" -ge 25 ] || bad=1; done
exit $bad
