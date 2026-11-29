#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <android/log.h>
#include <jni.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <vector>

#include "Audio/AudioDevice.hpp"
#include "Boot/GameApp.hpp"
#include "ComboHelper.hpp"
#include "Content/DataStore.hpp"
#include "Core/FrameClock.hpp"
#include "Core/Log.hpp"
#include "GearSwap.h"
#include "HdUi.hpp"
#include "Input/Pad.hpp"
#include "Legacy/Psx.h"
#include "Platform/Quit.h"
#include "Render/PageSpace.hpp"
#include "Render/VulkanRenderer.hpp"
#include "StatusPanel.h"

extern "C" {
#include "Battle/Abilities.h"
#include "Battle/Actor.h"
#include "Boot/GameLoop.h"
#include "Field/Convenience.h"
#include "Field/MinimapScene.h"
#include "Items/Loot.h"
#include "Items/LuckyDrops.h"
#include "Items/WeaponTraining.h"
#include "Menu/Framework/Framework.h"
#include "Movie/MoviePlayer.h"
}

namespace {
// The Java host closes the entire task for an explicit in-game Quit Game.
constexpr int kQuitGameResult = 2;
std::atomic<bool> lowerAttached = false;
std::mutex panelMutex;
RoodPanelState panel{};

enum GearCommandType { OpenGear = 1, ListSlot, EquipItem, CloseGear };
enum GearViewState { GearChanging = -3, GearClosed = -2, GearOverview = -1 };
struct GearCommand {
  int type, slot, index;
};
struct GearScreen {
  int revision = 0;
  int slot = GearClosed;
  int selected = 0;
  bool equipFailed = false;
  std::vector<RoodGearChoice> rows;
};
std::mutex gearMutex;
std::optional<GearCommand> pendingGear;
GearScreen gearScreen;

struct LootGearScreen {
  int revision = 0;
  bool open = false;
  std::array<RoodEquippedItem, RoodGearSlots> items{};
};
std::mutex lootGearMutex;
LootGearScreen lootGearScreen;

void DecodeItemName(uint16_t* name, int itemId, std::span<const VS::u8> itemNames) {
  constexpr int nameBytes = 24;
  const auto offset = static_cast<std::size_t>(itemId) * nameBytes;
  if (itemId > 0 && !name[0] && offset + nameBytes <= itemNames.size())
    Rood_DecodePanelName(name, reinterpret_cast<const char*>(itemNames.data() + offset), nameBytes);
}

bool UpdateLootGear(bool wasOpen, std::span<const VS::u8> itemNames) {
  const bool open = lowerAttached.load() && Boot_isGameplayActive &&
      Menu_Framework_menuState.currentMenu == Menu_Framework_LootMenuId &&
      Battle_characterState && Battle_characterState->stats;
  if (open == wasOpen) return open;

  // Loot actions change the bag, while the player's equipped loadout stays fixed.
  std::scoped_lock lock(lootGearMutex);
  ++lootGearScreen.revision;
  lootGearScreen.open = open;
  if (open) {
    auto& items = lootGearScreen.items;
    Rood_ReadEquippedItems(items.data());
    for (auto& item : items) DecodeItemName(item.name, item.itemId, itemNames);
  }
  return open;
}

void PublishGear(int slot, bool equipFailed,
                 std::span<const RoodGearChoice> rows = {}) {
  std::scoped_lock lock(gearMutex);
  ++gearScreen.revision;
  if (slot != gearScreen.slot)
    gearScreen.selected = slot == GearOverview && gearScreen.slot >= 0 ? gearScreen.slot : 0;
  gearScreen.selected = std::min(gearScreen.selected, std::max(0, static_cast<int>(rows.size()) - 1));
  gearScreen.slot = slot;
  gearScreen.equipFailed = equipFailed;
  gearScreen.rows.assign(rows.begin(), rows.end());
}

// Called with gearMutex held. Controller commands use the same paths as touch.
std::optional<GearCommand> ReadGearControls(const VS::Input::PadState& pad) {
  using namespace VS::Input;
  const int slot = gearScreen.slot;
  if (pad.pressed & Cross)
    return GearCommand{slot >= 0 ? OpenGear : CloseGear, 0, 0};
  if (gearScreen.rows.empty()) return std::nullopt;

  const auto direction = pad.repeat & (Up | Down);
  if (direction == Up || direction == Down) {
    const int step = direction == Up ? -1 : 1;
    gearScreen.selected = std::clamp(gearScreen.selected + step, 0,
                                     static_cast<int>(gearScreen.rows.size()) - 1);
  }
  if (!(pad.pressed & Circle)) return std::nullopt;
  if (slot == GearOverview) return GearCommand{ListSlot, gearScreen.selected, 0};
  const auto& row = gearScreen.rows[gearScreen.selected];
  if (row.flags & (RoodEquipped | RoodOtherSlot)) return std::nullopt;
  return GearCommand{EquipItem, slot, row.index};
}

// Runs on the same thread that owns the game, between game ticks.
bool UpdateGearMenu(bool open, RoodGearChange& change,
                    std::span<const VS::u8> itemNames, bool openWithR1,
                    const VS::Input::PadState& controls) {
  const bool changing = change.player != nullptr;
  std::optional<GearCommand> command;
  {
    std::scoped_lock lock(gearMutex);
    command.swap(pendingGear);
    if (!command && open && !changing) command = ReadGearControls(controls);
  }
  if (changing) {
    command = GearCommand{EquipItem, change.slot, change.index};
  } else {
    if (!command && openWithR1) command = GearCommand{OpenGear, 0, 0};
    if ((open || command) &&
        (!Rood_CanOpenGearMenu() || (command && command->type == CloseGear))) {
      if (open) PublishGear(GearClosed, false);
      return false;
    }
    if (!command) return open;
  }

  const int slot = command->slot;
  if (command->type != OpenGear && (!open || slot < 0 || slot >= RoodGearSlots))
    return open;
  if (command->type == EquipItem) {
    const auto result = changing ? Rood_AdvanceGearChange(&change)
                                 : Rood_BeginGearChange(&change, slot, command->index);
    if (result == RoodGearChanging) {
      if (!changing) PublishGear(GearChanging, false);
      return true;
    }
    if (result == RoodGearEquipped)
      SDL_Log("Change Gear equipped slot %d, item %d", slot, command->index);
    if (result == RoodGearEquipped || !Rood_CanOpenGearMenu()) {
      PublishGear(GearClosed, false);
      return false;
    }
  }
  std::array<RoodGearChoice, RoodMaxGearChoices> rows;
  const bool overview = command->type == OpenGear;
  int count = overview ? RoodGearSlots : Rood_ListGear(slot, rows.data());
  if (overview) Rood_ReadGearOverview(rows.data());
  for (int i = 0; i < count; ++i) {
    auto& row = rows[i];
    if (row.index) DecodeItemName(row.name, row.itemId, itemNames);
  }
  PublishGear(overview ? GearOverview : slot, command->type == EquipItem,
              std::span(rows).first(count));
  return true;
}

bool PlayerTookDamage(const int* previous, const int* current) {
  if (!previous[0] || !current[0]) return false;
  if (current[1] < previous[1]) return true;
  for (int limb = 0; limb < 5; ++limb) {
    const int hp = 7 + 2 * limb;
    if (current[hp] < previous[hp]) return true;
  }
  return false;
}

void PublishPanel() {
  RoodPanelState state;
  Rood_ReadStatusPanel(&state);
  state.values[RoodPanelCanChangeGear] = Rood_CanOpenGearMenu();
  std::scoped_lock lock(panelMutex);
  // Carry a damage event across the Java panel's slower polling interval.
  state.values[RoodPanelDamageSerial] = static_cast<int>(
      static_cast<unsigned>(panel.values[RoodPanelDamageSerial]) +
      PlayerTookDamage(panel.values, state.values));
  panel = state;
}

template <class T, void (*Destroy)(T*)>
using SdlPtr = std::unique_ptr<T, decltype(Destroy)>;

int Run(int argc, char** args) {
  const auto enabled = [&](int i) { return std::string_view(args[i]) == "1"; };
  const auto assets = std::filesystem::path(args[1]);
  if (const auto data = VS::Content::DataStore::Open(assets); !data)
    throw std::runtime_error(data.error());
  const auto* store = VS::Content::DataStore::Get();
  std::vector<VS::u8> itemNames;
  if (const auto* entry = store->Find("MENU/ITEMNAME.BIN")) {
    if (auto names = store->ReadAll(*entry); names)
      itemNames.assign(names->begin(), names->end());
  }
  const bool widescreen = enabled(3);
  Items_enemyDropMultiplierPercent = std::clamp(std::atoi(args[4]), 100, 1000);
  Items_enemyDropsAlways = enabled(5);
  Field_SetConvenienceOptions(enabled(6), enabled(7));
  Items_SetGuaranteedWeaponClassGrowth(enabled(8));
  Battle_SetEasierChains(argc >= 11 && enabled(10));
  const bool comboHelper = argc >= 12 && enabled(11);
  Field_SetSnowflyGuide(argc >= 13 && enabled(12));
  VS::Android::ComboHelper::Initialize(comboHelper ? std::span<const VS::u8>(itemNames)
                                                   : std::span<const VS::u8>{});
  if (!Items_SetLuckyDrops(enabled(9)))
    throw std::runtime_error("Lucky Drops could not load equipment data");
  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD))
    throw std::runtime_error(SDL_GetError());
  struct SdlShutdown {
    ~SdlShutdown() { SDL_Quit(); }
  } shutdown;
  SDL_EnableScreenSaver();
  const auto* display = SDL_GetCurrentDisplayMode(SDL_GetPrimaryDisplay());
  if (!display) throw std::runtime_error(SDL_GetError());
  const auto windowFlags = SDL_WINDOW_FULLSCREEN | SDL_WINDOW_HIGH_PIXEL_DENSITY;
  const int displayWidth = display->w, displayHeight = display->h;
  const auto createWindow = [&](SDL_WindowFlags flags) {
    return SDL_CreateWindow("Rood Double", displayWidth, displayHeight,
                            windowFlags | flags);
  };
  auto& vulkan = VS::Render::LightingRenderer();
  SdlPtr<SDL_Window, SDL_DestroyWindow> window(createWindow(SDL_WINDOW_VULKAN),
                                              SDL_DestroyWindow);
  struct CloseVulkan {
    VS::Render::VulkanRenderer& renderer;
    ~CloseVulkan() { renderer.Shutdown(); }
  } closeVulkan{vulkan};
  SdlPtr<SDL_Renderer, SDL_DestroyRenderer> renderer(nullptr, SDL_DestroyRenderer);
  auto& pages = VS::Render::GamePages();
  bool gpu = window && vulkan.InitWindow(window.get());
  const auto startSoftware = [&] {
    vulkan.Shutdown();
    window.reset();
    window.reset(createWindow(0));
    if (!window) throw std::runtime_error(SDL_GetError());
    renderer.reset(SDL_CreateRenderer(window.get(), "opengles2"));
    if (!renderer) throw std::runtime_error(SDL_GetError());
    SDL_SetRenderVSync(renderer.get(), 1);
    pages.ConfigureGraphics({});
    gpu = false;
    SDL_Log("Using software rasterization");
  };
  if (gpu) {
    pages.ConfigureGraphics({.vulkan = true});
    SDL_Log("Using Vulkan drawing and video memory on %s", vulkan.Status().c_str());
  } else {
    startSoftware();
  }
  const auto fitPresentation = [&] {
    int width = 0, height = 0;
    const bool sized = gpu ? SDL_GetWindowSizeInPixels(window.get(), &width, &height)
                           : SDL_GetRenderOutputSize(renderer.get(), &width, &height);
    if (!sized || width <= 0 || height <= 0)
      return;
    const auto& current = pages.Presentation();
    if (current.output_width == width && current.output_height == height)
      return;
    pages.ConfigurePresentation({1, widescreen, width, height});
    SDL_Log("Native display drawable %dx%d (%s)", width, height,
            widescreen ? "16:9" : "4:3");
  };
  fitPresentation();
  VS::Android::HdUi::Load();
  SdlPtr<SDL_Texture, SDL_DestroyTexture> texture(nullptr, SDL_DestroyTexture);
  int textureWidth = 0, textureHeight = 0;
  VS::Audio::AudioDevice audio(true);
  if (auto result = audio.Open(); !result)
    __android_log_write(ANDROID_LOG_WARN, "RoodDouble", result.error().c_str());
  struct CloseMovie {
    ~CloseMovie() { Movie_PlayerClose(); }
  } closeMovie;
  VS::Input::InputSystem input;
  VS::Input::InputSystem gearInput;
  VS::u32 gearCapturedButtons = 0;
  VS::Game::GameApp game({nullptr, std::filesystem::path(args[2])});
  VS::Core::FrameClock clock;
  Uint64 last = SDL_GetTicksNS();
  VS::u64 revision = 0;
  std::vector<VS::u32> frame;
  bool visible = false;
  bool foreground = true;
  bool gearOpen = false;
  bool lootGearOpen = false;
  RoodGearChange gearChange{};
  while (!game.Finished()) {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
      if (event.type == SDL_EVENT_QUIT ||
          (event.type == SDL_EVENT_KEY_DOWN &&
           event.key.scancode == SDL_SCANCODE_AC_BACK))
        return 0;
      if (event.type == SDL_EVENT_WILL_ENTER_BACKGROUND) {
        foreground = false;
        // Android can replace the native window while we are asleep.
        // Keep the Vulkan device and the game's video memory alive.
        if (gpu) vulkan.ReleaseWindowSurface();
      }
      if (event.type == SDL_EVENT_DID_ENTER_FOREGROUND) {
        foreground = true;
        last = SDL_GetTicksNS();
        fitPresentation();
      }
      if (foreground && event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED)
        fitPresentation();
      input.HandleEvent(event);
    }
    const Uint64 now = SDL_GetTicksNS();
    const auto ticks = foreground ? clock.Advance(double(now - last) * 1e-9) : 0;
    last = now;
    if (!foreground) {
      SDL_Delay(32);
      continue;
    }
    for (unsigned tick = 0; tick < ticks && !game.Finished(); ++tick) {
      VS::Core::SetLogTick(game.Ticks() + 1);
      auto pad = input.Update();
      auto gearButtons = pad.held & (VS::Input::Up | VS::Input::Down |
                                    VS::Input::Circle | VS::Input::Cross);
      if (pad.analog && pad.sticks.ly < 64) gearButtons |= VS::Input::Up;
      if (pad.analog && pad.sticks.ly >= 192) gearButtons |= VS::Input::Down;
      gearInput.Step(gearButtons, 1);
      const bool canOpenGear = Rood_CanOpenGearMenu();
      const bool wasGearOpen = gearOpen;
      const bool openWithR1 = canOpenGear && !gearOpen && (pad.pressed & VS::Input::R1);
      gearOpen = UpdateGearMenu(gearOpen, gearChange, itemNames, openWithR1, gearInput.State());
      // Targeting already stops combat. Keep ticking the game and its music
      // while the gear menu owns input.
      if (gearOpen || wasGearOpen) {
        gearCapturedButtons = pad.held;
        pad = VS::Input::PadState{.analog = pad.analog};
      } else {
        // Releasing a menu button must precede reusing it in the sphere.
        gearCapturedButtons &= pad.held;
        pad.held &= ~gearCapturedButtons;
        if (canOpenGear) pad.held &= ~VS::Input::R1;
      }
      game.Tick(pad, true);
      if (Platform_ConsumeQuitRequest()) return kQuitGameResult;
      lootGearOpen = UpdateLootGear(lootGearOpen, itemNames);
      PublishPanel();
      if (comboHelper) VS::Android::ComboHelper::Update(lowerAttached.load());
    }
    VS::Android::HdUi::DecodePending();
    if (gpu) {
      if (revision != pages.Revision()) {
        revision = pages.Revision();
        int width = 0, height = 0;
        pages.PresentGpu(nullptr, width, height);
      }
      if (!vulkan.Failed()) vulkan.PresentWindow(pages.DisplayAspect());
      if (vulkan.Failed())
        throw std::runtime_error("Vulkan device lost. Restart Rood Double.");
      if (!ticks) SDL_Delay(1);
      continue;
    }
    if (revision != pages.Revision()) {
      revision = pages.Revision();
      int width = 0, height = 0;
      visible = pages.Present(frame, width, height);
      if (visible) {
        if (!texture || textureWidth != width || textureHeight != height) {
          texture.reset(
              SDL_CreateTexture(renderer.get(), SDL_PIXELFORMAT_RGBA32,
                                SDL_TEXTUREACCESS_STREAMING, width, height));
          if (!texture) throw std::runtime_error(SDL_GetError());
          SDL_SetTextureScaleMode(texture.get(), SDL_SCALEMODE_NEAREST);
          textureWidth = width;
          textureHeight = height;
          SDL_Log("Game framebuffer %dx%d", width, height);
        }
        if (!SDL_UpdateTexture(texture.get(), nullptr, frame.data(), width * 4))
          throw std::runtime_error(SDL_GetError());
      }
    }
    SDL_SetRenderDrawColor(renderer.get(), 0, 0, 0, 255);
    SDL_RenderClear(renderer.get());
    if (visible) {
      int width = 0, height = 0;
      if (SDL_GetRenderOutputSize(renderer.get(), &width, &height)) {
        const float aspect = pages.DisplayAspect();
        const float w = std::min(float(width), height * aspect);
        const float h = w / aspect;
        const SDL_FRect bounds{(width - w) / 2, (height - h) / 2, w, h};
        SDL_RenderTexture(renderer.get(), texture.get(), nullptr, &bounds);
      }
    }
    SDL_RenderPresent(renderer.get());
    if (!ticks) SDL_Delay(1);
  }
  return 0;
}
}  // namespace

