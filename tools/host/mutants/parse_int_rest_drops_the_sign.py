"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "parse_int_rest_drops_the_sign",
    "file": "include/metl/parse.hpp",
    "why": "a lone - is taken although it is not a number.",
    "kills": "ctest:parse_test",
    "old": """  const auto run = detail::fold_decimal(digits, limit_head, limit_tail);
  if (run.consumed == 0) {
    rest = text;""",
    "new": """  const auto run = detail::fold_decimal(digits, limit_head, limit_tail);
  if (run.consumed == 0) {
    rest = digits;""",
}
