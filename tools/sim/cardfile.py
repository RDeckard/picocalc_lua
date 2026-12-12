#!/usr/bin/env python3
"""Prints one file from a FAT32 card image, as picocalc-sim-mkcard makes them.

    tools/sim/cardfile.py IMAGE /path/on/card > file

Exits with status 1 when the file is not on the card.
"""
import struct
import sys


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    with open(sys.argv[1], "rb") as f:
        img = f.read()

    # first partition of the MBR; a card without one starts with the volume itself
    base = 0
    if img[510:512] == b"\x55\xaa" and img[82:87] != b"FAT32":
        base = struct.unpack_from("<I", img, 446 + 8)[0] * 512
    bps, spc, reserved, fats = struct.unpack_from("<HBHB", img, base + 11)
    fat_size, = struct.unpack_from("<I", img, base + 36)
    root, = struct.unpack_from("<I", img, base + 44)
    fat = base + reserved * bps
    data = fat + fats * fat_size * bps
    cluster_bytes = spc * bps

    def chain(cluster):
        out = bytearray()
        while 2 <= cluster < 0x0FFFFFF8:
            start = data + (cluster - 2) * cluster_bytes
            out += img[start:start + cluster_bytes]
            cluster = struct.unpack_from("<I", img, fat + cluster * 4)[0] & 0x0FFFFFFF
        return out

    def entries(cluster):
        raw, long_name = chain(cluster), ""
        for i in range(0, len(raw), 32):
            e = raw[i:i + 32]
            if e[0] == 0:
                return
            if e[0] == 0xE5:
                long_name = ""
            elif e[11] == 0x0F:
                part = (e[1:11] + e[14:26] + e[28:32]).decode("utf-16-le", "replace")
                long_name = part.split("\x00")[0] + long_name
            else:
                stem = e[0:8].decode("latin-1").rstrip()
                ext = e[8:11].decode("latin-1").rstrip()
                short = stem + ("." + ext if ext else "")
                first = (struct.unpack_from("<H", e, 20)[0] << 16) | struct.unpack_from("<H", e, 26)[0]
                yield {long_name.lower(), short.lower()}, first, struct.unpack_from("<I", e, 28)[0]
                long_name = ""

    cluster, size = root, None
    for part in [p for p in sys.argv[2].split("/") if p]:
        for names, first, length in entries(cluster):
            if part.lower() in names:
                cluster, size = first, length
                break
        else:
            sys.exit(1)
    if size is None:
        sys.exit(1)
    sys.stdout.buffer.write(bytes(chain(cluster)[:size]))


if __name__ == "__main__":
    main()
