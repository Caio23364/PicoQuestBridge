#!/usr/bin/env python3
"""Compile PicoQuestBridge Vulkan GLSL 450 upscaler shaders into C++ SPIR-V header.

Compiles fullscreen_tri.vert and both USE_ARRAY=0 and USE_ARRAY=1 variants of
sgsr_v1.frag, fsr1_easu.frag, fsr1_rcas.frag, and color_blit.frag (9 SPIR-V
blobs total), optimizes them with spirv-opt -O, validates them with spirv-val,
and emits native/openxr_layer/vk_upscaler_shaders.hpp.
"""

from __future__ import annotations

import argparse
import os
import platform
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from dataclasses import dataclass
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Tuple


SPIRV_MAGIC = 0x07230203


@dataclass(frozen=True)
class ShaderSpec:
    symbol: str
    filename: str
    stage: str
    defines: Tuple[str, ...] = ()


SHADER_SPECS: Tuple[ShaderSpec, ...] = (
    ShaderSpec("kFullscreenTriVertSpv", "fullscreen_tri.vert", "vert"),
    ShaderSpec("kSgsrV1Frag2dSpv", "sgsr_v1.frag", "frag", ("USE_ARRAY=0",)),
    ShaderSpec("kSgsrV1FragArraySpv", "sgsr_v1.frag", "frag", ("USE_ARRAY=1",)),
    ShaderSpec("kFsr1EasuFrag2dSpv", "fsr1_easu.frag", "frag", ("USE_ARRAY=0",)),
    ShaderSpec("kFsr1EasuFragArraySpv", "fsr1_easu.frag", "frag", ("USE_ARRAY=1",)),
    ShaderSpec("kFsr1RcasFrag2dSpv", "fsr1_rcas.frag", "frag", ("USE_ARRAY=0",)),
    ShaderSpec("kFsr1RcasFragArraySpv", "fsr1_rcas.frag", "frag", ("USE_ARRAY=1",)),
    ShaderSpec("kColorBlitFrag2dSpv", "color_blit.frag", "frag", ("USE_ARRAY=0",)),
    ShaderSpec("kColorBlitFragArraySpv", "color_blit.frag", "frag", ("USE_ARRAY=1",)),
)


def _exe_name(base: str) -> str:
    return f"{base}.exe" if os.name == "nt" else base


def _host_tag() -> str:
    sys_name = platform.system().lower()
    if sys_name == "windows":
        return "windows-x86_64"
    if sys_name == "darwin":
        return "darwin-x86_64"
    return "linux-x86_64"


def _unescape_java_properties(value: str) -> str:
    """Unescape common Java .properties backslash sequences (e.g. C\\:\\\\Users)."""
    out: List[str] = []
    i = 0
    n = len(value)
    while i < n:
        ch = value[i]
        if ch == "\\" and i + 1 < n:
            nxt = value[i + 1]
            if nxt in ("\\", ":", "=", " "):
                out.append(nxt)
                i += 2
                continue
        out.append(ch)
        i += 1
    return "".join(out)


def _parse_local_properties(repo_root: Path) -> Dict[str, str]:
    props: Dict[str, str] = {}
    props_path = repo_root / "local.properties"
    if not props_path.is_file():
        return props
    for raw_line in props_path.read_text(encoding="utf-8", errors="ignore").splitlines():
        line = raw_line.strip()
        if not line or line.startswith("#") or line.startswith("!"):
            continue
        if "=" not in line:
            continue
        key, val = line.split("=", 1)
        props[key.strip()] = _unescape_java_properties(val.strip())
    return props


def _version_sort_key(path: Path) -> Tuple[int, ...]:
    nums = re.findall(r"\d+", path.name)
    return tuple(int(x) for x in nums) if nums else (0,)


