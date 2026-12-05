#!/usr/bin/env python3
import os
import sys
import zipfile


def main() -> int:
    if len(sys.argv) < 4:
        print("usage: make_zip.py <out.zip> <base_dir> <entry> [<entry> ...]", file=sys.stderr)
        return 2

    out_path, base_dir = sys.argv[1], sys.argv[2]
    entries = sys.argv[3:]

    if os.path.exists(out_path):
        os.remove(out_path)

    with zipfile.ZipFile(out_path, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for entry in entries:
            full = os.path.join(base_dir, entry)
            if os.path.isdir(full):
                for root, _dirs, files in os.walk(full):
                    for name in sorted(files):
                        path = os.path.join(root, name)
                        zf.write(path, os.path.relpath(path, base_dir))
            elif os.path.isfile(full):
                zf.write(full, entry)
            else:
                print(f"warning: missing {entry}", file=sys.stderr)

    print(f"wrote {out_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
