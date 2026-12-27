#include "metl_check.hpp"

#include <array>

#include <metl/lookup_table.hpp>

namespace {

constexpr auto commands =
    metl::make_lookup_table<int, const char*, 3>(std::array<metl::lookup_entry<int, const char*>, 3>{{
        {1, "start"},
        {2, "stop"},
        {3, "reset"},
    }});

constexpr bool constexpr_checks() {
  return commands.size() == 3 && commands.contains(2) && !commands.contains(4) && commands.contains(1) &&
         commands.value_or(3, "none")[0] == 'r' && commands.value_or(9, "none")[0] == 'n';
}

static_assert(constexpr_checks(), "lookup_table constexpr checks failed");

}  // namespace

int main() {
  if (CHECK(commands.size() >= 2u)) {
    CHECK_EQ(commands.nth(0).key, 1);
    CHECK_EQ(commands.nth(1).value[1], 't');
  }
  CHECK(!commands.empty());

  const auto* found = commands.find_value(2);
  if (CHECK(found != nullptr)) {
    CHECK_EQ((*found)[0], 's');
  }

  const auto* missing = commands.find_value(7);
  CHECK(missing == nullptr);

  CHECK_EQ(commands.value_or(7, "fallback")[0], 'f');

  constexpr auto empty = metl::make_lookup_table<int, int, 0>(std::array<metl::lookup_entry<int, int>, 0>{});
  CHECK(empty.empty());
  CHECK_EQ(empty.size(), 0u);

  // The same queries at run time. Everything above is a constant expression,
  // so the compiler folds it and none of these functions ever executes; a
  // table built from run-time values makes them run.
  {
    volatile int seed = 10;
    const int base = seed;
    const metl::lookup_table<int, int, 3> runtime(std::array<metl::lookup_entry<int, int>, 3>{{
        {base, base * 2},
        {base + 1, base * 3},
        {base + 2, base * 4},
    }});
    CHECK(!runtime.empty());
    CHECK_EQ(runtime.size(), std::size_t{3});
    CHECK_EQ(runtime.nth(0).key, 10);
    CHECK_EQ(runtime.nth(2).value, 40);
    CHECK_EQ(runtime.nth(1).value, 30);
    CHECK(runtime.contains(11));
    CHECK(runtime.contains(12));
    CHECK(!runtime.contains(13));
    CHECK(!runtime.contains(9));
    CHECK_DEREF_EQ(runtime.find_value(12), 40);
    CHECK_EQ(runtime.value_or(99, -1), -1);

    const metl::lookup_table<int, int, 0> none{};
    CHECK(none.empty());
    CHECK_EQ(none.size(), std::size_t{0});
    CHECK(!none.contains(base));
  }

  // A default-constructed table holds value-initialized entries, not none.
  {
    const metl::lookup_table<int, int, 2> defaulted;
    CHECK(!defaulted.empty());
    CHECK(defaulted.contains(0));
    CHECK(!defaulted.contains(1));
    CHECK_EQ(defaulted.value_or(0, -1), 0);
  }

  // Two entries with one key: a lookup finds the first, nth reaches both.
  {
    const metl::lookup_table<int, int, 3> repeated(
        std::array<metl::lookup_entry<int, int>, 3>{{{5, 50}, {7, 70}, {7, 71}}});
    CHECK_DEREF_EQ(repeated.find_value(7), 70);
    CHECK_EQ(repeated.value_or(7, -1), 70);
    CHECK_EQ(repeated.nth(2).value, 71);
  }

  return metl_test::exit_code();
}
