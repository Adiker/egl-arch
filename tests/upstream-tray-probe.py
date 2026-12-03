#!/usr/bin/env python3
"""Probe an installed launcher in an already isolated D-Bus/display session.

Run under a private D-Bus session and Xvfb with temporary HOME and XDG paths.
Checks the actual D-Bus menu and optionally verifies chooser activation.
It is an unfinished probe, not a release compatibility gate.
"""

import os
import subprocess
import sys
import threading
import time

from gi.repository import Gio, GLib

WATCHER = """<node><interface name="org.kde.StatusNotifierWatcher">
<method name="RegisterStatusNotifierItem"><arg type="s" direction="in"/></method>
<method name="RegisterStatusNotifierHost"><arg type="s" direction="in"/></method>
<property name="IsStatusNotifierHostRegistered" type="b" access="read"/>
<property name="ProtocolVersion" type="i" access="read"/>
<property name="RegisteredStatusNotifierItems" type="as" access="read"/>
<signal name="StatusNotifierItemRegistered"><arg type="s"/></signal>
</interface></node>"""


def main():
    if len(sys.argv) != 2 or not os.path.isfile(sys.argv[1]):
        print("usage: upstream-tray-probe.py LAUNCHER", file=sys.stderr)
        return 2
    loop = GLib.MainLoop()
    node = Gio.DBusNodeInfo.new_for_xml(WATCHER)
    state = {"result": 1, "child": None, "item": None}

    def check(conn, name, path):
        try:
            if os.environ.get("EGL_PROBE_VERIFY_ICON"):
                props = conn.call_sync(
                    name,
                    path,
                    "org.freedesktop.DBus.Properties",
                    "GetAll",
                    GLib.Variant("(s)", ("org.kde.StatusNotifierItem",)),
                    GLib.VariantType.new("(a{sv})"),
                    Gio.DBusCallFlags.NONE,
                    5000,
                    None,
                ).unpack()[0]
                if not props.get("Id") or not (
                    props.get("IconName") or props.get("IconPixmap")
                ):
                    raise RuntimeError(
                        "launcher tray icon identity or artwork is missing"
                    )
                print("Tray icon properties verified", flush=True)
            value = conn.call_sync(
                name,
                path,
                "org.freedesktop.DBus.Properties",
                "Get",
                GLib.Variant("(ss)", ("org.kde.StatusNotifierItem", "Menu")),
                GLib.VariantType.new("(v)"),
                Gio.DBusCallFlags.NONE,
                5000,
                None,
            )
            menu_path = value.unpack()[0]
            layout = conn.call_sync(
                name,
                menu_path,
                "com.canonical.dbusmenu",
                "GetLayout",
                GLib.Variant("(iias)", (0, 5, [])),
                GLib.VariantType.new("(u(ia{sv}av))"),
                Gio.DBusCallFlags.NONE,
                5000,
                None,
            )
            root = layout.unpack()[1]

            def labels(item):
                return [item[1].get("label", "")] + [
                    label for child in item[2] for label in labels(child)
                ]

            found = labels(root)
            print("Observed menu:", found, flush=True)
            count = sum(
                label in ("Choose Proton for games", "Выбрать Proton для игр")
                for label in found
            )
            if count != 1:
                raise RuntimeError(
                    f"expected exactly one Proton menu item; found {count}"
                )
            if not any(
                label
                for label in found
                if label not in ("Choose Proton for games", "Выбрать Proton для игр")
            ):
                raise RuntimeError("original Epic menu entries are missing")

            def entries(item):
                return [item] + [entry for child in item[2] for entry in entries(child)]

            original = next(
                item
                for item in entries(root)
                if item[1].get("label")
                and item[1].get("label")
                not in ("Choose Proton for games", "Выбрать Proton для игр")
            )
            label = conn.call_sync(
                name,
                menu_path,
                "com.canonical.dbusmenu",
                "GetProperty",
                GLib.Variant("(is)", (original[0], "label")),
                GLib.VariantType.new("(v)"),
                Gio.DBusCallFlags.NONE,
                5000,
                None,
            ).unpack()[0]
            if label != original[1]["label"]:
                raise RuntimeError("original menu property was not forwarded correctly")
            conn.call_sync(
                name,
                menu_path,
                "com.canonical.dbusmenu",
                "AboutToShow",
                GLib.Variant("(i)", (original[0],)),
                GLib.VariantType.new("(b)"),
                Gio.DBusCallFlags.NONE,
                5000,
                None,
            )
            if original[1]["label"] == "Open Epic Games Launcher":
                conn.call_sync(
                    name,
                    menu_path,
                    "com.canonical.dbusmenu",
                    "Event",
                    GLib.Variant(
                        "(isvu)", (original[0], "clicked", GLib.Variant("s", ""), 0)
                    ),
                    GLib.VariantType.new("()"),
                    Gio.DBusCallFlags.NONE,
                    5000,
                    None,
                )
                print("Original open action accepted", flush=True)
            print("Original menu property and AboutToShow forwarded", flush=True)
            if os.environ.get("EGL_PROBE_SIGNAL_TEST"):
                observed = threading.Event()
                icon_observed = threading.Event()
                properties_observed = threading.Event()
                menu_signal = []

                def on_properties(_c, _s, _p, _i, _n, args, _u):
                    _interface, changes, invalidated = args.unpack()
                    if "Menu" in changes or "Menu" in invalidated:
                        menu_signal.append((changes.get("Menu"), "Menu" in invalidated))
                    properties_observed.set()

                icon_sub = conn.signal_subscribe(
                    name,
                    "org.kde.StatusNotifierItem",
                    "NewIcon",
                    "/StatusNotifierItem",
                    None,
                    Gio.DBusSignalFlags.NONE,
                    lambda *_: icon_observed.set(),
                    None,
                )
                properties_sub = conn.signal_subscribe(
                    name,
                    "org.freedesktop.DBus.Properties",
                    "PropertiesChanged",
                    "/StatusNotifierItem",
                    None,
                    Gio.DBusSignalFlags.NONE,
                    on_properties,
                    None,
                )
                subscription = conn.signal_subscribe(
                    name,
                    "com.canonical.dbusmenu",
                    "LayoutUpdated",
                    menu_path,
                    None,
                    Gio.DBusSignalFlags.NONE,
                    lambda *_: observed.set(),
                    None,
                )
                conn.call_sync(
                    name,
                    menu_path,
                    "com.canonical.dbusmenu",
                    "Event",
                    GLib.Variant(
                        "(isvu)", (original[0], "clicked", GLib.Variant("s", ""), 0)
                    ),
                    GLib.VariantType.new("()"),
                    Gio.DBusCallFlags.NONE,
                    5000,
                    None,
                )
                if not observed.wait(5):
                    raise RuntimeError("menu layout signal was not relayed")
                if not icon_observed.wait(5):
                    raise RuntimeError("icon signal was not relayed")
                if not properties_observed.wait(5):
                    raise RuntimeError("properties changed signal was not relayed")
                conn.signal_unsubscribe(subscription)
                conn.signal_unsubscribe(icon_sub)
                conn.signal_unsubscribe(properties_sub)
                print("Original layout, icon and property signals received", flush=True)
                if os.environ.get("FAKE_SWITCH_MENU"):
                    if not menu_signal or (menu_signal[0][0] not in (None, menu_path)):
                        raise RuntimeError(
                            "menu path change signal exposed upstream path or was missing"
                        )
                    current_menu = conn.call_sync(
                        name,
                        "/StatusNotifierItem",
                        "org.freedesktop.DBus.Properties",
                        "Get",
                        GLib.Variant("(ss)", ("org.kde.StatusNotifierItem", "Menu")),
                        GLib.VariantType.new("(v)"),
                        Gio.DBusCallFlags.NONE,
                        5000,
                        None,
                    ).unpack()[0]
                    if current_menu != menu_path:
                        raise RuntimeError("proxy exposed upstream menu path")
                    conn.call_sync(
                        name,
                        menu_path,
                        "com.canonical.dbusmenu",
                        "GetProperty",
                        GLib.Variant("(is)", (original[0], "label")),
                        GLib.VariantType.new("(v)"),
                        Gio.DBusCallFlags.NONE,
                        5000,
                        None,
                    )
                    print("Updated source menu path verified", flush=True)
            marker = os.environ.get("EGL_PROBE_CHOOSER_MARKER")
            if marker:
                choice = next(
                    item
                    for item in entries(root)
                    if item[1].get("label")
                    in ("Choose Proton for games", "Выбрать Proton для игр")
                )
                own_label = conn.call_sync(
                    name,
                    menu_path,
                    "com.canonical.dbusmenu",
                    "GetProperty",
                    GLib.Variant("(is)", (choice[0], "label")),
                    GLib.VariantType.new("(v)"),
                    Gio.DBusCallFlags.NONE,
                    5000,
                    None,
                ).unpack()[0]
                if own_label != choice[1]["label"]:
                    raise RuntimeError("choice property is inconsistent with layout")
                group = conn.call_sync(
                    name,
                    menu_path,
                    "com.canonical.dbusmenu",
                    "GetGroupProperties",
                    GLib.Variant("(aias)", ([original[0], choice[0]], ["label"])),
                    GLib.VariantType.new("(a(ia{sv}))"),
                    Gio.DBusCallFlags.NONE,
                    5000,
                    None,
                ).unpack()[0]
                by_id = dict(group)
                if (
                    by_id.get(choice[0], {}).get("label") != own_label
                    or by_id.get(original[0], {}).get("label") != label
                ):
                    raise RuntimeError(
                        "group properties did not preserve both menu items"
                    )
                all_group = conn.call_sync(
                    name,
                    menu_path,
                    "com.canonical.dbusmenu",
                    "GetGroupProperties",
                    GLib.Variant("(aias)", ([], ["label"])),
                    GLib.VariantType.new("(a(ia{sv}))"),
                    Gio.DBusCallFlags.NONE,
                    5000,
                    None,
                ).unpack()[0]
                if dict(all_group).get(choice[0], {}).get("label") != own_label:
                    raise RuntimeError("group properties for all items omitted choice")
                conn.call_sync(
                    name,
                    menu_path,
                    "com.canonical.dbusmenu",
                    "AboutToShowGroup",
                    GLib.Variant("(ai)", ([original[0], choice[0]],)),
                    GLib.VariantType.new("(aiai)"),
                    Gio.DBusCallFlags.NONE,
                    5000,
                    None,
                )
                conn.call_sync(
                    name,
                    menu_path,
                    "com.canonical.dbusmenu",
                    "Event",
                    GLib.Variant(
                        "(isvu)", (choice[0], "hovered", GLib.Variant("s", ""), 0)
                    ),
                    GLib.VariantType.new("()"),
                    Gio.DBusCallFlags.NONE,
                    5000,
                    None,
                )
                time.sleep(0.1)
                if os.path.exists(marker):
                    raise RuntimeError("non-click event incorrectly launched chooser")
                conn.call_sync(
                    name,
                    menu_path,
                    "com.canonical.dbusmenu",
                    "Event",
                    GLib.Variant(
                        "(isvu)", (choice[0], "clicked", GLib.Variant("s", ""), 0)
                    ),
                    GLib.VariantType.new("()"),
                    Gio.DBusCallFlags.NONE,
                    5000,
                    None,
                )
                deadline = time.monotonic() + 5
                while not os.path.exists(marker) and time.monotonic() < deadline:
                    time.sleep(0.05)
                if not os.path.exists(marker):
                    raise RuntimeError("menu activation did not launch chooser")
                print("Chooser activation observed", flush=True)
                os.unlink(marker)
                conn.call_sync(
                    name,
                    menu_path,
                    "com.canonical.dbusmenu",
                    "EventGroup",
                    GLib.Variant(
                        "(a(isvu))",
                        (
                            [
                                (original[0], "hovered", GLib.Variant("i", 17), 0),
                                (choice[0], "clicked", GLib.Variant("s", ""), 0),
                            ],
                        ),
                    ),
                    GLib.VariantType.new("(ai)"),
                    Gio.DBusCallFlags.NONE,
                    5000,
                    None,
                )
                deadline = time.monotonic() + 5
                while not os.path.exists(marker) and time.monotonic() < deadline:
                    time.sleep(0.05)
                if not os.path.exists(marker):
                    raise RuntimeError("group event did not launch chooser")
                print("Choice properties and group methods verified", flush=True)
            state["result"] = 0
        except Exception as exc:
            print(f"Tray probe failed: {exc}", file=sys.stderr, flush=True)
        GLib.idle_add(loop.quit)

    def method(conn, sender, path, interface, name, args, invocation):
        invocation.return_value(None)
        if name == "RegisterStatusNotifierItem" and state["item"] is None:
            item = args.unpack()[0]
            service, _, object_path = item.partition("/")
            if item.startswith("/"):
                service, object_path = sender, item.lstrip("/")
            state["item"] = item
            threading.Thread(
                target=check,
                args=(conn, service, "/" + (object_path or "StatusNotifierItem")),
                daemon=True,
            ).start()

    def prop(_conn, _sender, _path, _interface, name):
        return {
            "IsStatusNotifierHostRegistered": GLib.Variant("b", True),
            "ProtocolVersion": GLib.Variant("i", 0),
            "RegisteredStatusNotifierItems": GLib.Variant("as", []),
        }[name]

    def acquired(conn, _name):
        conn.register_object(
            "/StatusNotifierWatcher", node.interfaces[0], method, prop, None
        )
        state["child"] = subprocess.Popen([sys.argv[1]], start_new_session=True)

    def timeout():
        print(
            "Tray probe failed: no usable registered menu before timeout",
            file=sys.stderr,
        )
        loop.quit()
        return False

    owner = Gio.bus_own_name(
        Gio.BusType.SESSION,
        "org.kde.StatusNotifierWatcher",
        Gio.BusNameOwnerFlags.NONE,
        acquired,
        None,
        None,
    )
    GLib.timeout_add_seconds(30, timeout)
    try:
        loop.run()
    finally:
        Gio.bus_unown_name(owner)
        child = state["child"]
        if child is not None:
            import signal

            try:
                os.killpg(child.pid, signal.SIGTERM)
            except ProcessLookupError:
                pass
            try:
                child.wait(timeout=5)
            except subprocess.TimeoutExpired:
                os.killpg(child.pid, signal.SIGKILL)
                child.wait()
    return state["result"]


if __name__ == "__main__":
    sys.exit(main())
