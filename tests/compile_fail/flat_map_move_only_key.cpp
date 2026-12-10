// EXPECT-ERROR: flat_map<Key, T>: Key must be copy constructible; the key is const, so relocating an element
// copies it
//
// The key is const (#722), and `const Key&&` binds only to a copy
// constructor, so a move-only key could not be relocated. Without this check
// the first insert fails deep inside the container.

#include <memory>

#include <metl/flat_map.hpp>

metl::flat_map<int, std::unique_ptr<int>, 4> control;

#ifdef METL_COMPILE_FAIL
metl::flat_map<std::unique_ptr<int>, int, 4> offender;
#endif
