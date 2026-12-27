// The flash of each METL type alone (#917).
//
// tools/target/check_type_sizes.py compiles this file once for every block, with
// METL_SIZE_<name> defined, and compares the size of the object with
// tools/target/type_sizes.txt. A block holds what a program typically does with the
// type: put something in, look it up, take it out. It is compiled, never run.
//
// Every function gets its object by reference, so nothing is built at namespace
// scope and no call can be folded away.

#include <cstddef>
#include <cstdint>

#if defined(METL_SIZE_arena_allocator)

#include <metl/arena_allocator.hpp>

int* build(metl::arena_allocator<128>& arena, int value) {
  return arena.try_emplace<int>(value);
}
void* raw(metl::arena_allocator<128>& arena, std::size_t bytes) {
  return arena.try_allocate(bytes);
}
void drop(metl::arena_allocator<128>& arena, std::size_t bytes) {
  const auto mark = arena.mark();
  (void)arena.try_allocate(bytes);
  arena.rewind(mark);
}

#elif defined(METL_SIZE_atomic_handle)

#include <metl/atomic_handle.hpp>
#include <metl/versioned_handle.hpp>

using handle = metl::versioned_handle<struct size_tag>;
handle load(const metl::atomic_handle<handle>& cell) {
  return cell.load();
}
void store(metl::atomic_handle<handle>& cell, handle value) {
  cell.store(value);
}

#elif defined(METL_SIZE_atomic_ref)

#include <metl/atomic_ref.hpp>

std::uint32_t load(std::uint32_t& word) {
  return metl::atomic_ref<std::uint32_t>(word).load();
}
void store(std::uint32_t& word, std::uint32_t value) {
  metl::atomic_ref<std::uint32_t>(word).store(value);
}

#elif defined(METL_SIZE_bit)

#include <metl/bit.hpp>

int count(std::uint32_t word) {
  return metl::popcount(word);
}
int trailing(std::uint32_t word) {
  return metl::countr_zero(word);
}
int leading(std::uint32_t word) {
  return metl::countl_zero(word);
}

#elif defined(METL_SIZE_bitfield)

#include <metl/bitfield.hpp>

using mode = metl::bitfield<4, 3>;
std::uint32_t get(std::uint32_t word) {
  return mode::extract(word);
}
std::uint32_t set(std::uint32_t word, std::uint32_t value) {
  return mode::insert(word, value);
}

#elif defined(METL_SIZE_bitset)

#include <metl/bitset.hpp>

using flags = metl::bitset<48>;
void set(flags& bits, std::size_t at) {
  bits.set(at);
}
void reset(flags& bits, std::size_t at) {
  bits.reset(at);
}
bool test(const flags& bits, std::size_t at) {
  return bits.test(at);
}
std::size_t count(const flags& bits) {
  return bits.count();
}
std::size_t first(const flags& bits) {
  return bits.find_first_set();
}

#elif defined(METL_SIZE_coro_deadline_scheduler)

#include <metl/coro/deadline_scheduler.hpp>

using scheduler = metl::coro::deadline_scheduler<4, std::uint32_t>;
bool schedule(scheduler& tasks, void* task, scheduler::poll_type poll, std::uint32_t due) {
  return tasks.try_schedule(task, poll, due);
}
std::size_t run(scheduler& tasks, std::uint32_t now) {
  return tasks.run_due(now);
}

#elif defined(METL_SIZE_coro_protothread)

#include <metl/coro/protothread.hpp>

struct blinker : metl::coro::protothread {
  bool run(bool& led) {
    METL_PT_BEGIN();
    led = true;
    METL_PT_YIELD();
    led = false;
    METL_PT_END();
  }
};
bool run(blinker& task, bool& led) {
  return task.run(led);
}

#elif defined(METL_SIZE_coro_scheduler)

#include <metl/coro/scheduler.hpp>
#include <metl/coro/stepper.hpp>

