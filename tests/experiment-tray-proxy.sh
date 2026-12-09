#!/usr/bin/env bash
# Research-only experiment. Never run this with an existing user D-Bus session.
set -euo pipefail
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
if [[ ${1:-} == --inside ]]; then
  launcher=$2
  Xvfb -displayfd 3 -screen 0 1280x720x24 -nolisten tcp 3>"$EGL_EXPERIMENT_DIR/display" > "$EGL_EXPERIMENT_DIR/xvfb.log" 2>&1 &
  xvfb_pid=$!
  menu_pid=
  # shellcheck disable=SC2329 # Invoked by the EXIT trap.
  cleanup() {
    if [[ -n $menu_pid ]]; then kill "$menu_pid" 2>/dev/null || true; fi
    kill "$xvfb_pid" 2>/dev/null || true
    wait "$xvfb_pid" 2>/dev/null || true
  }
  trap cleanup EXIT
  for _ in {1..100}; do
    [[ -s $EGL_EXPERIMENT_DIR/display ]] && break
    kill -0 "$xvfb_pid" 2>/dev/null || { cat "$EGL_EXPERIMENT_DIR/xvfb.log" >&2; exit 1; }
    sleep 0.1
  done
  [[ -s $EGL_EXPERIMENT_DIR/display ]] || { echo 'Xvfb did not start' >&2; exit 1; }
  DISPLAY=":"$(<"$EGL_EXPERIMENT_DIR/display")
  export DISPLAY
  python "$repo/libexec/egl-ksni-proxy" > "$EGL_EXPERIMENT_DIR/menu.log" 2>&1 &
  menu_pid=$!
  for _ in {1..100}; do
    [[ -S $EGL_INLINE_HELPER_SOCKET ]] && break
    kill -0 "$menu_pid" 2>/dev/null || { cat "$EGL_EXPERIMENT_DIR/menu.log" >&2; exit 1; }
    sleep 0.1
  done
  [[ -S $EGL_INLINE_HELPER_SOCKET ]] || { echo 'Helper did not start' >&2; exit 1; }
  if "$repo/tests/upstream-tray-probe.py" "$EGL_EXPERIMENT_DIR/launch" > "$EGL_EXPERIMENT_DIR/probe.log" 2>&1; then
    status=0
  else
    status=$?
  fi
  if [[ $status == 0 ]]; then
    for _ in {1..50}; do
      kill -0 "$menu_pid" 2>/dev/null || break
      sleep 0.1
    done
    if kill -0 "$menu_pid" 2>/dev/null; then
      echo 'Proxy remained active after source disconnected' >&2
      status=1
    fi
  fi
  cat "$EGL_EXPERIMENT_DIR/probe.log" "$EGL_EXPERIMENT_DIR/menu.log"
  exit "$status"
fi
[[ $# == 1 && -x $1 ]] || { echo "Usage: $0 /absolute/path/to/EpicGamesLauncher" >&2; exit 2; }
launcher=$(realpath "$1")
work=$(mktemp -d)
# WebKit child processes can finish writing their profile just after the
# launcher and the private D-Bus session exit. Retry only the teardown;
# never rerun the probe or hide a persistent cleanup error.
# shellcheck disable=SC2329 # Invoked by the EXIT trap.
cleanup_work() {
  local status=$1 attempt
  for ((attempt=0; attempt<20; attempt++)); do
    if rm -rf -- "$work" 2>/dev/null; then return "$status"; fi
    sleep 0.1
  done
  if ! rm -rf -- "$work"; then
    echo "Could not remove tray test directory: $work" >&2
    if (( status == 0 )); then return 1; fi
  fi
  return "$status"
}
trap 'cleanup_work "$?"' EXIT
mkdir -p "$work/home" "$work/run" "$work/bin"
chmod 700 "$work/run"
read -ra gio_flags <<<"$(pkg-config --cflags --libs gio-2.0)"
cc -DEGL_TRAY_TESTING=1 -O2 -Wall -Wextra -Werror -shared -fPIC -o "$work/inline.so" "$repo/tray/egl-ksni-proxy.c" -pthread -lelf "${gio_flags[@]}"
cat > "$work/bus.conf" <<'XML'
<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-BUS Bus Configuration 1.0//EN" "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig><type>session</type><listen>unix:tmpdir=/tmp</listen><auth>EXTERNAL</auth><policy context="default"><allow send_destination="*"/><allow receive_sender="*"/><allow own="*"/></policy></busconfig>
XML
cat > "$work/chooser" <<'EOS'
#!/bin/sh
: > "$EGL_PROBE_CHOOSER_MARKER"
EOS
cat > "$work/launch" <<'EOS'
#!/bin/sh
export EGL_INLINE_PROXY_SOCKET="$EGL_EXPERIMENT_DIR/bus"
export LD_PRELOAD="$EGL_EXPERIMENT_DIR/inline.so"
if [ -n "${EGL_EXPERIMENT_LAUNCHER_SCRIPT:-}" ]; then
  exec "$EGL_EXPERIMENT_LAUNCHER" "$EGL_EXPERIMENT_LAUNCHER_SCRIPT"
fi
exec "$EGL_EXPERIMENT_LAUNCHER"
EOS
chmod 700 "$work/chooser" "$work/launch"
ln -s "$work/chooser" "$work/bin/egl-proton"
PATH="$work/bin:$PATH"; export PATH
export EGL_EXPERIMENT_DIR="$work" EGL_EXPERIMENT_LAUNCHER="$launcher"
export HOME="$work/home" XDG_CONFIG_HOME="$work/config" XDG_DATA_HOME="$work/data" XDG_CACHE_HOME="$work/cache" XDG_STATE_HOME="$work/state" XDG_RUNTIME_DIR="$work/run" LANGUAGE=C LC_ALL=C NO_AT_BRIDGE=1
export EGL_INLINE_HELPER_SOCKET="$work/helper.sock" EGL_PROBE_CHOOSER_MARKER="$work/chooser-called" EGL_EXPERIMENT_CHECK_PID=1
dbus-run-session --config-file="$work/bus.conf" -- "$0" --inside "$launcher"
