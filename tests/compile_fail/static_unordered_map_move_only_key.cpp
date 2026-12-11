// EXPECT-ERROR: static_unordered_map<Key, T>: Key must be copy constructible; the key is const, so relocating
// an element copies it
//
// The key is const (#722), and `const Key&&` binds only to a copy
// constructor, so a move-only key could not be relocated. Without this check
// the first insert fails deep inside the container.

#include <memory>

#include <metl/static_unordered_map.hpp>

metl::static_unordered_map<int, std::unique_ptr<int>, 4> control;

#ifdef METL_COMPILE_FAIL
metl::static_unordered_map<std::unique_ptr<int>, int, 4> offender;
#endif
