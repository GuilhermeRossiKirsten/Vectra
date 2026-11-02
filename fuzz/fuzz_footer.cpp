#include <cstddef>
#include <cstdint>
#include <span>

#include "vanta/format/footer.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  const auto bytes = std::as_bytes(std::span(data, size));
  (void)vanta::format::decode_footer(bytes, nullptr);
  vanta::format::Header h;
  (void)vanta::format::decode_tail(bytes, h);
  return 0;
}
