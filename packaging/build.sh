#!/usr/bin/env bash
# Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE.
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Builds everything of a release in dist/:
#
#   elo-vpn-V.tar.gz                 source
#   elo-vpn-V-1-x86_64.pkg.tar.zst   Arch and derivatives
#   elo-vpn_V-1_amd64.deb            Debian, Ubuntu and derivatives
#   elo-vpn-V-1.x86_64.rpm           Fedora, openSUSE and the others
#   elo-vpn-V-windows-setup.exe      Windows 10 and 11, 64 and 32 bits
#   elo-vpn-V-windows.zip            the same installer in a .zip
#   install.sh, CHANGES.txt, SHA256SUMS
#
# The programs are compiled once, in a container of Ubuntu 22.04: the oldest
# Qt 6 and C library that Elo supports, so the same files run on every newer
# system. Those for Windows come from packaging/windows, in a container of their
# own; making that one takes a while the first time, because it compiles Qt.
# Needs podman, bsdtar, dpkg-deb and rpmbuild, and no root.
# packaging/sign.sh signs the result.
#
# Every version has a pass, 32 random bytes that only its packages carry: copies
# of Elo connect only with the same one, see src/pass.h. It is made here the
# first time and stays in ~/.config/elo-release/pass-V, or in ELO_PASSES. Keep it
# to yourself. Neither the repository nor the source in dist/ has it.
#
# For the tests: ELO_AS=9.9.9 pretends to be another version, ELO_KEY=<hex>
# builds in another release key, OUT=dir writes somewhere else, WINDOWS=0
# leaves the version for Windows out. With the first two the pass is a new one
# that nobody keeps.
set -euo pipefail
top=$(cd "$(dirname "$0")/.." && pwd)
cd "$top"
die() { echo "build: $*" >&2; exit 1; }
version=$(sed -n 's/^#define ELO_VERSION "\(.*\)".*/\1/p' src/elo.h)
grep -q "^#define ELO_VERSION \"$version\"" src/elo.c || die "src/elo.c has another version"
sed -n "/^## $version\$/,/^## /p" CHANGELOG.md | sed '/^## /d' | sed 's/^- //; /^$/d' > /tmp/elo-changes.$$
[ -s /tmp/elo-changes.$$ ] || die "CHANGELOG.md says nothing about $version"
[ -n "${ELO_AS:-}${ELO_KEY:-}${ALLOW_DIRTY:-}" ] || [ -z "$(git status --porcelain)" ] || die "commit first (or ALLOW_DIRTY=1)"
export SOURCE_DATE_EPOCH=$(git log -1 --format=%ct 2>/dev/null || date +%s)
out=${OUT:-$top/dist}
work=$(mktemp -d "${TMPDIR:-/tmp}/elo-build.XXXXXX")
trap 'rm -rf "$work" /tmp/elo-changes.$$' EXIT
rm -rf "$out"; mkdir -p "$out"

mkdir "$work/tree"
# The optional catalog and plugin sources have their own distribution channel.
git ls-files -co --exclude-standard -z -- . ':!plugins' ':!tests/plugin_try.c' ':!tests/t_plugins.cpp' ':!tests/plugins.sh' | while IFS= read -r -d '' f; do [ ! -e "$f" ] || printf '%s\0' "$f"; done | tar --null -T - -cf - | tar -C "$work/tree" -xf -
if [ -n "${ELO_AS:-}" ]; then
  sed -i "s/^#define ELO_VERSION \"$version\"/#define ELO_VERSION \"$ELO_AS\"/" "$work"/tree/src/elo.[ch]
  version=$ELO_AS
fi
[ -z "${ELO_KEY:-}" ] || sed -i "s/^#define ELO_UPDATE_KEY .*/#define ELO_UPDATE_KEY \"$ELO_KEY\"/" "$work/tree/src/update_key.h"
name=elo-vpn-$version
mv "$work/tree" "$work/$name"
tar -C "$work" --sort=name --mtime="@$SOURCE_DATE_EPOCH" --owner=0 --group=0 --numeric-owner -cf - "$name" | gzip -9n > "$out/$name.tar.gz"

# ---- the pass, only in the copy that is compiled. Nothing here shows it, not even the list of processes
some() { head -c 32 /dev/urandom | xxd -p -c 64; }
if [ -n "${ELO_AS:-}${ELO_KEY:-}" ]; then pass=$(some); else
  keep=${ELO_PASSES:-$HOME/.config/elo-release}/pass-$version
  [ -s "$keep" ] || (umask 077; mkdir -p "$(dirname "$keep")"; some > "$keep"; echo "build: a new pass for $version")
  pass=$(cat "$keep")
fi
[[ $pass =~ ^[0-9a-f]{64}$ && $pass != 0000* ]] || die "the pass of $version is not what this script makes"
h=$work/$name/src/pass.h; numbers=
for ((i = 0; i < 64; i += 2)); do numbers+=${numbers:+,}0x${pass:i:2}; done
while IFS= read -r line; do [ "$line" != '#define ELO_PASS 0' ] || line="#define ELO_PASS $numbers"; printf '%s\n' "$line"; done < src/pass.h > "$h"
[ "$(grep -c '^#define ELO_PASS 0x' "$h")" = 1 ] || die "src/pass.h does not take the pass"
unset pass numbers line

