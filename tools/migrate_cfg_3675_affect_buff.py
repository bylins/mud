#!/usr/bin/env python3
"""Migrate affects.xml for issue #3675: the buff= attribute becomes the kAfBuff / kAfDebuff flags.

An affect's nature (buff or debuff) used to be the buff="Y|N" attribute of its type. It is now a
flag, so one applied affect (dgaffect) can carry its own nature. The engine no longer reads buff=:
it logs an error for every affect that still has it and treats the affect as ambiguous. Run this
script on every server's cfg before booting the new binary.

    buff="Y"  ->  kAfBuff   added to the affect's <flags val="...">
    buff="N"  ->  kAfDebuff added to the affect's <flags val="...">

An affect without <flags> gets a new <flags val="..." /> line; a self-closing <affect ... /> is
opened up for it. Nothing else in the file changes. The script is idempotent: an affect that has no
buff= any more is left alone.

Usage:
    tools/migrate_cfg_3675_affect_buff.py --cfg /path/to/server/lib/cfg [--dry-run]

The changed file is backed up next to itself as affects.xml.bak-3675 before it is written.
The file must be UTF-8 (tools/convert_cfg_to_utf8.py converts old KOI8-R ones).
"""

import argparse
import re
import shutil
import sys
from pathlib import Path

BUFF_ATTR = re.compile(r'\s+buff="([^"]*)"')
FLAGS_VAL = re.compile(r'(<flags\s+val=")([^"]*)(")')
KIND_FLAG = {"Y": "kAfBuff", "N": "kAfDebuff"}


def add_flag(value, flag):
    flags = [f for f in value.split("|") if f]
    if flag not in flags:
        flags.append(flag)
    return "|".join(flags)


def migrate(text):
    """Return (new_text, changes, problems)."""
    lines = text.split("\n")
    out = []
    changes = []
    problems = []
    i = 0
    while i < len(lines):
        line = lines[i]
        m = BUFF_ATTR.search(line) if "<affect " in line else None
        if not m:
            out.append(line)
            i += 1
            continue
        id_match = re.search(r'id="([^"]*)"', line)
        affect_id = id_match.group(1) if id_match else "?"
        kind = m.group(1).strip().upper()
        tag = BUFF_ATTR.sub("", line, count=1)
        flag = KIND_FLAG.get(kind[:1])
        if flag is None:
            problems.append(f"{affect_id}: buff=\"{m.group(1)}\" is neither Y nor N -- attribute dropped, "
                            "affect stays ambiguous")
            out.append(tag)
            i += 1
            continue
        indent = re.match(r"\s*", line).group(0)
        child_indent = indent + "\t"
        if tag.rstrip().endswith("/>"):
            # <affect id="X" buff="Y" />  ->  open it up for the flags line.
            out.append(re.sub(r"\s*/>\s*$", ">", tag))
            out.append(f'{child_indent}<flags val="{flag}" />')
            out.append(f"{indent}</affect>")
            changes.append(f"{affect_id}: {flag} (new <flags>)")
            i += 1
            continue
        # Find the affect's own <flags> (a direct child, one indent deeper) before </affect>.
        out.append(tag)
        j = i + 1
        flags_at = None
        while j < len(lines) and lines[j].strip() != "</affect>":
            if lines[j].startswith(child_indent + "<flags") and not lines[j].startswith(child_indent + "\t"):
                flags_at = j
                break
            j += 1
        if flags_at is None:
            out.append(f'{child_indent}<flags val="{flag}" />')
            changes.append(f"{affect_id}: {flag} (new <flags>)")
            i += 1
            continue
        out.extend(lines[i + 1:flags_at])
        out.append(FLAGS_VAL.sub(lambda fm: fm.group(1) + add_flag(fm.group(2), flag) + fm.group(3),
                                 lines[flags_at], count=1))
        changes.append(f"{affect_id}: {flag}")
        i = flags_at + 1
    return "\n".join(out), changes, problems


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--cfg", required=True, help="the server's lib/cfg directory")
    parser.add_argument("--dry-run", action="store_true", help="report the changes, write nothing")
    args = parser.parse_args()

    path = Path(args.cfg) / "affects" / "affects.xml"
    if not path.is_file():
        print(f"{path}: not found", file=sys.stderr)
        return 1
    text = path.read_text(encoding="utf-8")
    new_text, changes, problems = migrate(text)
    for p in problems:
        print(f"WARNING: {p}", file=sys.stderr)
    if not changes and not problems:
        print(f"{path}: already migrated")
        return 0
    print(f"{path}: {len(changes)} affect(s)")
    for c in changes:
        print(f"  {c}")
    if args.dry_run:
        return 0
    backup = path.with_name(path.name + ".bak-3675")
    shutil.copy2(path, backup)
    path.write_text(new_text, encoding="utf-8")
    print(f"written; backup: {backup}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
