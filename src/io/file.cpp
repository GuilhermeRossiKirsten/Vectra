#include "vanta/io/file.hpp"

#include <cerrno>
#include <limits>
#include <string>
#include <system_error>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace vanta::io {

namespace {

// A biblioteca padrão de C não trata arquivos acima de 2 GiB em todas as plataformas. Estas funções
// reúnem em um lugar só as chamadas de 64 bits de cada sistema.
#ifdef _WIN32
using FileOffset = __int64;
int seek_to(std::FILE* file, FileOffset offset, int origin) {
  return _fseeki64(file, offset, origin);
}
FileOffset current_position(std::FILE* file) {
  return _ftelli64(file);
}
int sync_to_disk(std::FILE* file) {
  return _commit(_fileno(file));
}
#else
using FileOffset = off_t;
int seek_to(std::FILE* file, FileOffset offset, int origin) {
  return fseeko(file, offset, origin);
}
FileOffset current_position(std::FILE* file) {
  return ftello(file);
}
int sync_to_disk(std::FILE* file) {
  return fsync(fileno(file));
}
#endif

// Transforma o `errno` da última chamada em um Error com mensagem legível.
std::unexpected<Error> system_error(const char* operation) {
  const std::string reason = std::generic_category().message(errno);
  return make_error(ErrorCode::Io, std::string(operation) + ": " + reason);
}

std::unexpected<Error> closed_file_error() {
  return make_error(ErrorCode::InvalidArgument, "operation on a closed file");
}

std::FILE* open_handle(const std::filesystem::path& path, OpenMode mode) {
#ifdef _WIN32
  return _wfopen(path.c_str(), mode == OpenMode::Read ? L"rb" : L"wb");
#else
  return std::fopen(path.c_str(), mode == OpenMode::Read ? "rb" : "wb");
#endif
}

}  // namespace

Result<File> File::open(const std::filesystem::path& path, OpenMode mode) {
  std::FILE* handle = open_handle(path, mode);
  if (handle == nullptr) {
    return system_error("open");
  }
  File file;
  file.handle_.reset(handle);
  return file;
}

Result<std::size_t> File::read(std::span<std::byte> destination) {
  if (!handle_) {
    return closed_file_error();
  }
  const std::size_t bytes_read =
      std::fread(destination.data(), 1, destination.size(), handle_.get());
  if (bytes_read < destination.size() && std::ferror(handle_.get()) != 0) {
    return system_error("read");
  }
  return bytes_read;
}

Result<void> File::read_exact(std::span<std::byte> destination) {
  const auto bytes_read = read(destination);
  VANTA_TRY(bytes_read);
  if (*bytes_read != destination.size()) {
    return make_error(ErrorCode::InvalidFormat, "unexpected end of file (truncated archive?)");
  }
  return {};
}

Result<void> File::write(std::span<const std::byte> data) {
  if (!handle_) {
    return closed_file_error();
  }
  if (std::fwrite(data.data(), 1, data.size(), handle_.get()) != data.size()) {
    return system_error("write");
  }
  return {};
}

Result<void> File::seek(std::uint64_t offset) {
  if (!handle_) {
    return closed_file_error();
  }
  if (offset > static_cast<std::uint64_t>(std::numeric_limits<FileOffset>::max())) {
    return make_error(ErrorCode::InvalidArgument, "seek offset too large");
  }
  if (seek_to(handle_.get(), static_cast<FileOffset>(offset), SEEK_SET) != 0) {
    return system_error("seek");
  }
  return {};
}

Result<void> File::flush() {
  if (!handle_) {
    return closed_file_error();
  }
  if (std::fflush(handle_.get()) != 0) {
    return system_error("flush");
  }
  return {};
}

Result<void> File::sync() {
  VANTA_TRY(flush());
  if (sync_to_disk(handle_.get()) != 0) {
    return system_error("sync");
  }
  return {};
}

Result<std::uint64_t> File::size() const {
  if (!handle_) {
    return closed_file_error();
  }
  // Vai até o fim para descobrir o tamanho e depois volta para onde estava.
  const FileOffset original_position = current_position(handle_.get());
  if (original_position < 0 || seek_to(handle_.get(), 0, SEEK_END) != 0) {
    return system_error("seek");
  }
  const FileOffset end_position = current_position(handle_.get());
  if (end_position < 0 || seek_to(handle_.get(), original_position, SEEK_SET) != 0) {
    return system_error("seek");
  }
  return static_cast<std::uint64_t>(end_position);
}

}  // namespace vanta::io
