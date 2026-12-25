// The destructor of a container is trivial exactly when its elements' is (#271),
// and otherwise destroys each element once, also after a constructor that threw.
#include "metl_check.hpp"

#include "metl/config.hpp"
#include "metl/fixed_deque.hpp"
#include "metl/fixed_priority_queue.hpp"
#include "metl/fixed_queue.hpp"
#include "metl/fixed_stack.hpp"
#include "metl/fixed_vector.hpp"
#include "metl/flat_map.hpp"
#include "metl/flat_set.hpp"
#include "metl/mpmc_queue.hpp"
#include "metl/ring_buffer.hpp"
#include "metl/spsc_queue.hpp"
#include "metl/static_unordered_map.hpp"
#include "metl/static_unordered_set.hpp"

#include <cstddef>
#include <functional>
#include <new>
#include <type_traits>

namespace {

int live = 0;
[[maybe_unused]] int copies_left = -1;  // the copy that brings this to 0 throws; negative: none does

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

// At DEBUG a container's in-use mark has a destructor, which notices element code
// that destroys the container running it (detail/in_use.hpp).
constexpr bool tidy = METL_HARDENING < METL_HARDENING_DEBUG;

static_assert(trivial<metl::flat_map<int, int, 4>> == tidy && trivial<metl::flat_map<int, int, 0>> == tidy);
static_assert(trivial<metl::flat_set<int, 4>> == tidy && trivial<metl::flat_set<int, 0>> == tidy);
static_assert(trivial<metl::static_unordered_map<int, int, 4>> == tidy &&
              trivial<metl::static_unordered_map<int, int, 0>> == tidy);
static_assert(trivial<metl::static_unordered_set<int, 4>> == tidy &&
              trivial<metl::static_unordered_set<int, 0>> == tidy);

// AddressSanitizer builds keep fixed_vector's: it unpoisons the buffer.
#if METL_DETAIL_FIXED_VECTOR_ASAN
constexpr bool vector_is_trivial = false;
#else
constexpr bool vector_is_trivial = tidy;
#endif
static_assert(trivial<metl::fixed_vector<int, 4>> == vector_is_trivial &&
              trivial<metl::fixed_vector<int, 0>> == vector_is_trivial &&
              trivial<metl::fixed_stack<int, 4>> == vector_is_trivial &&
              trivial<metl::fixed_priority_queue<int, 4>> == vector_is_trivial);
static_assert(trivial<metl::ring_buffer<int, 4>> == tidy && trivial<metl::ring_buffer<int, 0>> == tidy);
static_assert(trivial<metl::fixed_deque<int, 4>> == tidy && trivial<metl::fixed_queue<int, 4>> == tidy);
static_assert(trivial<metl::spsc_queue<int, 4>>);
#if !defined(__ARM_ARCH_6M__)  // which has no compare-exchange, so no mpmc_queue
static_assert(trivial<metl::mpmc_queue<int, 4>>);
#endif

static_assert(!trivial<metl::fixed_vector<counted, 4>> && !trivial<metl::fixed_stack<counted, 4>> &&
              !trivial<metl::fixed_priority_queue<counted, 4>>);
static_assert(!trivial<metl::ring_buffer<counted, 4>> && !trivial<metl::fixed_deque<counted, 4>> &&
              !trivial<metl::fixed_queue<counted, 4>>);

// Either half of a map's element is enough, and so is a function object.
static_assert(!trivial<metl::flat_map<counted, int, 4>> && !trivial<metl::flat_map<int, counted, 4>>);
static_assert(!trivial<metl::flat_set<counted, 4>>);
static_assert(!trivial<metl::static_unordered_map<counted, int, 4, counted_hash>> &&
              !trivial<metl::static_unordered_map<int, counted, 4>>);
static_assert(!trivial<metl::static_unordered_set<counted, 4, counted_hash>>);
static_assert(!trivial<metl::flat_set<int, 4, untidy_less>>);

// A trivial destructor must not make a copyable container trivially copyable:
// that would change how it is passed to a function.
static_assert(!std::is_trivially_copyable_v<metl::fixed_vector<int, 4>> &&
              !std::is_trivially_copyable_v<metl::fixed_deque<int, 4>> &&
              !std::is_trivially_copyable_v<metl::ring_buffer<int, 4>> &&
              !std::is_trivially_copyable_v<metl::flat_map<int, int, 4>> &&
              !std::is_trivially_copy_constructible_v<metl::flat_set<int, 4>> &&
              !std::is_trivially_copyable_v<metl::static_unordered_map<int, int, 4>> &&
              !std::is_trivially_move_constructible_v<metl::static_unordered_set<int, 4>>);

struct counted_move : counted {
  using counted::counted;
  counted_move(counted_move&& other) noexcept : counted(other.id) {}
  counted_move& operator=(counted_move&&) noexcept = default;
};
static_assert(!trivial<metl::spsc_queue<counted_move, 4>>);
#if !defined(__ARM_ARCH_6M__)
static_assert(!trivial<metl::mpmc_queue<counted_move, 4>>);
#endif

// The elements left in a queue when it dies, with its counters past a wrap.
template <typename Q>
void check_queue() {
  for (int left = 0; left <= 4; ++left) {
    {
      Q queue;
      counted_move out(0);
      for (int i = 0; i < 6; ++i) {
        CHECK(queue.try_push(counted_move(i)) && queue.try_pop(out));
      }
      for (int i = 0; i < left; ++i) {
        CHECK(queue.try_push(counted_move(i)));
      }
      CHECK(live == left + 1);
    }
    CHECK(live == 0);
  }
}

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
  check<metl::fixed_vector<counted, 4>>([](auto& c, int i) { c.push_back(counted(i)); });
  check<metl::fixed_stack<counted, 4>>([](auto& c, int i) { c.push(counted(i)); });
  check<metl::fixed_priority_queue<counted, 4>>([](auto& c, int i) { c.push(counted(i)); });
  check<metl::fixed_deque<counted, 4>>([](auto& c, int i) { c.push_front(counted(i)); });
  check<metl::fixed_queue<counted, 4>>([](auto& c, int i) { c.push(counted(i)); });
  check<metl::ring_buffer<counted, 4>>([](auto& c, int i) { (void)c.emplace_back(i); });
  check_queue<metl::spsc_queue<counted_move, 4>>();
#if !defined(__ARM_ARCH_6M__)
  check_queue<metl::mpmc_queue<counted_move, 4>>();
#endif
  return metl_test::exit_code();
}