extern "C" int Rood_HudMoved() { return lowerAttached.load(); }
extern "C" int Rood_CanOpenGearMenu() {
  return lowerAttached.load() && Rood_CanChangeGear();
}

extern "C" JNIEXPORT void JNICALL
Java_org_rooddouble_GameActivity_setLowerAttached(JNIEnv*, jclass,
                                                  jboolean shown) {
  lowerAttached.store(shown == JNI_TRUE);
}

extern "C" JNIEXPORT void JNICALL
Java_org_rooddouble_GameActivity_gearCommand(JNIEnv*, jclass, jint type, jint slot,
                                             jint index) {
  if (type < OpenGear || type > CloseGear) return;
  std::scoped_lock lock(gearMutex);
  if (!pendingGear || type == CloseGear)
    pendingGear = GearCommand{type, slot, index};
}

extern "C" JNIEXPORT jobjectArray JNICALL
Java_org_rooddouble_GameActivity_readGear(JNIEnv* env, jclass, jint revision,
                                          jintArray meta, jintArray rowData) {
  GearScreen state;
  jint info[4];
  {
    std::scoped_lock lock(gearMutex);
    info[0] = gearScreen.revision;
    info[1] = gearScreen.slot;
    info[2] = gearScreen.equipFailed;
    info[3] = gearScreen.selected;
    if (revision != gearScreen.revision) state = gearScreen;
  }
  env->SetIntArrayRegion(meta, 0, 4, info);
  if (revision == info[0]) return nullptr;
  const auto count = static_cast<jsize>(state.rows.size());
  auto stringClass = env->FindClass("java/lang/String");
  if (!stringClass) return nullptr;
  auto labels = env->NewObjectArray(count, stringClass, nullptr);
  if (!labels) return nullptr;
  constexpr int rowWidth = 3 + RoodGearRatingCount + RoodGearClassCount;
  std::array<jint, RoodMaxGearChoices * rowWidth> values;
  for (jsize i = 0; i < count; ++i) {
    const auto& row = state.rows[i];
    auto* fields = values.data() + i * rowWidth;
    fields[0] = row.index;
    fields[1] = row.flags;
    fields[2] = row.damage;
    const auto classFields = std::ranges::copy(row.ratings, fields + 3).out;
    std::ranges::copy(row.classes, classFields);
    const auto length = std::ranges::find(row.name, 0) - std::begin(row.name);
    if (length == 0) continue;
    auto name = env->NewString(row.name, static_cast<jsize>(length));
    if (!name) return nullptr;
    env->SetObjectArrayElement(labels, i, name);
    env->DeleteLocalRef(name);
  }
  env->SetIntArrayRegion(rowData, 0, count * rowWidth, values.data());
  return labels;
}

