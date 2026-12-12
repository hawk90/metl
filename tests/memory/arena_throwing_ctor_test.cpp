// Regression test for the arena_allocator::try_emplace exception-safety fix:
// the destructor record must be registered only AFTER the object is
// constructed. The old code committed the record first, so a throwing
// constructor left a record pointing at unconstructed storage and a later
// rewind/reset ran ~T() on raw memory (UB). Only reachable when exceptions are
// enabled; under METL_NO_EXCEPTIONS only the happy path runs.
#include "metl_check.hpp"

#include <cstddef>

#include <metl/arena_allocator.hpp>
#include <metl/config.hpp>

namespace {

struct Boom {
  inline static int ctors = 0;
  inline static int dtors = 0;
  static void reset_counts() { ctors = dtors = 0; }

  int value;
  explicit Boom(bool should_throw, int v = 0) : value(v) {
#if !METL_NO_EXCEPTIONS
    if (should_throw) {
      throw 1;
    }
#else
    (void)should_throw;  // the throwing half below is compiled out
#endif
    ++ctors;
  }
  ~Boom() { ++dtors; }
};

}  // namespace

int main() {
  // Happy path: a successful emplace registers a destructor that reset() runs.
  {
    Boom::reset_counts();
    metl::arena_allocator<256> arena;
    Boom* p = arena.try_emplace<Boom>(false, 5);
    CHECK(p != nullptr);
    CHECK_EQ(Boom::ctors, 1);
    arena.reset();
    CHECK_EQ(Boom::dtors, 1);  // destructor ran exactly once
  }

#if !METL_NO_EXCEPTIONS
  // Throwing constructor: no object is constructed, and reset() must NOT run a
  // destructor over the never-constructed storage.
  {
    Boom::reset_counts();
    metl::arena_allocator<256> arena;
    bool threw = false;
    try {
      (void)arena.try_emplace<Boom>(true);
    } catch (...) {
      threw = true;
    }
    CHECK(threw);
    CHECK_EQ(Boom::ctors, 0);
    // The failed object's bytes and record stay used until a rewind or reset,
    // as the header says (#770).
    const std::size_t used_after_throw = arena.used();
    CHECK(used_after_throw >= sizeof(Boom));
    const auto after_throw = arena.mark();

    // The arena is still usable after the failed allocation.
    Boom* ok = arena.try_emplace<Boom>(false, 9);
    CHECK(ok != nullptr);
    CHECK_EQ(Boom::ctors, 1);

    // A rewind to just after the failed allocation keeps it, and destroys the
    // successful object once.
    arena.rewind(after_throw);
    CHECK_EQ(arena.used(), used_after_throw);
    CHECK_EQ(Boom::dtors, 1);

    // reset() releases the failed allocation too, and runs no destructor over
    // the storage that was never constructed.
    arena.reset();
    CHECK_EQ(arena.used(), std::size_t{0});
    CHECK_EQ(Boom::dtors, 1);
  }
#endif

  return metl_test::exit_code();
}
