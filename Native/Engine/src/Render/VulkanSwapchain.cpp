#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <vector>

#include "Vulkan/Swapchain.hpp"

namespace VS::Render {
namespace {
void Check(bool success, const char* message) {
  if (!success) throw std::runtime_error(message);
}
}  // namespace
void VulkanSwapchain::Init(SDL_Window* window) {
  Check(vkCreateSwapchainKHR && vkAcquireNextImageKHR && vkQueuePresentKHR,
        "Vulkan swapchain extension unavailable");
  window_ = window;
  if (!CreateSurface()) throw std::runtime_error(SDL_GetError());
}

bool VulkanSwapchain::CreateSurface() {
  if (!SDL_Vulkan_CreateSurface(window_, vk.instance, nullptr, &surface_)) {
    surface_ = VK_NULL_HANDLE;
    return false;
  }
  VkBool32 supported = VK_FALSE;
  if (!CheckSurfaceResult(vkGetPhysicalDeviceSurfaceSupportKHR(
          vk.gpu, vk.queue_family, surface_, &supported),
          "Cannot query Vulkan surface support"))
    return false;
  Check(supported, "Vulkan graphics queue cannot present to this window");
  return true;
}

bool VulkanSwapchain::CheckSurfaceResult(VkResult result, const char* message) {
#ifdef ROOD_ANDROID
  if (result == VK_ERROR_SURFACE_LOST_KHR) {
    ReleaseSurface();
    return false;
  }
#endif
  Check(result == VK_SUCCESS, message);
  return true;
}
void VulkanSwapchain::Destroy() {
  for (auto semaphore : finished_)
    if (semaphore) vkDestroySemaphore(vk.device, semaphore, nullptr);
  for (auto& semaphore : acquired_) {
    if (semaphore) vkDestroySemaphore(vk.device, semaphore, nullptr);
    semaphore = VK_NULL_HANDLE;
  }
  if (swapchain_) vkDestroySwapchainKHR(vk.device, swapchain_, nullptr);
  swapchain_ = VK_NULL_HANDLE;
  images_.clear();
  presented_.clear();
  finished_.clear();
}
bool VulkanSwapchain::Recreate() {
  int width = 0, height = 0;
  if (!SDL_GetWindowSizeInPixels(window_, &width, &height) || width <= 0 ||
      height <= 0 || (SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED))
    return false;
  if (!surface_ && !CreateSurface()) return false;
  vk_flush_wait();
  vkDeviceWaitIdle(vk.device);
  Destroy();
  VkSurfaceCapabilitiesKHR caps{};
  if (!CheckSurfaceResult(
          vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vk.gpu, surface_, &caps),
          "Cannot query Vulkan surface capabilities"))
    return false;
  if (caps.currentExtent.width == 0 || caps.currentExtent.height == 0)
    return false;
  Check((caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) != 0,
        "Vulkan surface cannot receive the composited image");
  uint32_t count = 0;
  if (!CheckSurfaceResult(vkGetPhysicalDeviceSurfaceFormatsKHR(
          vk.gpu, surface_, &count, nullptr), "Cannot count Vulkan surface formats"))
    return false;
  Check(count != 0, "Vulkan surface has no formats");
  std::vector<VkSurfaceFormatKHR> formats(count);
  if (!CheckSurfaceResult(vkGetPhysicalDeviceSurfaceFormatsKHR(
          vk.gpu, surface_, &count, formats.data()), "Cannot query Vulkan surface formats"))
    return false;
  auto selected = std::ranges::find_if(formats, [](const auto& format) {
    return format.format == VK_FORMAT_B8G8R8A8_UNORM &&
           format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
  });
  if (selected == formats.end()) {
    selected = std::ranges::find_if(formats, [](const auto& format) {
      return format.format == VK_FORMAT_R8G8B8A8_UNORM;
    });
  }
  Check(selected != formats.end(),
        "Vulkan surface lacks an unorm presentation format");
  VkFormatProperties properties{};
  vkGetPhysicalDeviceFormatProperties(vk.gpu, selected->format, &properties);
  Check(
      (properties.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT) != 0,
      "Vulkan presentation format does not support blitting");
  extent_ = caps.currentExtent;
  if (extent_.width == std::numeric_limits<uint32_t>::max())
    extent_ = {
        std::clamp(static_cast<uint32_t>(width), caps.minImageExtent.width,
                   caps.maxImageExtent.width),
        std::clamp(static_cast<uint32_t>(height), caps.minImageExtent.height,
                   caps.maxImageExtent.height)};
  uint32_t images = std::max(caps.minImageCount + 1, uint32_t{VK_FRAMES});
  if (caps.maxImageCount) images = std::min(images, caps.maxImageCount);
  VkSwapchainCreateInfoKHR create{};
  create.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
  create.surface = surface_;
  create.minImageCount = images;
  create.imageFormat = selected->format;
  create.imageColorSpace = selected->colorSpace;
  create.imageExtent = extent_;
  create.imageArrayLayers = 1;
  create.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  create.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
#ifdef ROOD_ANDROID
  // The draw surface is already in SDL's logical landscape orientation.
  // With an identity transform Android applies the panel's native rotation.
  Check((caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) != 0,
        "Vulkan surface does not support identity orientation");
  create.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
#else
  create.preTransform = caps.currentTransform;
#endif
  create.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
  if (!(caps.supportedCompositeAlpha & create.compositeAlpha))
    create.compositeAlpha = static_cast<VkCompositeAlphaFlagBitsKHR>(
        caps.supportedCompositeAlpha & (~caps.supportedCompositeAlpha + 1));
  create.presentMode = VK_PRESENT_MODE_FIFO_KHR;
  create.clipped = VK_TRUE;
  VkSwapchainKHR created = VK_NULL_HANDLE;
  if (!CheckSurfaceResult(vkCreateSwapchainKHR(vk.device, &create, nullptr, &created),
                          "Vulkan swapchain creation failed"))
    return false;
  swapchain_ = created;
  Check(vkGetSwapchainImagesKHR(vk.device, swapchain_, &count, nullptr) ==
            VK_SUCCESS,
        "Cannot query Vulkan swapchain images");
  images_.resize(count);
  Check(vkGetSwapchainImagesKHR(vk.device, swapchain_, &count,
                                images_.data()) == VK_SUCCESS,
        "Cannot retrieve Vulkan swapchain images");
  presented_.assign(count, false);
  finished_.assign(count, VK_NULL_HANDLE);
  VkSemaphoreCreateInfo semaphore{};
  semaphore.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
  for (auto& handle : finished_)
    Check(vkCreateSemaphore(vk.device, &semaphore, nullptr, &handle) ==
              VK_SUCCESS,
          "Vulkan presentation semaphore allocation failed");
  for (auto& handle : acquired_)
    Check(vkCreateSemaphore(vk.device, &semaphore, nullptr, &handle) ==
              VK_SUCCESS,
          "Vulkan acquire semaphore allocation failed");
  window_width_ = width;
  window_height_ = height;
  dirty_ = false;
  return true;
}
bool VulkanSwapchain::Present(const vk_image& image, float aspect) {
  int width = 0, height = 0;
  SDL_GetWindowSizeInPixels(window_, &width, &height);
  if (width != window_width_ || height != window_height_)
    dirty_ = true;
  const auto defer_present = [] {
    vk_frame_submit(VK_NULL_HANDLE, 0, VK_NULL_HANDLE);
    SDL_Delay(10);
    return false;
  };
  if ((SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED) || width <= 0 ||
      height <= 0)
    return defer_present();
  if (dirty_ && !Recreate()) return defer_present();
  uint32_t index = 0;
  const VkSemaphore acquire = acquired_[vk.frame];
#ifdef ROOD_ANDROID
  // A disappearing native window must not hold up polling the pause event.
  constexpr auto acquire_timeout = SDL_MS_TO_NS(50);
#else
  constexpr auto acquire_timeout = UINT64_MAX;
#endif
  const VkResult result = vkAcquireNextImageKHR(
      vk.device, swapchain_, acquire_timeout, acquire, VK_NULL_HANDLE, &index);
  if (result == VK_ERROR_OUT_OF_DATE_KHR) {
    dirty_ = true;
    return defer_present();
  }
#ifdef ROOD_ANDROID
  if (result == VK_TIMEOUT || result == VK_NOT_READY) return defer_present();
#endif
  if (result != VK_SUBOPTIMAL_KHR &&
      !CheckSurfaceResult(result, "Vulkan image acquisition failed"))
    return defer_present();
#ifndef ROOD_ANDROID
  dirty_ = result == VK_SUBOPTIMAL_KHR;
#endif
  vk_end_rendering();
  vk_barrier();
  VkImageMemoryBarrier2 barrier{};
  barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
  barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  barrier.dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
  barrier.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
  barrier.oldLayout = presented_[index] ? VK_IMAGE_LAYOUT_PRESENT_SRC_KHR
                                        : VK_IMAGE_LAYOUT_UNDEFINED;
  barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex =
      VK_QUEUE_FAMILY_IGNORED;
  barrier.image = images_[index];
  barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  VkDependencyInfo dependency{};
  dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
  dependency.imageMemoryBarrierCount = 1;
  dependency.pImageMemoryBarriers = &barrier;
  vkCmdPipelineBarrier2(vk_cmd(), &dependency);
  const VkClearColorValue black{{0, 0, 0, 1}};
  vkCmdClearColorImage(vk_cmd(), images_[index],
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1,
                       &barrier.subresourceRange);
  // The clear and blit both write the swapchain image.
  vk_barrier();
  const int target_width = static_cast<int>(extent_.width);
  const int target_height = static_cast<int>(extent_.height);
  int out_w = target_width, out_h = target_height;
  if (static_cast<float>(target_width) / target_height > aspect)
    out_w = static_cast<int>(target_height * aspect);
  else
    out_h = static_cast<int>(target_width / aspect);
  const int x = (target_width - out_w) / 2;
  const int y = (target_height - out_h) / 2;
  const VkImageBlit blit{{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                         {{0, 0, 0}, {image.width, image.height, 1}},
                         {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                         {{x, y, 0}, {x + out_w, y + out_h, 1}}};
  vkCmdBlitImage(vk_cmd(), image.image, VK_IMAGE_LAYOUT_GENERAL, images_[index],
                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit,
                 VK_FILTER_NEAREST);
  barrier.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
  barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
  barrier.dstStageMask = VK_PIPELINE_STAGE_2_NONE;
  barrier.dstAccessMask = 0;
  barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
  vkCmdPipelineBarrier2(vk_cmd(), &dependency);
  const VkSemaphore finished = finished_[index];
  vk_frame_submit(acquire, VK_PIPELINE_STAGE_TRANSFER_BIT, finished);
  VkPresentInfoKHR present{};
  present.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
  present.waitSemaphoreCount = 1;
  present.pWaitSemaphores = &finished;
  present.swapchainCount = 1;
  present.pSwapchains = &swapchain_;
  present.pImageIndices = &index;
  const VkResult shown = vkQueuePresentKHR(vk.queue, &present);
  presented_[index] = true;
  if (shown == VK_ERROR_OUT_OF_DATE_KHR) {
    dirty_ = true;
    return false;
  }
  if (shown == VK_SUBOPTIMAL_KHR) {
#ifdef ROOD_ANDROID
    // Identity-oriented swapchains can stay suboptimal on rotated panels.
    // The window size and OUT_OF_DATE checks handle actual surface changes.
    return !vk.lost;
#else
    dirty_ = true;
    return false;
#endif
  }
  return CheckSurfaceResult(shown, "Vulkan presentation failed") && !vk.lost;
}
void VulkanSwapchain::ReleaseSurface() {
  if (swapchain_) {
    vkDeviceWaitIdle(vk.device);
    Destroy();
  }
  if (surface_)
    vkDestroySurfaceKHR(vk.instance, surface_, nullptr);
  surface_ = VK_NULL_HANDLE;
  dirty_ = true;
  extent_ = {};
  window_width_ = window_height_ = 0;
}
void VulkanSwapchain::Shutdown() {
  ReleaseSurface();
  window_ = nullptr;
}
}  // namespace VS::Render
