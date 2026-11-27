#include "Platform/GameFiber.hpp"

#include <sys/mman.h>
#include <unistd.h>

#include <array>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <utility>

extern "C" void RoodSwitchFiber(void*, const void*);
extern "C" void RoodEnterFiber();

namespace VS::Platform {
namespace {
thread_local GameFiber* current = nullptr;
struct Context {
  std::array<std::uintptr_t, 22> registers{};
  void* stack = nullptr;
  usize size = 0;
};
}  // namespace
GameFiber::GameFiber(Entry entry, usize stack_bytes) : m_entry_(entry) {
  auto host = std::make_unique<Context>();
  auto game = std::make_unique<Context>();
  const usize page = sysconf(_SC_PAGESIZE);
  game->size = ((stack_bytes + page - 1) / page + 1) * page;
  game->stack =
      mmap(nullptr, game->size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (game->stack == MAP_FAILED)
    throw std::runtime_error("Cannot reserve game stack");
  if (mprotect(static_cast<char*>(game->stack) + page, game->size - page,
               PROT_READ | PROT_WRITE) != 0) {
    munmap(game->stack, game->size);
    throw std::runtime_error("Cannot initialize game stack");
  }
  game->registers[0] = reinterpret_cast<std::uintptr_t>(this);
  game->registers[1] = reinterpret_cast<std::uintptr_t>(&GameFiber::Start);
  game->registers[11] = reinterpret_cast<std::uintptr_t>(&RoodEnterFiber);
  game->registers[12] =
      reinterpret_cast<std::uintptr_t>(game->stack) + game->size;
  m_host_ = host.release();
  m_fiber_ = game.release();
}
GameFiber::~GameFiber() {
  auto* game = static_cast<Context*>(m_fiber_);
  munmap(game->stack, game->size);
  delete game;
  delete static_cast<Context*>(m_host_);
}
bool GameFiber::Resume() {
  if (m_finished_) return false;
  current = this;
  RoodSwitchFiber(m_host_, m_fiber_);
  current = nullptr;
  if (m_error_) std::rethrow_exception(std::exchange(m_error_, {}));
  return !m_finished_;
}
bool GameFiber::InGame() { return current != nullptr; }
void GameFiber::YieldToHost() {
  if (current) RoodSwitchFiber(current->m_fiber_, current->m_host_);
}
void GameFiber::Start(void* self) {
  auto* fiber = static_cast<GameFiber*>(self);
  try {
    fiber->m_entry_();
  } catch (...) {
    fiber->m_error_ = std::current_exception();
  }
  fiber->m_finished_ = true;
  for (;;) YieldToHost();
}
}  // namespace VS::Platform
