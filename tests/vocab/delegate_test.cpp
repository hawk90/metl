#include "metl_check.hpp"

#include <metl/delegate.hpp>

namespace {

int add_three(int value) {
  return value + 3;
}

struct device {
  int scale(int value) { return factor * value; }
  int shift(int value) const { return offset + value; }

  int factor;
  int offset;
};

}  // namespace

int main() {
  auto free_delegate = metl::delegate<int(int)>::from_function<&add_three>();
  if (CHECK(free_delegate)) {
    CHECK_EQ(free_delegate(4), 7);
  }

  device state{5, 9};
  auto member_delegate = metl::delegate<int(int)>::bind<device, &device::scale>(state);
  if (CHECK(member_delegate)) {
    CHECK_EQ(member_delegate(3), 15);
  }

  auto const_delegate = metl::delegate<int(int)>::bind<device, &device::shift>(state);
  if (CHECK(const_delegate)) {
    CHECK_EQ(const_delegate(4), 13);
  }

  state.factor = 2;
  state.offset = 1;

  CHECK_EQ(member_delegate(6), 12);
  CHECK_EQ(const_delegate(8), 9);

  metl::delegate<int(int)> empty;
  CHECK(!empty.has_value());

  return metl_test::exit_code();
}
