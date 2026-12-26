"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "flat_set_erase_if_asks_before_erasing",
    "file": "include/metl/flat_set.hpp",
    "why": "erase_if asks its predicate about every element before it erases any, so a predicate that reads the container still finds what is on its way out (#897).",
    "kills": "ctest:conformance_erase_if",
    "old": """  for (auto it = set.begin(); it != set.end();) {
    if (pred(*it)) {""",
    "new": """  bool asked_first[Capacity + 1] = {};
  std::size_t next = 0;
  for (const auto& element : set) {
    asked_first[next++] = pred(element);
  }
  next = 0;
  for (auto it = set.begin(); it != set.end();) {
    if (asked_first[next++]) {""",
}
