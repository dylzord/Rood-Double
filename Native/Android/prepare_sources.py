"""Project the Win32 legacy ABI onto Android without editing desktop sources."""
import argparse
from pathlib import Path
import re
import xml.etree.ElementTree as ET

parser = argparse.ArgumentParser()
parser.add_argument('native', type=Path)
parser.add_argument('output', type=Path)
args = parser.parse_args()

# The legacy sources use Windows long (32 bits) for hardware registers, file
# layouts, packet words and decoded data. AArch64 Linux uses 64-bit long.
# Preserve comments, literals, long long, and long double. Rename the legacy
# alias so it can coexist with Android's BSD u_long from sys/types.h.
tokens = re.compile(r'//[^\n]*|/\*[\s\S]*?\*/|"(?:\\.|[^"\\])*"|'
                    r"'(?:\\.|[^'\\])*'|\blong\s+(?:long|double)\b|\b(?:u_long|long)\b")

excluded = {'GameFiber.cpp', 'CrashHandler.cpp', 'vk_nrd.cpp', 'Device.cpp',
            'RenderBenchmark.cpp'}
projects = ('Engine', 'Content', 'Game')
sources = []
for name in projects:
    folder = args.native / name
    for item in ET.parse(folder / f'VS.{name}.vcxproj').iterfind('.//{*}ClCompile'):
        if 'Include' not in item.attrib:
            continue
        path = Path(item.attrib['Include'].replace('\\', '/'))
        if path.name in excluded:
            continue
        sources.append(f'${{ROOD_NATIVE}}/{name}/{path.as_posix()}')
    for src in folder.rglob('*'):
        if src.suffix not in ('.c', '.cpp', '.h', '.hpp', '.inc', '.inl'):
            continue
        if src.name in excluded:
            continue
        key = src.relative_to(args.native)
        copy = args.output / key
        data = src.read_text(encoding='utf-8-sig')
        if src.name == 'LibGpu.h':
            data = re.sub(r'^ +(?:unsigned )?long:.*\n', '', data, flags=re.M)
            data = data.replace('#include <type_traits>', 'extern "C++" {\n#include <type_traits>')
            end = data.rindex('#endif')
            data = data[:end] + '}\n' + data[end:]
        if src.name == 'GameFiber.hpp':
            data = data.replace('__stdcall ', '')
        if src.name == 'FrameTiming.h':
            data = data.replace('#include <chrono>', 'extern "C++" {\n#include <chrono>\n}')
        if src.name in ('PageSpace.cpp', 'PixelSpan.hpp'):
            data = data.replace('#include <emmintrin.h>', '#include "ArmSimd.hpp"')
        if src.name == 'Hud.c':
            data = '#include "StatusPanel.h"\n' + data
            for anchor, replacement in (
                ('if (!(Battle_lowerScreenUiState & 2)',
                 'if (!Rood_HudMoved() && !(Battle_lowerScreenUiState & 2)'),
                ('    Battle_DrawHudStatGauge(0, actor->currentHp, actor->maxHp);',
                 '    if (Rood_HudMoved()) return;\n\n'
                 '    Battle_DrawHudStatGauge(0, actor->currentHp, actor->maxHp);'),
            ):
                assert data.count(anchor) == 1
                data = data.replace(anchor, replacement)
        if src.name not in ('SaveStore.cpp', 'VulkanRenderer.cpp',
                            'VulkanSwapchain.cpp') and 'Vulkan' not in key.parts:
            data = tokens.sub(lambda m: {'long': 'int', 'u_long': 'vs_u_long'}.get(m[0], m[0]), data)
        copy.parent.mkdir(parents=True, exist_ok=True)
        if not copy.exists() or copy.read_text(encoding='utf-8') != data:
            copy.write_text(data, encoding='utf-8', newline='\n')

manifest = 'set(ROOD_SOURCES\n' + ''.join(f'  "{s}"\n' for s in sources) + ')\n'
source_list = args.output / 'sources.cmake'
if not source_list.is_file() or source_list.read_text(encoding='utf-8') != manifest:
    source_list.write_text(manifest, encoding='utf-8')
