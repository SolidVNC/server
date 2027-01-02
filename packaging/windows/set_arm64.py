#!/usr/bin/python3
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
"""Change an installer for x64 into an installer for ARM processors.

The two have the same contents, but wixl does not know ARM. Windows accepts
the name of this processor only with version 5 of Windows Installer.

Usage: set_arm64.py INSTALLER.msi
"""
import sys

import gi

gi.require_version("Libmsi", "1.0")
from gi.repository import Libmsi  # noqa: E402

database = Libmsi.Database.new(sys.argv[1], Libmsi.DbFlags.TRANSACT, None)
summary = Libmsi.SummaryInfo.new(database, 2)
summary.set_string(Libmsi.Property.TEMPLATE, "Arm64;1033")
summary.set_int(Libmsi.Property.VERSION, 500)
summary.persist()
database.commit()
