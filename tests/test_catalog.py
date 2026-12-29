#!/usr/bin/env python3
"""Host checks of the locale catalogs (run by `make catalog-check`).

- The generator writes the IFF FORM CTLG layout of the AmigaOS 3.2
  catalogs (FVER, LANG, CSET, STRS; length rule and longword padding), and
  reads it back like locale.library walks it.
- The German catalog is complete, keeps every %s, uses real Latin-1 text,
  and names the catalog version the programs ask for.
- Broken translations are rejected (wrong %s count, printf conversions,
  unknown keys, wrong version, non-Latin-1 text).
- Every message ID used in the sources exists, and every catalog entry is
  used somewhere (no stale strings).
"""
import glob
import os
import re
import struct
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ROOT, "scripts"))
import catalog  # noqa: E402

failures = []


def expect(condition, what):
    if not condition:
        failures.append(what)


entries = catalog.parse_cd()
names = {name for name, _, _ in entries}
by_name = {name: text for name, _, text in entries}

# Binary layout.
language, data = catalog.build_catalog(entries, os.path.join(ROOT, "catalogs", "deutsch.ct"))
expect(language == "deutsch", "German catalog language")
expect(data[:4] == b"FORM" and data[8:12] == b"CTLG", "FORM CTLG")
expect(struct.unpack(">L", data[4:8])[0] + 8 == len(data), "FORM length")
expect(len(data) % 2 == 0, "even file length")
order = []
pos = 12
while pos < len(data):
    cid = data[pos:pos + 4]
    size = struct.unpack(">L", data[pos + 4:pos + 8])[0]
    order.append(cid)
    if cid == b"STRS":
        body = data[pos + 8:pos + 8 + size]
        q = 0
        while q < size:
            number, length = struct.unpack(">LL", body[q:q + 8])
            text = body[q + 8:q + 8 + length]
            raw = text.rstrip(b"\0")
            # The 3.2 rule: the length is the text, plus one when the text
            # alone would fill whole longwords (so a NUL always follows).
            expect(length == len(raw) + (1 if len(raw) % 4 == 0 else 0), f"length rule of {number}")
            q += 8 + ((length + 3) & ~3)
        expect(q == size, "STRS walk")
    pos += 8 + size + (size & 1)
expect(order == [b"FVER", b"LANG", b"CSET", b"STRS"], "chunk order")
info = catalog.parse_catalog(data)
expect(info["FVER"] == "$VER: OpenClaw.catalog 1.9 (27.12.2026)", "version string")
expect(info["LANG"] == "deutsch", "LANG chunk")
expect(len(info["strings"]) == len(entries), "every string present")
expect(info["strings"][by_name and 1] != "", "first string")

# Real German, not transliterations, and in Latin-1.
german = {number: text for number, text in info["strings"].items()}
ids = {name: number for name, number, _ in entries}
expect(german[ids["MSG_MENU_ABOUT"]] == "Über AmiCrab ...", "Über in the menu")
expect(german[ids["MSG_READY"]] == "Bereit", "Bereit")
expect(german[ids["MSG_SPEAKER_USER"]] == "Du", "Du")
expect(german[ids["MSG_TAB_ABOUT"]] == "Info", "Info tab")
expect("ä" in german[ids["MSG_PREFS_DEVICE_NAME"]], "Gerätename with ä")

# About credit: the full sentence, wrapped onto two lines no wider than the
# longest other About line, so the label beside the icon keeps its width.
about_width = max(len(by_name[key]) for key in ("MSG_ABOUT_TAGLINE", "MSG_ABOUT_INDEPENDENT",
                                                "MSG_ABOUT_NOT_OFFICIAL", "MSG_ABOUT_LICENSE"))
about_width = max(about_width, *(len(german[ids[key]]) for key in ("MSG_ABOUT_TAGLINE", "MSG_ABOUT_INDEPENDENT",
                                                                   "MSG_ABOUT_NOT_OFFICIAL", "MSG_ABOUT_LICENSE")))
