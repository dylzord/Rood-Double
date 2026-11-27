# Third-party implementation references

The project's original contributions, including original modifications to adapted implementations, are
dedicated to the public domain under **CC0 1.0 Universal (CC0-1.0)**, except where otherwise noted and
only to the extent the project contributors hold the relevant rights; see [LICENSE](LICENSE) and the
[project licensing notice](README.md#license). Upstream material retains its respective license,
public-domain dedication and required notices. These notices preserve provenance and do not revoke
upstream permissions or grant rights held by the original game's rights holders.

## Android disc media conversion

Rood Double invokes a separate executable built from [FFmpeg 8.1.3](https://ffmpeg.org/releases/ffmpeg-8.1.3.tar.xz)
under LGPL 2.1 or later with [libaom 3.13.1](https://aomedia.googlesource.com/aom/+/refs/tags/v3.13.1)
under its BSD license and patent license. The APK includes their notices.
The staged Android release includes the source archives alongside the APK in
`release/<version>/`.
`Native/Android/BuildMediaTools.ps1` and `Native/Android/build_ffmpeg.sh`
record the build configuration for the unmodified upstream sources.

## rood-boi battle AI counterparts

The owned [AI planning primitives](Native/Game/src/Battle/Ai/PlanningPrimitives.cpp)
and [AI decision primitives](Native/Game/src/Battle/Ai/DecisionPrimitives.cpp)
along with [actor commands](Native/Game/src/Battle/Ai/ActorCommands.cpp),
[navigation primitives](Native/Game/src/Battle/Ai/NavigationPrimitives.cpp) and
[terrain height decoding](Native/Game/src/Field/TerrainHeight.cpp)
and the [engagement lifecycle](Native/Game/src/Battle/Ai/Engagement.cpp)
and [actor cleanup](Native/Game/src/Battle/Ai/ActorCleanup.cpp)
adapt the C counterparts in `pc/src/battle_helpers.c`,
`pc/src/battle_movement.c`, `pc/src/battle_gte.c`, `pc/src/actor_cleanup.c` and
`pc/src/actor_update.c` from
[rood-boi](https://github.com/noprompt/rood-boi), reference revision
`3be5ba38b008cad919a2b1ca196432c8d4817335`.

These reference implementations are dedicated to the public domain under
**CC0 1.0 Universal**; see the read-only
[reference license](resources/rood-boi/LICENSE) and
[CC0 legal code](https://creativecommons.org/publicdomain/zero/1.0/legalcode).
The native implementations use typed host structures rather than the donor's
guest-memory accessors. Original game symbols and assembly paths are recorded
above the implementations for independent behavior checks and future upstream
comparison.

## rood-boi Vulkan rendering and lighting

The Vulkan device, resource, command, pipeline and readback implementation in
`Native/Engine/src/Render/Vulkan/Upstream/vk_core.c` and the NRD integration in
`vk_nrd.cpp` adapt `pc/src/vk_core.{c,h}` and `pc/src/vk_nrd.{cpp,h}` from
[rood-boi revision 09a76bf8e78b87bd34a4104f91567d07c48e8609](https://github.com/noprompt/rood-boi/tree/09a76bf8e78b87bd34a4104f91567d07c48e8609).
The fullscreen and FXAA shaders are copied from that revision; the mesh bridge,
ray tracing, bilateral filter, volumetric integration and composition shaders
adapt its rendering contracts and lighting techniques to VS-native's native
types. Numeric fixture placements and prefab defaults are imported by
`tools/render/import_lighting.py` from `lighting/default/generated` and
`pc/assets/prefabs`; no original game data is imported.

The ordered integer presentation rasterizer, overlay/display shaders, retained
framebuffer snapshots and Vulkan window presenter are VS-native implementations.

These upstream sources are CC0; the license is preserved at
`Native/Engine/src/Render/Vulkan/Upstream/LICENSE`. The small host changes can
be reapplied with `tools/render/adapt_upstream.py`. The upstream checkout is
only needed to update imported sources, not to build or run the port.

NVIDIA NRD 4.18.0 is downloaded at commit
`7033ffbc48dbd74713194555abc13da8d7de4bcb` with a verified archive hash by
`tools/render/nrd/CMakeLists.txt`. It retains the NVIDIA RTX SDKs license; it
is not covered by this project's CC0 dedication. ShaderMake retains its own
license and third-party notices. Their license files are copied into each
build's `licenses` directory and included by the release packaging script.
NRD shaders are compiled to SPIR-V and embedded in the static library; an
NVIDIA GPU is not required to run NRD. Vulkan headers and glslang remain
build dependencies supplied through vcpkg.

## Native math comparison

The [packed tile distance](Native/Engine/src/Core/Math/TileDistance.cpp) and shared
wide-to-short normalization behavior were checked against `pc/src/battle_movement.c`
and `pc/src/boot_sdk.c` at the same pinned rood-boi revision and CC0 dedication.
Existing native math implementations are reused for compatibility symbols rather
than importing a second guest-memory/GTE-register implementation.
