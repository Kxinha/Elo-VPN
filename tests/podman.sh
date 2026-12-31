#!/bin/sh
# Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE.
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Two whole PCs in Podman: systemd, the real package, one with firewalld. The
# window runs on a virtual screen and is used with a real mouse and keyboard;
# what it opens is then tried from the other PC. podman.sh RELEASE_DIR OUTDIR [NEWER_RELEASE_DIR]
# With a newer release (signed with the same key) Bob updates by clicking.
# distros.sh leaves such a pair in /tmp/elo-distros/old and new.
# Image: podman build -t elo-test -f tests/Containerfile
pkg=$(realpath -e "$1"/*.pkg.tar.zst) || exit 1; mkdir -p "$2"; out=$(realpath "$2"); new=$(realpath -e "${3:-$1}") || exit 1; bad=0
cd "$(dirname "$0")" || exit 1
clean() { podman rm -ft0 elo-ana elo-bob elo-stun >/dev/null 2>&1; podman network rm -f elo-t >/dev/null 2>&1; }
ok() { n=$1; shift; if "$@"; then echo "PASS podman: $n"; else echo "FAIL podman: $n"; bad=$((bad + 1)); fi; }
in_() { c=$1; shift; podman exec "elo-$c" "$@"; }
wait_() { i=0; while [ $i -lt "$1" ]; do sh -c "$2" >/dev/null 2>&1 && return 0; i=$((i + 1)); sleep .25; done; return 1; }
must() { ok "$@"; [ $bad = 0 ] || exit 1; } # the rest makes no sense without it
clean; [ -n "$KEEP" ] || trap clean EXIT
podman network create --internal --subnet 10.89.77.0/24 elo-t >/dev/null || exit 1
podman run -d --name elo-stun --network elo-t:ip=10.89.77.9 -v "$PWD/stun_server.py:/s.py:ro" elo-test python3 /s.py 10.89.77.9 >/dev/null
for c in ana bob; do
  podman run -d --name elo-$c --hostname $c --systemd=always --cap-add NET_ADMIN,NET_RAW,SYS_ADMIN --network elo-t -v "$pkg:/elo.pkg.tar.zst:ro" -v "$new:/new:ro" elo-test >/dev/null
done
for c in ana bob; do
  wait_ 80 "podman exec elo-$c systemctl is-system-running | grep -E 'running|degraded'"
  in_ $c sh -c 'mkdir -p /etc/systemd/system/elo.service.d; printf "[Service]\nExecStart=\nExecStart=/usr/bin/elod --stay --stun 10.89.77.9=3478\n" >/etc/systemd/system/elo.service.d/t.conf'
  in_ $c ip route add default via 10.89.77.1 # leads nowhere: the network is closed
done
in_ bob systemctl start firewalld
for c in ana bob; do in_ $c pacman -U --noconfirm /elo.pkg.tar.zst >"$out/install-$c.log" 2>&1 & done; wait
must "firewalld runs on Bob" in_ bob systemctl -q is-active firewalld
for c in ana bob; do must "service ready on $c" wait_ 80 "podman exec elo-$c elod status | grep '\"ready\":true'"; done
in_ ana elod create Podman >/dev/null
field() { in_ $1 elod status | python3 -c "import json,sys; j=json.load(sys.stdin); print(j$2)"; }
N=$(field ana '["nets"][0]["id"]')
in_ bob elod paste "$(in_ ana elod invite "$N" "$(field bob '["code"]')")" >/dev/null; in_ ana elod paste "$(field bob '["nets"][0]["code"]')" >/dev/null
in_ ana elod admit "$N" "$(field ana '["nets"][0]["asks"][0]["id"]')" >/dev/null
must "connected" wait_ 100 "podman exec elo-ana elod status | grep '\"up\":true'"
B=$(in_ bob elod status | python3 -c 'import json,sys; print(json.load(sys.stdin)["ip"])')
cat >"$out/serve.py" <<'P'
import socket, threading
def t(p):
    s = socket.create_server(('', p))
    while 1: s.accept()[0].close()
def u(p):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(('', p))
    while 1: s.sendto(b'y', s.recvfrom(99)[1])
for p in (25565, 7777, 7780, 9000): [threading.Thread(target=f, args=(p,)).start() for f in (t, u)]
P
cat >"$out/try.py" <<'P'
import socket, sys
r = []
for p in map(int, sys.argv[2:]):
    s = socket.socket(); s.settimeout(1); a = s.connect_ex((sys.argv[1], p)) == 0
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.settimeout(1); s.sendto(b'x', (sys.argv[1], p))
    try: b = s.recv(9) == b'y'
    except OSError: b = False
    r.append('tcp' * a + '+' * (a and b) + 'udp' * b or 'shut')
print(*r)
P
podman cp "$out/serve.py" elo-bob:/serve.py; podman cp "$out/try.py" elo-ana:/try.py
serve() { podman exec -d elo-bob python3 /serve.py >/dev/null; wait_ 40 "podman exec elo-bob ss -uln | grep :9000 && podman exec elo-bob ss -tln | grep :9000"; }
sees() { g=$(in_ ana python3 /try.py "$B" 25565 7777 7780 9000); [ "$g" = "$1" ] || { echo "     got: $g, expected: $1"; return 1; }; }
list() { g=$(in_ bob elod status | python3 -c 'import json,sys; print(*json.load(sys.stdin)["allow"])'); [ "$g" = "$1" ] || { echo "     got: $g, expected: $1"; return 1; }; }
serve
ok "everything shut at first" sees "shut shut shut shut"
# the window, on a screen that only exists inside the container
podman exec -d elo-bob sh -c 'export DISPLAY=:7 LANG=pt_BR.UTF-8; Xvfb :7 -screen 0 1000x800x24 & sleep 1; openbox & sleep .5; exec /usr/lib/elo/elo-window 2>/tmp/w.log' >/dev/null
x() { podman exec -e DISPLAY=:7 elo-bob "$@"; }
must "window opens" wait_ 60 "podman exec -e DISPLAY=:7 elo-bob xdotool search --onlyvisible --name '^Elo$'"
W=$(x xdotool search --onlyvisible --name '^Elo$' | tail -1)
pic() { x import -window root /tmp/p.png; podman cp elo-bob:/tmp/p.png "$out/$1.png"; }
sleep .7; pic 1-window
at() { eval "$(x xdotool getwindowgeometry --shell "$W")"; x xdotool mousemove $((X + $1)) $((Y + $2)) click 1; sleep .15; }
x xdotool getwindowgeometry --shell "$W" >"$out/g"; . "$out/g"; at $((WIDTH - 33)) 31
must "settings open" wait_ 20 "podman exec -e DISPLAY=:7 elo-bob xdotool search --onlyvisible --name Configura"
W=$(x xdotool search --onlyvisible --name Configura | tail -1); sleep .4
pic 2-general; at 160 18; sleep .3; pic 2-network # the third tab
type_() { at 150 186; x xdotool type --delay 8 "$1"; }
both() { at 91 140; }; tcp() { at 200 140; }; udp() { at 308 140; }; allow() { at 324 186; sleep .3; }; row() { at 100 $((202 + 26 * $1)); }; remove() { at 319 230; sleep .3; }
type_ 25565; allow; pic 2-both
ok "typed a port, one click: both protocols" list "both/25565"
ok "Ana gets in by TCP and UDP" sees "tcp+udp shut shut shut"
udp; type_ "7777 - 7780"; x xdotool key Return; sleep .3; tcp; type_ 9000; allow; pic 3-three
ok "range only UDP, port only TCP" list "both/25565 udp/7777-7780 tcp/9000"
ok "Ana sees exactly that" sees "tcp+udp udp udp tcp"
both; type_ "9000, 7777-7780"; allow
ok "the other protocol joins the same lines" list "both/25565 both/7777-7780 both/9000"
ok "all open for Ana" sees "tcp+udp tcp+udp tcp+udp tcp+udp"
type_ "80 99999"; allow; sleep .3; pic 4-bad
ok "a wrong port changes nothing" list "both/25565 both/7777-7780 both/9000"
x xdotool key ctrl+a BackSpace; row 1; remove
ok "one removal closes both" list "both/7777-7780 both/9000"
ok "Ana is shut out of it" sees "shut tcp+udp tcp+udp tcp+udp"
# the chat, with the mouse: Bob writes and sends a file, Ana says yes
x xdotool key Escape; sleep .4; W=$(x xdotool search --onlyvisible --name '^Elo$' | tail -1); at 320 211; sleep .3
must "a click opens the chat" wait_ 20 "podman exec -e DISPLAY=:7 elo-bob xdotool search --onlyvisible --name '^ana$'"
C=$(x xdotool search --onlyvisible --name '^ana$' | tail -1); sleep .3; x xdotool type --delay 8 'oi ana, bora?'; x xdotool key Return; sleep .6; pic 4-chat
ok "Ana gets the message" sh -c "podman exec elo-ana timeout 1 elod watch | grep '\"text\":\"oi ana, bora?\"'"
x xdotool windowactivate --sync "$C" key alt+F4; sleep .8; ok "closing the chat leaves Elo open" in_ bob pgrep -x elo-window
x xdotool windowactivate "$W" key alt+F4; ok "closing the last window ends the program" wait_ 12 "! podman exec elo-bob pgrep -x elo-window"
# Bob restarts the PC
podman restart -t 3 elo-bob >/dev/null; wait_ 80 "podman exec elo-bob systemctl is-system-running | grep -E 'running|degraded'"
in_ bob ip route add default via 10.89.77.1; in_ bob systemctl start firewalld
serve
ok "after a restart: same ports" list "both/7777-7780 both/9000"
ok "after a restart: connected again" wait_ 100 "podman exec elo-ana elod status | grep '\"up\":true'"
ok "after a restart: open for Ana" sees "shut tcp+udp tcp+udp tcp+udp"
if [ -n "${3-}" ]; then # the tray icon opens the window, which finds the new version: then the update is all that it shows
  podman exec -d elo-bob sh -c 'mkdir -p -m 700 /run/user/0; export XDG_RUNTIME_DIR=/run/user/0 DISPLAY=:7 LANG=pt_BR.UTF-8 ELO_UPDATE_URL=file:///new/; rm -f /tmp/.X7-lock; Xvfb :7 -screen 0 1000x800x24 & sleep 1; openbox & sleep .5; exec dbus-run-session elo' >/dev/null
  must "window opens from the tray icon" wait_ 60 "podman exec -e DISPLAY=:7 elo-bob xdotool search --onlyvisible --name '^Elo$'"
  W=$(x xdotool search --onlyvisible --name '^Elo$' | tail -1)
  ok "the service knows that this version is over" wait_ 40 "podman exec elo-bob elod status | grep '\"must\":\"9.9.9\"'"
  ok "and says how long the network stays open, with a friend there" sh -c "podman exec elo-bob elod status | grep -qE '\"closes\":(8[0-9][0-9]|900),\"on\":true'"
  sleep .5; pic 5-new-version; x xdotool key Escape; at $((WIDTH - 33)) 31; sleep .5; pic 6-no-way-around # where the settings were
  ok "nothing else opens" sh -c "! podman exec -e DISPLAY=:7 elo-bob xdotool search --onlyvisible --name Configura"
  x xdotool getwindowgeometry --shell "$W" >"$out/g"; . "$out/g"; at $((WIDTH / 2)) $((HEIGHT - 58)); sleep .6; pic 7-installing
  ok "one click installs it" wait_ 120 "podman exec elo-bob elod --version | grep 9.9.9"
  sleep 1.2; pic 8-installed; sleep 4; pic 9-again
  ok "the window is open again" sh -c "podman exec elo-bob sh -c 'readlink /proc/\$(pgrep -x elo-window)/exe' | grep -x /usr/lib/elo/elo-window"
  ok "ports kept" list "both/7777-7780 both/9000"
  ok "each one sees that the other has another version" wait_ 100 "podman exec elo-ana elod status | grep '\"hint\":\"new_elo\"' && podman exec elo-bob elod status | grep '\"hint\":\"old_elo\"'"
  sleep 1; pic 10-old-friend; ok "and they are not connected" sees "shut shut shut shut"
  in_ ana pacman -U --noconfirm "/new/$(basename "$new"/*.pkg.tar.zst)" >"$out/update-ana.log" 2>&1
  ok "with the update on both, friends again" wait_ 100 "podman exec elo-ana elod status | grep '\"up\":true'"
  ok "open for Ana" sees "shut tcp+udp tcp+udp tcp+udp"
fi
ok "no crash" sh -c "! podman exec elo-bob journalctl -o cat --no-pager | grep -iE 'dumped core|segfault'"
[ $bad = 0 ]
