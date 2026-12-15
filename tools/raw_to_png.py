#!/usr/bin/env python3
"""Transcribe a raw framebuffer dump into a PNG, using only the standard library.

PIL is not required (and is not installed on the development host); a PNG is
just zlib-compressed scanlines with a filter byte, so it is written directly.

The dump is produced on the device by tools/fbdump and is BGRA byte order
(XRGB8888 little-endian), which is what the s3cfb driver reports.

Usage:
    tools/raw_to_png.py build/frame.raw build/frame.png [--width 480]
                        [--height 800] [--format bgra] [--stride N]
"""
import argparse
import struct
import sys
import zlib


def png_write(path, width, height, rgb_rows):
    raw = bytearray()
    for row in rgb_rows:
        raw.append(0)  # filter type 0 (None)
        raw += row

    def chunk(tag, data):
        out = struct.pack(">I", len(data)) + tag + data
        return out + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(bytes(raw), 9)))
        f.write(chunk(b"IEND", b""))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("input")
    ap.add_argument("output")
    ap.add_argument("--width", type=int, default=480)
    ap.add_argument("--height", type=int, default=800)
    ap.add_argument("--stride", type=int, default=0, help="bytes per line in the dump (0 = width*4)")
    ap.add_argument("--format", default="bgra", choices=["bgra", "rgba"])
    args = ap.parse_args()

    stride = args.stride or args.width * 4
    data = open(args.input, "rb").read()
    need = stride * args.height
    if len(data) < need:
        sys.exit("%s: short dump: %d bytes, expected at least %d" % (args.input, len(data), need))

    rows = []
    for y in range(args.height):
        base = y * stride
        line = bytearray(args.width * 3)
        for x in range(args.width):
            p = base + x * 4
            if args.format == "bgra":
                b, g, r = data[p], data[p + 1], data[p + 2]
            else:
                r, g, b = data[p], data[p + 1], data[p + 2]
            q = x * 3
            line[q] = r
            line[q + 1] = g
            line[q + 2] = b
        rows.append(line)

    png_write(args.output, args.width, args.height, rows)
    print("%s: %dx%d -> %s (%d bytes)" % (args.input, args.width, args.height, args.output, len(data)))


if __name__ == "__main__":
    main()
