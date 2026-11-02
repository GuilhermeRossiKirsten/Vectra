#include "archive/filesystem_utils.hpp"

#include <array>
#include <chrono>

#include "vanta/crypto/secure.hpp"

namespace vanta::detail {

namespace fs = std::filesystem;
namespace chrono = std::chrono;

using FileSeconds = chrono::time_point<fs::file_time_type::clock, chrono::seconds>;

std::string to_utf8(const fs::path& path) {
  const std::u8string text = path.generic_u8string();
  return std::string(reinterpret_cast<const char*>(text.data()), text.size());
}

fs::path from_utf8(const std::string& text) {
  return fs::path(std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size()));
}

std::string random_hex_suffix() {
  constexpr std::string_view kHexDigits = "0123456789abcdef";
  std::array<std::byte, 6> random;
  crypto::random_bytes(random);

  std::string suffix;
  for (const std::byte value : random) {
    suffix += kHexDigits[static_cast<unsigned>(value) >> 4];
    suffix += kHexDigits[static_cast<unsigned>(value) & 0xf];
  }
  return suffix;
}

// As conversões passam por segundos porque datas distantes estourariam um inteiro de 64 bits em
// nanossegundos. O MSVC só oferece clock_cast; a libc++ 18 só oferece to_sys e from_sys.
std::int64_t to_unix_seconds(fs::file_time_type time) {
  const FileSeconds file_seconds = chrono::floor<chrono::seconds>(time);
#ifdef _MSC_VER
  const chrono::sys_seconds system_seconds = chrono::clock_cast<chrono::system_clock>(file_seconds);
#else
  const chrono::sys_seconds system_seconds = fs::file_time_type::clock::to_sys(file_seconds);
#endif
  return system_seconds.time_since_epoch().count();
}

fs::file_time_type from_unix_seconds(std::int64_t seconds) {
  const chrono::sys_seconds system_seconds{chrono::seconds(seconds)};
#ifdef _MSC_VER
  const FileSeconds file_seconds = chrono::clock_cast<fs::file_time_type::clock>(system_seconds);
#else
  const FileSeconds file_seconds = fs::file_time_type::clock::from_sys(system_seconds);
#endif
  return chrono::time_point_cast<fs::file_time_type::duration>(file_seconds);
}

std::unexpected<Error> filesystem_error(const std::string& action, const fs::path& path,
                                        const std::error_code& cause) {
  return make_error(ErrorCode::Io, action + " " + to_utf8(path) + ": " + cause.message());
}

ScopedPathRemover::~ScopedPathRemover() {
  if (active_) {
    std::error_code ignored;  // um destrutor não tem como informar uma falha
    fs::remove_all(path_, ignored);
  }
}

}  // namespace vanta::detail
