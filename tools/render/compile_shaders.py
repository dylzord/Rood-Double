"""Compile the Vulkan shader set to embedded SPIR-V; no runtime SDK required."""

import argparse
import hashlib
import struct
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "Native/Engine/shaders"
OUTPUT = ROOT / "build/renderer/generated"
COMPILER = ROOT / "vcpkg_installed/x64-windows/tools/glslang/glslangValidator.exe"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--android", action="store_true")
    parser.add_argument("--compiler", type=Path, default=COMPILER)
    parser.add_argument("--output", type=Path, default=OUTPUT)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    digest = hashlib.sha256()
    for path in sorted(SOURCE.iterdir()):
        digest.update(path.read_bytes())
    digest.update(Path(__file__).read_bytes())
    digest.update(str((args.android, args.compiler)).encode())
    key = digest.hexdigest()
    stamp = args.output / "shader-key.txt"
    header_path = args.output / "vk_shaders.h"
    digest_path = args.output / "vk_shaders_digest.h"
    if stamp.exists() and stamp.read_text() == key and header_path.exists() and digest_path.exists():
        return
    shaders = [
        (p, p.name.replace(".", "_"), [])
        for p in sorted(SOURCE.iterdir())
        if p.suffix in (".vert", ".frag", ".comp")
    ]
    if args.android:
        shaders = [
            (SOURCE / "raster.comp", "raster_comp", ["-DRASTER_MOBILE=1"]),
            (SOURCE / "display.comp", "display_comp", []),
            (SOURCE / "vram.comp", "vram_comp", []),
            (SOURCE / "vram_display.comp", "vram_display_comp", []),
        ]
    else:
        shaders = [shader for shader in shaders if not shader[1].startswith("vram_")]
        shaders.append((SOURCE / "trace.comp", "trace_rt_comp", ["-DHARDWARE_RT=1"]))
    header = ["#pragma once", "#include <stdint.h>"]
    for source, name, options in shaders:
        output = args.output / (name + ".spv")
        subprocess.run(
            [
                str(args.compiler),
                *(["--target-env=vulkan1.1", "-O"] if args.android else
                  ["-V", "--target-env", "vulkan1.3"]),
                "-I" + str(SOURCE),
                *options,
                str(source),
                "-o",
                str(output),
            ],
            check=True,
        )
        data = output.read_bytes()
        words = struct.unpack("<" + "I" * (len(data) // 4), data)
        header.append(
            "static const uint32_t vk_spv_"
            + name
            + "[] = {\n"
            + ",".join(hex(w) for w in words)
            + "\n};"
        )
        header.append(
            "static const size_t vk_spv_"
            + name
            + "_size = sizeof(vk_spv_"
            + name
            + ");"
        )
    header_path.write_text("\n".join(header) + "\n")
    digest_path.write_text(
        '#define VK_SHADERS_DIGEST "' + key + '"\n'
    )
    stamp.write_text(key)


if __name__ == "__main__":
    main()
