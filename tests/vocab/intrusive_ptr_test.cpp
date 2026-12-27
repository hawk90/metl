#include "metl_check.hpp"

#include <cstddef>
#include <functional>
#include <new>
#include <type_traits>

#include <metl/intrusive_ptr.hpp>

namespace {

// Aligned storage helpers (avoid the heap entirely).
template <typename T>
struct storage_for {
  alignas(T) unsigned char buf[sizeof(T)];
  template <typename... Args>
  T* construct(Args&&... args) {
    return ::new (static_cast<void*>(buf)) T(static_cast<Args&&>(args)...);
  }
};

struct node {
  explicit node(int input) : value(input), ref_count(0) {}

  int value;
  int ref_count;
  static int destructions;
};

int node::destructions = 0;

void intrusive_ptr_add_ref(node* object) {
  ++object->ref_count;
}

void intrusive_ptr_release(node* object) {
  --object->ref_count;
  if (object->ref_count == 0) {
    ++node::destructions;
    // No heap: caller owns the storage_for<node>. We only track the
    // destruction count here; the underlying object is destroyed by
    // the storage owner (or its automatic lifetime).
  }
}

// ---------------------------------------------------------------------------
// CRTP refcounted types backed by aligned static storage (no heap).
// ---------------------------------------------------------------------------

struct non_atomic_obj final : metl::intrusive_ref_counter<non_atomic_obj, metl::refcount_kind::non_atomic> {
  explicit non_atomic_obj(int v) : value(v) {}
  // Declared: copy_construct_test copies one, and with the destructor below
  // an implicit copy is deprecated (-Wdeprecated-copy-with-user-provided-dtor).
  // No test assigns one.
  non_atomic_obj(const non_atomic_obj&) = default;
  non_atomic_obj& operator=(const non_atomic_obj&) = delete;
  ~non_atomic_obj() { ++destruction_count; }
  int value;
  static int destruction_count;
};

int non_atomic_obj::destruction_count = 0;

// ---------------------------------------------------------------------------
// Inheritance test for converting constructor
// ---------------------------------------------------------------------------

struct base : metl::intrusive_ref_counter<base, metl::refcount_kind::non_atomic> {
  explicit base(int v) : value(v) {}
  virtual ~base() = default;
  int value;
};

struct derived : base {
  explicit derived(int v, int e) : base(v), extra(e) {}
  int extra;
};

}  // namespace

static void legacy_test() {
  node::destructions = 0;

  static storage_for<node> node_storage;
  node* raw = node_storage.construct(7);
  metl::intrusive_ptr<node> first(raw, metl::retain_ref);
  if (CHECK(first)) {
    CHECK_EQ(first->value, 7);
  }
  CHECK_EQ(raw->ref_count, 1);

  {
    metl::intrusive_ptr<node> second(first);
    CHECK_EQ(raw->ref_count, 2);
    if (CHECK(second)) {
      CHECK_EQ(second->value, 7);
    }

    metl::intrusive_ptr<node> third(static_cast<metl::intrusive_ptr<node>&&>(second));
    CHECK(third);
    CHECK(second.get() == nullptr);
    CHECK_EQ(raw->ref_count, 2);

    metl::intrusive_ptr<node> adopted(raw, metl::adopt_ref);
    intrusive_ptr_add_ref(raw);
    CHECK_EQ(raw->ref_count, 3);

    adopted.reset();
    CHECK_EQ(raw->ref_count, 2);
  }

  CHECK_EQ(raw->ref_count, 1);

  first.reset();
  CHECK_EQ(node::destructions, 1);
}

static void crtp_non_atomic_test() {
  non_atomic_obj::destruction_count = 0;

  storage_for<non_atomic_obj> store;
  auto* raw = store.construct(42);

  {
    metl::intrusive_ptr<non_atomic_obj> p(raw, metl::retain_ref);
    if (CHECK(p)) {
      CHECK_EQ(p->value, 42);
      // operator* names the managed object itself: a write through it lands there.
      CHECK_EQ(&*p, raw);
      CHECK_EQ((*p).value, 42);
      (*p).value = 43;
      CHECK_EQ(raw->value, 43);
    }
    CHECK_EQ(raw->use_count(), 1u);

    {
      metl::intrusive_ptr<non_atomic_obj> q = p;
      CHECK_EQ(raw->use_count(), 2u);

      metl::intrusive_ptr<non_atomic_obj> r;
      r = q;
      CHECK_EQ(raw->use_count(), 3u);
    }

    CHECK_EQ(raw->use_count(), 1u);

    CHECK_EQ(non_atomic_obj::destruction_count, 0);
  }

  CHECK_EQ(non_atomic_obj::destruction_count, 1);
}

