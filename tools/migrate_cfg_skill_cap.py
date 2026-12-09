#!/usr/bin/env python3
"""Migrate a server's cfg directory: the skill cap moves from remort.xml to skills.xml.

The remort cap (<skill_cap start_cap increment> in remort.xml) and the numbers of the wisdom skill cap
formula, once hardcoded, now live in skills.xml, in a <skill_cap> block before the skill list.
lib/cfg is not under version control on a live server, so this script carries the change over:

  skills.xml     the <skill_cap> block and its description in the header comment are copied from the
                 repository's skills.xml; start / remort_increment take the server's own values from
                 its remort.xml (start_cap / increment), so a server whose cap differs keeps it.
  remort.xml     the <skill_cap> line and its two header lines are removed. The engine no longer
                 reads them and logs a reminder while they are there.
  remort.scheme  replaced by the repository's one (the skill_cap section is gone from the editor).

Every step is idempotent: a file that is already migrated is left alone, so the script can be run
again safely. Each changed file is backed up next to itself as <name>.bak-skillcap.
The files must be UTF-8 (tools/convert_cfg_to_utf8.py converts old KOI8-R ones).

Usage:
    tools/migrate_cfg_skill_cap.py --cfg /path/to/server/lib/cfg [--src lib/cfg] [--dry-run]
"""

import argparse
import re
import shutil
import sys
from pathlib import Path

BACKUP_SUFFIX = ".bak-skillcap"
HEADER_START = "<skill_cap> - "
REMORT_HEADER = re.compile(r"[ \t]*skill_cap start_cap / increment:\n[ \t]*the per-character skill cap is[^\n]*\n")
REMORT_HEADER_NOTE = "    The skill cap (start + remort_increment * remorts) is set in skills.xml, <skill_cap>.\n"
REMORT_LINE = re.compile(r"[ \t]*<skill_cap\b[^>]*/>[ \t]*\n")


class MigrationError(Exception):
    pass


def read(path):
    try:
        return path.read_bytes().decode("utf-8")
    except UnicodeDecodeError:
        raise MigrationError(f"{path}: not UTF-8 -- convert it first (tools/convert_cfg_to_utf8.py)")


def attr(tag, name):
    m = re.search(r'\b' + name + r'="([^"]*)"', tag)
    return m.group(1) if m else None


def write(path, text, dry_run, changes):
    changes.append(str(path))
    if dry_run:
        return
    backup = path.with_name(path.name + BACKUP_SUFFIX)
    if path.exists() and not backup.exists():
        shutil.copy2(path, backup)
    path.write_bytes(text.encode("utf-8"))


def server_remort_cap(remort_text):
    """(start, increment) from the server's remort.xml <skill_cap>, or None when it has none."""
    m = re.search(r"<skill_cap\b[^>]*/>", remort_text)
    if not m:
        return None
    return attr(m.group(0), "start_cap"), attr(m.group(0), "increment")


def source_parts(src_skills):
    """The header description and the <skill_cap> block of the repository's skills.xml."""
    text = read(src_skills)
    a = text.find(HEADER_START)
    b = text.find("-->", a)
    if a < 0 or b < 0:
        raise MigrationError(f"{src_skills}: the <skill_cap> description is not in the header")
    header = text[a:b]
    # the block itself, not its mention in the header comment: search after the root tag
    root = text.find("<skills>")
    m = re.compile(r"[ \t]*<skill_cap\b.*?</skill_cap>[ \t]*\n", re.S).search(text, max(root, 0))
    if not m:
        raise MigrationError(f"{src_skills}: no <skill_cap> block")
    return header, m.group(0)


def migrate_skills(cfg, src, cap, dry_run, changes):
    path = cfg / "skills.xml"
    text = read(path)
    if "<skill_cap" in text:
        print(f"{path}: already has <skill_cap>, left alone")
        return
    header, block = source_parts(src / "skills.xml")
    if cap:
        start, increment = cap
        if start:
            block = re.sub(r'(<skill_cap\b[^>]*\bstart=")[^"]*"', r'\g<1>' + start + '"', block, count=1)
        if increment:
            block = re.sub(r'(<skill_cap\b[^>]*\bremort_increment=")[^"]*"', r'\g<1>' + increment + '"',
                           block, count=1)
    root = text.find("<skills>")
    if root < 0:
        raise MigrationError(f"{path}: no <skills> root")
    comment_end = text.rfind("-->", 0, root)
    if comment_end >= 0 and HEADER_START not in text:
        text = text[:comment_end] + "\n" + header + text[comment_end:]
        root = text.find("<skills>")
    insert_at = root + len("<skills>\n")
    text = text[:insert_at] + block + text[insert_at:]
    write(path, text, dry_run, changes)
    print(f"{path}: <skill_cap> added" + (f" (start={cap[0]}, remort_increment={cap[1]} from remort.xml)" if cap else ""))


def migrate_remort(cfg, dry_run, changes):
    path = cfg / "remort.xml"
    text = read(path)
    new = REMORT_LINE.sub("", text, count=1)
    if REMORT_HEADER.search(new):
        new = REMORT_HEADER.sub(REMORT_HEADER_NOTE, new, count=1)
    if new == text:
        print(f"{path}: no <skill_cap>, left alone")
        return
    write(path, new, dry_run, changes)
    print(f"{path}: <skill_cap> removed")


def migrate_scheme(cfg, src, dry_run, changes):
    path = cfg / "remort.scheme"
    source = read(src / "remort.scheme")
    if path.exists() and read(path) == source:
        print(f"{path}: up to date")
        return
    write(path, source, dry_run, changes)
    print(f"{path}: replaced by {src / 'remort.scheme'}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--cfg", required=True, type=Path, help="the server's lib/cfg directory")
    parser.add_argument("--src", default=Path(__file__).resolve().parent.parent / "lib" / "cfg", type=Path,
                        help="the repository's lib/cfg (the source of the new block)")
    parser.add_argument("--dry-run", action="store_true", help="report what would change, write nothing")
    args = parser.parse_args()

    changes = []
    try:
        remort_path = args.cfg / "remort.xml"
        cap = server_remort_cap(read(remort_path)) if remort_path.exists() else None
        migrate_skills(args.cfg, args.src, cap, args.dry_run, changes)
        if remort_path.exists():
            migrate_remort(args.cfg, args.dry_run, changes)
        migrate_scheme(args.cfg, args.src, args.dry_run, changes)
    except MigrationError as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    if args.dry_run:
        print(f"dry run: {len(changes)} file(s) would change")
    return 0


if __name__ == "__main__":
    sys.exit(main())
