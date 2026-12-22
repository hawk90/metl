#pragma once
/// @file
/// @brief Empties a container when the scope ends, by return or by exception.
///
/// A move that takes the elements one by one leaves moved-from ones behind
/// until it is done. In a container that orders or hashes its elements those no
/// longer sit where their value says, so a move that throws part-way must not leave them in the
/// source: a lookup would miss elements, or find one key twice. Clearing on the
/// way out covers the finished move and the abandoned one alike.
///
/// Progress guarantee: that of the container's `clear()`.
#include "metl/detail/abi.hpp"

namespace metl {
METL_DETAIL_ABI_BEGIN
namespace detail {

template <typename Container>
class clear_on_exit {
 public:
  explicit clear_on_exit(Container& target) noexcept : target_(target) {}
  clear_on_exit(const clear_on_exit&) = delete;
  clear_on_exit& operator=(const clear_on_exit&) = delete;
  clear_on_exit(clear_on_exit&&) = delete;
  clear_on_exit& operator=(clear_on_exit&&) = delete;
  ~clear_on_exit() { target_.clear(); }

 private:
  Container& target_;
};

}  // namespace detail
METL_DETAIL_ABI_END
}  // namespace metl
