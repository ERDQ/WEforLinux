#!/bin/sh
# toplevels aracını derler (çıktı: tools/toplevels/toplevels)
set -e
cd "$(dirname "$0")"
X=/usr/share/wayland-protocols/staging/ext-foreign-toplevel-list/ext-foreign-toplevel-list-v1.xml
B=$(mktemp -d)
wayland-scanner client-header "$X" "$B/ext-foreign-toplevel-list-v1-client-protocol.h"
wayland-scanner private-code "$X" "$B/proto.c"
gcc -O2 -I"$B" toplevels.c "$B/proto.c" -lwayland-client -o toplevels
rm -r "$B"
