#!/usr/bin/env bash
# Run only in a disposable environment containing the installed package.
set -euo pipefail
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
if [[ ${1:-} == --inside ]]; then
  Xvfb -displayfd 3 -screen 0 1280x720x24 -nolisten tcp 3>"$EGL_PACKAGE_TEST_DIR/display" >"$EGL_PACKAGE_TEST_DIR/xvfb.log" 2>&1 &
  xvfb_pid=$!
  # shellcheck disable=SC2329 # Invoked by the EXIT trap.
  cleanup() { kill "$xvfb_pid" 2>/dev/null || true; wait "$xvfb_pid" 2>/dev/null || true; }
  trap cleanup EXIT
  for _ in {1..100}; do
    [[ -s $EGL_PACKAGE_TEST_DIR/display ]] && break
    kill -0 "$xvfb_pid" 2>/dev/null || { cat "$EGL_PACKAGE_TEST_DIR/xvfb.log" >&2; exit 1; }
    sleep 0.1
  done
  [[ -s $EGL_PACKAGE_TEST_DIR/display ]] || { echo 'Xvfb did not start' >&2; exit 1; }
  DISPLAY=":"$(<"$EGL_PACKAGE_TEST_DIR/display"); export DISPLAY
  launcher=${EGL_PACKAGE_TEST_LAUNCHER:-/usr/bin/epic-games-launcher}
  "$repo/tests/upstream-tray-probe.py" "$launcher"
  for _ in {1..50}; do
    [[ -z $(find "$XDG_RUNTIME_DIR" -mindepth 1 -maxdepth 1 -name 'egl-tray.*' -print -quit) ]] && break
    sleep 0.1
  done
  if [[ -n $(find "$XDG_RUNTIME_DIR" -mindepth 1 -maxdepth 1 -name 'egl-tray.*' -print -quit) ]]; then
    echo 'Launcher left tray runtime resources after exit' >&2; exit 1
  fi
  echo 'Installed wrapper and tray resources verified'
  exit 0
fi
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/home" "$work/run" "$work/bin"; chmod 700 "$work/run"
cat >"$work/bus.conf" <<'XML'
<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-BUS Bus Configuration 1.0//EN" "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig><type>session</type><listen>unix:tmpdir=/tmp</listen><auth>EXTERNAL</auth><policy context="default"><allow send_destination="*"/><allow receive_sender="*"/><allow own="*"/></policy></busconfig>
XML
cat >"$work/chooser" <<'EOS'
#!/bin/sh
if [ "${EGL_PACKAGE_TEST_REAL_CHOOSER:-0}" = 1 ]; then
  /usr/bin/egl-proton &
  chooser=$!
  attempts=0
  while [ "$attempts" -lt 100 ]; do
    if xdotool search --name 'Epic Games: Proton selection' >/dev/null 2>&1; then
      : > "$EGL_PROBE_CHOOSER_MARKER"
      wait "$chooser"
      exit $?
    fi
    kill -0 "$chooser" 2>/dev/null || exit 1
    attempts=$((attempts + 1))
    sleep 0.05
  done
  kill "$chooser" 2>/dev/null || true
  exit 1
fi
: > "$EGL_PROBE_CHOOSER_MARKER"
EOS
chmod 700 "$work/chooser"
ln -s "$work/chooser" "$work/bin/egl-proton"
PATH="$work/bin:$PATH"; export PATH
export EGL_PACKAGE_TEST_DIR="$work" HOME="$work/home" XDG_CONFIG_HOME="$work/config" XDG_DATA_HOME="$work/data" XDG_CACHE_HOME="$work/cache" XDG_STATE_HOME="$work/state" XDG_RUNTIME_DIR="$work/run" LANGUAGE=C LC_ALL=C NO_AT_BRIDGE=1
export EGL_PROBE_CHOOSER_MARKER="$work/chooser-called" EGL_PROBE_VERIFY_ICON=1
dbus-run-session --config-file="$work/bus.conf" -- "$0" --inside
