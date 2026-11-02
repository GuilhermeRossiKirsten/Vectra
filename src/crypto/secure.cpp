#include "vanta/crypto/secure.hpp"

#include <sodium.h>

#include <cstdlib>
#include <new>
#include <utility>

namespace vanta::crypto {

void init() noexcept {
  // Sem a libsodium inicializada não há criptografia confiável, então encerrar é o mais seguro.
  if (sodium_init() < 0) {
    std::abort();
  }
}

void random_bytes(std::span<std::byte> destination) noexcept {
  init();
  randombytes_buf(destination.data(), destination.size());
}

bool ct_equal(std::span<const std::byte> first, std::span<const std::byte> second) noexcept {
  if (first.size() != second.size()) {
    return false;
  }
  init();
  return sodium_memcmp(first.data(), second.data(), first.size()) == 0;
}

void wipe(std::span<std::byte> data) noexcept {
  if (!data.empty()) {
    sodium_memzero(data.data(), data.size());
  }
}

SecureBytes::SecureBytes(std::size_t size) {
  init();
  if (size == 0) {
    return;
  }
  void* memory = sodium_malloc(size);
  if (memory == nullptr) {
    throw std::bad_alloc();
  }
  sodium_memzero(memory, size);  // sodium_malloc preenche a memória com um padrão diferente de zero
  data_ = static_cast<std::byte*>(memory);
  size_ = size;
}

SecureBytes::~SecureBytes() {
  release();
}

SecureBytes::SecureBytes(SecureBytes&& other) noexcept
    : data_(std::exchange(other.data_, nullptr)), size_(std::exchange(other.size_, 0)) {}

SecureBytes& SecureBytes::operator=(SecureBytes&& other) noexcept {
  if (this != &other) {
    release();
    data_ = std::exchange(other.data_, nullptr);
    size_ = std::exchange(other.size_, 0);
  }
  return *this;
}

void SecureBytes::release() noexcept {
  if (data_ != nullptr) {
    sodium_free(data_);  // sodium_free apaga o conteúdo antes de liberar a memória
  }
  data_ = nullptr;
  size_ = 0;
}

}  // namespace vanta::crypto
