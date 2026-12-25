#pragma once

// The table behind static_unordered_map and static_unordered_set: the element
// slots, the chained index over them, the hasher and the key equality. What the
// two do alike with an element is here, so a fix is made once; how an element is
// built, and how two in the same slot are swapped, stays with each container.

#include "metl/compiler.hpp"
#include "metl/config.hpp"
#include "metl/detail/abi.hpp"
#include "metl/detail/addressof.hpp"
#include "metl/detail/bucket_hash.hpp"
#include "metl/detail/chained_index.hpp"
#include "metl/detail/constant_init.hpp"
#include "metl/detail/ebo_pair.hpp"
#include "metl/detail/in_use.hpp"
#include "metl/detail/nothrow_call.hpp"
#include "metl/type_traits.hpp"

#include <cstddef>
#include <new>
#include <type_traits>
#include <utility>

namespace metl {
METL_DETAIL_ABI_BEGIN
namespace detail {

/// @tparam KeyOf Gives the key of a `Value`: a stateless `const Key& (const Value*) noexcept`.
///
/// Its destructor destroys no element: `destroy_layer` calls `clear()`.
template <typename Value,
          typename Key,
          std::size_t Capacity,
          typename Hash,
          typename KeyEqual,
          typename KeyOf>
class chained_table {
 public:
  using size_type = std::size_t;
  using chains = chained_index<Capacity, !cheap_to_compare_v<Key>>;
  using link = typename chains::link;

  static constexpr size_type npos = chains::npos;
  static constexpr size_type slot_count = chains::slot_count;
  static constexpr size_type bucket_count = chains::bucket_count;

  // Declared ahead of the noexcept-specifiers that name them: GCC 10 and
  // older do not look ahead in the class there.
  // Lookups call the hasher and the key equality; they are noexcept exactly
  // when neither can throw (see detail/nothrow_call.hpp).
  template <typename K>
  static constexpr bool lookup_cannot_throw = nothrow_unary_call_v<const Hash, const K&> &&
                                              nothrow_binary_call_v<const KeyEqual, const Key&, const K&>;
  static constexpr bool hash_cannot_throw = nothrow_unary_call_v<const Hash, const Key&>;

  /// Empty, with the given key equality and hasher, or value-initialized ones
  /// for `value_initialized_functor_t`. Stores nothing to the slots outside
  /// constant evaluation.
  template <typename E, typename H>
  constexpr chained_table(E&& equal, H&& hasher) noexcept(
      std::is_nothrow_constructible_v<ebo_pair<KeyEqual, size_type>, E&&, size_type> &&
      std::is_nothrow_constructible_v<ebo_pair<Hash, chains>, H&&>)
      : key_equal_size(std::forward<E>(equal), size_type{0}), hash_index(std::forward<H>(hasher)) {
    if (in_constant_evaluation()) {
      zero_for_constant_init(storage);
    }
  }
  ~chained_table() = default;
  chained_table(const chained_table&) = delete;
  chained_table& operator=(const chained_table&) = delete;
  chained_table(chained_table&&) = delete;
  chained_table& operator=(chained_table&&) = delete;

  chains& index() noexcept { return hash_index.value; }
  const chains& index() const noexcept { return hash_index.value; }

  Value* slot_value(size_type slot) noexcept { return storage.items[slot].ptr(); }
  const Value* slot_value(size_type slot) const noexcept { return storage.items[slot].ptr(); }

  void clear() noexcept {
    // One at a time, as erase does: a destructor may look up or erase the
    // elements still here.
    for (size_type bucket = 0; bucket < bucket_count; ++bucket) {
      link* const head = index().head(bucket);
      while (*head != link::none) {
        destroy_at(head);
      }
    }
  }

  // Makes the container empty without destroying anything, and says which slots
  // still hold an element. The caller destroys those (detail/destroy_except.hpp
  // says why in this order).
  typename chains::live_set forget_all() noexcept {
    const typename chains::live_set held = index().live();
    index().reset();
    key_equal_size.value = 0;
    return held;
  }
  void destroy_slots(const typename chains::live_set& held) noexcept {
    METL_DETAIL_RUNS(code, *this, removed)
    for (size_type i = held.find_next_set(0); i < slot_count; i = held.find_next_set(i + 1)) {
      slot_value(i)->~Value();
    }
  }