using scheduler = metl::coro::scheduler<4>;
bool attach(scheduler& tasks, metl::coro::stepper& task) {
  return tasks.try_attach_stepper(task);
}
bool detach(scheduler& tasks, metl::coro::stepper& task) {
  return tasks.detach(task);
}
void run(scheduler& tasks) {
  (void)tasks.run_once();
}

#elif defined(METL_SIZE_coro_stepper)

#include <metl/coro/stepper.hpp>

struct counter final : metl::coro::stepper {
  int left = 3;
  metl::coro::step_result step() noexcept override {
    return --left == 0 ? metl::coro::step_result::done : metl::coro::step_result::yield;
  }
};
metl::coro::step_result step(counter& task) {
  return task.step();
}

#elif defined(METL_SIZE_crc16)

#include <metl/crc16.hpp>
#include <metl/span.hpp>

std::uint16_t checksum(metl::span<const std::uint8_t> bytes) {
  return metl::crc16(bytes);
}

#elif defined(METL_SIZE_crc32)

#include <metl/crc32.hpp>
#include <metl/span.hpp>

std::uint32_t checksum(metl::span<const std::uint8_t> bytes) {
  return metl::crc32(bytes);
}

#elif defined(METL_SIZE_crc8)

#include <metl/crc8.hpp>
#include <metl/span.hpp>

std::uint8_t checksum(metl::span<const std::uint8_t> bytes) {
  return metl::crc8(bytes);
}

#elif defined(METL_SIZE_delegate)

#include <metl/delegate.hpp>

struct motor {
  int speed;
  int faster(int by) { return speed += by; }
};
using change = metl::delegate<int(int)>;
void bind(change& on_change, motor& target) {
  on_change = change::bind<motor, &motor::faster>(target);
}
int call(const change& on_change, int by) {
  return on_change(by);
}

#elif defined(METL_SIZE_endian)

#include <metl/endian.hpp>

std::uint32_t swap(std::uint32_t word) {
  return metl::byteswap(word);
}
std::uint32_t received(std::uint32_t word) {
  return metl::from_big_endian(word);
}

#elif defined(METL_SIZE_event_dispatcher)

#include <metl/event_dispatcher.hpp>

using events = metl::event_dispatcher<void(int), 4>;
bool subscribe(events& bus, events::delegate_type listener, events::listener_id& id) {
  const auto got = bus.try_subscribe(listener);
  if (got) {
    id = *got;
  }
  return got.has_value();
}
bool unsubscribe(events& bus, events::listener_id id) {
  return bus.unsubscribe(id);
}
void dispatch(events& bus, int value) {
  bus.dispatch(value);
}

#elif defined(METL_SIZE_expected)

#include <metl/expected.hpp>

using result = metl::expected<int, std::uint8_t>;
result check(int value) {
  if (value < 0) {
    return metl::unexpected<std::uint8_t>(std::uint8_t{1});
  }
  return value;
}
int value(const result& from) {
  return *from;
}
std::uint8_t error(const result& from) {
  return from.error();
}
int fallback(const result& from) {
  return from.value_or(-1);
}

#elif defined(METL_SIZE_fixed_deque)

#include <metl/fixed_deque.hpp>

using deque = metl::fixed_deque<int, 8>;
void back(deque& items, int value) {
  items.push_back(value);
}
bool front(deque& items, int value) {
  return items.try_push_front(value);
}
int take(deque& items) {
  const int value = items.front();
  items.pop_front();
  return value;
}
int at(const deque& items, std::size_t index) {
  return items[index];
}

#elif defined(METL_SIZE_fixed_function)

#include <metl/fixed_function.hpp>

using function = metl::fixed_function<int(int), 16>;
void bind(function& to, int offset) {
  to = [offset](int value) { return value + offset; };
}
int call(function& from, int value) {
  return from(value);
}

#elif defined(METL_SIZE_fixed_priority_queue)

#include <metl/fixed_priority_queue.hpp>

using queue = metl::fixed_priority_queue<int, 8>;
bool push(queue& items, int value) {
  return items.try_push(value);
}
int take(queue& items) {
  const int value = items.top();
  items.pop();
  return value;
}

#elif defined(METL_SIZE_fixed_queue)

