#!/usr/bin/env python3
"""AmiCrab application icon kit: build, validate and inspect AmiCrab.info.

Pure Python 3 standard library. The icon is generated only from
assets/icon/amicrab_icon_art.py (pixels and colours) and
assets/icon/amicrab_icon_meta.py (DiskObject metadata); no existing .info
file or bitmap is read. The output is byte-reproducible; its SHA-256 is
pinned in assets/icon/AmiCrab.info.sha256. Since 0.9.22 AmiCrab.info is the
WBTOOL icon of the AmiCrab program (no default tool); the art is the
unchanged OpenClaw icon art.

Usage (from the project directory):
  python3 -I scripts/iconkit.py build OUTDIR [--previews]
      OUTDIR/AmiCrab.info           planar 3-plane image + ColorIcon (OS 3.5+)
      OUTDIR/amicrab_icon_data.h   planar data for tools/make_icon_amiga.c
      OUTDIR/icon-preview/*.png     with --previews, rendered from the .info
  python3 -I scripts/iconkit.py check FILE.info
      FILE.info must match the pinned SHA-256 and decode to the art source
  python3 -I scripts/iconkit.py validate FILE.info [--expect]
      strict structural parse; with --expect the decoded pixels and the
      metadata must equal the sources
  python3 -I scripts/iconkit.py dump FILE.info
"""
import hashlib
import os
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
ICON_DIR = os.path.join(ROOT, "assets", "icon")
PINNED_SHA256_FILE = os.path.join(ICON_DIR, "AmiCrab.info.sha256")
sys.dont_write_bytecode = True  # keep the source tree free of __pycache__
sys.path.insert(0, ICON_DIR)

WB_DISKMAGIC = 0xE310
WB_DISKVERSION = 1
WBTOOL = 3
WBPROJECT = 4
GFLG_GADGHIGHBITS = 0x0003
GFLG_GADGHIMAGE = 0x0002
GFLG_GADGIMAGE = 0x0004


class IconError(Exception):
    pass


# --------------------------------------------------------------------------
# Classic DiskObject parsing
# --------------------------------------------------------------------------

def _u16(d, o):
    return struct.unpack_from(">H", d, o)[0]


def _u32(d, o):
    return struct.unpack_from(">I", d, o)[0]


def _need(d, o, n, what):
    if o + n > len(d):
        raise IconError(f"truncated {what} at offset {o} (+{n} > {len(d)})")