  // The rest of a swap, once the elements in the slots both use are exchanged:
  // moves each other element across, then exchanges everything else. Until those
  // slots are done each index still describes its own elements, so if a throw
  // ends an element early and its destructor looks here, it finds live ones only.
  template <bool Nothrow>
  void swap_rest(chained_table& other) noexcept(Nothrow) {
    METL_DETAIL_RUNS(code, *this, any)
    METL_DETAIL_RUNS(other_code, other, any)
    using std::swap;
    for (size_type i = 0; i < slot_count; ++i) {
      const bool mine = index().is_live(i);
      if (mine != other.index().is_live(i)) {
        chained_table& from = mine ? *this : other;
        chained_table& to = mine ? other : *this;
        // Built before either side changes, so a throwing move leaves this slot
        // as it was.
        ::new (to.storage.items[i].addr()) Value(static_cast<Value&&>(*from.slot_value(i)));
        from.index().set_live(i, false);
        to.index().set_live(i, true);
        from.slot_value(i)->~Value();
      }
    }
    swap(hash_index.functor(), other.hash_index.functor());
    swap(key_equal_size.functor(), other.key_equal_size.functor());
    index().swap_chains(other.index());
    swap(key_equal_size.value, other.key_equal_size.value);
  }

  // Mixed, because the bucket comes from the low bits only and an identity hash
  // of strided keys would put them all in a few buckets.
  template <typename K>
  size_type mixed_hash(const K& key) const noexcept(lookup_cannot_throw<K>) {
    METL_DETAIL_READS(seen, *this)
    const size_type result = hash_mix(hash_key(hash_index.functor(), key));
    METL_DETAIL_READ(seen, *this)
    return result;
  }

  // Whether the element in a slot has this key. Not a lambda: MSVC 19.29 does not
  // find K in a lambda's noexcept-specifier.
  template <typename K>
  struct has_key {
    const chained_table* table;
    const K* key;

    METL_NODISCARD bool operator()(size_type slot) const noexcept(lookup_cannot_throw<K>) {
      METL_DETAIL_READS(seen, *table)
      const bool result =
          static_cast<bool>(table->key_equal_size.functor()(KeyOf{}(table->slot_value(slot)), *key));
      METL_DETAIL_READ(seen, *table)
      return result;
    }
  };

  template <typename K>
  size_type find_slot(const K& key, size_type hash) const noexcept(lookup_cannot_throw<K>) {
    return index().find(hash, has_key<K>{this, detail::addressof(key)});
  }

  template <typename K>
  size_type find_existing_index(const K& key) const noexcept(lookup_cannot_throw<K>) {
    return find_slot(key, mixed_hash(key));
  }

  template <typename K>
  link* find_link(const K& key) noexcept(lookup_cannot_throw<K>) {
    return index().find_link(mixed_hash(key), has_key<K>{this, detail::addressof(key)});
  }

  // The link that leads to a live slot, for erase(iterator). That one is
  // noexcept, so a hasher that throws is answered by looking through every chain.
  link* link_to(size_type slot) noexcept {
#if !METL_NO_EXCEPTIONS
    if constexpr (!hash_cannot_throw) {
      try {
        return index().link_to(slot, mixed_hash(KeyOf{}(slot_value(slot))));
      } catch (...) {
        return index().link_to(slot);
      }
    } else
#endif
    {
      return index().link_to(slot, mixed_hash(KeyOf{}(slot_value(slot))));
    }
  }

  // The element leaves the container before its destructor runs, so a destructor
  // that erases from this container sees it gone. It must not insert: the slot
  // being destroyed is the next one handed out.
  void destroy_at(link* at) noexcept {
    METL_DETAIL_REMOVES(*this)
    METL_DETAIL_RUNS(code, *this, removed)
    const size_type slot = index().detach(at);
    --key_equal_size.value;
    slot_value(slot)->~Value();
  }

  slot_array<storage_for<Value>, slot_count> storage;
  // Each functor shares a member with other state, so an empty one takes no room
  // (detail/ebo_pair.hpp, #318). Two pairs rather than one class with both
  // functors as bases: MSVC lays out only the first of several empty bases
  // without room.
  ebo_pair<KeyEqual, size_type> key_equal_size;
  ebo_pair<Hash, chains> hash_index;
  METL_DETAIL_IN_USE_MEMBER
};

}  // namespace detail
METL_DETAIL_ABI_END
}  // namespace metl
