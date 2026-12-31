#!/bin/sh
# Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE.
# SPDX-License-Identifier: GPL-3.0-or-later
#
# winlab.sh win11|win10|win10-32 BUILD_DIR [CASE...]: see winlab.py
set -eu
: "${WINVMS:?Set WINVMS to the folder with the Windows images}"
export WINWORK=${WINWORK:-"$2/win/lab"}
mkdir -p "$WINWORK"
WINWORK=$(realpath "$WINWORK")
WINVMS=$(realpath -e "$WINVMS")
if [ -n "${WINSETUP:-}" ]; then WINSETUP=$(realpath -e "$WINSETUP"); fi
if [ -n "${WINFRIEND:-}" ]; then WINFRIEND=$(realpath -e "$WINFRIEND"); fi
kind=$1
build=$(realpath -e "$2")
shift 2
cd "$(dirname "$0")"
exec unshare -Urnm --propagation private sh -c 'mount -t tmpfs t /run && mkdir -p /run/netns && exec python3 -B winlab.py "$@"' x "$kind" "$build" "$@"
