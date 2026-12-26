// Properties of erase_if, for every type that has one (#895).
//
//   erase_if_asks_once         the predicate is asked once about each element,
//                              as std::erase_if does it. One with state (a
//                              counter, "drop every second one") gives another
//                              result when an element is asked twice, and a
//                              pure predicate hides it (#874).
//   erase_if_moves_in_place    no element is move-assigned from itself: one that
//                              empties its source would lose its value.
//   erase_if_shows_a_whole_container
//                              where the header lets the predicate read the
//                              container: at every call what was kept is found
//                              and what was erased is not (#897). A single
//                              compacting pass moves less and breaks this
//                              without a sign.
//   erase_if_survives_a_throw  a predicate that throws, at each call in turn,
//                              leaks nothing and destroys nothing twice. Where
//                              the predicate may read the container, exactly
//                              the elements it accepted before are gone.
//                              Exceptions builds only.
//
// tools/source/check_erase_if_registered.py fails when a header has an `erase_if` that
// its adapter does not pass on to these.

#include "conformance.hpp"

METL_CONFORMANCE_DECLARE_GAP(erase_if_asks_once)
METL_CONFORMANCE_DECLARE_GAP(erase_if_moves_in_place)
METL_CONFORMANCE_DECLARE_GAP(erase_if_shows_a_whole_container)
METL_CONFORMANCE_DECLARE_GAP(erase_if_survives_a_throw)

