// Property: METL and std answer the same questions about the same element (#845).
//
//   Does the expression compile, what does it return, is it noexcept, is it
//   usable in a constant expression. conformance_std_parity_test.cpp compares
//   values; this one compares what the compiler answers, over a table of
//   element types.
//
// Every difference must be in `known` with its reason, and every entry of
// `known` must still occur, so neither a new difference nor a fixed one goes
// unnoticed. An answer std's implementations give differently is marked
// `varies`: it may be absent.
//
// std::expected is compared in C++23 and std::span from C++20.

#include "metl_check.hpp"

#include <cstddef>
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <queue>
#include <set>
#include <stack>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <metl/expected.hpp>
#include <metl/fixed_deque.hpp>
#include <metl/fixed_priority_queue.hpp>
#include <metl/fixed_queue.hpp>
#include <metl/fixed_stack.hpp>
#include <metl/fixed_vector.hpp>
#include <metl/flat_map.hpp>
#include <metl/flat_set.hpp>
#include <metl/optional.hpp>
#include <metl/span.hpp>
#include <metl/static_unordered_map.hpp>
#include <metl/static_unordered_set.hpp>
#if __cplusplus >= 202002L || (defined(_MSVC_LANG) && _MSVC_LANG >= 202002L)
#include <version>
#endif
#if defined(__cpp_lib_span)
#include <span>
#endif
#if defined(__cpp_lib_expected)
#include <expected>
#endif

namespace parity {

// ---- The elements ---------------------------------------------------------------

// All six comparisons: MSVC's std::optional compares its values in a noexcept
// specification, so a missing one is an error there and not an answer.
#define PARITY_COMPARE(T, op)                                          \
  friend constexpr bool operator op(const T& a, const T& b) noexcept { \
    return a.v op b.v;                                                 \
  }
#define PARITY_ORDERED(T) \
  PARITY_COMPARE(T, ==)   \
  PARITY_COMPARE(T, !=)   \
  PARITY_COMPARE(T, <)    \
  PARITY_COMPARE(T, <=)   \
  PARITY_COMPARE(T, >)    \
  PARITY_COMPARE(T, >=)

struct copyable {
  int v = 0;
  copyable() = default;
  copyable(int x) noexcept : v(x) {}
  PARITY_ORDERED(copyable)
};
struct move_only {
  int v = 0;
  move_only() = default;
  move_only(int x) noexcept : v(x) {}
  move_only(move_only&&) noexcept = default;
  move_only& operator=(move_only&&) noexcept = default;
  PARITY_ORDERED(move_only)
};
struct pinned {  // neither copied nor moved
  int v = 0;
  pinned() = default;
  pinned(int x) noexcept : v(x) {}
  pinned(const pinned&) = delete;
  pinned& operator=(const pinned&) = delete;
  PARITY_ORDERED(pinned)
};
struct throwing_move {
  int v = 0;
  throwing_move() = default;
  throwing_move(int x) noexcept : v(x) {}
  throwing_move(const throwing_move&) = default;
  throwing_move(throwing_move&& o) noexcept(false) : v(o.v) {}
  throwing_move& operator=(const throwing_move&) = default;
  throwing_move& operator=(throwing_move&& o) noexcept(false) {
    v = o.v;
    return *this;
  }
  PARITY_ORDERED(throwing_move)
};
struct throwing_assign {  // only its move assignment can throw
  int v = 0;
  throwing_assign() = default;
  throwing_assign(int x) noexcept : v(x) {}
  throwing_assign(const throwing_assign&) = default;
  throwing_assign(throwing_assign&&) noexcept = default;
  throwing_assign& operator=(const throwing_assign&) = default;
  throwing_assign& operator=(throwing_assign&& o) noexcept(false) {
    v = o.v;
    return *this;
  }
  PARITY_ORDERED(throwing_assign)
};
struct own_swap {  // as throwing_assign, with a swap of its own that cannot throw
  int v = 0;
  own_swap() = default;
  own_swap(int x) noexcept : v(x) {}
  own_swap(const own_swap&) = default;
  own_swap(own_swap&&) noexcept = default;
  own_swap& operator=(const own_swap&) = default;
  own_swap& operator=(own_swap&& o) noexcept(false) {
    v = o.v;
    return *this;
  }
  friend void swap(own_swap& a, own_swap& b) noexcept { std::swap(a.v, b.v); }
  PARITY_ORDERED(own_swap)
};
struct explicit_from_int {
  int v = 0;
  explicit_from_int() = default;
  explicit explicit_from_int(int x) noexcept : v(x) {}
  PARITY_ORDERED(explicit_from_int)
};
struct from_anything {
  int v = 0;
  from_anything() = default;
  template <typename U, typename = std::enable_if_t<!std::is_same_v<std::decay_t<U>, from_anything>>>
  from_anything(U&&) noexcept : v(1) {}
  // Members: a container converts to this type too, so a friend would compare containers.
  bool operator==(const from_anything& o) const noexcept { return v == o.v; }
  bool operator!=(const from_anything& o) const noexcept { return v != o.v; }
  bool operator<(const from_anything& o) const noexcept { return v < o.v; }
  bool operator<=(const from_anything& o) const noexcept { return v <= o.v; }
  bool operator>(const from_anything& o) const noexcept { return v > o.v; }
  bool operator>=(const from_anything& o) const noexcept { return v >= o.v; }
};
struct no_default {
  int v;
  explicit no_default(int x) noexcept : v(x) {}
  PARITY_ORDERED(no_default)
};
struct own_less {  // std::less<own_less> is specialized below, and can throw
  int v = 0;
  own_less() = default;
  own_less(int x) noexcept : v(x) {}
  PARITY_ORDERED(own_less)
};
#undef PARITY_ORDERED
#undef PARITY_COMPARE

struct hasher {
  template <typename T>
  std::size_t operator()(const T& t) const noexcept {
    return static_cast<std::size_t>(t.v);
  }
  std::size_t operator()(int i) const noexcept { return static_cast<std::size_t>(i); }
  std::size_t operator()(const int* p) const noexcept { return static_cast<std::size_t>(*p); }
};
// Functors whose const call can throw while the other one cannot. A container
// calls the const one.
struct less_const_throws {
  bool operator()(int a, int b) noexcept { return a < b; }
  bool operator()(int a, int b) const noexcept(false) { return a < b; }
};
struct less_mutable_throws {  // the queue calls the other one, as std::priority_queue does
  bool operator()(int a, int b) noexcept(false) { return a < b; }
  bool operator()(int a, int b) const noexcept { return a < b; }
};
struct hash_const_throws {
  std::size_t operator()(int i) noexcept { return static_cast<std::size_t>(i); }
  std::size_t operator()(int i) const noexcept(false) { return static_cast<std::size_t>(i); }
};

}  // namespace parity

template <>
struct std::less<parity::own_less> {
  bool operator()(const parity::own_less& a, const parity::own_less& b) const noexcept(false) {
    return a.v < b.v;
  }
};

