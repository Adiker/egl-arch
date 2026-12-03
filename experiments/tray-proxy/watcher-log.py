import os
from gi.repository import Gio, GLib

xml = """<node><interface name="org.kde.StatusNotifierWatcher"><method name="RegisterStatusNotifierItem"><arg type="s" direction="in"/></method><method name="RegisterStatusNotifierHost"><arg type="s" direction="in"/></method><property name="IsStatusNotifierHostRegistered" type="b" access="read"/><property name="ProtocolVersion" type="i" access="read"/><property name="RegisteredStatusNotifierItems" type="as" access="read"/><signal name="StatusNotifierItemRegistered"><arg type="s"/></signal></interface></node>"""
loop = GLib.MainLoop()
node = Gio.DBusNodeInfo.new_for_xml(xml)


def call(c, s, p, i, m, args, inv):
    print("CALL", s, m, args.unpack(), flush=True)
    if os.environ.get("EGL_TEST_REJECT_PROXY") and args.unpack()[0].startswith(
        "org.egl."
    ):
        inv.return_dbus_error("org.egl.Test.Refused", "Synthetic watcher rejection")
        return
    inv.return_value(None)


def prop(c, s, p, i, n):
    return {
        "IsStatusNotifierHostRegistered": GLib.Variant("b", True),
        "ProtocolVersion": GLib.Variant("i", 0),
        "RegisteredStatusNotifierItems": GLib.Variant("as", []),
    }[n]


def acquired(c, n):
    c.register_object("/StatusNotifierWatcher", node.interfaces[0], call, prop, None)
    print("READY", flush=True)


Gio.bus_own_name(
    Gio.BusType.SESSION,
    "org.kde.StatusNotifierWatcher",
    Gio.BusNameOwnerFlags.NONE,
    acquired,
    None,
    None,
)
loop.run()
