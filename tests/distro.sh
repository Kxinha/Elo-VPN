# Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE.
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Runs inside each container of distros.sh. /t has the releases old and new,
# bad (package changed after the signature) and forged (signed by another key).
d=$1
ok() { n=$1; shift; if "$@"; then echo "PASS $d: $n"; else echo "FAIL $d: $n"; tail -n 8 /tmp/log 2>/dev/null | sed 's/^/     /'; fi; }
wait_() { for _ in $(seq "$1"); do sh -c "$2" >/dev/null 2>&1 && return 0; sleep .25; done; return 1; }
wait_ 120 "systemctl is-system-running | grep -E 'running|degraded'"
export ELO_NO_START=1 LANG=C.UTF-8
getent group input >/dev/null || groupadd -r input # udev brings it to every PC, and to no container
inst() { ELO_URL=file:///t/$1 sh /t/$1/install.sh >/tmp/log 2>&1; }
ok "tampered release is refused" sh -c '! ELO_URL=file:///t/forged sh /t/old/install.sh >/tmp/log 2>&1 && grep -q "signature" /tmp/log'
ok "installs" inst old
v=$(elod --version | cut -d' ' -f2)
ok "service answers" wait_ 60 "elod status | grep '\"on\":true.*\"error\":\"\"'"
ok "socket enabled" systemctl -q is-enabled elo.socket
ok "network is there" sh -c 'ip -br addr show elo0 | grep -q 10.66.'
ok "it is an official package" sh -c 'elod status | grep -q "\"official\":true,\"must\":\"\""'
# whoever sits here: r, it looks, or n, a container has no mouse. One curl only shows a single letter at the end
notices() { (sleep 1; systemctl stop elo-owner.service 2>/dev/null) & curl -sN --http0.9 -m 5 --unix-socket /run/elo/owner.sock http://elo/ >/tmp/owner; journalctl -n 6 --no-pager -o cat -u elo-owner.service >/tmp/log 2>&1; grep -q '^[rn]' /tmp/owner; }
ok "the service of the mouse and the keyboard answers" notices
elod create Test >/dev/null
# asks elo-media for the size and for a picture, 320 x 180, of a file of each kind
shows() { truncate -s 921600 /dev/shm/m; printf 'V\0\0\0\0\0\0\0\100\001\0\0\264\0\0\0\0\0\0\0\0\0\0\0' | /usr/lib/elo/elo-media 3 4 230400 "$1" 3<"/t/samples/$1" 4<>/dev/shm/m 2>/tmp/log | cat >/tmp/media; [ "$(cut -zc1 /tmp/media | tr -d '\0' | head -c1)$(tail -c +33 /tmp/media | head -c1)" = IV ] && [ "$(head -c 230400 /dev/shm/m | tr -d '\0\377' | head -c 999 | wc -c)" = 999 ]; }
for f in photo.jpg photo.avif moving.webp h264.mp4 hevc.mp4 vp8.webm; do ok "media: $f" shows $f; done
ok "ports are allowed" sh -c 'elod allow 25565,7777-7780 >/tmp/log && elod deny 7777-7780 >>/tmp/log && nft list table inet elo | grep -q "tcp dport 25565 accept"'
elod status | grep -o '"ip":"[^"]*"' | head -n 1 >/tmp/ip
# a friend, on a PC of its own next to this one: nftables has to take the rules for each friend, and older ones know less
mkdir -p /tmp/o; unshare -n sh -c 'ip link set lo up; exec elod --stay --any-user --sock /tmp/o/s --state /tmp/o/state --stun 127.0.0.1=9' >/tmp/o/log 2>&1 & other=$!
o() { elod --sock /tmp/o/s "$@"; }
wait_ 80 "elod --sock /tmp/o/s status | grep '\"ready\":true'"; o create Casa >/tmp/log 2>&1
net=$(o status | grep -o '"nets":\[{"id":"[^"]*"' | cut -d'"' -f6) code=$(elod status | grep -o '"code":"elo-[^"]*"' | head -n 1 | cut -d'"' -f4)
elod paste "$(o invite "$net" "$code")" >>/tmp/log 2>&1
ok "the firewall takes the rules of a friend" wait_ 20 'nft list table inet elo >/tmp/log 2>&1; grep -q "ip saddr vmap @who" /tmp/log && grep -q "198.18.*jump f0" /tmp/log && grep -q "chain f0" /tmp/log'
kill $other; elod leave "$net" >/dev/null 2>&1
ok "and lets go of them" wait_ 20 'nft list table inet elo >/tmp/log 2>&1; ! grep -q "chain f0" /tmp/log'
for x in bad forged; do ok "elo-update refuses: $x" sh -c "! /usr/lib/elo/elo-update install /t/$x >/tmp/log 2>&1 && [ \"\$(elod --version)\" = 'elo $v' ]"; done
ok "elo-update refuses the same version" sh -c '! /usr/lib/elo/elo-update install /t/old >/tmp/log 2>&1 && grep -q "not newer" /tmp/log'
# the app: tray icon, window without a screen, update accepted inside the window
mkdir -p /run/user/0; export XDG_RUNTIME_DIR=/run/user/0 QT_QPA_PLATFORM=offscreen ELO_UPDATE_URL=file:///t/new/ ELO_UPDATE_GO=1
command -v dbus-run-session >/dev/null || echo "INFO $d: no dbus-run-session"
dbus-run-session -- elo >/tmp/app.log 2>&1 &
wait_ 40 'pgrep -x elo && pgrep -x elo-window'; tray=$(pgrep -x elo); win=$(pgrep -x elo-window)
cp /tmp/app.log /tmp/log
ok "tray icon and window run" [ -n "$tray" -a -n "$win" ]
ok "the app updates itself" wait_ 240 '[ "$(elod --version)" = "elo 9.9.9" ]'
ok "and opens again as the new version" wait_ 60 "[ \"\$(pgrep -x elo)\" = '$tray' ] && w=\$(pgrep -x elo-window) && [ \"\$w\" != '$win' ] && readlink /proc/$tray/exe | grep -qx /usr/bin/elo && readlink /proc/\$w/exe | grep -qx /usr/lib/elo/elo-window"
ok "service is the new one, and connected again" wait_ 60 "elod status >/tmp/log 2>&1; grep '\"version\":\"9.9.9\",\"official\":true,\"must\":\"\",\"closes\":0,\"on\":true.*\"error\":\"\"' /tmp/log"
ok "the one of the mouse and the keyboard too" notices
ok "address, network and ports kept" sh -c 'elod status | grep -F "$(cat /tmp/ip)" | grep "both/25565" | grep -q "\"name\":\"Test\""'
pkill -x elo
ok "uninstalls" sh -c 'sh /t/new/install.sh uninstall --purge >/tmp/log 2>&1'
ok "nothing left" sh -c '! ls /usr/bin/elo* /usr/lib/elo /var/lib/private/elo /var/lib/elo /usr/lib/systemd/system/elo[.-]* 2>/dev/null | grep . && ! ip link show elo0 2>/dev/null && ! systemctl list-units --all --no-legend "elo*" | grep .'
