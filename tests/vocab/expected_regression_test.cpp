// Regression tests for metl::expected exception safety:
//   (1) cross-state assignment (error -> value) must not leave a destroyed
//       member paired with a stale discriminant if the T constructor throws;
//       it must roll back to the original (error) state.
//   (2) cross-state swap (value <-> error) must roll back on a throwing move.
//   (4) emplace from the error state must restore the error when building
//       or moving the new value throws.
//   (5) the same rollbacks with the throw in the other member: the error's
//       move, for value -> error and for swap, and the final move of a
//       same-state emplace.
//   (6) a switch that cannot be undone -- the rollback's move throws too, or
//       a non-movable member's constructor throws after the old one is gone
//       -- stops at METL_HARDEN instead of throwing on with a destroyed
//       member.

#include "assert_trip.hpp"
#include "metl_check.hpp"

#include <metl/expected.hpp>

// Every case here throws; without exceptions there is nothing to run.
#if !METL_NO_EXCEPTIONS

namespace {

// A value type that is neither nothrow-constructible-from-int nor
// nothrow-move-constructible, and can be armed to throw during construction.
struct val {
  static int live;
  static bool arm;
  int x = 0;

  explicit val(int v) : x(v) {
    if (arm) {
      arm = false;
      throw 7;
    }
    ++live;
  }
  val(const val& o) : x(o.x) {
    if (arm) {
      arm = false;
      throw 7;
    }
    ++live;
  }
  val(val&& o) noexcept(false) : x(o.x) {
    if (arm) {
      arm = false;
      throw 7;
    }
    ++live;
  }
  val& operator=(const val&) = default;
  val& operator=(val&&) = default;
  ~val() { --live; }
};

int val::live = 0;
bool val::arm = false;

// A counted error, so a restore that never happened shows as a missing E.
struct err {
  static int live;
  int x;

  explicit err(int v) noexcept : x(v) { ++live; }
  err(const err& o) noexcept : x(o.x) { ++live; }
  err(err&& o) noexcept : x(o.x) { ++live; }
  err& operator=(const err&) = default;
  err& operator=(err&&) = default;
  ~err() { --live; }
};

int err::live = 0;

// Constructs without throwing; its MOVE can be armed to throw. emplace from the
// error state builds the new value aside first and only then moves it into
// place, so this is the type that makes that final move -- and the restore of
// the old error behind it -- run.
struct move_bomb {
  static bool arm;
  int x;

  explicit move_bomb(int v) noexcept : x(v) {}
  move_bomb(const move_bomb&) = delete;
  move_bomb(move_bomb&& o) noexcept(false) : x(o.x) {
    if (arm) {
      arm = false;
      throw 7;
    }
  }
  move_bomb& operator=(const move_bomb&) = delete;
  move_bomb& operator=(move_bomb&&) = default;
  ~move_bomb() = default;
};

bool move_bomb::arm = false;

// Cannot be moved, so it cannot be built aside: emplace from the error state
// backs the error up, destroys it, and constructs in place -- and on a throw
// has to put the error back.
struct pinned_bomb {
  static bool arm;
  int x;

  explicit pinned_bomb(int v) noexcept(false) : x(v) {
    if (arm) {
      arm = false;
      throw 7;
    }
  }
  pinned_bomb(const pinned_bomb&) = delete;
  pinned_bomb(pinned_bomb&&) = delete;
  pinned_bomb& operator=(const pinned_bomb&) = delete;
  pinned_bomb& operator=(pinned_bomb&&) = delete;
  ~pinned_bomb() = default;
};

bool pinned_bomb::arm = false;

// Its move throws on the `fuse`-th move from now (0 = never). A same-state
// emplace moves the old value into a backup first and the new one into place
// second, so only a fuse of 2 reaches the throw that needs the backup.
struct fused_move {
  static int fuse;
  int x;

