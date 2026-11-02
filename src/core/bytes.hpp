// Conversão entre inteiros e bytes, para escrever e ler o formato binário.
//
// Todo inteiro em disco usa little-endian (byte menos significativo primeiro), para que um arquivo
// criado em uma máquina seja lido igual em qualquer outra, independentemente da CPU.
#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vanta::detail {

// Monta uma sequência de bytes, um campo de cada vez.
class ByteWriter {
 public:
  void write_u8(std::uint8_t value) { write_little_endian(value, 1); }
  void write_u16(std::uint16_t value) { write_little_endian(value, 2); }
  void write_u32(std::uint32_t value) { write_little_endian(value, 4); }
  void write_u64(std::uint64_t value) { write_little_endian(value, 8); }
  void write_bytes(std::span<const std::byte> data) {
    bytes_.insert(bytes_.end(), data.begin(), data.end());
  }
  void write_text(std::string_view text) { write_bytes(std::as_bytes(std::span(text))); }

  [[nodiscard]] std::size_t size() const { return bytes_.size(); }
  [[nodiscard]] std::vector<std::byte> take() { return std::move(bytes_); }

  // Para estruturas de tamanho fixo. Size precisa ser exatamente o número de bytes escritos.
  template <std::size_t Size>
  [[nodiscard]] std::array<std::byte, Size> take_array() const {
    assert(bytes_.size() == Size);
    std::array<std::byte, Size> result{};
    std::ranges::copy(bytes_, result.begin());
    return result;
  }

 private:
  void write_little_endian(std::uint64_t value, int byte_count) {
    for (int index = 0; index < byte_count; ++index) {
      bytes_.push_back(static_cast<std::byte>((value >> (8 * index)) & 0xff));
    }
  }

  std::vector<std::byte> bytes_;
};

// Lê campos em sequência com verificação de limites.
//
// Uma leitura além do fim não aborta: devolve zero e marca a falha, que fica registrada até o final
// (`ok()` passa a ser false). Assim o código pode ler vários campos seguidos e conferir uma vez só.
class ByteReader {
 public:
  explicit ByteReader(std::span<const std::byte> input) : input_(input) {}

  std::uint8_t read_u8() { return static_cast<std::uint8_t>(read_little_endian(1)); }
  std::uint16_t read_u16() { return static_cast<std::uint16_t>(read_little_endian(2)); }
  std::uint32_t read_u32() { return static_cast<std::uint32_t>(read_little_endian(4)); }
  std::uint64_t read_u64() { return read_little_endian(8); }

  // A faixa devolvida aponta para a entrada original: nada é copiado.
  std::span<const std::byte> read_bytes(std::size_t count) {
    if (!has_available(count)) {
      return {};
    }
    const auto bytes = input_.subspan(position_, count);
    position_ += count;
    return bytes;
  }

  void read_into(std::span<std::byte> destination) {
    std::ranges::copy(read_bytes(destination.size()), destination.begin());
  }

  std::string read_text(std::size_t size) {
    const auto bytes = read_bytes(size);
    if (bytes.empty()) {
      return {};
    }
    return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
  }

  [[nodiscard]] bool ok() const { return ok_; }
  [[nodiscard]] bool at_end() const { return ok_ && position_ == input_.size(); }
  [[nodiscard]] std::size_t remaining() const { return ok_ ? input_.size() - position_ : 0; }

 private:
  bool has_available(std::size_t count) {
    if (ok_ && count > input_.size() - position_) {
      ok_ = false;
    }
    return ok_;
  }

  std::uint64_t read_little_endian(std::size_t byte_count) {
    const auto bytes = read_bytes(byte_count);
    std::uint64_t value = 0;
    for (std::size_t index = 0; index < bytes.size(); ++index) {
      value |= static_cast<std::uint64_t>(bytes[index]) << (8 * index);
    }
    return value;
  }

  std::span<const std::byte> input_;
  std::size_t position_ = 0;
  bool ok_ = true;
};

}  // namespace vanta::detail
