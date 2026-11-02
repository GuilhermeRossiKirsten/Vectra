#include "vanta/format/manifest.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <ranges>
#include <set>

#include "core/bytes.hpp"
#include "vanta/core/limits.hpp"

namespace vanta::format {

namespace {

constexpr std::string_view kManifestLabel = "MANIFEST";

// Menor entrada possível: um caminho de 1 byte somado aos campos de tamanho fixo.
constexpr std::size_t kMinEntrySize = 1 + 2 + 1 + 4 * 8 + 4 + 8 + crypto::kDigestSize;

constexpr std::uint32_t kMaxMode = 0777;

std::span<const std::byte> manifest_label() {
  return std::as_bytes(std::span(kManifestLabel));
}

std::string to_upper_ascii(std::string_view text) {
  std::string result(text);
  for (char& character : result) {
    character = static_cast<char>(std::toupper(static_cast<unsigned char>(character)));
  }
  return result;
}

std::string to_lower_ascii(std::string_view text) {
  std::string result(text);
  for (char& character : result) {
    character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
  }
  return result;
}

// No Windows, "con" ou "NUL.txt" abrem um dispositivo em vez de um arquivo.
bool is_windows_device_name(std::string_view component) {
  const std::string base_name = to_upper_ascii(component.substr(0, component.find('.')));
  constexpr std::array<std::string_view, 4> kDevices{"CON", "PRN", "AUX", "NUL"};
  if (std::ranges::find(kDevices, base_name) != kDevices.end()) {
    return true;
  }
  // COM1 a COM9 e LPT1 a LPT9.
  const bool is_port =
      base_name.size() == 4 && (base_name.starts_with("COM") || base_name.starts_with("LPT"));
  return is_port && base_name[3] >= '1' && base_name[3] <= '9';
}

bool is_forbidden_character(char character) {
  constexpr std::string_view kForbidden = "\\:*?\"<>|";
  const auto code = static_cast<unsigned char>(character);
  const bool is_control_character = code < 0x20 || code == 0x7f;
  return is_control_character || kForbidden.contains(character);
}

// Uma linha da tabela 3-7 do padrão Unicode, que define as sequências UTF-8 válidas. Os limites do
// segundo byte são o que recusa as formas perigosas.
struct Utf8Rule {
  unsigned char first_min;
  unsigned char first_max;
  std::size_t size;
  unsigned char second_min;
  unsigned char second_max;
};

constexpr std::array<Utf8Rule, 8> kUtf8Rules{{
    {0xc2, 0xdf, 2, 0x80, 0xbf},
    {0xe0, 0xe0, 3, 0xa0, 0xbf},  // E0 80..9F seria uma forma longa demais
    {0xe1, 0xec, 3, 0x80, 0xbf},
    {0xed, 0xed, 3, 0x80, 0x9f},  // ED A0..BF seriam pares substitutos do UTF-16
    {0xee, 0xef, 3, 0x80, 0xbf},
    {0xf0, 0xf0, 4, 0x90, 0xbf},  // F0 80..8F seria uma forma longa demais
    {0xf1, 0xf3, 4, 0x80, 0xbf},
    {0xf4, 0xf4, 4, 0x80, 0x8f},  // F4 90 em diante passaria de U+10FFFF
}};

bool is_utf8_continuation(char byte) {
  return (static_cast<unsigned char>(byte) & 0xc0) == 0x80;
}

// Quantos bytes tem o caractere no início de `text`. Zero indica uma sequência inválida.
std::size_t utf8_sequence_size(std::string_view text) {
  const auto first = static_cast<unsigned char>(text[0]);
  if (first < 0x80) {
    return 1;
  }
  for (const Utf8Rule& rule : kUtf8Rules) {
    if (first < rule.first_min || first > rule.first_max) {
      continue;
    }
    if (text.size() < rule.size) {
      return 0;
    }
    const auto second = static_cast<unsigned char>(text[1]);
    const bool second_is_valid = second >= rule.second_min && second <= rule.second_max;
    const bool rest_is_valid =
        std::ranges::all_of(text.substr(2, rule.size - 2), is_utf8_continuation);
    return second_is_valid && rest_is_valid ? rule.size : 0;
  }
  return 0;
}

bool is_valid_utf8(std::string_view text) {
  while (!text.empty()) {
    const std::size_t size = utf8_sequence_size(text);
    if (size == 0) {
      return false;
    }
    text.remove_prefix(size);
  }
  return true;
}

std::unexpected<Error> unsafe_path(const std::string& reason) {
  return make_error(ErrorCode::InvalidFormat, "unsafe path: " + reason);
}

// Um componente é o trecho entre duas barras: em "a/b.txt", os componentes são "a" e "b.txt".
Result<void> validate_path_component(std::string_view component) {
  if (component.empty()) {
    return unsafe_path("empty component");
  }
  if (component == "." || component == "..") {
    return unsafe_path("dot component");
  }
  if (component.size() > limits::kMaxPathComponentSize) {
    return unsafe_path("component too long");
  }
  // O Windows removeria ponto e espaço finais, e "a." viraria o mesmo arquivo que "a".
  if (component.back() == '.' || component.back() == ' ') {
    return unsafe_path("trailing dot or space");
  }
  if (is_windows_device_name(component)) {
    return unsafe_path("reserved device name");
  }
  if (std::ranges::any_of(component, is_forbidden_character)) {
    return unsafe_path("forbidden character");
  }
  return {};
}

std::uint64_t chunks_needed(std::uint64_t file_size, std::uint64_t chunk_size) {
  const bool has_partial_chunk = file_size % chunk_size != 0;
  return file_size / chunk_size + (has_partial_chunk ? 1 : 0);
}

// Pastas não têm dados; arquivos precisam ter exatamente os chunks que seu tamanho exige.
Result<void> validate_entry_sizes(const ManifestEntry& entry, std::uint32_t chunk_size) {
  if (entry.type == EntryType::Directory) {
    if (entry.original_size != 0 || entry.stored_size != 0 || entry.chunk_count != 0) {
      return make_error(ErrorCode::InvalidFormat, "directory with data");
    }
    return {};
  }
  if (entry.chunk_count != chunks_needed(entry.original_size, chunk_size)) {
    return make_error(ErrorCode::InvalidFormat, "chunk count inconsistent with file size");
  }
  if (entry.chunk_count == 0 && entry.stored_size != 0) {
    return make_error(ErrorCode::InvalidFormat, "empty file with stored data");
  }
  return {};
}

Result<void> validate_entry(const ManifestEntry& entry, std::uint32_t chunk_size) {
  if (entry.type != EntryType::File && entry.type != EntryType::Directory) {
    return make_error(ErrorCode::Unsupported, "unknown entry type");
  }
  VANTA_TRY(validate_entry_path(entry.path));
  if (entry.mode > kMaxMode) {
    return make_error(ErrorCode::InvalidFormat, "invalid mode bits");
  }
  if (entry.mtime_unix < limits::kMinModificationTime ||
      entry.mtime_unix > limits::kMaxModificationTime) {
    return make_error(ErrorCode::InvalidFormat, "modification time out of range");
  }
  return validate_entry_sizes(entry, chunk_size);
}

void write_entry(detail::ByteWriter& writer, const ManifestEntry& entry) {
  writer.write_u8(static_cast<std::uint8_t>(entry.type));
  writer.write_u16(static_cast<std::uint16_t>(entry.path.size()));
  writer.write_text(entry.path);
  writer.write_u64(entry.original_size);
  writer.write_u64(entry.stored_size);
  writer.write_u64(entry.first_chunk);
  writer.write_u64(entry.chunk_count);
  writer.write_u32(entry.mode);
  writer.write_u64(static_cast<std::uint64_t>(entry.mtime_unix));
  writer.write_bytes(entry.content_hash);
}

ManifestEntry read_entry(detail::ByteReader& reader) {
  ManifestEntry entry;
  entry.type = static_cast<EntryType>(reader.read_u8());
  const std::uint16_t path_size = reader.read_u16();
  entry.path = reader.read_text(path_size);
  entry.original_size = reader.read_u64();
  entry.stored_size = reader.read_u64();
  entry.first_chunk = reader.read_u64();
  entry.chunk_count = reader.read_u64();
  entry.mode = reader.read_u32();
  entry.mtime_unix = static_cast<std::int64_t>(reader.read_u64());
  reader.read_into(entry.content_hash);
  return entry;
}

}  // namespace

Result<void> validate_entry_path(std::string_view path) {
  if (path.empty()) {
    return unsafe_path("empty");
  }
  if (path.size() > limits::kMaxPathSize) {
    return unsafe_path("too long");
  }
  // No Windows, o caminho é convertido para UTF-16, e essa conversão falha com bytes inválidos.
  if (!is_valid_utf8(path)) {
    return unsafe_path("invalid UTF-8");
  }
  // Um caminho absoluto ("/etc/passwd") vira um primeiro componente vazio e é recusado aqui.
  for (const auto component : path | std::views::split('/')) {
    VANTA_TRY(validate_path_component(std::string_view(component.begin(), component.end())));
  }
  return {};
}

Result<std::vector<std::byte>> serialize(const Manifest& manifest, std::uint32_t chunk_size) {
  if (manifest.entries.size() > limits::kMaxFileCount) {
    return make_error(ErrorCode::LimitExceeded, "too many entries");
  }

  detail::ByteWriter writer;
  writer.write_u64(manifest.entries.size());
  for (const ManifestEntry& entry : manifest.entries) {
    VANTA_TRY(validate_entry(entry, chunk_size));
    write_entry(writer, entry);
  }
  if (writer.size() > limits::kMaxManifestSize) {
    return make_error(ErrorCode::LimitExceeded, "manifest too large");
  }
  return writer.take();
}

Result<Manifest> parse_manifest(std::span<const std::byte> bytes, std::uint32_t chunk_size) {
  if (bytes.size() > limits::kMaxManifestSize) {
    return make_error(ErrorCode::LimitExceeded, "manifest too large");
  }

  detail::ByteReader reader(bytes);
  const std::uint64_t entry_count = reader.read_u64();

  // Toda entrada ocupa pelo menos kMinEntrySize bytes. Logo, a quantidade declarada não pode
  // exceder o que cabe nos bytes restantes, e um número absurdo não causa uma alocação gigante.
  const std::uint64_t max_entries_in_input = reader.remaining() / kMinEntrySize;
  if (!reader.ok() || entry_count > limits::kMaxFileCount || entry_count > max_entries_in_input) {
    return make_error(ErrorCode::InvalidFormat, "invalid entry count");
  }

  Manifest manifest;
  manifest.entries.reserve(static_cast<std::size_t>(entry_count));
  std::set<std::string> seen_paths;
  std::uint64_t next_chunk = 0;

  for (std::uint64_t index = 0; index < entry_count; ++index) {
    ManifestEntry entry = read_entry(reader);
    if (!reader.ok()) {
      return make_error(ErrorCode::InvalidFormat, "truncated manifest");
    }
    VANTA_TRY(validate_entry(entry, chunk_size));

    if (!seen_paths.insert(to_lower_ascii(entry.path)).second) {
      return make_error(ErrorCode::InvalidFormat, "duplicate path");
    }
    if (entry.first_chunk != next_chunk) {
      return make_error(ErrorCode::InvalidFormat, "chunk ranges are not contiguous");
    }
    if (entry.chunk_count > UINT64_MAX - next_chunk) {
      return make_error(ErrorCode::InvalidFormat, "chunk range overflow");
    }
    next_chunk += entry.chunk_count;
    manifest.entries.push_back(std::move(entry));
  }

  if (!reader.at_end()) {
    return make_error(ErrorCode::InvalidFormat, "trailing bytes in manifest");
  }
  return manifest;
}

Result<std::vector<std::byte>> seal_manifest(std::span<const std::byte> manifest_bytes,
                                             const crypto::AeadCipher* cipher) {
  if (cipher == nullptr) {
    return std::vector<std::byte>(manifest_bytes.begin(), manifest_bytes.end());
  }
  return cipher->seal(0, manifest_label(), manifest_bytes);
}

Result<std::vector<std::byte>> open_manifest(std::span<const std::byte> manifest_blob,
                                             const crypto::AeadCipher* cipher) {
  if (manifest_blob.size() > limits::kMaxManifestSize + crypto::kTagSize) {
    return make_error(ErrorCode::LimitExceeded, "manifest too large");
  }
  if (cipher == nullptr) {
    return std::vector<std::byte>(manifest_blob.begin(), manifest_blob.end());
  }
  return cipher->open(0, manifest_label(), manifest_blob);
}

}  // namespace vanta::format
