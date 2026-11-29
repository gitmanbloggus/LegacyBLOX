#!/usr/bin/env python3
"""Converts a binary Roblox place (.rbxl/.rbxm starting "<roblox!") to the XML
format, which is the one LegacyBLOX opens.

    python3 rbxl_to_xml.py "My place.rbxl" "My place.rbxlx"

Needs the zstd program for files saved by current Roblox Studio. Properties of
kinds the game has no use for (attributes, physical properties, fonts...) are
left out.
"""
import os
import re
import struct
import subprocess
import sys


def lz4_block(src):
    out = bytearray()
    i = 0
    while i < len(src):
        token = src[i]
        i += 1
        length = token >> 4
        if length == 15:
            while True:
                b = src[i]
                i += 1
                length += b
                if b != 255:
                    break
        out += src[i:i + length]
        i += length
        if i >= len(src):
            break
        back = src[i] | src[i + 1] << 8
        i += 2
        match = token & 15
        if match == 15:
            while True:
                b = src[i]
                i += 1
                match += b
                if b != 255:
                    break
        if back == 0 or back > len(out):
            raise ValueError("damaged LZ4 data")
        for _ in range(match + 4):
            out.append(out[-back])
    return bytes(out)


class Reader:
    def __init__(self, data):
        self.data, self.at = data, 0

    def take(self, n):
        v = self.data[self.at:self.at + n]
        if len(v) != n:
            raise ValueError("the file ends too soon")
        self.at += n
        return v

    def u8(self):
        return self.take(1)[0]

    def u32(self):
        return struct.unpack("<I", self.take(4))[0]

    def string(self):
        return self.take(self.u32())

    def interleaved(self, n, width=4):
        """n big-endian numbers, stored first bytes together, then second..."""
        b = self.take(n * width)
        return [int.from_bytes(bytes(b[i + j * n] for j in range(width)), "big") for i in range(n)]

    def ints(self, n, width=4):
        return [(v >> 1) ^ -(v & 1) for v in self.interleaved(n, width)]

    def floats(self, n):
        # the sign bit is moved to the bottom
        return [struct.unpack(">f", ((v >> 1) | ((v & 1) << 31)).to_bytes(4, "big"))[0]
                for v in self.interleaved(n)]

    def referents(self, n):
        out, total = [], 0
        for v in self.ints(n):
            total += v
            out.append(total)
        return out


AXES = [(1, 0, 0), (0, 1, 0), (0, 0, 1), (-1, 0, 0), (0, -1, 0), (0, 0, -1)]


def cframes(r, n):
    rotations = []
    for _ in range(n):
        which = r.u8()
        if which == 0:
            rotations.append(struct.unpack("<9f", r.take(36)))
        else:   # one of the right-angle rotations: its first two columns' axes
            x = AXES[(which - 1) // 6]
            y = AXES[(which - 1) % 6]
            z = (x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2], x[0] * y[1] - x[1] * y[0])
            rotations.append((x[0], y[0], z[0], x[1], y[1], z[1], x[2], y[2], z[2]))
    px, py, pz = r.floats(n), r.floats(n), r.floats(n)
    return [(px[i], py[i], pz[i]) + tuple(rotations[i]) for i in range(n)]


def values(r, kind, n):
    """The property of n objects, or None for kinds that are left out."""
    if kind == 0x01:
        return [r.string() for _ in range(n)]
    if kind == 0x02:
        return [bool(r.u8()) for _ in range(n)]
    if kind == 0x03:
        return r.ints(n)
    if kind == 0x04:
        return r.floats(n)
    if kind == 0x05:
        return [struct.unpack("<d", r.take(8))[0] for _ in range(n)]
    if kind == 0x06:
        s, o = r.floats(n), r.ints(n)
        return list(zip(s, o))
    if kind == 0x07:
        xs, ys, xo, yo = r.floats(n), r.floats(n), r.ints(n), r.ints(n)
        return list(zip(xs, xo, ys, yo))
    if kind in (0x0B, 0x12):
        return r.interleaved(n)
    if kind in (0x0C, 0x0E):
        return list(zip(r.floats(n), r.floats(n), r.floats(n)))
    if kind == 0x0D:
        return list(zip(r.floats(n), r.floats(n)))
    if kind == 0x10:
        return cframes(r, n)
    if kind == 0x13:
        return r.referents(n)
    if kind == 0x1A:
        red, green, blue = r.take(n), r.take(n), r.take(n)
        return list(zip(red, green, blue))
    if kind == 0x1B:
        return r.ints(n, 8)
    return None