namespace parity {

template <typename...>
struct list {};
using every_element = list<int,
                           const int*,
                           copyable,
                           move_only,
                           pinned,
                           throwing_move,
                           throwing_assign,
                           own_swap,
                           explicit_from_int,
                           from_anything,
                           no_default>;
// A METL map copies its const key when it relocates an entry, and says so.
using copyable_keys = list<int,
                           const int*,
                           copyable,
                           throwing_move,
                           throwing_assign,
                           own_swap,
                           explicit_from_int,
                           from_anything,
                           no_default>;
// Built from an int and from nothing: std::queue::emplace returns `decltype(auto)`,
// so asking about it compiles its body.
using queue_elements = list<int,
                            copyable,
                            move_only,
                            throwing_move,
                            throwing_assign,
                            own_swap,
                            explicit_from_int,
                            from_anything>;

constexpr const char* element_names[] = {"int",
                                         "const int*",
                                         "copyable",
                                         "move_only",
                                         "pinned",
                                         "throwing_move",
                                         "throwing_assign",
                                         "own_swap",
                                         "explicit_from_int",
                                         "from_anything",
                                         "no_default",
                                         "own_less"};
template <typename E, typename... Es>
constexpr int position(list<Es...>) {
  int at = 0;
  int found = -1;
  ((std::is_same_v<E, Es> ? void(found = at) : void(), ++at), ...);
  return found;
}
template <typename E>
constexpr int element_index = std::is_same_v<E, own_less> ? 11 : position<E>(every_element{});
enum : unsigned {
  any = 0,  // in an entry of `known`: at least one element
  move_only_ = 1u << 3,
  pinned_ = 1u << 4,
  throwing_move_ = 1u << 5,
  throwing_assign_ = 1u << 6,
};

// ---- The families: a METL type and its std counterpart ----------------------------

struct plain_family {
  static constexpr bool functor_throws = false;
};
struct throwing_functor_family {
  static constexpr bool functor_throws = true;
};

#define PARITY_FAMILY(id, bit, kind, elements_, mine_, theirs_) \
  struct id : kind {                                            \
    static constexpr const char* name = #id;                    \
    static constexpr unsigned mask = 1u << (bit);               \
    using elements = elements_;                                 \
    template <typename E>                                       \
    using mine = mine_;                                         \
    template <typename E>                                       \
    using theirs = theirs_;                                     \
  };
#define PARITY_ARGS(...) __VA_ARGS__
PARITY_FAMILY(
    fixed_vector, 0, plain_family, every_element, PARITY_ARGS(metl::fixed_vector<E, 4>), std::vector<E>)
PARITY_FAMILY(
    fixed_deque, 1, plain_family, every_element, PARITY_ARGS(metl::fixed_deque<E, 4>), std::deque<E>)
PARITY_FAMILY(flat_map,
              2,
              plain_family,
              every_element,
              PARITY_ARGS(metl::flat_map<int, E, 4>),
              PARITY_ARGS(std::map<int, E>))
PARITY_FAMILY(flat_map_key,
              3,
              plain_family,
              copyable_keys,
              PARITY_ARGS(metl::flat_map<E, int, 4>),
              PARITY_ARGS(std::map<E, int>))
PARITY_FAMILY(flat_set, 4, plain_family, every_element, PARITY_ARGS(metl::flat_set<E, 4>), std::set<E>)
PARITY_FAMILY(static_unordered_map,
              5,
              plain_family,
              every_element,
              PARITY_ARGS(metl::static_unordered_map<int, E, 4>),
              PARITY_ARGS(std::unordered_map<int, E>))
PARITY_FAMILY(static_unordered_map_key,
              6,
              plain_family,
              copyable_keys,
              PARITY_ARGS(metl::static_unordered_map<E, int, 4, hasher>),
              PARITY_ARGS(std::unordered_map<E, int, hasher>))
PARITY_FAMILY(static_unordered_set,
              7,
              plain_family,
              every_element,
              PARITY_ARGS(metl::static_unordered_set<E, 4, hasher>),
              PARITY_ARGS(std::unordered_set<E, hasher>))
PARITY_FAMILY(
    fixed_queue, 8, plain_family, queue_elements, PARITY_ARGS(metl::fixed_queue<E, 4>), std::queue<E>)
PARITY_FAMILY(
    fixed_stack, 9, plain_family, queue_elements, PARITY_ARGS(metl::fixed_stack<E, 4>), std::stack<E>)
PARITY_FAMILY(fixed_priority_queue,
              10,
              plain_family,
              queue_elements,
              PARITY_ARGS(metl::fixed_priority_queue<E, 4>),
              std::priority_queue<E>)
PARITY_FAMILY(optional, 11, plain_family, every_element, metl::optional<E>, std::optional<E>)
// Where a functor can throw, METL must not promise noexcept where std does not.
PARITY_FAMILY(flat_set_throwing_less,
              12,
              throwing_functor_family,
              list<int>,
              PARITY_ARGS(metl::flat_set<E, 4, less_const_throws>),
              PARITY_ARGS(std::set<E, less_const_throws>))
PARITY_FAMILY(flat_map_throwing_less,
              13,
              throwing_functor_family,
              list<int>,
              PARITY_ARGS(metl::flat_map<E, int, 4, less_const_throws>),
              PARITY_ARGS(std::map<E, int, less_const_throws>))
PARITY_FAMILY(set_throwing_hash,
              14,
              throwing_functor_family,
              list<int>,
              PARITY_ARGS(metl::static_unordered_set<E, 4, hash_const_throws>),
              PARITY_ARGS(std::unordered_set<E, hash_const_throws>))
PARITY_FAMILY(map_throwing_hash,
              15,
              throwing_functor_family,
              list<int>,
              PARITY_ARGS(metl::static_unordered_map<E, int, 4, hash_const_throws>),
              PARITY_ARGS(std::unordered_map<E, int, hash_const_throws>))
PARITY_FAMILY(flat_set_own_less,
              16,
              throwing_functor_family,
              list<own_less>,
              PARITY_ARGS(metl::flat_set<E, 4>),
              std::set<E>)
PARITY_FAMILY(flat_map_own_less,
              17,
              throwing_functor_family,
              list<own_less>,
              PARITY_ARGS(metl::flat_map<E, int, 4>),
              PARITY_ARGS(std::map<E, int>))
PARITY_FAMILY(queue_own_less,
              18,
              throwing_functor_family,
              list<own_less>,
              PARITY_ARGS(metl::fixed_priority_queue<E, 4>),
              std::priority_queue<E>)
PARITY_FAMILY(queue_throwing_less,
              19,
              throwing_functor_family,
              list<int>,
              PARITY_ARGS(metl::fixed_priority_queue<E, 4, less_mutable_throws>),
              PARITY_ARGS(std::priority_queue<E, std::vector<E>, less_mutable_throws>))
#if defined(__cpp_lib_span)
PARITY_FAMILY(span, 20, plain_family, list<int>, metl::span<E>, std::span<E>)
PARITY_FAMILY(span_const, 21, plain_family, list<int>, metl::span<const E>, std::span<const E>)
PARITY_FAMILY(
    span_fixed, 22, plain_family, list<int>, PARITY_ARGS(metl::span<E, 3>), PARITY_ARGS(std::span<E, 3>))
PARITY_FAMILY(span_fixed_const,
              23,
              plain_family,
              list<int>,
              PARITY_ARGS(metl::span<const E, 3>),
              PARITY_ARGS(std::span<const E, 3>))
#endif
#if defined(__cpp_lib_expected)
PARITY_FAMILY(expected_value,
              24,
              plain_family,
              every_element,
              PARITY_ARGS(metl::expected<E, int>),
              PARITY_ARGS(std::expected<E, int>))
PARITY_FAMILY(expected_error,
              25,
              plain_family,
              every_element,
              PARITY_ARGS(metl::expected<int, E>),
              PARITY_ARGS(std::expected<int, E>))
PARITY_FAMILY(expected_void,
              26,
              plain_family,
              every_element,
              PARITY_ARGS(metl::expected<void, E>),
              PARITY_ARGS(std::expected<void, E>))
#endif

// The mask of a family that may not exist in this standard.
enum : unsigned {
  vector_ = fixed_vector::mask,
  deque_ = fixed_deque::mask,
  flat_ = flat_map::mask | flat_set::mask,
  unordered_ = static_unordered_map::mask | static_unordered_set::mask,
  containers_ = vector_ | deque_ | flat_ | unordered_,
  maps_ = flat_map::mask | static_unordered_map::mask,
  key_maps_ = flat_map_key::mask | static_unordered_map_key::mask,
  sets_ = flat_set::mask | static_unordered_set::mask,
  keyed_ = maps_ | key_maps_ | sets_,
  fifo_lifo_ = fixed_queue::mask | fixed_stack::mask,
  queues_ = fifo_lifo_ | fixed_priority_queue::mask,
  optional_ = optional::mask,
  throwing_functors_ = 0xffu << 12,
  spans_ = 0xfu << 20,
  expected_value_ = 1u << 24,
  expected_error_ = 1u << 25,
  expected_void_ = 1u << 26,
  expected_ = expected_value_ | expected_error_ | expected_void_,
};

// ---- The answers -------------------------------------------------------------------

template <typename C, typename = void>
struct members {
  struct none {};
  using value_type = none;
};
template <typename C>
struct members<C, std::void_t<typename C::value_type>> {
  using value_type = typename C::value_type;
};
template <typename C, typename = void>
struct iterators {
  struct none {};
  using plain = none;
  using constant = none;
};
template <typename C>
struct iterators<C, std::void_t<typename C::iterator>> {
  using plain = typename C::iterator;
  using constant = decltype(std::declval<const C&>().begin());  // std::span names none before C++23
};

// What a result is, as every description that fits it: a vector's iterator may
// be a pointer, and a set's two iterators may be one type. Two results agree
// when they share a description and have the same const and reference.
struct description {
  unsigned fits;
  unsigned qualifiers;
};
template <typename R, typename C, typename E>
constexpr description describe() {
  using bare = std::remove_cv_t<std::remove_reference_t<R>>;
  using plain = typename iterators<C>::plain;
  using constant = typename iterators<C>::constant;
  unsigned fits = 0;
  unsigned bit = 1;
  for (bool yes : {std::is_void_v<R>,
                   std::is_same_v<bare, E>,
                   std::is_same_v<bare, C>,
                   std::is_same_v<bare, typename members<C>::value_type>,
                   std::is_same_v<bare, bool>,
                   std::is_same_v<bare, plain>,
                   std::is_same_v<bare, constant>,
                   std::is_same_v<bare, std::pair<plain, bool>>,
                   std::is_same_v<bare, std::pair<plain, plain>>,
                   std::is_same_v<bare, std::pair<constant, constant>>,
                   std::is_same_v<bare, E*>,
                   std::is_same_v<bare, const E*>,
                   std::is_integral_v<bare> && !std::is_same_v<bare, bool>}) {
    fits |= yes ? bit : 0;
    bit <<= 1;
  }
  return {fits != 0 ? fits : bit,
          (std::is_const_v<std::remove_reference_t<R>> ? 1u : 0u) |
              (std::is_lvalue_reference_v<R> ? 2u : 0u) | (std::is_rvalue_reference_v<R> ? 4u : 0u)};
}

struct answer {
  bool compiles = false;
  bool nothrow = false;
  description result = {0, 0};
};
template <typename R, bool Nothrow>
struct yes {
  using type = R;
  static constexpr bool nothrow = Nothrow;
};

// The operands of a question.
template <typename C>
C& lvalue() noexcept;
template <typename C>
const C& const_lvalue() noexcept;
template <typename C>
C&& rvalue() noexcept;
template <typename C>
const C&& const_rvalue() noexcept;

// PARITY_ASK: does the expression compile for a container C of elements E. Its
// noexcept is compared only by PARITY_ASK_NOEXCEPT, where the standard gives it:
// each implementation adds noexcept of its own elsewhere.
#define PARITY_QUESTION(id, noexcept_too, ...)                                 \
  struct id {                                                                  \
    static constexpr const char* name = #id;                                   \
    static constexpr bool compare_noexcept = noexcept_too;                     \
    template <typename C, typename E>                                          \
    static auto ask(int) -> yes<decltype(__VA_ARGS__), noexcept(__VA_ARGS__)>; \
    template <typename C, typename E>                                          \
    static void ask(...);                                                      \
  };
#define PARITY_ASK(id, ...) PARITY_QUESTION(id, false, __VA_ARGS__)
#define PARITY_ASK_NOEXCEPT(id, ...) PARITY_QUESTION(id, true, __VA_ARGS__)
// PARITY_TRAIT: std::is_<trait>_v and std::is_nothrow_<trait>_v of the arguments.
#define PARITY_TRAIT_QUESTION(id, noexcept_too, holds, holds_nothrow)              \
  struct id {                                                                      \
    static constexpr const char* name = #id;                                       \
    static constexpr bool compare_noexcept = noexcept_too;                         \
    template <typename C, typename E>                                              \
    static auto ask(int) -> std::enable_if_t<(holds), yes<void, (holds_nothrow)>>; \
    template <typename C, typename E>                                              \
    static void ask(...);                                                          \
  };
#define PARITY_TRAIT(id, trait, ...) \
  PARITY_TRAIT_QUESTION(id, false, (std::is_##trait##_v<__VA_ARGS__>), false)
#define PARITY_TRAIT_NOEXCEPT(id, trait, ...) \
  PARITY_TRAIT_QUESTION(                      \
      id, true, (std::is_##trait##_v<__VA_ARGS__>), (std::is_nothrow_##trait##_v<__VA_ARGS__>))

template <typename Question, typename C, typename E>
constexpr answer ask() {
  using found = decltype(Question::template ask<C, E>(0));
  if constexpr (std::is_void_v<found>) {
    return {};
  } else {
    return {true, found::nothrow, describe<typename found::type, C, E>()};
  }
}

// ---- The questions -----------------------------------------------------------------

namespace questions {

PARITY_TRAIT(default_construct, default_constructible, C)
PARITY_TRAIT(copy_construct, copy_constructible, C)
PARITY_TRAIT_NOEXCEPT(move_construct, move_constructible, C)
PARITY_TRAIT(copy_assign, copy_assignable, C)
PARITY_TRAIT_NOEXCEPT(move_assign, move_assignable, C)
PARITY_TRAIT(construct_from_const_rvalue, constructible, C, const C&&)
PARITY_TRAIT(construct_from_lvalue, constructible, C, C&)
PARITY_TRAIT_NOEXCEPT(destroy, destructible, C)
PARITY_TRAIT_NOEXCEPT(swap_free, swappable, C)
PARITY_ASK_NOEXCEPT(swap_member, lvalue<C>().swap(lvalue<C>()))
PARITY_ASK(assign_braces, lvalue<C>() = {})
PARITY_TRAIT(construct_from_element, constructible, C, const E&)
PARITY_TRAIT(construct_from_element_rvalue, constructible, C, E)
PARITY_TRAIT(construct_from_int, constructible, C, int)
PARITY_TRAIT(construct_from_pointer, constructible, C, int*)
PARITY_TRAIT(assign_int, assignable, C&, int)
PARITY_TRAIT(assign_element, assignable, C&, const E&)
PARITY_TRAIT(assign_element_rvalue, assignable, C&, E)
PARITY_TRAIT(convert_from_element, convertible, const E&, C)
PARITY_TRAIT(convert_from_int, convertible, int, C)
PARITY_TRAIT(convert_from_pointer, convertible, int*, C)
PARITY_TRAIT(convert_to_bool, convertible, C, bool)
PARITY_TRAIT(construct_bool, constructible, bool, const C&)
PARITY_ASK(equal, const_lvalue<C>() == const_lvalue<C>())
PARITY_ASK(not_equal, const_lvalue<C>() != const_lvalue<C>())
PARITY_ASK(less, const_lvalue<C>() < const_lvalue<C>())
PARITY_ASK(greater_equal, const_lvalue<C>() >= const_lvalue<C>())
using lifetime = list<default_construct,
                      copy_construct,
                      move_construct,
                      copy_assign,
                      move_assign,
                      construct_from_const_rvalue,
                      construct_from_lvalue,
                      destroy,
                      swap_free,
                      swap_member,
                      assign_braces,
                      construct_from_element,
                      construct_from_element_rvalue,
                      construct_from_int,
                      construct_from_pointer,
                      assign_int,
                      assign_element,
                      assign_element_rvalue,
                      convert_from_element,
                      convert_from_int,
                      convert_from_pointer,
                      convert_to_bool,
                      construct_bool,
                      equal,
                      not_equal,
                      less,
                      greater_equal>;

PARITY_ASK_NOEXCEPT(begin, lvalue<C>().begin())
PARITY_ASK_NOEXCEPT(begin_const, const_lvalue<C>().begin())
PARITY_ASK_NOEXCEPT(cbegin, lvalue<C>().cbegin())
PARITY_ASK_NOEXCEPT(end_const, const_lvalue<C>().end())
PARITY_ASK_NOEXCEPT(rbegin, lvalue<C>().rbegin())
PARITY_ASK_NOEXCEPT(size, const_lvalue<C>().size())
PARITY_ASK_NOEXCEPT(empty, const_lvalue<C>().empty())
PARITY_ASK_NOEXCEPT(max_size, const_lvalue<C>().max_size())
PARITY_ASK(dereference_begin, *lvalue<C>().begin())
PARITY_ASK(dereference_begin_const, *const_lvalue<C>().begin())
PARITY_TRAIT(const_iterator_from_iterator,
             convertible,
             decltype(lvalue<C>().begin()),
             decltype(const_lvalue<C>().begin()))
PARITY_TRAIT(iterator_from_const_iterator,
             constructible,
             decltype(lvalue<C>().begin()),
             decltype(const_lvalue<C>().begin()))
PARITY_ASK(iterator_equals_const, lvalue<C>().begin() == const_lvalue<C>().begin())
PARITY_ASK_NOEXCEPT(clear, lvalue<C>().clear())
PARITY_ASK(erase_iterator, lvalue<C>().erase(lvalue<C>().begin()))
PARITY_ASK(erase_const_iterator, lvalue<C>().erase(const_lvalue<C>().begin()))
PARITY_ASK(erase_range, lvalue<C>().erase(const_lvalue<C>().begin(), const_lvalue<C>().end()))
using range = list<begin,
                   begin_const,
                   cbegin,
                   end_const,
                   rbegin,
                   size,
                   empty,
                   max_size,
                   dereference_begin,
                   dereference_begin_const,
                   const_iterator_from_iterator,
                   iterator_from_const_iterator,
                   iterator_equals_const,
                   clear,
                   erase_iterator,
                   erase_const_iterator,
                   erase_range>;

PARITY_ASK(construct_from_list, C{rvalue<E>(), rvalue<E>()})
PARITY_ASK(front, lvalue<C>().front())
PARITY_ASK(front_const, const_lvalue<C>().front())
PARITY_ASK(back, lvalue<C>().back())
PARITY_ASK(back_const, const_lvalue<C>().back())
PARITY_ASK(subscript, lvalue<C>()[0])
PARITY_ASK(subscript_const, const_lvalue<C>()[0])
PARITY_ASK(at, lvalue<C>().at(0))
PARITY_ASK(at_const, const_lvalue<C>().at(0))
PARITY_ASK_NOEXCEPT(data, lvalue<C>().data())
PARITY_ASK_NOEXCEPT(data_const, const_lvalue<C>().data())
PARITY_ASK(emplace_back_int, lvalue<C>().emplace_back(1))
PARITY_ASK(emplace_back_none, lvalue<C>().emplace_back())
PARITY_ASK(emplace_front_int, lvalue<C>().emplace_front(1))
PARITY_ASK(push_back_int, lvalue<C>().push_back(1))
PARITY_ASK(push_back_copy, lvalue<C>().push_back(const_lvalue<E>()))
PARITY_ASK(push_back_move, lvalue<C>().push_back(rvalue<E>()))
PARITY_ASK(push_back_braces, lvalue<C>().push_back({}))
PARITY_ASK(push_front_copy, lvalue<C>().push_front(const_lvalue<E>()))
PARITY_ASK(push_front_move, lvalue<C>().push_front(rvalue<E>()))
PARITY_ASK(pop_back, lvalue<C>().pop_back())
PARITY_ASK(pop_front, lvalue<C>().pop_front())
PARITY_ASK(insert_copy, lvalue<C>().insert(const_lvalue<C>().begin(), const_lvalue<E>()))
PARITY_ASK(insert_move, lvalue<C>().insert(const_lvalue<C>().begin(), rvalue<E>()))
PARITY_ASK(insert_count, lvalue<C>().insert(const_lvalue<C>().begin(), 2u, const_lvalue<E>()))
PARITY_ASK(insert_range,
           lvalue<C>().insert(const_lvalue<C>().begin(), rvalue<const E*>(), rvalue<const E*>()))
PARITY_ASK(emplace_at, lvalue<C>().emplace(const_lvalue<C>().begin(), 1))
PARITY_ASK(resize, lvalue<C>().resize(2))
PARITY_ASK(resize_value, lvalue<C>().resize(2, const_lvalue<E>()))
PARITY_ASK(assign_count, lvalue<C>().assign(2u, const_lvalue<E>()))
PARITY_ASK(assign_range, lvalue<C>().assign(rvalue<const E*>(), rvalue<const E*>()))
// Asked only about elements these can build: MSVC 19.29 returns `decltype(auto)`
// from emplace_back, so asking compiles its body.
using emplace_ends = list<emplace_back_int, emplace_back_none, emplace_front_int>;
using sequence = list<construct_from_list,
                      front,
                      front_const,
                      back,
                      back_const,
                      subscript,
                      subscript_const,
                      at,
                      at_const,
                      data,
                      data_const,
                      push_back_int,
                      push_back_copy,
                      push_back_move,
                      push_back_braces,
                      push_front_copy,
                      push_front_move,
                      pop_back,
                      pop_front,
                      insert_copy,
                      insert_move,
                      insert_count,
                      insert_range,
                      emplace_at,
                      resize,
                      resize_value,
                      assign_count,
                      assign_range>;

PARITY_ASK(top, lvalue<C>().top())
PARITY_ASK(top_const, const_lvalue<C>().top())
PARITY_ASK(pop, lvalue<C>().pop())
PARITY_ASK(push_int, lvalue<C>().push(1))
PARITY_ASK(push_copy, lvalue<C>().push(const_lvalue<E>()))
PARITY_ASK(push_move, lvalue<C>().push(rvalue<E>()))
PARITY_ASK(push_braces, lvalue<C>().push({}))
PARITY_ASK(emplace_int, lvalue<C>().emplace(1))
PARITY_ASK(emplace_none, lvalue<C>().emplace())
using adaptor = list<front,
                     front_const,
                     back,
                     back_const,
                     top,
                     top_const,
                     pop,
                     push_int,
                     push_copy,
                     push_move,
                     push_braces,
                     emplace_int,
                     emplace_none,
                     size,
                     empty>;

#define PARITY_KEY typename C::key_type
#define PARITY_MAPPED typename C::mapped_type
PARITY_ASK(find, lvalue<C>().find(const_lvalue<PARITY_KEY>()))
PARITY_ASK(find_const, const_lvalue<C>().find(const_lvalue<PARITY_KEY>()))
PARITY_ASK(find_int, const_lvalue<C>().find(1))
PARITY_ASK(contains, const_lvalue<C>().contains(const_lvalue<PARITY_KEY>()))
PARITY_ASK(count, const_lvalue<C>().count(const_lvalue<PARITY_KEY>()))
PARITY_ASK(equal_range, lvalue<C>().equal_range(const_lvalue<PARITY_KEY>()))
PARITY_ASK(equal_range_const, const_lvalue<C>().equal_range(const_lvalue<PARITY_KEY>()))
PARITY_ASK(erase_key, lvalue<C>().erase(const_lvalue<PARITY_KEY>()))
using lookup = list<find, find_const, find_int, contains, count, equal_range, equal_range_const, erase_key>;

PARITY_ASK(lower_bound, lvalue<C>().lower_bound(const_lvalue<PARITY_KEY>()))
PARITY_ASK(lower_bound_const, const_lvalue<C>().lower_bound(const_lvalue<PARITY_KEY>()))
PARITY_ASK(upper_bound, lvalue<C>().upper_bound(const_lvalue<PARITY_KEY>()))
PARITY_ASK(upper_bound_const, const_lvalue<C>().upper_bound(const_lvalue<PARITY_KEY>()))
PARITY_ASK(key_comp, const_lvalue<C>().key_comp())
PARITY_ASK(construct_from_comparator, C(const_lvalue<typename C::key_compare>()))
using bounds = list<lower_bound, lower_bound_const, upper_bound, upper_bound_const>;
using comparator = list<key_comp, construct_from_comparator>;

PARITY_ASK(set_emplace_copy, lvalue<C>().emplace(const_lvalue<PARITY_KEY>()))
PARITY_ASK(set_emplace_move, lvalue<C>().emplace(rvalue<PARITY_KEY>()))
PARITY_ASK(set_emplace_int, lvalue<C>().emplace(1))
PARITY_ASK(set_insert_copy, lvalue<C>().insert(const_lvalue<PARITY_KEY>()))
PARITY_ASK(set_insert_move, lvalue<C>().insert(rvalue<PARITY_KEY>()))
using set = list<set_emplace_copy, set_emplace_move, set_emplace_int, set_insert_copy, set_insert_move>;

PARITY_ASK(map_emplace_copy, lvalue<C>().emplace(const_lvalue<PARITY_KEY>(), const_lvalue<PARITY_MAPPED>()))
PARITY_ASK(map_emplace_move, lvalue<C>().emplace(rvalue<PARITY_KEY>(), rvalue<PARITY_MAPPED>()))
PARITY_ASK(map_emplace_int, lvalue<C>().emplace(1, 1))
PARITY_ASK(map_try_emplace_move, lvalue<C>().try_emplace(rvalue<PARITY_KEY>(), rvalue<PARITY_MAPPED>()))
PARITY_ASK(map_try_emplace_int, lvalue<C>().try_emplace(const_lvalue<PARITY_KEY>(), 1))
PARITY_ASK(map_try_emplace_none, lvalue<C>().try_emplace(const_lvalue<PARITY_KEY>()))
PARITY_ASK(map_insert_or_assign_move,
           lvalue<C>().insert_or_assign(rvalue<PARITY_KEY>(), rvalue<PARITY_MAPPED>()))
PARITY_ASK(map_insert_or_assign_int, lvalue<C>().insert_or_assign(const_lvalue<PARITY_KEY>(), 1))
PARITY_ASK(map_subscript, lvalue<C>()[const_lvalue<PARITY_KEY>()])
PARITY_ASK(map_subscript_move, lvalue<C>()[rvalue<PARITY_KEY>()])
PARITY_ASK(map_at, lvalue<C>().at(const_lvalue<PARITY_KEY>()))
using map = list<map_emplace_copy,
                 map_emplace_move,
                 map_emplace_int,
                 map_try_emplace_move,
                 map_try_emplace_int,
                 map_try_emplace_none,
                 map_insert_or_assign_move,
                 map_insert_or_assign_int,
                 map_subscript,
                 map_subscript_move,
                 map_at>;
#undef PARITY_KEY
#undef PARITY_MAPPED

struct to_int {
  template <typename U>
  int operator()(U&&) const;
  int operator()() const;
};
PARITY_ASK_NOEXCEPT(dereference, *lvalue<C>())
PARITY_ASK_NOEXCEPT(dereference_const, *const_lvalue<C>())
PARITY_ASK_NOEXCEPT(dereference_rvalue, *rvalue<C>())
PARITY_ASK_NOEXCEPT(dereference_const_rvalue, *const_rvalue<C>())
PARITY_ASK_NOEXCEPT(arrow, lvalue<C>().operator->())
PARITY_ASK_NOEXCEPT(arrow_const, const_lvalue<C>().operator->())
PARITY_ASK(value, lvalue<C>().value())
PARITY_ASK(value_const, const_lvalue<C>().value())
PARITY_ASK(value_rvalue, rvalue<C>().value())
PARITY_ASK(value_const_rvalue, const_rvalue<C>().value())
PARITY_ASK(value_or_int, const_lvalue<C>().value_or(1))
PARITY_ASK(value_or_int_rvalue, rvalue<C>().value_or(1))
PARITY_ASK(value_or_element, rvalue<C>().value_or(rvalue<E>()))
PARITY_ASK_NOEXCEPT(has_value, const_lvalue<C>().has_value())
PARITY_ASK(emplace_pointer, lvalue<C>().emplace(rvalue<int*>()))
PARITY_ASK(equals_element, const_lvalue<C>() == const_lvalue<E>())
PARITY_ASK(element_equals, const_lvalue<E>() == const_lvalue<C>())
PARITY_ASK(equals_int, const_lvalue<C>() == 1)
PARITY_ASK(transform, lvalue<C>().transform(to_int{}))
PARITY_ASK(transform_const, const_lvalue<C>().transform(to_int{}))
PARITY_ASK(transform_rvalue, rvalue<C>().transform(to_int{}))
PARITY_TRAIT(trivial_copy_construct, trivially_copy_constructible, C)
PARITY_TRAIT(trivial_move_construct, trivially_move_constructible, C)
PARITY_TRAIT(trivial_copy_assign, trivially_copy_assignable, C)
PARITY_TRAIT(trivial_move_assign, trivially_move_assignable, C)
PARITY_TRAIT(trivial_destroy, trivially_destructible, C)
using wrapper = list<dereference,
                     dereference_const,
                     dereference_rvalue,
                     dereference_const_rvalue,
                     arrow,
                     arrow_const,
                     value,
                     value_const,
                     value_rvalue,
                     value_const_rvalue,
                     value_or_int,
                     value_or_int_rvalue,
                     value_or_element,
                     has_value,
                     emplace_int,
                     emplace_none,
                     emplace_pointer,
                     equals_element,
                     element_equals,
                     equals_int,
                     transform,
                     transform_const,
                     transform_rvalue,
                     trivial_copy_construct,
                     trivial_move_construct,
                     trivial_copy_assign,
                     trivial_move_assign,
                     trivial_destroy>;
PARITY_ASK_NOEXCEPT(reset, lvalue<C>().reset())
PARITY_ASK(less_element, const_lvalue<C>() < const_lvalue<E>())
using only_optional = list<reset, less_element>;
PARITY_ASK_NOEXCEPT(error, lvalue<C>().error())
PARITY_ASK_NOEXCEPT(error_const, const_lvalue<C>().error())
PARITY_ASK_NOEXCEPT(error_rvalue, rvalue<C>().error())
PARITY_ASK_NOEXCEPT(error_const_rvalue, const_rvalue<C>().error())
PARITY_ASK(error_or, const_lvalue<C>().error_or(1))
using error_side = list<error, error_const, error_rvalue, error_const_rvalue, error_or>;

#if defined(__cpp_lib_span)
// The same library's span of another element or extent.
template <typename S, typename T, std::size_t N>
struct sibling;
template <typename E, std::size_t M, typename T, std::size_t N>
struct sibling<metl::span<E, M>, T, N> {
  using type = metl::span<T, N>;
};
template <typename E, std::size_t M, typename T, std::size_t N>
struct sibling<std::span<E, M>, T, N> {
  using type = std::span<T, N>;
};
template <typename S, typename T, std::size_t N = std::dynamic_extent>
using sibling_t = typename sibling<S, T, N>::type;
using vector_iterator = std::vector<int>::iterator;
PARITY_TRAIT(from_pointers, constructible, C, E*, E*)
PARITY_TRAIT(from_const_pointers, constructible, C, const E*, const E*)
PARITY_TRAIT(from_pointer_and_const_pointer, constructible, C, E*, const E*)
PARITY_TRAIT(from_const_pointer_and_pointer, constructible, C, const E*, E*)
PARITY_TRAIT(from_wider_pointers, constructible, C, long long*, long long*)
PARITY_TRAIT(from_iterators, constructible, C, vector_iterator, vector_iterator)
PARITY_TRAIT(from_iterator_and_size, constructible, C, vector_iterator, std::size_t)
PARITY_TRAIT(from_pointer_and_size, constructible, C, E*, std::size_t)
PARITY_TRAIT(from_const_pointer_and_size, constructible, C, const E*, std::size_t)
PARITY_TRAIT(from_null_and_size, constructible, C, std::nullptr_t, std::size_t)
PARITY_TRAIT(from_pointer, constructible, C, E*)
PARITY_TRAIT(from_array, constructible, C, E (&)[3])
PARITY_TRAIT(from_longer_array, constructible, C, E (&)[4])
PARITY_TRAIT(from_const_array, constructible, C, const E (&)[3])
PARITY_TRAIT(from_unsigned_array, constructible, C, unsigned (&)[3])
PARITY_TRAIT(from_std_array, constructible, C, std::array<E, 3>&)
PARITY_TRAIT(from_longer_std_array, constructible, C, std::array<E, 4>&)
PARITY_TRAIT(from_const_std_array, constructible, C, const std::array<E, 3>&)
PARITY_TRAIT(from_std_array_rvalue, constructible, C, std::array<E, 3>)
PARITY_TRAIT(from_vector, constructible, C, std::vector<E>&)
PARITY_TRAIT(from_const_vector, constructible, C, const std::vector<E>&)
PARITY_TRAIT(from_vector_rvalue, constructible, C, std::vector<E>)
PARITY_TRAIT(converts_from_array, convertible, E (&)[3], C)
PARITY_TRAIT(converts_from_std_array, convertible, std::array<E, 3>&, C)
PARITY_TRAIT(converts_from_vector, convertible, std::vector<E>&, C)
PARITY_TRAIT(converts_from_const_vector, convertible, const std::vector<E>&, C)
PARITY_TRAIT(from_span, constructible, C, sibling_t<C, E>)
PARITY_TRAIT(from_const_span, constructible, C, sibling_t<C, const E>)
PARITY_TRAIT(from_fixed_span, constructible, C, sibling_t<C, E, 3>)
PARITY_TRAIT(from_longer_span, constructible, C, sibling_t<C, E, 4>)
PARITY_TRAIT(converts_from_span, convertible, sibling_t<C, E>, C)
PARITY_TRAIT(converts_from_const_span, convertible, sibling_t<C, const E>, C)
PARITY_TRAIT(converts_from_fixed_span, convertible, sibling_t<C, E, 3>, C)
using span = list<default_construct,
                  copy_construct,
                  copy_assign,
                  trivial_copy_construct,
                  trivial_copy_assign,
                  from_pointers,
                  from_const_pointers,
                  from_pointer_and_const_pointer,
                  from_const_pointer_and_pointer,
                  from_wider_pointers,
                  from_iterators,
                  from_iterator_and_size,
                  from_pointer_and_size,
                  from_const_pointer_and_size,
                  from_null_and_size,
                  from_pointer,
                  from_array,
                  from_longer_array,
                  from_const_array,
                  from_unsigned_array,
                  from_std_array,
                  from_longer_std_array,
                  from_const_std_array,
                  from_std_array_rvalue,
                  from_vector,
                  from_const_vector,
                  from_vector_rvalue,
                  converts_from_array,
                  converts_from_std_array,
                  converts_from_vector,
                  converts_from_const_vector,
                  from_span,
                  from_const_span,
                  from_fixed_span,
                  from_longer_span,
                  converts_from_span,
                  converts_from_const_span,
                  converts_from_fixed_span,
                  begin_const,
                  end_const,
                  size,
                  empty,
                  front_const,
                  back_const,
                  subscript_const,
                  data_const>;
#endif

// Usable in a constant expression: `run` holds a C of int, and the question is
// whether a call of it is one.
#define PARITY_CONSTEXPR(id, ...)                                              \
  struct id {                                                                  \
    static constexpr const char* name = #id;                                   \
    static constexpr bool compare_noexcept = false;                            \
    template <typename C>                                                      \
    static constexpr int run() {                                               \
      __VA_ARGS__;                                                             \
      return 0;                                                                \
    }                                                                          \
    template <typename C, typename E>                                          \
    static auto ask(int) -> yes<std::integral_constant<int, run<C>()>, false>; \
    template <typename C, typename E>                                          \
    static void ask(...);                                                      \
  };
struct increment {
  constexpr int operator()(int x) const { return x + 1; }
};
PARITY_CONSTEXPR(constexpr_value_construct, const C c(3); (void)c)
PARITY_CONSTEXPR(constexpr_copy, const C a(3); const C b(a); (void)b)
PARITY_CONSTEXPR(constexpr_move, C a(3); const C b(std::move(a)); (void)b)
PARITY_CONSTEXPR(constexpr_copy_assign, C a(3); const C b(4); a = b)
PARITY_CONSTEXPR(constexpr_assign_value, C a(4); a = 3)
PARITY_CONSTEXPR(constexpr_emplace, C a(4); (void)a.emplace(3))
PARITY_CONSTEXPR(constexpr_swap, C a(3); C b(4); a.swap(b))
PARITY_CONSTEXPR(constexpr_has_value, const C a(3); (void)a.has_value(); (void)static_cast<bool>(a))
PARITY_CONSTEXPR(constexpr_dereference, C a(3); (void)*a)
PARITY_CONSTEXPR(constexpr_dereference_const, const C a(3); (void)*a)
PARITY_CONSTEXPR(constexpr_dereference_rvalue, C a(3); (void)*std::move(a))
PARITY_CONSTEXPR(constexpr_dereference_const_rvalue, const C a(3); (void)*std::move(a))
PARITY_CONSTEXPR(constexpr_arrow, C a(3); (void)a.operator->())
PARITY_CONSTEXPR(constexpr_arrow_const, const C a(3); (void)a.operator->())
PARITY_CONSTEXPR(constexpr_value, C a(3); (void)a.value())
PARITY_CONSTEXPR(constexpr_value_const, const C a(3); (void)a.value())
PARITY_CONSTEXPR(constexpr_value_rvalue, C a(3); (void)std::move(a).value())
PARITY_CONSTEXPR(constexpr_value_const_rvalue, const C a(3); (void)std::move(a).value())
PARITY_CONSTEXPR(constexpr_value_or, const C a(3); (void)a.value_or(1))
PARITY_CONSTEXPR(constexpr_value_or_rvalue, C a(3); (void)std::move(a).value_or(1))
PARITY_CONSTEXPR(constexpr_equal, const C a(3); (void)(a == a); (void)(a == 3); (void)(a != a))
#if defined(__cpp_lib_optional) && __cpp_lib_optional >= 202110L
PARITY_CONSTEXPR(constexpr_transform, const C a(3); (void)a.transform(increment{}))
#else
using constexpr_transform = constexpr_equal;  // std has none: the body would not compile
#endif
using constant = list<constexpr_value_construct,
                      constexpr_copy,
                      constexpr_move,
                      constexpr_copy_assign,
                      constexpr_assign_value,
                      constexpr_emplace,
                      constexpr_swap,
                      constexpr_has_value,
                      constexpr_dereference,
                      constexpr_dereference_const,
                      constexpr_dereference_rvalue,
                      constexpr_dereference_const_rvalue,
                      constexpr_arrow,
                      constexpr_arrow_const,
                      constexpr_value,
                      constexpr_value_const,
                      constexpr_value_rvalue,
                      constexpr_value_const_rvalue,
                      constexpr_value_or,
                      constexpr_value_or_rvalue,
                      constexpr_equal,
                      constexpr_transform>;

}  // namespace questions

// ---- The known differences -----------------------------------------------------------

enum class what {
  same,
  not_offered,    // only in `known`: METL offers it for no element, std for some
  std_only,       // compiles for std
  metl_only,      // compiles for METL
  other_result,   // both compile, and return something else
  weaker,         // std promises noexcept, METL does not
  unsafe_promise  // METL promises noexcept with a functor that can throw, std does not
};
constexpr const char* what_names[] = {"same",
                                      "not offered",
                                      "only std compiles",
                                      "only METL compiles",
                                      "other result",
                                      "METL not noexcept",
                                      "METL noexcept, but the functor throws"};

struct known_difference {
  unsigned families;
  const char* questions;  // separated by spaces
  unsigned elements;      // exactly these, of those the family has, or `any`
  what kind;
  bool varies;
  const char* why;
};
constexpr bool varies = true;
constexpr bool always = false;

constexpr known_difference known[] = {
    // What an element allows.
    {containers_ | queues_,
     "copy_construct copy_assign construct_from_const_rvalue construct_from_lvalue",
     move_only_ | pinned_,
     what::std_only,
     always,
     "std declares the copy for every element and fails in its body; METL's answer is true (#601)"},
    {containers_,
     "move_construct move_assign swap_free assign_braces",
     pinned_,
     what::std_only,
     always,
     "std moves its buffer; METL holds the elements itself, and these cannot move"},
    {containers_ | queues_,
     "move_construct",
     throwing_move_,
     what::weaker,
     varies,
     "the elements move one by one, and this one's move can throw"},
    {containers_ | queues_, "move_assign", throwing_move_, what::weaker, varies, "as move_construct"},
    {containers_ | queues_,
     "swap_free swap_member",
     throwing_move_,
     what::weaker,
     varies,
     "as move_construct"},
    {vector_ | deque_ | sets_ | queues_,
     "swap_free swap_member",
     throwing_assign_,
     what::weaker,
     varies,
     "elements both sides hold are swapped, and std::swap assigns; a map relocates instead"},
    {containers_, "swap_member", pinned_, what::weaker, varies, "it does not compile when called"},
    {maps_,
     "map_emplace_copy",
     move_only_ | pinned_,
     what::std_only,
     always,
     "std declares emplace for any arguments and fails in its body"},
    {maps_, "map_emplace_move map_try_emplace_move", pinned_, what::std_only, always, "as map_emplace_copy"},
    {maps_ | key_maps_,
     "map_emplace_int",
     any,
     what::std_only,
     always,
     "as map_emplace_copy: an int does not make a const int*"},
    {maps_, "map_try_emplace_int", any, what::std_only, always, "as map_emplace_int"},
    {vector_,
     "insert_range assign_range",
     move_only_ | pinned_,
     what::metl_only,
     varies,
     "METL declares the range form for every element, as the standard does; libc++ asks more"},
    {optional_ | expected_value_,
     "emplace_int emplace_none emplace_pointer",
     any,
     what::metl_only,
     varies,
     "the argument types are checked when the call compiles (std::optional's Mandates), not by its "
     "declaration"},
    {expected_,
     "swap_member",
     pinned_,
     what::metl_only,
     varies,
     "METL states the reason in a static_assert (compile_fail/expected_swap_two_throwing_moves.cpp)"},
    {expected_value_,
     "equals_int",
     any,
     what::std_only,
     varies,
     "std declares it for any type and fails in its body"},

    // What METL does not offer.
    {vector_ | deque_ | static_unordered_map::mask | static_unordered_map_key::mask |
         static_unordered_set::mask,
     "construct_from_int",
     any,
     what::not_offered,
     always,
     "a capacity is fixed: there is no constructor from a size or a bucket count"},
    {vector_ | deque_ | static_unordered_map::mask | static_unordered_map_key::mask |
         static_unordered_set::mask,
     "construct_from_element construct_from_element_rvalue",
     any,
     what::not_offered,
     always,
     "the element int is read as a size"},
    {deque_,
     "equal not_equal less greater_equal construct_from_list",
     any,
     what::not_offered,
     always,
     "fixed_deque offers the two ends, indexing and iteration"},
    {deque_,
     "erase_iterator erase_const_iterator erase_range insert_copy insert_move insert_count insert_range "
     "emplace_at "
     "resize resize_value assign_count assign_range",
     any,
     what::not_offered,
     always,
     "as above: nothing in the middle"},
    {deque_ | flat_ | unordered_, "max_size", any, what::not_offered, always, "capacity() says it"},
    {unordered_ | static_unordered_map_key::mask,
     "equal not_equal",
     any,
     what::not_offered,
     always,
     "each lookup would hash; the header names the loop to write"},
    {flat_, "rbegin", any, what::not_offered, always, "not offered by the keyed containers"},
    {flat_ | unordered_, "erase_range", any, what::not_offered, always, "erase_if does it in one pass"},
    {keyed_ | throwing_functors_, "count", any, what::not_offered, varies, "contains() says it"},
    {unordered_ | static_unordered_map_key::mask | throwing_functors_,
     "equal_range equal_range_const",
     any,
     what::not_offered,
     varies,
     "a key has one entry at most"},
    {sets_,
     "set_insert_copy set_insert_move",
     any,
     what::not_offered,
     always,
     "emplace and try_emplace do it"},
    {maps_ | key_maps_,
     "map_try_emplace_none map_at",
     any,
     what::not_offered,
     always,
     "find_value() returns a pointer instead of throwing"},
    {flat_map::mask | flat_map_key::mask,
     "map_subscript map_subscript_move",
     any,
     what::not_offered,
     always,
     "flat_map has no operator[]: it would insert"},
    {fifo_lifo_,
     "equal not_equal less greater_equal",
     any,
     what::not_offered,
     always,
     "the queues offer their ends only"},

    // What METL returns.
    {vector_ | deque_,
     "push_back_int push_back_copy push_back_move push_back_braces",
     any,
     what::other_result,
     always,
     "push_back returns the element, as emplace_back"},
    {deque_, "push_front_copy push_front_move", any, what::other_result, always, "as push_back"},
    {fifo_lifo_, "push_int push_copy push_move push_braces", any, what::other_result, always, "as push_back"},
    {keyed_ | throwing_functors_,
     "erase_key",
     any,
     what::other_result,
     varies,
     "a key has one entry at most: a bool, not a count"},
    {maps_ | key_maps_,
     "map_insert_or_assign_move map_insert_or_assign_int",
     any,
     what::other_result,
     always,
     "the entry; try_insert_or_assign returns std's pair"},
    {sets_,
     "iterator_from_const_iterator",
     any,
     what::metl_only,
     varies,
     "METL's set has one iterator type; libstdc++'s two do not convert back"},

    // What std has only in a later standard.
    {keyed_ | throwing_functors_, "contains", any, what::metl_only, varies, "std: C++20"},
    {optional_, "transform transform_const transform_rvalue", any, what::metl_only, varies, "std: C++23"},
    {optional_, "constexpr_copy_assign constexpr_assign_value", any, what::metl_only, varies, "std: C++20"},
    {expected_value_,
     "trivial_copy_assign trivial_move_assign",
     any,
     what::metl_only,
     varies,
     "std: trivial in libstdc++, not in libc++"},

    // Constant expressions.
    {optional_,
     "constexpr_dereference constexpr_dereference_rvalue constexpr_arrow constexpr_value "
     "constexpr_value_rvalue",
     any,
     what::std_only,
     always,
     "only the const accessors are constexpr"},
    {optional_, "constexpr_value_or constexpr_value_or_rvalue", any, what::std_only, always, "as above"},
    {optional_ | expected_value_,
     "constexpr_emplace constexpr_swap",
     any,
     what::std_only,
     varies,
     "std: C++20; METL changes a live object at run time only"},
    {expected_value_, "constexpr_assign_value", any, what::std_only, varies, "as above"},

#if !METL_DETAIL_CONSTEXPR_LIFETIME
    {optional_,
     "constexpr_value_construct constexpr_copy constexpr_move constexpr_copy_assign constexpr_assign_value "
     "constexpr_has_value constexpr_dereference_const constexpr_dereference_const_rvalue "
     "constexpr_arrow_const "
     "constexpr_value_const constexpr_value_const_rvalue constexpr_equal",
     any,
     what::std_only,
     varies,
     "a literal type from C++20, whatever the element"},
#endif

    // A functor that can throw.
    {(1u << 16) | (1u << 17),
     "find find_const find_int contains equal_range equal_range_const lower_bound lower_bound_const "
     "upper_bound "
     "upper_bound_const",
     any,
     what::unsafe_promise,
     varies,
     "a program's own std::less looks like the library's, so its operator is judged (#834)"},
    {1u << 18, "pop", any, what::unsafe_promise, varies, "as above"},

    // span.
    {spans_,
     "from_iterators from_iterator_and_size",
     any,
     what::std_only,
     always,
     "C++17 cannot ask whether an iterator is contiguous; pass data() and size()"},
    {(1u << 20) | (1u << 22),
     "from_pointer_and_const_pointer",
     any,
     what::std_only,
     always,
     "std takes any sentinel; METL asks for two pointers it could use alike"},
    {spans_,
     "from_null_and_size",
     any,
     what::metl_only,
     always,
     "METL's parameter is a pointer, so nullptr converts; std's is a template"},
};

// ---- Asking and checking -----------------------------------------------------------

struct difference {
  unsigned family;
  const char* family_name;
  const char* question;
  int element;
  what kind;
  bool metl_offers;  // for some element of the family
};
std::vector<difference>& differences() {
  static std::vector<difference> found;
  return found;
}
unsigned families_asked = 0;
int questions_asked = 0;

template <typename Question, typename Family, typename E>
constexpr what compare() {
  constexpr answer mine = ask<Question, typename Family::template mine<E>, E>();
  constexpr answer theirs = ask<Question, typename Family::template theirs<E>, E>();
  if (mine.compiles != theirs.compiles) {
    return mine.compiles ? what::metl_only : what::std_only;
  }
  if ((mine.result.fits & theirs.result.fits) == 0 && mine.compiles) {
    return what::other_result;
  }
  if (mine.result.qualifiers != theirs.result.qualifiers) {
    return what::other_result;
  }
  if (Question::compare_noexcept && theirs.nothrow && !mine.nothrow) {
    return what::weaker;
  }
  if (Family::functor_throws && mine.nothrow && !theirs.nothrow) {
    return what::unsafe_promise;
  }
  return what::same;
}

template <typename Family, typename Question, typename... Es>
void ask_elements(list<Es...>) {
  constexpr what kinds[] = {compare<Question, Family, Es>()...};
  constexpr int elements[] = {element_index<Es>...};
  constexpr bool offered = (ask<Question, typename Family::template mine<Es>, Es>().compiles || ...);
  for (std::size_t i = 0; i < sizeof...(Es); ++i) {
    ++questions_asked;
    if (kinds[i] != what::same) {
      differences().push_back({Family::mask, Family::name, Question::name, elements[i], kinds[i], offered});
    }
  }
}
// Of these elements only.
template <typename Family, typename Elements, typename... Questions>
void ask_of(list<Questions...>) {
  (ask_elements<Family, Questions>(Elements{}), ...);
}
template <typename Family, typename... Questions>
void ask_questions(list<Questions...>) {
  (ask_elements<Family, Questions>(typename Family::elements{}), ...);
}
template <typename Family, typename... Lists>
void ask_all() {
  families_asked |= Family::mask;
  (ask_questions<Family>(Lists{}), ...);
}

unsigned elements_of(unsigned family) {
  if ((family & (queues_ | fifo_lifo_)) != 0) {
    return ~(1u | pinned_);
  }
  return ~0u;
}

bool covers(const known_difference& k, const difference& d) {
  const bool same_kind = k.kind == d.kind || (k.kind == what::not_offered && d.kind == what::std_only);
  return same_kind && (k.families & d.family) != 0 && (k.kind != what::not_offered || !d.metl_offers) &&
         (k.elements == any || (k.elements & (1u << d.element)) != 0);
}

// Calls f with every question an entry names.
template <typename F>
void for_each_question(const known_difference& k, F f) {
  std::string_view rest = k.questions;
  while (!rest.empty()) {
    const std::size_t end = rest.find(' ');
    f(rest.substr(0, end));
    rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
  }
}

void check_differences() {
  for (const difference& d : differences()) {
    bool listed = false;
    for (const known_difference& k : known) {
      if (covers(k, d)) {
        for_each_question(k, [&](std::string_view q) { listed = listed || q == d.question; });
      }
    }
    if (!listed) {
      std::fprintf(stderr,
                   "%s.%s with %s: %s\n",
                   d.family_name,
                   d.question,
                   element_names[d.element],
                   what_names[static_cast<int>(d.kind)]);
    }
    CHECK(listed);
  }
  // An entry nothing matches any more would excuse the difference when it returns.
  for (const known_difference& k : known) {
    if (k.varies) {
      continue;
    }
    for_each_question(k, [&](std::string_view q) {
      for (unsigned family = 1; family != 0; family <<= 1) {
        if ((k.families & families_asked & family) == 0) {
          continue;
        }
        unsigned seen = 0;
        for (const difference& d : differences()) {
          if (d.family == family && q == d.question && covers(k, d)) {
            seen |= 1u << d.element;
          }
        }
        const bool current = k.elements == any ? seen != 0 : seen == (k.elements & elements_of(family));
        if (!current) {
          std::fprintf(stderr,
                       "family %#x no longer differs in %.*s: delete it from `known`\n",
                       family,
                       static_cast<int>(q.size()),
                       q.data());
        }
        CHECK(current);
      }
    });
  }
}

// ---- Calls whose body must compile ----------------------------------------------------
//
// A declaration can promise what the body then rejects, so these are called,
// on both sides, and must give the same.

template <typename Iterator, typename = void>
struct names_value : std::false_type {};
template <typename Iterator>
struct names_value<Iterator, std::void_t<decltype(std::declval<Iterator>()->value)>> : std::true_type {};
// The value under `key`, or -1.
template <typename Map>
int mapped(Map& map, int key) {
  const auto it = map.find(key);
  if (it == map.end()) {
    return -1;
  }
  if constexpr (names_value<decltype(it)>::value) {
    return static_cast<int>(it->value);
  } else {
    return static_cast<int>(it->second);
  }
}
struct explicit_value {  // built from an int only by direct-initialization
  int v;
  explicit explicit_value(int x) noexcept : v(x) {}
  explicit operator int() const noexcept { return v; }
};
struct pinned_value {
  int v;
  pinned_value(int x) noexcept : v(x) {}
  pinned_value(const pinned_value&) = delete;
  pinned_value& operator=(const pinned_value&) = delete;
  explicit operator int() const noexcept { return v; }
};

template <template <typename> class Map, typename V>
int build_mapped() {
  Map<V> m;
  const bool first = m.try_emplace(1, 5).second;
  const bool second = m.try_emplace(1, 6).second;
  return mapped(m, 1) * 100 + (first ? 10 : 0) + (second ? 1 : 0);
}
template <typename V>
using metl_flat_map = metl::flat_map<int, V, 4>;
template <typename V>
using metl_unordered_map = metl::static_unordered_map<int, V, 4>;
template <typename V>
using std_ordered_map = std::map<int, V>;
template <typename V>
using std_unordered_map = std::unordered_map<int, V>;

// `Expected<T, E>` and `Unexpected<E>` of either library.
template <template <typename, typename> class Expected, template <typename> class Unexpected>
int assign_unexpected() {
  Unexpected<int> error(7);
  const Unexpected<int> const_error(7);
  Expected<from_anything, int> a;
  Expected<from_anything, int> b;
  Expected<from_anything, int> c;
  a = error;
  b = const_error;
  c = std::move(error);
  return (a.has_value() ? 100 : 0) + (b.has_value() ? 10 : 0) + (c.has_value() ? 1 : 0);
}
template <template <typename, typename> class Expected, template <typename> class Unexpected>
int transform_to_void() {
  int seen = 0;
  const auto see = [&seen](int x) { seen += x; };
  Expected<int, int> good(5);
  Expected<int, int> bad = Unexpected<int>(3);
  auto a = good.transform(see);
  auto b = bad.transform(see);
  static_assert(std::is_same_v<decltype(a), Expected<void, int>>);
  return seen * 100 + (a.has_value() ? 10 : 0) + (b.has_value() ? 1 : 0);
}
template <typename E>
using metl_unexpected = metl::unexpected<E>;
template <typename T, typename E>
using metl_expected = metl::expected<T, E>;

void check_calls() {
  CHECK_EQ((build_mapped<metl_flat_map, explicit_value>()),
           (build_mapped<std_ordered_map, explicit_value>()));
  CHECK_EQ((build_mapped<metl_unordered_map, explicit_value>()),
           (build_mapped<std_unordered_map, explicit_value>()));
  CHECK_EQ((build_mapped<metl_unordered_map, pinned_value>()),
           (build_mapped<std_unordered_map, pinned_value>()));

  // The answers of std::expected, for a standard that does not have it.
  int assigned = 0;
  int transformed = 510;
#if defined(__cpp_lib_expected)
  assigned = assign_unexpected<std::expected, std::unexpected>();
  transformed = transform_to_void<std::expected, std::unexpected>();
#endif
  CHECK_EQ((assign_unexpected<metl_expected, metl_unexpected>()), assigned);
  CHECK_EQ((transform_to_void<metl_expected, metl_unexpected>()), transformed);
}

void ask_everything() {
  namespace q = questions;
  ask_all<fixed_vector, q::lifetime, q::range, q::sequence>();
  ask_all<fixed_deque, q::lifetime, q::range, q::sequence>();
  ask_of<fixed_vector, queue_elements>(q::emplace_ends{});
  ask_of<fixed_deque, queue_elements>(q::emplace_ends{});
  ask_all<flat_map, q::lifetime, q::range, q::lookup, q::bounds, q::comparator, q::map>();
  ask_all<flat_map_key, q::lookup, q::bounds, q::comparator, q::map>();
  ask_all<flat_set, q::lifetime, q::range, q::lookup, q::bounds, q::comparator, q::set>();
  ask_all<static_unordered_map, q::lifetime, q::range, q::lookup, q::map>();
  ask_all<static_unordered_map_key, q::lifetime, q::lookup, q::map>();
  ask_all<static_unordered_set, q::lifetime, q::range, q::lookup, q::set>();
  ask_all<fixed_queue, q::lifetime, q::adaptor>();
  ask_all<fixed_stack, q::lifetime, q::adaptor>();
  ask_all<fixed_priority_queue, q::lifetime, q::adaptor>();
  ask_all<optional, q::lifetime, q::wrapper, q::only_optional>();
  ask_of<optional, list<int>>(q::constant{});
  ask_all<flat_set_throwing_less, q::lookup, q::bounds>();
  ask_all<flat_map_throwing_less, q::lookup, q::bounds>();
  ask_all<set_throwing_hash, q::lookup>();
  ask_all<map_throwing_hash, q::lookup>();
  ask_all<flat_set_own_less, q::lookup, q::bounds>();
  ask_all<flat_map_own_less, q::lookup, q::bounds>();
  ask_all<queue_own_less, list<q::pop>>();
  ask_all<queue_throwing_less, list<q::pop>>();
#if defined(__cpp_lib_span)
  ask_all<span, q::span>();
  ask_all<span_const, q::span>();
  ask_all<span_fixed, q::span>();
  ask_all<span_fixed_const, q::span>();
#endif
#if defined(__cpp_lib_expected)
  ask_all<expected_value, q::lifetime, q::wrapper>();
  ask_of<expected_value, list<int>>(q::constant{});
  ask_all<expected_error, q::lifetime, q::error_side>();
  ask_all<expected_void, q::lifetime, q::error_side>();
#endif
}

}  // namespace parity

int main() {
  parity::ask_everything();
  parity::check_differences();
  parity::check_calls();
  std::printf("asked %d questions, %d answered differently, all listed: %s\n",
              parity::questions_asked,
              static_cast<int>(parity::differences().size()),
              metl_test::exit_code() == 0 ? "yes" : "no");
  return metl_test::exit_code();
}
