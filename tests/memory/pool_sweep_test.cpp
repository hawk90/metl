// The pools stay whole whichever constructor throws and whatever an element's
// constructor or destructor does to its own pool (#809).
//
// Elements never move here, but both ends of their life may emplace, destroy
// and clear, so every pair of a constructor action and a destructor action
// runs, with a throw at every step. A record of every object ever built is
// compared with what the pool answers, also from inside each callback:
//
//   - nothing is destroyed twice, leaked or built over a living object;
//   - size() counts the living objects and those being built;
//   - a pointer or handle to a living object leads to that object;
//   - a handle to a destroyed object never leads anywhere again, and a pointer
//     to one only to the object built there since;
//   - no slot is lost: the pool can still be filled to its capacity.

#include "metl_check.hpp"

#include <cstddef>
#include <cstdio>
#include <new>
#include <utility>

#include <metl/handle_pool.hpp>
#include <metl/object_pool.hpp>
#include <metl/versioned_handle.hpp>

#if METL_NO_EXCEPTIONS
int main() {
  return metl_test::skip("pool_sweep_test", "needs exceptions");
}
#else

#include "sweep_element.hpp"

namespace {

constexpr std::size_t kCapacity = 3;
constexpr std::size_t kMost = 64;  // objects built in one run

enum class life { never, building, live, ended };
life g_life[kMost] = {};
std::size_t g_built = 0;
int g_mistakes = 0;

std::size_t count(life which) {
  std::size_t n = 0;
  for (const life l : g_life) {
    n += l == which ? 1 : 0;
  }
  return n;
}

void (*g_on_begin)() = nullptr;
void (*g_on_end)() = nullptr;

struct pooled {
  std::size_t id;

