// Pools and the arena when the element's own constructor or destructor calls
// back into the same container.
//
//   * arena_allocator: a constructor that allocates from the arena used to get
//     ITS destructor registered on the inner allocation's record, so reset()
//     ran ~Outer() on the inner object and never ran ~Inner().
//   * object_pool / handle_pool: the slot was claimed only after the
//     constructor returned, so a constructor that emplaced got the same slot
//     -- two objects, one slot.
//   * object_pool / handle_pool: destroy ran ~T() while the slot still looked
//     live, so a self-unregistering destructor destroyed it a second time; and
//     a destructor that emplaced could be handed the slot still being torn down.
//   * object_pool: a pointer into the middle of a slot was accepted as the slot.
//   * all three: a constructor that reset the arena or cleared the pool freed
//     the storage of the object being built, which was then handed out again
//     while live (#745).
//   * both pools: an object a destructor emplaced during clear() or the pool's
//     own destructor, into a slot that pass had cleared, was never destroyed
//     (#746).

#include "metl_check.hpp"

#include <cstddef>
#include <cstdint>

#include <metl/arena_allocator.hpp>
#include <metl/config.hpp>
#include <metl/handle_pool.hpp>
#include <metl/object_pool.hpp>
#include <metl/versioned_handle.hpp>

namespace {

// --- arena ------------------------------------------------------------------

metl::arena_allocator<256> g_arena;
int g_inner_destroyed = 0;
int g_outer_destroyed = 0;
bool g_outer_saw_own_tag = true;

struct inner {
  int value;
  explicit inner(int v) : value(v) {}
  ~inner() { ++g_inner_destroyed; }
};

struct outer {
  inner* child;
  int tag = 7;
  outer() : child(g_arena.emplace<inner>(42)) {}
  ~outer() {
    ++g_outer_destroyed;
    g_outer_saw_own_tag = g_outer_saw_own_tag && tag == 7;
  }
};

void arena_constructor_allocates() {
  outer* o = g_arena.emplace<outer>();
  CHECK_EQ(o->child->value, 42);
  g_arena.reset();
  CHECK_EQ(g_outer_destroyed, 1);
  CHECK_EQ(g_inner_destroyed, 1);
  CHECK(g_outer_saw_own_tag);  // ~outer ran on the outer object, not the inner
}

// #312: rewind ran ~T() while the record was still armed. A destructor that
// rewound the arena destroyed the same object again (the review saw four
// destructor calls on one address before the stack ran out), and an object a
// destructor allocated was released without its destructor running.
int g_scope_destroyed = 0;
int g_log_destroyed = 0;
metl::arena_allocator<256>::mark_type g_scope_mark{};

struct scope_guard {
  ~scope_guard() {
    ++g_scope_destroyed;
    if (g_scope_destroyed < 4) {  // bounded, so the old code fails instead of recursing
      g_arena.rewind(g_scope_mark);
    }
  }
};

struct log_entry {
  ~log_entry() { ++g_log_destroyed; }
};

struct logs_on_destroy {
  ~logs_on_destroy() { (void)g_arena.try_emplace<log_entry>(); }
};

void arena_destructor_reenters() {
  g_arena.reset();
  g_scope_mark = g_arena.mark();
  CHECK(g_arena.try_emplace<scope_guard>() != nullptr);
  g_arena.reset();
  CHECK_EQ(g_scope_destroyed, 1);
  CHECK(g_arena.empty());

  CHECK(g_arena.try_emplace<logs_on_destroy>() != nullptr);
  g_arena.reset();
  CHECK_EQ(g_log_destroyed, 1);  // allocated during the reset, then destroyed by it
  CHECK(g_arena.empty());
}

// #572: a destructor that reset the arena released the storage under its own
// object, and its next allocation was handed that same storage while the
// object was still being destroyed. A nested reset now stops at the object.
struct older {
  int tag = 11;
  ~older() { tag = 0; }
};
bool g_overlapped = false;
bool g_older_alive_inside = false;
std::size_t g_used_inside = 0;

struct resets_on_destroy {
  older* below = nullptr;
  int tag = 7;
  ~resets_on_destroy() {
    g_arena.reset();
    g_used_inside = g_arena.used();
    g_older_alive_inside = below == nullptr || below->tag == 11;
    auto* fresh = static_cast<unsigned char*>(g_arena.try_allocate(sizeof(int), alignof(int)));
    const auto overlaps = [fresh](const void* object, std::size_t size) {
      const auto* start = static_cast<const unsigned char*>(object);
      return fresh != nullptr && fresh < start + size && start < fresh + sizeof(int);
    };
    g_overlapped = overlaps(this, sizeof(*this)) || (below != nullptr && overlaps(below, sizeof(*below)));
    tag = 0;
  }
};

void arena_destructor_resets_then_allocates() {
  // Alone in the arena: the old walk released this object's own storage.
  g_arena.reset();
  CHECK(g_arena.emplace<resets_on_destroy>() != nullptr);
  g_arena.reset();
  CHECK(!g_overlapped);
  CHECK(g_used_inside > 0);
  CHECK(g_arena.empty());

  // Above an older object: the old walk also destroyed and released that.
  older* o = g_arena.emplace<older>();
  resets_on_destroy* r = g_arena.emplace<resets_on_destroy>();
  r->below = o;
  g_arena.reset();
  CHECK(!g_overlapped);
  CHECK(g_used_inside > 0);     // the nested reset stopped at the object
  CHECK(g_older_alive_inside);  // and did not destroy what lies below it
  CHECK(g_arena.empty());       // the outer reset still released everything
}

// A constructor that resets the arena (#745). The walk used to release the
// record of the object being built, so the next allocation was handed its
// storage while it was live, and its destructor never ran. A reset from the
// constructor now stops at it, as one from a destructor does.
int g_builds_destroyed = 0;
bool g_build_overlapped = false;
std::size_t g_build_used_inside = 0;
bool g_build_older_alive = false;

struct resets_on_build {
  int tag = 7;
  explicit resets_on_build(older* below = nullptr, bool then_throw = false) {
    g_arena.reset();
    g_build_used_inside = g_arena.used();
    g_build_older_alive = below == nullptr || below->tag == 11;
    auto* fresh = static_cast<unsigned char*>(g_arena.try_allocate(sizeof(int), alignof(int)));
    const auto* start = reinterpret_cast<const unsigned char*>(this);
    g_build_overlapped = fresh != nullptr && fresh < start + sizeof(*this) && start < fresh + sizeof(int);
#if !METL_NO_EXCEPTIONS
    if (then_throw) {
      throw 3;
    }
#else
    (void)then_throw;
#endif
  }
  ~resets_on_build() { ++g_builds_destroyed; }
};

void arena_constructor_resets() {
  // Alone in the arena.
  g_arena.reset();
  g_builds_destroyed = 0;
  resets_on_build* r = g_arena.emplace<resets_on_build>();
  CHECK(!g_build_overlapped);
  CHECK(g_build_used_inside > 0);  // the reset stopped at the object being built
  CHECK_EQ(r->tag, 7);
  CHECK(!g_arena.empty());
  g_arena.reset();
  CHECK_EQ(g_builds_destroyed, 1);  // and its destructor still runs
  CHECK(g_arena.empty());

  // Above an older object, which the reset does not reach either.
  older* o = g_arena.emplace<older>();
  (void)g_arena.emplace<resets_on_build>(o);
  CHECK(!g_build_overlapped);
  CHECK(g_build_older_alive);
  CHECK_EQ(o->tag, 11);
  g_arena.reset();
  CHECK_EQ(g_builds_destroyed, 2);
  CHECK(g_arena.empty());

#if !METL_NO_EXCEPTIONS
  // A constructor that resets and then throws: its record goes back to a
  // plain allocation, which the next reset releases.
  bool threw = false;
  try {
    (void)g_arena.try_emplace<resets_on_build>(nullptr, true);
  } catch (int) {
    threw = true;
  }
  CHECK(threw);
  CHECK_EQ(g_builds_destroyed, 2);  // never built, never destroyed
  CHECK(!g_arena.empty());
  g_arena.reset();
  CHECK(g_arena.empty());
#endif
}

// --- object_pool ------------------------------------------------------------

struct node;
// Each pool is a function-local static, so the elements reach it without a
// global holding the address of a stack object.
metl::object_pool<node, 4>& node_pool();
int g_node_destroyed = 0;

struct node {
  node* child = nullptr;
  int depth;
  explicit node(int d) : depth(d) {
    if (d > 0) {
      child = node_pool().emplace(d - 1);
    }
  }
  ~node() { ++g_node_destroyed; }
};

metl::object_pool<node, 4>& node_pool() {
  static metl::object_pool<node, 4> pool;
  return pool;
}

void object_pool_constructor_emplaces() {
  auto& pool = node_pool();
  node* parent = pool.emplace(1);
  CHECK(parent != parent->child);
  CHECK_EQ(parent->depth, 1);
  CHECK_EQ(parent->child->depth, 0);
  CHECK_EQ(pool.size(), 2u);
  g_node_destroyed = 0;
  pool.clear();
  CHECK_EQ(g_node_destroyed, 2);
  CHECK_EQ(pool.size(), 0u);
}

struct self_unregistering;
metl::object_pool<self_unregistering, 4>& registry();
int g_unregistered = 0;

struct self_unregistering {
  bool replace_on_destroy = false;
  ~self_unregistering() {
    ++g_unregistered;
    // A handle that removes itself: must report "not live", not destroy again.
    CHECK(!registry().destroy(this));
    CHECK(!registry().contains(this));
    if (replace_on_destroy) {
      // Must land in a free slot, not over the object being destroyed.
      self_unregistering* replacement = registry().try_emplace();
      CHECK(replacement != nullptr);
      CHECK(replacement != this);
    }
  }
};

metl::object_pool<self_unregistering, 4>& registry() {
  static metl::object_pool<self_unregistering, 4> pool;
  return pool;
}

void object_pool_destructor_reenters() {
  auto& pool = registry();
  self_unregistering* a = pool.emplace();
  g_unregistered = 0;
  CHECK(pool.destroy(a));
  CHECK_EQ(g_unregistered, 1);
  CHECK_EQ(pool.size(), 0u);

  self_unregistering* b = pool.emplace();
  b->replace_on_destroy = true;
  CHECK(pool.destroy(b));
  CHECK_EQ(pool.size(), 1u);  // the replacement is live and counted
  pool.clear();
  CHECK_EQ(pool.size(), 0u);
}

void object_pool_interior_pointer() {
  struct pair {
    int first = 1;
    int second = 2;
  };
  metl::object_pool<pair, 2> pool;
  pair* p = pool.emplace();
  int* member = &p->second;
  const auto* interior = reinterpret_cast<const pair*>(member);
  CHECK(!pool.contains(interior));
  CHECK(!pool.destroy(const_cast<pair*>(interior)));
  CHECK(pool.contains(p));
  CHECK_EQ(pool.size(), 1u);
}

// --- handle_pool ------------------------------------------------------------

struct h_node;
using h_node_pool = metl::handle_pool<h_node, 4>;
// h_node_pool::handle_type, spelled out: naming the member would instantiate
// the pool while h_node is still incomplete.
using h_node_handle = metl::versioned_handle<h_node_pool, std::uint16_t, std::uint16_t>;
h_node_pool& handles();

struct h_node {
  h_node_handle child{};
  explicit h_node(int d) {
    if (d > 0) {
      child = handles().emplace(d - 1);
    }
  }
};

h_node_pool& handles() {
  static h_node_pool pool;
  return pool;
}

void handle_pool_constructor_emplaces() {
  auto& pool = handles();
  const auto parent = pool.emplace(1);
  const h_node* p = pool.get(parent);
  if (CHECK(p != nullptr)) {
    CHECK(parent != p->child);
    CHECK(pool.contains(p->child));
  }
  CHECK_EQ(pool.size(), 2u);
}

struct h_self;
using h_self_pool = metl::handle_pool<h_self, 4>;
using h_self_handle = metl::versioned_handle<h_self_pool, std::uint16_t, std::uint16_t>;
h_self_pool& h_registry();
int g_h_destroyed = 0;

struct h_self {
  h_self_handle me{};
  bool replace_on_destroy = false;
  ~h_self() {
    ++g_h_destroyed;
    CHECK(!h_registry().destroy(me));
    if (replace_on_destroy) {
      const auto replacement = h_registry().try_emplace();
      CHECK(replacement.valid());
      CHECK(replacement.index() != me.index());
    }
  }
};

h_self_pool& h_registry() {
  static h_self_pool pool;
  return pool;
}

void handle_pool_destructor_reenters() {
  auto& pool = h_registry();
  const auto a = pool.emplace();
  if (h_self* object = pool.get(a); CHECK(object != nullptr)) {
    object->me = a;
  }
  g_h_destroyed = 0;
  CHECK(pool.destroy(a));
  CHECK_EQ(g_h_destroyed, 1);
  CHECK_EQ(pool.size(), 0u);

  const auto b = pool.emplace();
  if (h_self* object = pool.get(b); CHECK(object != nullptr)) {
    object->me = b;
    object->replace_on_destroy = true;
  }
  CHECK(pool.destroy(b));
  CHECK_EQ(pool.size(), 1u);
}

// A constructor that clears its own pool (#745). The slot used to be live
// while the constructor ran, so clear() ran ~T() on the half-built object and
// freed its slot, and try_emplace returned it anyway. clear() now passes over
// the object being built, and ends every other one.
struct clears_on_build;
metl::object_pool<clears_on_build, 3>& clearing_pool();
int g_cleared_destroyed = 0;

struct clears_on_build {
  bool built = false;
  explicit clears_on_build(bool clear) {
    if (clear) {
      clearing_pool().clear();
    }
    built = true;
  }
  ~clears_on_build() {
    CHECK(built);  // never a half-built object
    ++g_cleared_destroyed;
  }
};
metl::object_pool<clears_on_build, 3>& clearing_pool() {
  static metl::object_pool<clears_on_build, 3> pool;
  return pool;
}

void object_pool_constructor_clears() {
  auto& pool = clearing_pool();
  clears_on_build* older_one = pool.try_emplace(false);
  CHECK(older_one != nullptr);
  clears_on_build* self = pool.try_emplace(true);
  CHECK(self != nullptr);
  CHECK_EQ(g_cleared_destroyed, 1);  // the older one only
  CHECK(pool.contains(self));
  CHECK_EQ(pool.size(), 1u);
  clears_on_build* next = pool.try_emplace(false);
  CHECK(next != self);  // the slot is not free
  pool.clear();
  CHECK_EQ(g_cleared_destroyed, 3);
  CHECK(pool.empty());
}

// The same for handle_pool.
struct h_clears;
using h_clearing_pool_t = metl::handle_pool<h_clears, 3>;
h_clearing_pool_t& h_clearing_pool();
int g_h_cleared_destroyed = 0;

struct h_clears {
  bool built = false;
  explicit h_clears(bool clear) {
    if (clear) {
      h_clearing_pool().clear();
    }
    built = true;
  }
  ~h_clears() {
    CHECK(built);
    ++g_h_cleared_destroyed;
  }
};
h_clearing_pool_t& h_clearing_pool() {
  static h_clearing_pool_t pool;
  return pool;
}

void handle_pool_constructor_clears() {
  auto& pool = h_clearing_pool();
  const auto older_one = pool.try_emplace(false);
  CHECK(older_one.valid());
  const auto self = pool.try_emplace(true);
  CHECK(self.valid());
  CHECK_EQ(g_h_cleared_destroyed, 1);
  CHECK(!pool.contains(older_one));
  CHECK(pool.contains(self));
  CHECK(pool.get(self) != nullptr);
  CHECK_EQ(pool.size(), 1u);
  const auto next = pool.try_emplace(false);
  CHECK(next.valid());
  CHECK(next.index() != self.index());
  pool.clear();
  CHECK_EQ(g_h_cleared_destroyed, 3);
  CHECK(pool.empty());
}

// A destructor that emplaces a replacement (#746). clear() made one pass, so
// a replacement in a slot it had already cleared outlived it, and outlived
// the pool when its destructor was the one clearing. The passes now repeat
// until nothing is live. `respawns` counts how many more replacements follow.
int g_respawn_built = 0;
int g_respawn_ended = 0;

struct respawner;
using respawn_pool_t = metl::object_pool<respawner, 2>;
respawn_pool_t* g_respawn_pool = nullptr;

struct respawner {
  int respawns;
  explicit respawner(int n) : respawns(n) { ++g_respawn_built; }
  ~respawner() {
    ++g_respawn_ended;
    if (respawns > 0) {
      CHECK(g_respawn_pool->try_emplace(respawns - 1) != nullptr);
    }
  }
};

struct h_respawner;
using h_respawn_pool_t = metl::handle_pool<h_respawner, 2>;
h_respawn_pool_t* g_h_respawn_pool = nullptr;

struct h_respawner {
  int respawns;
  explicit h_respawner(int n) : respawns(n) { ++g_respawn_built; }
  ~h_respawner() {
    ++g_respawn_ended;
    if (respawns > 0) {
      CHECK(g_h_respawn_pool->try_emplace(respawns - 1).valid());
    }
  }
};

template <typename Pool>
void respawn_case(Pool*& global, bool by_destructor) {
  g_respawn_built = 0;
  g_respawn_ended = 0;
  alignas(Pool) unsigned char buffer[sizeof(Pool)];
  global = ::new (static_cast<void*>(buffer)) Pool;
  // Slot 0 plain; slot 1 respawns twice, so clearing it takes three passes.
  (void)global->emplace(0);
  (void)global->emplace(2);
  if (by_destructor) {
    global->~Pool();
    CHECK_EQ(g_respawn_built, 4);
    CHECK_EQ(g_respawn_ended, 4);
  } else {
    global->clear();
    CHECK_EQ(g_respawn_built, 4);
    CHECK_EQ(g_respawn_ended, 4);
    CHECK(global->empty());
    global->~Pool();
    CHECK_EQ(g_respawn_ended, 4);
  }
  global = nullptr;
}

void a_destructor_that_emplaces_is_cleared_too() {
  respawn_case(g_respawn_pool, false);
  respawn_case(g_respawn_pool, true);
  respawn_case(g_h_respawn_pool, false);
  respawn_case(g_h_respawn_pool, true);
}

#if !METL_NO_EXCEPTIONS
struct throws_once {
  static inline bool arm = false;
  throws_once() {
    if (arm) {
      arm = false;
      throw 1;
    }
  }
};

void a_throwing_constructor_releases_the_claim() {
  metl::object_pool<throws_once, 2> pool;
  throws_once::arm = true;
  bool threw = false;
  try {
    (void)pool.try_emplace();
  } catch (int) {
    threw = true;
  }
  CHECK(threw);  // otherwise the claim below was never put to the test
  CHECK_EQ(pool.size(), 0u);
  CHECK(pool.try_emplace() != nullptr);
  CHECK(pool.try_emplace() != nullptr);  // both slots are still usable
  CHECK_EQ(pool.size(), 2u);

  metl::handle_pool<throws_once, 2> handles;
  throws_once::arm = true;
  threw = false;
  try {
    (void)handles.try_emplace();
  } catch (int) {
    threw = true;
  }
  CHECK(threw);
  CHECK_EQ(handles.size(), 0u);
  CHECK(handles.try_emplace().valid());
  CHECK(handles.try_emplace().valid());
}

// handle_pool's free list has a tail (#642). A claim that empties the list,
// then a constructor that frees another slot and takes it back, leaves the
// tail on that live slot; when the constructor throws, the unwind must move
// the tail to the slot it returns, or the next free links the live slot in.
struct frees_then_throws {
  frees_then_throws() = default;
  explicit frees_then_throws(bool reenter);
};
using reentrant_pool = metl::handle_pool<frees_then_throws, 2>;
reentrant_pool* g_reentrant = nullptr;
reentrant_pool::handle_type g_other{};

frees_then_throws::frees_then_throws(bool reenter) {
  if (reenter) {
    CHECK(g_reentrant->destroy(g_other));  // the list holds only that slot
    g_other = g_reentrant->try_emplace();  // and takes it back: empty again
    CHECK(g_other.valid());
    throw 2;
  }
}

void a_throwing_reentrant_constructor_moves_the_tail() {
  static reentrant_pool pool;
  g_reentrant = &pool;
  g_other = pool.try_emplace();  // slot 0; the list holds slot 1
  bool threw = false;
  try {
    (void)pool.try_emplace(true);  // claims slot 1, the last free one
  } catch (int) {
    threw = true;
  }
  CHECK(threw);
  CHECK_EQ(pool.size(), 1u);
  CHECK(pool.destroy(g_other));  // both slots free again, in a proper list
  const auto a = pool.try_emplace();
  const auto b = pool.try_emplace();
  CHECK(a.valid());
  CHECK(b.valid());
  CHECK(a.index() != b.index());
  CHECK(!pool.try_emplace().valid());
}
#endif

}  // namespace

int main() {
  arena_constructor_allocates();
  arena_destructor_reenters();
  arena_destructor_resets_then_allocates();
  arena_constructor_resets();
  object_pool_constructor_emplaces();
  object_pool_destructor_reenters();
  object_pool_interior_pointer();
  handle_pool_constructor_emplaces();
  handle_pool_destructor_reenters();
  object_pool_constructor_clears();
  handle_pool_constructor_clears();
  a_destructor_that_emplaces_is_cleared_too();
#if !METL_NO_EXCEPTIONS
  a_throwing_constructor_releases_the_claim();
  a_throwing_reentrant_constructor_moves_the_tail();
#endif
  return metl_test::exit_code();
}