// Copying a counted object copies its value, not its count: the copy is a new
// object that nothing refers to yet, and the original keeps its references.
static void copy_construct_test() {
  non_atomic_obj::destruction_count = 0;

  storage_for<non_atomic_obj> store;
  auto* raw = store.construct(9);
  metl::intrusive_ptr<non_atomic_obj> p(raw, metl::retain_ref);
  metl::intrusive_ptr<non_atomic_obj> q = p;
  CHECK_EQ(raw->use_count(), 2u);

  storage_for<non_atomic_obj> copy_store;
  auto* copy = copy_store.construct(*raw);
  CHECK_EQ(copy->value, 9);
  CHECK_EQ(copy->use_count(), 0u);
  CHECK_EQ(raw->use_count(), 2u);

  // The copy is counted on its own from zero, and released to destruction.
  metl::intrusive_ptr<non_atomic_obj> c(copy, metl::retain_ref);
  CHECK_EQ(copy->use_count(), 1u);
  CHECK_EQ(raw->use_count(), 2u);
  c.reset();
  CHECK_EQ(non_atomic_obj::destruction_count, 1);
  CHECK_EQ(raw->use_count(), 2u);

  q.reset();
  p.reset();
}

static void comparison_test() {
  storage_for<non_atomic_obj> a_store;
  storage_for<non_atomic_obj> b_store;
  auto* a_raw = a_store.construct(1);
  auto* b_raw = b_store.construct(2);

  metl::intrusive_ptr<non_atomic_obj> a(a_raw, metl::retain_ref);
  metl::intrusive_ptr<non_atomic_obj> b(b_raw, metl::retain_ref);
  metl::intrusive_ptr<non_atomic_obj> a2(a_raw, metl::retain_ref);
  metl::intrusive_ptr<non_atomic_obj> null_p;

  // Self equality.
  CHECK(a == a2);
  CHECK(!(a != a2));
  // Distinct pointers.
  CHECK(!(a == b));
  CHECK(a != b);

  // Ordering must be consistent with std::less<void>.
  bool a_lt_b = std::less<void*>{}(static_cast<void*>(a_raw), static_cast<void*>(b_raw));
  CHECK_EQ((a < b), a_lt_b);
  CHECK_EQ((b > a), a_lt_b);
  CHECK(a <= a2);
  CHECK(a >= a2);

  // Raw pointer comparisons.
  CHECK(a == a_raw);
  CHECK(a_raw == a);
  CHECK(!(a != a_raw));
  CHECK(!(a_raw != a));
  CHECK(!(a == b_raw));

  // nullptr comparisons.
  CHECK(null_p == nullptr);
  CHECK(nullptr == null_p);
  CHECK(!(null_p != nullptr));
  CHECK(!(nullptr != null_p));
  CHECK(!(a == nullptr));
  CHECK(!(nullptr == a));
  CHECK(a != nullptr);
  CHECK(nullptr != a);
  CHECK(null_p <= nullptr);
  CHECK(null_p >= nullptr);

  // Every ordering form between equal pointers (#770): `>` is false and `<=`,
  // `>=` are true whether the other side is an intrusive_ptr, a raw pointer or
  // nullptr, in both argument orders.
  CHECK(!(a > a2));
  CHECK(!(a < a2));
  CHECK(!(a > a_raw));
  CHECK(!(a < a_raw));
  CHECK(a <= a_raw);
  CHECK(a >= a_raw);
  CHECK(!(a_raw > a));
  CHECK(!(a_raw < a));
  CHECK(a_raw <= a);
  CHECK(a_raw >= a);
  CHECK(!(null_p > nullptr));
  CHECK(!(null_p < nullptr));
  CHECK(!(nullptr > null_p));
  CHECK(!(nullptr < null_p));
  CHECK(nullptr <= null_p);
  CHECK(nullptr >= null_p);

  // Release retained references so no dangling counters remain.
  a.reset();
  a2.reset();
  b.reset();
}

