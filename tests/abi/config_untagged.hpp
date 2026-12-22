// The interface between config_untagged_lib.cpp and config_untagged_main.cpp:
// two functions whose symbols do not show the METL type they use, so the ABI
// tag cannot turn a configuration mismatch into a link error (#796).

#pragma once

#include <metl/fixed_vector.hpp>

using values = metl::fixed_vector<int, 4>;

struct packet {
  values payload;
};

values read_values();
int first(const packet& p) noexcept;