namespace {

using conformance::probe;

struct accept_none {
  bool operator()(const probe&) const { return false; }
};

template <typename Adapter, typename = void>
struct has_erase_if : std::false_type {};
template <typename Adapter>
struct has_erase_if<
    Adapter,
    std::void_t<decltype(Adapter::erase_if(std::declval<typename Adapter::type&>(), accept_none{}))>>
    : std::true_type {};

template <typename Adapter, typename = void>
struct predicate_may_read : std::false_type {};
template <typename Adapter>
struct predicate_may_read<
    Adapter,
    std::void_t<decltype(Adapter::has(std::declval<const typename Adapter::type&>(), 1))>> : std::true_type {
};

// Ids 1 to the capacity, and every subset of them to erase: bit `id - 1`.
template <typename Adapter>
inline constexpr int ids = static_cast<int>(Adapter::capacity);
template <typename Adapter>
inline constexpr unsigned subsets = 1U << Adapter::capacity;

constexpr bool in_subset(unsigned subset, int id) {
  return ((subset >> static_cast<unsigned>(id - 1)) & 1U) != 0;
}

template <typename Adapter>
bool fill(typename Adapter::type& c) {
  bool added = true;
  for (int id = 1; id <= ids<Adapter>; ++id) {
    added = Adapter::try_add(c, id) && added;
  }
  return added;
}

// Runs `one_subset(c, subset)` on a full container for every subset, and checks
// that nothing outlives the containers.
template <typename Adapter, typename OneSubset>
bool for_every_subset(OneSubset one_subset) {
  probe::destroyed_twice() = 0;
  bool met = true;
  for (unsigned subset = 0; subset < subsets<Adapter>; ++subset) {
    typename Adapter::type c;
    const bool ok = fill<Adapter>(c) && one_subset(c, subset);
    if (!ok) {
      std::fprintf(stderr, "  %s: wrong when erasing subset 0x%x\n", Adapter::name, subset);
    }
    met = met && ok;
  }
  if (probe::live() != 0 || probe::destroyed_twice() != 0) {
    std::fprintf(stderr,
                 "  %s: at end live %d, destroyed twice %d\n",
                 Adapter::name,
                 probe::live(),
                 probe::destroyed_twice());
    met = false;
  }
  // Leave no trace for the next type.
  probe::live() = 0;
  probe::live_ids().fill(0);
  probe::destroyed_twice() = 0;
  return met;
}

struct erase_if_asks_once {
  template <typename Adapter>
  bool operator()(Adapter) const {
    return for_every_subset<Adapter>([](auto& c, unsigned subset) {
      std::array<int, Adapter::capacity + 1> asked{};
      std::size_t accepted = 0;
      const std::size_t erased = Adapter::erase_if(c, [&](const probe& p) {
        ++asked[static_cast<std::size_t>(p.id)];
        const bool erase = in_subset(subset, p.id);
        accepted += erase ? 1U : 0U;
        return erase;
      });
      bool ok = erased == accepted && Adapter::held(c) == Adapter::capacity - accepted;
      for (int id = 1; id <= ids<Adapter>; ++id) {
        const auto at = static_cast<std::size_t>(id);
        ok = ok && asked[at] == 1 && probe::live_ids()[at] == (in_subset(subset, id) ? 0 : 1);
      }
      return ok;
    });
  }
};

struct erase_if_moves_in_place {
  template <typename Adapter>
  bool operator()(Adapter) const {
    return for_every_subset<Adapter>([](auto& c, unsigned subset) {
      probe::moved_onto_itself() = 0;
      (void)Adapter::erase_if(c, [subset](const probe& p) { return in_subset(subset, p.id); });
      return probe::moved_onto_itself() == 0;
    });
  }
};

// Whether `c` finds exactly the ids 1.. whose bit in `gone` is clear, and counts them.
template <typename Adapter>
bool holds_all_but(const typename Adapter::type& c, unsigned gone) {
  std::size_t kept = 0;
  bool ok = true;
  for (int id = 1; id <= ids<Adapter>; ++id) {
    const bool want = !in_subset(gone, id);
    kept += want ? 1U : 0U;
    ok = ok && Adapter::has(c, id) == want;
  }
  std::size_t walked = 0;
  for (auto it = c.begin(); it != c.end(); ++it) {
    ++walked;
  }
  return ok && Adapter::held(c) == kept && walked == kept;
}

struct erase_if_shows_a_whole_container {
  template <typename Adapter>
  bool operator()(Adapter) const {
    return for_every_subset<Adapter>([](auto& c, unsigned subset) {
      unsigned gone = 0;
      bool whole = true;
      (void)Adapter::erase_if(c, [&](const probe& p) {
        whole = whole && holds_all_but<Adapter>(c, gone);
        const bool erase = in_subset(subset, p.id);
        if (erase) {  // by the next call
          gone |= 1U << static_cast<unsigned>(p.id - 1);
        }
        return erase;
      });
      return whole && gone == subset && holds_all_but<Adapter>(c, gone);
    });
  }
};

#if !METL_NO_EXCEPTIONS
struct erase_if_survives_a_throw {
  template <typename Adapter>
  bool operator()(Adapter) const {
    bool met = true;
    for (int throw_at = 0; throw_at < ids<Adapter>; ++throw_at) {
      met = for_every_subset<Adapter>([throw_at](auto& c, unsigned subset) {
              int calls = 0;
              unsigned gone = 0;
              bool threw = false;
              try {
                (void)Adapter::erase_if(c, [&](const probe& p) {
                  if (calls++ == throw_at) {
                    throw probe::thrown{};
                  }
                  const bool erase = in_subset(subset, p.id);
                  gone |= erase ? 1U << static_cast<unsigned>(p.id - 1) : 0U;
                  return erase;
                });
              } catch (const probe::thrown&) {
                threw = true;
              }
              bool ok = threw && calls == throw_at + 1;
              if constexpr (predicate_may_read<Adapter>::value) {
                ok = ok && holds_all_but<Adapter>(c, gone);
              }
              // Still usable: it empties, and fills up again.
              Adapter::clear(c);
              return ok && probe::live() == 0 && fill<Adapter>(c) && probe::live() == ids<Adapter>;
            }) &&
            met;
    }
    return met;
  }
};
#endif

template <typename Adapter>
void run_for() {
  if constexpr (has_erase_if<Adapter>::value) {
    conformance::run_one<Adapter>(
        "erase_if_asks_once", METL_CONFORMANCE_GAP(erase_if_asks_once, Adapter), erase_if_asks_once{});
    conformance::run_one<Adapter>("erase_if_moves_in_place",
                                  METL_CONFORMANCE_GAP(erase_if_moves_in_place, Adapter),
                                  erase_if_moves_in_place{});
    if constexpr (predicate_may_read<Adapter>::value) {
      conformance::run_one<Adapter>("erase_if_shows_a_whole_container",
                                    METL_CONFORMANCE_GAP(erase_if_shows_a_whole_container, Adapter),
                                    erase_if_shows_a_whole_container{});
    }
#if !METL_NO_EXCEPTIONS
    conformance::run_one<Adapter>("erase_if_survives_a_throw",
                                  METL_CONFORMANCE_GAP(erase_if_survives_a_throw, Adapter),
                                  erase_if_survives_a_throw{});
#endif
  }
}

template <typename... Adapters>
void run_all(std::tuple<Adapters...>*) {
  // An adapter whose erase_if stopped matching would be skipped without a word.
  static_assert((int{has_erase_if<Adapters>::value} + ...) == 6, "six types have an erase_if");
  (run_for<Adapters>(), ...);
}

}  // namespace

int main() {
  run_all(static_cast<conformance::registry*>(nullptr));
  return metl_test::exit_code();
}
