// The destructor of a container is trivial exactly when its elements' is (#271),
// and otherwise destroys each element once, also after a constructor that threw.
#include "metl_check.hpp"

#include "metl/flat_map.hpp"
#include "metl/flat_set.hpp"
#include "metl/static_unordered_map.hpp"
#include "metl/static_unordered_set.hpp"

#include <cstddef>
#include <functional>
#include <new>
#include <type_traits>

namespace {

int live = 0;
int copies_left = -1;  // the copy that brings this to 0 throws; negative: none does

struct counted {
  int id;

  explicit counted(int i) noexcept : id(i) { ++live; }
  counted(const counted& other) : id(other.id) {
#if !METL_NO_EXCEPTIONS
    if (copies_left > 0 && --copies_left == 0) {
      throw 1;
    }
#endif
    ++live;
  }
  counted& operator=(const counted&) = default;
  ~counted() { --live; }

  friend bool operator<(const counted& a, const counted& b) noexcept { return a.id < b.id; }
  friend bool operator==(const counted& a, const counted& b) noexcept { return a.id == b.id; }
};

struct counted_hash {
  std::size_t operator()(const counted& c) const noexcept { return static_cast<std::size_t>(c.id); }
};

struct untidy_less : std::less<int> {
  ~untidy_less() {}  // NOLINT(modernize-use-equals-default): not trivial on purpose
};

template <typename C>
constexpr bool trivial = std::is_trivially_destructible_v<C>;

static_assert(trivial<metl::flat_map<int, int, 4>> && trivial<metl::flat_map<int, int, 0>>);
static_assert(trivial<metl::flat_set<int, 4>> && trivial<metl::flat_set<int, 0>>);
static_assert(trivial<metl::static_unordered_map<int, int, 4>> &&
              trivial<metl::static_unordered_map<int, int, 0>>);
static_assert(trivial<metl::static_unordered_set<int, 4>> && trivial<metl::static_unordered_set<int, 0>>);

// Either half of a map's element is enough, and so is a function object.
static_assert(!trivial<metl::flat_map<counted, int, 4>> && !trivial<metl::flat_map<int, counted, 4>>);
static_assert(!trivial<metl::flat_set<counted, 4>>);
static_assert(!trivial<metl::static_unordered_map<counted, int, 4, counted_hash>> &&
              !trivial<metl::static_unordered_map<int, counted, 4>>);
static_assert(!trivial<metl::static_unordered_set<counted, 4, counted_hash>>);
static_assert(!trivial<metl::flat_set<int, 4, untidy_less>>);

// A trivial destructor must not make the container trivially copyable: that
// would change how it is passed to a function.
static_assert(!std::is_trivially_copyable_v<metl::flat_map<int, int, 4>> &&
              !std::is_trivially_copy_constructible_v<metl::flat_set<int, 4>> &&
              !std::is_trivially_copyable_v<metl::static_unordered_map<int, int, 4>> &&
              !std::is_trivially_move_constructible_v<metl::static_unordered_set<int, 4>>);

template <typename C, typename Insert>
void check(Insert insert) {
  CHECK(live == 0);
  {
    C full;
    for (int i = 0; i < 4; ++i) {
      insert(full, i);
    }
    CHECK(live == 4);
    {
      const C copy(full);
      CHECK(live == 8);
    }
    CHECK(live == 4);
    {
      const C empty;
      CHECK(empty.empty() && live == 4);
    }
#if !METL_NO_EXCEPTIONS
    for (int nth = 1; nth <= 4; ++nth) {
      copies_left = nth;
      bool threw = false;
      try {
        const C partial(full);
      } catch (int) {
        threw = true;
      }
      copies_left = -1;
      CHECK(threw);
      CHECK(live == 4);
    }
#endif
  }
  CHECK(live == 0);
}

}  // namespace

int main() {
  check<metl::flat_map<int, counted, 4>>([](auto& c, int i) { (void)c.try_emplace(i, counted(i)); });
  check<metl::flat_set<counted, 4>>([](auto& c, int i) { (void)c.try_emplace(counted(i)); });
  check<metl::static_unordered_map<int, counted, 4>>(
      [](auto& c, int i) { (void)c.try_emplace(i, counted(i)); });
  check<metl::static_unordered_set<counted, 4, counted_hash>>(
      [](auto& c, int i) { (void)c.try_emplace(counted(i)); });
  return metl_test::exit_code();
}
