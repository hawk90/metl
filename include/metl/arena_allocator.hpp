#pragma once

/// @file
/// @brief Progress guarantees for `metl::arena_allocator` (docs/SCOPE.md section 1).
///
///   | Operation | Guarantee |
///   |-----------|-----------|
///   | `allocate`, `try_emplace`, `emplace`, `mark` | wait-free, bounded |
///   | `rewind`, `reset` | wait-free, bounded by the records above the mark |
///   | destructor | wait-free, bounded by every remaining record |
///
/// An allocation is a pointer bump plus one fixed-size record write, so its cost
/// does not depend on how much is already allocated. `rewind` walks those records
/// in LIFO order and runs each object's destructor, so its bound is the number of
/// live records -- at most `Capacity / sizeof(allocation_record)` -- multiplied by
/// whatever `~T()` costs. `reset` is `rewind(mark_type{0})` and has the same bound.
///
/// Single-threaded: none of these operations synchronise, so the guarantees hold
/// per thread and the type is not for ISR-shared use without an external lock.

#include "metl/compiler.hpp"
#include "metl/config.hpp"
#include "metl/detail/constant_init.hpp"

#include <cstddef>
#include <cstdint>
#include <new>
#include <type_traits>
#include <utility>

namespace metl {
METL_DETAIL_ABI_BEGIN

/// @brief Fixed-capacity LIFO arena allocator with rewind and object destruction.
///
/// Backed by an inline byte buffer of @c Capacity bytes; performs NO dynamic heap
/// allocation. Each allocation records enough metadata to unwind in LIFO order via
/// `mark`/`rewind`, running destructors for objects created through `try_emplace`.
///
/// @par Reference invalidation
/// Objects never move: an allocation invalidates nothing. `rewind(m)` ends
/// every object allocated after the mark `m`, and `reset` ends all of them;
/// pointers to objects allocated before `m` stay valid.
///
/// @tparam Capacity Backing storage size in bytes.
/// @warning NOT thread-safe: all operations mutate a shared offset without
///          synchronization. Use from a single thread and never from an ISR.
template <std::size_t Capacity>
class arena_allocator {
 public:
  using size_type = std::size_t;

  /// @brief Opaque savepoint capturing the arena offset for a later `rewind`.
  struct mark_type {
    size_type offset;
  };

  /// @brief Construct an empty arena with all storage available.
#if METL_DETAIL_LAZY_CONSTANT_INIT
  // Zeroes the buffer only during constant evaluation: a local one costs no
  // `Capacity` stores, and a namespace-scope one still lands in .bss (#628).
  constexpr arena_allocator() noexcept : offset_(0) { detail::zero_for_constant_init(storage_); }
#else
  // C++17 must initialize every member of a constexpr constructor up front.
  constexpr arena_allocator() noexcept : offset_(0), storage_{} {}
#endif

  /// @brief Destroys every object still in the arena (`reset()`), newest first,
  ///        so an owning `T` created by `try_emplace` does not leak when the
  ///        caller never resets.
  /// @note Never trivial, unlike `object_pool` and `handle_pool`: the arena's
  ///       type does not say what it holds, only its records do, so a
  ///       namespace-scope arena always registers this destructor (#271).
  ~arena_allocator() { reset(); }

  // Not copyable or movable. The destroy records point into this object's own
  // storage, so a copy carried live objects' records into a second arena and
  // each reset() ran the same destructors again -- object_pool, handle_pool and
  // the queues delete these for the same reason.
  arena_allocator(const arena_allocator&) = delete;
  arena_allocator& operator=(const arena_allocator&) = delete;
  arena_allocator(arena_allocator&&) = delete;
  arena_allocator& operator=(arena_allocator&&) = delete;

  /// @brief Capture the current allocation position for a later `rewind`.
  /// @return A savepoint referring to the current top of the arena.
  METL_NODISCARD mark_type mark() const noexcept { return mark_type{offset_}; }

  /// @brief Allocate a raw, uninitialized, aligned block from the arena.
  ///
  /// Every successful allocation pushes a record so `rewind` can always walk back
  /// through allocations in LIFO order. Raw allocations carry no destructor, so
  /// rewind only unwinds offsets for them. This keeps rewind safe even when raw
  /// `try_allocate` is interleaved with `try_emplace`.
  ///
  /// @param bytes Number of bytes to allocate; a request of 0 returns null.
  /// @param alignment Required alignment: a power of two (checked by `METL_HARDEN`).
  /// @return Pointer to the block, or null if the arena lacks space (no throw).
  METL_NODISCARD void* try_allocate(size_type bytes,
                                    size_type alignment = alignof(std::max_align_t)) noexcept {
    return allocate_impl(bytes, alignment, nullptr);
  }

