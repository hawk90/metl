// shared_packet.cpp
//
// One received packet, several readers, no copy and no heap: metl::intrusive_ptr
// over a metl::object_pool.
//
// A radio driver receives a packet, and both the logger and the uplink want it.
// They finish at different times, so neither can be the one that frees it. Each
// holds an intrusive_ptr; the last one to let go returns the slot to the pool.
//
// THE TRAP. intrusive_ref_counter is the obvious base class for the packet, and
// it is wrong for an object that lives in a pool. At zero it runs the destructor
// and stops there: the pool still counts the slot as live, never hands it out
// again, and destroys the object a second time later. An object in a pool needs
// its own two hooks, as below, where release gives the slot back.
//
// The count here is a plain integer, for readers that all run in the main loop.
// If an interrupt also copies or drops a packet, guard it (shared_events.cpp).

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <utility>

#include <metl/fixed_queue.hpp>
#include <metl/fixed_vector.hpp>
#include <metl/intrusive_ptr.hpp>
#include <metl/object_pool.hpp>

namespace {

struct packet {
  explicit packet(std::uint8_t id_) : id(id_) {}

  std::uint8_t id;
  metl::fixed_vector<std::uint8_t, 32> payload;

 private:
  mutable std::uint32_t refs_ = 0;

  // intrusive_ptr finds these two by argument-dependent lookup.
  friend void intrusive_ptr_add_ref(const packet* p) noexcept { ++p->refs_; }
  friend void intrusive_ptr_release(const packet* p) noexcept;
};

metl::object_pool<packet, 2> g_packets;

void intrusive_ptr_release(const packet* p) noexcept {
  if (--p->refs_ == 0) {
    g_packets.destroy(const_cast<packet*>(p));  // runs ~packet() and frees the slot
  }
}

using packet_ptr = metl::intrusive_ptr<packet>;

// Returns an empty pointer when every packet is still in use: the driver drops
// what it received, and nothing already queued is disturbed.
packet_ptr receive(std::uint8_t id) {
  packet* raw = g_packets.try_emplace(id);
  if (raw == nullptr) {
    return packet_ptr();
  }
  raw->payload.push_back(id);
  return packet_ptr(raw, metl::retain_ref);  // 0 -> 1
}

}  // namespace

int main() {
  metl::fixed_queue<packet_ptr, 4> logger;
  metl::fixed_queue<packet_ptr, 4> uplink;

  // Both readers get the same packet. The driver's own pointer ends here.
  {
    packet_ptr p = receive(1);
    if (!p) {
      return 1;
    }
    logger.push(p);
    uplink.push(std::move(p));
  }
  if (g_packets.size() != 1 || logger.front().get() != uplink.front().get()) {
    return 2;  // one packet, not two copies
  }

  // The logger is quick. The uplink still reads the packet safely.
  logger.pop();
  if (g_packets.size() != 1 || uplink.front()->payload[0] != 1) {
    return 3;
  }

  // The pool is small on purpose: with the uplink behind, it runs out, and that
  // is a value to test rather than a crash.
  uplink.push(receive(2));
  if (receive(3)) {
    return 4;
  }

  // The uplink sends the first packet. Its slot is free at once.
  uplink.pop();
  if (g_packets.size() != 1) {
    return 5;
  }
  if (!receive(4)) {
    return 6;
  }

  uplink.pop();
  if (!g_packets.empty()) {
    return 7;  // a packet leaked
  }

  std::printf("shared_packet: every packet went back to the pool\n");
  return 0;
}
