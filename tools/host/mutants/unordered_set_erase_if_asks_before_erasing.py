"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "unordered_set_erase_if_asks_before_erasing",
    "file": "include/metl/static_unordered_set.hpp",
    "why": "erase_if asks its predicate about every element before it erases any, so a predicate that throws leaves elements it had already condemned (#874).",
    "kills": "ctest:conformance_erase_if",
    "old": """  for (auto it = set.begin(); it != set.end();) {
    if (pred(*it)) {""",
    "new": """  bool asked_first[Capacity + 1] = {};
  std::size_t next = 0;
  for (auto&& element : set) {
    asked_first[next++] = pred(element);
  }
  next = 0;
  for (auto it = set.begin(); it != set.end();) {
    if (asked_first[next++]) {""",
}