  /// @brief Like `try_allocate`, but asserts that the allocation succeeds.
  /// @return Pointer to the block (never null on success).
  /// @pre `bytes > 0`, and the arena has room for `bytes` at `alignment`.
  METL_NODISCARD void* allocate(size_type bytes, size_type alignment = alignof(std::max_align_t)) noexcept {
    void* memory = try_allocate(bytes, alignment);
    METL_ASSERT(memory != nullptr);
    return memory;
  }

  /// @brief Construct a @c T in the arena, registering its destructor for `rewind`.
  /// @tparam T Object type to construct; its alignment must not exceed max alignment.
  /// @return Pointer to the constructed object, or null if the arena is out of space.
  /// @note If T's constructor throws, the exception propagates and nothing is
  ///       destroyed; the bytes, with their record, stay used until a `rewind`
  ///       past them or `reset`, which then run no destructor for them.
  /// @note T's constructor may call `rewind` or `reset` on this arena: as
  ///       from a destructor (see `rewind`), the walk stops at the object
  ///       being built, which keeps its storage and everything below it.
  /// @note Destructors run in reverse ALLOCATION order. If T's constructor
  ///       allocates from this arena, those allocations come after T's own, so
  ///       `rewind` destroys them before `~T()` runs: T's destructor must not
  ///       use objects its constructor placed in the same arena.
  template <typename T, typename... Args>
  METL_NODISCARD T* try_emplace(Args&&... args) {
    static_assert(alignof(T) <= alignof(std::max_align_t),
                  "type alignment exceeds arena_allocator maximum alignment");

    if constexpr (sizeof(T) + sizeof(allocation_record) > Capacity) {
      // Never fits, at any offset. Said here rather than found at run time:
      // the path that builds T and stores its record would then be compiled
      // for an object larger than the arena, which GCC reports as out of
      // bounds (-Warray-bounds) although it never runs.
      ((void)args, ...);
      return nullptr;
    } else {
      // Reserve the slot WITHOUT registering the destructor yet. If we committed
      // the destroy record up front and T's constructor then threw, `rewind`/
      // `reset` would later invoke ~T() on never-constructed storage (UB). Only
      // after construction succeeds do we patch the record's destroy pointer in.
      void* memory = allocate_impl(sizeof(T), alignof(T), nullptr);
      if (memory == nullptr) {
        return nullptr;
      }
      // Where this allocation's record ends, captured now: T's constructor may
      // allocate from this arena too, and then `offset_` names the newest of
      // those records, not this one.
      const size_type record_end = offset_;

      // Busy while T's constructor runs, as while a destructor does: a rewind
      // or reset from the constructor stops at this record, so the storage
      // under the object being built is not handed out again (#745).
      allocation_record record = load_record(record_end);
      const size_type payload = record.payload_offset;
      record.payload_offset = busy;
      store_record(record_end, record);
      unmark_on_unwind unmark{this, record_end, payload};

      T* object = ::new (memory) T(std::forward<Args>(args)...);

      // Construction succeeded: register the destructor on this allocation's own
      // record. A throwing constructor never reaches here, so no record ever
      // points at unconstructed storage.
      unmark.dismiss();
      record = load_record(record_end);
      record.payload_offset = payload;
      record.destroy = &destroy_object<T>;
      store_record(record_end, record);
      return object;
    }
  }

  /// @brief Like `try_emplace`, but asserts that the allocation succeeds.
  /// @tparam T Object type to construct.
  /// @return Pointer to the constructed object (never null on success).
  /// @pre The arena must have enough space to hold a @c T.
  template <typename T, typename... Args>
  METL_NODISCARD T* emplace(Args&&... args) {
    T* object = try_emplace<T>(std::forward<Args>(args)...);
    METL_ASSERT(object != nullptr);
    return object;
  }

