#!/usr/bin/env bash
# This test is intentionally a required failure until helper recovery is fixed.
set -euo pipefail
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
if [[ ${1:-} == --inside ]]; then
  launcher=$2
  Xvfb -displayfd 3 -screen 0 1280x720x24 -nolisten tcp 3>"$EGL_EXPERIMENT_DIR/display" >"$EGL_EXPERIMENT_DIR/xvfb.log" 2>&1 & xvfb=$!
  watcher="" helper="" app=""
  # shellcheck disable=SC2329 # Invoked by the EXIT trap.
  cleanup() {
    for pid in "$app" "$helper" "$watcher" "$xvfb"; do [[ -z $pid ]] || kill "$pid" 2>/dev/null || true; done
  }
  trap cleanup EXIT
  for _ in {1..100}; do [[ -s $EGL_EXPERIMENT_DIR/display ]] && break; sleep 0.1; done
  [[ -s $EGL_EXPERIMENT_DIR/display ]] || exit 1
  DISPLAY=":"$(<"$EGL_EXPERIMENT_DIR/display"); export DISPLAY
  python "$repo/experiments/tray-proxy/watcher-log.py" >"$EGL_EXPERIMENT_DIR/watcher.log" 2>&1 & watcher=$!
  if [[ -z ${EGL_EXPERIMENT_SKIP_HELPER:-} ]]; then
    python "$repo/libexec/egl-ksni-proxy" >"$EGL_EXPERIMENT_DIR/helper.log" 2>&1 & helper=$!
    for _ in {1..100}; do [[ -S $EGL_INLINE_HELPER_SOCKET ]] && break; sleep 0.1; done
    [[ -S $EGL_INLINE_HELPER_SOCKET ]] || { cat "$EGL_EXPERIMENT_DIR/helper.log"; exit 1; }
  fi
  # The shell must be started before LD_PRELOAD is set.
  bash -c 'export EGL_INLINE_PROXY_SOCKET="$EGL_EXPERIMENT_DIR/inline.sock" LD_PRELOAD="$EGL_EXPERIMENT_DIR/inline.so"; exec "$1"' _ "$launcher" >"$EGL_EXPERIMENT_DIR/app.log" 2>&1 & app=$!
  if [[ -n ${EGL_EXPERIMENT_SKIP_HELPER:-} ]]; then
    for _ in {1..150}; do grep -q 'RegisterStatusNotifierItem.*org.kde.StatusNotifierItem' "$EGL_EXPERIMENT_DIR/watcher.log" && break; sleep 0.1; done
    cat "$EGL_EXPERIMENT_DIR/watcher.log"
    grep -q 'RegisterStatusNotifierItem.*org.kde.StatusNotifierItem' "$EGL_EXPERIMENT_DIR/watcher.log" || { echo 'FAIL: original tray missing without helper' >&2; exit 1; }
    echo 'Original tray registered without helper'; exit 0
  fi
  if [[ -n ${EGL_TEST_REJECT_PROXY:-} ]]; then
    for _ in {1..100}; do grep -q 'RegisterStatusNotifierItem.*org.kde.StatusNotifierItem' "$EGL_EXPERIMENT_DIR/watcher.log" && break; sleep 0.1; done
    cat "$EGL_EXPERIMENT_DIR/watcher.log" "$EGL_EXPERIMENT_DIR/helper.log"
    grep -q 'RegisterStatusNotifierItem.*org.kde.StatusNotifierItem' "$EGL_EXPERIMENT_DIR/watcher.log" || { echo 'FAIL: original tray missing after watcher rejection' >&2; exit 1; }
    kill -0 "$app" 2>/dev/null || { echo 'FAIL: launcher exited after watcher rejection' >&2; exit 1; }
    owned=$(gdbus call --session --dest org.freedesktop.DBus --object-path /org/freedesktop/DBus --method org.freedesktop.DBus.NameHasOwner "org.kde.StatusNotifierItem-$app-1")
    [[ $owned == '(true,)' ]] || { echo 'FAIL: original tray service is no longer owned' >&2; exit 1; }
    echo 'Original tray recovered after watcher rejection'; exit 0
  fi
  for _ in {1..150}; do grep -q 'org.egl.ProxyItem' "$EGL_EXPERIMENT_DIR/watcher.log" && break; sleep 0.1; done
  if ! grep -q 'org.egl.ProxyItem' "$EGL_EXPERIMENT_DIR/watcher.log"; then cat "$EGL_EXPERIMENT_DIR/watcher.log" "$EGL_EXPERIMENT_DIR/helper.log"; exit 1; fi
  kill "$helper"; wait "$helper" 2>/dev/null || true; helper=
  for _ in {1..50}; do grep -q 'RegisterStatusNotifierItem.*org.kde.StatusNotifierItem' "$EGL_EXPERIMENT_DIR/watcher.log" && break; sleep 0.1; done
  kill -0 "$app" 2>/dev/null || { echo 'FAIL: launcher exited'; exit 1; }
  if ! grep -q 'RegisterStatusNotifierItem.*org.kde.StatusNotifierItem' "$EGL_EXPERIMENT_DIR/watcher.log"; then
    cat "$EGL_EXPERIMENT_DIR/watcher.log"
    echo 'FAIL: original tray did not recover after helper crash' >&2
    exit 1
  fi
  owned=$(gdbus call --session --dest org.freedesktop.DBus --object-path /org/freedesktop/DBus --method org.freedesktop.DBus.NameHasOwner "org.kde.StatusNotifierItem-$app-1")
  [[ $owned == '(true,)' ]] || { echo 'FAIL: original tray service is no longer owned' >&2; exit 1; }
  echo 'Original tray recovered after helper crash'
  exit 0
fi
[[ $# == 1 && -x $1 ]] || { echo "Usage: $0 /path/to/EpicGamesLauncher" >&2; exit 2; }
launcher=$(realpath "$1");work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/home" "$work/run"; chmod 700 "$work/run"
read -ra gio_flags <<<"$(pkg-config --cflags --libs gio-2.0)"
cc -DEGL_TRAY_TESTING=1 -O2 -Wall -Wextra -Werror -shared -fPIC -o "$work/inline.so" "$repo/tray/egl-ksni-proxy.c" -pthread -lelf "${gio_flags[@]}"
cat >"$work/bus.conf" <<'XML'
<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-BUS Bus Configuration 1.0//EN" "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig><type>session</type><listen>unix:tmpdir=/tmp</listen><auth>EXTERNAL</auth><policy context="default"><allow send_destination="*"/><allow receive_sender="*"/><allow own="*"/></policy></busconfig>
XML
export EGL_EXPERIMENT_DIR="$work" EGL_INLINE_HELPER_SOCKET="$work/helper.sock" HOME="$work/home" XDG_CONFIG_HOME="$work/config" XDG_DATA_HOME="$work/data" XDG_CACHE_HOME="$work/cache" XDG_STATE_HOME="$work/state" XDG_RUNTIME_DIR="$work/run" LANGUAGE=C LC_ALL=C NO_AT_BRIDGE=1
dbus-run-session --config-file="$work/bus.conf" -- "$0" --inside "$launcher"