extern "C" JNIEXPORT jint JNICALL
Java_org_rooddouble_GameActivity_readLootGear(JNIEnv* env, jclass, jint revision,
                                              jobjectArray names, jintArray fields) {
  LootGearScreen state;
  {
    std::scoped_lock lock(lootGearMutex);
    if (!lootGearScreen.open) return 0;
    if (revision == lootGearScreen.revision) return revision;
    state = lootGearScreen;
  }
  std::array<jint, RoodGearSlots * 4> values;
  for (jsize i = 0; i < RoodGearSlots; ++i) {
    const auto& item = state.items[i];
    values[i * 4] = item.itemId;
    values[i * 4 + 1] = item.type;
    values[i * 4 + 2] = item.tier;
    values[i * 4 + 3] = item.material;
    const auto length = std::ranges::find(item.name, 0) - std::begin(item.name);
    auto name = length ? env->NewString(item.name, static_cast<jsize>(length)) : nullptr;
    if (env->ExceptionCheck()) return revision;
    env->SetObjectArrayElement(names, i, name);
    if (name) env->DeleteLocalRef(name);
    if (env->ExceptionCheck()) return revision;
  }
  env->SetIntArrayRegion(fields, 0, static_cast<jsize>(values.size()), values.data());
  return state.revision;
}

