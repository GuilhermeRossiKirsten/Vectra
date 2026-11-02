#include "vanta/crypto/hash.hpp"

#include <blake3.h>

#include <cstdint>

namespace vanta::crypto {

namespace {

std::uint8_t* as_output(Digest& digest) {
  return reinterpret_cast<std::uint8_t*>(digest.data());
}

}  // namespace

struct Blake3Hasher::State {
  blake3_hasher hasher;
};

Digest blake3(std::span<const std::byte> data) noexcept {
  blake3_hasher hasher;
  blake3_hasher_init(&hasher);
  blake3_hasher_update(&hasher, data.data(), data.size());

  Digest digest;
  blake3_hasher_finalize(&hasher, as_output(digest), digest.size());
  return digest;
}

Blake3Hasher::Blake3Hasher() : state_(std::make_unique<State>()) {
  blake3_hasher_init(&state_->hasher);
}

Blake3Hasher::~Blake3Hasher() = default;
Blake3Hasher::Blake3Hasher(Blake3Hasher&&) noexcept = default;
Blake3Hasher& Blake3Hasher::operator=(Blake3Hasher&&) noexcept = default;

void Blake3Hasher::update(std::span<const std::byte> data) noexcept {
  blake3_hasher_update(&state_->hasher, data.data(), data.size());
}

Digest Blake3Hasher::finalize() const noexcept {
  Digest digest;
  blake3_hasher_finalize(&state_->hasher, as_output(digest), digest.size());
  return digest;
}

}  // namespace vanta::crypto
