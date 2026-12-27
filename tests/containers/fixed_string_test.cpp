#include "metl_check.hpp"

#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <type_traits>
#include <unordered_map>

#include <metl/expected.hpp>
#include <metl/fixed_string.hpp>
#include <metl/optional.hpp>

// #316: C++20 three-way comparison, so a struct that defaults its own <=>
// can hold one of these.
#if METL_DETAIL_HAS_THREE_WAY
#include <compare>
// clang-format off
namespace {
struct cmp_record {
  int id;
  metl::fixed_string<8> field;
  auto operator<=>(const cmp_record&) const = default;
};
void three_way_comparison() {
  const cmp_record a{1, metl::fixed_string<8>("abc")};
  const cmp_record b{1, metl::fixed_string<8>("abd")};
  if (!(a < b) || std::is_neq(a <=> a)) {
    std::abort();
  }
  // Unsigned-char order, as operator<: "\xff" sorts after "a".
  if (!std::is_gt(metl::fixed_string<4>("\xff") <=> metl::fixed_string<8>("a"))) {
    std::abort();
  }
}
}  // namespace
// clang-format on
#define METL_TEST_THREE_WAY 1
#endif

static_assert(std::is_same_v<metl::fixed_string<8>::difference_type, std::ptrdiff_t>,
              "fixed_string has a difference_type (#316)");

// The const char* constructor is explicit (#161).
static_assert(std::is_constructible_v<metl::fixed_string<8>, const char*>, "direct-init from text");
static_assert(!std::is_convertible_v<const char*, metl::fixed_string<8>>, "no implicit conversion from text");
static_assert(!std::is_convertible_v<const char (&)[4], metl::fixed_string<8>>,
              "no implicit conversion from a literal");
static_assert(!std::is_constructible_v<metl::fixed_string<8>, std::nullptr_t>, "a null pointer is not text");
// Nor through a wrapper: optional and expected convert only where T does.
static_assert(!std::is_convertible_v<const char*, metl::optional<metl::fixed_string<8>>>,
              "no implicit optional from text");
static_assert(!std::is_convertible_v<const char*, metl::expected<metl::fixed_string<8>, int>>,
              "no implicit expected from text");

