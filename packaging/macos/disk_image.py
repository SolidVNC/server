# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
"""The window of the disk image, for dmgbuild. build.sh gives these values:

package  The installer.
source   The directory of this file.
"""
from pathlib import Path

package = Path(defines["package"])  # noqa: F821
files = [str(package)]
filesystem = "HFS+"
format = "UDZO"

# dmgbuild also uses the file background@2x.png.
background = str(Path(defines["source"], "background.png"))  # noqa: F821
icon = str(Path(defines["source"], "solidvnc.icns"))  # noqa: F821
# The picture has 680 x 440 points. The title bar has 28.
window_rect = ((200, 200), (680, 468))
icon_size = 112
text_size = 13
icon_locations = {package.name: (340, 232)}
hide_extensions = [package.name]