if [ "${WINDOWS:-1}" = 1 ]; then packaging/audio.sh windows; else packaging/audio.sh; fi
packaging/video.sh fetch
packaging/media.sh fetch
mkdir -p "$work/$name/build"
cp build/miniaudio.h build/rnnoise.tar.gz build/vpx.tar.gz build/ffmpeg.tar.xz build/dav1d.tar.xz "$work/$name/build/"
# ---- Windows, at the same time as the rest
if [ "${WINDOWS:-1}" = 1 ]; then
  image=localhost/elo-build-win:$(cat packaging/windows/{Containerfile,qt.sh} | sha256sum | cut -c1-12)
  podman image exists $image || podman build -t $image packaging/windows
  cp -a "$work/$name" "$work/windows"
  cp build/opus.tar.gz "$work/windows/build/"
  podman run --rm --network none -e SOURCE_DATE_EPOCH -v "$work/windows:/src:Z" -v "$out:/out:Z" $image sh /src/packaging/windows/build.sh /src /out > "$work/windows.log" 2>&1 & windows=$!
fi

image=localhost/elo-build-media:22.04
podman image exists $image || podman build -q -t $image - <<'D'
FROM docker.io/library/ubuntu:22.04
RUN export DEBIAN_FRONTEND=noninteractive; apt-get -qq update && apt-get -qq install -y --no-install-recommends gcc g++ make pkg-config libopus-dev libpipewire-0.3-dev qt6-base-dev libgl-dev binutils nasm perl meson ninja-build zlib1g-dev xz-utils && rm -rf /var/lib/apt/lists/*
D
podman run --rm --network none -v "$work/$name:/src:Z" -w /src $image make -j4 -s all QT_CFLAGS="-I/usr/include/x86_64-linux-gnu/qt6 -I/usr/include/x86_64-linux-gnu/qt6/QtCore -I/usr/include/x86_64-linux-gnu/qt6/QtGui -I/usr/include/x86_64-linux-gnu/qt6/QtWidgets -I/usr/include/x86_64-linux-gnu/qt6/QtDBus" QT_LIBS="-lQt6DBus -lQt6Widgets -lQt6Gui -lQt6Core"
stage=$work/stage
make -s -o all -C "$work/$name" DESTDIR="$stage" install
find "$stage" -exec touch -h -d "@$SOURCE_DATE_EPOCH" {} +
libc=$(objdump -T "$stage"/usr/bin/elod "$stage"/usr/lib/elo/elo-window "$stage"/usr/lib/elo/elo-media | grep -o 'GLIBC_[0-9.]*' | sed 's/GLIBC_//' | sort -V | tail -1)
qt=$(objdump -T "$stage"/usr/lib/elo/elo-window | grep -o 'Qt_6[0-9.]*' | sort -Vu | tail -1)
cxx=$(objdump -T "$stage"/usr/lib/elo/elo-window | grep -o 'GLIBCXX_[0-9.]*' | sed 's/GLIBCXX_//' | sort -V | tail -1)
echo "needs glibc $libc, libstdc++ $cxx, Qt $qt"
[ "$(printf '%s\n' 2.34 "$libc" | sort -V | tail -1)" = 2.34 ] || { echo "build.sh: Alma 9 and Leap 15.6 have an older glibc than $libc" >&2; exit 1; }
[ "$(printf '%s\n' 3.4.29 "$cxx" | sort -V | tail -1)" = 3.4.29 ] || { echo "build.sh: Alma 9 has an older libstdc++ than $cxx" >&2; exit 1; }
size=$(du -sk "$stage" | cut -f1)
functions=$(sed '/^#/d' packaging/scripts.sh)
summary='Direct virtual network between friends, with no servers in the middle'
url=https://github.com/Kxinha/Elo-VPN
who='Kxinha <110578985+Kxinha@users.noreply.github.com>'

# ---- pacman
a=$work/arch; cp -a "$stage" "$a"
{ echo "$functions"; echo 'post_install() { elo_start; }
post_upgrade() { elo_renew; }
pre_remove() { elo_stop; }
post_remove() { elo_gone; }'; } > "$a/.INSTALL"
cat > "$a/.PKGINFO" <<P
pkgname = elo-vpn
pkgbase = elo-vpn
xdata = pkgtype=pkg
pkgver = $version-1
pkgdesc = $summary
url = $url
builddate = $SOURCE_DATE_EPOCH
packager = $who
size = $((size * 1024))
arch = x86_64
license = GPL-3.0-or-later
depend = glibc
depend = gcc-libs
depend = systemd
depend = nftables
depend = iproute2
depend = curl
depend = polkit
depend = qt6-base
depend = opus
depend = libpipewire
depend = libpulse
depend = zlib
optdepend = qt6-svg: the icon of the window on X11
optdepend = xdg-desktop-portal-impl: share the screen
optdepend = noto-fonts-emoji: emoji in the chat
P
(cd "$a" && LANG=C bsdtar -czf .MTREE --format=mtree --uid 0 --gid 0 --uname root --gname root --options='!all,use-set,type,uid,gid,mode,time,size,md5,sha256,link' .PKGINFO .INSTALL usr
 LANG=C bsdtar --zstd -cf "$out/$name-1-x86_64.pkg.tar.zst" --uid 0 --gid 0 --uname root --gname root .PKGINFO .MTREE .INSTALL usr)

# ---- deb
d=$work/deb; cp -a "$stage" "$d"; mkdir -p "$d/DEBIAN" "$d/usr/share/doc/elo-vpn"
{ cat LICENSE; echo; echo "vendor/monocypher (the cryptography library):"; echo; cat vendor/LICENCE.md; echo; echo "libvpx (the VP9 codec):"; echo; cat "$work/$name/build/video/LICENSE.libvpx"; echo; echo "RNNoise (takes the noise out of the microphone):"; echo; cat "$work/$name/build/rnnoise/COPYING"; echo; echo "libyuv:"; echo; cat "$work/$name/build/video/LICENSE.libyuv"; echo; echo "FFmpeg (opens the pictures and videos of the chat, inside elo-media; built by packaging/media.sh):"; echo; cat "$work/$name/build/media/LICENSE.ffmpeg"; echo; echo "dav1d (AV1, inside elo-media):"; echo; cat "$work/$name/build/media/LICENSE.dav1d"; } > "$d/usr/share/doc/elo-vpn/copyright"
rm -r "$d/usr/share/licenses"
cat > "$d/DEBIAN/control" <<P
Package: elo-vpn
Version: $version-1
Section: net
Priority: optional
Architecture: amd64
Depends: libopus0, libpulse0, libpipewire-0.3-0t64 | libpipewire-0.3-0, libqt6dbus6t64 (>= 6.2) | libqt6dbus6 (>= 6.2), libc6 (>= $libc), libstdc++6, libqt6widgets6t64 (>= 6.2) | libqt6widgets6 (>= 6.2), qt6-qpa-plugins, zlib1g, systemd, nftables, iproute2, curl, pkexec | policykit-1
Recommends: qt6-wayland, qt6-svg-plugins | libqt6svg6
Suggests: fonts-noto-color-emoji, xdg-desktop-portal
Maintainer: $who
Installed-Size: $size
Homepage: $url
Description: $summary
 Elo joins the computers of friends in a private network over the Internet,
 as if they were in the same room. The connection is direct and encrypted from
 end to end by WireGuard in the kernel. There is no account, no central
 service and no relay.
P
s() { { echo '#!/bin/sh'; echo "$functions"; echo "$2"; } > "$d/DEBIAN/$1"; chmod 755 "$d/DEBIAN/$1"; }
s postinst '[ "$1" != configure ] || if [ -n "${2-}" ]; then elo_renew; else elo_start; fi'
s prerm '[ "$1" != remove ] || elo_stop'
s postrm 'elo_gone
if [ "$1" = purge ]; then rm -rf /var/lib/private/elo /var/lib/elo; fi'
(cd "$d" && find usr -type f -print0 | sort -z | xargs -0 md5sum > DEBIAN/md5sums)
dpkg-deb --root-owner-group -Zxz --build "$d" "$out/elo-vpn_$version-1_amd64.deb" >/dev/null

# ---- rpm (format 4 with xz: every rpm in use reads it)
python3 -I - "$functions" packaging/elo-vpn.spec "$work/elo-vpn.spec" <<'P'
import sys
open(sys.argv[3], 'w').write(open(sys.argv[2]).read().replace('@FUNCTIONS@', sys.argv[1]))
P
rpmbuild --quiet --nodeps --define "_topdir $work/rpm" --define "stage $stage" --define "elo_version $version" --define "_buildhost elo" \
  --define "_rpmformat 4" --define "_binary_payload w9.xzdio" --define "use_source_date_epoch_as_buildtime 1" --define "clamp_mtime_to_source_date_epoch 1" \
  -bb "$work/elo-vpn.spec" > "$work/rpm.log" 2>&1 || { cat "$work/rpm.log"; die "rpmbuild"; }
cp "$work"/rpm/RPMS/x86_64/elo-vpn-"$version"-1.x86_64.rpm "$out/"

if [ "${WINDOWS:-1}" = 1 ]; then wait $windows || { cat "$work/windows.log"; die "windows"; }; fi

# nobody can get the pass from what is published as source
tar -xzOf "$out/$name.tar.gz" "$name/src/pass.h" | cmp -s - src/pass.h || die "src/pass.h in the source is another one"
cp install.sh "$out/"
if [ -n "${ELO_KEY:-}" ]; then sed -i "s|^KEY=.*|KEY='$(echo "302a300506032b6570032100$ELO_KEY" | xxd -r -p | base64)'|" "$out/install.sh"; fi
cp /tmp/elo-changes.$$ "$out/CHANGES.txt"
(cd "$out" && sha256sum -- elo-vpn* install.sh CHANGES.txt > SHA256SUMS)
ls -l "$out"
