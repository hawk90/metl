#include "metl_check.hpp"

#include <array>
#include <cstddef>
#include <type_traits>

#include <metl/span.hpp>

namespace {

constexpr bool static_checks() {
  int values[] = {1, 2, 3, 4};
  metl::span<int> view(values);

  if (view.size() != 4) {
    return false;
  }

  if (view.front() != 1 || view.back() != 4) {
    return false;
  }

  auto middle = view.subspan(1, 2);
  if (middle.size() != 2 || middle[0] != 2 || middle[1] != 3) {
    return false;
  }

  auto prefix = view.first(2);
  auto suffix = view.last(2);

  return prefix[1] == 2 && suffix[0] == 3;
}

static_assert(static_checks(), "span constexpr checks failed");

// Compile-time checks for fixed-extent span.
constexpr bool fixed_extent_checks() {
  int values[] = {10, 20, 30, 40, 50};
  metl::span<int, 5> fixed(values);

  static_assert(decltype(fixed)::extent == 5, "extent must be 5");

  if (fixed.size() != 5) {
    return false;
  }

  // Templated first<N>() returns fixed-extent span.
  auto head = fixed.first<2>();
  static_assert(decltype(head)::extent == 2, "first<2>() extent must be 2");
  if (head.size() != 2 || head[0] != 10 || head[1] != 20) {
    return false;
  }

  // Templated last<N>().
  auto tail = fixed.last<2>();
  static_assert(decltype(tail)::extent == 2, "last<2>() extent must be 2");
  if (tail[0] != 40 || tail[1] != 50) {
    return false;
  }

  // Templated subspan<Offset, Count>().
  auto mid = fixed.subspan<1, 3>();
  static_assert(decltype(mid)::extent == 3, "subspan<1,3>() extent must be 3");
  if (mid.size() != 3 || mid[0] != 20 || mid[2] != 40) {
    return false;
  }

  // Templated subspan<Offset>() — Count defaults to Extent-Offset.
  auto suffix = fixed.subspan<2>();
  static_assert(decltype(suffix)::extent == 3, "subspan<2>() extent must be Extent-2 = 3");
  if (suffix.size() != 3 || suffix[0] != 30) {
    return false;
  }

  return true;
}

static_assert(fixed_extent_checks(), "fixed extent span checks failed");

// Storage size: fixed-extent should be pointer-sized only.
static_assert(sizeof(metl::span<int, 4>) == sizeof(int*), "fixed-extent span must store data only");
static_assert(sizeof(metl::span<int>) >= sizeof(int*) + sizeof(std::size_t),
              "dynamic-extent span stores data + size");

// dynamic_extent value.
static_assert(metl::dynamic_extent == static_cast<std::size_t>(-1), "dynamic_extent sentinel");

// CTAD: from C-array.
constexpr bool ctad_checks() {
  int arr[] = {1, 2, 3};
  metl::span ctad_arr{arr};
  static_assert(std::is_same<decltype(ctad_arr), metl::span<int, 3>>::value,
                "CTAD from array deduces fixed extent");
  return ctad_arr.size() == 3;
}

static_assert(ctad_checks(), "CTAD checks failed");

// Cross-extent conversion: fixed -> dynamic.
constexpr bool cross_extent_checks() {
  int arr[] = {7, 8, 9};
  metl::span<int, 3> fixed(arr);
  metl::span<int> dyn(fixed);
  if (dyn.size() != 3 || dyn[1] != 8) {
    return false;
  }
  // int -> const int (qualification conversion).
  metl::span<const int, 3> cfixed(fixed);
  return cfixed[2] == 9;
}

static_assert(cross_extent_checks(), "cross-extent checks failed");

// Fixed-extent constructors are explicit where only a run-time check can catch
// a size mismatch, as std::span's (#161), and a std::array of the wrong size
// does not convert at all.
struct sized_buffer {  // a container of run-time size, as fixed_vector
  constexpr int* data() noexcept { return nullptr; }
  constexpr std::size_t size() const noexcept { return 0; }
};
static_assert(std::is_convertible_v<std::array<int, 4>&, metl::span<int, 4>>,
              "matching std::array: implicit");
static_assert(std::is_convertible_v<const std::array<int, 4>&, metl::span<const int, 4>>,
              "matching const std::array: implicit");
static_assert(!std::is_constructible_v<metl::span<int, 4>, std::array<int, 3>&>,
              "a std::array of another size does not convert, even explicitly");
static_assert(!std::is_constructible_v<metl::span<const int, 4>, std::array<int, 3>>,
              "nor does a temporary one");
static_assert(std::is_convertible_v<std::array<int, 3>&, metl::span<int>>,
              "any std::array to a dynamic span");
static_assert(std::is_constructible_v<metl::span<int, 4>, sized_buffer&> &&
                  !std::is_convertible_v<sized_buffer&, metl::span<int, 4>>,
              "run-time-sized container to a fixed span: explicit");
static_assert(std::is_constructible_v<metl::span<int, 4>, metl::span<int>> &&
                  !std::is_convertible_v<metl::span<int>, metl::span<int, 4>>,
              "dynamic span to a fixed one: explicit");
static_assert(std::is_convertible_v<metl::span<int, 4>, metl::span<int>> &&
                  std::is_convertible_v<metl::span<int, 4>, metl::span<const int, 4>>,
              "fixed to dynamic, and adding const: implicit");
static_assert(std::is_constructible_v<metl::span<int, 4>, int*, std::size_t> &&
                  !std::is_convertible_v<int*, metl::span<int, 4>>,
              "pointer and count to a fixed span: explicit");

// The pointer constructors take only a qualification conversion, as std::span
// (#753, #761): `last` may be less qualified than T, and no pointer may be to
// a derived class, which the span would index by sizeof(T). Checked at run
// time, not by static_assert, so that a mutant reopening one still builds and
// fails the test.
namespace {
struct span_base {
  int b;
};
struct span_derived : span_base {
  int d;
};
struct converts_to_pointer {
  int* p;
  operator int*() const { return p; }  // NOLINT(google-explicit-constructor)
};
}  // namespace

// CTAD from std::array deduces its size as the extent, as std::span's guides.
constexpr bool std_array_ctad() {
  std::array<int, 3> a{};
  const std::array<int, 3> ca{};
  static_assert(std::is_same_v<decltype(metl::span(a)), metl::span<int, 3>>, "std::array: static extent");
  static_assert(std::is_same_v<decltype(metl::span(ca)), metl::span<const int, 3>>,
                "const std::array: static extent of const");
  sized_buffer b;
  static_assert(std::is_same_v<decltype(metl::span(b)), metl::span<int>>, "run-time size: dynamic extent");
  return metl::span(a).size() == 3 && metl::span(b).empty();
}
static_assert(std_array_ctad(), "CTAD from std::array");

// Only std::array has a static extent. A type that specializes std::tuple_size
// may report a size() other than it, so it takes the run-time path.
struct tuple_sized : sized_buffer {};
}  // namespace

