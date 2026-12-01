#!/usr/bin/env python3
# Side-by-side PNG composer. No PIL — only struct + zlib (both Python stdlib).
# Reads two RGB PNGs of identical dimensions and emits one wide PNG (left|sep|right).
import struct, zlib, sys, os
SEP = 8
def read_png(path):
    with open(path, "rb") as f: data = f.read()
    assert data[:8] == b"\x89PNG\r\n\x1a\n", path
    i = 8
    chunks = {}
    w = h = bit = colortype = None
    idat = b""
    while i < len(data):
        n = struct.unpack(">I", data[i:i+4])[0]
        t = data[i+4:i+8].decode()
        body = data[i+8:i+8+n]
        if t == "IHDR":
            w, h, bit, colortype = struct.unpack(">IIBB", body[:10])
        elif t == "IDAT":
            idat += body
        elif t == "IEND":
            break
        i += 8 + n + 4
    assert colortype == 2 and bit == 8, (path, colortype, bit)
    raw = zlib.decompress(idat)
    # Undo filter type 0 only (we wrote 0): strip leading byte per row.
    stride = w * 3
    rows = []
    for y in range(h):
        off = y * (1 + stride)
        rows.append(raw[off+1:off+1+stride])
    return w, h, b"".join(rows)
def write_png(path, w, h, rgb):
    def chunk(t, body):
        b = t + body
        return struct.pack(">I", len(body)) + b + struct.pack(">I", zlib.crc32(b) & 0xffffffff)
    raw = b"".join(b"\x00" + rgb[y*w*3:(y+1)*w*3] for y in range(h))
    idat = zlib.compress(raw, 6)
    out = b"\x89PNG\r\n\x1a\n"
    out += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    out += chunk(b"IDAT", idat)
    out += chunk(b"IEND", b"")
    with open(path, "wb") as f: f.write(out)
def main():
    # args: before_png after_png out_png
    if len(sys.argv) != 4:
        sys.exit(f"usage: {sys.argv[0]} before.png after.png out.png")
    wB, hB, b = read_png(sys.argv[1])
    wA, hA, a = read_png(sys.argv[2])
    assert (wA, hA) == (wB, hB)
    W2 = wA + SEP + wB
    sep = bytes([0x1a, 0x1e, 0x23]) * SEP
    rows = []
    for y in range(hA):
        rows.append(b[y*wB*3:(y+1)*wB*3] + sep + a[y*wA*3:(y+1)*wA*3])
    write_png(sys.argv[3], W2, hA, b"".join(rows))
    print(sys.argv[3])
if __name__ == "__main__":
    main()
