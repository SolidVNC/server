#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
"""A bar for icons, for desktops without one. It writes each icon to a file, and clicks it.

Usage: bar.py DIRECTORY
  DIRECTORY  Gets icon.ppm and tip.txt. If the file "click" appears there, the bar clicks the icon and removes the file.
"""
import os
import sys

from gi.repository import Gio, GLib

WATCHER = "org.kde.StatusNotifierWatcher"
ITEM = "org.kde.StatusNotifierItem"
XML = f"""<node><interface name="{WATCHER}">
  <method name="RegisterStatusNotifierItem"><arg type="s" direction="in"/></method>
  <property name="IsStatusNotifierHostRegistered" type="b" access="read"/>
</interface></node>"""


class Bar:
    """Keeps the newest icon."""

    def __init__(self, directory):
        """Offer the bar.

        directory: The directory for the files.
        """
        self.directory = directory
        self.item = None
        self.bus = Gio.bus_get_sync(Gio.BusType.SESSION)
        interface = Gio.DBusNodeInfo.new_for_xml(XML).interfaces[0]
        self.bus.register_object("/StatusNotifierWatcher", interface, self.register, lambda *_: GLib.Variant("b", True), None)
        Gio.bus_own_name_on_connection(self.bus, WATCHER, Gio.BusNameOwnerFlags.NONE, None, None)
        GLib.timeout_add(200, self.look)

    def register(self, _bus, _sender, _path, _interface, _method, parameters, invocation):
        """Keep the name of an icon."""
        self.item = parameters.unpack()[0]
        invocation.return_value(None)

    def call(self, interface, method, parameters):
        """Call a method of the icon, and get its answer."""
        return self.bus.call_sync(self.item, "/StatusNotifierItem", interface, method, parameters, None, 0, 2000).unpack()

    def look(self):
        """Read the icon, and click it if the test wants this."""
        try:
            if self.item:
                values = self.call("org.freedesktop.DBus.Properties", "GetAll", GLib.Variant("(s)", (ITEM,)))[0]
                if not values["IconPixmap"]:
                    return True  # The program did not draw the icon yet.
                self.write(max(values["IconPixmap"]), values["ToolTip"][2])
                click = os.path.join(self.directory, "click")
                if os.path.exists(click):
                    os.remove(click)
                    self.call(ITEM, "Activate", GLib.Variant("(ii)", (0, 0)))
        except GLib.Error as error:
            print(error.message, file=sys.stderr)
            self.item = None
        return True

    def write(self, picture, tip):
        """Write the files.

        picture: The width, the height, and the bytes A, R, G and B of each pixel.
        tip:     The text of the icon.
        """
        width, height, data = picture
        pixels = bytes(data)
        colors = b"".join(pixels[i + 1:i + 4] if pixels[i] > 127 else b"\xff\xff\xff" for i in range(0, len(pixels), 4))
        with open(os.path.join(self.directory, "icon.ppm"), "wb") as file:
            file.write(b"P6 %d %d 255\n" % (width, height) + colors)
        with open(os.path.join(self.directory, "tip.txt"), "w", encoding="utf-8") as file:
            file.write(tip + "\n")


Bar(sys.argv[1])
GLib.MainLoop().run()
