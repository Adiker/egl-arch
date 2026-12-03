#!/usr/bin/env python3
"""Synthetic item for testing the probe, not the tray integration."""

import os
from gi.repository import Gio, GLib

loop = GLib.MainLoop()
name = f"org.kde.StatusNotifierItem-{os.getpid()}-1"
original_id = int(os.environ.get("FAKE_ORIG_ID", "1"))
menu_path = "/MenuBar"
item = Gio.DBusNodeInfo.new_for_xml(
    """<node><interface name="org.kde.StatusNotifierItem"><property name="Menu" type="o" access="read"/><property name="Status" type="s" access="read"/><signal name="NewIcon"/></interface></node>"""
)
control = Gio.DBusNodeInfo.new_for_xml(
    '<node><interface name="org.egl.TestControl"><method name="DropItem"/></interface></node>'
)
menu = Gio.DBusNodeInfo.new_for_xml("""<node><interface name="com.canonical.dbusmenu">
<method name="GetLayout"><arg type="i" direction="in"/><arg type="i" direction="in"/><arg type="as" direction="in"/><arg type="u" direction="out"/><arg type="(ia{sv}av)" direction="out"/></method>
<method name="GetProperty"><arg type="i" direction="in"/><arg type="s" direction="in"/><arg type="v" direction="out"/></method>
<method name="AboutToShow"><arg type="i" direction="in"/><arg type="b" direction="out"/></method>
<method name="Event"><arg type="i" direction="in"/><arg type="s" direction="in"/><arg type="v" direction="in"/><arg type="u" direction="in"/></method>
<method name="EventGroup"><arg type="a(isvu)" direction="in"/><arg type="ai" direction="out"/></method>
<method name="GetGroupProperties"><arg type="ai" direction="in"/><arg type="as" direction="in"/><arg type="a(ia{sv})" direction="out"/></method>
<method name="AboutToShowGroup"><arg type="ai" direction="in"/><arg type="ai" direction="out"/><arg type="ai" direction="out"/></method>
<signal name="LayoutUpdated"><arg type="u"/><arg type="i"/></signal>
<signal name="ItemsPropertiesUpdated"><arg type="a(ia{sv})"/><arg type="a(ias)"/></signal>
</interface></node>""")


