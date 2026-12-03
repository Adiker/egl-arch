#!/usr/bin/env python3
import os
import sys
from gi.repository import Gio, GLib

connection = Gio.bus_get_sync(Gio.BusType.SESSION, None)
reply = connection.call_sync(
    "org.freedesktop.DBus",
    "/org/freedesktop/DBus",
    "org.freedesktop.DBus",
    "GetConnectionUnixProcessID",
    GLib.Variant("(s)", (connection.get_unique_name(),)),
    GLib.VariantType.new("(u)"),
    Gio.DBusCallFlags.NONE,
    5000,
    None,
)
if os.environ.get("LD_PRELOAD") != os.environ.get("EGL_EXPECT_PRELOAD"):
    print("FAIL: previous LD_PRELOAD was not preserved", file=sys.stderr)
    sys.exit(1)
actual = os.getpid()
observed = reply.unpack()[0]
print(f"child process: {actual}; D-Bus peer PID: {observed}", flush=True)
if actual != observed:
    print("FAIL: child process identity was changed", file=sys.stderr)
    sys.exit(1)
