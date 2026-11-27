#include "Render/VulkanRenderer.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "Core/Log.hpp"
#include "Vulkan/Swapchain.hpp"
#include "Vulkan/Upstream/vk_core.h"
#ifndef ROOD_ANDROID
#include "Vulkan/Upstream/vk_nrd.h"
#endif
#include "vk_shaders.h"  // NOLINT(build/include_subdir): generated build header

namespace VS::Render {
namespace {
u64 renderer_generation = 0;
}
struct RasterGpuStorage {
  vk_buffer buffer{};
  u64 generation = renderer_generation;
  ~RasterGpuStorage() {
    if (vk.device && generation == renderer_generation)
      vk_buffer_destroy_later(&buffer);
  }
};
namespace {
template <class T>
T Info(VkStructureType type) {
  T value{};
  value.sType = type;
  return value;
}
void Require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}
struct Push {
  std::array<int, 4> size{};
  std::array<int, 4> flags{};
  std::array<float, 4> tuning{96, .65f, .00018f, 0};
};
#ifndef ROOD_ANDROID
struct CameraBuffer {
  SceneCamera camera;
  std::array<float, 4> eye{};
};
struct Node {
  std::array<float, 4> lo{}, hi{};
  std::array<u32, 4> links{};
};
static_assert(sizeof(SceneTriangle) == 208);
static_assert(sizeof(Node) == 48);

std::vector<Node> BuildBvh(std::vector<SceneTriangle>& triangles) {
  std::vector<Node> nodes;
  const auto build = [&](auto&& self, usize begin, usize end) -> u32 {
    const u32 index = static_cast<u32>(nodes.size());
    nodes.emplace_back();
    Node node{};
    node.lo.fill(std::numeric_limits<float>::max());
    node.hi.fill(-std::numeric_limits<float>::max());
    for (usize i = begin; i < end; ++i)
      for (const auto& v : triangles[i].vertices)
        for (int axis = 0; axis < 3; ++axis) {
          node.lo[axis] = std::min(node.lo[axis], v.position[axis] - .01f);
          node.hi[axis] = std::max(node.hi[axis], v.position[axis] + .01f);
        }
    if (end - begin <= 4) {
      node.links = {0, 0, static_cast<u32>(begin),
                    static_cast<u32>(end - begin)};
    } else {
      int axis = 0;
      for (int a = 1; a < 3; ++a)
        if (node.hi[a] - node.lo[a] > node.hi[axis] - node.lo[axis]) axis = a;
      const usize middle = begin + (end - begin) / 2;
      const auto centroid = [axis](const SceneTriangle& t) {
        return t.vertices[0].position[axis] + t.vertices[1].position[axis] +
               t.vertices[2].position[axis];
      };
      std::nth_element(triangles.begin() + begin, triangles.begin() + middle,
                       triangles.begin() + end,
                       [&](const auto& a, const auto& b) {
                         return centroid(a) < centroid(b);
                       });
      node.links = {self(self, begin, middle), self(self, middle, end), 0, 0};
    }
    nodes[index] = node;
    return index;
  };
  if (!triangles.empty()) build(build, 0, triangles.size());
  return nodes;
}
CameraBuffer Camera(const SceneCamera& camera) {
  CameraBuffer result{camera, {}};
  // Invert the affine view, including the PS1 pixel-aspect scaling.
  const auto& m = camera.world_to_view;
  const float det = m[0] * (m[5] * m[10] - m[9] * m[6]) -
                    m[4] * (m[1] * m[10] - m[9] * m[2]) +
                    m[8] * (m[1] * m[6] - m[5] * m[2]);
  if (std::abs(det) > 1e-9f) {
    const float inverse[9]{
        (m[5] * m[10] - m[9] * m[6]) / det, (m[8] * m[6] - m[4] * m[10]) / det,
        (m[4] * m[9] - m[8] * m[5]) / det,  (m[9] * m[2] - m[1] * m[10]) / det,
        (m[0] * m[10] - m[8] * m[2]) / det, (m[8] * m[1] - m[0] * m[9]) / det,
        (m[1] * m[6] - m[5] * m[2]) / det,  (m[4] * m[2] - m[0] * m[6]) / det,
        (m[0] * m[5] - m[4] * m[1]) / det};
    for (int r = 0; r < 3; ++r)
      for (int c = 0; c < 3; ++c)
        result.eye[r] -= inverse[r * 3 + c] * m[12 + c];
  }
  return result;
}
#endif
VkPipelineLayout Layout(std::span<const VkDescriptorType> types,
                        u32 push_bytes = sizeof(Push)) {
  const auto set = vk_push_layout(types.data(), static_cast<int>(types.size()));
  Require(set != VK_NULL_HANDLE, "Vulkan descriptor layout creation failed");
  auto info = Info<VkPipelineLayoutCreateInfo>(
      VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
  const VkPushConstantRange range{VK_SHADER_STAGE_ALL, 0, push_bytes};
  info.setLayoutCount = 1;
  info.pSetLayouts = &set;
  info.pushConstantRangeCount = push_bytes ? 1u : 0u;
  info.pPushConstantRanges = &range;
  VkPipelineLayout layout{};
  Require(vk_check(vkCreatePipelineLayout(vk.device, &info, nullptr, &layout),
                   "pipeline layout"),
          "Vulkan pipeline layout creation failed");
  return layout;
}
template <class T>
vk_slice Upload(std::span<const T> items) {
  const auto bytes = items.size_bytes();
  auto slice = vk_arena(std::max<usize>(bytes, 16), 256);
  Require(slice.data != nullptr, "Vulkan upload arena exhausted");
  if (bytes)
    std::memcpy(slice.data, items.data(), bytes);
  else
    std::memset(slice.data, 0, 16);
  return slice;
}
void Buffer(vk_descriptors& d, int binding, VkDescriptorType type,
            const vk_slice& slice, usize bytes) {
  vk_descriptors_buffer(&d, binding, type, slice.buffer, slice.offset,
                        std::max<usize>(bytes, 16));
}
void Dispatch(VkPipeline pipeline, VkPipelineLayout layout,
              vk_descriptors& descriptors, const Push& push) {
  Require(pipeline != VK_NULL_HANDLE, "Vulkan compute pipeline unavailable");
  vk_end_rendering();
  vk_barrier();
  vkCmdBindPipeline(vk_cmd(), VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
  vk_descriptors_push(&descriptors, VK_PIPELINE_BIND_POINT_COMPUTE, layout);
  vkCmdPushConstants(vk_cmd(), layout, VK_SHADER_STAGE_ALL, 0, sizeof(push),
                     &push);
  vkCmdDispatch(vk_cmd(), static_cast<u32>((push.size[0] + 7) / 8),
                static_cast<u32>((push.size[1] + 7) / 8), 1);
  vk_barrier();
}
#ifndef ROOD_ANDROID
void Viewport(int width, int height) {
  const VkViewport viewport{
      0, 0, static_cast<float>(width), static_cast<float>(height), 0, 1};
  const VkRect2D scissor{{0, 0},
                         {static_cast<u32>(width), static_cast<u32>(height)}};
  vkCmdSetViewport(vk_cmd(), 0, 1, &viewport);
  vkCmdSetScissor(vk_cmd(), 0, 1, &scissor);
}
#endif
}  // namespace

struct VulkanRenderer::Impl {
  bool profiling = std::getenv("VS_RENDER_PROFILE") != nullptr;
  std::array<double, 3> profile_ms{};
  double profile_max_ms = 0;
  u32 profile_frames = 0;
  bool initialized = false, failed = false, loader = false;
  std::string status = "Vulkan disabled";
  int width = 0, height = 0;
  u64 scene_id = ~u64{0};
  u32 frame_index = 0;
  bool history_invalid = true;
  SceneCamera previous_camera{};
  VkPipelineLayout mesh_layout{}, trace_layout{}, compose_layout{},
      filter_layout{}, post_layout{}, fxaa_layout{};
  VkPipeline mesh_pipeline{}, trace_pipeline{}, compose_pipeline{},
      filter_pipeline{}, post_pipeline{}, fxaa_pipeline{};
  vk_image position{}, normal{}, albedo{}, view_z{}, depth{}, radiance{},
      direct{}, direct_filtered{}, nrd_normal{}, motion{}, haze{}, denoised{},
      filtered{}, lit{}, aa{}, output{};
  vk_buffer blas_buffer{}, tlas_buffer{};
  vk_buffer readback{};
  vk_buffer raster_pixels{};
  std::array<vk_buffer, VK_FRAMES> raster_sources{};
  vk_image display{};
  VkPipelineLayout raster_layout{}, overlay_layout{}, display_layout{};
  VkPipeline raster_pipeline{}, overlay_pipeline{}, display_pipeline{};
#ifdef ROOD_ANDROID
  vk_buffer vram{}, vram_readback{};
  VkPipelineLayout vram_layout{}, vram_display_layout{};
  VkPipeline vram_pipeline{}, vram_display_pipeline{};
#endif
  VulkanSwapchain swapchain;
  std::vector<std::shared_ptr<RasterGpuStorage>> snapshots;
  u32 blas_primitives = 0, tlas_primitives = 0;
  VkAccelerationStructureKHR blas{}, tlas{};

  void Init(bool window = false) {
    if (!SDL_Vulkan_LoadLibrary(nullptr))
      throw std::runtime_error(std::string("Vulkan loader unavailable: ") +
                               SDL_GetError());
    loader = true;
    Uint32 extension_count = 0;
    const char* const* extensions =
        window ? SDL_Vulkan_GetInstanceExtensions(&extension_count) : nullptr;
    Require(!window || extensions,
            "Cannot query SDL Vulkan instance extensions");
    Require(vk_core_init(extensions, extension_count) != 0,
            "No compatible Vulkan 1.3 device");
    ++renderer_generation;
    pc_vk_active = 1;
#ifdef ROOD_ANDROID
    initialized = true;
    status = vk.properties.deviceName;
    VS_LOG_INFO("render", "Vulkan rasterization: {}", status);
#else
    constexpr VkDescriptorType storage = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    constexpr VkDescriptorType image = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    const std::array mesh_types{storage, storage};
    mesh_layout = Layout(mesh_types);
    const VkFormat colors[]{VK_FORMAT_R32G32B32A32_SFLOAT,
                            VK_FORMAT_R16G16B16A16_SFLOAT,
                            VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R32_SFLOAT,
                            VK_FORMAT_R16G16B16A16_SFLOAT};
    vk_pipeline_desc mesh{};
    mesh.vertex = VK_SHADER(scene_vert);
    mesh.fragment = VK_SHADER(scene_frag);
    mesh.layout = mesh_layout;
    mesh.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    mesh.color_count = 5;
    mesh.color_formats = colors;
    mesh.depth_format = vk.depth_format;
    mesh.blend = -1;
    std::fill_n(mesh.write_masks, 5, 15u);
    mesh_pipeline = vk_pipeline(&mesh);
    Require(mesh_pipeline != VK_NULL_HANDLE,
            "Vulkan mesh pipeline creation failed");
    std::vector<VkDescriptorType> trace_types{
        storage, storage, storage, storage, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
        image,   image,   image,   image,   image,
        image,   image,   image};
    if (vk.ray_query)
      trace_types.push_back(VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR);
    trace_layout = Layout(trace_types);
    trace_pipeline = vk_compute_pipeline(
        vk.ray_query ? VK_SHADER(trace_rt_comp) : VK_SHADER(trace_comp),
        trace_layout);
    const std::array compose_types{image, image, image, image, image, image};
    compose_layout = Layout(compose_types);
    compose_pipeline =
        vk_compute_pipeline(VK_SHADER(compose_comp), compose_layout);
    const std::array filter_types{image, image, image, image, image};
    filter_layout = Layout(filter_types);
    filter_pipeline =
        vk_compute_pipeline(VK_SHADER(filter_comp), filter_layout);
    const std::array post_types{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                image, image};
    post_layout = Layout(post_types);
    post_pipeline = vk_compute_pipeline(VK_SHADER(post_comp), post_layout);
    const std::array fxaa_types{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER};
    fxaa_layout = Layout(fxaa_types, 8);
    const VkFormat aa_format = VK_FORMAT_R16G16B16A16_SFLOAT;
    vk_pipeline_desc fxaa{};
    fxaa.vertex = VK_SHADER(fullscreen_vert);
    fxaa.fragment = VK_SHADER(fxaa_frag);
    fxaa.layout = fxaa_layout;
    fxaa.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    fxaa.color_count = 1;
    fxaa.color_formats = &aa_format;
    fxaa.write_masks[0] = 15;
    fxaa.blend = -1;
    fxaa_pipeline = vk_pipeline(&fxaa);
    Require(trace_pipeline && compose_pipeline && filter_pipeline &&
                post_pipeline && fxaa_pipeline,
            "Vulkan lighting pipeline creation failed");
    initialized = true;
    status =
        std::string(vk.properties.deviceName) +
        (vk.ray_query ? "; hardware ray queries" : "; compute BVH fallback") +
        "; " + vk_nrd_version();
    VS_LOG_INFO("render", "Vulkan lighting: {}", status);
#endif
  }
  void DestroyImages() {
    vk_buffer_destroy(&readback);
    vk_buffer_destroy(&raster_pixels);
    for (auto& source : raster_sources) vk_buffer_destroy(&source);
    vk_image_destroy(&display);
    for (auto* image : {&position, &normal, &albedo, &view_z, &depth, &radiance,
                        &direct, &direct_filtered, &nrd_normal, &motion, &haze,
                        &denoised, &filtered, &lit, &aa, &output})
      vk_image_destroy(image);
    width = height = 0;
  }
  void InitRaster() {
    if (raster_pipeline) return;
#ifndef ROOD_ANDROID
    VkPhysicalDeviceFeatures2 features{};
    features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    vkGetPhysicalDeviceFeatures2(vk.gpu, &features);
    Require(features.features.shaderInt64 != 0,
            "GPU presentation requires shaderInt64");
#endif
    constexpr auto storage = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    constexpr auto image = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
#ifdef ROOD_ANDROID
    const std::array raster_types{storage, storage, storage, storage, storage,
                                  image};
#else
    const std::array raster_types{storage, storage, storage, storage, storage};
#endif
    raster_layout = Layout(raster_types);
    raster_pipeline =
        vk_compute_pipeline(VK_SHADER(raster_comp), raster_layout);
#ifndef ROOD_ANDROID
    const std::array overlay_types{storage, image};
    overlay_layout = Layout(overlay_types);
    overlay_pipeline =
        vk_compute_pipeline(VK_SHADER(overlay_comp), overlay_layout);
#endif
    const std::array display_types{image, image};
    display_layout = Layout(display_types);
    display_pipeline =
        vk_compute_pipeline(VK_SHADER(display_comp), display_layout);
    Require(raster_pipeline && display_pipeline
#ifndef ROOD_ANDROID
                && overlay_pipeline
#endif
                ,
            "GPU presentation pipeline creation failed");
  }
#ifdef ROOD_ANDROID
  void InitVram() {
    if (vram.buffer) return;
    if (!initialized) Init();
    constexpr auto storage = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    const std::array transfer_types{storage, storage};
    const std::array display_types{storage, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE};
    vram_layout = Layout(transfer_types);
    vram_display_layout = Layout(display_types);
    vram_pipeline = vk_compute_pipeline(VK_SHADER(vram_comp), vram_layout);
    vram_display_pipeline =
        vk_compute_pipeline(VK_SHADER(vram_display_comp), vram_display_layout);
    Require(vram_pipeline && vram_display_pipeline,
            "Vulkan page-space pipeline creation failed");
    Require(vk_buffer_create(&vram, 1024 * 512 * sizeof(u32),
                             VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                                 VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                                 VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                             0) != 0,
            "Vulkan page-space allocation failed");
    vkCmdFillBuffer(vk_cmd(), vram.buffer, 0, vram.size, 0);
  }
  bool CopyVramSpan(const vk_slice& data, std::array<int, 4> region,
                    bool from_vram) {
    const auto [w, h, x, y] = region;
    if (x < 0 || y < 0 || x + w > 1024 || y + h > 512 ||
        (h != 1 && (x != 0 || w != 1024)))
      return false;
    const auto offset = static_cast<VkDeviceSize>(y * 1024 + x) * sizeof(u32);
    const VkBufferCopy copy{from_vram ? offset : data.offset,
                            from_vram ? data.offset : offset,
                            static_cast<VkDeviceSize>(w) * h * sizeof(u32)};
    vk_barrier();
    vkCmdCopyBuffer(vk_cmd(), from_vram ? vram.buffer : data.buffer,
                    from_vram ? data.buffer : vram.buffer, 1, &copy);
    vk_barrier();
    return true;
  }
  void TransferVram(const vk_slice& data, usize bytes, std::array<int, 4> region,
                    std::array<int, 4> flags,
                    std::array<int, 4> mapping = {}) {
    InitVram();
    vk_descriptors descriptors{};
    vk_descriptors_buffer(&descriptors, 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                          vram.buffer, 0, vram.size);
    if (data.buffer)
      Buffer(descriptors, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, data, bytes);
    else
      vk_descriptors_buffer(&descriptors, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                            vram.buffer, 0, vram.size);
    Push push{region, flags};
    std::memcpy(push.tuning.data(), mapping.data(), sizeof(mapping));
    Dispatch(vram_pipeline, vram_layout, descriptors, push);
  }
#endif
  std::shared_ptr<RasterGpuStorage> AcquireSnapshot(VkDeviceSize bytes) {
#ifdef ROOD_ANDROID
    // Texture and palette captures must not pin a recycled full-screen buffer.
    // Pool sub-page captures together since they each take at least a page.
    const auto capacity = std::bit_ceil(std::max<VkDeviceSize>(bytes, 4096));
#else
    const auto capacity = std::max<VkDeviceSize>(bytes, 16);
#endif
    const auto free = std::ranges::find_if(snapshots, [&](const auto& entry) {
      if (entry.use_count() != 1) return false;
#ifdef ROOD_ANDROID
      return entry->buffer.size == capacity;
#else
      return entry->buffer.size >= capacity;
#endif
    });
    if (free != snapshots.end()) return *free;
#ifdef ROOD_ANDROID
    // Keep some spare buffers for mode changes without retaining the peak
    // allocation of every size class for the rest of the session.
    constexpr VkDeviceSize spare_budget = 32 * 1024 * 1024;
    VkDeviceSize spare_bytes = 0;
    std::erase_if(snapshots, [&](const auto& entry) {
      if (entry.use_count() != 1) return false;
      if (entry->buffer.size > spare_budget - spare_bytes) return true;
      spare_bytes += entry->buffer.size;
      return false;
    });
#endif
    auto storage = std::make_shared<RasterGpuStorage>();
    Require(vk_buffer_create(&storage->buffer, capacity,
                             VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                                 VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
                                 VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                             0) != 0,
            "GPU framebuffer snapshot allocation failed");
    snapshots.push_back(storage);
    return storage;
  }
  void EnsureDisplay(int w, int h) {
    if (display.width == w && display.height == h) return;
    vk_flush_wait();
    vk_image_destroy(&display);
    Require(vk_image_create(&display, w, h, VK_FORMAT_R8G8B8A8_UNORM,
                            VK_IMAGE_USAGE_STORAGE_BIT |
                                VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0,
            "Vulkan display canvas allocation failed");
  }
  void Rasterize(const RasterFrame& frame, const Push& push) {
    InitRaster();
    const auto raster_bytes = static_cast<VkDeviceSize>(width) * height * sizeof(u32);
    if (raster_pixels.size < raster_bytes) {
      vk_buffer_destroy_later(&raster_pixels);
      Require(vk_buffer_create(&raster_pixels,
                               raster_bytes,
                               VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                                   VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                               0) != 0,
              "GPU raster storage allocation failed");
    }
    std::vector<RasterCommand> commands(frame.commands.begin(),
                                        frame.commands.end());
    std::vector<u32> offsets;
    usize total = 0;
    for (const auto& source : frame.sources) {
      offsets.push_back(static_cast<u32>(total));
      total += source->gpu ? static_cast<usize>(source->width) * source->height
                           : source->pixels.size();
    }
    // Retained images never pass through host-visible upload memory. Copy
    // snapshot buffers directly into device-local source storage; only new
    // CPU texture/page data needs staging. Each frame slot owns its storage.
    auto& source_buffer = raster_sources[vk.frame];
    const VkDeviceSize bytes = std::max<usize>(total * 4, 16);
    if (source_buffer.size < bytes) {
      vk_buffer_destroy_later(&source_buffer);
      const VkDeviceSize capacity = (bytes + 65535) & ~VkDeviceSize{65535};
      Require(vk_buffer_create(&source_buffer, capacity,
                               VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                                   VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                               0) != 0,
              "GPU raster source allocation failed");
    }
    vk_slice source_data{};
    source_data.buffer = source_buffer.buffer;
    vk_end_rendering();
    vk_barrier();
    for (usize i = 0; i < frame.sources.size(); ++i) {
      const auto& source = *frame.sources[i];
      if (source.gpu) {
        Require(source.gpu->generation == renderer_generation,
                "GPU snapshot belongs to an expired device");
        const VkBufferCopy copy{
            0, source_data.offset + offsets[i] * 4,
            static_cast<VkDeviceSize>(source.width) * source.height * 4};
        vkCmdCopyBuffer(vk_cmd(), source.gpu->buffer.buffer, source_data.buffer,
                        1, &copy);
      } else {
        const auto data = Upload(std::span<const u32>(source.pixels));
        const VkBufferCopy copy{
            data.offset, offsets[i] * 4,
            static_cast<VkDeviceSize>(source.pixels.size()) * 4};
        vkCmdCopyBuffer(vk_cmd(), data.buffer, source_data.buffer, 1, &copy);
      }
    }
    const int columns = (width + 15) / 16, rows = (height + 15) / 16;
    std::vector<std::array<int, 4>> bounds(commands.size());
    std::vector<std::array<u32, 2>> tiles(static_cast<usize>(columns) * rows);
    for (usize i = 0; i < commands.size(); ++i) {
      auto& c = commands[i];
      const auto kind = (c.state[0] >> 8) & 15;
      if ((c.state[0] & kRasterTextured) || kind == 2 || kind == 5) {
        Require(c.state[1] < offsets.size(),
                "Invalid GPU raster texture source");
        c.state[1] = offsets[c.state[1]];
      }
      if ((c.state[0] & kRasterTextured) &&
          !(c.state[0] & kRasterHdTexture) && ((c.state[0] >> 12) & 3) < 2) {
        const auto palette = static_cast<usize>(c.origin[2]);
        Require(palette < offsets.size(), "Invalid GPU raster palette source");
        c.origin[2] = static_cast<i32>(offsets[palette]);
      }
      int x0 = c.vertices[0][0], y0 = c.vertices[0][1];
      int x1 = c.vertices[1][0], y1 = c.vertices[1][1];
      if (kind == 0 || kind == 3) {
        x0 = std::min(x0, x1);
        y0 = std::min(y0, y1);
        x1 = std::max(c.vertices[0][0], x1);
        y1 = std::max(c.vertices[0][1], y1);
        if (kind == 0) {
          x0 = std::min(x0, c.vertices[2][0]);
          y0 = std::min(y0, c.vertices[2][1]);
          x1 = std::max(x1, c.vertices[2][0]);
          y1 = std::max(y1, c.vertices[2][1]);
        }
      } else {
        --x1;
        --y1;
      }
      if (kind == 0 && (c.state[0] & kRasterSubpixel)) {
        const auto pixel = [](int coordinate) {
          return static_cast<int>(std::floor(static_cast<double>(coordinate) /
                                             kRasterSubpixelScale));
        };
        x0 = pixel(x0);
        y0 = pixel(y0);
        x1 = pixel(x1);
        y1 = pixel(y1);
      }
      x0 = std::max({x0, c.clip[0], 0});
      y0 = std::max({y0, c.clip[1], 0});
      x1 = std::min({x1, c.clip[2], width - 1});
      y1 = std::min({y1, c.clip[3], height - 1});
      bounds[i] = {x0, y0, x1, y1};
    }
    const auto each_tile = [&](usize index, const auto& visit) {
      const auto& box = bounds[index];
      if (box[0] > box[2] || box[1] > box[3]) return;
      const auto& c = commands[index];
      const auto kind = (c.state[0] >> 8) & 15;
      if (kind == (kRasterLine >> 8)) {
        const int dx = c.vertices[1][0] - c.vertices[0][0];
        const int dy = c.vertices[1][1] - c.vertices[0][1];
        const int axis = std::abs(dx) >= std::abs(dy) ? 0 : 1;
        const int major = axis == 0 ? dx : dy;
        const int minor = axis == 0 ? dy : dx;
        const int steps = std::abs(major);
        const int orthogonal = 1 - axis;
        const auto minor_at = [&](int coordinate) {
          const int step = (coordinate - c.vertices[0][axis]) *
                           (major < 0 ? -1 : 1);
          const int offset = steps == 0 ? 0 :
              (minor * step + (minor < 0 ? -steps / 2 : steps / 2)) / steps;
          return c.vertices[0][orthogonal] + offset;
        };
        // The rounded minor coordinate is monotone across each major-axis
        // tile. Skip the rest of the line's bounding rectangle.
        for (int tile = box[axis] / 16; tile <= box[axis + 2] / 16; ++tile) {
          const int first = minor_at(std::max(tile * 16, box[axis]));
          const int last = minor_at(std::min(tile * 16 + 15, box[axis + 2]));
          const int lo = std::max(box[orthogonal], std::min(first, last));
          const int hi = std::min(box[orthogonal + 2], std::max(first, last));
          if (lo > hi) continue;
          for (int other = lo / 16; other <= hi / 16; ++other)
            visit(axis == 0 ? other * columns + tile : tile * columns + other);
        }
        return;
      }
      for (int y = box[1] / 16; y <= box[3] / 16; ++y)
        for (int x = box[0] / 16; x <= box[2] / 16; ++x)
          visit(y * columns + x);
    };
    for (usize i = 0; i < commands.size(); ++i)
      each_tile(i, [&](int tile) { ++tiles[tile][1]; });
    u32 count = 0;
    for (auto& tile : tiles) {
      tile[0] = count;
      count += tile[1];
    }
    std::vector<u32> indices(count), cursor(tiles.size());
    for (usize i = 0; i < commands.size(); ++i)
      each_tile(i, [&](int tile) {
        indices[tiles[tile][0] + cursor[tile]++] = static_cast<u32>(i);
      });
    if (profiling && profile_frames == 0)
      std::fprintf(stderr,
                   "[raster-perf] commands=%zu sources=%zu source-bytes=%zu "
                   "tile-indices=%zu retained-buffers=%zu\n",
                   commands.size(), frame.sources.size(), total * 4,
                   indices.size(), snapshots.size());
    const auto command_data = Upload(std::span<const RasterCommand>(commands));
    const auto tile_data = Upload(std::span<const std::array<u32, 2>>(tiles));
    const auto index_data = Upload(std::span<const u32>(indices));
    vk_descriptors descriptors{};
    Buffer(descriptors, 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, command_data,
           commands.size() * sizeof(RasterCommand));
    Buffer(descriptors, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, tile_data,
           tiles.size() * 8);
    Buffer(descriptors, 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, index_data,
           indices.size() * 4);
    Buffer(descriptors, 3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, source_data,
           total * 4);
    vk_descriptors_buffer(&descriptors, 4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                          raster_pixels.buffer, 0, raster_pixels.size);
#ifdef ROOD_ANDROID
    vk_descriptors_storage_image(&descriptors, 5, output.view);
#endif
    Dispatch(raster_pipeline, raster_layout, descriptors, push);
#ifndef ROOD_ANDROID
    descriptors = {};
    vk_descriptors_buffer(&descriptors, 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                          raster_pixels.buffer, 0, raster_pixels.size);
    vk_descriptors_storage_image(&descriptors, 1, output.view);
    Dispatch(overlay_pipeline, overlay_layout, descriptors, push);
#endif
  }
  const vk_image& DisplayImage() const {
    return display.image ? display : output;
  }
  void ReadImage(const vk_image& image, std::vector<u32>& rgba) {
    const auto bytes =
        static_cast<VkDeviceSize>(image.width) * image.height * 4;
    if (readback.size < bytes) {
      vk_flush_wait();
      vk_buffer_destroy(&readback);
      Require(vk_buffer_create(&readback, bytes,
                               VK_BUFFER_USAGE_TRANSFER_DST_BIT, 2) != 0,
              "Vulkan readback allocation failed");
    }
    vk_end_rendering();
    vk_barrier();
    const VkBufferImageCopy region{
        0,
        0,
        0,
        {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        {0, 0, 0},
        {static_cast<u32>(image.width), static_cast<u32>(image.height), 1}};
    vkCmdCopyImageToBuffer(vk_cmd(), image.image, VK_IMAGE_LAYOUT_GENERAL,
                           readback.buffer, 1, &region);
    vk_barrier();
    vk_flush_wait();
    rgba.resize(static_cast<usize>(bytes) / 4);
    std::memcpy(rgba.data(), readback.mapped, static_cast<usize>(bytes));
  }
  void Resize(int w, int h) {
    if (w == width && h == height) return;
#ifdef ROOD_ANDROID
    const int capacity_w = std::max(w, output.width);
    const int capacity_h = std::max(h, output.height);
    if (capacity_w != output.width || capacity_h != output.height) {
      vk_image_destroy_later(&output);
      Require(vk_image_create(&output, capacity_w, capacity_h,
                              VK_FORMAT_R8G8B8A8_UNORM,
                              VK_IMAGE_USAGE_STORAGE_BIT |
                                  VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                  VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0,
              "Vulkan raster target allocation failed");
    }
#else
    vk_flush_wait();
    vk_nrd_shutdown();
    DestroyImages();
    constexpr auto usage =
        VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
        VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    const auto make = [&](vk_image& target, VkFormat format) {
      Require(vk_image_create(&target, w, h, format, usage) != 0,
              "Vulkan render target allocation failed");
    };
    make(position, VK_FORMAT_R32G32B32A32_SFLOAT);
    for (auto* image :
         {&normal, &albedo, &radiance, &direct, &direct_filtered, &nrd_normal,
          &motion, &haze, &denoised, &filtered, &lit, &aa})
      make(*image, VK_FORMAT_R16G16B16A16_SFLOAT);
    make(view_z, VK_FORMAT_R32_SFLOAT);
    make(output, VK_FORMAT_R8G8B8A8_UNORM);
    Require(vk_image_create(&depth, w, h, vk.depth_format,
                            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
                                VK_IMAGE_USAGE_TRANSFER_DST_BIT) != 0,
            "Vulkan depth allocation failed");
#endif
    width = w;
    height = h;
    scene_id = ~u64{0};
  }
#ifdef ROOD_ANDROID
  bool Draw(const LightingFrame& frame, const GraphicsSettings&,
            std::vector<u32>* rgba) {
    if (failed || !frame.raster) return false;
    if (!initialized) Init();
    Resize(frame.width, frame.height);
    Rasterize(*frame.raster, Push{{width, height, 0, 0}});
    if (rgba) {
      auto region = output;
      region.width = width;
      region.height = height;
      ReadImage(region, *rgba);
      vk_frame_submit(VK_NULL_HANDLE, 0, VK_NULL_HANDLE);
    }
    ++frame_index;
    return !vk.lost;
  }
#else
  void ClearGbuffer() {
    vk_end_rendering();
    vk_barrier();
    const VkImageSubresourceRange colors{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    const VkClearColorValue clear{};
    for (auto* image : {&position, &normal, &albedo, &view_z, &motion})
      vkCmdClearColorImage(vk_cmd(), image->image, VK_IMAGE_LAYOUT_GENERAL,
                           &clear, 1, &colors);
    // NRD skips the void when view depth lies beyond its denoising range.
    const VkClearColorValue no_surface{{1000000.0f, 0, 0, 0}};
    vkCmdClearColorImage(vk_cmd(), view_z.image, VK_IMAGE_LAYOUT_GENERAL,
                         &no_surface, 1, &colors);
    const VkClearDepthStencilValue far{1, 0};
    const VkImageSubresourceRange depths{VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    vkCmdClearDepthStencilImage(vk_cmd(), depth.image, VK_IMAGE_LAYOUT_GENERAL,
                                &far, 1, &depths);
    vk_barrier();
  }
  void DestroyAcceleration() {
    if (tlas) vkDestroyAccelerationStructureKHR(vk.device, tlas, nullptr);
    if (blas) vkDestroyAccelerationStructureKHR(vk.device, blas, nullptr);
    tlas = blas = VK_NULL_HANDLE;
    vk_buffer_destroy(&tlas_buffer);
    vk_buffer_destroy(&blas_buffer);
    blas_primitives = tlas_primitives = 0;
  }
  void BuildAcceleration(const std::vector<SceneTriangle>& triangles) {
    if (!vk.ray_query) return;
    std::vector<std::array<float, 3>> vertices;
    vertices.reserve(triangles.size() * 3);
    for (const auto& triangle : triangles)
      for (const auto& vertex : triangle.vertices)
        vertices.push_back(
            {vertex.position[0], vertex.position[1], vertex.position[2]});
    const auto positions =
        Upload(std::span<const std::array<float, 3>>(vertices));
    auto geometry = Info<VkAccelerationStructureGeometryKHR>(
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR);
    geometry.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
    auto& geom = geometry.geometry.triangles;
    geom.sType =
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
    geom.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
    geom.vertexData.deviceAddress = positions.address;
    geom.vertexStride = 12;
    geom.maxVertex = static_cast<u32>(vertices.size() - 1);
    geom.indexType = VK_INDEX_TYPE_NONE_KHR;
    const auto build = [&](VkAccelerationStructureTypeKHR type,
                           VkAccelerationStructureGeometryKHR& shape, u32 count,
                           vk_buffer& buffer,
                           VkAccelerationStructureKHR& handle,
                           u32& previous_count) {
      auto info = Info<VkAccelerationStructureBuildGeometryInfoKHR>(
          VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR);
      info.type = type;
      info.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR |
                   VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;
      info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
      info.geometryCount = 1;
      info.pGeometries = &shape;
      auto sizes = Info<VkAccelerationStructureBuildSizesInfoKHR>(
          VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR);
      vkGetAccelerationStructureBuildSizesKHR(
          vk.device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info,
          &count, &sizes);
      if (buffer.size < sizes.accelerationStructureSize) {
        // Storage may still be referenced by an earlier frame in flight.
        vk_flush_wait();
        if (handle)
          vkDestroyAccelerationStructureKHR(vk.device, handle, nullptr);
        handle = VK_NULL_HANDLE;
        vk_buffer_destroy(&buffer);
        previous_count = 0;
      }
      if (!handle) {
        const VkDeviceSize capacity =
            (sizes.accelerationStructureSize + 65535) & ~VkDeviceSize{65535};
        Require(
            vk_buffer_create(
                &buffer, capacity,
                VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR, 0) != 0,
            "Vulkan acceleration storage allocation failed");
        auto create = Info<VkAccelerationStructureCreateInfoKHR>(
            VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR);
        create.buffer = buffer.buffer;
        create.size = buffer.size;
        create.type = type;
        Require(vk_check(vkCreateAccelerationStructureKHR(vk.device, &create,
                                                          nullptr, &handle),
                         "acceleration structure"),
                "Vulkan acceleration structure creation failed");
      }
      const bool update = previous_count == count && frame_index % 120 != 0;
      info.mode = update ? VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR
                         : VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
      info.srcAccelerationStructure = update ? handle : VK_NULL_HANDLE;
      const auto scratch =
          vk_arena((update ? sizes.updateScratchSize : sizes.buildScratchSize) +
                       vk.scratch_alignment,
                   vk.scratch_alignment);
      Require(scratch.data != nullptr,
              "Vulkan acceleration scratch allocation failed");
      info.scratchData.deviceAddress =
          (scratch.address + vk.scratch_alignment - 1) &
          ~(vk.scratch_alignment - 1);
      info.dstAccelerationStructure = handle;
      const VkAccelerationStructureBuildRangeInfoKHR range{count, 0, 0, 0};
      const auto* ranges = &range;
      vkCmdBuildAccelerationStructuresKHR(vk_cmd(), 1, &info, &ranges);
      vk_barrier();
      previous_count = count;
    };
    build(VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, geometry,
          static_cast<u32>(triangles.size()), blas_buffer, blas,
          blas_primitives);
    auto address = Info<VkAccelerationStructureDeviceAddressInfoKHR>(
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR);
    address.accelerationStructure = blas;
    VkAccelerationStructureInstanceKHR instance{};
    instance.transform.matrix[0][0] = instance.transform.matrix[1][1] =
        instance.transform.matrix[2][2] = 1;
    instance.mask = 255;
    instance.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
    instance.accelerationStructureReference =
        vkGetAccelerationStructureDeviceAddressKHR(vk.device, &address);
    const auto instances = Upload(
        std::span<const VkAccelerationStructureInstanceKHR>(&instance, 1));
    auto top = Info<VkAccelerationStructureGeometryKHR>(
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR);
    top.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    top.geometry.instances.sType =
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
    top.geometry.instances.data.deviceAddress = instances.address;
    build(VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, top, 1, tlas_buffer,
          tlas, tlas_primitives);
  }
  bool Draw(const LightingFrame& frame, const GraphicsSettings& settings,
            std::vector<u32>* rgba) {
    if (failed) return false;
    if (!initialized) Init();
    Resize(frame.width, frame.height);
    Require(frame.raster ||
                (rgba && rgba->size() == static_cast<usize>(width) * height &&
                 frame.world_mask.size() == rgba->size()),
            "Invalid lighting frame size");
    const u64 profile_begin = profiling ? SDL_GetTicksNS() : 0;
    std::vector<SceneTriangle> triangles(frame.triangles.begin(),
                                         frame.triangles.end());
    std::vector<SceneTriangle> trace_triangles;
    const auto room = RoomOccluders();
    trace_triangles.assign(room.begin(), room.end());
    for (const auto& t : triangles)
      if (room.empty() || t.material[3] == 0) trace_triangles.push_back(t);
    const auto nodes =
        vk.ray_query ? std::vector<Node>{} : BuildBvh(trace_triangles);
    const auto triangle_data =
        Upload(std::span<const SceneTriangle>(triangles));
    const auto trace_data =
        Upload(std::span<const SceneTriangle>(trace_triangles));
    const auto vram_data = Upload(frame.vram);
    const auto node_data = Upload(std::span<const Node>(nodes));
    const auto light_data = Upload(frame.lights);
    const auto camera = Camera(frame.camera);
    const auto camera_data = Upload(std::span<const CameraBuffer>(&camera, 1));
    const u64 profile_prepared = profiling ? SDL_GetTicksNS() : 0;
    Push push{
        {width, height, frame.scale, frame.margin},
        {settings.perspective ? 1 : 0,
         settings.dynamic_lights ? static_cast<int>(frame.lights.size()) : 0,
         static_cast<int>(frame_index),
         (settings.shadows ? 1 : 0) | (settings.global_illumination ? 2 : 0) |
             (settings.ambient_occlusion ? 4 : 0) | (settings.haze ? 8 : 0) |
             (settings.depth_of_field ? 16 : 0) |
             (settings.tilt_shift ? 32 : 0) | (settings.bloom ? 64 : 0)}};
    if (profiling) vk_section("mesh");
    ClearGbuffer();
    if (!triangles.empty()) {
      vk_attachments attachments{};
      attachments.colors[0] = position.view;
      attachments.colors[1] = normal.view;
      attachments.colors[2] = albedo.view;
      attachments.colors[3] = view_z.view;
      attachments.colors[4] = motion.view;
      attachments.color_count = 5;
      attachments.depth = depth.view;
      attachments.width = width;
      attachments.height = height;
      vk_begin_rendering(&attachments);
      vkCmdBindPipeline(vk_cmd(), VK_PIPELINE_BIND_POINT_GRAPHICS,
                        mesh_pipeline);
      Viewport(width, height);
      vkCmdSetDepthTestEnable(vk_cmd(), VK_TRUE);
      vkCmdSetDepthWriteEnable(vk_cmd(), VK_TRUE);
      vkCmdSetDepthCompareOp(vk_cmd(), VK_COMPARE_OP_LESS_OR_EQUAL);
      vk_descriptors descriptors{};
      Buffer(descriptors, 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, triangle_data,
             triangles.size() * sizeof(SceneTriangle));
      Buffer(descriptors, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, vram_data,
             frame.vram.size_bytes());
      vk_descriptors_push(&descriptors, VK_PIPELINE_BIND_POINT_GRAPHICS,
                          mesh_layout);
      vkCmdPushConstants(vk_cmd(), mesh_layout, VK_SHADER_STAGE_ALL, 0,
                         sizeof(push), &push);
      vkCmdDraw(vk_cmd(), static_cast<u32>(triangles.size() * 3), 1, 0, 0);
      vk_end_rendering();
      if (profiling) vk_section("acceleration");
      BuildAcceleration(trace_triangles);
      descriptors = {};
      Buffer(descriptors, 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, trace_data,
             trace_triangles.size() * sizeof(SceneTriangle));
      Buffer(descriptors, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, vram_data,
             frame.vram.size_bytes());
      Buffer(descriptors, 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, node_data,
             nodes.size() * sizeof(Node));
      Buffer(descriptors, 3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, light_data,
             frame.lights.size_bytes());
      Buffer(descriptors, 4, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, camera_data,
             sizeof(camera));
      int binding = 5;
      for (auto* image : {&position, &normal, &albedo, &radiance, &direct,
                          &nrd_normal, &motion, &haze})
        vk_descriptors_storage_image(&descriptors, binding++, image->view);
      if (vk.ray_query) vk_descriptors_structure(&descriptors, 13, tlas);
      if (profiling) vk_section("lighting");
      Dispatch(trace_pipeline, trace_layout, descriptors, push);
      VkImageView direct_source = direct.view;
      if (settings.shadows || settings.ambient_occlusion) {
        if (profiling) vk_section("shadow-filter");
        descriptors = {};
        vk_descriptors_storage_image(&descriptors, 0, direct.view);
        vk_descriptors_storage_image(&descriptors, 1, view_z.view);
        vk_descriptors_storage_image(&descriptors, 2, normal.view);
        vk_descriptors_storage_image(&descriptors, 3, direct_filtered.view);
        vk_descriptors_storage_image(&descriptors, 4, position.view);
        Dispatch(filter_pipeline, filter_layout, descriptors, push);
        direct_source = direct_filtered.view;
      }
      bool nrd_active = false;
      if (settings.nrd && settings.global_illumination && vk_nrd_available()) {
        if (profiling) vk_section("NRD");
        vk_nrd_frame denoise{};
        denoise.width = width;
        denoise.height = height;
        denoise.normal_roughness = nrd_normal.view;
        denoise.view_z = view_z.view;
        denoise.motion = motion.view;
        denoise.radiance = radiance.view;
        denoise.output = denoised.view;
        std::copy(frame.camera.world_to_view.begin(),
                  frame.camera.world_to_view.end(), denoise.world_to_view);
        std::copy(frame.camera.view_to_clip.begin(),
                  frame.camera.view_to_clip.end(), denoise.view_to_clip);
        std::copy(previous_camera.world_to_view.begin(),
                  previous_camera.world_to_view.end(),
                  denoise.world_to_view_prev);
        std::copy(previous_camera.view_to_clip.begin(),
                  previous_camera.view_to_clip.end(),
                  denoise.view_to_clip_prev);
        denoise.denoising_range = 100000;
        denoise.frame_index = frame_index;
        denoise.reset = history_invalid || scene_id != frame.scene_id;
        float camera_change = 0;
        for (int i = 0; i < 16; ++i)
          camera_change += std::abs(frame.camera.world_to_view[i] -
                                    previous_camera.world_to_view[i]);
        if (camera_change > 600) denoise.reset = 1;
        denoise.max_frames = 16;
        denoise.max_fast_frames = 4;
        nrd_active = vk_nrd_denoise(&denoise) != 0;
      }
      VkImageView indirect = radiance.view;
      if (nrd_active) {
        indirect = denoised.view;
      } else if (settings.global_illumination) {
        descriptors = {};
        vk_descriptors_storage_image(&descriptors, 0, radiance.view);
        vk_descriptors_storage_image(&descriptors, 1, view_z.view);
        vk_descriptors_storage_image(&descriptors, 2, normal.view);
        vk_descriptors_storage_image(&descriptors, 3, filtered.view);
        vk_descriptors_storage_image(&descriptors, 4, position.view);
        Dispatch(filter_pipeline, filter_layout, descriptors, push);
        indirect = filtered.view;
      }
      if (profiling) vk_section("compose/post");
      descriptors = {};
      vk_descriptors_storage_image(&descriptors, 0, albedo.view);
      vk_descriptors_storage_image(&descriptors, 1, indirect);
      vk_descriptors_storage_image(&descriptors, 2, direct_source);
      vk_descriptors_storage_image(&descriptors, 3, haze.view);
      vk_descriptors_storage_image(&descriptors, 4, position.view);
      vk_descriptors_storage_image(&descriptors, 5, lit.view);
      Dispatch(compose_pipeline, compose_layout, descriptors, push);
      VkImageView post_source = lit.view;
      if (settings.fxaa) {
        attachments = {};
        attachments.colors[0] = aa.view;
        attachments.color_count = 1;
        attachments.width = width;
        attachments.height = height;
        vk_begin_rendering(&attachments);
        vkCmdBindPipeline(vk_cmd(), VK_PIPELINE_BIND_POINT_GRAPHICS,
                          fxaa_pipeline);
        Viewport(width, height);
        vkCmdSetDepthTestEnable(vk_cmd(), VK_FALSE);
        vkCmdSetDepthWriteEnable(vk_cmd(), VK_FALSE);
        vkCmdSetDepthCompareOp(vk_cmd(), VK_COMPARE_OP_ALWAYS);
        descriptors = {};
        vk_descriptors_image(&descriptors, 0, lit.view, vk.linear);
        vk_descriptors_push(&descriptors, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            fxaa_layout);
        const float texel[2]{1.0f / static_cast<float>(width),
                             1.0f / static_cast<float>(height)};
        vkCmdPushConstants(vk_cmd(), fxaa_layout, VK_SHADER_STAGE_ALL, 0, 8,
                           texel);
        vkCmdDraw(vk_cmd(), 3, 1, 0, 0);
        vk_end_rendering();
        post_source = aa.view;
      }
      descriptors = {};
      vk_descriptors_image(&descriptors, 0, post_source, vk.linear);
      vk_descriptors_storage_image(&descriptors, 1, view_z.view);
      vk_descriptors_storage_image(&descriptors, 2, output.view);
      Dispatch(post_pipeline, post_layout, descriptors, push);
    } else {
      vk_end_rendering();
      vk_barrier();
      const VkClearColorValue black{};
      const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0,
                                          1};
      vkCmdClearColorImage(vk_cmd(), output.image, VK_IMAGE_LAYOUT_GENERAL,
                           &black, 1, &range);
    }
    if (frame.raster) {
      if (profiling) vk_section("GPU raster/overlays");
      Rasterize(*frame.raster, push);
    }
    const u64 profile_recorded = profiling ? SDL_GetTicksNS() : 0;
    if (rgba) {
      if (profiling) vk_section("readback");
      std::vector<u32> result;
      ReadImage(output, result);
      if (frame.raster) {
        *rgba = std::move(result);
      } else {
        for (usize i = 0; i < rgba->size(); ++i)
          if (frame.world_mask[i] && (result[i] >> 24) > 127)
            (*rgba)[i] = result[i] | 0xff000000u;
      }
    }
    previous_camera = frame.camera;
    scene_id = frame.scene_id;
    history_invalid = triangles.empty();
    if (!triangles.empty()) ++frame_index;
    if (rgba) vk_frame_submit(VK_NULL_HANDLE, 0, VK_NULL_HANDLE);
    if (profiling) {
      const u64 end = SDL_GetTicksNS();
      profile_ms[0] +=
          static_cast<double>(profile_prepared - profile_begin) * 1e-6;
      profile_ms[1] +=
          static_cast<double>(profile_recorded - profile_prepared) * 1e-6;
      profile_ms[2] += static_cast<double>(end - profile_recorded) * 1e-6;
      profile_max_ms = std::max(
          profile_max_ms, static_cast<double>(end - profile_begin) * 1e-6);
      if (++profile_frames == 120) {
        std::fprintf(stderr,
                     "[render-perf] %dx%d triangles=%zu rayscene=%zu CPU "
                     "prepare %.3f ms, record %.3f ms, wait/readback %.3f ms, "
                     "total %.3f ms, max %.3f ms\n",
                     width, height, triangles.size(), trace_triangles.size(),
                     profile_ms[0] / 120, profile_ms[1] / 120,
                     profile_ms[2] / 120,
                     (profile_ms[0] + profile_ms[1] + profile_ms[2]) / 120,
                     profile_max_ms);
        profile_ms = {};
        profile_max_ms = 0;
        profile_frames = 0;
      }
    }
    return !vk.lost;
  }
#endif
  void Shutdown() {
    if (vk.device) {
      if (initialized) vk_flush_wait();
      swapchain.Shutdown();
      snapshots.clear();
#ifdef ROOD_ANDROID
      vk_buffer_destroy(&vram_readback);
      vk_buffer_destroy(&vram);
      vram_pipeline = vram_display_pipeline = VK_NULL_HANDLE;
#endif
#ifndef ROOD_ANDROID
      vk_nrd_shutdown();
      DestroyAcceleration();
#endif
      DestroyImages();
    }
    vk_core_teardown(VK_NULL_HANDLE);
    if (loader) SDL_Vulkan_UnloadLibrary();
    loader = initialized = false;
    raster_pipeline = overlay_pipeline = display_pipeline = VK_NULL_HANDLE;
    raster_layout = overlay_layout = display_layout = VK_NULL_HANDLE;
  }
};

VulkanRenderer::VulkanRenderer() : impl_(std::make_unique<Impl>()) {}
VulkanRenderer::~VulkanRenderer() { Shutdown(); }
void VulkanRenderer::Shutdown() { impl_->Shutdown(); }
void VulkanRenderer::InvalidateHistory() { impl_->history_invalid = true; }
const std::string& VulkanRenderer::Status() const { return impl_->status; }
u64 VulkanRenderer::FrameCount() const { return impl_->frame_index; }
bool VulkanRenderer::Render(const LightingFrame& frame,
                            const GraphicsSettings& settings,
                            std::vector<u32>& rgba) {
  if (!settings.vulkan || (frame.triangles.empty() && !frame.raster))
    return false;
  try {
    return impl_->Draw(frame, settings, &rgba);
  } catch (const std::exception& error) {
    impl_->status = std::string("Vulkan unavailable: ") + error.what();
    impl_->failed = true;
    VS_LOG_ERROR("render", "{}; using original rendering", impl_->status);
    impl_->Shutdown();
    return false;
  }
}
bool VulkanRenderer::Failed() const { return impl_->failed || vk.lost; }
bool VulkanRenderer::InitWindow(SDL_Window* window) {
  try {
    if (impl_->initialized) impl_->Shutdown();
    impl_->failed = false;
    impl_->Init(true);
    impl_->InitRaster();
    impl_->swapchain.Init(window);
    return true;
  } catch (const std::exception& error) {
    VS_LOG_ERROR("render", "GPU presentation unavailable: {}", error.what());
    impl_->Shutdown();
    return false;
  }
}
bool VulkanRenderer::RenderToTexture(const LightingFrame& frame,
                                     const GraphicsSettings& settings) {
  try {
    return settings.vulkan && impl_->Draw(frame, settings, nullptr);
  } catch (const std::exception& error) {
    VS_LOG_ERROR("render", "GPU drawing failed: {}", error.what());
    impl_->failed = true;
    return false;
  }
}
bool VulkanRenderer::UploadImage(std::span<const u32> rgba, int width,
                                 int height) {
  try {
    if (impl_->failed) return false;
    if (!impl_->initialized) impl_->Init();
    Require(width > 0 && height > 0 &&
                rgba.size() == static_cast<usize>(width) * height,
            "Invalid Vulkan presentation image");
    impl_->Resize(width, height);
    const auto data = Upload(rgba);
    vk_end_rendering();
    vk_barrier();
    const VkBufferImageCopy region{
        data.offset, 0,
        0,           {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        {0, 0, 0},   {static_cast<u32>(width), static_cast<u32>(height), 1}};
    vkCmdCopyBufferToImage(vk_cmd(), data.buffer, impl_->output.image,
                           VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    vk_barrier();
    // Uploads (movies/blanking) have no temporal lighting history.
    impl_->history_invalid = true;
    return LayoutImage(width, height, 0, 0, {0, 0, width, height});
  } catch (const std::exception& error) {
    VS_LOG_ERROR("render", "Vulkan image upload failed: {}", error.what());
    impl_->failed = true;
    return false;
  }
}
bool VulkanRenderer::LayoutImage(int width, int height, int offset_x,
                                 int offset_y, std::array<int, 4> bounds) {
  try {
    auto& v = *impl_;
    if (v.failed) return false;
    v.InitRaster();
    v.EnsureDisplay(width, height);
    vk_descriptors descriptors{};
    vk_descriptors_storage_image(&descriptors, 0, v.output.view);
    vk_descriptors_storage_image(&descriptors, 1, v.display.view);
    Push push{{width, height, 0, 0}, bounds, {}};
    const std::array<int, 4> offset{offset_x, offset_y, 0, 0};
    std::memcpy(push.tuning.data(), offset.data(), sizeof(offset));
    Dispatch(v.display_pipeline, v.display_layout, descriptors, push);
    return true;
  } catch (const std::exception& error) {
    VS_LOG_ERROR("render", "Vulkan display composition failed: {}",
                 error.what());
    impl_->failed = true;
    return false;
  }
}
bool VulkanRenderer::Readback(std::vector<u32>& rgba) {
  try {
    if (impl_->failed || !impl_->DisplayImage().image) return false;
    impl_->ReadImage(impl_->DisplayImage(), rgba);
    if (!impl_->swapchain.Attached())
      vk_frame_submit(VK_NULL_HANDLE, 0, VK_NULL_HANDLE);
    return !vk.lost;
  } catch (const std::exception& error) {
    VS_LOG_ERROR("render", "Vulkan screenshot readback failed: {}",
                 error.what());
    impl_->failed = true;
    return false;
  }
}
std::shared_ptr<const RasterSource> VulkanRenderer::SnapshotRaster() {
  try {
    auto& v = *impl_;
    if (v.failed || !v.raster_pixels.buffer) return {};
    const VkDeviceSize bytes =
        static_cast<VkDeviceSize>(v.width) * v.height * 4;
    auto storage = v.AcquireSnapshot(bytes);
    vk_end_rendering();
    vk_barrier();
    const VkBufferCopy copy{0, 0, bytes};
    vkCmdCopyBuffer(vk_cmd(), v.raster_pixels.buffer, storage->buffer.buffer, 1,
                    &copy);
    vk_barrier();
    auto source = std::make_shared<RasterSource>();
    source->width = v.width;
    source->height = v.height;
    source->gpu = std::move(storage);
    return source;
  } catch (const std::exception& error) {
    VS_LOG_ERROR("render", "GPU framebuffer snapshot failed: {}", error.what());
    impl_->failed = true;
    return {};
  }
}
#ifdef ROOD_ANDROID
void VulkanRenderer::ReleaseWindowSurface() {
  impl_->swapchain.ReleaseSurface();
}

void VulkanRenderer::WriteVram(int x, int y, int w, int h,
                               std::span<const u16> pixels,
                               std::optional<u16> fill, bool set_mask,
                               bool check_mask) {
  auto& v = *impl_;
  v.InitVram();
  vk_slice data{};
  if (!fill) {
    data = vk_arena(pixels.size() * sizeof(u32), 256);
    Require(data.data, "Vulkan page-space upload arena exhausted");
    std::copy(pixels.begin(), pixels.end(), static_cast<u32*>(data.data));
    if (!set_mask && !check_mask && v.CopyVramSpan(data, {w, h, x, y}, false))
      return;
  }
  v.TransferVram(data, pixels.size() * sizeof(u32), {w, h, x, y},
                 {fill ? 3 : 1, set_mask ? 32768 : 0, check_mask,
                  fill.value_or(0)});
}

void VulkanRenderer::WriteVram(int x, int y, const RasterSource& source,
                               bool set_mask, bool check_mask) {
  Require(source.gpu && source.gpu->generation == renderer_generation,
          "Invalid Vulkan page-space copy source");
  auto& v = *impl_;
  const vk_slice data{source.gpu->buffer.buffer};
  if (!set_mask && !check_mask &&
      v.CopyVramSpan(data, {source.width, source.height, x, y}, false))
    return;
  v.TransferVram(data,
                      static_cast<usize>(source.width) * source.height * sizeof(u32),
                      {source.width, source.height, x, y},
                      {1, set_mask ? 32768 : 0, check_mask, 0});
}

std::shared_ptr<const RasterSource> VulkanRenderer::CaptureVram(
    int x, int y, int w, int h) {
  auto& v = *impl_;
  v.InitVram();
  const usize bytes = static_cast<usize>(w) * h * sizeof(u32);
  auto storage = v.AcquireSnapshot(bytes);
  const vk_slice data{storage->buffer.buffer};
  if (!v.CopyVramSpan(data, {w, h, x, y}, true))
    v.TransferVram(data, bytes, {w, h, x, y}, {});
  auto source = std::make_shared<RasterSource>();
  source->width = w;
  source->height = h;
  source->gpu = std::move(storage);
  return source;
}

void VulkanRenderer::ReadVram(int x, int y, int w, int h,
                              std::span<u16> pixels) {
  auto& v = *impl_;
  v.InitVram();
  const usize bytes = pixels.size() * sizeof(u32);
  if (v.vram_readback.size < bytes) {
    vk_flush_wait();
    vk_buffer_destroy(&v.vram_readback);
    Require(vk_buffer_create(&v.vram_readback, std::max<usize>(bytes, 16),
                             VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, 2) != 0,
            "Vulkan page-space readback allocation failed");
  }
  v.TransferVram({v.vram_readback.buffer}, bytes, {w, h, x, y}, {});
  vk_flush_wait();
  Require(!vk.lost, "Vulkan device lost during page-space readback");
  const auto* words = static_cast<const u32*>(v.vram_readback.mapped);
  std::copy_n(words, pixels.size(), pixels.begin());
}

void VulkanRenderer::ResolveVram(std::array<int, 4> region, int margin,
                                 std::array<int, 4> mapping,
                                 std::array<int, 2> offset,
                                 const RasterSource* snapshot) {
  auto& v = *impl_;
  const auto& pixels = snapshot ? snapshot->gpu->buffer : v.raster_pixels;
  const int stride = snapshot ? snapshot->width : v.width;
  v.TransferVram({pixels.buffer}, pixels.size, region,
                 {2, stride, margin, offset[0] | (offset[1] << 16)}, mapping);
}

bool VulkanRenderer::PresentVram(int width, int height,
                                 std::array<int, 4> source,
                                 std::array<int, 4> viewport,
                                 bool rgb24, bool enabled) {
  auto& v = *impl_;
  v.InitVram();
  v.EnsureDisplay(width, height);
  vk_descriptors descriptors{};
  vk_descriptors_buffer(&descriptors, 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                        v.vram.buffer, 0, v.vram.size);
  vk_descriptors_storage_image(&descriptors, 1, v.display.view);
  Push push{{width, height, rgb24, enabled}, source};
  std::memcpy(push.tuning.data(), viewport.data(), sizeof(viewport));
  Dispatch(v.vram_display_pipeline, v.vram_display_layout, descriptors, push);
  return !vk.lost;
}
#endif
bool VulkanRenderer::PresentWindow(float aspect) {
  try {
    if (impl_->failed || !impl_->swapchain.Attached() ||
        !impl_->DisplayImage().image)
      return false;
    return impl_->swapchain.Present(impl_->DisplayImage(), aspect);
  } catch (const std::exception& error) {
    VS_LOG_ERROR("render", "Vulkan presentation failed: {}", error.what());
    impl_->failed = true;
    return false;
  }
}
VulkanRenderer& LightingRenderer() {
  static VulkanRenderer renderer;
  return renderer;
}
}  // namespace VS::Render
