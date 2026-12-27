// The helper every other test relies on: a check that cannot fail would hide
// every bug it was written for.

#include "metl_check.hpp"

#include <cstdio>
#include <cstring>
#include <type_traits>

#include <metl/expected.hpp>
#include <metl/fixed_string.hpp>
#include <metl/optional.hpp>

namespace {

// Not CHECK: this file cannot trust it. The number of a wrong expectation is
// its line.
int g_wrong_line = 0;

void expect(bool condition, int line) {
  if (!condition && g_wrong_line == 0) {
    g_wrong_line = line;
    std::printf("metl_check_test.cpp:%d: the helper is wrong\n", line);
  }
}
#define EXPECT(condition) expect((condition), __LINE__)

// How many failures the checks since the last call recorded.
int failures() {
  const int count = metl_test::failure_count();
  metl_test::failure_count() = 0;
  return count;
}

#define PASSES(check) (EXPECT(check), EXPECT(failures() == 0))
#define FAILS(check) (EXPECT(!(check)), EXPECT(failures() == 1))

void each_comparison_passes_and_fails() {
  const int two = 2;
  const int three = 3;
  PASSES(CHECK(two == 2));
  FAILS(CHECK(two == three));
  PASSES(CHECK(two != three));
  FAILS(CHECK(two != 2));
  PASSES(CHECK(two < three));
  FAILS(CHECK(two < 2));
  FAILS(CHECK(three < two));
  PASSES(CHECK(two <= 2));
  PASSES(CHECK(two <= three));
  FAILS(CHECK(three <= two));
  PASSES(CHECK(three > two));
  FAILS(CHECK(two > 2));
  FAILS(CHECK(two > three));
  PASSES(CHECK(two >= 2));
  PASSES(CHECK(three >= two));
  FAILS(CHECK(two >= three));
  PASSES(CHECK_EQ(two, 2));
  FAILS(CHECK_EQ(two, three));
}

void check_eq_takes_any_type() {
  int values[2] = {1, 2};
  int* first = values;
  const metl::fixed_string<8> text("ab");
  PASSES(CHECK_EQ(first, values));
  PASSES(CHECK_EQ(first, &values[0]));
  FAILS(CHECK_EQ(first, first + 1));
  PASSES(CHECK_EQ(text, "ab"));
  FAILS(CHECK_EQ(text, "ac"));
  int** pointer = &first;
  CHECK_DEREF_EQ(pointer, values);
  EXPECT(failures() == 0);
}

void other_expressions_pass_and_fail() {
  const bool yes = true;
  const bool no = false;
  const int two = 2;
  const int* null = nullptr;
  PASSES(CHECK(yes));
  FAILS(CHECK(no));
  PASSES(CHECK(!no));
  FAILS(CHECK(!yes));
  PASSES(CHECK(!(two == 3)));
  FAILS(CHECK(!(two == 2)));
  PASSES(CHECK(null == nullptr));
  FAILS(CHECK(null != nullptr));
  PASSES(CHECK(two + 1 == 3));
  FAILS(CHECK(two + 1 == two * 2));
  PASSES(CHECK(two == 2 && yes));
  FAILS(CHECK(two == 2 && no));
  FAILS(CHECK(two == 3 && yes));
  PASSES(CHECK(two == 3 || yes));
  FAILS(CHECK(two == 3 || no));
  PASSES(CHECK(yes ? two == 2 : no));
  FAILS(CHECK(yes ? no : two == 2));
}

// && and || still stop at the first answer: the right side here would read
// through a null pointer.
void a_guard_still_guards() {
  const int* null = nullptr;
  FAILS(CHECK(null != nullptr && *null == 1));
  PASSES(CHECK(null == nullptr || *null == 1));
}

void each_side_is_evaluated_once() {
  int left = 0;
  int right = 0;
  PASSES(CHECK(++left == ++right));
  EXPECT(left == 1 && right == 1);
  FAILS(CHECK(++left < ++right));
  EXPECT(left == 2 && right == 2);
}

// The operator that is written is the one that runs.
struct odd {
  friend bool operator==(const odd&, const odd&) { return true; }
  friend bool operator!=(const odd&, const odd&) { return true; }
};

// Compares differently when it is const, and cannot be tested when it is.
struct sensitive {
  bool operator==(int) { return true; }
  bool operator==(int) const { return false; }
  explicit operator bool() { return true; }
};

void the_written_operator_runs() {
  const odd a{};
  const odd b{};
  PASSES(CHECK(a == b));
  PASSES(CHECK(a != b));
  FAILS(CHECK(!(a != b)));
  sensitive changeable;
  const sensitive fixed{};
  PASSES(CHECK(changeable == 1));
  FAILS(CHECK(fixed == 1));
  PASSES(CHECK(changeable));
}

// A reference can name neither a bit-field nor, without a definition, a static
// const member.
struct control_register {
  unsigned mode : 3;
  static const int width = 4;
};

// Operators that bind later than the one that splits the expression.
void bits_and_shifts() {
  const unsigned flags = 6;
  PASSES(CHECK(flags & 2u));
  FAILS(CHECK(flags & 1u));
  PASSES(CHECK(flags | 1u));
  FAILS(CHECK(flags ^ 6u));
  PASSES(CHECK(flags << 1 == 12u));
  FAILS(CHECK(flags >> 1 == 6u));
  PASSES(CHECK((flags & 2u) == 2u));
  control_register reg{};
  reg.mode = 2;
  PASSES(CHECK(flags & reg.mode));
  PASSES(CHECK(reg.mode & flags));
}

void numbers_without_an_address() {
  control_register reg{};
  reg.mode = 2;
  PASSES(CHECK(reg.mode));
  PASSES(CHECK(reg.mode == 2u));
  PASSES(CHECK(2u == reg.mode));
  FAILS(CHECK(reg.mode > 2u));
  PASSES(CHECK(control_register::width == 4));
  FAILS(CHECK(5 == control_register::width));
}

// A volatile is read once, by the comparison, and printing uses that value: a
// second read of a hardware register could give another one.
void a_volatile_is_held_by_value() {
  volatile unsigned ticks = 7;
  const auto left = metl_test::splitter {}
  METL_TEST_SPLIT ticks == 7u;
  const auto right = metl_test::splitter {}
  METL_TEST_SPLIT 7u == ticks;
  static_assert(std::is_same<decltype(left), const metl_test::comparison<unsigned, unsigned>>::value, "");
  static_assert(std::is_same<decltype(right), const metl_test::comparison<unsigned, unsigned>>::value, "");
  static_assert(std::is_same<metl_test::held<const volatile unsigned>, unsigned>::value, "");
  ticks = 8;
  EXPECT(left.passed && left.lhs == 7u);
  EXPECT(right.passed && right.rhs == 7u);
  FAILS(CHECK(ticks == 7u));
  FAILS(CHECK_EQ(ticks, 7u));
}

// These types compare with nearly anything, so their operators compete with the
// ones that split the expression.
void types_with_comparison_templates() {
  const metl::optional<int> five(5);
  const metl::optional<int> none;
  const metl::expected<int, int> value(5);
  const metl::fixed_string<8> text("ab");
  PASSES(CHECK(five));
  FAILS(CHECK(none));
  PASSES(CHECK(five == 5));
  FAILS(CHECK(five == none));
  PASSES(CHECK(none == metl::nullopt));
  PASSES(CHECK(none < five));
  FAILS(CHECK(metl::optional<int>(4) == five));
  PASSES(CHECK(value));
  PASSES(CHECK(value == 5));
  FAILS(CHECK(value != value));
  PASSES(CHECK(text == "ab"));
  FAILS(CHECK(text == "ac"));
}

void a_null_pointer_is_reported_not_read() {
  const int seven = 7;
  const int* pointer = &seven;
  const int* null = nullptr;
  CHECK_DEREF_EQ(pointer, 7);
  EXPECT(failures() == 0);
  CHECK_DEREF_EQ(pointer, 8);
  EXPECT(failures() == 1);
  CHECK_DEREF_EQ(null, 7);
  EXPECT(failures() == 1);
}

void exit_code_follows_the_failures() {
  EXPECT(metl_test::exit_code() == 0);
  metl_test::failure_count() = 2;
  EXPECT(metl_test::exit_code() == 1);
  EXPECT(failures() == 2);
}

// What is printed is read back only where the C library has temporary files.
#if defined(__unix__) || defined(__APPLE__)
enum class color : char { red = 3 };

template <typename Check>
bool prints(const char* expected, Check check) {
  std::FILE* file = std::tmpfile();
  if (file == nullptr) {
    return false;
  }
  metl_test::report_file = file;
  check();
  metl_test::report_file = nullptr;
  (void)failures();
  char text[512] = {};
  std::rewind(file);
  const std::size_t size = std::fread(text, 1, sizeof(text) - 1, file);
  std::fclose(file);
  text[size] = '\0';
  // The line starts with this file's path, which depends on the build.
  const char* message = std::strstr(text, "CHECK");
  if (message == nullptr || std::strcmp(message, expected) != 0) {
    std::printf("expected: %sprinted:  %s\n", expected, text);
    return false;
  }
  return true;
}

void both_values_are_printed() {
  const int worst = 9;
  const int bound = 5;
  const char four[4] = {'a', 'b', 'c', 'd'};
  const char end = '\0';
  const char* null = nullptr;
  const metl::fixed_string<8> text("ab");
  EXPECT(prints("CHECK failed: worst <= bound (left = 9, right = 5)\n", [&] { CHECK(worst <= bound); }));
  EXPECT(prints("CHECK failed: worst != 9 (left = 9, right = 9)\n", [&] { CHECK(worst != 9); }));
  EXPECT(prints("CHECK failed: worst == bound (left = 9, right = 5)\n", [&] { CHECK_EQ(worst, bound); }));
  EXPECT(prints("CHECK failed: color::red == color(4) (left = 3, right = 4)\n",
                [&] { CHECK(color::red == color(4)); }));
  EXPECT(prints("CHECK failed: text == \"cd\" (left = <unprintable>, right = \"cd\")\n",
                [&] { CHECK(text == "cd"); }));
  // A buffer without a terminator is not read past its end.
  EXPECT(prints("CHECK (left = 1, right = \"abcd\")\n", [&] {
    std::fprintf(metl_test::report_to(), "CHECK");
    metl_test::print_sides(1, four);
  }));
  EXPECT(prints("CHECK failed: worst == 9 && bound == 9\n", [&] { CHECK(worst == 9 && bound == 9); }));
  EXPECT(
      prints("CHECK failed: four[0] == end (left = 'a', right = '\\x00')\n", [&] { CHECK(four[0] == end); }));
  EXPECT(prints("CHECK failed: false\n", [] { CHECK(false); }));
  // A char* prints as an address, never as its text: this one is null. The
  // address differs per library, so nothing is compared; UBSan and ASan watch.
  CHECK(null != nullptr);
  EXPECT(failures() == 1);
}
#endif

}  // namespace

int main() {
  std::printf("metl_check_test: the failed checks printed here are expected\n");
  each_comparison_passes_and_fails();
  check_eq_takes_any_type();
  other_expressions_pass_and_fail();
  a_guard_still_guards();
  each_side_is_evaluated_once();
  the_written_operator_runs();
  bits_and_shifts();
  numbers_without_an_address();
  a_volatile_is_held_by_value();
  types_with_comparison_templates();
  a_null_pointer_is_reported_not_read();
  exit_code_follows_the_failures();
#if defined(__unix__) || defined(__APPLE__)
  both_values_are_printed();
#endif
  return g_wrong_line == 0 ? 0 : 1;
}
