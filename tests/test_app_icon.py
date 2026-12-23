#!/usr/bin/env python3
"""Host tests for the application icon (scripts/iconkit.py).

Run from the project directory: python3 -I tests/test_app_icon.py
"""
import contextlib
import hashlib
import io
import os
import re
import struct
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(ROOT, "scripts"))
import iconkit as k  # noqa: E402

# AmiCrab.info, the tool icon of the AmiCrab program (since 0.9.22). Changing the
# art or the metadata is a deliberate act: update this value,
# assets/icon/AmiCrab.info.sha256 and the changelog together.
APPROVED_SHA256 = "122002ec79cb6a278fdf2479863886c926f47db8f4ac1c78827ee44f4a0f1955"
# The OpenClaw.info tool icon accepted on real hardware (up to 0.9.20). The
# art must stay exactly that icon's: rebuilt with its old ToolTypes, the
# current sources must reproduce it byte for byte.
HARDWARE_ICON_SHA256 = "f4df18eb8ff7c7fa42c516b69a0dee473198fc20a1a1eba80cfdbc59a5e9350e"
HARDWARE_ICON_TOOLTYPES = (
    "PORT=18789",
    "SESSION=agent:main:main",
    "IDENTITY=SYS:Tools/OpenClaw/OpenClaw.identity",
    "CREDENTIALS=SYS:Tools/OpenClaw/OpenClawChat.credentials",
    "TOKENFILE=SYS:Tools/OpenClaw/OpenClaw.token",
)

failures = []


def check(cond, what):
    if not cond:
        failures.append(what)


def main():
    a, m = k.art(), k.meta()
    data = k.build_info(a, m)

    # Reproducible and pinned.
    check(hashlib.sha256(data).hexdigest() == APPROVED_SHA256, "build does not match the approved SHA-256")
    check(k.pinned_sha256() == APPROVED_SHA256, "assets/icon/AmiCrab.info.sha256 differs from the approved value")
    check(k.build_info() == data, "two builds differ")

    with tempfile.TemporaryDirectory() as tmp:
        with contextlib.redirect_stdout(io.StringIO()):
            rc = k.main(["build", tmp])
        check(rc == 0, "iconkit build failed")
        path = os.path.join(tmp, "AmiCrab.info")
        check(sorted(os.listdir(tmp)) == ["AmiCrab.info", "amicrab_icon_data.h"], "build writes only AmiCrab.info")
        with open(path, "rb") as fh:
            check(fh.read() == data, "CLI build differs from build_info()")
        with contextlib.redirect_stdout(io.StringIO()):
            check(k.main(["check", path]) == 0, "iconkit check failed")
        info, errs = k.validate(path, expect=True)
        check(not errs, f"validate --expect: {errs}")
        with open(os.path.join(tmp, "amicrab_icon_data.h")) as fh:
            header = fh.read()

        # A damaged file must be rejected.
        bad = bytearray(data)
        bad[0] ^= 0xFF
        bad_path = os.path.join(tmp, "bad.info")
        with open(bad_path, "wb") as fh:
            fh.write(bad)
        try:
            k.validate(bad_path)
            check(False, "bad magic accepted")
        except k.IconError:
            pass
        trunc = os.path.join(tmp, "trunc.info")
        with open(trunc, "wb") as fh:
            fh.write(data[:len(data) - 40])
        try:
            k.validate(trunc)
            check(False, "truncated ColorIcon accepted")
        except k.IconError:
            pass
        flipped = bytearray(data)
        flipped[78 + 20 + 100] ^= 0x01            # one planar pixel of the normal image
        with open(bad_path, "wb") as fh:
            fh.write(flipped)
        _, errs = k.validate(bad_path, expect=True)
        check(any("planar" in e for e in errs), "changed pixel not detected")
        with contextlib.redirect_stdout(io.StringIO()) as out:
            rc = k.main(["check", bad_path])
        check(rc == 1 and "FAIL:" in out.getvalue(), "check accepted a changed icon")

    # Structure: a two-image WBTOOL icon with generic metadata only.
    g, o = info["gadget"], info["obj"]
    check(o["type"] == k.WBTOOL, "not a tool icon")
    check(o["stack"] == 65536, "stack is not 64 KiB")
    check((o["x"], o["y"]) == (0x80000000, 0x80000000), "icon has a fixed position")
    check(o["drawerdata"] == 0 and info["defaulttool_str"] is None and info["toolwindow_str"] is None,
          "unexpected drawer data / default tool / tool window")
    check((g["width"], g["height"]) == (48, 48), "gadget is not 48x48")
    check(info["render"]["depth"] == 3 and info["select"]["depth"] == 3, "planar images are not 3 planes")
    tts = [t.decode("ascii") for t in info["tooltypes_list"]]
    check(tts == list(m.TOOLTYPES), "ToolTypes differ from the metadata source")
    for t in tts:
        check(not re.match(r"(?i)GATEWAY(_ID)?=", t), "ToolType carries a Gateway address")
        check(not re.search(r"\d+\.\d+\.\d+\.\d+|\.home\.arpa|\.local\b", t), f"ToolType names a host: {t}")
    ci = info["coloricon"]
    check(ci is not None and len(ci["images"]) == 2, "ColorIcon with two images missing")
    check(len(set(a.RGB.values())) == len(a.RGB), "duplicate colours in the palette")

    # The generated C header carries the same planar data as the .info.
    words = [int(w, 16) for w in re.findall(r"0x([0-9a-f]{4})U", header)]
    planes = b"".join(struct.pack(">H", w) for w in words)
    want = info["render"]["planes"] + info["select"]["planes"]
    check(planes == want, "generated C header differs from the .info planar data")

    # RLE codec roundtrip on the shipped images and on edge cases.
    for im in ci["images"]:
        px = list(im["pixels"])
        check(k.rle_decode(k.rle_encode(px, im["depth"]), len(px), im["depth"]) == px, "RLE roundtrip")
    for seq in ([0] * 300, list(range(16)) * 20, [1, 1, 2, 2, 3, 3] * 40, [5]):
        check(k.rle_decode(k.rle_encode(seq, 4), len(seq), 4) == seq, f"RLE edge case {seq[:6]}")

    # Unchanged art: only the ToolTypes differ from the hardware-accepted
    # OpenClaw.info, and no path ToolType names a fixed drawer.
    class _Hardware:
        def __getattr__(self, name):
            return HARDWARE_ICON_TOOLTYPES if name == "TOOLTYPES" else getattr(m, name)
    old = k.build_info(a, _Hardware())
    check(hashlib.sha256(old).hexdigest() == HARDWARE_ICON_SHA256, "art or metadata differ from the hardware icon")
    check(k.icon_file_name(m) == "AmiCrab.info", "icon file name")
    for t in tts:
        if t.split("=", 1)[0] in ("IDENTITY", "CREDENTIALS", "TOKENFILE"):
            check(t.split("=", 1)[1].startswith("PROGDIR:"), f"ToolType names a fixed drawer: {t}")

    # No template icon or bitmap is an input of the build.
    inputs = []
    for dp, _, fs in os.walk(os.path.join(ROOT, "assets")):
        inputs += [f for f in fs if f.lower().endswith((".info", ".png", ".bmp", ".iff", ".ilbm"))]
    check(not inputs, f"unexpected binary icon inputs in assets/: {inputs}")

    if failures:
        print("APP_ICON_TEST_FAIL")
        for f in failures:
            print("  " + f)
        return 1
    print(f"app icon tests passed: sha256={APPROVED_SHA256} bytes={len(data)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
