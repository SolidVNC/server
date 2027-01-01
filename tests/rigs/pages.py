# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Write a PDF file with three pages. Each page has its number as a large text.
#
# Usage: pages.py FILE
import sys

pages = [f"BT /F1 90 Tf 60 400 Td (Page {number}) Tj ET".encode() for number in (1, 2, 3)]
objects = [b"<< /Type /Catalog /Pages 2 0 R >>",
           b"<< /Type /Pages /Count 3 /Kids [4 0 R 6 0 R 8 0 R] /MediaBox [0 0 595 842] >>",
           b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>"]
for number, text in enumerate(pages):
    objects.append(b"<< /Type /Page /Parent 2 0 R /Resources << /Font << /F1 3 0 R >> >> /Contents %d 0 R >>" % (5 + 2 * number))
    objects.append(b"<< /Length %d >> stream\n%s\nendstream" % (len(text), text))
data = b"%PDF-1.4\n"
places = []
for number, item in enumerate(objects, 1):
    places.append(len(data))
    data += b"%d 0 obj\n%s\nendobj\n" % (number, item)
start = len(data)
data += b"xref\n0 %d\n0000000000 65535 f \n" % (len(objects) + 1)
data += b"".join(b"%010d 00000 n \n" % place for place in places)
data += b"trailer << /Size %d /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n" % (len(objects) + 1, start)
open(sys.argv[1], "wb").write(data)
