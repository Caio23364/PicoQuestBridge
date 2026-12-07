#!/usr/bin/env python3
import glob
import os
import re
import shutil
import subprocess
import sys
import tempfile


def find_sdk() -> str:
    for key in ("ANDROID_SDK_ROOT", "ANDROID_HOME"):
        value = os.environ.get(key)
        if value and os.path.isdir(value):
            return value
    for cand in (
        os.path.join(os.environ.get("LOCALAPPDATA", ""), "Android", "Sdk"),
        "/opt/android-sdk",
        os.path.expanduser("~/Android/Sdk"),
    ):
        if os.path.isdir(cand):
            return cand
    raise RuntimeError("Android SDK not found")


def _natural_key(path: str):
    parts = re.split(r"(\d+)", path)
    return [int(p) if p.isdigit() else p.lower() for p in parts]


def latest(paths):
    paths = sorted(paths, key=_natural_key)
    if not paths:
        raise RuntimeError("required SDK component missing")
    return paths[-1]


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: build_helpers.py <src_dir> <out.dex>", file=sys.stderr)
        return 2

    src_dir, out_dex = sys.argv[1], sys.argv[2]
    sdk = find_sdk()
    android_jar = latest(glob.glob(os.path.join(sdk, "platforms", "android-*", "android.jar")))
    d8_name = "d8.bat" if os.name == "nt" else "d8"
    d8 = latest(glob.glob(os.path.join(sdk, "build-tools", "*", d8_name)))
    javac = shutil.which("javac")
    if javac is None:
        java_home = os.environ.get("JAVA_HOME")
        if java_home:
            javac = os.path.join(java_home, "bin", "javac")
    if javac is None:
        raise RuntimeError("javac not found")

    sources = glob.glob(os.path.join(src_dir, "**", "*.java"), recursive=True)
    if not sources:
        print("error: no helper sources", file=sys.stderr)
        return 1

    work = tempfile.mkdtemp(prefix="pqb_helpers_")
    try:
        classes = os.path.join(work, "classes")
        os.makedirs(classes)
        subprocess.check_call([javac, "--release", "8", "-Xlint:-options", "-cp", android_jar, "-d", classes] + sources)
        class_files = glob.glob(os.path.join(classes, "**", "*.class"), recursive=True)
        dex_out = os.path.join(work, "dex")
        os.makedirs(dex_out)
        subprocess.check_call([d8, "--min-api", "29", "--lib", android_jar, "--output", dex_out] + class_files)
        os.makedirs(os.path.dirname(os.path.abspath(out_dex)), exist_ok=True)
        shutil.copyfile(os.path.join(dex_out, "classes.dex"), out_dex)
    finally:
        shutil.rmtree(work, ignore_errors=True)

    print(f"wrote {out_dex}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
