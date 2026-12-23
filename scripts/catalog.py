#!/usr/bin/env python3
"""Locale catalogs of the OpenClaw Companion (standard AmigaOS format).

  catalog.py gen                  rewrite include/openclaw/oc_text_ids.h and
                                  src/oc_text_builtin.c from catalogs/OpenClaw.cd
  catalog.py check                validate the .cd and every catalogs/*.ct, and
                                  fail if the generated C files are stale
  catalog.py build OUTDIR         write OUTDIR/<language>/OpenClaw.catalog for
                                  every catalogs/<language>.ct
  catalog.py build-one CT FILE    write one catalog from CT (any subset of keys;
                                  used by the proofs for a partial catalog)
  catalog.py dump FILE            print a binary catalog as "id<TAB>text"
                                  (Latin-1 shown as UTF-8)

catalogs/OpenClaw.cd holds the built-in English strings in CatComp/FlexCat
syntax ("NAME (id//)", one string line, ";"). catalogs/<language>.ct is an
ISO-8859-1 FlexCat translation ("## version", "## language", "## codeset",
then NAME / text pairs). The binary file is an IFF FORM CTLG with FVER,
LANG, CSET and STRS chunks, laid out like the catalogs of AmigaOS 3.2
(string length without the NUL, plus one when the text fills a longword;
every string is NUL-terminated and padded to a longword).

Templates may contain %s, filled in order by oc_text_fill(); %% is a percent
sign. Translations must keep the number of %s, and nothing else may follow a
percent sign: the programs never pass catalog text to printf.
Only the Python standard library is used.
"""
import os
import re
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CD = os.path.join(ROOT, "catalogs", "OpenClaw.cd")
HEADER = os.path.join(ROOT, "include", "openclaw", "oc_text_ids.h")
TABLE = os.path.join(ROOT, "src", "oc_text_builtin.c")
CATALOG_NAME = "OpenClaw.catalog"
CATALOG_VERSION = 1
MAX_TEXT = 255

NAME_RE = re.compile(r"^(MSG_[A-Z0-9_]+) \((\d+)/(\d*)/(\d*)\)$")


class CatalogError(Exception):
    pass


def unescape(text, where):
    out = []
    i = 0
    while i < len(text):
        ch = text[i]
        if ch != "\\":
            out.append(ch)
            i += 1
            continue
        if i + 1 >= len(text):
            raise CatalogError(f"{where}: line ends with a backslash")
        nxt = text[i + 1]
        if nxt == "n":
            out.append("\n")
        elif nxt == "\\":
            out.append("\\")
        elif nxt == '"':
            out.append('"')
        else:
            raise CatalogError(f"{where}: unsupported escape \\{nxt}")
        i += 2
    return "".join(out)


def escape_c(text):
    out = []
    for ch in text.encode("latin-1"):
        if ch == 0x5C:
            out.append("\\\\")
        elif ch == 0x22:
            out.append('\\"')
        elif ch == 0x0A:
            out.append("\\n")
        elif 0x20 <= ch < 0x7F:
            out.append(chr(ch))
        else:
            out.append("\\%03o" % ch)
    return "".join(out)


def read_lines(path):
    with open(path, "rb") as handle:
        data = handle.read()
    if b"\r" in data:
        raise CatalogError(f"{path}: CR line endings")
    return data.decode("latin-1").split("\n")


def parse_cd(path=CD):
    entries = []
    lines = read_lines(path)
    i = 0
    while i < len(lines):
        line = lines[i]
        i += 1
        if line == "" or line.startswith(";"):
            continue
        match = NAME_RE.match(line)
        if not match:
            raise CatalogError(f"{path}:{i}: expected 'MSG_NAME (id//)', got {line!r}")
        if i >= len(lines):
            raise CatalogError(f"{path}:{i}: {match.group(1)} has no string")
        text = unescape(lines[i], f"{path}:{i + 1}")
        i += 1
        entries.append((match.group(1), int(match.group(2)), text))
    names = [e[0] for e in entries]
    if len(set(names)) != len(names):
        raise CatalogError(f"{path}: duplicate names")
    ids = [e[1] for e in entries]
    if ids != list(range(1, len(entries) + 1)):
        raise CatalogError(f"{path}: IDs must run 1..n in file order")
    for name, _, text in entries:
        check_text(text, f"{path}: {name}")
    return entries


