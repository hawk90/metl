// The application side of config_untagged_lib.cpp. It calls one of the two
// functions, so tools/host/check_abi_tag.py can tell which one links.

#include "config_untagged.hpp"

int main() {
#if defined(METL_ABI_RETURNED)
  const values got = read_values();
  return got.size() == 1 && got[0] == 42 ? 0 : 1;
#else
  packet p;
  p.payload.push_back(42);
  return first(p) == 42 ? 0 : 1;
#endif
}