  /// @brief Roll the arena back to a savepoint, destroying objects created after it.
  ///
  /// Walks allocation records in LIFO order, running the destructor of each object
  /// created via `try_emplace`/`emplace` before releasing its space.
  ///
  /// @param target A savepoint previously returned by `mark`.
  /// @pre @c target must refer to a position at or below the current top.
  /// @pre @c target has not been invalidated: no `rewind` or `reset` since the
  ///      `mark` call has taken the arena below @c target. After such a rollback
  ///      the offset may not be a record boundary any more. Checked by
  ///      `METL_HARDEN`, at every hardening level: the walk stops at a record that straddles @c target
  ///      before it destroys or releases anything at or below it.
  /// @note A destructor run by `rewind` may call back into this arena. A
  ///       nested `rewind` or `reset` stops at the object being destroyed: it
  ///       does not destroy it again, and leaves it and everything below it
  ///       allocated, so `used()` stays above the nested target. An object the
  ///       destructor allocates lands above it, and is destroyed and released
  ///       before it. The object's own storage is released only after its
  ///       destructor returns, so nothing is built over a live object (#572).
  void rewind(mark_type target) noexcept {
    METL_ASSERT(target.offset <= offset_);
    while (offset_ > target.offset) {
      allocation_record record = load_record(offset_);
      // A record that starts below the target means the target is not a
      // record boundary: the mark was invalidated (#637).
      METL_HARDEN(record.previous_offset >= target.offset);
      if (record.destroy != nullptr) {
        // Mark the record as being destroyed before the destructor runs. The
        // destructor may rewind this arena itself, which must neither destroy
        // the object a second time (#312) nor release the storage under it
        // (#572): a nested walk that meets the mark stops there.
        const size_type at = offset_;
        const destroy_fn_t destroy = record.destroy;
        const size_type payload = record.payload_offset;
        record.destroy = nullptr;
        record.payload_offset = busy;
        store_record(at, record);
        destroy(&storage_[payload]);
        // What the destructor allocated lies above the record: destroy and
        // release that first, then this object's storage.
        rewind(mark_type{at});
        offset_ = record.previous_offset;
        continue;
      }
      if (record.payload_offset == busy) {
        // An enclosing walk is running this record's destructor, and releases
        // its storage once that returns.
        return;
      }
      offset_ = record.previous_offset;
    }
  }

  /// @brief Destroy all objects and release all storage back to empty.
  void reset() noexcept { rewind(mark_type{0}); }

  /// @brief Total backing capacity in bytes.
  METL_NODISCARD constexpr size_type capacity() const noexcept { return Capacity; }
  /// @brief Bytes currently consumed (payloads, padding, and records).
  METL_NODISCARD constexpr size_type used() const noexcept { return offset_; }
  /// @brief Bytes still available for allocation.
  METL_NODISCARD constexpr size_type remaining() const noexcept { return Capacity - offset_; }
  /// @brief True if no allocations are currently live.
  METL_NODISCARD constexpr bool empty() const noexcept { return offset_ == 0; }

 private:
  using destroy_fn_t = void (*)(void*) noexcept;

  struct allocation_record {
    size_type previous_offset;
    size_type payload_offset;
    destroy_fn_t destroy;
  };

  // `payload_offset` of a record whose object is being built or destroyed. No
  // payload can start there: every payload lies inside the storage, below
  // Capacity.
  static constexpr size_type busy = static_cast<size_type>(-1);

  // Gives a record marked busy for its constructor its payload back if that
  // constructor exits by an exception; the record stays, raw.
  class unmark_on_unwind {
   public:
    unmark_on_unwind(arena_allocator* arena, size_type at, size_type payload) noexcept
        : arena_(arena), at_(at), payload_(payload) {}
    unmark_on_unwind(const unmark_on_unwind&) = delete;
    unmark_on_unwind& operator=(const unmark_on_unwind&) = delete;
    unmark_on_unwind(unmark_on_unwind&&) = delete;
    unmark_on_unwind& operator=(unmark_on_unwind&&) = delete;
    ~unmark_on_unwind() {
      if (arena_ != nullptr) {
        allocation_record record = arena_->load_record(at_);
        record.payload_offset = payload_;
        arena_->store_record(at_, record);
      }
    }
    void dismiss() noexcept { arena_ = nullptr; }

   private:
    arena_allocator* arena_;
    size_type at_;
    size_type payload_;
  };

  // `memory` points at the record's payload bytes, not at the T built there.
  template <typename T>
  static void destroy_object(void* memory) noexcept {
    std::launder(static_cast<T*>(memory))->~T();
  }

  // `alignment` is a power of two: allocate_impl HARDENs it before calling.
  static constexpr std::uintptr_t align_up(std::uintptr_t value, size_type alignment) noexcept {
    return (value + (alignment - 1)) & ~(alignment - 1);
  }

  void* allocate_impl(size_type bytes, size_type alignment, destroy_fn_t destroy) noexcept {
    // `align_up`'s bitmask arithmetic is only correct for a power-of-two
    // alignment; a non-power-of-two `alignment` (only reachable via the runtime
    // `try_allocate(bytes, alignment)` overload) would silently corrupt the offset
    // and hand back overlapping/out-of-bounds allocations. Always-on hard guard
    // so this memory-safety floor survives METL_HARDENING_NONE. Checked before
    // the size, as monotonic_buffer checks it: a bad alignment is a caller bug
    // whatever the size, and an empty request must not hide it.
    METL_HARDEN(alignment != 0 && (alignment & (alignment - 1)) == 0);
    if (bytes == 0) {
      return nullptr;
    }
    const std::uintptr_t base = reinterpret_cast<std::uintptr_t>(&storage_[0]);
    const std::uintptr_t current = base + offset_;
    const std::uintptr_t aligned = align_up(current, alignment);
    const size_type padding = static_cast<size_type>(aligned - current);

    // Overflow-safe bounds check. Computing `padding + bytes + sizeof(record)`
    // up front can wrap size_type for a huge `bytes`, yielding a small total
    // that slips past the bound and overruns the arena. Instead subtract each
    // component from the remaining space (which never underflows because each
    // step is guarded), so no addition can overflow before the check.
    const size_type space = remaining();
    if (padding > space) {
      return nullptr;
    }
    size_type left = space - padding;
    if (bytes > left) {
      return nullptr;
    }
    left -= bytes;
    if (sizeof(allocation_record) > left) {
      return nullptr;
    }

    // Safe now: padding + bytes + sizeof(record) <= space <= Capacity.
    const size_type total_bytes = padding + bytes + sizeof(allocation_record);

    const size_type previous_offset = offset_;
    const size_type payload_offset = previous_offset + padding;
    const size_type next_offset = previous_offset + total_bytes;

    store_record(next_offset, allocation_record{previous_offset, payload_offset, destroy});
    offset_ = next_offset;
    return &storage_[payload_offset];
  }

