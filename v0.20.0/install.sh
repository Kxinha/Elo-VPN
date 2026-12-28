#!/bin/sh
# Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE.
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Elo installer, https://github.com/Kxinha/Elo-VPN
#
#   curl -fsSL https://raw.githubusercontent.com/Kxinha/Elo-VPN/main/install.sh | sh
#
# Downloads the package for this system (pacman, apt, dnf, zypper, yum or
# rpm-ostree), checks its SHA256 and the signature of the release, and installs
# it with the package manager. Run it again to update. "| sh -s -- uninstall"
# removes Elo, "uninstall --purge" also its networks and keys.
#
#   ELO_MIRROR=gitlab    download from GitLab
#   ELO_VERSION=0.20.0   that version instead of the newest one
#   ELO_NO_START=1       do not open Elo at the end
#   ELO_URL=...          another folder with the files of a release
set -eu
KEY='MCowBQYDK2VwAyEACCNkvNoRlGDDMkC3THKO9n6DkgBsJ7RmFPY1xqDcV5M='
main() {
  has() { command -v "$1" >/dev/null 2>&1; }
  say() { printf '%s\n' "elo: $*"; }
  die() { printf '%s\n' "elo: $*" >&2; exit 1; }
  root() {
    if [ "$(id -u)" = 0 ]; then "$@"
    elif has sudo && { sudo -n true 2>/dev/null || (: </dev/tty) 2>/dev/null; }; then sudo "$@"
    elif has pkexec; then pkexec "$@"
    else die "this needs root: install sudo or run as root"; fi
  }
  [ "$(uname -s)" = Linux ] || die "Elo runs only on Linux"
  if has pacman; then kind=arch
  elif has apt-get && has dpkg; then kind=deb
  elif has rpm-ostree && [ -e /run/ostree-booted ]; then kind=ostree
  elif has dnf || has zypper || has yum; then kind=rpm
  else die "no pacman, apt, dnf, zypper or yum here. See how to build it at https://github.com/Kxinha/Elo-VPN"; fi

  if [ "${1-}" = uninstall ]; then
    ! has pkill || pkill -x elo || :
    case $kind in
      arch) root pacman -R --noconfirm elo-vpn ;;
      deb) root apt-get remove -y elo-vpn ;;
      ostree) root rpm-ostree uninstall elo-vpn ;;
      rpm) if has dnf; then root dnf remove -y elo-vpn; elif has zypper; then root zypper --non-interactive remove elo-vpn; else root yum remove -y elo-vpn; fi ;;
    esac
    if [ "${2-}" = --purge ]; then root rm -rf /var/lib/private/elo /var/lib/elo; say "removed, with its networks and keys"
    else say "removed. Its networks and keys are still in /var/lib/private/elo"; fi
    return
  fi
  [ $# = 0 ] || die "unknown option $1"

  [ "$(uname -m)" = x86_64 ] || die "the packages are for x86_64. See how to build it at https://github.com/Kxinha/Elo-VPN"
  [ -d /run/systemd/system ] || say "warning: systemd is not running here, and Elo needs it"
  has curl || die "curl is missing"
  v=${ELO_VERSION:-}; v=${v#v}
  case ${ELO_MIRROR:-github} in
    github) site=https://raw.githubusercontent.com/Kxinha/Elo-VPN/updates
            legacy=https://github.com/Kxinha/Elo-VPN/releases/download/v$v ;;
    gitlab) site=https://gitlab.com/kxinha/Elo-VPN/-/raw/updates
            legacy=https://gitlab.com/kxinha/Elo-VPN/-/releases/v$v/downloads ;;
    *) die "ELO_MIRROR is github or gitlab" ;;
  esac
  case $v in
    '') url=$site/latest ;;
    0.[4-8].0) url=$legacy ;;
    *[!0-9.]*) die "invalid version" ;;
    *) url=$site/v$v ;;
  esac
  url=${ELO_URL:-$url}
  tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT; chmod 755 "$tmp"
  curl -fsSL -o "$tmp/SHA256SUMS" "$url/SHA256SUMS" -o "$tmp/SHA256SUMS.sig" "$url/SHA256SUMS.sig" || die "no answer from $url"
  # OpenSSL 1 cannot check this kind of signature; the SHA256 is always checked
  case $(openssl version 2>/dev/null) in
    "OpenSSL "[3-9]*)
      printf -- '-----BEGIN PUBLIC KEY-----\n%s\n-----END PUBLIC KEY-----\n' "$KEY" >"$tmp/key"
      openssl pkeyutl -verify -pubin -inkey "$tmp/key" -rawin -in "$tmp/SHA256SUMS" -sigfile "$tmp/SHA256SUMS.sig" >/dev/null 2>&1 || die "the signature of the release is not valid, nothing was installed"
      say "signature of the release checked" ;;
  esac
  case $kind in arch) p='elo-vpn-.*-x86_64\.pkg\.tar\.zst' ;; deb) p='elo-vpn_.*_amd64\.deb' ;; *) p='elo-vpn-.*\.x86_64\.rpm' ;; esac
  f=$(sed -n 's/^[0-9a-f]*  //p' "$tmp/SHA256SUMS" | grep -x "$p" | head -n 1) || die "the release has no package for this system"
  case $f in */*) die "strange file name" ;; esac
  # latest only contains the signed manifest. Download from the immutable
  # version directory, even if the next update lands in the meantime.
  if [ -z "${ELO_URL:-}$v" ]; then
    version=$(echo "$f" | sed -n 's/^elo-vpn[-_]\([0-9][0-9]*\.[0-9][0-9]*\.[0-9][0-9]*\)-.*/\1/p')
    [ -n "$version" ] || die "invalid version in package name"
    url=$site/v$version
  fi
  say "downloading $f"
  curl -fsSL -o "$tmp/$f" "$url/$f" || die "could not download $f"
  (cd "$tmp" && grep -F "  $f" SHA256SUMS | sha256sum -c - >/dev/null 2>&1) || die "$f does not match its SHA256, nothing was installed"
  chmod 644 "$tmp/$f"
  case $kind in
    arch) root pacman -U --noconfirm "$tmp/$f" ;;
    deb) root apt-get install -y "$tmp/$f" ;;
    ostree) root rpm-ostree install -y "$tmp/$f"; say "installed. Restart the PC to use it"; return ;;
    rpm)
      if has dnf; then root dnf install -y "$tmp/$f"
      elif has zypper; then root zypper --non-interactive install --allow-unsigned-rpm "$tmp/$f"
      else root yum install -y "$tmp/$f"; fi ;;
  esac
  if [ -n "${ELO_NO_START:-}" ] || [ "$(id -u)" = 0 ] || [ -z "${WAYLAND_DISPLAY:-}${DISPLAY:-}" ]; then
    say "installed. Open Elo from the menu of applications"
  else
    if pkill -x elo 2>/dev/null; then sleep 1; fi
    setsid elo >/dev/null 2>&1 </dev/null &
    say "installed. Elo is open, look for the two links next to the clock"
  fi
}
main "$@"