#include <metl/fixed_queue.hpp>

using queue = metl::fixed_queue<int, 8>;
void push(queue& items, int value) {
  items.push(value);
}
bool try_push(queue& items, int value) {
  return items.try_push(value);
}
int take(queue& items) {
  const int value = items.front();
  items.pop();
  return value;
}

#elif defined(METL_SIZE_fixed_stack)

#include <metl/fixed_stack.hpp>

using stack = metl::fixed_stack<int, 8>;
void push(stack& items, int value) {
  items.push(value);
}
bool try_push(stack& items, int value) {
  return items.try_push(value);
}
int take(stack& items) {
  const int value = items.top();
  items.pop();
  return value;
}

#elif defined(METL_SIZE_fixed_string)

#include <metl/fixed_string.hpp>

using text = metl::fixed_string<16>;
bool append(text& to, const char* from) {
  return to.try_append(from);
}
void push(text& to, char letter) {
  to.push_back(letter);
}
char at(const text& from, std::size_t index) {
  return from[index];
}
bool same(const text& left, const text& right) {
  return left == right;
}

#elif defined(METL_SIZE_fixed_vector)

#include <metl/fixed_vector.hpp>

using vector = metl::fixed_vector<int, 8>;
void push(vector& items, int value) {
  items.push_back(value);
}
bool try_push(vector& items, int value) {
  return items.try_push_back(value);
}
int at(const vector& items, std::size_t index) {
  return items[index];
}
void erase(vector& items, std::size_t index) {
  items.erase(items.begin() + static_cast<vector::difference_type>(index));
}

#elif defined(METL_SIZE_flat_map)

#include <metl/flat_map.hpp>

using map = metl::flat_map<int, int, 8>;
bool insert(map& items, int key, int value) {
  return items.try_emplace(key, value).second;
}
const int* find(const map& items, int key) {
  return items.find_value(key);
}
bool erase(map& items, int key) {
  return items.erase(key) != 0;
}

#elif defined(METL_SIZE_flat_set)

#include <metl/flat_set.hpp>

using set = metl::flat_set<int, 8>;
bool insert(set& items, int key) {
  return items.try_emplace(key).second;
}
bool contains(const set& items, int key) {
  return items.contains(key);
}
bool erase(set& items, int key) {
  return items.erase(key) != 0;
}

#elif defined(METL_SIZE_format)

#include <metl/format.hpp>
#include <metl/span.hpp>

std::size_t decimal(metl::span<char> out, std::uint32_t value) {
  return metl::format_uint(out, value).size();
}
std::size_t with_sign(metl::span<char> out, std::int32_t value) {
  return metl::format_int(out, value).size();
}
std::size_t hex(metl::span<char> out, std::uint32_t value) {
  return metl::format_hex(out, value, 8).size();
}

#elif defined(METL_SIZE_fsm)

#include <metl/fsm.hpp>

enum class state : std::uint8_t { off, on };
enum class event : std::uint8_t { press };
using machine = metl::fsm<state, event, 2>;
bool dispatch(machine& lamp, event what) {
  return lamp.dispatch(what);
}

#elif defined(METL_SIZE_function_ref)

#include <metl/function_ref.hpp>

int call(metl::function_ref<int(int)> function, int value) {
  return function(value);
}
int bind(int offset, int value) {
  const auto add = [offset](int x) { return x + offset; };
  return call(add, value);
}

#elif defined(METL_SIZE_handle_pool)

#include <metl/handle_pool.hpp>

using pool = metl::handle_pool<int, 8>;
pool::handle_type create(pool& items, int value) {
  return items.try_emplace(value);
}
int* get(pool& items, pool::handle_type handle) {
  return items.get(handle);
}
bool destroy(pool& items, pool::handle_type handle) {
  return items.destroy(handle);
}

#elif defined(METL_SIZE_hash)

#include <metl/hash.hpp>

std::uint32_t bytes(const std::uint8_t* data, std::size_t size) {
  return static_cast<std::uint32_t>(metl::fnv1a(data, size));
}

#elif defined(METL_SIZE_intrusive_forward_list)

