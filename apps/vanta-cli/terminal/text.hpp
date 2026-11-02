// Funções puras de texto usadas pela interface: não tocam no terminal, então são fáceis de testar.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace vanta::cli {

// Em UTF-8, um caractere ocupa de 1 a 4 bytes, e os bytes depois do primeiro têm a forma 10xxxxxx.
[[nodiscard]] bool is_continuation_byte(char byte);

// Toda conversão entre caminho e texto passa por estas funções. `path.string()` e `path(texto)`
// usariam a página de código do Windows, que não representa todos os nomes de arquivo: dependendo
// do nome, o resultado sairia errado ou uma exceção seria lançada.
[[nodiscard]] std::string path_to_text(const std::filesystem::path& path);
[[nodiscard]] std::filesystem::path text_to_path(std::string_view text);

// Quantidade de caracteres de um texto UTF-8, que pode ser menor que a quantidade de bytes.
[[nodiscard]] std::size_t character_count(std::string_view text);

// Trecho de `text` a partir do caractere `first`, com até `count` caracteres.
[[nodiscard]] std::string slice_characters(std::string_view text, std::size_t first,
                                           std::size_t count);

// Troca caracteres de controle por "�". Todo texto vindo de um arquivo .vanta passa por aqui antes
// de ir para a tela: um nome de arquivo malicioso poderia conter comandos para o terminal, capazes
// de apagar a tela ou forjar mensagens.
[[nodiscard]] std::string printable(std::string_view text);

// Acrescenta espaços à direita até `width` caracteres.
[[nodiscard]] std::string pad_right(std::string_view text, std::size_t width);

// "/home/usuario/projetos/longo.txt" vira "/home/usu…os/longo.txt", com no máximo `max_characters`.
[[nodiscard]] std::string shorten_middle(std::string_view text, std::size_t max_characters);

[[nodiscard]] std::string format_bytes(std::uint64_t bytes);
[[nodiscard]] std::string format_duration(double seconds);
[[nodiscard]] std::string format_mode(std::uint32_t mode);      // 0644 vira "rw-r--r--"
[[nodiscard]] std::string format_time(std::int64_t unix_time);  // no fuso horário local

// Barra com `width` caracteres. `fraction` vai de 0 a 1.
[[nodiscard]] std::string render_progress_bar(double fraction, std::size_t width);

}  // namespace vanta::cli
