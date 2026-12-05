#!/usr/bin/env python3
import shutil
import sys

import lief


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: patch_soname.py <file.so> <new_soname>", file=sys.stderr)
        return 2

    path, soname = sys.argv[1], sys.argv[2]
    binary = lief.parse(path)
    if binary is None:
        print(f"error: cannot parse {path}", file=sys.stderr)
        return 1

    entry = binary.get(lief.ELF.DynamicEntry.TAG.SONAME)
    if entry is None:
        print(f"error: {path} has no SONAME", file=sys.stderr)
        return 1

    entry.name = soname
    binary.write(path)
    print(f"{path}: SONAME -> {soname}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