#include <metl/intrusive_forward_list.hpp>

struct driver : metl::forward_list_hook<> {
  int id = 0;
};
using list = metl::intrusive_forward_list<driver>;
void push(list& drivers, driver& one) {
  drivers.push_front(one);
}
void erase(list& drivers, driver& one) {
  drivers.erase(one);
}
int sum(const list& drivers) {
  int total = 0;
  for (const driver& one : drivers) {
    total += one.id;
  }
  return total;
}

#elif defined(METL_SIZE_intrusive_list)

#include <metl/intrusive_list.hpp>

struct timer : metl::list_hook<> {
  int due = 0;
};
using list = metl::intrusive_list<timer>;
void push(list& timers, timer& one) {
  timers.push_back(one);
}
void erase(list& timers, timer& one) {
  timers.erase(one);
}
int sum(const list& timers) {
  int total = 0;
  for (const timer& one : timers) {
    total += one.due;
  }
  return total;
}

#elif defined(METL_SIZE_intrusive_ptr)

#include <metl/intrusive_ptr.hpp>

struct packet final : metl::intrusive_ref_counter<packet> {
  int length = 0;
};
using pointer = metl::intrusive_ptr<packet>;
void share(pointer& to, const pointer& from) {
  to = from;
}
void drop(pointer& from) {
  from.reset();
}

#elif defined(METL_SIZE_lock)

#include <metl/lock.hpp>

using counter = metl::guarded<int, metl::irq_lock>;
int add(counter& shared, int by) {
  return shared.with([by](int& value) { return value += by; });
}

#elif defined(METL_SIZE_lookup_table)

#include <metl/lookup_table.hpp>

constexpr metl::lookup_table<int, int, 4> table{{{{1, 10}, {2, 20}, {3, 30}, {4, 40}}}};
const int* find(int key) {
  return table.find_value(key);
}

#elif defined(METL_SIZE_mmio)

#include <metl/mmio.hpp>

using status = metl::mmio_ptr<std::uint32_t>;
std::uint32_t read(volatile std::uint32_t* address) {
  return status{address}.read();
}
void write(volatile std::uint32_t* address, std::uint32_t value) {
  status{address}.write(value);
}
void set(volatile std::uint32_t* address, std::uint32_t bits) {
  status{address}.set_bits(bits);
}

#elif defined(METL_SIZE_monotonic_buffer)

#include <metl/monotonic_buffer.hpp>

int* build(metl::monotonic_buffer<128>& buffer, int value) {
  return buffer.try_emplace<int>(value);
}
void* raw(metl::monotonic_buffer<128>& buffer, std::size_t bytes) {
  return buffer.try_allocate(bytes);
}

#elif defined(METL_SIZE_mpmc_queue)

#include <metl/mpmc_queue.hpp>

using queue = metl::mpmc_queue<int, 8>;
bool push(queue& items, int value) {
  return items.try_push(value);
}
bool pop(queue& items, int& value) {
  return items.try_pop(value);
}

#elif defined(METL_SIZE_object_pool)

#include <metl/object_pool.hpp>

using pool = metl::object_pool<int, 8>;
int* create(pool& items, int value) {
  return items.try_emplace(value);
}
bool destroy(pool& items, int* object) {
  return items.destroy(object);
}

#elif defined(METL_SIZE_once_flag)

#include <metl/lock.hpp>
#include <metl/once_flag.hpp>

bool start(metl::once_flag<metl::irq_lock>& flag, void (*function)() noexcept) {
  return metl::try_call_once(flag, function);
}

#elif defined(METL_SIZE_optional)

#include <metl/optional.hpp>

using reading = metl::optional<int>;
void set(reading& to, int value) {
  to = value;
}
void clear(reading& to) {
  to.reset();
}
int value(const reading& from) {
  return *from;
}
int fallback(const reading& from) {
  return from.value_or(-1);
}

#elif defined(METL_SIZE_parse)

#include <metl/parse.hpp>
#include <metl/span.hpp>

