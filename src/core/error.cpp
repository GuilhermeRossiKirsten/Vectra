#include "vanta/core/error.hpp"

namespace vanta {

std::string_view to_string(ErrorCode code) noexcept {
  switch (code) {
    case ErrorCode::Io:
      return "io";
    case ErrorCode::InvalidArgument:
      return "invalid-argument";
    case ErrorCode::InvalidFormat:
      return "invalid-format";
    case ErrorCode::AuthenticationFailed:
      return "authentication-failed";
    case ErrorCode::LimitExceeded:
      return "limit-exceeded";
    case ErrorCode::Unsupported:
      return "unsupported";
    case ErrorCode::Cancelled:
      return "cancelled";
    case ErrorCode::Internal:
      return "internal";
  }
  return "unknown";
}

}  // namespace vanta
