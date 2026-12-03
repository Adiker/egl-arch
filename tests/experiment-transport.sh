#!/usr/bin/env bash
set -euo pipefail
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
read -ra gio_flags <<<"$(pkg-config --cflags --libs gio-unix-2.0)"
cc -O2 -Wall -Wextra -Werror -o "$work/check-fragments" "$repo/experiments/tray-proxy/check-fragments.c" -pthread "${gio_flags[@]}" -lelf
"$work/check-fragments"