int main() {
#ifdef METL_TEST_THREE_WAY
  three_way_comparison();
#endif
  metl::fixed_string<8> text;
  CHECK(text.empty());
  CHECK_EQ(text.capacity(), 8u);
  CHECK_EQ(text.c_str()[0], '\0');

  CHECK(text.try_assign("ab"));

  if (CHECK_EQ(text.size(), 2u)) {
    CHECK_EQ(text[0], 'a');
    CHECK_EQ(text[1], 'b');
  }

  CHECK(text.try_push_back('c'));
  CHECK(text.try_append("de"));

  if (CHECK_EQ(text.size(), 5u)) {
    CHECK_EQ(text.back(), 'e');
  }

  auto view = text.as_span();
  if (CHECK_EQ(view.size(), 5u)) {
    CHECK_EQ(view[2], 'c');
  }

  metl::fixed_string<8> same("abcde");
  CHECK(!(text != same));

  text.pop_back();
  if (CHECK_EQ(text.size(), 4u)) {
    CHECK_EQ(text.c_str()[4], '\0');
  }

  CHECK(text.try_append("fghi"));

  CHECK(text.full());
  CHECK_EQ(text.c_str()[8], '\0');

  CHECK(!text.try_append("yz"));

  if (CHECK_EQ(text.size(), 8u)) {
    CHECK_EQ(text.back(), 'i');
  }

  text.clear();
  CHECK(text.empty());
  CHECK_EQ(text.c_str()[0], '\0');

  // Constructing from a string that fits is fine (exact-capacity boundary).
  metl::fixed_string<5> exact("abcde");
  if (CHECK_EQ(exact.size(), 5u)) {
    CHECK_EQ(exact.back(), 'e');
  }

  // try_assign() reports overflow and leaves the string unchanged.
  metl::fixed_string<3> small;
  CHECK(!small.try_assign("toolong"));
  CHECK(small.empty());

  // Cross-capacity comparison: content is compared, not capacity. Equal
  // content in differing-capacity strings compares equal.
  metl::fixed_string<8> abc8("abc");
  metl::fixed_string<16> abc16("abc");
  CHECK(abc8 == abc16);
  CHECK(!(abc8 != abc16));
  CHECK(!(abc8 < abc16));
  CHECK(!(abc16 < abc8));
  CHECK(abc8 <= abc16);
  CHECK(abc8 >= abc16);

  // Lexicographic ordering by byte content across capacities: "abc" < "abd".
  metl::fixed_string<16> abd16("abd");
  CHECK(abc8 < abd16);
  CHECK(abc8 <= abd16);
  CHECK(!(abc8 >= abd16));
  CHECK(!(abc8 == abd16));
  CHECK(abd16 > abc8);
  CHECK(abd16 >= abc8);
  CHECK(!(abd16 <= abc8));

  // Text on the left against equal contents (#776): not greater, and both <=
  // and >= hold, as with the text on the right.
  CHECK(!("abc" > abc8));
  CHECK(!("abc" < abc8));
  CHECK("abc" <= abc8);
  CHECK("abc" >= abc8);

  // Prefix ordering: a proper prefix is less than the longer string.
  metl::fixed_string<8> ab8("ab");
  metl::fixed_string<16> abc16b("abc");
  CHECK(ab8 < abc16b);
  CHECK(!(abc16b < ab8));
  CHECK(!(ab8 == abc16b));

  // std::hash smoke: equal content -> equal hash (even across capacities),
  // and fixed_string is usable as a hash-map key type.
  std::hash<metl::fixed_string<8>> hash8;
  std::hash<metl::fixed_string<16>> hash16;
  CHECK_EQ(hash8(abc8), hash16(abc16));
  // Distinct content should (overwhelmingly) hash differently; a collision
  // here for such short inputs indicates a broken hasher.
  CHECK(!(hash8(abc8) == hash8(ab8)));

  std::unordered_map<metl::fixed_string<8>, int> keyed;
  keyed[abc8] = 42;
  keyed[ab8] = 7;
  if (CHECK_EQ(keyed.size(), 2u)) {
    CHECK_EQ(keyed[metl::fixed_string<8>("abc")], 42);
    CHECK_EQ(keyed[ab8], 7);
  }

  // The const front()/back() overloads and pop_back() where they succeed (#444).
  const metl::fixed_string<8>& abc_view = abc8;
  CHECK_EQ(abc_view.front(), 'a');
  CHECK_EQ(abc_view.back(), 'c');

  metl::fixed_string<8> popped("xyz");
  popped.pop_back();
  if (CHECK_EQ(popped.size(), 2u)) {
    CHECK_EQ(popped.back(), 'y');
    CHECK_EQ(popped.c_str()[2], '\0');
  }
  popped.pop_back();
  popped.pop_back();
  CHECK(popped.empty());
  CHECK_EQ(popped.c_str()[0], '\0');

  // swap moves the terminator too. assign("ab") over "abcdef" leaves "def"
  // past the terminator; after the swap that storage holds "WXYZ", and the
  // byte after it must be the terminator, not the stale 'e' (#755).
  {
    metl::fixed_string<8> shorter("abcdef");
    shorter.assign("ab");
    metl::fixed_string<8> longer("WXYZ");
    shorter.swap(longer);
    CHECK_EQ(std::strcmp(shorter.c_str(), "WXYZ"), 0);
    CHECK_EQ(std::strcmp(longer.c_str(), "ab"), 0);
  }

  // Capacities 0 and 1 (#776): c_str() is terminated, the NUL sits at index
  // Capacity when full, and an append that does not fit is refused.
  {
    metl::fixed_string<0> none;
    CHECK_EQ(none.size(), 0u);
    CHECK_EQ(none.c_str()[0], '\0');
    CHECK(!none.try_append("a"));
    CHECK_EQ(none.c_str()[0], '\0');
    metl::fixed_string<1> one;
    CHECK(one.try_append("a"));
    CHECK(!one.try_append("b"));
    if (CHECK_EQ(one.size(), 1u)) {
      CHECK_EQ(one.c_str()[0], 'a');
      CHECK_EQ(one.c_str()[1], '\0');
    }
  }

  // A NUL inside the string is a character of it. C text ends at its first
  // NUL, so it never equals such a string, not even the literal it was built from.
  {
    const char raw[3] = {'a', '\0', 'b'};
    metl::fixed_string<8> with_nul;
    with_nul.append(metl::span<const char>(raw, 3));
    const char* c_text = with_nul.c_str();
    CHECK_EQ(with_nul.size(), 3u);
    CHECK(!(with_nul == c_text));
    CHECK(with_nul != "a\0b");
    CHECK(!(with_nul == "a"));
    CHECK(with_nul > "a");
    CHECK(c_text < with_nul);
    metl::fixed_string<4> smaller;
    smaller.append(metl::span<const char>(raw, 3));
    CHECK(!(with_nul != smaller));
  }

  return metl_test::exit_code();
}
