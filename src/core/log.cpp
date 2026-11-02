#include "vanta/core/log.hpp"

#include <atomic>
#include <cstdio>
#include <mutex>

namespace vanta::log {

namespace {

std::atomic<Level> current_level{Level::Warn};
std::mutex output_mutex;  // impede que mensagens de threads diferentes se misturem

const char* level_name(Level level) {
  switch (level) {
    case Level::Error:
      return "error";
    case Level::Warn:
      return "warn";
    case Level::Info:
      return "info";
    case Level::Debug:
      return "debug";
    case Level::Quiet:
      break;
  }
  return "";
}

}  // namespace

void set_level(Level level) noexcept {
  current_level.store(level, std::memory_order_relaxed);
}

Level level() noexcept {
  return current_level.load(std::memory_order_relaxed);
}

void write(Level message_level, std::string_view message) {
  if (message_level == Level::Quiet || message_level > level()) {
    return;
  }
  const std::lock_guard lock(output_mutex);
  std::fprintf(stderr, "[vanta] %s: %.*s\n", level_name(message_level),
               static_cast<int>(message.size()), message.data());
}

}  // namespace vanta::log
