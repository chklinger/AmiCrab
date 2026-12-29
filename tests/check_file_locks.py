#!/usr/bin/env python3
"""Static check (1.0.20, F-H2, B-W5): vbcc's FILE list is shared by the
window and the chat/terminal workers, so every fopen..fclose of the
window-task settings code runs under oc_chat_amiga_files_obtain/release
(include/openclaw/oc_chat_amiga.h).

For each listed source:
  * every fopen( is either in a function named *_locked, or in a function
    that calls oc_chat_amiga_files_obtain() before it and
    oc_chat_amiga_files_release() after it;
  * every call of a *_locked function lies between obtain and release in
    its caller;
  * obtain and release calls are balanced in every function.
  * every call of the save transactions oc_config_save_full and
    oc_config_save_part (static buffers; snapshot, writes and put-back
    must not interleave with another task's file access, #11) lies
    between obtain and release, and oc_config_amiga.c makes some.
oc_config_amiga.c must also not use GVF_SAVE_VAR (ENVARC: is written
atomically, never rewritten in place by SetVar).

Usage: check_file_locks.py [ROOT]
"""
import os
import re
import sys

FILES = (
    "src/oc_config_amiga.c",
    "src/oc_app_settings_amiga.c",
    "src/openclaw_prefs.c",
)
TRANSACTIONS = ("oc_config_save_full", "oc_config_save_part")
OBTAIN = "oc_chat_amiga_files_obtain()"
RELEASE = "oc_chat_amiga_files_release()"
FUNC = re.compile(r"^(?:static\s+)?[A-Za-z_][\w\s\*]*?\b([A-Za-z_]\w*)\s*\(", re.M)


def strip(text):
    """Comments and string literals blanked, offsets kept."""
    out = []
    i = 0
    n = len(text)
    while i < n:
        if text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append("".join(c if c == "\n" else " " for c in text[i:j]))
            i = j
        elif text[i] == '"' or text[i] == "'":
            q = text[i]
            j = i + 1
            while j < n and text[j] != q:
                j += 2 if text[j] == "\\" else 1
            out.append(q + " " * (min(j, n) - i - 1) + q)
            i = j + 1
        else:
            out.append(text[i])
            i += 1
    return "".join(out)


def functions(code):
    """(name, body_start, body_end) of every top-level function definition."""
    result = []
    depth = 0
    i = 0
    n = len(code)
    last_head = None
    while i < n:
        c = code[i]
        if depth == 0:
            m = FUNC.match(code, i) if (i == 0 or code[i - 1] == "\n") else None
            if m:
                last_head = m.group(1)
        if c == "{":
            if depth == 0:
                start = i
                name = last_head
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0 and name is not None:
                result.append((name, start, i + 1))
                name = None
        elif c == ";" and depth == 0:
            last_head = None
        i += 1
    return result


def held_at(body, offset):
    """Lock depth at offset within body (obtain minus release before it)."""
    before = body[:offset]
    return before.count(OBTAIN) - before.count(RELEASE)


def check(root):
    failures = []
    for rel in FILES:
        path = os.path.join(root, rel)
        with open(path, encoding="latin-1") as handle:
            code = strip(handle.read())
        funcs = functions(code)
        locked_names = {name for name, _, _ in funcs if name.endswith("_locked")}
        for name, start, end in funcs:
            body = code[start:end]
            if body.count(OBTAIN) != body.count(RELEASE):
                failures.append(f"{rel}: {name}: obtain/release unbalanced")
            for m in re.finditer(r"\bfopen\s*\(", body):
                if name.endswith("_locked"):
                    continue
                if held_at(body, m.start()) <= 0:
                    failures.append(f"{rel}: {name}: fopen outside the file lock")
            for m in re.finditer(r"\bfclose\s*\(", body):
                if name.endswith("_locked"):
                    continue
                if held_at(body, m.start()) <= 0:
                    failures.append(f"{rel}: {name}: fclose outside the file lock")
            for transaction in TRANSACTIONS:
                for m in re.finditer(r"\b" + transaction + r"\s*\(", body):
                    if held_at(body, m.start()) <= 0:
                        failures.append(f"{rel}: {name}: {transaction} called without the lock")
            for locked in locked_names:
                if locked == name:
                    continue
                for m in re.finditer(r"\b" + re.escape(locked) + r"\s*\(", body):
                    if held_at(body, m.start()) <= 0:
                        failures.append(f"{rel}: {name}: {locked} called without the lock")
        if rel.endswith("oc_config_amiga.c") and "GVF_SAVE_VAR" in code:
            failures.append(f"{rel}: GVF_SAVE_VAR rewrites ENVARC: in place")
        if rel.endswith("oc_config_amiga.c") and not all(
                re.search(r"\b" + t + r"\s*\(", code) for t in TRANSACTIONS):
            failures.append(f"{rel}: the save transactions are not used")
        if rel.endswith("oc_config_amiga.c") and not locked_names:
            failures.append(f"{rel}: no *_locked file helpers found")
    return failures


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..")
    failures = check(root)
    for failure in failures:
        print("FAIL:", failure)
    if failures:
        print(f"check_file_locks: {len(failures)} failure(s)")
        return 1
    print("check_file_locks: OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
