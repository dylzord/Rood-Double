#pragma once

#include <array>
#include <string_view>

namespace VS::Render {
// Defaults preserve the existing renderer. Individual enhancements are retained
// when the Vulkan master switch is turned off.
struct GraphicsSettings {
  bool vulkan = false;
  bool gpu_raster = true;
  bool perspective = true;
  bool dynamic_lights = true;
  bool shadows = true;
  bool global_illumination = true;
  bool nrd = true;
  bool ambient_occlusion = true;
  bool haze = true;
  bool fxaa = true;
  bool bloom = false;
  bool depth_of_field = false;
  bool tilt_shift = false;
};
struct GraphicsFeature {
  std::string_view key;
  std::string_view option;
  const wchar_t* label;
  bool GraphicsSettings::* member;
};
inline constexpr std::array kGraphicsFeatures{
    GraphicsFeature{"vulkan", "--vulkan", L"Vulkan rendering",
                    &GraphicsSettings::vulkan},
    GraphicsFeature{"gpu_raster", "--gpu-raster",
                    L"GPU drawing and presentation",
                    &GraphicsSettings::gpu_raster},
    GraphicsFeature{"perspective", "--perspective",
                    L"Perspective-correct textures",
                    &GraphicsSettings::perspective},
    GraphicsFeature{"dynamic_lights", "--dynamic-lights",
                    L"Dynamic fixture lights",
                    &GraphicsSettings::dynamic_lights},
    GraphicsFeature{"shadows", "--shadows", L"Soft shadows",
                    &GraphicsSettings::shadows},
    GraphicsFeature{"global_illumination", "--global-illumination",
                    L"Path-traced global illumination",
                    &GraphicsSettings::global_illumination},
    GraphicsFeature{"nrd", "--nrd", L"NRD denoising", &GraphicsSettings::nrd},
    GraphicsFeature{"ambient_occlusion", "--ambient-occlusion",
                    L"Ambient occlusion", &GraphicsSettings::ambient_occlusion},
    GraphicsFeature{"haze", "--haze", L"Volumetric haze",
                    &GraphicsSettings::haze},
    GraphicsFeature{"fxaa", "--fxaa", L"FXAA anti-aliasing",
                    &GraphicsSettings::fxaa},
    GraphicsFeature{"bloom", "--bloom", L"Bloom", &GraphicsSettings::bloom},
    GraphicsFeature{"depth_of_field", "--depth-of-field", L"Depth of field",
                    &GraphicsSettings::depth_of_field},
    GraphicsFeature{
        "tilt_shift", "--tilt-shift", L"Tilt-shift",
        &GraphicsSettings::tilt_shift}};  // NOLINT(whitespace/indent_namespace)
}  // namespace VS::Render