  explicit fused_move(int v) noexcept : x(v) {}
  fused_move(const fused_move&) = delete;
  fused_move(fused_move&& o) noexcept(false) : x(o.x) {
    if (fuse != 0 && --fuse == 0) {
      throw 7;
    }
  }
  fused_move& operator=(const fused_move&) = delete;
  fused_move& operator=(fused_move&&) = default;
  ~fused_move() = default;
};

int fused_move::fuse = 0;
// Its move throws once `moves_left` moves have run, and on every move after
// that, so the rollback's move throws too (-1 = never). Trivially
// destructible: a trip longjmps over frames that hold one.
struct spent_move {
  static int moves_left;
  int x;
  explicit spent_move(int v) noexcept : x(v) {}
  spent_move(const spent_move&) = delete;
  spent_move(spent_move&& o) noexcept(false) : x(o.x) {
    if (moves_left == 0) {
      throw 7;
    }
    if (moves_left > 0) {
      --moves_left;
    }
  }
  spent_move& operator=(const spent_move&) = delete;
  spent_move& operator=(spent_move&&) = default;
  ~spent_move() = default;
};
int spent_move::moves_left = -1;
// Cannot be moved; its constructor can be armed to throw.
struct pinned_throw {
  static bool arm;
  int x;
  explicit pinned_throw(int v) noexcept(false) : x(v) {
    if (arm) {
      arm = false;
      throw 7;
    }
  }
  pinned_throw(const pinned_throw&) = delete;
  pinned_throw(pinned_throw&&) = delete;
  pinned_throw& operator=(const pinned_throw&) = delete;
  pinned_throw& operator=(pinned_throw&&) = delete;
  ~pinned_throw() = default;
};
bool pinned_throw::arm = false;

// Runs `f`, which throws, and reports whether METL_HARDEN stopped it first.
// Without the stop the exception is caught here and the trip is missing.
template <typename F>
bool stops(F f) {
  return metl_test::trips([&] {
    try {
      f();
    } catch (int) {
    }
  });
}

// (6). Each expected is left mid-switch by its trip, so each lives in static
// storage and is never touched again.
void undo_that_fails_stops() {
  using both = metl::expected<spent_move, spent_move>;
  // error -> value by assignment: the new value is moved in aside (1), the
  // error set aside (2); the value's move into place throws, and so does the
  // error's move back.
  static both assigned(metl::unexpect, 1);
  spent_move::moves_left = 2;
  CHECK(stops([] { assigned = spent_move(2); }));
  // value -> error by emplace_error: the value is set aside (1); the error's
  // move into place throws, and so does the value's move back.
  static both emplaced(metl::in_place, 1);
  spent_move::moves_left = 1;
  CHECK(stops([] { emplaced.emplace_error(2); }));
  // Same-state emplace, with a nothrow error: the old value is set aside (1);
  // the new one's move into place throws, and so does the move back.
  static metl::expected<spent_move, int> same(metl::in_place, 1);
  spent_move::moves_left = 1;
  CHECK(stops([] { same.emplace(2); }));
  spent_move::moves_left = -1;
  // Same-state emplace of a non-movable value: the old one is destroyed
  // first, and the new one's constructor throws.
  static metl::expected<pinned_throw, int> pinned(metl::in_place, 1);
  pinned_throw::arm = true;
  CHECK(stops([] { pinned.emplace(2); }));
  pinned_throw::arm = false;
}

}  // namespace

