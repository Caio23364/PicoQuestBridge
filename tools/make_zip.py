#!/usr/bin/env python3
import os
import sys
import zipfile


LF_TEXT_NAMES = {"updater-script", "update-binary", "module.prop"}
EXEC_NAMES = {"customize.sh", "post-fs-data.sh", "service.sh", "update-binary"}


def _needs_lf_normalization(arcname: str) -> bool:
    base = os.path.basename(arcname)
    return base.endswith(".sh") or base.endswith(".prop") or base in LF_TEXT_NAMES


def _write_entry(zf: zipfile.ZipFile, src_path: str, arcname: str) -> None:
    posix_arc = arcname.replace("\\", "/")
    base = os.path.basename(posix_arc)
    mode = 0o755 if (base.endswith(".sh") or base in EXEC_NAMES) else 0o644

    info = zipfile.ZipInfo.from_file(src_path, posix_arc)
    info.compress_type = zipfile.ZIP_DEFLATED
    info.create_system = 3  # Unix permissions
    info.external_attr = (0o100000 | mode) << 16

    with open(src_path, "rb") as fh:
        data = fh.read()
    if _needs_lf_normalization(posix_arc):
        data = data.replace(b"\r\n", b"\n")
    zf.writestr(info, data, compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)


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
                        rel = os.path.relpath(path, base_dir)
                        _write_entry(zf, path, rel)
            elif os.path.isfile(full):
                _write_entry(zf, full, entry)
            else:
                print(f"warning: missing {entry}", file=sys.stderr)

    print(f"wrote {out_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