for template, sentence in (
        (by_name["MSG_ABOUT_AUTHOR"], "Developed by Christian Klinger and Dobby, his OpenClaw Assistant."),
        (german[ids["MSG_ABOUT_AUTHOR"]], "Entwickelt von Christian Klinger und Dobby, seinem OpenClaw-Assistenten.")):
    shown = template.replace("%s", "Christian Klinger")
    expect(shown.replace("\n", " ") == sentence, f"About credit sentence: {shown!r}")
    expect(shown.count("\n") == 1, "About credit wraps onto two lines")
    expect(all(len(part) <= about_width for part in shown.split("\n")), "About credit fits the About width")
    expect(all(0x20 <= ord(ch) < 0x7F or ch == "\n" for ch in shown), "About credit is plain ASCII")
# Transliterations of the old built-in German must not come back.
TRANSLITERATED = re.compile(r"(?i)(fuer|ueber|ungueltig|waehl|laeuft|pruef|geraet|identitaet|hoechst|groess|"
                            r"moeglich|verfuegbar|bestaetig|aelter|spaeter|zurueck|loesch|gehoert|oeffn|ausgefuehrt)")
for number, text in german.items():
    if TRANSLITERATED.search(text):
        failures.append(f"transliterated umlaut in German string {number}: {text}")

# The program asks for exactly this catalog version.
header = open(os.path.join(ROOT, "include", "openclaw", "oc_text_ids.h"), encoding="latin-1").read()
expect(f"#define OC_CATALOG_VERSION {catalog.CATALOG_VERSION}" in header, "catalog version in the header")


def rejected(ct_text, what):
    with tempfile.TemporaryDirectory() as folder:
        path = os.path.join(folder, "bad.ct")
        with open(path, "wb") as handle:
            handle.write(ct_text.encode("latin-1", "replace") if isinstance(ct_text, str) else ct_text)
        try:
            catalog.build_catalog(entries, path)
        except (catalog.CatalogError, UnicodeError):
            return
    failures.append(f"accepted a broken catalog: {what}")


HEAD = "## version $VER: OpenClaw.catalog 1.1 (22.12.2026)\n## language deutsch\n## codeset 0\n"
rejected(HEAD + "MSG_TEST_RESULT\nTest: %s %s\n", "extra %s")
rejected(HEAD + "MSG_RETRY_IN\nNeuer Versuch in %d s\n", "%d conversion")
rejected(HEAD + "MSG_NOT_THERE\nx\n", "unknown key")
rejected(HEAD.replace("1.1", "2.1") + "MSG_READY\nBereit\n", "wrong version")
rejected(HEAD + "MSG_READY\n\n", "empty text")
rejected(HEAD + "MSG_READY\nBereit\nMSG_READY\nBereit\n", "duplicate key")
rejected("## language deutsch\n## codeset 0\nMSG_READY\nBereit\n", "missing version")
rejected(HEAD + "MSG_QUEUE_RELEASE_HINT\n; Zustellung\n", "text starting with a comment mark")
rejected(HEAD + "MSG_READY\n Bereit\n", "leading space")

# A partial catalog is valid: the missing keys stay English at run time.
with tempfile.TemporaryDirectory() as folder:
    path = os.path.join(folder, "deutsch.ct")
    with open(path, "w", encoding="latin-1") as handle:
        handle.write(HEAD + "MSG_READY\nBereit\n")
    _, partial = catalog.build_catalog(entries, path)
    expect(catalog.parse_catalog(partial)["strings"] == {ids["MSG_READY"]: "Bereit"}, "partial catalog")

# Reference: the parser reads an official AmigaOS 3.2 catalog when one is given.
reference = os.environ.get("OC_REFERENCE_CATALOG")
if reference:
    with open(reference, "rb") as handle:
        parsed = catalog.parse_catalog(handle.read())
    expect(len(parsed["strings"]) > 0, "reference catalog parsed")

# Every ID used in the sources exists; every entry is used.
used = set()
for folder in ("src", "include/openclaw", "tests"):
    for name in os.listdir(os.path.join(ROOT, folder)):
        if not name.endswith((".c", ".h")) or name in ("oc_text_ids.h", "oc_text_builtin.c"):
            continue
        with open(os.path.join(ROOT, folder, name), encoding="latin-1") as handle:
            used |= set(re.findall(r"\bMSG_[A-Z0-9_]+\b", handle.read()))