template <>
struct std::tuple_size<tuple_sized> : std::integral_constant<std::size_t, 4> {};

namespace {
static_assert(std::is_constructible_v<metl::span<int, 4>, tuple_sized&> &&
                  !std::is_convertible_v<tuple_sized&, metl::span<int, 4>>,
              "a tuple_size of 4 is not trusted: explicit and checked");
static_assert(std::is_constructible_v<metl::span<int, 3>, tuple_sized&>, "nor is it a compile-time mismatch");
constexpr bool tuple_sized_ctad() {
  tuple_sized t;
  static_assert(std::is_same_v<decltype(metl::span(t)), metl::span<int>>, "tuple_size: dynamic extent");
  return metl::span(t).empty();
}
static_assert(tuple_sized_ctad(), "CTAD from a tuple_size type");

}  // namespace

// #316: a span is a borrowed range and a view, as std::span is, and a span of
// const elements can view an rvalue container for the call it is passed to.
#include <vector>
#if defined(__cpp_lib_ranges) && __cpp_lib_ranges >= 201911L
#include <algorithm>
#include <ranges>
static_assert(std::ranges::borrowed_range<metl::span<int>>, "span is a borrowed range");
static_assert(std::ranges::view<metl::span<int>>, "span is a view");
#endif
namespace {
#if defined(__cpp_lib_ranges) && __cpp_lib_ranges >= 201911L
int g_values[] = {1, 2, 3};
metl::span<int> values() {
  return metl::span<int>(g_values);
}
#endif
int sum(metl::span<const int> s) {
  int total = 0;
  for (int v : s) {
    total += v;
  }
  return total;
}
void span_cxx20_ranges_and_rvalues() {
#if defined(__cpp_lib_ranges) && __cpp_lib_ranges >= 201911L
  auto found = std::ranges::find(values(), 2);  // an iterator, not ranges::dangling
  CHECK(found != values().end());
  CHECK_EQ(*found, 2);
  auto tail = values() | std::views::drop(1);
  CHECK_EQ(*tail.begin(), 2);
#endif
  CHECK_EQ(sum(std::vector<int>{4, 5, 6}), 15);
  static_assert(!std::is_constructible_v<metl::span<int>, std::vector<int>&&>,
                "a span of non-const elements still does not bind an rvalue");
}

template <typename S, typename... Args>
constexpr bool builds = std::is_constructible_v<S, Args...>;

void span_pointer_constructors_take_qualification_only() {
  CHECK((builds<metl::span<const int>, int*, int*>));
  CHECK((builds<metl::span<const int, 3>, int*, int*>));
  CHECK((builds<metl::span<const int>, const int*, int*>));
  CHECK((builds<metl::span<const int>, int*, const int*>));
  // never dropping const
  CHECK((!builds<metl::span<int>, int*, const int*>));
  CHECK((!builds<metl::span<int>, const int*, std::size_t>));
  // a pointer to a derived class is refused
  CHECK((!builds<metl::span<span_base>, span_derived*, std::size_t>));
  CHECK((!builds<metl::span<span_base, 3>, span_derived*, std::size_t>));
  CHECK((!builds<metl::span<span_base>, span_derived*, span_derived*>));
  CHECK((!builds<metl::span<span_base>, span_derived*, span_base*>));
  CHECK((!builds<metl::span<span_base>, span_base*, span_derived*>));
  CHECK((!builds<metl::span<span_base, 3>, span_derived*, span_base*>));
  // other conversions to the pointer still reach the count form
  CHECK((builds<metl::span<int>, std::nullptr_t, std::size_t>));
  CHECK((builds<metl::span<int>, converts_to_pointer, std::size_t>));
  CHECK((builds<metl::span<int>, int*, int>));
}

void span_pointer_pair_adds_const() {
  int values[] = {1, 2, 3};
  int* first = values;
  const metl::span<const int> view(first, first + 3);
  CHECK_EQ(view.size(), std::size_t{3});
  CHECK(view.data() == values);
  CHECK_EQ(view[2], 3);
  const metl::span<const int, 3> fixed(first, first + 3);
  CHECK(fixed.data() == values);
  const metl::span<const int> none(first, first);
  CHECK(none.empty());
}

// subspan<Offset>() with the count left to default, over a dynamic extent: the
// count is size() - Offset at run time. fixed_extent_checks() covers only the
// fixed extent, at compile time (#444).
void span_subspan_default_count() {
  int values[] = {1, 2, 3, 4, 5};
  metl::span<int> dyn(values);
  auto rest = dyn.subspan<2>();
  static_assert(decltype(rest)::extent == metl::dynamic_extent,
                "subspan<Offset>() of a dynamic span stays dynamic");
  CHECK_EQ(rest.size(), std::size_t{3});
  CHECK(rest.data() == values + 2);
  CHECK_EQ(dyn.subspan<5>().size(), std::size_t{0});  // Offset == size(): empty, not a trap

  metl::span<int, 5> fixed(values);
  auto tail = fixed.subspan<3>();
  static_assert(decltype(tail)::extent == 2, "subspan<3>() of extent 5 has extent 2");
  CHECK_EQ(tail.size(), std::size_t{2});
  CHECK_EQ(tail[0], 4);
  CHECK_EQ(tail[1], 5);
}
// A span from a container is noexcept only when both data() and size() are (#874).
template <bool DataNoexcept, bool SizeNoexcept>
struct maybe_throwing_container {
  const int* data() const noexcept(DataNoexcept) { return nullptr; }
  std::size_t size() const noexcept(SizeNoexcept) { return 0; }
};
// Each of the four ways in has a constructor of its own: an lvalue or a
// temporary, to a dynamic or a fixed extent.
template <typename Span, bool DataNoexcept, bool SizeNoexcept>
inline constexpr bool nothrow_from =
    std::is_nothrow_constructible_v<Span, maybe_throwing_container<DataNoexcept, SizeNoexcept>&> &&
    std::is_nothrow_constructible_v<Span, maybe_throwing_container<DataNoexcept, SizeNoexcept>>;
template <typename Span, bool DataNoexcept, bool SizeNoexcept>
inline constexpr bool may_throw_from =
    !std::is_nothrow_constructible_v<Span, maybe_throwing_container<DataNoexcept, SizeNoexcept>&> &&
    !std::is_nothrow_constructible_v<Span, maybe_throwing_container<DataNoexcept, SizeNoexcept>>;
static_assert(nothrow_from<metl::span<const int>, true, true>);
static_assert(may_throw_from<metl::span<const int>, false, true>);
static_assert(may_throw_from<metl::span<const int>, true, false>);
static_assert(nothrow_from<metl::span<const int, 0>, true, true>);
static_assert(may_throw_from<metl::span<const int, 0>, false, true>);
static_assert(may_throw_from<metl::span<const int, 0>, true, false>);

}  // namespace