def parse_ct(path):
    meta = {}
    entries = {}
    order = []
    lines = read_lines(path)
    i = 0
    while i < len(lines):
        line = lines[i]
        i += 1
        if line.startswith("##"):
            key, _, value = line[2:].strip().partition(" ")
            meta[key] = value.strip()
            continue
        if line == "" or line.startswith(";"):
            continue
        if not re.match(r"^MSG_[A-Z0-9_]+$", line):
            raise CatalogError(f"{path}:{i}: expected a message name, got {line!r}")
        if i >= len(lines):
            raise CatalogError(f"{path}:{i}: {line} has no string")
        if line in entries:
            raise CatalogError(f"{path}:{i}: {line} translated twice")
        entries[line] = unescape(lines[i], f"{path}:{i + 1}")
        order.append(line)
        i += 1
    for key in ("version", "language", "codeset"):
        if key not in meta:
            raise CatalogError(f"{path}: missing '## {key}'")
    match = re.match(r"^\$VER: (\S+) (\d+)\.(\d+) \((\d{1,2}\.\d{1,2}\.\d{4})\)$", meta["version"])
    if not match or match.group(1) != CATALOG_NAME:
        raise CatalogError(f"{path}: bad '## version' line")
    if int(match.group(2)) != CATALOG_VERSION:
        raise CatalogError(f"{path}: catalog version must be {CATALOG_VERSION}")
    if meta["codeset"] != "0":
        raise CatalogError(f"{path}: codeset must be 0 (ISO-8859-1)")
    if not re.match(r"^[a-z_]+$", meta["language"]):
        raise CatalogError(f"{path}: bad language name")
    return meta, entries, order


def percent_shape(text, where):
    """Number of %s placeholders; rejects every other conversion."""
    count = 0
    i = 0
    while i < len(text):
        if text[i] == "%":
            nxt = text[i + 1] if i + 1 < len(text) else ""
            if nxt == "s":
                count += 1
            elif nxt != "%":
                raise CatalogError(f"{where}: only %s and %% are allowed")
            i += 2
            continue
        i += 1
    return count


def check_text(text, where):
    # FlexCat and CatComp read a line starting with ';' as a comment and may
    # trim spaces: texts never start with ';' or '#', or with/at a space.
    if text[:1] in (";", "#") or text != text.strip(" "):
        raise CatalogError(f"{where}: starts with ';'/'#' or has a leading/trailing space")
    if len(text.encode("latin-1", "strict")) > MAX_TEXT:
        raise CatalogError(f"{where}: longer than {MAX_TEXT} bytes")
    for ch in text:
        if ord(ch) < 0x20 and ch != "\n":
            raise CatalogError(f"{where}: control character")
        if 0x7F <= ord(ch) < 0xA0:
            raise CatalogError(f"{where}: C1 control character")
    percent_shape(text, where)


def check_translation(cd_entries, path):
    meta, entries, _ = parse_ct(path)
    known = {name: text for name, _, text in cd_entries}
    for name, text in entries.items():
        if name not in known:
            raise CatalogError(f"{path}: {name} is not in OpenClaw.cd")
        check_text(text, f"{path}: {name}")
        if text == "":
            raise CatalogError(f"{path}: {name} is empty")
        if percent_shape(text, name) != percent_shape(known[name], name):
            raise CatalogError(f"{path}: {name} changes the number of %s")
    missing = [name for name in known if name not in entries]
    return meta, entries, missing


def render_header(entries):
    out = [
        "/* Generated by scripts/catalog.py from catalogs/OpenClaw.cd; do not edit. */",
        "#ifndef OPENCLAW_OC_TEXT_IDS_H",
        "#define OPENCLAW_OC_TEXT_IDS_H",
        "",
        f'#define OC_CATALOG_NAME "{CATALOG_NAME}"',
        f"#define OC_CATALOG_VERSION {CATALOG_VERSION}",
        f"#define OC_TEXT_COUNT {len(entries)}UL",
        "",
    ]
    for name, number, _ in entries:
        out.append(f"#define {name} {number}UL")
    out += ["", "#endif", ""]
    return "\n".join(out)


def render_table(entries):
    out = [
        "/* Generated by scripts/catalog.py from catalogs/OpenClaw.cd; do not edit. */",
        '#include "openclaw/oc_text.h"',
        "",
        "/* Built-in English strings, indexed by message ID - 1. */",
        "const char *const oc_text_builtin[OC_TEXT_COUNT] = {",
    ]
    for name, _, text in entries:
        out.append(f'    /* {name} */ "{escape_c(text)}",')
    out[-1] = out[-1].rstrip(",")
    out += ["};", ""]
    return "\n".join(out)


def chunk(cid, body):
    data = cid + struct.pack(">L", len(body)) + body
    if len(body) & 1:
        data += b"\0"
    return data


