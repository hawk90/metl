// The predicate of erase_if may read an associative container while it erases
// (#897), as in "erase it if its parent is gone". So at every call the container
// is complete: what was kept is found, what was erased is not, and the order and
// the size are right.
//
// A single compacting pass, as fixed_vector's, moves far less and breaks this
// without a sign: its container has a gap while the predicate runs.

#include "metl_check.hpp"

#include <cstddef>

#include <metl/flat_map.hpp>
#include <metl/flat_set.hpp>
#include <metl/static_unordered_map.hpp>
#include <metl/static_unordered_set.hpp>

namespace {

constexpr int kElements = 12;

int key_of(int key) {
  return key;
}
template <typename Entry>
int key_of(const Entry& entry) {
  return entry.key;
}

template <typename C>
int count_by_iterating(const C& c) {
  int count = 0;
  for (auto it = c.begin(); it != c.end(); ++it) {
    ++count;
  }
  return count;
}

// Erases the keys whose bit is set in `erase_mask`, and looks up every key each
// time the predicate is asked.
template <typename C, typename Insert>
void check_complete_at_every_call(Insert insert, unsigned erase_mask) {
  C c;
  for (int key = 0; key < kElements; ++key) {
    insert(c, key);
  }
  bool present[kElements];
  for (bool& p : present) {
    p = true;
  }
  int left = kElements;
  int wrong = 0;
  const auto look = [&] {
    for (int key = 0; key < kElements; ++key) {
      wrong += c.contains(key) != present[key] ? 1 : 0;
    }
    wrong += c.size() != static_cast<std::size_t>(left) ? 1 : 0;
    wrong += count_by_iterating(c) != left ? 1 : 0;
  };
  const std::size_t erased = metl::erase_if(c, [&](const auto& element) {
    look();
    const int key = key_of(element);
    const bool erase = ((erase_mask >> key) & 1u) != 0;
    if (erase) {  // gone by the next call
      present[key] = false;
      --left;
    }
    return erase;
  });
  look();
  CHECK_EQ(wrong, 0);
  CHECK_EQ(erased, static_cast<std::size_t>(kElements - left));
}

template <typename C, typename Insert>
void check_all_masks(Insert insert) {
  for (unsigned mask = 0; mask < (1u << kElements); mask += 7) {
    check_complete_at_every_call<C>(insert, mask);
  }
  check_complete_at_every_call<C>(insert, (1u << kElements) - 1u);
}

// Each element names the one it depends on. Erasing 1 takes 2 with it, then 3,
// in one call, because the container shows what is already gone.
void a_chain_of_parents_goes_in_one_call() {
  metl::flat_map<int, int, 8> parent_of;
  CHECK(parent_of.try_emplace(0, 0).second);
  CHECK(parent_of.try_emplace(1, 7).second);  // no such parent
  CHECK(parent_of.try_emplace(2, 1).second);
  CHECK(parent_of.try_emplace(3, 2).second);
  CHECK(parent_of.try_emplace(4, 0).second);
  const std::size_t erased =
      metl::erase_if(parent_of, [&](const auto& e) { return !parent_of.contains(e.value); });
  CHECK_EQ(erased, std::size_t{3});
  CHECK_EQ(parent_of.size(), std::size_t{2});
  CHECK(parent_of.contains(0));
  CHECK(parent_of.contains(4));
}

}  // namespace

int main() {
  const auto into_map = [](auto& map, int key) { CHECK(map.try_emplace(key, key).second); };
  const auto into_set = [](auto& set, int key) { CHECK(set.emplace(key).second); };
  check_all_masks<metl::flat_map<int, int, kElements>>(into_map);
  check_all_masks<metl::flat_set<int, kElements>>(into_set);
  check_all_masks<metl::static_unordered_map<int, int, kElements>>(into_map);
  check_all_masks<metl::static_unordered_set<int, kElements>>(into_set);
  a_chain_of_parents_goes_in_one_call();
  return metl_test::exit_code();
}
