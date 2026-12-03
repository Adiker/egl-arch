#!/usr/bin/env bash
set -euo pipefail
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
export EGL_PROBE_CHOOSER_MARKER="$work/chooser"
for count in 0 1 2; do
  rm -f "$EGL_PROBE_CHOOSER_MARKER"
  if FAKE_CHOICES=$count dbus-run-session -- "$repo/tests/upstream-tray-probe.py" "$repo/experiments/tray-proxy/fake-item.py" > "$work/result" 2>&1; then
    status=0
  else
    status=$?
  fi
  if [[ $count == 1 ]]; then
    [[ $status == 0 && -f $EGL_PROBE_CHOOSER_MARKER ]] || { cat "$work/result"; exit 1; }
  else
    [[ $status == 1 && ! -e $EGL_PROBE_CHOOSER_MARKER ]] || { cat "$work/result"; exit 1; }
    grep -q "expected exactly one Proton menu item; found $count" "$work/result"
  fi
  printf 'Probe correctly handled %s Proton items\n' "$count"
done
rm -f "$EGL_PROBE_CHOOSER_MARKER"
if FAKE_DISABLE_CHOOSER=1 dbus-run-session -- "$repo/tests/upstream-tray-probe.py" "$repo/experiments/tray-proxy/fake-item.py" > "$work/result" 2>&1; then
  echo 'Probe missed chooser activation failure' >&2; exit 1
fi
grep -q 'menu activation did not launch chooser' "$work/result"
printf 'Probe correctly detected chooser activation failure\n'
if FAKE_PROPERTY=wrong dbus-run-session -- "$repo/tests/upstream-tray-probe.py" "$repo/experiments/tray-proxy/fake-item.py" > "$work/result" 2>&1; then
  echo 'Probe missed original property forwarding failure' >&2; exit 1
fi
grep -q 'original menu property was not forwarded correctly' "$work/result"
printf 'Probe correctly detected original property forwarding failure\n'
