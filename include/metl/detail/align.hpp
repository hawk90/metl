#pragma once

// Bytes to skip to reach an alignment, shared by the bump allocators.

#include "metl/config.hpp"
#include "metl/detail/abi.hpp"

#include <cstddef>
#include <cstdint>

namespace metl {
METL_DETAIL_ABI_BEGIN
namespace detail {

/// @brief The bytes from `address` up to the next multiple of `alignment`.
/// Aborts, at every hardening level, unless `alignment` is a power of two: any
/// other value would give a misaligned address.
inline std::size_t padding_to_align(const void* address, std::size_t alignment) noexcept {
  const bool power_of_two = alignment != 0 && (alignment & (alignment - 1)) == 0;
  METL_HARDEN(power_of_two);
  return static_cast<std::size_t>(std::uintptr_t{0} - reinterpret_cast<std::uintptr_t>(address)) &
         (alignment - 1);
}

}  // namespace detail
METL_DETAIL_ABI_END
}  // namespace metl
