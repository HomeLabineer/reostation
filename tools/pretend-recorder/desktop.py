#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Stands in for the desktop's notifications and tray, so alerts can be tested without bothering anyone.
hidden.sh starts it on the message bus of the hidden desktop. Prints every notification, and clicks it half a
second later. The interface io.github.homelabineer.Test keeps it from that (Hold), says what came last (Last)
and presses a button of it (Press)."""
from gi.repository import Gio, GLib

XML = """<node><interface name="org.freedesktop.Notifications">
<method name="Notify"><arg type="s" direction="in"/><arg type="u" direction="in"/><arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="as" direction="in"/><arg type="a{sv}" direction="in"/><arg type="i" direction="in"/><arg type="u" direction="out"/></method>
<signal name="ActionInvoked"><arg type="u"/><arg type="s"/></signal><signal name="NotificationClosed"><arg type="u"/><arg type="u"/></signal></interface>
<interface name="org.kde.StatusNotifierWatcher"><method name="RegisterStatusNotifierItem"><arg type="s" direction="in"/></method>
<property name="IsStatusNotifierHostRegistered" type="b" access="read"/><property name="ProtocolVersion" type="i" access="read"/>
<property name="RegisteredStatusNotifierItems" type="as" access="read"/></interface>
<interface name="io.github.homelabineer.Test"><method name="Hold"><arg type="b" direction="in"/></method>
<method name="Last"><arg type="s" direction="out"/></method><method name="Press"><arg type="s" direction="in"/></method>
<method name="Close"/></interface></node>"""
NOTES = "org.freedesktop.Notifications", "/org/freedesktop/Notifications"
last, shown, hold = 0, "", False


def tell(bus, signal, args):
    bus.emit_signal(None, NOTES[1], NOTES[0], signal, args)
    return False


def call(bus, sender, path, iface, method, args, reply):
    global last, shown, hold
    if iface.endswith("Test"):
        if method == "Hold":
            hold = args.unpack()[0]
        elif method == "Press":
            tell(bus, "ActionInvoked", GLib.Variant("(us)", (last, args.unpack()[0])))
        elif method == "Close":
            tell(bus, "NotificationClosed", GLib.Variant("(uu)", (last, 2)))
        return reply.return_value(GLib.Variant("(s)", (shown,)) if method == "Last" else None)
    if method != "Notify":
        print("tray icon", flush=True)
        return reply.return_value(None)
    _, replaces, _, title, text, actions, hints, _ = args.unpack()
    last = replaces or last + 1
    now = last
    picture = "no picture"
    if "image-data" in hints:
        wide, high, stride, alpha, bits, channels, data = hints["image-data"]
        picture = f"picture {wide}x{high}" if len(data) == stride * high and stride >= wide * channels else "damaged picture"
        with open("/tmp/reostation-test-picture.ppm", "wb") as f:
            f.write(b"P6 %d %d 255\n" % (wide, high) + b"".join(bytes(data[y * stride:y * stride + wide * 3]) for y in range(high)))
    shown = f"{title} | {text} | {', '.join(actions[3::2])} | {picture}"
    print(f"notification {now}{' again' if replaces else ''}: {shown}", flush=True)
    if actions[1] != "Open" and not hold and not (replaces and "image-data" in hints):  # that one only explains the tray
        GLib.timeout_add(500, lambda: tell(bus, "ActionInvoked", GLib.Variant("(us)", (now, "default"))))
    reply.return_value(GLib.Variant("(u)", (now,)))


def get(bus, sender, path, iface, name):
    return {"IsStatusNotifierHostRegistered": GLib.Variant("b", True), "ProtocolVersion": GLib.Variant("i", 0)}.get(name, GLib.Variant("as", []))


node = Gio.DBusNodeInfo.new_for_xml(XML)
places = [NOTES, ("org.kde.StatusNotifierWatcher", "/StatusNotifierWatcher"), ("io.github.homelabineer.Test", "/Test")]
for (name, path), iface in zip(places, node.interfaces):
    Gio.bus_own_name(Gio.BusType.SESSION, name, 0, lambda bus, _, p=path, i=iface: bus.register_object(p, i, call, get, None), None, None)
GLib.MainLoop().run()
