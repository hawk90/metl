// The library side of config_untagged.hpp, built by tools/host/check_abi_tag.py.

#include "config_untagged.hpp"

values read_values() {
  values result;
  result.push_back(42);
  return result;
}

int first(const packet& p) noexcept {
  return p.payload.empty() ? -1 : p.payload[0];
}