int main() {
  // ---- Happy-path cross-state assignment still works ----
  {
    val::live = 0;
    metl::expected<val, int> e(metl::unexpect, 99);
    CHECK(!e.has_value());
    metl::expected<val, int> src(metl::in_place, 5);
    e = src;  // error -> value
    CHECK(e.has_value());
    CHECK_EQ(e->x, 5);
  }
  CHECK_EQ(val::live, 0);

  // ---- (1) throwing cross-state assignment rolls back to error state ----
  {
    val::live = 0;
    metl::expected<val, int> dst(metl::unexpect, 99);  // error state
    metl::expected<val, int> src(metl::in_place, 5);   // value state
    CHECK_EQ(val::live, 1);

    val::arm = true;  // the copy into dst throws mid-construct
    bool threw = false;
    try {
      dst = src;
    } catch (int) {
      threw = true;
    }
    CHECK(threw);
    CHECK(!dst.has_value());  // rolled back to error state
    CHECK_EQ(dst.error(), 99);
    CHECK_EQ(val::live, 1);  // only src's value alive; nothing double-destroyed
  }
  CHECK_EQ(val::live, 0);

  // ---- (2) throwing cross-state swap rolls back ----
  {
    val::live = 0;
    metl::expected<val, int> a(metl::in_place, 1);  // value
    metl::expected<val, int> b(metl::unexpect, 2);  // error
    CHECK_EQ(val::live, 1);

    val::arm = true;  // the move-construct of a's value into b throws
    bool threw = false;
    try {
      a.swap(b);
    } catch (int) {
      threw = true;
    }
    CHECK(threw);
    // Rolled back: a still has its value, b still has its error.
    CHECK(a.has_value());
    CHECK_EQ(a->x, 1);
    CHECK(!b.has_value());
    CHECK_EQ(b.error(), 2);
    CHECK_EQ(val::live, 1);
  }
  CHECK_EQ(val::live, 0);

  // ---- Happy-path cross-state swap ----
  {
    val::live = 0;
    metl::expected<val, int> a(metl::in_place, 1);  // value
    metl::expected<val, int> b(metl::unexpect, 2);  // error
    a.swap(b);
    CHECK(!a.has_value());
    CHECK_EQ(a.error(), 2);
    CHECK(b.has_value());
    CHECK_EQ(b->x, 1);
  }
  CHECK_EQ(val::live, 0);

  // ---- (3) a throwing emplace / emplace_error must not double-destroy ----
  // These used to destroy the active member, then throw
  // from the constructor with has_value_ unchanged, so ~expected destroyed it
  // again: `live` went negative.
  {
    val::live = 0;
    {
      metl::expected<val, int> e(metl::in_place, 1);
      val::arm = true;
      bool threw = false;
      try {
        e.emplace(2);
      } catch (int) {
        threw = true;
      }
      CHECK(threw);
      CHECK(e.has_value());
      CHECK_EQ(e->x, 1);
    }
    CHECK_EQ(val::live, 0);

    {
      metl::expected<int, val> e(metl::unexpect, 1);
      val::arm = true;
      bool threw = false;
      try {
        e.emplace_error(2);
      } catch (int) {
        threw = true;
      }
      CHECK(threw);
      CHECK(!e.has_value());
      CHECK_EQ(e.error().x, 1);
    }
    CHECK_EQ(val::live, 0);

    {
      metl::expected<void, val> e(metl::unexpect, 1);
      val::arm = true;
      bool threw = false;
      try {
        e.emplace_error(2);
      } catch (int) {
        threw = true;
      }
      CHECK(threw);
      CHECK(!e.has_value());
      CHECK_EQ(e.error().x, 1);
    }
    CHECK_EQ(val::live, 0);

    // The non-throwing path still replaces.
    {
      metl::expected<val, int> e(metl::in_place, 1);
      e.emplace(3);
      CHECK_EQ(e->x, 3);
      e.emplace_error(4);
      CHECK(!e.has_value());
      e.emplace(5);
      CHECK_EQ(e->x, 5);
    }
    CHECK_EQ(val::live, 0);
  }

  // A non-movable value whose constructor may throw still emplaces (the
  // rollback path cannot set it aside, so it constructs in place as before).
  {
    struct pinned {
      int x;
      explicit pinned(int v) noexcept(false) : x(v) {}
      pinned(const pinned&) = delete;
      pinned(pinned&&) = delete;
      pinned& operator=(const pinned&) = delete;
      pinned& operator=(pinned&&) = delete;
      ~pinned() = default;
    };
    metl::expected<pinned, int> e(metl::in_place, 1);
    e.emplace(2);
    e.emplace(3);
    CHECK_EQ(e->x, 3);
  }

  // ---- (4) emplace from the error state puts the error back on a throw ----
  // Both paths destroy the old error before the step that can throw, holding a
  // backup; the catch handler is the only thing that makes the state whole.
  {
    err::live = 0;
    {
      metl::expected<move_bomb, err> e(metl::unexpect, 3);
      move_bomb::arm = true;  // building the value succeeds; moving it in throws
      bool threw = false;
      try {
        e.emplace(5);
      } catch (int) {
        threw = true;
      }
      CHECK(threw);
      CHECK(!e.has_value());
      CHECK_EQ(err::live, 1);
      CHECK_EQ(e.error().x, 3);

      e.emplace(6);  // unarmed: the same path completes
      CHECK(e.has_value());
      CHECK_EQ(e->x, 6);
      CHECK_EQ(err::live, 0);
    }
    CHECK_EQ(err::live, 0);

    {
      metl::expected<pinned_bomb, err> e(metl::unexpect, 4);
      pinned_bomb::arm = true;  // the in-place construction throws
      bool threw = false;
      try {
        e.emplace(5);
      } catch (int) {
        threw = true;
      }
      CHECK(threw);
      CHECK(!e.has_value());
      CHECK_EQ(err::live, 1);
      CHECK_EQ(e.error().x, 4);

      e.emplace(6);
      CHECK(e.has_value());
      CHECK_EQ(e->x, 6);
      CHECK_EQ(err::live, 0);
    }
    CHECK_EQ(err::live, 0);
  }

  // ---- (5) the throw in the error's move, or in the last move of emplace ----
  {
    val::live = 0;
    {
      // value -> error: the new error is built aside, then moved in after the
      // value is gone; that move throws and the value must come back.
      metl::expected<val, move_bomb> e(metl::in_place, 3);
      move_bomb::arm = true;
      bool threw = false;
      try {
        e.emplace_error(5);
      } catch (int) {
        threw = true;
      }
      CHECK(threw);
      CHECK(e.has_value());
      CHECK_EQ(e->x, 3);
      CHECK_EQ(val::live, 1);

      e.emplace_error(6);  // unarmed: the same path completes
      CHECK(!e.has_value());
      CHECK_EQ(e.error().x, 6);
      CHECK_EQ(val::live, 0);
    }
    CHECK_EQ(val::live, 0);
  }
  {
    err::live = 0;
    {
      // Cross-state swap where E's move is the one that can throw: the value
      // is set aside, and the error's move into its place throws.
      metl::expected<err, move_bomb> a(metl::in_place, 1);  // value
      metl::expected<err, move_bomb> b(metl::unexpect, 2);  // error
      move_bomb::arm = true;
      bool threw = false;
      try {
        a.swap(b);
      } catch (int) {
        threw = true;
      }
      CHECK(threw);
      CHECK(a.has_value());
      CHECK_EQ(a->x, 1);
      CHECK(!b.has_value());
      CHECK_EQ(b.error().x, 2);
      CHECK_EQ(err::live, 1);

      a.swap(b);  // unarmed: the same path completes
      CHECK(!a.has_value());
      CHECK_EQ(a.error().x, 2);
      CHECK(b.has_value());
      CHECK_EQ(b->x, 1);
      CHECK_EQ(err::live, 1);
    }
    CHECK_EQ(err::live, 0);
  }
  {
    // Same-state emplace: the final move into the slot throws after the old
    // value was destroyed; the backup must be moved back.
    metl::expected<fused_move, int> e(metl::in_place, 1);
    fused_move::fuse = 2;
    bool threw = false;
    try {
      e.emplace(2);
    } catch (int) {
      threw = true;
    }
    CHECK(threw);
    CHECK(e.has_value());
    CHECK_EQ(e->x, 1);

    e.emplace(3);  // unarmed: the same path completes
    CHECK(e.has_value());
    CHECK_EQ(e->x, 3);
  }

  undo_that_fails_stops();

  return metl_test::exit_code();
}

#else

int main() {
  return metl_test::skip("expected_regression_test", "built without exceptions");
}

#endif  // !METL_NO_EXCEPTIONS
