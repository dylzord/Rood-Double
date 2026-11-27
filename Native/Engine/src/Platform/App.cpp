#include "Platform/App.hpp"

#include <SDL3/SDL.h>

#include <atomic>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "Core/Log.hpp"
#include "Platform/Paths.hpp"
#include "Platform/Quit.h"

namespace {
std::atomic<bool> quit_requested{false};
}

extern "C" void Platform_RequestQuit(void) { quit_requested.store(true); }
extern "C" int Platform_ConsumeQuitRequest(void) {
  return quit_requested.exchange(false);
}

namespace VS::Platform {

App::~App() { Shutdown(); }

std::expected<void, std::string> App::Init(const WindowDesc& desc) {
  quit_requested.store(false);
  const SDL_InitFlags devices =
      desc.initialize_devices ? SDL_INIT_AUDIO | SDL_INIT_GAMEPAD : 0;
  if (!SDL_Init(SDL_INIT_VIDEO | devices)) {
    return std::unexpected(std::string("SDL_Init failed: ") + SDL_GetError());
  }
  sdl_initialized_ = true;
  SDL_WindowFlags flags = SDL_WINDOW_HIGH_PIXEL_DENSITY;
  if (desc.resizable) {
    flags |= SDL_WINDOW_RESIZABLE;
  }
  if (desc.fullscreen) flags |= SDL_WINDOW_FULLSCREEN;
  if (desc.vulkan) flags |= SDL_WINDOW_VULKAN;
  window_ =
      SDL_CreateWindow(desc.title.c_str(), desc.width, desc.height, flags);
  if (!window_) {
    return std::unexpected(std::string("SDL_CreateWindow failed: ") +
                           SDL_GetError());
  }
  fullscreen_ = desc.fullscreen;
  VS_LOG_INFO("platform", "SDL {}.{}.{} window {}x{}", SDL_MAJOR_VERSION,
              SDL_MINOR_VERSION, SDL_MICRO_VERSION, desc.width, desc.height);
  return {};
}

std::expected<void, std::string> App::InitDevices(bool gamepads) {
  if (!sdl_initialized_) {
    return std::unexpected("initialize the application before its devices");
  }
  const SDL_InitFlags flags =
      SDL_INIT_AUDIO | (gamepads ? SDL_INIT_GAMEPAD : 0);
  if (!SDL_InitSubSystem(flags)) {
    return std::unexpected(std::string("SDL device initialization failed: ") +
                           SDL_GetError());
  }
  return {};
}

void App::Shutdown() {
  if (window_) {
    SDL_DestroyWindow(window_);
    window_ = nullptr;
  }
  if (sdl_initialized_) {
    SDL_Quit();
    sdl_initialized_ = false;
  }
  fullscreen_ = false;
}

std::expected<void, std::string> App::SetFullscreen(bool enabled) {
  if (!window_) return std::unexpected("The game window is not initialized.");
  if (!SDL_SetWindowFullscreen(window_, enabled))
    return std::unexpected(std::string("Fullscreen change failed: ") +
                           SDL_GetError());
  fullscreen_ = enabled;
  VS_LOG_INFO("platform", "Fullscreen: {}", enabled);
  return {};
}

bool App::HandleFullscreenShortcut(const SDL_Event& event) {
  if (!window_ || event.type != SDL_EVENT_KEY_DOWN ||
      event.key.windowID != SDL_GetWindowID(window_) ||
      (event.key.scancode != SDL_SCANCODE_RETURN &&
       event.key.scancode != SDL_SCANCODE_KP_ENTER) ||
      !(event.key.mod & SDL_KMOD_ALT))
    return false;
  if (!event.key.repeat) {
    if (const auto result = SetFullscreen(!fullscreen_); !result)
      VS_LOG_WARN("platform", "{}", result.error());
  }
  return true;
}

bool App::PumpEvents(const std::function<void(const SDL_Event&)>& handler) {
  bool running = !Platform_ConsumeQuitRequest();
  SDL_Event ev;
  while (SDL_PollEvent(&ev)) {
    if (ev.type == SDL_EVENT_QUIT ||
        ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
      running = false;
    }
    if (handler) {
      handler(ev);
    }
  }
  return running && !Platform_ConsumeQuitRequest();
}

double App::NowSeconds() const {
  return static_cast<double>(SDL_GetPerformanceCounter()) /
         static_cast<double>(SDL_GetPerformanceFrequency());
}

std::filesystem::path ExecutableDir() {
  const char* base = SDL_GetBasePath();
  return base ? Utf8Path(base) : std::filesystem::current_path();
}

std::expected<std::filesystem::path, std::string> UserDataDir() {
  const std::unique_ptr<char, decltype(&SDL_free)> pref(
      SDL_GetPrefPath("VS-NativePort", "VagrantStory"), SDL_free);
  if (!pref) {
    return std::unexpected(std::string("User data directory is unavailable: ") +
                           SDL_GetError());
  }
  const std::string_view path(pref.get());
  return std::filesystem::path(std::u8string(path.begin(), path.end()));
}

std::expected<int, std::string> RunProcess(
    std::span<const std::string> arguments,
    const std::filesystem::path& output) {
  if (arguments.empty() || arguments.front().empty()) {
    return std::unexpected("process executable is missing");
  }
  std::vector<const char*> pointers;
  pointers.reserve(arguments.size() + 1);
  for (const auto& argument : arguments) {
    if (argument.find('\0') != std::string::npos) {
      return std::unexpected("process argument contains a null character");
    }
    pointers.push_back(argument.c_str());
  }
  pointers.push_back(nullptr);
  const auto properties = SDL_CreateProperties();
  if (!properties) return std::unexpected(std::string(SDL_GetError()));
  struct PropertiesScope {
    SDL_PropertiesID value;
    ~PropertiesScope() { SDL_DestroyProperties(value); }
  } properties_scope{properties};
  std::unique_ptr<SDL_IOStream, decltype(&SDL_CloseIO)> file(
      output.empty() ? nullptr : SDL_IOFromFile(PathText(output).c_str(), "ab"),
      SDL_CloseIO);
  if (!output.empty() && !file) {
    return std::unexpected("Cannot open process output " + PathText(output) +
                           ": " + SDL_GetError());
  }
  bool configured = SDL_SetPointerProperty(
      properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, pointers.data());
  if (file) {
    configured =
        configured &&
        SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER,
                              SDL_PROCESS_STDIO_REDIRECT) &&
        SDL_SetPointerProperty(
            properties, SDL_PROP_PROCESS_CREATE_STDOUT_POINTER, file.get()) &&
        SDL_SetBooleanProperty(
            properties, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
  }
  if (!configured) return std::unexpected(std::string(SDL_GetError()));
  const std::unique_ptr<SDL_Process, decltype(&SDL_DestroyProcess)> process(
      SDL_CreateProcessWithProperties(properties), SDL_DestroyProcess);
  if (!process) return std::unexpected(std::string(SDL_GetError()));
  int exit_code = 0;
  if (!SDL_WaitProcess(process.get(), true, &exit_code)) {
    return std::unexpected(std::string(SDL_GetError()));
  }
  if (file && !SDL_CloseIO(file.release())) {
    return std::unexpected("Cannot finish process output " + PathText(output) +
                           ": " + SDL_GetError());
  }
  return exit_code;
}

}  // namespace VS::Platform
