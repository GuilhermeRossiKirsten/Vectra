#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>

#include "vanta/format/manifest.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  constexpr std::uint32_t kChunk = 4096;
  auto m = vanta::format::parse_manifest(std::as_bytes(std::span(data, size)), kChunk);
  if (m) {
    auto s = vanta::format::serialize(*m, kChunk);
    if (!s || size != s->size() ||
        !std::equal(s->begin(), s->end(), std::as_bytes(std::span(data, size)).begin()))
      __builtin_trap();
  }
  return 0;
}