static void hash_test() {
  storage_for<non_atomic_obj> store;
  auto* raw = store.construct(7);

  metl::intrusive_ptr<non_atomic_obj> p(raw, metl::retain_ref);
  metl::intrusive_ptr<non_atomic_obj> q(raw, metl::retain_ref);
  metl::intrusive_ptr<non_atomic_obj> empty;

  std::hash<metl::intrusive_ptr<non_atomic_obj>> hasher;
  std::hash<non_atomic_obj*> raw_hasher;

  CHECK_EQ(hasher(p), raw_hasher(raw));
  CHECK_EQ(hasher(p), hasher(q));
  CHECK_EQ(hasher(empty), raw_hasher(nullptr));

  p.reset();
  q.reset();
}

static void swap_test() {
  storage_for<non_atomic_obj> a_store;
  storage_for<non_atomic_obj> b_store;
  auto* a_raw = a_store.construct(1);
  auto* b_raw = b_store.construct(2);

  metl::intrusive_ptr<non_atomic_obj> a(a_raw, metl::retain_ref);
  metl::intrusive_ptr<non_atomic_obj> b(b_raw, metl::retain_ref);

  a.swap(b);
  CHECK_EQ(a.get(), b_raw);
  CHECK_EQ(b.get(), a_raw);
  CHECK_EQ(a_raw->use_count(), 1u);
  CHECK_EQ(b_raw->use_count(), 1u);

  using std::swap;
  swap(a, b);
  CHECK_EQ(a.get(), a_raw);
  CHECK_EQ(b.get(), b_raw);

  metl::swap(a, b);
  CHECK_EQ(a.get(), b_raw);
  CHECK_EQ(b.get(), a_raw);

  a.reset();
  b.reset();
}

static void converting_ctor_test() {
  storage_for<derived> store;
  auto* d_raw = store.construct(11, 22);

  metl::intrusive_ptr<derived> d(d_raw, metl::retain_ref);
  CHECK_EQ(d->use_count(), 1u);

  // Converting copy.
  metl::intrusive_ptr<base> b(d);
  CHECK_EQ(b.get(), static_cast<base*>(d_raw));
  if (CHECK(b)) {
    CHECK_EQ(b->value, 11);
  }
  CHECK_EQ(d_raw->use_count(), 2u);

  // Converting move.
  metl::intrusive_ptr<derived> d2(d_raw, metl::retain_ref);
  CHECK_EQ(d_raw->use_count(), 3u);
  metl::intrusive_ptr<base> b2(static_cast<metl::intrusive_ptr<derived>&&>(d2));
  CHECK(d2.get() == nullptr);
  CHECK_EQ(b2.get(), static_cast<base*>(d_raw));
  // Moved: the count is unchanged.
  CHECK_EQ(d_raw->use_count(), 3u);

  b.reset();
  b2.reset();
  d.reset();
}

static void detach_test() {
  storage_for<non_atomic_obj> store;
  auto* raw = store.construct(5);

  metl::intrusive_ptr<non_atomic_obj> p(raw, metl::retain_ref);
  CHECK_EQ(raw->use_count(), 1u);
  auto* detached = p.detach();
  CHECK_EQ(detached, raw);
  CHECK(p.get() == nullptr);
  CHECK_EQ(raw->use_count(), 1u);
  // Re-adopt to clean up.
  metl::intrusive_ptr<non_atomic_obj> reclaim(detached, metl::adopt_ref);
  reclaim.reset();
}

static void bool_test() {
  metl::intrusive_ptr<non_atomic_obj> empty;
  CHECK(!empty);
  CHECK(!empty.has_value());

  storage_for<non_atomic_obj> store;
  auto* raw = store.construct(0);
  metl::intrusive_ptr<non_atomic_obj> p(raw, metl::retain_ref);
  CHECK(p);
  CHECK(p.has_value());
  p.reset();
}

static_assert(noexcept(std::declval<metl::intrusive_ptr<non_atomic_obj>&>().swap(
                  std::declval<metl::intrusive_ptr<non_atomic_obj>&>())),
              "swap must be noexcept");
static_assert(std::is_nothrow_move_constructible_v<metl::intrusive_ptr<non_atomic_obj>>,
              "move construction must be noexcept");
static_assert(std::is_nothrow_move_assignable_v<metl::intrusive_ptr<non_atomic_obj>>,
              "move assignment must be noexcept");

int main() {
  legacy_test();
  crtp_non_atomic_test();
  copy_construct_test();
  comparison_test();
  hash_test();
  swap_test();
  converting_ctor_test();
  detach_test();
  bool_test();
  return metl_test::exit_code();
}
