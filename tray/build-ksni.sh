#!/usr/bin/env bash
# Build the process-local D-Bus adapter; compiler and flags follow makepkg.
set -euo pipefail
out_dir=${1:?Usage: build-ksni.sh OUTPUT_DIRECTORY}
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
mkdir -p "$out_dir"
read -ra cflags <<<"${CFLAGS:--O2 -g}"
read -ra ldflags <<<"${LDFLAGS:-}"
read -ra gio_cflags <<<"$(pkg-config --cflags gio-2.0)"
read -ra gio_libs <<<"$(pkg-config --libs gio-2.0)"
"${CC:-cc}" "${cflags[@]}" -Wall -Wextra -Werror -fPIC -shared \
  "${gio_cflags[@]}" "$root/tray/egl-ksni-proxy.c" -o "$out_dir/libegl-ksni-proxy.so" \
  -pthread -lelf "${gio_libs[@]}" "${ldflags[@]}"
