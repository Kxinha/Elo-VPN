#!/bin/sh
# Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE.
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The cases that need the real root (some nftables rules): still inside
# private namespaces, the network of this PC is not touched. Whoever sits at a
# PC is made up too, with keyboards that type into whatever is in front: that
# one only runs in a virtual machine.
e=$(realpath "$1") || exit 1
cd "$(dirname "$0")" || exit 1
export AS_ROOT=1 LIMIT=260
./run.sh "$e" "hard nat A" "hard nat B" "both easy" "ipv6 both" & first=$!
LAB=lab2.py ./run.sh "$e" games return moved firewall bbr new_port new_port_other new_port_late_other new_port_many invite_again power_cut & second=$!
status=0
o=${e%/*}/t_owner
if [ -x "$o" ] && systemd-detect-virt -q --vm; then modprobe uinput; "$o" "$e" || status=1; else echo "INFO no t_owner beside elod, or not a virtual machine: left out"; fi
wait "$first" || status=1
wait "$second" || status=1
exit "$status"
