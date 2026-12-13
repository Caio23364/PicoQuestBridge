#!/usr/bin/env python3
import os
import shutil
import sys
import tempfile

import lief


def main() -> int:
    if len(sys.argv) < 3:
        print("usage: patch_soname.py <file.so> <new_soname> [old_needed=new_needed ...]", file=sys.stderr)
        return 2

    path, soname = sys.argv[1], sys.argv[2]
    needed_map = {}
    for pair in sys.argv[3:]:
        if "=" not in pair:
            print(f"error: invalid needed mapping {pair}", file=sys.stderr)
            return 2
        old, new = pair.split("=", 1)
        needed_map[old] = new

    binary = lief.parse(path)
    if binary is None:
        print(f"error: cannot parse {path}", file=sys.stderr)
        return 1

    entry = binary.get(lief.ELF.DynamicEntry.TAG.SONAME)
    if entry is None:
        print(f"error: {path} has no SONAME", file=sys.stderr)
        return 1
    entry.name = soname

    patched = 0
    for dyn in binary.dynamic_entries:
        if dyn.tag == lief.ELF.DynamicEntry.TAG.NEEDED and dyn.name in needed_map:
            print(f"{path}: NEEDED {dyn.name} -> {needed_map[dyn.name]}")
            dyn.name = needed_map[dyn.name]
            patched += 1

    abs_path = os.path.abspath(path)
    parent_dir = os.path.dirname(abs_path)
    base_name = os.path.basename(abs_path)
    fd, tmp_path = tempfile.mkstemp(prefix=f".{base_name}.", suffix=".tmp", dir=parent_dir)
    os.close(fd)
    try:
        binary.write(tmp_path)
        shutil.copymode(abs_path, tmp_path)
        os.replace(tmp_path, abs_path)
    finally:
        if os.path.exists(tmp_path):
            os.remove(tmp_path)

    print(f"{path}: SONAME -> {soname} (needed patched: {patched})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