def parse_image(d, o, what):
    _need(d, o, 20, what + " header")
    left, top, w, h, depth = struct.unpack_from(">hhhhh", d, o)
    data_ptr = _u32(d, o + 10)
    pick, onoff = d[o + 14], d[o + 15]
    next_ptr = _u32(d, o + 16)
    if not (1 <= w <= 1024 and 1 <= h <= 1024 and 1 <= depth <= 8):
        raise IconError(f"{what}: implausible geometry {w}x{h}x{depth}")
    nplanes = depth  # icon.library stores `Depth` planes when ImageData != 0
    plane_bytes = ((w + 15) // 16) * 2 * h
    size = nplanes * plane_bytes if data_ptr else 0
    _need(d, o + 20, size, what + " planes")
    return {
        "offset": o, "left": left, "top": top, "width": w, "height": h,
        "depth": depth, "data_ptr": data_ptr, "planepick": pick,
        "planeonoff": onoff, "next_ptr": next_ptr,
        "planes": d[o + 20:o + 20 + size], "end": o + 20 + size,
    }


def planar_pixels(img):
    w, h, depth = img["width"], img["height"], img["depth"]
    rowb = ((w + 15) // 16) * 2
    pb = rowb * h
    out = []
    for y in range(h):
        row = []
        for x in range(w):
            v = 0
            for p in range(depth):
                byte = img["planes"][p * pb + y * rowb + (x >> 3)]
                if byte & (0x80 >> (x & 7)):
                    v |= 1 << p
            row.append(v)
        out.append(row)
    return out


def read_string(d, o, what):
    _need(d, o, 4, what + " length")
    n = _u32(d, o)
    if n == 0 or n > 4096:
        raise IconError(f"{what}: implausible length {n}")
    _need(d, o + 4, n, what)
    s = d[o + 4:o + 4 + n]
    if s[-1] != 0:
        raise IconError(f"{what}: not NUL-terminated")
    return s[:-1], o + 4 + n


def parse_info(d):
    _need(d, 0, 78, "DiskObject")
    magic, version = _u16(d, 0), _u16(d, 2)
    if magic != WB_DISKMAGIC or version != WB_DISKVERSION:
        raise IconError(f"bad magic/version {magic:#x}/{version}")
    g = {
        "next": _u32(d, 4), "left": struct.unpack_from(">h", d, 8)[0],
        "top": struct.unpack_from(">h", d, 10)[0], "width": _u16(d, 12),
        "height": _u16(d, 14), "flags": _u16(d, 16), "activation": _u16(d, 18),
        "type": _u16(d, 20), "render": _u32(d, 22), "select": _u32(d, 26),
        "text": _u32(d, 30), "mutex": _u32(d, 34), "special": _u32(d, 38),
        "id": _u16(d, 42), "userdata": _u32(d, 44),
    }
    o = {
        "type": d[48], "pad": d[49], "defaulttool": _u32(d, 50),
        "tooltypes": _u32(d, 54), "x": _u32(d, 58), "y": _u32(d, 62),
        "drawerdata": _u32(d, 66), "toolwindow": _u32(d, 70),
        "stack": _u32(d, 74),
    }
    res = {"gadget": g, "obj": o, "header": d[:78]}
    p = 78
    if o["drawerdata"]:
        _need(d, p, 56, "DrawerData")
        res["drawerdata_raw"] = d[p:p + 56]
        p += 56
    if not g["render"]:
        raise IconError("no GadgetRender image")
    res["render"] = parse_image(d, p, "render image")
    p = res["render"]["end"]
    res["select"] = None
    if g["select"]:
        res["select"] = parse_image(d, p, "select image")
        p = res["select"]["end"]
    meta_start = p
    res["defaulttool_str"] = None
    if o["defaulttool"]:
        res["defaulttool_str"], p = read_string(d, p, "DefaultTool")
    res["tooltypes_list"] = None
    if o["tooltypes"]:
        _need(d, p, 4, "ToolTypes count")
        cnt = _u32(d, p)
        if cnt % 4 or cnt < 4 or cnt > 4 * 512:
            raise IconError(f"bad ToolTypes count field {cnt}")
        p += 4
        tts = []
        for i in range(cnt // 4 - 1):
            s, p = read_string(d, p, f"ToolType {i}")
            tts.append(s)
        res["tooltypes_list"] = tts
    res["toolwindow_str"] = None
    if o["toolwindow"]:
        res["toolwindow_str"], p = read_string(d, p, "ToolWindow")
    if o["drawerdata"] and (g["userdata"] & 0xFF) >= 1:
        _need(d, p, 6, "DrawerData2")
        res["drawerdata2_raw"] = d[p:p + 6]
        p += 6
    res["meta_raw"] = d[meta_start:p]
    rest = d[p:]
    res["coloricon"] = None
    if rest:
        if rest[:4] == b"FORM" and rest[8:12] == b"ICON":
            res["coloricon"] = parse_coloricon(rest)
            if res["coloricon"]["form_end"] != len(rest):
                raise IconError("unexpected bytes after FORM ICON")
        else:
            raise IconError(f"{len(rest)} unknown trailing bytes at {p}")
    res["classic_end"] = p
    return res


# --------------------------------------------------------------------------
# ColorIcon (OS3.5+ IFF FORM ICON)
# --------------------------------------------------------------------------

class BitReader:
    def __init__(self, data):
        self.d, self.pos = data, 0

    def get(self, n):
        v = 0
        for _ in range(n):
            byte = self.pos >> 3
            if byte >= len(self.d):
                raise IconError("RLE stream overrun")
            bit = (self.d[byte] >> (7 - (self.pos & 7))) & 1
            v = (v << 1) | bit
            self.pos += 1
        return v


class BitWriter:
    def __init__(self):
        self.bits = []

    def put(self, v, n):
        for i in range(n - 1, -1, -1):
            self.bits.append((v >> i) & 1)

    def bytes(self):
        b = self.bits + [0] * (-len(self.bits) % 8)
        return bytes(int("".join(map(str, b[i:i + 8])), 2) for i in range(0, len(b), 8))


def rle_decode(data, count, depth):
    br = BitReader(data)
    out = []
    while len(out) < count:
        n = br.get(8)
        if n < 128:
            for _ in range(n + 1):
                out.append(br.get(depth))
        elif n > 128:
            v = br.get(depth)
            out.extend([v] * (257 - n))
    if len(out) != count:
        raise IconError(f"RLE produced {len(out)} values, expected {count}")
    return out


def rle_encode(values, depth):
    bw = BitWriter()
    i, n = 0, len(values)
    while i < n:
        run = 1
        while i + run < n and run < 128 and values[i + run] == values[i]:
            run += 1
        if run >= 3:
            bw.put(257 - run, 8)
            bw.put(values[i], depth)
            i += run
            continue
        j = i
        lit = []
        while j < n and len(lit) < 128:
            r = 1
            while j + r < n and r < 3 and values[j + r] == values[j]:
                r += 1
            if r >= 3:
                break
            lit.append(values[j])
            j += 1
        bw.put(len(lit) - 1, 8)
        for v in lit:
            bw.put(v, depth)
        i = j
    return bw.bytes()


def parse_coloricon(d):
    form_len = _u32(d, 4)
    end = 8 + form_len
    if end > len(d):
        raise IconError("FORM ICON truncated")
    p = 12
    face, images = None, []
    while p < end:
        _need(d, p, 8, "IFF chunk header")
        cid, ln = d[p:p + 4], _u32(d, p + 4)
        body = d[p + 8:p + 8 + ln]
        if len(body) != ln:
            raise IconError(f"chunk {cid!r} truncated")
        if cid == b"FACE":
            if ln < 6:
                raise IconError("short FACE")
            face = {"width": body[0] + 1, "height": body[1] + 1,
                    "flags": body[2], "aspect": body[3],
                    "maxpal": _u16(body, 4) + 1}
        elif cid == b"IMAG":
            if face is None:
                raise IconError("IMAG before FACE")
            images.append(decode_imag(body, face, images[0]["palette"] if images else None))
        p += 8 + ln + (ln & 1)
    if face is None or not images:
        raise IconError("FORM ICON without FACE/IMAG")
    return {"face": face, "images": images, "form_end": end}


def decode_imag(b, face, prev_palette):
    if len(b) < 10:
        raise IconError("short IMAG")
    transp, ncol, flags, ifmt, pfmt, depth = b[0], b[1] + 1, b[2], b[3], b[4], b[5]
    isize, psize = _u16(b, 6) + 1, _u16(b, 8) + 1
    if not 1 <= depth <= 8:
        raise IconError(f"IMAG depth {depth}")
    count = face["width"] * face["height"]
    raw = b[10:10 + isize]
    if len(raw) != isize:
        raise IconError("IMAG image data truncated")
    if ifmt == 1:
        pix = rle_decode(raw, count, depth)
    elif ifmt == 0:
        if isize < count:
            raise IconError("uncompressed IMAG too short")
        pix = list(raw[:count])
    else:
        raise IconError(f"IMAG image format {ifmt}")
    palette = prev_palette
    if flags & 2:
        praw = b[10 + isize:10 + isize + psize]
        if len(praw) != psize:
            raise IconError("IMAG palette truncated")
        pal = rle_decode(praw, ncol * 3, 8) if pfmt == 1 else list(praw[:ncol * 3])
        if len(pal) < ncol * 3:
            raise IconError("palette too short")
        palette = [tuple(pal[i * 3:i * 3 + 3]) for i in range(ncol)]
    if palette is None:
        raise IconError("IMAG without palette")
    if max(pix) >= len(palette):
        raise IconError("pixel index beyond palette")
    return {"transparent": transp if flags & 1 else None, "ncolours": ncol,
            "flags": flags, "depth": depth, "pixels": pix, "palette": palette}


def build_coloricon(normal_idx, selected_idx, palette_rgb, w, h):
    ncol = len(palette_rgb)
    depth = max(1, (ncol - 1).bit_length())
    pal = b"".join(bytes(c) for c in palette_rgb)
    face = bytes([w - 1, h - 1, 0, 0]) + struct.pack(">H", len(pal) - 1)

    def imag(pix):
        data = rle_encode(pix, depth)
        hdr = bytes([0, ncol - 1, 3, 1, 0, depth]) + struct.pack(">HH", len(data) - 1, len(pal) - 1)
        return hdr + data + pal

    def chunk(cid, body):
        return cid + struct.pack(">I", len(body)) + body + (b"\0" if len(body) & 1 else b"")

    body = b"ICON" + chunk(b"FACE", face) + chunk(b"IMAG", imag(normal_idx)) + chunk(b"IMAG", imag(selected_idx))
    return b"FORM" + struct.pack(">I", len(body)) + body


# --------------------------------------------------------------------------
# Sources
# --------------------------------------------------------------------------

def art():
    import amicrab_icon_art as a
    for name in ("NORMAL", "SELECTED"):
        rows = getattr(a, name)
        if len(rows) != a.HEIGHT or any(len(r) != a.WIDTH for r in rows):
            raise IconError(f"art {name} is not {a.WIDTH}x{a.HEIGHT}")
        bad = set("".join(rows)) - set(a.PLANAR_PEN)
        if bad:
            raise IconError(f"art {name} uses undefined colours {bad}")
    if set(a.COLORICON_ORDER[1:]) != set(a.RGB) or a.COLORICON_ORDER[0] != ".":
        raise IconError("COLORICON_ORDER must be '.' followed by every RGB key")
    return a


def meta():
    import amicrab_icon_meta as m
    for t in m.TOOLTYPES:
        if not t or "\0" in t or not t.isascii():
            raise IconError(f"bad ToolType {t!r}")
        if t.upper().startswith(("GATEWAY=", "GATEWAY_ID=")):
            raise IconError("the shipped icon must not carry a Gateway address")
    return m


def icon_file_name(m=None):
    return (m or meta()).ICON_NAME + ".info"


# --------------------------------------------------------------------------
# Building
# --------------------------------------------------------------------------

def planar_data(rows, pen, depth):
    w, h = len(rows[0]), len(rows)
    rowb = ((w + 15) // 16) * 2
    out = bytearray(rowb * h * depth)
    for p in range(depth):
        for y in range(h):
            for x in range(w):
                if pen[rows[y][x]] & (1 << p):
                    out[(p * h + y) * rowb + (x >> 3)] |= 0x80 >> (x & 7)
    return bytes(out)


def image_struct(w, h, depth, m):
    # LeftEdge, TopEdge, Width, Height, Depth, ImageData, PlanePick, PlaneOnOff, NextImage
    return struct.pack(">hhhhhIBBI", 0, 0, w, h, depth, m.IMAGE_DATA_MARKER, (1 << depth) - 1, 0, 0)


def _str(s):
    return struct.pack(">I", len(s) + 1) + s + b"\0"


def diskobject_header(a, m):
    """The 78-byte DiskObject (with its embedded Gadget), from the spec."""
    flags = GFLG_GADGHIMAGE | GFLG_GADGIMAGE
    gadget = struct.pack(
        ">IhhHHHHHIIIIIHI",
        0,                      # NextGadget
        0, 0,                   # LeftEdge, TopEdge
        a.WIDTH, a.HEIGHT,      # Width, Height
        flags,                  # Flags: two-image highlight
        m.GADGET_ACTIVATION,
        m.GADGET_TYPE,
        m.IMAGE_DATA_MARKER,    # GadgetRender (follows)
        m.IMAGE_DATA_MARKER,    # SelectRender (follows)
        0, 0, 0,                # GadgetText, MutualExclude, SpecialInfo
        0,                      # GadgetID
        m.GADGET_USERDATA,
    )
    obj = struct.pack(
        ">BBIIIIIII",
        m.DO_TYPE, 0,
        0 if m.DEFAULT_TOOL is None else 1,
        m.TOOLTYPES_MARKER if m.TOOLTYPES else 0,
        m.NO_ICON_POSITION, m.NO_ICON_POSITION,
        0,                      # DrawerData: none (tool icon)
        0 if m.TOOL_WINDOW is None else 1,
        m.DO_STACK,
    )
    hdr = struct.pack(">HH", WB_DISKMAGIC, WB_DISKVERSION) + gadget + obj
    if len(hdr) != 78:
        raise IconError(f"DiskObject header is {len(hdr)} bytes, expected 78")
    return hdr


def metadata_section(m):
    out = b""
    if m.DEFAULT_TOOL is not None:
        out += _str(m.DEFAULT_TOOL.encode("ascii"))
    if m.TOOLTYPES:
        tts = [t.encode("ascii") for t in m.TOOLTYPES]
        out += struct.pack(">I", 4 * (len(tts) + 1)) + b"".join(_str(t) for t in tts)
    if m.TOOL_WINDOW is not None:
        out += _str(m.TOOL_WINDOW.encode("ascii"))
    return out


def build_info(a=None, m=None):
    a = a or art()
    m = m or meta()
    w, h, dep = a.WIDTH, a.HEIGHT, a.PLANAR_DEPTH
    render = image_struct(w, h, dep, m) + planar_data(a.NORMAL, a.PLANAR_PEN, dep)
    select = image_struct(w, h, dep, m) + planar_data(a.SELECTED, a.PLANAR_PEN, dep)
    order = a.COLORICON_ORDER
    idx = {ch: i for i, ch in enumerate(order)}
    pal = [(0, 0, 0)] + [a.RGB[ch] for ch in order[1:]]
    ci = build_coloricon([idx[c] for row in a.NORMAL for c in row],
                         [idx[c] for row in a.SELECTED for c in row], pal, w, h)
    return diskobject_header(a, m) + render + select + metadata_section(m) + ci


def pinned_sha256():
    name = icon_file_name()
    with open(PINNED_SHA256_FILE) as f:
        fields = f.read().split()
    if len(fields) != 2 or fields[1] != name or len(fields[0]) != 64:
        raise IconError("malformed " + PINNED_SHA256_FILE)
    return fields[0]


# --------------------------------------------------------------------------
# Validation and previews
# --------------------------------------------------------------------------

def validate(path, expect=False):
    with open(path, "rb") as f:
        d = f.read()
    info = parse_info(d)
    g, o = info["gadget"], info["obj"]
    errs = []
    if o["type"] != WBTOOL:
        errs.append(f"do_Type {o['type']} != WBTOOL")
    if not info["select"]:
        errs.append("no SelectRender (not two-state)")
    if (g["flags"] & GFLG_GADGHIGHBITS) != GFLG_GADGHIMAGE or not g["flags"] & GFLG_GADGIMAGE:
        errs.append(f"gadget flags {g['flags']:#06x} lack GADGIMAGE|GADGHIMAGE")
    for k in ("render", "select"):
        im = info[k]
        if im and (im["width"], im["height"]) != (g["width"], g["height"]):
            errs.append(f"{k} {im['width']}x{im['height']} != gadget {g['width']}x{g['height']}")
        if im and im["planepick"] != (1 << im["depth"]) - 1:
            errs.append(f"{k} PlanePick {im['planepick']:#x} unexpected")
    if expect:
        a, m = art(), meta()
        for k, rows in (("render", a.NORMAL), ("select", a.SELECTED)):
            want = [[a.PLANAR_PEN[c] for c in row] for row in rows]
            if planar_pixels(info[k]) != want:
                errs.append(f"{k} planar pixels differ from art")
        if info["tooltypes_list"] != [t.encode("ascii") for t in m.TOOLTYPES]:
            errs.append("ToolTypes differ from amicrab_icon_meta.py")
        if o["stack"] != m.DO_STACK:
            errs.append(f"stack {o['stack']} != {m.DO_STACK}")
        if (o["x"], o["y"]) != (m.NO_ICON_POSITION, m.NO_ICON_POSITION):
            errs.append("icon has a fixed position")
        if info["defaulttool_str"] is not None or info["toolwindow_str"] is not None:
            errs.append("unexpected default tool / tool window")
        ci = info["coloricon"]
        if not ci:
            errs.append("ColorIcon missing")
        else:
            if (ci["face"]["width"], ci["face"]["height"]) != (a.WIDTH, a.HEIGHT):
                errs.append("ColorIcon FACE size mismatch")
            if len(ci["images"]) != 2:
                errs.append("ColorIcon needs 2 images")
            for im, rows in zip(ci["images"], (a.NORMAL, a.SELECTED)):
                for i, ch in enumerate(c for row in rows for c in row):
                    v = im["pixels"][i]
                    if ch == ".":
                        if v != im["transparent"]:
                            errs.append("ColorIcon transparency mismatch")
                            break
                    elif im["palette"][v] != a.RGB[ch]:
                        errs.append(f"ColorIcon colour mismatch at {i}")
                        break
    return info, errs


def write_png(path, rgb_rows):
    h, w = len(rgb_rows), len(rgb_rows[0])
    raw = b"".join(b"\0" + b"".join(bytes(p) for p in row) for row in rgb_rows)

    def chunk(t, b):
        return struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b) & 0xFFFFFFFF)

    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


def render_from_info(info, mode, a):
    """Decode images *from the parsed .info* into RGB rows for preview."""
    out = []
    if mode == "coloricon":
        ci = info["coloricon"]
        bg = a.PLANAR_PREVIEW_RGB[0]
        for im in ci["images"]:
            w = ci["face"]["width"]
            px = im["pixels"]
            out.append([[bg if px[y * w + x] == im["transparent"] else im["palette"][px[y * w + x]]
                         for x in range(w)] for y in range(ci["face"]["height"])])
    else:
        pal = a.PLANAR_PREVIEW_RGB if mode == "planar8" else a.FOUR_COLOUR_PREVIEW_RGB
        mask = 7 if mode == "planar8" else 3
        for k in ("render", "select"):
            pp = planar_pixels(info[k])
            out.append([[pal[v & mask] for v in row] for row in pp])
    return out


def scale(img, f):
    return [[p for p in row for _ in range(f)] for row in img for _ in range(f)]


def sheet(info, a):
    """Rows: ColorIcon exact, planar 8-pen MagicWB, planar 4-colour OS3.1.
    Columns per row: normal 1x, selected 1x, normal 4x, selected 4x."""
    pad, bg = 8, (0x60, 0x60, 0x60)
    rows_img = []
    for mode in ("coloricon", "planar8", "planar4"):
        n, s = render_from_info(info, mode, a)
        rows_img.append([n, s, scale(n, 4), scale(s, 4)])
    width = pad + sum(len(c[0]) + pad for c in rows_img[0])
    canvas = []
    for r in rows_img:
        hgt = max(len(c) for c in r)
        band = [[bg] * width for _ in range(hgt + pad)]
        x = pad
        for c in r:
            for y, row in enumerate(c):
                band[pad + y][x:x + len(row)] = row
            x += len(c[0]) + pad
        canvas += band
    canvas += [[bg] * width for _ in range(pad)]
    return canvas


# --------------------------------------------------------------------------
# C header for tools/make_icon_amiga.c (native proof icons)
# --------------------------------------------------------------------------

def c_header(a):
    def emit(name, data):
        words = [struct.unpack_from(">H", data, i)[0] for i in range(0, len(data), 2)]
        lines = [", ".join(f"0x{v:04x}U" for v in words[i:i + 8]) for i in range(0, len(words), 8)]
        return f"static UWORD {name}[{len(words)}] = {{\n    " + ",\n    ".join(lines) + "\n};\n"
    dep = a.PLANAR_DEPTH
    return ("#ifndef OPENCLAW_ICON_DATA_H\n#define OPENCLAW_ICON_DATA_H\n\n"
            "/* Generated from assets/icon/amicrab_icon_art.py by scripts/iconkit.py. Do not edit. */\n"
            f"#define OPENCLAW_ICON_WIDTH {a.WIDTH}\n#define OPENCLAW_ICON_HEIGHT {a.HEIGHT}\n"
            f"#define OPENCLAW_ICON_DEPTH {dep}\n#define OPENCLAW_ICON_PLANEPICK {(1 << dep) - 1}\n\n"
            + emit("openclaw_icon_normal", planar_data(a.NORMAL, a.PLANAR_PEN, dep)) + "\n"
            + emit("openclaw_icon_selected", planar_data(a.SELECTED, a.PLANAR_PEN, dep))
            + "\n#endif\n")


# --------------------------------------------------------------------------
# CLI
# --------------------------------------------------------------------------

def dump(info):
    g, o = info["gadget"], info["obj"]
    print(f"gadget {g['width']}x{g['height']} flags={g['flags']:#06x} userdata={g['userdata']:#x}")
    print(f"type={o['type']} stack={o['stack']} x={o['x']:#x} y={o['y']:#x}")
    for k in ("render", "select"):
        im = info[k]
        if im:
            print(f"{k}: {im['width']}x{im['height']}x{im['depth']} pick={im['planepick']:#x}")
    print("defaulttool:", info["defaulttool_str"])
    print("tooltypes:", info["tooltypes_list"])
    print("toolwindow:", info["toolwindow_str"])
    ci = info["coloricon"]
    if ci:
        print(f"coloricon: FACE {ci['face']} images="
              + ", ".join(f"{im['depth']}bit/{im['ncolours']}col flags={im['flags']}" for im in ci["images"]))


def write_file(path, data):
    tmp = path + ".tmp"
    with open(tmp, "wb") as f:
        f.write(data)
    os.replace(tmp, path)


def main(argv):
    if not argv:
        print(__doc__)
        return 2
    cmd, args = argv[0], argv[1:]
    flags = {x for x in args if x.startswith("--")}
    args = [x for x in args if not x.startswith("--")]
    if cmd == "build" and len(args) == 1:
        outdir = args[0]
        os.makedirs(outdir, exist_ok=True)
        a = art()
        data = build_info(a)
        info_path = os.path.join(outdir, icon_file_name())
        write_file(info_path, data)
        write_file(os.path.join(outdir, "amicrab_icon_data.h"), c_header(a).encode("ascii"))
        info, errs = validate(info_path, expect=True)
        if errs:
            raise IconError("; ".join(errs))
        if "--previews" in flags:
            prev = os.path.join(outdir, "icon-preview")
            os.makedirs(prev, exist_ok=True)
            write_png(os.path.join(prev, "openclaw-icon-sheet.png"), sheet(info, a))
            n, s = render_from_info(info, "coloricon", a)
            write_png(os.path.join(prev, "openclaw-icon-normal-8x.png"), scale(n, 8))
            write_png(os.path.join(prev, "openclaw-icon-selected-8x.png"), scale(s, 8))
        print(f"ICON_BUILT {icon_file_name()} {len(data)} bytes sha256={hashlib.sha256(data).hexdigest()}")
        return 0
    if cmd == "check" and len(args) == 1:
        with open(args[0], "rb") as f:
            got = hashlib.sha256(f.read()).hexdigest()
        want = pinned_sha256()
        _, errs = validate(args[0], expect=True)
        if got != want:
            errs.append(f"sha256 {got} != pinned {want}")
        if errs:
            print("FAIL:", "; ".join(errs))
            return 1
        print(f"ICON_CHECK_OK sha256={got}")
        return 0
    if cmd in ("validate", "dump") and len(args) == 1:
        info, errs = validate(args[0], expect="--expect" in flags)
        if cmd == "dump":
            dump(info)
        if errs:
            print("FAIL:", "; ".join(errs))
            return 1
        print("OK", args[0])
        return 0
    print(__doc__)
    return 2


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv[1:]))
    except IconError as e:
        print("ERROR:", e, file=sys.stderr)
        sys.exit(1)
