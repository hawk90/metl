// Regression test for intrusive_ptr assignment from a source that the release
// destroys.
//
// `p = p->next` is the list-walk idiom: `p` holds the only reference to the
// head, and the head's `next` holds the only reference to the second node.
// Assignment used to `reset()` first, which destroyed the head -- and with it
// `p->next`, the very pointer being assigned from. The second node was then
// released by the head's destructor and `p` was left null.
//
// Uses refcount_kind::non_atomic so it builds and runs on ARMv6-M too.

#include "metl_check.hpp"

#include <new>

#include <metl/intrusive_ptr.hpp>

namespace {

struct node final : metl::intrusive_ref_counter<node, metl::refcount_kind::non_atomic> {
  explicit node(int v) noexcept : value(v) {}
  ~node() { ++destroyed; }

  int value;
  metl::intrusive_ptr<node> next;
  static int destroyed;
};

int node::destroyed = 0;

template <typename T>
struct slot {
  alignas(T) unsigned char buf[sizeof(T)];
  template <typename... Args>
  T* make(Args&&... args) {
    return ::new (static_cast<void*>(buf)) T(static_cast<Args&&>(args)...);
  }
};

struct observer;

// What an observer checks while it is being destroyed, owned by the test
// block, so no static holds a stack address.
struct watch {
  metl::intrusive_ptr<observer>* watched;
  observer* expected;
  int checks;
  int matched;
};

// Checks what `watched` holds while it is being destroyed: by then the
// pointer that released it must already show its new value (#755).
struct observer final : metl::intrusive_ref_counter<observer, metl::refcount_kind::non_atomic> {
  explicit observer(watch& w) noexcept : w_(&w) {}
  ~observer() {
    if (w_->watched != nullptr) {
      ++w_->checks;
      w_->matched += (w_->watched->get() == w_->expected) ? 1 : 0;
    }
  }

  watch* w_;
};

}  // namespace

int main() {
  // Copy assignment: p = p->next.
  {
    node::destroyed = 0;
    slot<node> a_slot;
    slot<node> b_slot;
    node* b = b_slot.make(2);
    metl::intrusive_ptr<node> p(a_slot.make(1), metl::retain_ref);
    p->next = metl::intrusive_ptr<node>(b, metl::retain_ref);

    p = p->next;

    CHECK_EQ(node::destroyed, 1);  // the head only
    CHECK(p.get() == b);
    CHECK_EQ(b->use_count(), 1u);
    CHECK_EQ(p->value, 2);
  }
  CHECK_EQ(node::destroyed, 2);

  // Move assignment: p = std::move(p->next).
  {
    node::destroyed = 0;
    slot<node> a_slot;
    slot<node> b_slot;
    node* b = b_slot.make(2);
    metl::intrusive_ptr<node> p(a_slot.make(1), metl::retain_ref);
    p->next = metl::intrusive_ptr<node>(b, metl::retain_ref);

    p = static_cast<metl::intrusive_ptr<node>&&>(p->next);

    CHECK_EQ(node::destroyed, 1);
    CHECK(p.get() == b);
    CHECK_EQ(b->use_count(), 1u);
  }
  CHECK_EQ(node::destroyed, 2);

  // Walking a three-node list to its end releases each node exactly once.
  {
    node::destroyed = 0;
    slot<node> s[3];
    metl::intrusive_ptr<node> p(s[0].make(0), metl::retain_ref);
    p->next = metl::intrusive_ptr<node>(s[1].make(1), metl::retain_ref);
    p->next->next = metl::intrusive_ptr<node>(s[2].make(2), metl::retain_ref);

    int visited = 0;
    while (p) {
      CHECK_EQ(p->value, visited);
      ++visited;
      p = p->next;
    }
    CHECK_EQ(visited, 3);
    CHECK_EQ(node::destroyed, 3);
  }

  // Self-assignment still keeps the object alive.
  {
    node::destroyed = 0;
    slot<node> a_slot;
    metl::intrusive_ptr<node> p(a_slot.make(1), metl::retain_ref);
    metl::intrusive_ptr<node>& alias = p;
    p = alias;
    CHECK_EQ(node::destroyed, 0);
    CHECK_EQ(p->use_count(), 1u);
  }

  // The destructor of the released object sees the pointer's new value, on
  // reset, copy assignment and move assignment: ptr_ is stored first.
  {
    watch w{nullptr, nullptr, 0, 0};
    slot<observer> first_slot;
    slot<observer> second_slot;
    slot<observer> third_slot;
    metl::intrusive_ptr<observer> p(first_slot.make(w), metl::retain_ref);
    w.watched = &p;

    w.expected = nullptr;
    p.reset();  // destroys the first object
    CHECK_EQ(w.checks, 1);

    p = metl::intrusive_ptr<observer>(first_slot.make(w), metl::retain_ref);
    metl::intrusive_ptr<observer> replacement(second_slot.make(w), metl::retain_ref);
    w.expected = replacement.get();
    p = replacement;  // destroys the first object again
    CHECK_EQ(w.checks, 2);
    replacement.reset();  // p keeps the second object alive

    metl::intrusive_ptr<observer> moved(third_slot.make(w), metl::retain_ref);
    w.expected = moved.get();
    p = static_cast<metl::intrusive_ptr<observer>&&>(moved);  // destroys the second object
    CHECK_EQ(w.checks, 3);
    CHECK_EQ(w.matched, 3);
    w.watched = nullptr;  // p's own destructor runs while p is going away
  }

  return metl_test::exit_code();
}
