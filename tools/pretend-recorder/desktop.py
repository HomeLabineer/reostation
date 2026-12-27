#!/usr/bin/env python3
"""Stands in for the desktop's notifications and tray, so alerts can be tested without bothering anyone.
Run ReoViewer and this on a bus of their own:  dbus-run-session sh -c 'desktop.py & sleep 1; reoviewer --self-test DIR TIME alerts'
Prints every notification, and presses its button half a second later. A bus started with a configuration
without service folders keeps the desktop's own helpers from starting on it."""
from gi.repository import Gio, GLib

XML = """<node><interface name="org.freedesktop.Notifications">
<method name="Notify"><arg type="s" direction="in"/><arg type="u" direction="in"/><arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="as" direction="in"/><arg type="a{sv}" direction="in"/><arg type="i" direction="in"/><arg type="u" direction="out"/></method>
<signal name="ActionInvoked"><arg type="u"/><arg type="s"/></signal></interface>
<interface name="org.kde.StatusNotifierWatcher"><method name="RegisterStatusNotifierItem"><arg type="s" direction="in"/></method>
<property name="IsStatusNotifierHostRegistered" type="b" access="read"/><property name="ProtocolVersion" type="i" access="read"/>
<property name="RegisteredStatusNotifierItems" type="as" access="read"/></interface></node>"""
last = 0


def call(bus, sender, path, iface, method, args, reply):
    global last
    if method != "Notify":
        print("tray icon", flush=True)
        return reply.return_value(None)
    _, replaces, _, title, text, actions, _, _ = args.unpack()
    last = replaces or last + 1
    now = last
    print(f"notification {now}{' again' if replaces else ''}: {title} | {text} | {actions[1]}", flush=True)
    if actions[1] != "Open":  # that one only explains the tray
        GLib.timeout_add(500, lambda: bus.emit_signal(None, path, iface, "ActionInvoked", GLib.Variant("(us)", (now, "default"))) and False)
    reply.return_value(GLib.Variant("(u)", (now,)))


def get(bus, sender, path, iface, name):
    return {"IsStatusNotifierHostRegistered": GLib.Variant("b", True), "ProtocolVersion": GLib.Variant("i", 0)}.get(name, GLib.Variant("as", []))


node = Gio.DBusNodeInfo.new_for_xml(XML)
places = [("org.freedesktop.Notifications", "/org/freedesktop/Notifications"), ("org.kde.StatusNotifierWatcher", "/StatusNotifierWatcher")]
for (name, path), iface in zip(places, node.interfaces):
    Gio.bus_own_name(Gio.BusType.SESSION, name, 0, lambda bus, _, p=path, i=iface: bus.register_object(p, i, call, get, None), None, None)
GLib.MainLoop().run()