def _candidate_tool_dirs(repo_root: Path) -> List[Path]:
    dirs: List[Path] = []
    host = _host_tag()

    def add_ndk_dir(ndk_path: Optional[str]) -> None:
        if not ndk_path:
            return
        p = Path(ndk_path)
        shader_dir = p / "shader-tools" / host
        if shader_dir.is_dir():
            dirs.append(shader_dir)

    def add_sdk_dir(sdk_path: Optional[str]) -> None:
        if not sdk_path:
            return
        sdk = Path(sdk_path)
        ndk_root = sdk / "ndk"
        if ndk_root.is_dir():
            versions = sorted(
                (p for p in ndk_root.iterdir() if p.is_dir()),
                key=_version_sort_key,
                reverse=True,
            )
            for ver_dir in versions:
                add_ndk_dir(str(ver_dir))
        ndk_bundle = sdk / "ndk-bundle"
        if ndk_bundle.is_dir():
            add_ndk_dir(str(ndk_bundle))

    # 1. Explicit NDK environment variables.
    for env_key in ("ANDROID_NDK_HOME", "ANDROID_NDK_ROOT", "NDK_HOME"):
        add_ndk_dir(os.environ.get(env_key))

    # 2. local.properties (ndk.dir / sdk.dir).
    props = _parse_local_properties(repo_root)
    add_ndk_dir(props.get("ndk.dir"))
    add_sdk_dir(props.get("sdk.dir"))

    # 3. Android SDK environment variables.
    for env_key in ("ANDROID_HOME", "ANDROID_SDK_ROOT"):
        add_sdk_dir(os.environ.get(env_key))

    # 4. Vulkan SDK fallback.
    vulkan_sdk = os.environ.get("VULKAN_SDK")
    if vulkan_sdk:
        vk_bin = Path(vulkan_sdk) / "Bin"
        if vk_bin.is_dir():
            dirs.append(vk_bin)
        vk_bin_lower = Path(vulkan_sdk) / "bin"
        if vk_bin_lower.is_dir():
            dirs.append(vk_bin_lower)

    # Deduplicate while preserving discovery priority.
    seen = set()
    unique_dirs: List[Path] = []
    for d in dirs:
        resolved = d.resolve()
        if resolved not in seen:
            seen.add(resolved)
            unique_dirs.append(resolved)
    return unique_dirs


def _find_tool(name: str, search_dirs: Sequence[Path]) -> Optional[Path]:
    exe = _exe_name(name)
    for d in search_dirs:
        candidate = d / exe
        if candidate.is_file():
            return candidate
    in_path = shutil.which(name) or shutil.which(exe)
    return Path(in_path) if in_path else None


def _run_tool(cmd: Sequence[str]) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        list(cmd),
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        check=False,
    )


def _compile_one(
    spec: ShaderSpec,
    shader_dir: Path,
    tmp_dir: Path,
    glslc: Path,
    spirv_opt: Optional[Path],
    spirv_val: Optional[Path],
    verify: bool,
) -> List[int]:
    src_path = shader_dir / spec.filename
    if not src_path.is_file():
        raise FileNotFoundError(f"Missing shader source: {src_path}")

    raw_spv = tmp_dir / f"{spec.symbol}.raw.spv"
    opt_spv = tmp_dir / f"{spec.symbol}.opt.spv"

    glslc_cmd = [
        str(glslc),
        "--target-env=vulkan1.0",
        f"-fshader-stage={spec.stage}",
        "-O",
    ]
    for define in spec.defines:
        glslc_cmd.append(f"-D{define}")
    glslc_cmd.extend(["-o", str(raw_spv), str(src_path)])

    res = _run_tool(glslc_cmd)
    if res.returncode != 0:
        raise RuntimeError(
            f"glslc failed for {spec.symbol} ({spec.filename}):\n"
            f"{res.stdout}{res.stderr}".strip()
        )

    final_spv = raw_spv
    if spirv_opt is not None:
        opt_cmd = [str(spirv_opt), "-O", str(raw_spv), "-o", str(opt_spv)]
        opt_res = _run_tool(opt_cmd)
        if opt_res.returncode != 0:
            raise RuntimeError(
                f"spirv-opt failed for {spec.symbol}:\n"
                f"{opt_res.stdout}{opt_res.stderr}".strip()
            )
        final_spv = opt_spv

    if spirv_val is not None:
        val_cmd = [str(spirv_val), "--target-env", "vulkan1.0", str(final_spv)]
        val_res = _run_tool(val_cmd)
        if val_res.returncode != 0:
            raise RuntimeError(
                f"spirv-val failed for {spec.symbol}:\n"
                f"{val_res.stdout}{val_res.stderr}".strip()
            )
    elif verify:
        raise RuntimeError("spirv-val was not found, cannot satisfy --verify")

    data = final_spv.read_bytes()
    if len(data) == 0 or (len(data) % 4) != 0:
        raise RuntimeError(f"Invalid SPIR-V byte length ({len(data)}) for {spec.symbol}")

    words = list(struct.unpack(f"<{len(data) // 4}I", data))
    if words[0] != SPIRV_MAGIC:
        raise RuntimeError(
            f"Invalid SPIR-V magic 0x{words[0]:08x} for {spec.symbol} "
            f"(expected 0x{SPIRV_MAGIC:08x})"
        )
    return words


