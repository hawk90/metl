#include "metl_check.hpp"

#include <cstddef>
#include <cstdint>

#include <metl/handle_pool.hpp>

namespace {

struct tracker {
  static int constructions;
  static int destructions;

  tracker() : value(0) { ++constructions; }
  explicit tracker(int input) : value(input) { ++constructions; }
  ~tracker() { ++destructions; }

  int value;
};

int tracker::constructions = 0;
int tracker::destructions = 0;

// Records the value it held when its destructor ran, so a test can tell
// whether the pool touched the object's bytes before destroying it.
struct last_words {
  static std::uint32_t heard;

  explicit last_words(std::uint32_t input) : value(input) {}
  ~last_words() { heard = value; }

  std::uint32_t value;
};

std::uint32_t last_words::heard = 0;

void reset_tracker() {
  tracker::constructions = 0;
  tracker::destructions = 0;
}

}  // namespace

int main() {
  // --- Basic lifecycle -------------------------------------------------------
  {
    reset_tracker();
    metl::handle_pool<tracker, 2> pool;
    CHECK(pool.empty());
    CHECK_EQ(pool.capacity(), std::size_t{2});
    CHECK_EQ(pool.available(), std::size_t{2});

    const auto first = pool.try_emplace(10);
    const auto second = pool.try_emplace(20);
    CHECK(first.valid());
    CHECK(second.valid());
    CHECK(first != second);
    CHECK_EQ(pool.size(), std::size_t{2});
    CHECK(pool.full());
    CHECK_EQ(tracker::constructions, 2);

    const tracker* first_slot = pool.get(first);
    if (CHECK(first_slot != nullptr)) {
      CHECK_EQ(first_slot->value, 10);
    }
    const tracker* second_slot = pool.get(second);
    if (CHECK(second_slot != nullptr)) {
      CHECK_EQ(second_slot->value, 20);
    }
    CHECK(pool.contains(first));

    // A full pool hands back a null handle rather than allocating.
    const auto overflow = pool.try_emplace(30);
    CHECK(!overflow.valid());
    CHECK_EQ(pool.get(overflow), static_cast<tracker*>(nullptr));
    CHECK_EQ(tracker::constructions, 2);

    CHECK(pool.destroy(first));
    CHECK_EQ(tracker::destructions, 1);
    CHECK_EQ(pool.size(), std::size_t{1});
  }

  // --- Use-after-free is detected, not undefined -----------------------------
  {
    reset_tracker();
    metl::handle_pool<tracker, 2> pool;

    const auto handle = pool.try_emplace(1);
    CHECK(pool.get(handle) != nullptr);

    CHECK(pool.destroy(handle));
    // The handle itself is still a well-formed non-null value; what changed is
    // that it no longer matches its slot.
    CHECK(handle.valid());
    CHECK_EQ(pool.get(handle), static_cast<tracker*>(nullptr));
    CHECK(!pool.contains(handle));

    // Double destroy is reported, not undefined.
    CHECK(!pool.destroy(handle));
    CHECK_EQ(tracker::destructions, 1);
  }

  // --- The ABA case: a recycled slot does not resurrect an old handle --------
  {
    reset_tracker();
    metl::handle_pool<tracker, 1> pool;

    const auto old_handle = pool.try_emplace(1);
    const auto old_index = old_handle.index();
    CHECK(pool.destroy(old_handle));

    // Capacity 1, so this necessarily reuses the same slot -- the exact
    // situation where a raw pointer or an index alone would silently alias.
    const auto new_handle = pool.try_emplace(2);
    CHECK_EQ(new_handle.index(), old_index);
    CHECK(new_handle != old_handle);
    CHECK(new_handle.generation() != old_handle.generation());

    CHECK_EQ(pool.get(old_handle), static_cast<tracker*>(nullptr));
    const tracker* reused = pool.get(new_handle);
    if (CHECK(reused != nullptr)) {
      CHECK_EQ(reused->value, 2);
    }
  }

  // --- clear() destroys everything and stales every handle -------------------
  {
    reset_tracker();
    metl::handle_pool<tracker, 4> pool;

    const auto a = pool.try_emplace(1);
    const auto b = pool.try_emplace(2);
    const auto c = pool.try_emplace(3);
    CHECK_EQ(pool.size(), std::size_t{3});

    pool.clear();
    CHECK(pool.empty());
    CHECK_EQ(pool.available(), std::size_t{4});
    CHECK_EQ(tracker::destructions, 3);
    CHECK_EQ(pool.get(a), static_cast<tracker*>(nullptr));
    CHECK_EQ(pool.get(b), static_cast<tracker*>(nullptr));
    CHECK_EQ(pool.get(c), static_cast<tracker*>(nullptr));

    // The pool is fully usable afterwards.
    const auto d = pool.try_emplace(4);
    CHECK(pool.get(d) != nullptr);
  }

  // --- Destructor destroys live objects --------------------------------------
  {
    reset_tracker();
    {
      metl::handle_pool<tracker, 4> pool;
      (void)pool.try_emplace(1);
      (void)pool.try_emplace(2);
    }
    CHECK_EQ(tracker::destructions, 2);
  }

  // --- Slots are independent -------------------------------------------------
  {
    metl::handle_pool<int, 4> pool;
    metl::handle_pool<int, 4>::handle_type handles[4];
    for (int i = 0; i < 4; ++i) {
      handles[i] = pool.try_emplace(i * 100);
    }
    // Free the middle two, then refill: the survivors must be untouched.
    CHECK(pool.destroy(handles[1]));
    CHECK(pool.destroy(handles[2]));
    const auto refilled_a = pool.try_emplace(555);
    const auto refilled_b = pool.try_emplace(666);
    CHECK_DEREF_EQ(pool.get(handles[0]), 0);
    CHECK_DEREF_EQ(pool.get(handles[3]), 300);
    CHECK_DEREF_EQ(pool.get(refilled_a), 555);
    CHECK_DEREF_EQ(pool.get(refilled_b), 666);
    CHECK(pool.full());
  }

  // --- Zero capacity is a valid degenerate pool ------------------------------
  // Every other fixed-capacity METL container accepts Capacity == 0, so this one
  // does too rather than rejecting it at compile time.
  {
    metl::handle_pool<int, 0> pool;
    CHECK(pool.empty());
    CHECK(pool.full());
    CHECK_EQ(pool.capacity(), std::size_t{0});
    CHECK_EQ(pool.available(), std::size_t{0});

    const auto handle = pool.try_emplace(1);
    CHECK(!handle.valid());
    CHECK_EQ(pool.get(handle), static_cast<int*>(nullptr));
    CHECK(!pool.contains(handle));
    CHECK(!pool.destroy(handle));
    pool.clear();
  }

  // --- The const get() rejects what the non-const one rejects -----------------
  {
    metl::handle_pool<int, 2> pool;
    const auto& view = pool;
    const auto live = pool.try_emplace(7);
    const auto stale = pool.try_emplace(8);
    CHECK(pool.destroy(stale));
    CHECK_DEREF_EQ(view.get(live), 7);
    CHECK_EQ(view.get(stale), static_cast<const int*>(nullptr));
    CHECK_EQ(view.get(metl::handle_pool<int, 2>::handle_type{}), static_cast<const int*>(nullptr));
  }

  // --- A forged handle to a never-used slot does not resolve -------------------
  // Every slot starts at generation 1, so `{unused index, 1}` names the handle
  // the slot will issue next; only the slot being free rejects it. The even
  // neighbours are what a free slot stores, and must not resolve either.
  {
    metl::handle_pool<int, 4> pool;
    const auto& view = pool;
    const auto issued = pool.try_emplace(1);
    CHECK_EQ(issued.index(), 0u);
    CHECK_EQ(pool.generation_of(2), 1u);
    using gen = metl::handle_pool<int, 4>::generation_type;
    for (const gen g : {gen{1}, gen{2}, static_cast<gen>(0xFFFFu)}) {
      const metl::handle_pool<int, 4>::handle_type forged{2, g};
      CHECK(!pool.contains(forged));
      CHECK_EQ(pool.get(forged), static_cast<int*>(nullptr));
      CHECK_EQ(view.get(forged), static_cast<const int*>(nullptr));
      CHECK(!pool.destroy(forged));
    }
    CHECK_EQ(pool.size(), std::size_t{1});
    // Out of range at a matching generation is rejected too.
    const metl::handle_pool<int, 4>::handle_type out_of_range{4, 1};
    CHECK(!pool.contains(out_of_range));
  }

  // --- A forged handle to a freed slot does not resolve ----------------------
  // After one use the slot is past its start generation, so this reaches what
  // the never-used case above cannot: neither the generation its next handle
  // will carry nor the one just before it may resolve.
  {
    metl::handle_pool<int, 4> pool;
    const auto handle = pool.try_emplace(1);
    CHECK(pool.destroy(handle));
    const auto next = pool.generation_of(handle.index());
    CHECK(next != handle.generation());
    using gen = metl::handle_pool<int, 4>::generation_type;
    for (const gen g : {next, static_cast<gen>(next - 1u)}) {
      const metl::handle_pool<int, 4>::handle_type forged{handle.index(), g};
      CHECK(forged.valid());
      CHECK(!pool.contains(forged));
      CHECK_EQ(pool.get(forged), static_cast<int*>(nullptr));
      CHECK(!pool.destroy(forged));
    }
    CHECK_EQ(pool.size(), std::size_t{0});
    // The generation reported for the free slot is the one it issues next.
    // The three slots never used are ahead of it in the free list (#642).
    for (int i = 0; i < 3; ++i) {
      CHECK(pool.try_emplace(i).index() != handle.index());
    }
    const auto reused = pool.try_emplace(2);
    CHECK_EQ(reused.index(), handle.index());
    CHECK_EQ(reused.generation(), next);
  }

  // --- An object is intact when its destructor runs ---------------------------
  // The pool must not reuse a slot's bytes until ~T() has finished with them.
  {
    metl::handle_pool<last_words, 4> pool;
    const auto first = pool.try_emplace(0xA5A5A5A5u);
    const auto second = pool.try_emplace(0x5A5A5A5Au);
    CHECK(pool.destroy(first));
    CHECK_EQ(last_words::heard, 0xA5A5A5A5u);
    CHECK(pool.destroy(second));
    CHECK_EQ(last_words::heard, 0x5A5A5A5Au);
  }

  // --- Generation wraparound skips 0 -----------------------------------------
  // With an 8-bit counter the whole cycle is short enough to walk exhaustively.
  // Generation 0 is the null marker, so a slot must never land on it -- if it
  // did, every stale handle to that slot would compare equal to a null handle.
  {
    metl::handle_pool<int, 1, std::uint8_t> pool;
    for (int cycle = 0; cycle < 600; ++cycle) {
      const auto handle = pool.try_emplace(cycle);
      CHECK(handle.valid());
      CHECK(handle.generation() != 0);
      CHECK_DEREF_EQ(pool.get(handle), cycle);
      CHECK(pool.destroy(handle));
    }
    CHECK(pool.generation_of(0) != 0);
  }

  // --- Reuse is spread over the slots (#642) ---------------------------------
  // Freed slots are reused oldest first. Steady churn of one object therefore
  // walks every slot in turn: no slot's generation runs ahead of the others,
  // so a stale handle aliases only after the whole pool has wrapped, not one
  // slot. LIFO reuse put the whole churn on one slot.
  {
    constexpr std::size_t slots = 8;
    metl::handle_pool<int, slots> pool;
    for (std::size_t cycle = 0; cycle < slots * 5; ++cycle) {
      const auto handle = pool.try_emplace(static_cast<int>(cycle));
      CHECK_EQ(static_cast<std::size_t>(handle.index()), cycle % slots);
      CHECK(pool.destroy(handle));
    }
    for (std::size_t i = 0; i < slots; ++i) {
      // 5 uses each: generation 1 + 2 * 5 for the next handle.
      CHECK_EQ(pool.generation_of(static_cast<metl::handle_pool<int, slots>::index_type>(i)), 11);
    }

    // Freed out of order, reused in the order freed, after the never-used one.
    metl::handle_pool<int, 4> mixed;
    const auto a = mixed.try_emplace(0);
    const auto b = mixed.try_emplace(1);
    const auto c = mixed.try_emplace(2);
    CHECK(mixed.destroy(c));
    CHECK(mixed.destroy(a));
    CHECK_EQ(mixed.try_emplace(3).index(), 3);  // never used
    CHECK_EQ(mixed.try_emplace(4).index(), 2);  // freed first
    CHECK_EQ(mixed.try_emplace(5).index(), 0);  // freed second
    CHECK(!mixed.try_emplace(6));               // full
    CHECK(mixed.contains(b));
  }

  // A handle whose index is at or past Capacity, forged or from a larger pool,
  // resolves to nothing, and is refused before generation_[index] is read
  // (#770). Without the range check the answer would be the same, since every
  // caller reads an index past Capacity as "not found"; what the check prevents
  // is the out-of-bounds read itself, which the sanitizer build's bounds check
  // reports.
  {
    using forged_pool = metl::handle_pool<int, 4>;
    forged_pool pool;
    const auto first = pool.try_emplace(7);
    CHECK(first.valid());
    for (const forged_pool::index_type index :
         {forged_pool::index_type{4}, forged_pool::index_type{5}, forged_pool::index_type{0xFFFF}}) {
      const forged_pool::handle_type forged(index, forged_pool::generation_type{1});
      CHECK(!pool.contains(forged));
      CHECK(pool.get(forged) == nullptr);
      CHECK(static_cast<const forged_pool&>(pool).get(forged) == nullptr);
      CHECK(!pool.destroy(forged));
    }
    CHECK_EQ(pool.size(), std::size_t{1});
    CHECK(pool.contains(first));
  }

  return metl_test::exit_code();
}
