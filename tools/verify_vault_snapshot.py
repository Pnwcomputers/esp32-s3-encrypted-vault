#!/usr/bin/env python3
"""Compare two OFFLINE encrypted vault directory trees without writing data.

This is a byte-level preflight, not an authenticated vault reader, copy
utility, raw-media imager or migration engine. Use read-only mounts.
"""
import argparse
import hashlib
import os
from pathlib import Path
import stat
import sys


class SnapshotError(Exception):
    """Unsupported or unstable offline snapshot."""


def stamp(info):
    return (info.st_dev, info.st_ino, info.st_size, info.st_mtime_ns, info.st_ctime_ns)


def digest_file(path, before):
    flags = os.O_RDONLY | getattr(os, "O_BINARY", 0) | getattr(os, "O_NOFOLLOW", 0)
    fd = os.open(path, flags)
    with os.fdopen(fd, "rb") as stream:
        opened = os.fstat(stream.fileno())
        if not stat.S_ISREG(opened.st_mode) or stamp(before) != stamp(opened):
            raise SnapshotError("file changed before reading")
        digest = hashlib.sha256()
        total = 0
        while True:
            block = stream.read(1024 * 1024)
            if not block:
                break
            digest.update(block)
            total += len(block)
        after = os.fstat(stream.fileno())
        if total != before.st_size or stamp(before) != stamp(after):
            raise SnapshotError("file changed while reading")
    if stamp(before) != stamp(path.lstat()):
        raise SnapshotError("file changed after reading")
    return total, digest.hexdigest()


def checked_root(path):
    root = Path(path)
    if not stat.S_ISDIR(root.lstat().st_mode):
        raise SnapshotError("root must be a directory, not a symbolic link")
    return root.resolve(strict=True)


def inventory(root):
    entries = {}
    observed = {}
    stack = [root]
    while stack:
        parent = stack.pop()
        before = parent.lstat()
        if not stat.S_ISDIR(before.st_mode):
            raise SnapshotError("non-directory encountered")
        rel = parent.relative_to(root).as_posix()
        if rel != ".":
            entries[rel] = ("directory",)
        observed[parent] = stamp(before)
        for child in parent.iterdir():
            info = child.lstat()
            rel = child.relative_to(root).as_posix()
            if stat.S_ISDIR(info.st_mode):
                stack.append(child)
            elif stat.S_ISREG(info.st_mode):
                size, digest = digest_file(child, info)
                entries[rel] = ("file", size, digest)
                observed[child] = stamp(info)
            else:
                raise SnapshotError("symbolic links and special files are not supported")
    # Detect common concurrent changes; cannot provide atomic snapshot
    # semantics on live or adversarial mounts.
    for path, previous in observed.items():
        if previous != stamp(path.lstat()):
            raise SnapshotError("tree changed during inventory")
    return entries


def compare(source, copy):
    source = checked_root(source)
    copy = checked_root(copy)
    if source.samefile(copy) or source in copy.parents or copy in source.parents:
        raise SnapshotError("source and copy must be distinct, non-nested trees")
    original = inventory(source)
    replica = inventory(copy)
    if inventory(source) != original:
        raise SnapshotError("source changed between inventories")
    missing = original.keys() - replica.keys()
    extra = replica.keys() - original.keys()
    changed = {p for p in original.keys() & replica.keys() if original[p] != replica[p]}
    pending = sum(p.endswith((".tmp", ".bak", ".txn")) for p in original)
    required = sum(original.get(p, ("missing",))[0] != "file"
                   for p in ("vault.meta", "index.enc"))
    return {
        "files": sum(e[0] == "file" for e in original.values()),
        "bytes": sum(e[1] for e in original.values() if e[0] == "file"),
        "missing": len(missing), "extra": len(extra), "changed": len(changed),
        "pending": pending, "required_missing": required,
    }


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", help="offline source card's vault directory")
    parser.add_argument("copy", help="offline backup's matching vault directory")
    args = parser.parse_args(argv)
    try:
        result = compare(args.source, args.copy)
    except (OSError, SnapshotError) as exc:
        # Avoid exposing media paths and filenames in routine logs.
        print("ERROR:", str(exc) if isinstance(exc, SnapshotError) else type(exc).__name__,
              file=sys.stderr)
        return 1
    print("Files: {files}; bytes: {bytes}; missing: {missing}; extra: {extra}; "
          "changed: {changed}".format(**result))
    if any(result[k] for k in ("missing", "extra", "changed")):
        print("MISMATCH: encrypted directory trees differ")
        return 2
    print("MATCH: encrypted directory trees matched by path, type, size and SHA-256")
    if result["pending"] or result["required_missing"]:
        print("REVIEW REQUIRED: pending/backup records or missing metadata; "
              "do not start migration")
        return 3
    print("No listed preflight warnings. This is NOT authenticated data validation.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
