// EXPECT-ERROR: deleted
//
// fsm references its tables instead of copying them into RAM (#164), so a
// temporary table would dangle as soon as the constructor returned.

#include <array>

#include <metl/fsm.hpp>

enum class st { a, b };
enum class ev { go };
using table = std::array<metl::fsm_transition<st, ev>, 1>;

inline bool control() {
  static const table t{{{st::a, ev::go, st::b, {}}}};
  metl::fsm<st, ev, 1> m(st::a, t);
  return m.dispatch(ev::go);
}

#ifdef METL_COMPILE_FAIL
inline bool from_a_temporary() {
  metl::fsm<st, ev, 1> m(st::a, table{{{st::a, ev::go, st::b, {}}}});
  return m.dispatch(ev::go);
}
#endif
