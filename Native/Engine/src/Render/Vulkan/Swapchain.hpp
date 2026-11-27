#pragma once

#include <array>
#include <vector>

#include "Upstream/vk_core.h"

struct SDL_Window;
namespace VS::Render {
class VulkanSwapchain {
 public:
  void Init(SDL_Window* window);
  bool Present(const vk_image& image, float aspect);
  void ReleaseSurface();
  void Shutdown();
  bool Attached() const { return window_ != nullptr; }

 private:
  bool CreateSurface();
  bool CheckSurfaceResult(VkResult result, const char* message);
  bool Recreate();
  void Destroy();
  SDL_Window* window_ = nullptr;
  VkSurfaceKHR surface_{};
  VkSwapchainKHR swapchain_{};
  VkExtent2D extent_{};
  int window_width_ = 0, window_height_ = 0;
  std::vector<VkImage> images_;
  std::vector<bool> presented_;
  std::vector<VkSemaphore> finished_;
  std::array<VkSemaphore, VK_FRAMES> acquired_{};
  bool dirty_ = true;
};
}  // namespace VS::Render
