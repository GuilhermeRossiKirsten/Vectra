// Aviso de andamento para quem chamou a biblioteca.
#pragma once

#include "vanta/archive/archive.hpp"

namespace vanta::detail {

// O callback é opcional. Se ele pedir para parar, a operação termina com ErrorCode::Cancelled, e os
// guardiões de cada operação removem os arquivos temporários normalmente.
[[nodiscard]] inline Result<void> report_progress(const ProgressCallback& callback,
                                                  const Progress& progress) {
  if (callback && !callback(progress)) {
    return make_error(ErrorCode::Cancelled, "operation cancelled");
  }
  return {};
}

}  // namespace vanta::detail