bool decimal(metl::span<const char> text, std::uint32_t& value) {
  const auto got = metl::try_parse_uint<std::uint32_t>(text);
  if (got) {
    value = got->value;
  }
  return got.has_value();
}
bool with_sign(metl::span<const char> text, std::int32_t& value) {
  const auto got = metl::try_parse_int<std::int32_t>(text);
  if (got) {
    value = got->value;
  }
  return got.has_value();
}

#elif defined(METL_SIZE_register_access)

#include <metl/register_access.hpp>

std::uint32_t read(const volatile std::uint32_t* address) {
  return metl::read_once<std::uint32_t>(address);
}
void write(volatile std::uint32_t* address, std::uint32_t value) {
  metl::write_once<std::uint32_t>(address, value);
}

#elif defined(METL_SIZE_ring_buffer)

#include <metl/ring_buffer.hpp>

using ring = metl::ring_buffer<int, 8>;
void push(ring& items, int value) {
  items.push_back(value);
}
void overwrite(ring& items, int value) {
  items.push_overwrite(value);
}
int take(ring& items) {
  const int value = items.front();
  items.pop_front();
  return value;
}
int at(const ring& items, std::size_t index) {
  return items[index];
}

#elif defined(METL_SIZE_scope_exit)

#include <metl/scope_exit.hpp>

int guard(int& depth, int (*work)()) {
  ++depth;
  const auto leave = metl::make_scope_exit([&depth]() noexcept { --depth; });
  return work();
}

#elif defined(METL_SIZE_span)

#include <metl/span.hpp>

int at(metl::span<const int> items, std::size_t index) {
  return items[index];
}
metl::span<const int> part(metl::span<const int> items, std::size_t from, std::size_t count) {
  return items.subspan(from, count);
}

#elif defined(METL_SIZE_spsc_byte_ring)

#include <metl/spsc_byte_ring.hpp>

using ring = metl::spsc_byte_ring<64>;
bool write(ring& bytes, metl::span<const std::byte> from) {
  return bytes.try_write(from);
}
std::size_t read(ring& bytes, metl::span<std::byte> to) {
  return bytes.read(to);
}

#elif defined(METL_SIZE_spsc_queue)

#include <metl/spsc_queue.hpp>

using queue = metl::spsc_queue<int, 8>;
bool push(queue& items, int value) {
  return items.try_push(value);
}
bool pop(queue& items, int& value) {
  return items.try_pop(value);
}

#elif defined(METL_SIZE_static_unordered_map)

#include <metl/static_unordered_map.hpp>

using map = metl::static_unordered_map<int, int, 8>;
bool insert(map& items, int key, int value) {
  return items.try_emplace(key, value).second;
}
const int* find(const map& items, int key) {
  return items.find_value(key);
}
bool erase(map& items, int key) {
  return items.erase(key) != 0;
}

#elif defined(METL_SIZE_static_unordered_set)

#include <metl/static_unordered_set.hpp>

using set = metl::static_unordered_set<int, 8>;
bool insert(set& items, int key) {
  return items.try_emplace(key).second;
}
bool contains(const set& items, int key) {
  return items.contains(key);
}
bool erase(set& items, int key) {
  return items.erase(key) != 0;
}

#elif defined(METL_SIZE_tick_extender)

#include <metl/tick_extender.hpp>

std::uint32_t now(metl::tick_extender<16>& ticks, const volatile std::uint32_t& timer) {
  return static_cast<std::uint32_t>(ticks.now([&timer]() noexcept { return timer & 0xFFFFu; }));
}

#elif defined(METL_SIZE_versioned_handle)

#include <metl/versioned_handle.hpp>

using handle = metl::versioned_handle<struct size_tag>;
bool valid(handle from) {
  return from.valid();
}
bool same(handle left, handle right) {
  return left == right;
}

#elif defined(METL_SIZE_wait)

#include <metl/wait.hpp>

void relax() {
  metl::cpu_relax();
}
void sleep() {
  metl::wait_for_event();
}
void wake() {
  metl::send_event();
}

#else
#error "define METL_SIZE_<name> for one of the blocks above"
#endif
