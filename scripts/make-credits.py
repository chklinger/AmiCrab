#!/usr/bin/env python3
"""Writes Credits.txt (credits, the MIT licence and the third-party notices)
for the Workbench package: make-credits.py OUTPUT

The About page's "Credits & licenses ..." button shows this file in
MultiView. It is assembled from LICENSE and THIRD-PARTY-NOTICES.md so the
installed text can never drift from the source tree. Plain ASCII; Markdown
code fences and emphasis markers are removed.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def version():
    with open(os.path.join(ROOT, "include", "openclaw", "oc_version.h"), encoding="ascii") as handle:
        return re.search(r'#define OC_APP_VERSION "([^"]+)"', handle.read()).group(1)


def plain(markdown):
    out = []
    for line in markdown.splitlines():
        if line.startswith("```"):
            continue
        line = line.replace("**", "").replace("`", "")
        heading = re.match(r"^(#+) (.*)$", line)
        if heading:
            title = heading.group(2)
            out.append(title)
            out.append(("=" if len(heading.group(1)) == 1 else "-") * len(title))
            continue
        out.append(line)
    return "\n".join(out).strip() + "\n"


def main(argv):
    if len(argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    with open(os.path.join(ROOT, "LICENSE"), encoding="ascii") as handle:
        licence = handle.read().strip() + "\n"
    with open(os.path.join(ROOT, "THIRD-PARTY-NOTICES.md"), encoding="ascii") as handle:
        notices = plain(handle.read())
    rule = "-" * 72
    text = (
        f"AmiCrab - an OpenClaw Companion for AmigaOS {version()}\n"
        "Credits and licences\n"
        f"{'=' * 72}\n\n"
        "Developed by Christian Klinger and Dobby, his OpenClaw Assistant.\n\n"
        "AmiCrab is an independent companion for OpenClaw, not an official\n"
        "OpenClaw project release. The assistant runs on your own OpenClaw\n"
        "Gateway; this program is the Amiga chat window and node.\n\n"
        "Thanks to the OpenClaw project for the Gateway protocol, to the\n"
        "Monocypher authors for the device-identity cryptography, and to the\n"
        "vbcc authors for the compiler and C library.\n\n"
        "Contents: 1. Licence of this program (MIT)  2. Third-party notices\n\n"
        f"{rule}\n1. Licence of this program\n{rule}\n\n"
        f"{licence}\n"
        f"{rule}\n2. Third-party notices\n{rule}\n\n"
        f"{notices}"
    )
    text.encode("ascii")
    with open(argv[1], "w", encoding="ascii", newline="\n") as handle:
        handle.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