def read(path):
    data = open(path, "rb").read()
    if data[:8] != b"<roblox!":
        raise SystemExit("%s is not a binary place (it may already be XML)" % path)
    at = 32
    classes, objects = {}, {}
    while at + 16 <= len(data):
        name = data[at:at + 4]
        packed, size = struct.unpack("<II", data[at + 4:at + 12])
        at += 16
        raw = data[at:at + (packed or size)]
        at += packed or size
        if packed:
            if raw[:4] == b"\x28\xb5\x2f\xfd":
                raw = subprocess.run(["zstd", "-d", "-q"], input=raw, capture_output=True, check=True).stdout
            else:
                raw = lz4_block(raw)
        if len(raw) != size:
            raise ValueError("damaged chunk %r" % name)
        r = Reader(raw)
        if name == b"INST":
            number, class_name, _, n = r.u32(), r.string().decode(), r.u8(), r.u32()
            ids = r.referents(n)
            classes[number] = (class_name, ids)
            for i in ids:
                objects[i] = {"class": class_name, "props": [], "children": [], "parent": -1}
        elif name == b"PROP":
            number, prop, kind = r.u32(), r.string().decode(), r.u8()
            ids = classes[number][1]
            v = values(r, kind, len(ids))
            if v is not None:
                for i, value in zip(ids, v):
                    objects[i]["props"].append((prop, kind, value))
        elif name == b"PRNT":
            r.u8()
            n = r.u32()
            children, parents = r.referents(n), r.referents(n)
            for child, parent in zip(children, parents):
                objects[child]["parent"] = parent
                if parent >= 0:
                    objects[parent]["children"].append(child)
        elif name == b"END\x00":
            break
    return objects


def brick_colours():
    """The game's BrickColor table, read from its source."""
    source = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "CoreEngine", "color.h")).read()
    found = re.findall(r"case\s*\(?(\d+)\)?\s*:\s*color_r\s*=\s*(\d+);\s*color_g\s*=\s*(\d+);\s*color_b\s*=\s*(\d+);",
                       source)
    return [(int(n), (int(r), int(g), int(b))) for n, r, g, b in found]


def text(s):
    if isinstance(s, bytes):
        s = s.decode("utf-8", "replace")
    s = re.sub("[^\t\n\r\x20-퟿-�\U00010000-\U0010ffff]", "", s)
    return s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;").replace('"', "&quot;")


def number(v):
    return "%.9g" % v


def tags(names, v):
    return "".join("<%s>%s</%s>" % (n, number(x), n) for n, x in zip(names, v))


CONTENT = {"Texture", "TextureId", "TextureID", "MeshId", "SoundId", "Image", "SkyboxBk", "SkyboxDn", "SkyboxFt",
           "SkyboxLf", "SkyboxRt", "SkyboxUp", "LinkedSource", "Graphic"}
LEFT_OUT = {"AttributesSerialize", "Tags", "Capabilities", "SerializedOverrides", "MaterialVariantSerialized",
            "ModelMeshData"}
RENAMED = {"Health_XML": "Health"}


def element(prop, kind, v, palette):
    prop = RENAMED.get(prop, prop)
    if prop in LEFT_OUT:
        return None
    if kind == 0x01:
        if prop == "Source":
            tag, body = "ProtectedString", text(v)
        elif prop in CONTENT:
            tag, body = "Content", "<url>%s</url>" % text(v) if v else "<null></null>"
        else:
            if b"\0" in v:
                return None
            tag, body = "string", text(v)
    elif kind == 0x02:
        tag, body = "bool", "true" if v else "false"
    elif kind == 0x03:
        tag, body = "int", str(v)
    elif kind in (0x04, 0x05):
        tag, body = "float" if kind == 0x04 else "double", number(v)
    elif kind == 0x07:
        tag, body = "UDim2", tags(("XS", "XO", "YS", "YO"), v)
    elif kind == 0x0B:
        tag, body = "int", str(v)
    elif kind == 0x0C:
        tag, body = "Color3", tags(("R", "G", "B"), v)
    elif kind == 0x0D:
        tag, body = "Vector2", tags(("X", "Y"), v)
    elif kind == 0x0E:
        tag, body = "Vector3", tags(("X", "Y", "Z"), v)
    elif kind == 0x10:
        tag, body = "CoordinateFrame", tags(
            ("X", "Y", "Z", "R00", "R01", "R02", "R10", "R11", "R12", "R20", "R21", "R22"), v)
    elif kind == 0x12:
        tag, body = "token", str(v)
    elif kind == 0x13:
        tag, body = "Ref", "RBX%d" % v if v >= 0 else "null"
    elif kind == 0x1A:      # current files colour parts directly: the nearest BrickColor
        best = min(palette, key=lambda c: sum((a - b) ** 2 for a, b in zip(c[1], v)))
        return '<int name="BrickColor">%d</int>' % best[0]
    elif kind == 0x1B:
        tag, body = "int64", str(v)
    else:
        return None
    return '<%s name="%s">%s</%s>' % (tag, text(prop), body, tag)


def write(objects, path):
    palette = brick_colours()
    out = ['<roblox version="4">\n']
    stack = [(i, False) for i in sorted((i for i, o in objects.items() if o["parent"] < 0), reverse=True)]
    while stack:
        i, closing = stack.pop()
        if closing:
            out.append("</Item>\n")
            continue
        o = objects[i]
        out.append('<Item class="%s" referent="RBX%d">\n<Properties>\n' % (text(o["class"]), i))
        for prop, kind, v in o["props"]:
            line = element(prop, kind, v, palette)
            if line:
                out.append(line + "\n")
        out.append("</Properties>\n")
        stack.append((i, True))
        stack.extend((c, False) for c in reversed(o["children"]))
    out.append("</roblox>\n")
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("".join(out))


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    if os.path.exists(sys.argv[2]):
        raise SystemExit("%s already exists" % sys.argv[2])
    found = read(sys.argv[1])
    write(found, sys.argv[2])
    print("%d objects written to %s" % (len(found), sys.argv[2]))
