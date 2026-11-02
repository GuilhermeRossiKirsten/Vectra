#include <cstddef>
#include <cstdint>
#include <span>

#include "vanta/format/chunk.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  vanta::format::Header h;
  h.chunk_size = 4096;
  const auto bytes = std::as_bytes(std::span(data, size));
  (void)vanta::format::parse_chunk_header(bytes, h, 0);
  h.flags = vanta::format::kFlagEncrypted;
  (void)vanta::format::parse_chunk_header(bytes, h, 0);
  return 0;
}
