#!/bin/sh
# Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE.
# SPDX-License-Identifier: GPL-3.0-or-later
#
# build.sh SOURCE OUT: the Windows version, inside the container of
# Containerfile. packaging/build.sh calls it.
#
#   elo-vpn-V-windows-setup.exe   installer, for 64 and 32 bits
#   elo-vpn-V-windows.zip         the same installer in a .zip
set -eu
src=$1 out=$2; cd "$src"
v=$(sed -n 's/^#define ELO_VERSION "\(.*\)".*/\1/p' src/elo.h)
w=$(mktemp -d); made=$w/made
tar -xzf build/opus.tar.gz -C "$w"
tar -xzf build/rnnoise.tar.gz -C "$w"
python3 -I packaging/windows/icons.py "$made"
printf '#define VERSION "%s"\n#define VERSION_NUMBERS %s,0\n' "$v" "$(echo "$v" | tr . ,)" > "$made/version.h"

programs() { # ARCH
  a=$1 o=$w/files/$1 cc=$1-w64-mingw32-gcc; mkdir -p "$o"
  common='-D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -std=gnu11 -Wall -Wextra -Wshadow -Wformat=2 -ffunction-sections -fstack-protector-strong'
  link='-static -Wl,--gc-sections,--dynamicbase,--nxcompat,--no-insert-timestamp'; [ $a = i686 ] || link="$link,--high-entropy-va"
  for p in SERVICE TRAY MEDIA; do $a-w64-mingw32-windres -D$p -I"$made" -Ipackaging/windows -i packaging/windows/program.rc -o "$w/$p-$a.o"; done
  $cc $common -O2 -D__USE_MINGW_ANSI_STDIO=1 -o "$o/elod.exe" src/elod.c src/chat.c src/tunnel.c src/wg.c src/filter.c src/code.c src/helper.c \
    src/win/port.c src/win/net.c src/win/service.c src/win/admin.c vendor/monocypher.c vendor/monocypher-ed25519.c "$w/SERVICE-$a.o" \
    $link -lws2_32 -lmswsock -liphlpapi -lfwpuclnt -lbcrypt -ladvapi32 -lshell32 -lole32 -loleaut32 -luuid -lntdll -luser32 -lgdi32 -lwtsapi32
  $cc $common -Os -DUNICODE -municode -mwindows -o "$o/elo.exe" src/win/tray.c "$w/TRAY-$a.o" $link -lshell32 -ladvapi32 -luser32
  VIDEO_OUT=$w/video-$a packaging/video.sh $a-w64-mingw32
  MEDIA_OUT=$w/media-$a packaging/media.sh $a-w64-mingw32
  $cc $common -O2 -o "$o/elo-media.exe" src/media.c "$w/MEDIA-$a.o" -I"$w/media-$a/include" -L"$w/media-$a/lib" \
    -lavformat -lavcodec -lswresample -lswscale -lavutil -ldav1d -lz $link -lbcrypt -lpthread
  cmake -S packaging/windows -B "$w/window-$a" -G Ninja -DCMAKE_TOOLCHAIN_FILE=/opt/elo/$a/lib/cmake/Qt6/qt.toolchain.cmake -DCMAKE_BUILD_TYPE=Release -DMADE="$made" -DOPUS_SRC="$w/opus-1.6.1" -DNOISE_SRC="$w/rnnoise-0.1.1" -DVIDEO="$w/video-$a"
  cmake --build "$w/window-$a" --parallel 6
  mv "$w/window-$a/elo-window.exe" "$o/"
  $a-w64-mingw32-strip "$o"/*.exe # not by the linker: with -s it can leave the icons unsorted
  cp "/opt/elo/wintun/$a.dll" "$o/wintun.dll"
}
for a in x86_64 i686; do (set -e; programs $a) > "$w/log-$a" 2>&1 & eval "pid_$a=\$!"; done
for a in x86_64 i686; do eval "p=\$pid_$a"; wait $p || { cat "$w/log-$a"; exit 1; }; done
grep -hi -A3 'warning:\|error' "$w"/log-* || true

t() { printf '\n\n======== %s\n\n' "$1"; shift; cat "$@"; }
{ echo "Elo $v, https://github.com/Kxinha/Elo-VPN"
  t "Elo" LICENSE
  t "Monocypher, the cryptography library, inside elod.exe" vendor/LICENCE.md
  t "Opus, inside elo-window.exe" "$w/opus-1.6.1/COPYING"
  t "RNNoise, which takes the noise out of the microphone, inside elo-window.exe" "$w/rnnoise-0.1.1/COPYING"
  t "libvpx, the VP9 codec, inside elo-window.exe" "$w/video-x86_64/LICENSE.libvpx"
  t "libyuv, inside elo-window.exe" "$w/video-x86_64/LICENSE.libyuv"
  t "FFmpeg, which opens the pictures and videos of the chat, inside elo-media.exe" "$w/media-x86_64/LICENSE.ffmpeg"
  t "dav1d, AV1, inside elo-media.exe" "$w/media-x86_64/LICENSE.dav1d"
  t "Wintun, the network card, wintun.dll" /opt/elo/licenses/wintun
  t "Qt, inside elo-window.exe" /opt/elo/licenses/qt /opt/elo/licenses/qt-parts
  t "GNU Lesser General Public License version 3" /opt/elo/licenses/LGPL-3.0-only.txt
  t "GNU General Public License version 3" /opt/elo/licenses/GPL-3.0-only.txt; } | sed 's/\r$//; s/$/\r/' > "$w/files/licenses.txt"
find "$w/files" -exec touch -d "@${SOURCE_DATE_EPOCH:-0}" {} +
setup=elo-vpn-$v-windows-setup.exe
makensis -V2 -WX -DVERSION="$v" -DFILES="$w/files" -DMADE="$made" -DOPUS_SRC="$w/opus-1.6.1" -DOUT="$out/$setup" packaging/windows/setup.nsi
touch -d "@${SOURCE_DATE_EPOCH:-0}" "$out/$setup"
(cd "$out" && zip -q -X -9 "elo-vpn-$v-windows.zip" "$setup")
[ -z "${KEEP:-}" ] || cp -r "$w/files/." "$KEEP/"
rm -r "$w"
