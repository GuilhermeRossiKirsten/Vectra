#include "terminal/secret_buffer.hpp"

#include "terminal/text.hpp"

namespace vanta::cli {

bool SecretBuffer::append(char byte) {
  if (size_ == kCapacity) {
    return false;
  }
  memory_.span()[size_] = static_cast<std::byte>(byte);
  ++size_;
  return true;
}

void SecretBuffer::remove_last_character() {
  while (size_ > 0) {
    --size_;
    const std::byte removed = memory_.span()[size_];
    memory_.span()[size_] = std::byte{0};
    if (!is_continuation_byte(static_cast<char>(removed))) {
      return;
    }
  }
}

void SecretBuffer::clear() {
  crypto::wipe(memory_.span());
  size_ = 0;
}

std::string_view SecretBuffer::view() const {
  return {reinterpret_cast<const char*>(memory_.span().data()), size_};
}

bool SecretBuffer::equals(const SecretBuffer& other) const {
  return crypto::ct_equal(memory_.span().first(size_), other.memory_.span().first(other.size_));
}

}  // namespace vanta::cli
