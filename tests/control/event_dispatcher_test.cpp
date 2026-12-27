#include "assert_trip.hpp"
#include "metl_check.hpp"

#include <cstdint>
#include <type_traits>

#include <metl/event_dispatcher.hpp>

namespace {

int free_total = 0;

void capture_free(int value) {
  free_total += value;
}

struct recorder {
  int total;

  void on_event(int value) { total += value; }
  void on_scaled(int value) { total += value * 2; }
};

using dispatcher3 = metl::event_dispatcher<void(int), 3>;

// Ids are 64-bit on every target, so a stale id cannot alias a newer
// listener short of 2^64 subscriptions. A size_t id wraps after 2^32 on a 32-bit
// target; there is no hook to start the counter near the wrap, so the width is
// what is pinned.
static_assert(sizeof(dispatcher3::listener_id) == sizeof(std::uint64_t),
              "listener_id must be 64-bit on every target");
// The default id is the invalid one, and ids compare (#164).
static_assert(dispatcher3::listener_id{} == dispatcher3::listener_id{});

// Ids are valid and distinct from the last one across many
// subscribe/unsubscribe cycles; the invalid id is refused; a stale id does not remove the
// listener that reused its slot.
void id_checks() {
  dispatcher3 dispatcher;
  recorder sink{0};
  const auto listener = metl::delegate<void(int)>::bind<recorder, &recorder::on_event>(sink);

  dispatcher3::listener_id last{};
  for (int i = 0; i < 100000; ++i) {
    auto id = dispatcher.try_subscribe(listener);
    if (!CHECK(id)) {
      break;
    }
    CHECK(!(id.value() == dispatcher3::listener_id{}));
    CHECK(!(id.value() == last));
    last = id.value();
    CHECK(dispatcher.unsubscribe(id.value()));
    if (metl_test::failure_count() != 0) {
      break;  // the later rounds would only repeat it, thousands of times
    }
  }

  auto stale = dispatcher.try_subscribe(listener);
  if (!CHECK(stale)) {
    return;
  }
  CHECK(dispatcher.unsubscribe(stale.value()));
  auto fresh = dispatcher.try_subscribe(listener);  // reuses the slot stale held
  CHECK(fresh);
  CHECK(!dispatcher.unsubscribe(stale.value()));
  CHECK_EQ(dispatcher.size(), 1u);

  // Free slots hold the invalid id; it was never issued, so it must not match one.
  CHECK(!dispatcher.unsubscribe(dispatcher3::listener_id{}));
  CHECK_EQ(dispatcher.size(), 1u);
}

}  // namespace

int main() {
  id_checks();

  metl::event_dispatcher<void(int), 3> dispatcher;
  CHECK(dispatcher.empty());
  CHECK_EQ(dispatcher.capacity(), 3u);

  free_total = 0;
  recorder first{0};
  recorder second{0};

  auto free_id = dispatcher.try_subscribe(metl::delegate<void(int)>::from_function<&capture_free>());
  auto first_id =
      dispatcher.try_subscribe(metl::delegate<void(int)>::bind<recorder, &recorder::on_event>(first));
  auto second_id =
      dispatcher.try_subscribe(metl::delegate<void(int)>::bind<recorder, &recorder::on_scaled>(second));

  CHECK(free_id);
  CHECK(second_id);
  CHECK_EQ(dispatcher.size(), 3u);

  dispatcher.dispatch(3);
  CHECK_EQ(free_total, 3);
  CHECK_EQ(first.total, 3);
  CHECK_EQ(second.total, 6);

  if (CHECK(first_id)) {
    CHECK(dispatcher.unsubscribe(first_id.value()));
  }
  CHECK_EQ(dispatcher.size(), 2u);

  dispatcher.dispatch(2);
  CHECK_EQ(free_total, 5);
  CHECK_EQ(first.total, 3);
  CHECK_EQ(second.total, 10);

  auto reused_id =
      dispatcher.try_subscribe(metl::delegate<void(int)>::bind<recorder, &recorder::on_event>(first));
  CHECK(reused_id);
  CHECK_EQ(dispatcher.size(), 3u);

  // An empty listener is a precondition violation, not "full": it asserts, and
  // stores nothing.
  if (metl_test::asserts_active) {
    CHECK(metl_test::trips([&] { (void)dispatcher.try_subscribe(metl::delegate<void(int)>()); }));
    CHECK_EQ(dispatcher.size(), 3u);
  }

  dispatcher.clear();
  CHECK(dispatcher.empty());

  dispatcher.dispatch(5);
  CHECK_EQ(free_total, 5);
  CHECK_EQ(first.total, 3);
  CHECK_EQ(second.total, 10);

  return metl_test::exit_code();
}