int main() {
  span_cxx20_ranges_and_rvalues();
  span_subspan_default_count();
  span_pointer_pair_adds_const();
  span_pointer_constructors_take_qualification_only();
  int values[] = {10, 20, 30};
  metl::span<int> writable(values);
  metl::span<const int> readable(writable);

  if (readable.size_bytes() != sizeof(values)) {
    return 1;
  }

  writable[1] = 99;

  if (values[1] != 99) {
    return 2;
  }

  std::size_t sum = 0;
  for (int value : readable) {
    sum += static_cast<std::size_t>(value);
  }

  if (sum != 139) {
    return 3;
  }

  // Fixed-extent runtime use.
  int fixed_values[] = {1, 2, 3, 4, 5};
  metl::span<int, 5> fixed(fixed_values);

  if (fixed.size() != 5 || fixed.extent != 5) {
    return 4;
  }

  // Reverse iterators.
  int reverse_sum = 0;
  for (auto it = fixed.rbegin(); it != fixed.rend(); ++it) {
    reverse_sum = reverse_sum * 10 + *it;
  }
  if (reverse_sum != 54321) {
    return 5;
  }

  // as_bytes.
  auto bytes = metl::as_bytes(fixed);
  if (bytes.size() != sizeof(fixed_values)) {
    return 6;
  }
  static_assert(std::is_same<decltype(bytes)::element_type, const std::byte>::value,
                "as_bytes yields const byte");
  static_assert(decltype(bytes)::extent == sizeof(int) * 5, "as_bytes preserves fixed extent");

  // as_writable_bytes.
  auto wbytes = metl::as_writable_bytes(fixed);
  if (wbytes.size() != sizeof(fixed_values)) {
    return 7;
  }
  static_assert(std::is_same<decltype(wbytes)::element_type, std::byte>::value,
                "as_writable_bytes yields mutable byte");

  // Mutate via bytes — write zero into first int.
  for (std::size_t i = 0; i < sizeof(int); ++i) {
    wbytes[i] = std::byte{0};
  }
  if (fixed_values[0] != 0) {
    return 8;
  }

  // Templated subspan returning fixed extent on dynamic source.
  metl::span<int> dyn_view(fixed_values);
  auto sub = dyn_view.subspan<1, 2>();
  static_assert(decltype(sub)::extent == 2, "subspan<1,2> on dynamic still yields fixed extent 2");
  if (sub.size() != 2 || sub[0] != 2 || sub[1] != 3) {
    return 9;
  }

  // From std::array.
  std::array<int, 4> stdarr{100, 200, 300, 400};
  metl::span<int> from_array(stdarr);
  if (from_array.size() != 4 || from_array[3] != 400) {
    return 10;
  }

  // as_bytes on dynamic-extent span yields dynamic-extent.
  auto dyn_bytes = metl::as_bytes(metl::span<int>(fixed_values));
  static_assert(decltype(dyn_bytes)::extent == metl::dynamic_extent, "dynamic span -> dynamic bytes");
  if (dyn_bytes.size() != sizeof(fixed_values)) {
    return 11;
  }

  // Default ctor for Extent==0.
  metl::span<int, 0> empty_fixed;
  if (!empty_fixed.empty() || empty_fixed.size() != 0) {
    return 12;
  }

  // Default ctor for dynamic_extent.
  metl::span<int> empty_dyn;
  if (!empty_dyn.empty()) {
    return 13;
  }

  // --- runtime subview API ---------------------------------------------------
  // The constexpr checks above run these only in constant evaluation, which does
  // not reach the METL_ASSERT precondition branches or subspan's
  // `count == dynamic_extent` arithmetic at run time.
  int rt[] = {1, 2, 3, 4, 5};
  metl::span<int> rt_view(rt);

  if (rt_view.front() != 1 || rt_view.back() != 5) {
    return 14;
  }

  metl::span<int, 5> rt_fixed(rt);
  if (rt_fixed.front() != 1 || rt_fixed.back() != 5) {
    return 15;
  }

  const auto head = rt_view.first(2);
  if (head.size() != 2 || head[0] != 1 || head[1] != 2) {
    return 16;
  }

  const auto tail = rt_view.last(2);
  if (tail.size() != 2 || tail[0] != 4 || tail[1] != 5) {
    return 17;
  }

  // Both subspan overloads: with an explicit count, and with the default
  // dynamic_extent count that makes it run to the end.
  const auto mid = rt_view.subspan(1, 3);
  if (mid.size() != 3 || mid[0] != 2 || mid[2] != 4) {
    return 18;
  }

  const auto rest = rt_view.subspan(2);
  if (rest.size() != 3 || rest[0] != 3 || rest[2] != 5) {
    return 19;
  }

  // Degenerate but legal edges: empty results at both ends.
  if (!rt_view.first(0).empty() || !rt_view.last(0).empty()) {
    return 20;
  }
  if (!rt_view.subspan(rt_view.size()).empty()) {
    return 21;
  }
  if (!rt_view.subspan(1, 0).empty()) {
    return 22;
  }

  // Template first<N>/last<N> are separate functions from the overloads above.
  const auto head_t = rt_view.first<2>();
  if (head_t.size() != 2 || head_t[0] != 1 || head_t[1] != 2) {
    return 24;
  }
  const auto tail_t = rt_view.last<2>();
  if (tail_t.size() != 2 || tail_t[0] != 4 || tail_t[1] != 5) {
    return 25;
  }
  static_assert(decltype(head_t)::extent == 2, "first<2> yields a fixed extent");
  static_assert(decltype(tail_t)::extent == 2, "last<2> yields a fixed extent");

  // Same two on a fixed-extent source, which is the branch the static_assert in
  // those functions guards.
  const auto fixed_head = rt_fixed.first<3>();
  const auto fixed_tail = rt_fixed.last<3>();
  if (fixed_head.size() != 3 || fixed_head[0] != 1 || fixed_tail[2] != 5) {
    return 26;
  }

  // The whole span through subspan, so offset 0 with an explicit full count is
  // exercised as well as the default.
  const auto whole = rt_view.subspan(0, rt_view.size());
  if (whole.size() != rt_view.size() || whole.front() != 1 || whole.back() != 5) {
    return 23;
  }

  // Nothing taken from nothing.
  const metl::span<int> nothing;
  const metl::span<int, 0> fixed_nothing;
  CHECK(nothing.first<0>().empty() && nothing.last<0>().empty());
  CHECK(fixed_nothing.first<0>().empty() && fixed_nothing.last<0>().empty());
  CHECK(nothing.first(0).empty() && nothing.last(0).empty());

  return metl_test::exit_code();
}
