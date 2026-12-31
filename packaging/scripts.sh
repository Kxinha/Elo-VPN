# Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE.
# SPDX-License-Identifier: GPL-3.0-or-later
#
# What the packages run when they are installed and removed. build.sh copies
# these functions into the scripts of each format.
elo_start() { # the first time
  systemctl enable elo.socket >/dev/null 2>&1 || :
  if [ -d /run/systemd/system ]; then
    systemctl daemon-reload || :
    systemctl start elo.socket || :
    if command -v nmcli >/dev/null 2>&1; then nmcli general reload conf >/dev/null 2>&1 || :; fi
  fi
}
elo_renew() { # a new version: the tray icon and the window call the service again
  systemctl enable elo.socket >/dev/null 2>&1 || :
  if [ -d /run/systemd/system ]; then
    # both at once: a tray icon that calls in between would start the service,
    # and systemd does not open a socket whose service already runs
    systemctl stop elo.socket elo.service || :
    systemctl stop elo-owner.socket elo-owner.service 2>/dev/null || : # those of before 0.26.0 have none
    systemctl daemon-reload || :
    systemctl start elo.socket || :
  fi
}
elo_stop() {
  # the permission for controllers, when somebody gave it
  if [ -e /etc/udev/rules.d/70-elo-pads.rules ]; then /usr/lib/elo/elo-pads off >/dev/null 2>&1 || rm -f /etc/udev/rules.d/70-elo-pads.rules; fi
  if [ -d /run/systemd/system ]; then systemctl stop elo.socket elo.service elo-owner.socket elo-owner.service || :; fi
  systemctl disable elo.socket >/dev/null 2>&1 || :
}
elo_gone() {
  if [ -d /run/systemd/system ]; then systemctl daemon-reload || :; fi
}
