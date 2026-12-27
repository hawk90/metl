#include "metl_check.hpp"

#include <cstddef>
#include <type_traits>

#include <metl/type_traits.hpp>

namespace {

struct aggregate {
  int value;
};

// Exactly 16 bytes, so alignas adds no padding (MSVC C4324 under /WX).
struct alignas(16) over_aligned {
  unsigned char bytes[16];
};

static_assert(std::is_same_v<metl::remove_cvref_t<const int&>, int>, "remove_cvref_t strips const and &");
static_assert(std::is_same_v<metl::remove_cvref_t<volatile int&&>, int>,
              "remove_cvref_t strips volatile and &&");
static_assert(std::is_same_v<metl::remove_cvref_t<const int*>, const int*>,
              "remove_cvref_t keeps pointee const");

static_assert(sizeof(metl::storage_for<aggregate>) == sizeof(aggregate), "storage_for is one T's size");
static_assert(alignof(metl::storage_for<over_aligned>) == alignof(over_aligned),
              "storage_for is T's alignment");

}  // namespace

// #561: the std copies are gone from metl::. Each probe name below is also
// declared in `fallback`; with both namespaces visible, a name metl:: still
// declared is ambiguous and this test stops compiling.
namespace fallback {
struct absent {};
template <bool, typename = void>
using enable_if_t = absent;
template <typename...>
using void_t = absent;
using false_type = absent;
template <typename...>
constexpr bool is_detected_v = false;
template <typename...>
constexpr bool is_constructible_from_v = false;
template <typename...>
using aligned_storage_t = absent;
template <typename...>
constexpr bool is_trivially_copyable_v = false;
}  // namespace fallback

namespace removed_names {
using namespace metl;      // NOLINT(google-build-using-namespace)
using namespace fallback;  // NOLINT(google-build-using-namespace)
static_assert(std::is_same_v<enable_if_t<true>, fallback::absent>, "metl::enable_if_t is removed");
static_assert(std::is_same_v<void_t<int>, fallback::absent>, "metl::void_t is removed");
static_assert(std::is_same_v<false_type, fallback::absent>, "metl::false_type is removed");
static_assert(!is_detected_v<int>, "metl::is_detected_v is removed");
static_assert(!is_constructible_from_v<int>, "metl::is_constructible_from_v is removed");
static_assert(std::is_same_v<aligned_storage_t<int>, fallback::absent>, "metl::aligned_storage_t is removed");
static_assert(!is_trivially_copyable_v<int>, "metl::is_trivially_copyable_v is removed");
}  // namespace removed_names

int main() {
  metl::storage_for<aggregate> storage{};
  void* address = storage.addr();
  CHECK_EQ(reinterpret_cast<std::size_t>(address) % alignof(aggregate), 0u);
  ::new (address) aggregate{42};
  CHECK_EQ(storage.ref().value, 42);
  CHECK_EQ(storage.ptr()->value, 42);
  return metl_test::exit_code();
}
