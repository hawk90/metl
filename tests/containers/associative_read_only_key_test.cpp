// An element's key cannot be written through the container (#722, #162).
//
// Writing a key in place breaks the sort order of a flat container, or leaves
// an unordered element in the wrong bucket, and a later lookup misses it. So:
// - on the sets, iterator is const_iterator, as in std::set: `*s.begin() = k`
//   does not compile, and neither does a non-const nth() or an erase_if
//   predicate that takes a mutable reference;
// - the lookups and erase still work through the const iterator.

#include "metl_check.hpp"

#include <type_traits>
#include <utility>

#include <metl/flat_set.hpp>
#include <metl/static_unordered_set.hpp>

namespace {

using fset = metl::flat_set<int, 8>;
using uset = metl::static_unordered_set<int, 8>;

template <typename C, typename = void>
struct element_assignable : std::false_type {};
template <typename C>
struct element_assignable<C, std::void_t<decltype(*std::declval<C&>().begin() = 0)>> : std::true_type {};

template <typename C, typename = void>
struct find_result_assignable : std::false_type {};
template <typename C>
struct find_result_assignable<C, std::void_t<decltype(*std::declval<C&>().find(0) = 0)>> : std::true_type {};

template <typename C>
constexpr bool set_is_read_only =
    std::is_same_v<typename C::iterator, typename C::const_iterator> && !element_assignable<C>::value &&
    !find_result_assignable<C>::value && std::is_same_v<decltype(*std::declval<C&>().begin()), const int&>;

static_assert(set_is_read_only<fset>, "flat_set elements are read-only");
static_assert(set_is_read_only<uset>, "static_unordered_set elements are read-only");
static_assert(std::is_same_v<decltype(std::declval<fset&>().nth(0)), const int&>, "nth is read-only");

template <typename Set>
void lookups_and_erase_through_the_const_iterator() {
  Set s;
  CHECK(s.emplace(1).second);
  CHECK(s.emplace(2).second);
  CHECK(s.emplace(3).second);
  const auto hit = s.find(2);
  CHECK(hit != s.end());
  const auto next = s.erase(hit);
  static_cast<void>(next);
  CHECK(!s.contains(2));
  CHECK(s.size() == 2u);
  // erase_if hands the predicate a const element.
  const auto erased = erase_if(s, [](auto& k) {
    static_assert(std::is_const_v<std::remove_reference_t<decltype(k)>>, "const element");
    return k == 3;
  });
  CHECK(erased == 1u);
  CHECK(s.contains(1) && !s.contains(3));
  // Moving out of a set still moves its elements.
  Set moved(std::move(s));
  CHECK(moved.contains(1) && moved.size() == 1);
}

}  // namespace

int main() {
  lookups_and_erase_through_the_const_iterator<fset>();
  lookups_and_erase_through_the_const_iterator<uset>();
  return metl_test::exit_code();
}
