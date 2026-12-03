#!/usr/bin/env bash
# Two independent prototype launchers in the same private session bus.
set -euo pipefail
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
if [[ ${1:-} == --inside ]]; then
  watcher="" h1="" h2="" a1="" a2=""
  # shellcheck disable=SC2329 # Invoked by the EXIT trap.
  cleanup() { for pid in "$a1" "$a2" "$h1" "$h2" "$watcher"; do [[ -z $pid ]] || kill "$pid" 2>/dev/null || true; done; }
  trap cleanup EXIT
  python "$repo/experiments/tray-proxy/watcher-log.py" >"$EGL_MULTI_DIR/watcher.log" 2>&1 & watcher=$!
  env EGL_INLINE_WATCHER_ALIAS=org.kde.StatusNotifierWatcha1 EGL_PROXY_ITEM_NAME=org.egl.TrayProxy.p1 EGL_INLINE_HELPER_SOCKET="$EGL_MULTI_DIR/h1" python "$repo/libexec/egl-ksni-proxy" >"$EGL_MULTI_DIR/h1.log" 2>&1 & h1=$!
  env EGL_INLINE_WATCHER_ALIAS=org.kde.StatusNotifierWatcha2 EGL_PROXY_ITEM_NAME=org.egl.TrayProxy.p2 EGL_INLINE_HELPER_SOCKET="$EGL_MULTI_DIR/h2" python "$repo/libexec/egl-ksni-proxy" >"$EGL_MULTI_DIR/h2.log" 2>&1 & h2=$!
  for _ in {1..100}; do [[ -S $EGL_MULTI_DIR/h1 && -S $EGL_MULTI_DIR/h2 ]] && break; sleep 0.1; done
  [[ -S $EGL_MULTI_DIR/h1 && -S $EGL_MULTI_DIR/h2 ]] || { cat "$EGL_MULTI_DIR/h1.log" "$EGL_MULTI_DIR/h2.log"; exit 1; }
  bash -c 'export EGL_INLINE_WATCHER_ALIAS=org.kde.StatusNotifierWatcha1 EGL_INLINE_HELPER_SOCKET="$1/h1" EGL_INLINE_PROXY_SOCKET="$1/b1" EGL_EXPERIMENT_FORCE_PROXY=1 FAKE_CHOICES=0 LD_PRELOAD="$1/proxy.so"; exec python "$2/experiments/tray-proxy/fake-item.py"' _ "$EGL_MULTI_DIR" "$repo" >"$EGL_MULTI_DIR/a1.log" 2>&1 & a1=$!
  bash -c 'export EGL_INLINE_WATCHER_ALIAS=org.kde.StatusNotifierWatcha2 EGL_INLINE_HELPER_SOCKET="$1/h2" EGL_INLINE_PROXY_SOCKET="$1/b2" EGL_EXPERIMENT_FORCE_PROXY=1 FAKE_CHOICES=0 LD_PRELOAD="$1/proxy.so"; exec python "$2/experiments/tray-proxy/fake-item.py"' _ "$EGL_MULTI_DIR" "$repo" >"$EGL_MULTI_DIR/a2.log" 2>&1 & a2=$!
  for _ in {1..100}; do
    if grep -q 'org.egl.TrayProxy.p1' "$EGL_MULTI_DIR/watcher.log" && grep -q 'org.egl.TrayProxy.p2' "$EGL_MULTI_DIR/watcher.log"; then break; fi
    sleep 0.1
  done
  for n in 1 2; do
    grep -q "org.egl.TrayProxy.p$n" "$EGL_MULTI_DIR/watcher.log" || { cat "$EGL_MULTI_DIR/watcher.log" "$EGL_MULTI_DIR/h$n.log"; exit 1; }
    menu=$(gdbus call --session --dest "org.egl.TrayProxy.p$n" --object-path /MenuBar --method com.canonical.dbusmenu.GetLayout 0 4 '[]')
    [[ $menu == *'Choose Proton for games'* ]] || { echo "Missing choice in item $n" >&2; exit 1; }
  done
  echo 'Both tray items are registered with separate Proton menus'
  kill "$h1"; wait "$h1" 2>/dev/null || true; h1=
  for _ in {1..100}; do grep -q "org.kde.StatusNotifierItem-$a1-1" "$EGL_MULTI_DIR/watcher.log" && break; sleep 0.1; done
  grep -q "org.kde.StatusNotifierItem-$a1-1" "$EGL_MULTI_DIR/watcher.log" || { echo 'First original item did not recover' >&2; exit 1; }
  kill -0 "$h2"
  menu=$(gdbus call --session --dest org.egl.TrayProxy.p2 --object-path /MenuBar --method com.canonical.dbusmenu.GetLayout 0 4 '[]')
  [[ $menu == *'Choose Proton for games'* ]] || { echo 'Second item was affected' >&2; exit 1; }
  echo 'First item recovered; second item remained active'
  gdbus call --session --dest "org.kde.StatusNotifierItem-$a2-1" --object-path /TestControl --method org.egl.TestControl.DropItem >/dev/null
  for _ in {1..100}; do kill -0 "$h2" 2>/dev/null || break; sleep 0.1; done
  if kill -0 "$h2" 2>/dev/null; then echo 'Helper did not exit after source item disappeared' >&2; exit 1; fi
  sleep 0.3
  kill -0 "$a2"
  if grep -q "org.kde.StatusNotifierItem-$a2-1" "$EGL_MULTI_DIR/watcher.log"; then
    echo 'Stale original item was incorrectly registered' >&2; exit 1
  fi
  echo 'Disappearing source did not create a stale tray item'
  exit 0
fi
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
read -ra gio_flags <<<"$(pkg-config --cflags --libs gio-2.0)"
cc -DEGL_TRAY_TESTING=1 -O2 -Wall -Wextra -Werror -fPIC -shared -pthread -o "$work/proxy.so" "$repo/tray/egl-ksni-proxy.c" -lelf "${gio_flags[@]}"
export EGL_MULTI_DIR="$work" LANGUAGE=C LC_ALL=C
dbus-run-session -- "$0" --inside