def build_catalog(cd_entries, path):
    meta, entries, _ = check_translation(cd_entries, path)
    ver = meta["version"].encode("latin-1") + b"\0"
    lang = meta["language"].encode("latin-1") + b"\0"
    strs = bytearray()
    for name, number, _ in cd_entries:
        if name not in entries:
            continue
        text = entries[name].encode("latin-1")
        length = len(text) + (1 if len(text) % 4 == 0 else 0)
        strs += struct.pack(">LL", number, length)
        padded = (length + 3) & ~3
        strs += text + b"\0" * (padded - len(text))
    body = b"CTLG" + chunk(b"FVER", ver) + chunk(b"LANG", lang) + \
        chunk(b"CSET", b"\0" * 32) + chunk(b"STRS", bytes(strs))
    return meta["language"], b"FORM" + struct.pack(">L", len(body)) + body


def parse_catalog(data):
    """Reads a binary catalog the way locale.library walks it."""
    if data[:4] != b"FORM" or data[8:12] != b"CTLG":
        raise CatalogError("not a FORM CTLG")
    size = struct.unpack(">L", data[4:8])[0]
    if size + 8 != len(data):
        raise CatalogError("FORM size does not match the file")
    pos = 12
    info = {"strings": {}}
    while pos < len(data):
        cid = data[pos:pos + 4]
        length = struct.unpack(">L", data[pos + 4:pos + 8])[0]
        body = data[pos + 8:pos + 8 + length]
        if len(body) != length:
            raise CatalogError("truncated chunk")
        if cid in (b"FVER", b"LANG"):
            info[cid.decode()] = body.rstrip(b"\0").decode("latin-1")
        elif cid == b"STRS":
            q = 0
            while q < length:
                number, text_length = struct.unpack(">LL", body[q:q + 8])
                padded = (text_length + 3) & ~3
                raw = body[q + 8:q + 8 + padded]
                if b"\0" not in raw:
                    raise CatalogError(f"string {number} is not NUL-terminated")
                info["strings"][number] = raw[:raw.index(b"\0")].decode("latin-1")
                q += 8 + padded
            if q != length:
                raise CatalogError("STRS walk does not end at the chunk end")
        pos += 8 + length + (length & 1)
    return info


def translations():
    folder = os.path.join(ROOT, "catalogs")
    return sorted(os.path.join(folder, name) for name in os.listdir(folder) if name.endswith(".ct"))


def write_if_changed(path, text):
    old = None
    if os.path.exists(path):
        with open(path, "r", encoding="latin-1", newline="") as handle:
            old = handle.read()
    if old != text:
        with open(path, "w", encoding="latin-1", newline="\n") as handle:
            handle.write(text)


def main(argv):
    if len(argv) < 2:
        print(__doc__, file=sys.stderr)
        return 2
    command = argv[1]
    try:
        if command == "gen":
            entries = parse_cd()
            write_if_changed(HEADER, render_header(entries))
            write_if_changed(TABLE, render_table(entries))
            return 0
        if command == "check":
            entries = parse_cd()
            for path, text in ((HEADER, render_header(entries)), (TABLE, render_table(entries))):
                with open(path, "r", encoding="latin-1", newline="") as handle:
                    if handle.read() != text:
                        raise CatalogError(f"{os.path.relpath(path, ROOT)} is stale: run scripts/catalog.py gen")
            for path in translations():
                meta, translated, missing = check_translation(entries, path)
                if missing:
                    raise CatalogError(f"{path}: untranslated: {', '.join(missing)}")
                _, data = build_catalog(entries, path)
                info = parse_catalog(data)
                expected = {number: translated[name] for name, number, _ in entries}
                if info["strings"] != expected or info["LANG"] != meta["language"]:
                    raise CatalogError(f"{path}: binary round trip differs")
                print(f"catalog check passed: {meta['language']} {len(translated)}/{len(entries)}")
            print(f"catalog check passed: {len(entries)} built-in strings")
            return 0
        if command == "build" and len(argv) == 3:
            entries = parse_cd()
            for path in translations():
                language, data = build_catalog(entries, path)
                folder = os.path.join(argv[2], language)
                os.makedirs(folder, exist_ok=True)
                with open(os.path.join(folder, CATALOG_NAME), "wb") as handle:
                    handle.write(data)
            return 0
        if command == "build-one" and len(argv) == 4:
            _, data = build_catalog(parse_cd(), argv[2])
            with open(argv[3], "wb") as handle:
                handle.write(data)
            return 0
        if command == "dump" and len(argv) == 3:
            with open(argv[2], "rb") as handle:
                info = parse_catalog(handle.read())
            print(f"# {info.get('FVER', '')} / {info.get('LANG', '')}")
            for number in sorted(info["strings"]):
                print(f"{number}\t{info['strings'][number]!r}")
            return 0
    except (CatalogError, UnicodeError, OSError) as error:
        print(f"catalog: {error}", file=sys.stderr)
        return 1
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
