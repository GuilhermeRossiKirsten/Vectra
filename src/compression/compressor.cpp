#include "vanta/compression/compressor.hpp"

#include <lz4.h>
#include <lz4hc.h>
#include <zstd.h>

#include <limits>
#include <string>

#include "vanta/core/limits.hpp"

namespace vanta {

namespace {

using Bytes = std::vector<std::byte>;

// As bibliotecas C trabalham com `char*`; aqui o código usa `std::byte`.
const char* as_chars(std::span<const std::byte> bytes) {
  return reinterpret_cast<const char*>(bytes.data());
}
char* as_chars(std::span<std::byte> bytes) {
  return reinterpret_cast<char*>(bytes.data());
}

// Barreira contra "bombas de descompressão": dados mínimos que declaram um tamanho enorme.
Result<void> check_declared_size(std::uint64_t original_size) {
  if (original_size > limits::kMaxChunkSize) {
    return make_error(ErrorCode::LimitExceeded, "declared chunk size exceeds limit");
  }
  return {};
}

// Algoritmo "None": copia os dados sem comprimir.
class StoredCompressor final : public Compressor {
 public:
  Result<Bytes> compress(std::span<const std::byte> data) const override {
    return Bytes(data.begin(), data.end());
  }

  Result<Bytes> decompress(std::span<const std::byte> compressed,
                           std::uint64_t original_size) const override {
    VANTA_TRY(check_declared_size(original_size));
    if (compressed.size() != original_size) {
      return make_error(ErrorCode::InvalidFormat, "stored chunk size mismatch");
    }
    return Bytes(compressed.begin(), compressed.end());
  }
};

class ZstdCompressor final : public Compressor {
 public:
  explicit ZstdCompressor(int level) : level_(level) {}

  Result<Bytes> compress(std::span<const std::byte> data) const override {
    Bytes output(ZSTD_compressBound(data.size()));
    const std::size_t compressed_size =
        ZSTD_compress(output.data(), output.size(), data.data(), data.size(), level_);
    if (ZSTD_isError(compressed_size)) {
      return make_error(ErrorCode::Internal, ZSTD_getErrorName(compressed_size));
    }
    output.resize(compressed_size);
    return output;
  }

  Result<Bytes> decompress(std::span<const std::byte> compressed,
                           std::uint64_t original_size) const override {
    VANTA_TRY(check_declared_size(original_size));

    // O frame Zstandard informa o próprio tamanho. Se ele divergir do esperado, nem tentamos.
    const unsigned long long frame_size =
        ZSTD_getFrameContentSize(compressed.data(), compressed.size());
    if (frame_size == ZSTD_CONTENTSIZE_ERROR) {
      return make_error(ErrorCode::InvalidFormat, "invalid zstd frame");
    }
    if (frame_size != ZSTD_CONTENTSIZE_UNKNOWN && frame_size != original_size) {
      return make_error(ErrorCode::InvalidFormat, "zstd content size mismatch");
    }

    Bytes output(original_size);
    const std::size_t decompressed_size =
        ZSTD_decompress(output.data(), output.size(), compressed.data(), compressed.size());
    if (ZSTD_isError(decompressed_size)) {
      return make_error(ErrorCode::InvalidFormat, ZSTD_getErrorName(decompressed_size));
    }
    if (decompressed_size != original_size) {
      return make_error(ErrorCode::InvalidFormat, "zstd output size mismatch");
    }
    return output;
  }

 private:
  int level_;
};

class Lz4Compressor final : public Compressor {
 public:
  explicit Lz4Compressor(int level) : level_(level) {}

  Result<Bytes> compress(std::span<const std::byte> data) const override {
    if (data.size() > static_cast<std::size_t>(LZ4_MAX_INPUT_SIZE)) {
      return make_error(ErrorCode::LimitExceeded, "input too large for lz4");
    }
    const int input_size = static_cast<int>(data.size());
    Bytes output(static_cast<std::size_t>(LZ4_compressBound(input_size)));
    const int capacity = static_cast<int>(output.size());

    const char* source = as_chars(data);
    char* destination = as_chars(std::span(output));
    const int compressed_size =
        level_ == 1 ? LZ4_compress_default(source, destination, input_size, capacity)
                    : LZ4_compress_HC(source, destination, input_size, capacity, level_);
    if (compressed_size <= 0) {
      return make_error(ErrorCode::Internal, "lz4 compression failed");
    }
    output.resize(static_cast<std::size_t>(compressed_size));
    return output;
  }

  Result<Bytes> decompress(std::span<const std::byte> compressed,
                           std::uint64_t original_size) const override {
    VANTA_TRY(check_declared_size(original_size));
    if (compressed.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
      return make_error(ErrorCode::LimitExceeded, "compressed chunk too large");
    }
    Bytes output(original_size);
    const int decompressed_size =
        LZ4_decompress_safe(as_chars(compressed), as_chars(std::span(output)),
                            static_cast<int>(compressed.size()), static_cast<int>(original_size));
    if (decompressed_size < 0 || static_cast<std::uint64_t>(decompressed_size) != original_size) {
      return make_error(ErrorCode::InvalidFormat, "lz4 decompression failed or size mismatch");
    }
    return output;
  }

 private:
  int level_;
};

}  // namespace

Result<CompressionAlgorithm> compression_from_id(std::uint8_t id) {
  switch (id) {
    case static_cast<std::uint8_t>(CompressionAlgorithm::None):
      return CompressionAlgorithm::None;
    case static_cast<std::uint8_t>(CompressionAlgorithm::Zstandard):
      return CompressionAlgorithm::Zstandard;
    case static_cast<std::uint8_t>(CompressionAlgorithm::LZ4):
      return CompressionAlgorithm::LZ4;
  }
  return make_error(ErrorCode::Unsupported, "unknown compression algorithm id");
}

Result<std::unique_ptr<Compressor>> make_compressor(CompressionAlgorithm algorithm, int level) {
  switch (algorithm) {
    case CompressionAlgorithm::None:
      return std::make_unique<StoredCompressor>();

    case CompressionAlgorithm::Zstandard:
      if (level < 1 || level > ZSTD_maxCLevel()) {
        return make_error(ErrorCode::InvalidArgument,
                          "zstd level must be between 1 and " + std::to_string(ZSTD_maxCLevel()));
      }
      return std::make_unique<ZstdCompressor>(level);

    case CompressionAlgorithm::LZ4:
      if (level < 1 || level > LZ4HC_CLEVEL_MAX) {
        return make_error(ErrorCode::InvalidArgument,
                          "lz4 level must be between 1 and " + std::to_string(LZ4HC_CLEVEL_MAX));
      }
      return std::make_unique<Lz4Compressor>(level);
  }
  return make_error(ErrorCode::Unsupported, "unknown compression algorithm");
}

}  // namespace vanta