  pooled() : id(g_built++) {
    const std::size_t mine = id;
    g_life[mine] = life::building;
    try {
      sweep::tick();
      if (g_on_begin != nullptr) {
        g_on_begin();
      }
      g_mistakes += id == mine ? 0 : 1;  // built over
      sweep::tick();
    } catch (...) {
      g_life[mine] = life::never;
      throw;
    }
    g_life[mine] = life::live;
  }
  pooled(const pooled&) = delete;
  pooled& operator=(const pooled&) = delete;
  ~pooled() {
    const std::size_t mine = id;
    g_mistakes += g_life[mine] == life::live ? 0 : 1;  // destroyed twice
    g_life[mine] = life::ended;
    if (g_on_end != nullptr) {
      g_on_end();
    }
    g_mistakes += id == mine ? 0 : 1;  // built over
  }
};

using objects = metl::object_pool<pooled, kCapacity>;
using handles = metl::handle_pool<pooled, kCapacity>;

const pooled* find(const objects& pool, const pooled* p) {
  return pool.contains(p) ? p : nullptr;
}
const pooled* find(const handles& pool, handles::handle_type h) {
  return pool.get(h);
}
bool issued(const pooled* p) {
  return p != nullptr;
}
bool issued(handles::handle_type h) {
  return h.valid();
}

template <typename Pool>
using ref_of = decltype(std::declval<Pool&>().try_emplace());

template <typename Pool>
struct record {
  ref_of<Pool> ref;
  std::size_t id;
};

template <typename Pool>
struct world {
  alignas(Pool) unsigned char room[sizeof(Pool)];
  record<Pool> made[kMost];
  std::size_t count;
};
template <typename Pool>
world<Pool>& the() {
  static world<Pool> w;
  return w;
}
template <typename Pool>
Pool& pool() {
  return *std::launder(reinterpret_cast<Pool*>(&the<Pool>().room[0]));
}

template <typename Pool>
bool build() {
  const ref_of<Pool> ref = pool<Pool>().try_emplace();
  if (!issued(ref)) {
    return false;
  }
  const pooled* object = find(pool<Pool>(), ref);
  if (object == nullptr) {
    ++g_mistakes;
    return true;
  }
  world<Pool>& w = the<Pool>();
  w.made[w.count++] = {ref, object->id};
  return true;
}

// Destroys the n-th living object, or none if there are not that many.
template <typename Pool>
void destroy_living(std::size_t n) {
  world<Pool>& w = the<Pool>();
  for (std::size_t i = 0; i < w.count; ++i) {
    if (g_life[w.made[i].id] == life::live && n-- == 0) {
      g_mistakes += pool<Pool>().destroy(w.made[i].ref) ? 0 : 1;
      return;
    }
  }
}

bool may_lead_to(const objects& /*pool*/, const pooled* object) {
  return object == nullptr || g_life[object->id] == life::live;
}
bool may_lead_to(const handles& /*pool*/, const pooled* object) {
  return object == nullptr;
}

template <typename Pool>
void compare() {
  const Pool& p = pool<Pool>();
  const world<Pool>& w = the<Pool>();
  g_mistakes += p.size() == count(life::live) + count(life::building) ? 0 : 1;
  g_mistakes += p.available() == kCapacity - p.size() ? 0 : 1;
  for (std::size_t i = 0; i < w.count; ++i) {
    const pooled* object = find(p, w.made[i].ref);
    const bool right = g_life[w.made[i].id] == life::live ? object != nullptr && object->id == w.made[i].id
                                                          : may_lead_to(p, object);
    g_mistakes += right ? 0 : 1;
  }
}

enum class action { look, emplace, destroy_one, clear };
constexpr action kActions[] = {action::look, action::emplace, action::destroy_one, action::clear};
action g_begin_action = action::look;
action g_end_action = action::look;
int g_budget = 0;  // actions left, so that emplacing from every callback ends

template <typename Pool>
void act(action what) {
  compare<Pool>();
  if (g_budget == 0) {
    return;
  }
  --g_budget;
  if (what == action::emplace) {
    (void)build<Pool>();
  } else if (what == action::destroy_one) {
    destroy_living<Pool>(0);
  } else if (what == action::clear) {
    pool<Pool>().clear();
  }
  compare<Pool>();
}
template <typename Pool>
void on_begin() {
  act<Pool>(g_begin_action);
}
// The constructor an emplace runs may throw; a destructor must not let it out.
template <typename Pool>
void on_end() {
  try {
    act<Pool>(g_end_action);
  } catch (int) {
    compare<Pool>();
  }
}

template <typename Pool>
void start(std::size_t living, bool churned) {
  world<Pool>& w = the<Pool>();
  w.count = 0;
  g_built = 0;
  for (life& l : g_life) {
    l = life::never;
  }
  ::new (static_cast<void*>(&w.room[0])) Pool();
  if (churned) {
    while (build<Pool>()) {
    }
    destroy_living<Pool>(1);
    destroy_living<Pool>(1);
    destroy_living<Pool>(0);
  }
  for (std::size_t i = 0; i < living; ++i) {
    (void)build<Pool>();
  }
}

template <typename Pool>
void sweep_one(const char* name, bool ends_the_pool, void (*operation)()) {
  for (const action begin : kActions) {
    for (const action end : kActions) {
      for (std::size_t from = 0; from < 2 * (kCapacity + 1); ++from) {
        const std::size_t living = from / 2;
        g_begin_action = begin;
        g_end_action = end;
        g_mistakes = 0;
        bool threw = true;
        int step = 0;
        for (; threw && step < 100; ++step) {
          threw = false;
          start<Pool>(living, from % 2 != 0);
          compare<Pool>();
          g_budget = 4;
          g_on_begin = &on_begin<Pool>;
          g_on_end = &on_end<Pool>;
          sweep::g_countdown = step;
          try {
            operation();
          } catch (int) {
            threw = true;
          }
          // A throw a destructor kept to itself is not seen here.
          threw = threw || sweep::g_countdown < 0;
          sweep::g_countdown = -1;
          g_on_begin = nullptr;
          g_on_end = nullptr;
          if (!ends_the_pool) {
            compare<Pool>();
            while (build<Pool>()) {
            }
            g_mistakes += pool<Pool>().size() == kCapacity ? 0 : 1;
            compare<Pool>();
            pool<Pool>().clear();
            compare<Pool>();
            pool<Pool>().~Pool();
          }
          g_mistakes += count(life::live) + count(life::building) == 0 ? 0 : 1;  // leaked
        }
        if (threw || g_mistakes != 0) {
          std::fprintf(
              stderr,
              "  %s, constructor action %d, destructor action %d, %d living%s: %d steps, %d mistakes%s\n",
              name,
              static_cast<int>(begin),
              static_cast<int>(end),
              static_cast<int>(living),
              from % 2 != 0 ? " after churn" : "",
              step,
              g_mistakes,
              threw ? "; never got through" : "");
          CHECK(false);
        }
      }
    }
  }
}

template <typename Pool>
void sweep_pool(const char* type) {
  std::fprintf(stderr, "%s\n", type);
  sweep_one<Pool>("try_emplace", false, [] { (void)build<Pool>(); });
  sweep_one<Pool>("try_emplace twice", false, [] {
    (void)build<Pool>();
    (void)build<Pool>();
  });
  sweep_one<Pool>("destroy first", false, [] { destroy_living<Pool>(0); });
  sweep_one<Pool>("destroy last", false, [] { destroy_living<Pool>(count(life::live) - 1); });
  sweep_one<Pool>("destroy again", false, [] {
    if (the<Pool>().count == 0) {
      return;
    }
    const record<Pool> first = the<Pool>().made[0];
    const bool was_live = g_life[first.id] == life::live;
    if (was_live || find(pool<Pool>(), first.ref) == nullptr) {
      g_mistakes += pool<Pool>().destroy(first.ref) == was_live ? 0 : 1;
    }
    if (find(pool<Pool>(), first.ref) == nullptr) {
      g_mistakes += pool<Pool>().destroy(first.ref) ? 1 : 0;
    }
  });
  sweep_one<Pool>("destroy, then try_emplace", false, [] {
    destroy_living<Pool>(0);
    (void)build<Pool>();
  });
  sweep_one<Pool>("clear", false, [] { pool<Pool>().clear(); });
  sweep_one<Pool>("the pool's destructor", true, [] { pool<Pool>().~Pool(); });
}

}  // namespace

int main() {
  sweep_pool<objects>("object_pool");
  sweep_pool<handles>("handle_pool");
  return metl_test::exit_code();
}

#endif  // METL_NO_EXCEPTIONS
