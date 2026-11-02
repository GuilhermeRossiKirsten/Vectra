// Primeira etapa do pack: descobrir o que vai para dentro do arquivo .vanta.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "vanta/core/error.hpp"

namespace vanta::detail {

struct SourceItem {
  std::filesystem::path path;  // onde o item está no disco
  std::string archive_path;    // como ele se chamará dentro do arquivo .vanta
  bool is_directory = false;
  std::uint64_t size = 0;  // tamanho no momento da descoberta; usado só para calcular o progresso
  std::uint32_t mode = 0;
  std::int64_t mtime_unix = 0;
};

struct DiscoveredSources {
  std::vector<SourceItem> items;
  std::uint64_t skipped = 0;
  std::uint64_t total_bytes = 0;
};

// Percorre `source`, que pode ser um arquivo ou uma pasta. Os itens saem ordenados, para que a
// mesma entrada gere sempre a mesma ordem, e uma pasta aparece sempre antes do conteúdo dela.
//
// `archive_path` é ignorado se estiver dentro de `source`, para o .vanta não guardar a si mesmo.
// Links simbólicos e arquivos especiais não são seguidos nem guardados. Um link poderia apontar
// para qualquer lugar do disco, e guardá-lo incluiria dados de fora da pasta escolhida.
[[nodiscard]] Result<DiscoveredSources> discover_sources(const std::filesystem::path& source,
                                                         const std::filesystem::path& archive_path);

}  // namespace vanta::detail
