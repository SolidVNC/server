"""TEMPORARY: write pictures to the log. Usage: show.py FILE..."""
import base64, struct, sys, zlib
for path in sys.argv[1:]:
    data = open(path, "rb").read()
    head = data.split(b"\n", 3)
    w, h = map(int, head[1].split()); px = head[3]
    s = max(1, w // 480); rows = b""
    for y in range(0, h - s + 1, s):
        row = b"".join(px[(y * w + x) * 3:(y * w + x) * 3 + 3] for x in range(0, (w // s) * s, s))
        rows += b"\0" + row
    c = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    png = b"\x89PNG\r\n\x1a\n" + c(b"IHDR", struct.pack(">IIBBBBB", w // s, len(rows) // ((w // s) * 3 + 1), 8, 2, 0, 0, 0)) + c(b"IDAT", zlib.compress(rows, 9)) + c(b"IEND", b"")
    b = base64.b64encode(png).decode()
    print("PICTURE", path.replace("\\", "/").split("/")[-1])
    for i in range(0, len(b), 4000): print("P64", b[i:i + 4000])
    print("ENDPIC")
