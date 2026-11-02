#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>

#include "vanta/format/header.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  auto h = vanta::format::parse_header(std::as_bytes(std::span(data, size)));
  if (h) {
    // Accepted headers must re-serialize to exactly the input (canonical encoding).
    auto s = vanta::format::serialize(*h);
    if (!s || size != s->size() ||
        !std::equal(s->begin(), s->end(), std::as_bytes(std::span(data, size)).begin()))
      __builtin_trap();
  }
  return 0;
}