def _format_header(compiled: Sequence[Tuple[ShaderSpec, List[int]]]) -> str:
    lines: List[str] = [
        "// Auto-generated by tools/compile_shaders.py — DO NOT EDIT MANUALLY.",
        "// Contains Vulkan 1.0 SPIR-V binaries for PicoQuestBridge upscaler shaders.",
        "#pragma once",
        "",
        "#include <cstddef>",
        "#include <cstdint>",
        "",
        "namespace pqb::shaders {",
        "",
    ]

    for spec, words in compiled:
        defines_note = f" [{', '.join(spec.defines)}]" if spec.defines else ""
        lines.append(
            f"// {spec.filename}{defines_note} ({len(words)} words / {len(words) * 4} bytes)"
        )
        lines.append(f"inline constexpr uint32_t {spec.symbol}[{len(words)}] = {{")
        for i in range(0, len(words), 8):
            chunk = ", ".join(f"0x{w:08x}u" for w in words[i : i + 8])
            lines.append(f"    {chunk},")
        lines.append("};")
        lines.append("")

    lines.append("}  // namespace pqb::shaders")
    lines.append("")
    return "\n".join(lines)


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(
        description="Compile PicoQuestBridge GLSL 450 shaders to vk_upscaler_shaders.hpp."
    )
    parser.add_argument(
        "--verify",
        action="store_true",
        help="Require spirv-val validation on every compiled SPIR-V module.",
    )
    args = parser.parse_args(argv)

    repo_root = Path(__file__).resolve().parent.parent
    shader_dir = repo_root / "native" / "openxr_layer" / "shaders"
    out_header = repo_root / "native" / "openxr_layer" / "vk_upscaler_shaders.hpp"

    search_dirs = _candidate_tool_dirs(repo_root)
    glslc = _find_tool("glslc", search_dirs)
    spirv_opt = _find_tool("spirv-opt", search_dirs)
    spirv_val = _find_tool("spirv-val", search_dirs)

    if glslc is None:
        print(
            "ERROR: Could not locate glslc. Set ANDROID_NDK_HOME, ANDROID_HOME, "
            "or sdk.dir/ndk.dir in local.properties, or add glslc to PATH.",
            file=sys.stderr,
        )
        return 1

    print(f"Using glslc:     {glslc}")
    print(f"Using spirv-opt: {spirv_opt if spirv_opt else '(not found, skipping -O)'}")
    print(f"Using spirv-val: {spirv_val if spirv_val else '(not found)'}")

    if args.verify and spirv_val is None:
        print("ERROR: --verify requested but spirv-val was not found.", file=sys.stderr)
        return 1

    compiled: List[Tuple[ShaderSpec, List[int]]] = []
    with tempfile.TemporaryDirectory(prefix="pqb_shaders_") as tmp:
        tmp_dir = Path(tmp)
        for spec in SHADER_SPECS:
            words = _compile_one(
                spec=spec,
                shader_dir=shader_dir,
                tmp_dir=tmp_dir,
                glslc=glslc,
                spirv_opt=spirv_opt,
                spirv_val=spirv_val,
                verify=args.verify,
            )
            compiled.append((spec, words))
            status = "OK (validated)" if spirv_val else "OK"
            defs = f" ({', '.join(spec.defines)})" if spec.defines else ""
            print(
                f"  [{status}] {spec.symbol:<24} <- {spec.filename}{defs} "
                f"({len(words)} words, {len(words) * 4} bytes)"
            )

    header_text = _format_header(compiled)
    out_header.write_text(header_text, encoding="utf-8", newline="\n")
    print(f"Generated {out_header} ({len(compiled)} SPIR-V modules).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