extern "C" JNIEXPORT jintArray JNICALL
Java_org_rooddouble_GameActivity_readPanel(JNIEnv* env, jclass,
                                            jobjectArray labels) {
  RoodPanelState state;
  {
    std::scoped_lock lock(panelMutex);
    state = panel;
  }
  auto array = env->NewIntArray(RoodPanelValues);
  if (!array) return nullptr;
  env->SetIntArrayRegion(array, 0, RoodPanelValues, state.values);
  const auto setLabel = [&](int index, const uint16_t* name) {
    const auto length = std::find(name, name + RoodPanelNameUnits, 0) - name;
    if (length == 0) {
      env->SetObjectArrayElement(labels, index, nullptr);
      return;
    }
    auto text = env->NewString(name, static_cast<jsize>(length));
    if (text) {
      env->SetObjectArrayElement(labels, index, text);
      env->DeleteLocalRef(text);
    }
  };
  setLabel(0, state.targetName);
  if (!env->ExceptionCheck()) setLabel(1, state.limbName);
  return array;
}

int main(int argc, char** argv) {
  if (argc < 10 || argc > 13) return 1;
  try {
    return Run(argc, argv);
  } catch (const std::exception& error) {
    __android_log_write(ANDROID_LOG_ERROR, "RoodDouble", error.what());
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Rood Double", error.what(),
                             nullptr);
    return 1;
  }
}
