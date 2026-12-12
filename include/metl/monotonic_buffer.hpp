#pragma once

/// @file
/// @brief Progress guarantees for `metl::monotonic_buffer` (docs/SCOPE.md section 1).
///
///   | Operation | Guarantee |
///   |-----------|-----------|
///   | `allocate`, `try_emplace`, `emplace` | wait-free, bounded |
///   | `reset`, `used`, `remaining` | wait-free, bounded |
///
/// An allocation is an alignment round-up and a pointer bump, so it costs the same
/// whether the buffer is empty or nearly full, and a full buffer refuses rather
/// than searching for a fit. There is no free list, so there is nothing to walk.
///
/// `reset` is a single assignment because this buffer **does not run destructors**
/// -- that is the difference between it and `metl::arena_allocator`, whose `rewind`
/// does and is bounded accordingly.
///
/// Single-threaded: this type does not synchronise.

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

/// @brief Fixed-capacity monotonic (bump-pointer) allocator with no per-object free.
///
/// Backed by an inline byte buffer of @c Capacity bytes; performs NO dynamic heap
/// allocation. Storage is only reclaimed all at once via `reset`; individual
/// allocations are never freed. Bounds checks are overflow-safe.
///
/// @tparam Capacity Backing storage size in bytes.
/// @warning NOT thread-safe: `allocate`/`reset` mutate a shared offset without
///          synchronization. Use from a single thread and never from an ISR.
template <std::size_t Capacity>
class monotonic_buffer {
 public:
  using size_type = std::size_t;

  /// @brief Construct an empty buffer with all storage available.
#if METL_DETAIL_LAZY_CONSTANT_INIT
  // Zeroes the buffer only during constant evaluation: a local one costs no
  // `Capacity` stores, and a namespace-scope one still lands in .bss (#628).
  constexpr monotonic_buffer() noexcept : offset_(0) { detail::zero_for_constant_init(storage_); }
#else
  // C++17 must initialize every member of a constexpr constructor up front.
  constexpr monotonic_buffer() noexcept : offset_(0), storage_{} {}
#endif

  /// Not copyable or movable: every pointer handed out points into this
  /// buffer's storage, so a copy of the bytes would leave those pointers
  /// tracked by neither buffer. Keep one buffer and pass it by reference.
  ~monotonic_buffer() = default;
  monotonic_buffer(const monotonic_buffer&) = delete;
  monotonic_buffer& operator=(const monotonic_buffer&) = delete;
  monotonic_buffer(monotonic_buffer&&) = delete;
  monotonic_buffer& operator=(monotonic_buffer&&) = delete;

  /// @brief Allocate a raw, uninitialized, aligned block by bumping the offset.
  /// @param bytes Number of bytes to allocate; a request of 0 returns null.
  /// @param alignment Required alignment: a power of two (checked by `METL_HARDEN`).
  /// @return Pointer to the block, or null if the buffer lacks space (no throw).
  METL_NODISCARD void* try_allocate(size_type bytes,
                                    size_type alignment = alignof(std::max_align_t)) noexcept {
    // As arena_allocator: a non-power-of-two alignment makes align_up return a
    // misaligned pointer, so this is a memory-safety floor.
    // Named first: inside METL_HARDEN's `!(expr)` the conjunction is a
    // readability-simplify-boolean-expr finding.
    const bool power_of_two = alignment != 0 && (alignment & (alignment - 1)) == 0;
    METL_HARDEN(power_of_two);
    if (bytes == 0) {
      return nullptr;
    }

    const std::uintptr_t base = reinterpret_cast<std::uintptr_t>(&storage_[0]);
    const std::uintptr_t current = base + offset_;
    const std::uintptr_t aligned = align_up(current, alignment);
    const size_type padding = static_cast<size_type>(aligned - current);

    if (padding > remaining() || bytes > (remaining() - padding)) {
      return nullptr;
    }

    offset_ += padding;
    // Pointer arithmetic, not `&storage_[offset_]`: the check above bounds
    // offset_ + bytes by Capacity, but GCC 15+ -Warray-bounds analyses the
    // refused path too and reports the subscript there.
    void* result = storage_ + offset_;
    offset_ += bytes;
    return result;
  }

  /// @brief Like `try_allocate`, but asserts that the allocation succeeds.
  /// @return Pointer to the block (never null on success).
  /// @pre `bytes > 0`, and the buffer has room for `bytes` at `alignment`.
  METL_NODISCARD void* allocate(size_type bytes, size_type alignment = alignof(std::max_align_t)) noexcept {
    void* memory = try_allocate(bytes, alignment);
    METL_ASSERT(memory != nullptr);
    return memory;
  }

  /// @brief Allocate uninitialized storage for @c count objects of type @c T.
  ///
  /// Counts, where `try_allocate` takes bytes: the name says which. The size is
  /// checked before `sizeof(T) * count` is formed, so a huge count cannot wrap
  /// into a small request that fits.
  /// @tparam T Object type. The block is aligned to `alignof(T)`, as
  ///         `try_allocate` aligns to any power of two.
  /// @param count Number of contiguous @c T objects; 0 returns null.
  /// @return Pointer to the storage, or null on overflow or insufficient space.
  template <typename T>
  METL_NODISCARD T* try_allocate_n(size_type count) noexcept {
    // Rejected before sizeof(T) * count is formed; sizeof(T) >= 1.
    if (count == 0 || count > static_cast<size_type>(-1) / sizeof(T)) {
      return nullptr;
    }
    return static_cast<T*>(try_allocate(sizeof(T) * count, alignof(T)));
  }

