#!/usr/bin/env bash
# Exercise updates, ID collision and menu path changes with an isolated item.
set -euo pipefail
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
for mode in changed invalidated; do
  if [[ $mode == invalidated ]]; then export FAKE_INVALIDATE_MENU=1; else unset FAKE_INVALIDATE_MENU; fi
  FAKE_ORIG_ID=2147483000 FAKE_CHOICES=0 FAKE_SWITCH_MENU=1 EGL_PROBE_SIGNAL_TEST=1 \
  EGL_EXPERIMENT_FORCE_PROXY=1 EGL_EXPERIMENT_LAUNCHER_SCRIPT="$repo/experiments/tray-proxy/fake-item.py" \
    "$repo/tests/experiment-tray-proxy.sh" /usr/bin/python
done
