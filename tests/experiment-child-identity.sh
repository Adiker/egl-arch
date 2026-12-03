#!/usr/bin/env bash
# Exercise both child creation paths. A failure prohibits real-session use.
set -euo pipefail
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
read -ra gio_flags <<<"$(pkg-config --cflags --libs gio-2.0)"
cc -DEGL_TRAY_TESTING=1 -O2 -Wall -Wextra -Werror -fPIC -shared -pthread -o "$work/proxy.so" "$repo/tray/egl-ksni-proxy.c" -lelf "${gio_flags[@]}"
printf 'int egl_test_library;\n' > "$work/aux.c"
cc -fPIC -shared -o "$work/aux.so" "$work/aux.c"
cc -O2 -Wall -Wextra -Werror -o "$work/parent" "$repo/experiments/tray-proxy/child-identity.c"
export EGL_CHILD_IDENTITY_SCRIPT="$repo/experiments/tray-proxy/child-identity.py"
for mode in fork posix_spawn vfork explicit_vfork; do
  printf 'Checking %s\n' "$mode"
  dbus-run-session -- env EGL_INLINE_PROXY_SOCKET="$work/bus-$mode" EGL_INLINE_HELPER_SOCKET="$work/helper" EGL_SPAWN_MODE="$mode" EGL_PREVIOUS_LD_PRELOAD="$work/aux.so" EGL_EXPECT_PRELOAD="$work/aux.so" LD_PRELOAD="$work/aux.so:$work/proxy.so" "$work/parent"
done

cp "$work/parent" "$work/stripped"
strip --strip-all "$work/stripped"
printf 'Checking binary without tray symbols\n'
dbus-run-session -- env EGL_INLINE_PROXY_SOCKET="$work/bus-stripped" EGL_INLINE_HELPER_SOCKET="$work/helper" EGL_EXPECT_NO_PROXY=1 EGL_PREVIOUS_LD_PRELOAD="$work/aux.so" EGL_EXPECT_PRELOAD="$work/aux.so" LD_PRELOAD="$work/aux.so:$work/proxy.so" "$work/stripped"
[[ ! -e $work/bus-stripped ]]
