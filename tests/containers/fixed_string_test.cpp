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

// The const char* constructor is explicit (#161): a literal passed for a
// fixed_string parameter, returned from a function or copy-initialized used to
// convert silently and assert when it did not fit.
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
  if (!text.empty() || text.capacity() != 8 || text.c_str()[0] != '\0') {
    return 1;
  }

  if (!text.try_assign("ab")) {
    return 2;
  }

  if (text.size() != 2 || text[0] != 'a' || text[1] != 'b') {
    return 3;
  }

  if (!text.try_push_back('c') || !text.try_append("de")) {
    return 4;
  }

  if (text.size() != 5 || text.back() != 'e') {
    return 5;
  }

  auto view = text.as_span();
  if (view.size() != 5 || view[2] != 'c') {
    return 6;
  }

  metl::fixed_string<8> same("abcde");
  if (text != same) {
    return 7;
  }

  text.pop_back();
  if (text.size() != 4 || text.c_str()[4] != '\0') {
    return 8;
  }

  if (!text.try_append("fghi")) {
    return 9;
  }

  if (!text.full() || text.c_str()[8] != '\0') {
    return 10;
  }

  if (text.try_append("yz")) {
    return 11;
  }

  if (text.size() != 8 || text.back() != 'i') {
    return 12;
  }

  text.clear();
  if (!text.empty() || text.c_str()[0] != '\0') {
    return 13;
  }

  // Constructing from a string that fits is fine (exact-capacity boundary).
  metl::fixed_string<5> exact("abcde");
  if (exact.size() != 5 || exact.back() != 'e') {
    return 14;
  }

  // assign() is the recoverable, non-asserting overflow path: it reports
  // failure via its bool result and leaves the string unchanged rather than
  // silently truncating. (The const char* constructor instead asserts on
  // overflow, which cannot be exercised in-process without aborting.)
  metl::fixed_string<3> small;
  if (small.try_assign("toolong")) {
    return 15;
  }
  if (!small.empty()) {
    return 16;
  }

  // Cross-capacity comparison: content is compared, not capacity. Equal
  // content in differing-capacity strings compares equal.
  metl::fixed_string<8> abc8("abc");
  metl::fixed_string<16> abc16("abc");
  if (!(abc8 == abc16) || abc8 != abc16) {
    return 17;
  }
  if (abc8 < abc16 || abc16 < abc8 || !(abc8 <= abc16) || !(abc8 >= abc16)) {
    return 18;
  }

  // Lexicographic ordering by byte content across capacities: "abc" < "abd".
  metl::fixed_string<16> abd16("abd");
  if (!(abc8 < abd16) || !(abc8 <= abd16) || abc8 >= abd16 || abc8 == abd16) {
    return 19;
  }
  if (!(abd16 > abc8) || !(abd16 >= abc8) || abd16 <= abc8) {
    return 20;
  }

  // Text on the left against equal contents (#776): not greater, and both <=
  // and >= hold, as with the text on the right.
  if ("abc" > abc8 || "abc" < abc8 || !("abc" <= abc8) || !("abc" >= abc8)) {
    return 30;
  }

  // Prefix ordering: a proper prefix is less than the longer string.
  metl::fixed_string<8> ab8("ab");
  metl::fixed_string<16> abc16b("abc");
  if (!(ab8 < abc16b) || abc16b < ab8 || ab8 == abc16b) {
    return 21;
  }

  // std::hash smoke: equal content -> equal hash (even across capacities),
  // and fixed_string is usable as a hash-map key type.
  std::hash<metl::fixed_string<8>> hash8;
  std::hash<metl::fixed_string<16>> hash16;
  if (hash8(abc8) != hash16(abc16)) {
    return 22;
  }
  if (hash8(abc8) == hash8(ab8)) {
    // Distinct content should (overwhelmingly) hash differently; a collision
    // here for such short inputs indicates a broken hasher.
    return 23;
  }

  std::unordered_map<metl::fixed_string<8>, int> keyed;
  keyed[abc8] = 42;
  keyed[ab8] = 7;
  if (keyed.size() != 2 || keyed[metl::fixed_string<8>("abc")] != 42 || keyed[ab8] != 7) {
    return 24;
  }

  // #444: the const front()/back() overloads and the asserting pop_back() had
  // only ever run on an empty string, in the death tests. Run them where they
  // succeed.
  const metl::fixed_string<8>& abc_view = abc8;
  if (abc_view.front() != 'a') {
    return 25;
  }
  if (abc_view.back() != 'c') {
    return 26;
  }

  metl::fixed_string<8> popped("xyz");
  popped.pop_back();
  if (popped.size() != 2 || popped.back() != 'y' || popped.c_str()[2] != '\0') {
    return 27;
  }
  popped.pop_back();
  popped.pop_back();
  if (!popped.empty() || popped.c_str()[0] != '\0') {
    return 28;
  }

  // swap moves the terminator too. assign("ab") over "abcdef" leaves "def"
  // past the terminator; after the swap that storage holds "WXYZ", and the
  // byte after it must be the terminator, not the stale 'e' (#755).
  {
    metl::fixed_string<8> shorter("abcdef");
    shorter.assign("ab");
    metl::fixed_string<8> longer("WXYZ");
    shorter.swap(longer);
    if (std::strcmp(shorter.c_str(), "WXYZ") != 0 || std::strcmp(longer.c_str(), "ab") != 0) {
      return 29;
    }
  }

  // Capacities 0 and 1 (#776): c_str() is terminated, the NUL sits at index
  // Capacity when full, and an append that does not fit is refused.
  {
    metl::fixed_string<0> none;
    if (none.size() != 0 || none.c_str()[0] != '\0' || none.try_append("a") || none.c_str()[0] != '\0') {
      return 31;
    }
    metl::fixed_string<1> one;
    if (!one.try_append("a") || one.try_append("b") || one.size() != 1 || one.c_str()[0] != 'a' ||
        one.c_str()[1] != '\0') {
      return 32;
    }
  }

  // A NUL inside the string is a character of it. C text ends at its first
  // NUL, so it never equals such a string, not even the literal it was built from.
  {
    const char raw[3] = {'a', '\0', 'b'};
    metl::fixed_string<8> with_nul;
    with_nul.append(metl::span<const char>(raw, 3));
    const char* c_text = with_nul.c_str();
    if (with_nul.size() != 3 || with_nul == c_text || !(with_nul != "a\0b") || with_nul == "a" ||
        !(with_nul > "a") || !(c_text < with_nul)) {
      return 33;
    }
    metl::fixed_string<4> smaller;
    smaller.append(metl::span<const char>(raw, 3));
    if (with_nul != smaller) {
      return 34;
    }
  }

  return 0;
}