  void store_record(size_type end_offset, const allocation_record& record) noexcept {
    const unsigned char* source = reinterpret_cast<const unsigned char*>(&record);
    unsigned char* destination = &storage_[end_offset - sizeof(allocation_record)];
    for (size_type i = 0; i < sizeof(allocation_record); ++i) {
      destination[i] = source[i];
    }
  }

  allocation_record load_record(size_type end_offset) const noexcept {
    allocation_record record{};
    const unsigned char* source = &storage_[end_offset - sizeof(allocation_record)];
    unsigned char* destination = reinterpret_cast<unsigned char*>(&record);
    for (size_type i = 0; i < sizeof(allocation_record); ++i) {
      destination[i] = source[i];
    }
    return record;
  }

  size_type offset_;
#if METL_DETAIL_LAZY_CONSTANT_INIT
  // Capacity >= 1 here: a zero-byte arena is the specialisation below.
  detail::max_aligned_bytes<Capacity> storage_;
#else
  alignas(std::max_align_t) unsigned char storage_[Capacity];
#endif
};

// An arena of no bytes (#696). It holds nothing at all, so it is an empty
// class, where the general one above would keep one aligned byte and its
// offset. Every allocation fails, as on a full arena; a bad alignment still
// trips the same always-on check.
// NOLINTBEGIN(readability-convert-member-functions-to-static)
// Members stay non-static so this class's interface is exactly the general
// one's: the same calls, and the same member-pointer types in generic code.
template <>
class arena_allocator<0> {
 public:
  using size_type = std::size_t;

  struct mark_type {
    size_type offset;
  };

  constexpr arena_allocator() noexcept = default;
  ~arena_allocator() = default;

  arena_allocator(const arena_allocator&) = delete;
  arena_allocator& operator=(const arena_allocator&) = delete;
  arena_allocator(arena_allocator&&) = delete;
  arena_allocator& operator=(arena_allocator&&) = delete;

  METL_NODISCARD mark_type mark() const noexcept { return mark_type{0}; }

  METL_NODISCARD void* try_allocate(size_type /*bytes*/,
                                    size_type alignment = alignof(std::max_align_t)) noexcept {
    // Named first, as monotonic_buffer does: inside METL_HARDEN's `!(expr)` the
    // conjunction is a readability-simplify-boolean-expr finding.
    const bool power_of_two = alignment != 0 && (alignment & (alignment - 1)) == 0;
    METL_HARDEN(power_of_two);
    return nullptr;
  }

  METL_NODISCARD void* allocate(size_type bytes, size_type alignment = alignof(std::max_align_t)) noexcept {
    void* memory = try_allocate(bytes, alignment);
    METL_ASSERT(memory != nullptr);
    return memory;
  }

  template <typename T, typename... Args>
  METL_NODISCARD T* try_emplace(Args&&... /*args*/) noexcept {
    static_assert(alignof(T) <= alignof(std::max_align_t),
                  "type alignment exceeds arena_allocator maximum alignment");
    return nullptr;
  }

  template <typename T, typename... Args>
  METL_NODISCARD T* emplace(Args&&... args) {
    T* object = try_emplace<T>(std::forward<Args>(args)...);
    METL_ASSERT(object != nullptr);
    return object;
  }

  void rewind(mark_type target) noexcept {
    METL_ASSERT(target.offset == 0);
    (void)target;
  }
  void reset() noexcept {}

  METL_NODISCARD constexpr size_type capacity() const noexcept { return 0; }
  METL_NODISCARD constexpr size_type used() const noexcept { return 0; }
  METL_NODISCARD constexpr size_type remaining() const noexcept { return 0; }
  METL_NODISCARD constexpr bool empty() const noexcept { return true; }
};
// NOLINTEND(readability-convert-member-functions-to-static)

METL_DETAIL_ABI_END
}  // namespace metl