  /// @brief Construct a @c T in the buffer (its destructor is NOT tracked or run).
  /// @tparam T Object type to construct; its alignment must not exceed max alignment.
  /// @return Pointer to the constructed object, or null if out of space.
  /// @note If T's constructor throws, the exception propagates and the bytes it
  ///       was given stay used until `reset`, as std::pmr::monotonic_buffer_resource
  ///       keeps them: a monotonic buffer never releases one allocation alone.
  template <typename T, typename... Args>
  METL_NODISCARD T* try_emplace(Args&&... args) {
    static_assert(alignof(T) <= alignof(std::max_align_t),
                  "type alignment exceeds monotonic_buffer maximum alignment");

    void* memory = try_allocate(sizeof(T), alignof(T));
    if (memory == nullptr) {
      return nullptr;
    }

    return ::new (memory) T(std::forward<Args>(args)...);
  }

  /// @brief Like `try_emplace`, but asserts that the allocation succeeds.
  /// @tparam T Object type to construct.
  /// @return Pointer to the constructed object (never null on success).
  /// @pre The buffer must have enough space to hold a @c T.
  template <typename T, typename... Args>
  METL_NODISCARD T* emplace(Args&&... args) {
    T* object = try_emplace<T>(std::forward<Args>(args)...);
    METL_ASSERT(object != nullptr);
    return object;
  }

  /// @brief Release all storage at once (does NOT run any object destructors).
  void reset() noexcept { offset_ = 0; }

  /// @brief Total backing capacity in bytes.
  METL_NODISCARD constexpr size_type capacity() const noexcept { return Capacity; }
  /// @brief Bytes currently consumed, including alignment padding.
  METL_NODISCARD constexpr size_type used() const noexcept { return offset_; }
  /// @brief Bytes still available for allocation.
  METL_NODISCARD constexpr size_type remaining() const noexcept { return Capacity - offset_; }
  /// @brief True if nothing has been allocated since construction or `reset`.
  METL_NODISCARD constexpr bool empty() const noexcept { return offset_ == 0; }

 private:
  // `alignment` is a power of two: allocate HARDENs it before calling.
  static constexpr std::uintptr_t align_up(std::uintptr_t value, size_type alignment) noexcept {
    return (value + (alignment - 1)) & ~(alignment - 1);
  }

  size_type offset_;
#if METL_DETAIL_LAZY_CONSTANT_INIT
  // Capacity >= 1 here: a zero-byte buffer is the specialisation below.
  detail::max_aligned_bytes<Capacity> storage_;
#else
  alignas(std::max_align_t) unsigned char storage_[Capacity];
#endif
};

// A buffer of no bytes (#696). It holds nothing at all, so it is an empty
// class, where the general one above would keep one aligned byte and its
// offset. Every allocation fails, as on a full buffer; a bad alignment still
// trips the same always-on check.
// NOLINTBEGIN(readability-convert-member-functions-to-static)
// Members stay non-static so this class's interface is exactly the general
// one's: the same calls, and the same member-pointer types in generic code.
template <>
class monotonic_buffer<0> {
 public:
  using size_type = std::size_t;

  constexpr monotonic_buffer() noexcept = default;

  /// Not copyable or movable, as the general buffer.
  ~monotonic_buffer() = default;
  monotonic_buffer(const monotonic_buffer&) = delete;
  monotonic_buffer& operator=(const monotonic_buffer&) = delete;
  monotonic_buffer(monotonic_buffer&&) = delete;
  monotonic_buffer& operator=(monotonic_buffer&&) = delete;

  METL_NODISCARD void* try_allocate(size_type /*bytes*/,
                                    size_type alignment = alignof(std::max_align_t)) noexcept {
    const bool power_of_two = alignment != 0 && (alignment & (alignment - 1)) == 0;
    METL_HARDEN(power_of_two);
    return nullptr;
  }

  METL_NODISCARD void* allocate(size_type bytes, size_type alignment = alignof(std::max_align_t)) noexcept {
    void* memory = try_allocate(bytes, alignment);
    METL_ASSERT(memory != nullptr);
    return memory;
  }

  template <typename T>
  METL_NODISCARD T* try_allocate_n(size_type /*count*/) noexcept {
    return nullptr;
  }

  template <typename T, typename... Args>
  METL_NODISCARD T* try_emplace(Args&&... /*args*/) noexcept {
    static_assert(alignof(T) <= alignof(std::max_align_t),
                  "type alignment exceeds monotonic_buffer maximum alignment");
    return nullptr;
  }

  template <typename T, typename... Args>
  METL_NODISCARD T* emplace(Args&&... args) {
    T* object = try_emplace<T>(std::forward<Args>(args)...);
    METL_ASSERT(object != nullptr);
    return object;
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