def method(_c, _s, _p, _i, method_name, args, invocation):
    global menu_path
    if _p != menu_path:
        invocation.return_dbus_error("org.egl.Test.StaleMenu", "Old menu path was used")
        return
    if method_name == "GetLayout":
        children = [
            GLib.Variant(
                "(ia{sv}av)", (original_id, {"label": GLib.Variant("s", "Exit")}, [])
            )
        ]
        for k in range(int(os.environ.get("FAKE_CHOICES", "1"))):
            children.append(
                GLib.Variant(
                    "(ia{sv}av)",
                    (
                        2 + k,
                        {"label": GLib.Variant("s", "Choose Proton for games")},
                        [],
                    ),
                )
            )
        invocation.return_value(GLib.Variant("(u(ia{sv}av))", (1, (0, {}, children))))
    elif method_name == "GetProperty":
        label = (
            os.environ.get("FAKE_PROPERTY", "Exit")
            if args.unpack()[0] == original_id
            else "Choose Proton for games"
        )
        invocation.return_value(GLib.Variant("(v)", (GLib.Variant("s", label),)))
    elif method_name == "AboutToShow":
        invocation.return_value(GLib.Variant("(b)", (False,)))
    elif method_name == "GetGroupProperties":
        ids = args.unpack()[0] or [original_id] + [
            2 + k for k in range(int(os.environ.get("FAKE_CHOICES", "1")))
        ]
        rows = [
            (
                n,
                {
                    "label": GLib.Variant(
                        "s", "Exit" if n == original_id else "Choose Proton for games"
                    )
                },
            )
            for n in ids
        ]
        invocation.return_value(GLib.Variant("(a(ia{sv}))", (rows,)))
    elif method_name == "AboutToShowGroup":
        invocation.return_value(GLib.Variant("(aiai)", ([], [])))
    elif method_name == "EventGroup":
        if (
            any(
                event[0] != original_id and event[1] == "clicked"
                for event in args.unpack()[0]
            )
            and os.environ.get("EGL_PROBE_CHOOSER_MARKER")
            and not os.environ.get("FAKE_DISABLE_CHOOSER")
        ):
            open(os.environ["EGL_PROBE_CHOOSER_MARKER"], "w").close()
        invocation.return_value(GLib.Variant("(ai)", ([],)))
    elif method_name == "Event":
        if args.unpack()[0] == original_id and not os.environ.get(
            "FAKE_DISABLE_SIGNALS"
        ):
            if os.environ.get("FAKE_SWITCH_MENU") and menu_path == "/MenuBar":
                menu_path = "/ChangedMenu"
                _c.register_object(menu_path, menu.interfaces[0], method, None, None)
                _c.emit_signal(
                    None,
                    "/StatusNotifierItem",
                    "org.freedesktop.DBus.Properties",
                    "PropertiesChanged",
                    GLib.Variant(
                        "(sa{sv}as)",
                        (
                            "org.kde.StatusNotifierItem",
                            {}
                            if os.environ.get("FAKE_INVALIDATE_MENU")
                            else {"Menu": GLib.Variant("o", menu_path)},
                            ["Menu"] if os.environ.get("FAKE_INVALIDATE_MENU") else [],
                        ),
                    ),
                )
            _c.emit_signal(
                None,
                menu_path,
                "com.canonical.dbusmenu",
                "LayoutUpdated",
                GLib.Variant("(ui)", (2, 0)),
            )
            _c.emit_signal(
                None,
                "/StatusNotifierItem",
                "org.kde.StatusNotifierItem",
                "NewIcon",
                None,
            )
            _c.emit_signal(
                None,
                "/StatusNotifierItem",
                "org.freedesktop.DBus.Properties",
                "PropertiesChanged",
                GLib.Variant(
                    "(sa{sv}as)",
                    (
                        "org.kde.StatusNotifierItem",
                        {"Status": GLib.Variant("s", "Active")},
                        [],
                    ),
                ),
            )
        if (
            args.unpack()[0] != original_id
            and args.unpack()[1] == "clicked"
            and os.environ.get("EGL_PROBE_CHOOSER_MARKER")
            and not os.environ.get("FAKE_DISABLE_CHOOSER")
        ):
            open(os.environ["EGL_PROBE_CHOOSER_MARKER"], "w").close()
        invocation.return_value(None)


def acquired(conn, _name):
    conn.register_object(
        "/StatusNotifierItem",
        item.interfaces[0],
        None,
        lambda _c, _s, _p, _i, n: GLib.Variant("o", menu_path)
        if n == "Menu"
        else GLib.Variant("s", "Active"),
        None,
    )
    conn.register_object("/MenuBar", menu.interfaces[0], method, None, None)

    def drop_item(_c, _s, _p, _i, _m, _args, invocation):
        invocation.return_value(None)
        GLib.idle_add(lambda: Gio.bus_unown_name(owner) or False)

    conn.register_object("/TestControl", control.interfaces[0], drop_item, None, None)


def registered(conn, _name):
    def send():
        conn.call(
            "org.kde.StatusNotifierWatcher",
            "/StatusNotifierWatcher",
            "org.kde.StatusNotifierWatcher",
            "RegisterStatusNotifierItem",
            GLib.Variant("(s)", (name,)),
            None,
            Gio.DBusCallFlags.NONE,
            5000,
            None,
            None,
        )
        return False

    GLib.timeout_add(500, send)


owner = Gio.bus_own_name(
    Gio.BusType.SESSION, name, Gio.BusNameOwnerFlags.NONE, acquired, registered, None
)
loop.run()
