// A parte do terminal que muda de um sistema operacional para outro.
//
// O restante da interface só conhece estas funções. Há duas implementações, e o CMake compila uma
// delas: console_posix.cpp (Linux e macOS) ou console_windows.cpp.
//
// As duas entregam a entrada no mesmo formato: texto em UTF-8 e teclas especiais como sequências
// ANSI. Assim, `decode_key` funciona igual em qualquer sistema.
#pragma once

#include <atomic>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>

#include "terminal/terminal.hpp"

namespace vanta::cli::console {

// Avisos que chegam de fora do fluxo normal do programa: de um tratador de sinal no Unix e de outra
// thread no Windows. Um tratador só pode fazer operações muito simples, como escrever em um atomic
// que não usa travas. O trabalho de verdade acontece depois, no código normal, que confere estas
// marcas.
static_assert(std::atomic<bool>::is_always_lock_free);
inline std::atomic<bool> interrupt_pending{false};    // Ctrl+C
inline std::atomic<bool> termination_pending{false};  // pedido para encerrar ou janela fechada
inline std::atomic<bool> resize_pending{false};       // a janela mudou de tamanho

// Verdadeiro quando a entrada e a saída estão ligadas a um terminal que a interface sabe usar.
[[nodiscard]] bool is_interactive();

// Liga o modo cru e guarda a configuração anterior, que `leave_raw_mode` restaura.
void enter_raw_mode();
void leave_raw_mode();

// Espera entrada por até `timeout_ms` e a copia para `destination`. Devolve quantos bytes copiou;
// zero significa que nada chegou a tempo.
[[nodiscard]] std::size_t read_input(std::span<char> destination, int timeout_ms);

// Escreve na tela. Usada enquanto a interface está aberta.
void write_output(std::string_view text);

[[nodiscard]] std::optional<TerminalSize> window_size();

// Mensagens fora da interface, como a ajuda de `--help`.
void print_message(std::string_view text);
void print_error(std::string_view text);

}  // namespace vanta::cli::console