# Retired entries keep their IDs (IDs never change meaning and run 1..n) but
# must not come back into use silently.
RETIRED = {"MSG_UPDATE_NOTES", "MSG_UPDATE_NOTES_MORE", "MSG_UPDATE_NODE_HINT",
           # 0.9.40: the screenshot options lost their explaining lines,
           # Apply became Save.
           "MSG_SHOT_BUTTON_APPLY", "MSG_SHOT_OPTIONS_HINT", "MSG_SHOT_OPTIONS_HINT_APPLY",
           "MSG_SHOT_OPTIONS_KEYS", "MSG_SHOT_OPTIONS_KEYS_OFF", "MSG_SHOT_OPTIONS_KEYS_TITLE",
           "MSG_SHOT_OPTIONS_KEY_NONE"}
unknown = sorted(used - names)
unused = sorted(names - used - RETIRED)
expect(not unknown, f"unknown message IDs: {unknown}")
expect(not unused, f"catalog entries never used: {unused}")
expect(RETIRED <= names, "retired entries stay in the catalog")
revived = sorted(RETIRED & used)
expect(not revived, f"retired entries used again: {revived}")

# 1.0.20 (#34): the underlined letter of a button label is its keyboard
# shortcut (GA_Text "_", GA_ActivateKey of the icon buttons). Within one
# window every letter is used at most once, in every language, also
# across the pages of the settings window. The labels of a window are the
# messages its source file names that carry an underscore.
SHORTCUT_WINDOWS = {"settings window": "src/openclaw_prefs.c",
                    "chat window": "src/oc_chat_window_amiga.c"}


def shortcut_of(text):
    mark = text.find("_")
    if mark < 0 or mark + 1 >= len(text) or text[mark + 1] == " ":
        return None
    return text[mark + 1].lower()


shortcut_texts = {entry[0]: entry[2] for entry in entries}
for window, source in SHORTCUT_WINDOWS.items():
    with open(os.path.join(ROOT, source), encoding="latin-1") as handle:
        window_ids = sorted(set(re.findall(r"\bMSG_[A-Z0-9_]+\b", handle.read())))
    labelled = [key for key in window_ids if shortcut_of(shortcut_texts.get(key, ""))]
    expect(len(labelled) >= 4, f"{window}: shortcut labels found ({labelled})")
    for language_path in sorted(glob.glob(os.path.join(ROOT, "catalogs", "*.ct"))) + [None]:
        texts = shortcut_texts if language_path is None else catalog.parse_ct(language_path)[1]
        seen = {}
        for key in window_ids:
            letter = shortcut_of(texts.get(key, ""))
            if letter is None:
                continue
            expect(letter not in seen,
                   f"{window} ({language_path or 'built-in'}): shortcut {letter!r} of {key} "
                   f"already used by {seen.get(letter)}")
            seen.setdefault(letter, key)
        # A translation keeps a shortcut where the English label has one.
        if language_path is not None:
            for key in labelled:
                expect(shortcut_of(texts.get(key, "")) is not None,
                       f"{window} ({language_path}): {key} lost its shortcut")

if failures:
    for failure in failures:
        print("FAIL:", failure)
    sys.exit(1)
print(f"test_catalog: all tests passed ({len(entries)} strings)")

# 0.9.40: the hover hints and the selection lines are drawn in the status
# line, which holds about 50 topaz/8 characters on a 640-pixel screen; with
# the numbers filled in they must fit, in every language.
STATUS_FIT = 48
STATUS_KEYS = ["MSG_ATTACH_HINT_SHOT", "MSG_ATTACH_HINT_FILE", "MSG_ATTACH_HINT_FILE_DROP",
               "MSG_ATTACH_HINT_REMOVE", "MSG_ATTACH_HINT_REMOVE_NONE", "MSG_SHOT_SELECTED",
               "MSG_FILE_SELECTED"]
cd_texts = {entry[0]: entry[2] for entry in catalog.parse_cd()}
for language_path in sorted(glob.glob(os.path.join(ROOT, "catalogs", "*.ct"))) + [None]:
    texts = cd_texts if language_path is None else catalog.parse_ct(language_path)[1]
    for key in STATUS_KEYS:
        shown = texts[key].replace("%s", "4")
        expect(len(shown) <= STATUS_FIT, f"{key} too long for the status line ({language_path}): {shown!r}")
print("status line texts fit")
