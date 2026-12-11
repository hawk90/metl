// A map element's key cannot be written through the container (#722, #162).
//
// Writing a key in place breaks the sort order of flat_map, or leaves a
// static_unordered_map element in the wrong bucket, and a later lookup misses
// it. So value_type holds a `const Key`, as std::map's does:
// - `it->key = k` and `m.nth(i).key = k` do not compile; `it->value = v` does;
// - structured bindings and erase_if see the same const key;
// - insert, erase and swap still keep every element, now relocating by
//   construct-then-destroy, which copies a key instead of moving it.

#include "metl_check.hpp"

#include <cstddef>
#include <type_traits>
#include <utility>

#include <metl/flat_map.hpp>
#include <metl/static_unordered_map.hpp>

namespace {

using fmap = metl::flat_map<int, int, 8>;
using umap = metl::static_unordered_map<int, int, 8>;

template <typename C, typename = void>
struct key_assignable : std::false_type {};
template <typename C>
struct key_assignable<C, std::void_t<decltype(std::declval<C&>().begin()->key = 0)>> : std::true_type {};

template <typename C, typename = void>
struct value_assignable : std::false_type {};
template <typename C>
struct value_assignable<C, std::void_t<decltype(std::declval<C&>().begin()->value = 0)>> : std::true_type {};

template <typename C>
constexpr bool key_is_read_only =
    std::is_const_v<decltype(C::value_type::key)> && !key_assignable<C>::value && value_assignable<C>::value;

static_assert(key_is_read_only<fmap>, "flat_map keys are read-only, values are not");
static_assert(key_is_read_only<umap>, "static_unordered_map keys are read-only, values are not");

// A key type that counts how it is relocated.
struct counted_key {
  static int& copies() {
    static int n = 0;
    return n;
  }
  static int& moves() {
    static int n = 0;
    return n;
  }
  int v = 0;
  counted_key() = default;
  explicit counted_key(int x) noexcept : v(x) {}
  counted_key(const counted_key& o) noexcept : v(o.v) { ++copies(); }
  counted_key(counted_key&& o) noexcept : v(o.v) { ++moves(); }
  counted_key& operator=(const counted_key&) = default;
  counted_key& operator=(counted_key&&) = default;
  ~counted_key() = default;
  bool operator<(const counted_key& o) const noexcept { return v < o.v; }
  bool operator==(const counted_key& o) const noexcept { return v == o.v; }
};
struct counted_hash {
  std::size_t operator()(const counted_key& k) const noexcept { return static_cast<std::size_t>(k.v); }
};

template <typename Map>
void values_stay_writable() {
  Map m;
  CHECK(m.try_emplace(1, 10).second);
  CHECK(m.try_emplace(2, 20).second);
  for (auto& [k, v] : m) {
    v += k;
  }
  CHECK_DEREF_EQ(m.find_value(1), 11);
  CHECK_DEREF_EQ(m.find_value(2), 22);
  m.find(2)->value = 7;
  CHECK_DEREF_EQ(m.find_value(2), 7);
  const auto erased = erase_if(m, [](auto& e) {
    static_assert(std::is_const_v<std::remove_reference_t<decltype(e.key)>>, "const key in erase_if");
    e.value = 0;  // still writable, though erase_if forbids modifying the map
    return e.key == 1;
  });
  CHECK(erased == 1);
  CHECK(!m.contains(1) && m.contains(2));
}

// Each relocation of a const key is a copy: an insert at the front of a
// flat_map copies every key it shifts, where it used to move them.
void flat_shift_copies_keys() {
  metl::flat_map<counted_key, int, 8> m;
  for (int i = 1; i <= 4; ++i) {
    CHECK(m.try_emplace(counted_key(i * 10), i).second);
  }
  counted_key::copies() = 0;
  counted_key::moves() = 0;
  CHECK(m.try_emplace(counted_key(5), 0).second);
  // 4 shifted keys + the new one copied from its staging entry.
  CHECK_EQ(counted_key::copies(), 5);
  // The argument moved into the staging entry.
  CHECK_EQ(counted_key::moves(), 1);
  counted_key::copies() = 0;
  counted_key::moves() = 0;
  CHECK(m.erase(counted_key(5)));
  // erase moves the leaving element out, then shifts four: all copies.
  CHECK_EQ(counted_key::copies(), 5);
  CHECK_EQ(counted_key::moves(), 0);
}

void unordered_insert_does_not_copy() {
  metl::static_unordered_map<counted_key, int, 8, counted_hash> m;
  counted_key::copies() = 0;
  counted_key::moves() = 0;
  CHECK(m.try_emplace(counted_key(3), 1).second);
  // Constructed in place: the argument is moved once into the slot.
  CHECK_EQ(counted_key::copies(), 0);
  CHECK_EQ(counted_key::moves(), 1);
}

}  // namespace

int main() {
  values_stay_writable<fmap>();
  values_stay_writable<umap>();
  flat_shift_copies_keys();
  unordered_insert_does_not_copy();
  return metl_test::exit_code();
}
